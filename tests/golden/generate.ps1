# 使用旧版 Rust CLI（历史参考实现）对真实 .ncm 样本生成 golden 基准。
# 用法：pwsh -File tests/golden/generate.ps1 [-RustCli <path>]
param(
    [string]$RustCli = (Join-Path $PSScriptRoot '..\..\..\ncm-breaker-egui\target\release\NCM-OUI-CLI.exe'),
    [string]$FixturesDir = (Join-Path $PSScriptRoot '..\fixtures'),
    [string]$OutFile = (Join-Path $PSScriptRoot 'golden.json')
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

if (-not (Test-Path -LiteralPath $RustCli)) { throw "找不到 Rust 版 CLI：$RustCli" }
if (-not (Test-Path -LiteralPath $FixturesDir)) { throw "找不到样本目录：$FixturesDir" }
$fixtures = @(Get-FixtureNcmPaths $FixturesDir)
if ($fixtures.Count -eq 0) { throw "未找到真实 .ncm 样本：$FixturesDir" }
$broken = Join-Path $FixturesDir 'broken.ncm'

$audioArgs = @(
    '--no-tags', '--no-cover', '--no-save-lyrics', '--no-embed-lyrics',
    '--no-export-cover', '--no-playlist', '--layout', 'current',
    '--name-format', 'title-artist', '--conflict', 'rename'
)
$taggedArgs = @(
    '--tags', '--cover', '--save-lyrics', '--no-embed-lyrics',
    '--no-translation', '--no-romanization', '--no-export-cover', '--playlist',
    '--layout', 'current', '--name-format', 'title-artist', '--conflict', 'rename'
)

function Invoke-RustRun {
    param([string]$Name, [string[]]$ExtraArgs, [string[]]$Paths)
    $outDir = New-TempOutDir ("rust-" + $Name)
    try {
        $all = @('convert', '--no-config', '--no-log', '--json', '-q', '--threads', '1', '-o', $outDir) + $ExtraArgs + $Paths
        $stdout = & $RustCli @all 2>$null
        $code = $LASTEXITCODE
        $json = $null
        try { $json = (($stdout -join "`n") | ConvertFrom-Json) } catch { }
        $files = @(Get-OutputArtifacts $outDir)
        $summary = $null
        if ($null -ne $json) {
            $summary = [ordered]@{
                total       = $json.total
                success     = $json.success
                failed      = $json.failed
                skipped     = $json.skipped
                unsupported = $json.unsupported
            }
        }
        return [ordered]@{ exit = $code; summary = $summary; files = $files }
    }
    finally {
        if (Test-Path -LiteralPath $outDir) { Remove-Item -LiteralPath $outDir -Recurse -Force }
    }
}

$golden = [ordered]@{
    version     = 1
    generatedBy = 'Rust NCM-OUI-CLI (legacy reference)'
    fixtures    = @($fixtures | ForEach-Object { Split-Path $_ -Leaf })
    runs        = [ordered]@{
        audio  = Invoke-RustRun -Name 'audio' -ExtraArgs $audioArgs -Paths $fixtures
        tagged = Invoke-RustRun -Name 'tagged' -ExtraArgs $taggedArgs -Paths $fixtures
        broken = Invoke-RustRun -Name 'broken' -ExtraArgs $audioArgs -Paths @($broken)
    }
}

$golden | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $OutFile -Encoding UTF8
Write-Host ("golden 已写入：{0}" -f $OutFile)
Write-Host ("  fixtures : {0} 个" -f $fixtures.Count)
Write-Host ("  audio    : exit={0}, files={1}" -f $golden.runs.audio.exit, $golden.runs.audio.files.Count)
Write-Host ("  tagged   : exit={0}, files={1}" -f $golden.runs.tagged.exit, $golden.runs.tagged.files.Count)
Write-Host ("  broken   : exit={0}, files={1}" -f $golden.runs.broken.exit, $golden.runs.broken.files.Count)
