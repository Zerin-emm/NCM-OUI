# 将 C 版 core（通过 ncm_fixture_runner）与 Rust golden 基准逐项对拍。
# 用法：pwsh -File tests/compare.ps1 [-Runner <path>]
param(
    [string]$Runner = (Join-Path $PSScriptRoot '..\build\windows-release\Release\ncm_fixture_runner.exe'),
    [string]$GoldenFile = (Join-Path $PSScriptRoot 'golden\golden.json'),
    [string]$FixturesDir = (Join-Path $PSScriptRoot 'fixtures')
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'golden\common.ps1')

if (-not (Test-Path -LiteralPath $Runner)) { throw "找不到待测程序：$Runner（请先构建 ncm_fixture_runner）" }
if (-not (Test-Path -LiteralPath $GoldenFile)) { throw "找不到 golden 基准：$GoldenFile" }
$golden = Get-Content -LiteralPath $GoldenFile -Raw -Encoding UTF8 | ConvertFrom-Json
$fixtures = @(Get-FixtureNcmPaths $FixturesDir)
$broken = Join-Path $FixturesDir 'broken.ncm'

$script:failures = 0

function Fail {
    param([string]$Message)
    Write-Host ("  [FAIL] " + $Message)
    $script:failures++
}

function Pass {
    param([string]$Message)
    Write-Host ("  [PASS] " + $Message)
}

function Compare-Run {
    param([string]$Name, [string]$Mode, [string[]]$Paths, $Expected)
    Write-Host ("== 对拍场景：{0}（模式 {1}，{2} 个输入） ==" -f $Name, $Mode, $Paths.Count)
    $outDir = New-TempOutDir ("c-" + $Name)
    try {
        & $Runner convert $outDir $Mode @Paths 2>$null | Out-Null
        $code = $LASTEXITCODE
        $actualFiles = @(Get-OutputArtifacts $outDir)
    }
    finally {
        if (Test-Path -LiteralPath $outDir) { Remove-Item -LiteralPath $outDir -Recurse -Force }
    }

    if ($code -ne [int]$Expected.exit) {
        Fail ("退出码不一致：golden={0}，C={1}" -f $Expected.exit, $code)
    }
    else {
        Pass ("退出码一致：{0}" -f $code)
    }

    $expBy = @{}
    foreach ($e in @($Expected.files)) { $expBy[[string]$e.path] = $e }
    $actBy = @{}
    foreach ($a in $actualFiles) { $actBy[[string]$a.path] = $a }

    foreach ($p in ($expBy.Keys | Sort-Object)) {
        if (-not $actBy.ContainsKey($p)) {
            Fail ("缺少输出文件：{0}" -f $p)
            continue
        }
        $e = $expBy[$p]
        $a = $actBy[$p]
        if ([string]$e.kind -ne [string]$a.kind) {
            Fail ("{0} 类型不一致：golden={1}，C={2}" -f $p, $e.kind, $a.kind)
            continue
        }
        switch ([string]$e.kind) {
            'audio' {
                if ([string]$e.payloadSha256 -ne [string]$a.payloadSha256) {
                    Fail ("{0} 音频负载哈希不一致：golden={1}({2}B)，C={3}({4}B)" -f $p, $e.payloadSha256, $e.payloadSize, $a.payloadSha256, $a.payloadSize)
                }
                else {
                    Pass ("{0} 音频负载一致（{1} 字节）" -f $p, $a.payloadSize)
                }
            }
            'lrc' {
                if ([string]$e.text -ne [string]$a.text) {
                    Fail ("{0} 歌词内容不一致`n--- golden ---`n{1}`n--- C ---`n{2}" -f $p, $e.text, $a.text)
                }
                else {
                    Pass ("{0} 歌词内容一致" -f $p)
                }
            }
            'm3u8' {
                if ([string]$e.text -ne [string]$a.text) {
                    Fail ("{0} 歌单内容不一致`n--- golden ---`n{1}`n--- C ---`n{2}" -f $p, $e.text, $a.text)
                }
                else {
                    Pass ("{0} 歌单内容一致" -f $p)
                }
            }
            default {
                if (([string]$e.sha256 -ne [string]$a.sha256) -or ([int]$e.size -ne [int]$a.size)) {
                    Fail ("{0} 内容哈希不一致：golden={1}，C={2}" -f $p, $e.sha256, $a.sha256)
                }
                else {
                    Pass ("{0} 内容一致" -f $p)
                }
            }
        }
    }
    foreach ($p in ($actBy.Keys | Sort-Object)) {
        if (-not $expBy.ContainsKey($p)) {
            Fail ("多出输出文件：{0}" -f $p)
        }
    }

    return $actualFiles
}

$goldenRuns = $golden.runs
$audioActual = Compare-Run -Name 'audio' -Mode 'audio' -Paths $fixtures -Expected $goldenRuns.audio
$taggedActual = Compare-Run -Name 'tagged' -Mode 'tagged' -Paths $fixtures -Expected $goldenRuns.tagged
$brokenActual = Compare-Run -Name 'broken' -Mode 'audio' -Paths @($broken) -Expected $goldenRuns.broken

# 交叉校验：带标签输出的音频负载应与纯音频输出一致（去除标签后逐字节相同）
Write-Host '== 交叉校验：tagged 输出音频负载 == audio 输出 =='
$audioBy = @{}
foreach ($a in $audioActual) { if ([string]$a.kind -eq 'audio') { $audioBy[[string]$a.path] = $a } }
$crossChecked = 0
foreach ($t in $taggedActual) {
    if ([string]$t.kind -ne 'audio') { continue }
    if (-not $audioBy.ContainsKey([string]$t.path)) {
        Fail ("tagged 输出 {0} 在 audio 输出中不存在同名文件" -f $t.path)
        continue
    }
    if ([string]$audioBy[[string]$t.path].payloadSha256 -ne [string]$t.payloadSha256) {
        Fail ("{0} tagged 与 audio 音频负载不一致" -f $t.path)
    }
    else {
        $crossChecked++
    }
}
if ($crossChecked -gt 0) { Pass ("{0} 个文件标签写入未改变音频负载" -f $crossChecked) }

if ($script:failures -gt 0) {
    Write-Host ("golden 对拍失败：{0} 项不一致" -f $script:failures)
    exit 1
}
Write-Host 'golden 对拍全部通过'
exit 0
