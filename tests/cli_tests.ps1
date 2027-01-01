# NCM-OUI-CLI 端到端测试（离线，使用自带内嵌封面的合成样本避免联网）。
# 用法：pwsh -File tests/cli_tests.ps1 [-Cli <path>]
param(
    [string]$Cli = (Join-Path $PSScriptRoot '..\build\windows-release\Release\NCM-OUI-CLI.exe')
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not (Test-Path -LiteralPath $Cli)) { throw "找不到 CLI：$Cli（请先构建 ncm_oui_cli）" }
$Cli = (Resolve-Path -LiteralPath $Cli).Path

$work = Join-Path ([System.IO.Path]::GetTempPath()) ('ncm-cli-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null
$script:failures = 0

function Pass { param([string]$Message) Write-Host ("  [PASS] " + $Message) }
function Fail { param([string]$Message) Write-Host ("  [FAIL] " + $Message); $script:failures++ }
function Assert-True {
    param([bool]$Condition, [string]$Message)
    if ($Condition) { Pass $Message } else { Fail $Message }
}

function Run-Cli {
    param([string[]]$CliArgs, [string]$StdErrFile = $null)
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($StdErrFile) {
            $out = & $Cli @CliArgs 2>$StdErrFile
        }
        else {
            $out = & $Cli @CliArgs 2>$null
        }
        $code = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $old
    }
    $text = ''
    if ($null -ne $out) { $text = ((@($out) | ForEach-Object { [string]$_ }) -join "`n") }
    return [pscustomobject]@{ Exit = $code; Out = $text }
}

function Parse-Json {
    param([string]$Text)
    try { return ($Text | ConvertFrom-Json) } catch { return $null }
}

try {
    $flac = Join-Path $repoRoot 'tests\fixtures\潮汐练习曲 - 合成乐师.ncm'
    $wav = Join-Path $repoRoot 'tests\fixtures\海边白噪 - 合成乐师.ncm'
    $broken = Join-Path $repoRoot 'tests\fixtures\broken.ncm'
    $emptyDir = Join-Path $work 'empty'
    New-Item -ItemType Directory -Path $emptyDir -Force | Out-Null

    Write-Host '== 基础与参数校验 =='
    $r = Run-Cli @('--version')
    Assert-True ($r.Exit -eq 0 -and $r.Out -match '^NCM-OUI-CLI \d+\.\d+\.\d+$') '--version 输出工具名与版本'
    $r = Run-Cli @('--help')
    Assert-True ($r.Exit -eq 0 -and $r.Out -match 'convert' -and $r.Out -match 'export-cover') '--help 输出用法'
    $r = Run-Cli @()
    Assert-True ($r.Exit -eq 2) '无参数退出码 2'
    $r = Run-Cli @('no-such-command')
    Assert-True ($r.Exit -eq 2) '未知子命令退出码 2'
    $r = Run-Cli @('convert', '--bogus', $flac)
    Assert-True ($r.Exit -eq 2) '未知选项退出码 2'
    $r = Run-Cli @('convert', '-o', (Join-Path $work 'o0'), (Join-Path $work 'not-exist.ncm'))
    Assert-True ($r.Exit -eq 2) '不存在路径退出码 2'
    $r = Run-Cli @('convert', '-o', (Join-Path $work 'o0'), $emptyDir)
    Assert-True ($r.Exit -eq 3) '空目录退出码 3'
    $r = Run-Cli @('convert', '--layout', 'custom', '--template=', '-o', (Join-Path $work 'o0'), $flac)
    Assert-True ($r.Exit -eq 4) '非法空模板退出码 4'

    Write-Host '== convert：坏文件与 dry-run =='
    $r = Run-Cli @('convert', '--json', '-o', (Join-Path $work 'out_bad'), $broken)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 1 -and $null -ne $j -and $j.unsupported -eq 1 -and $j.items[0].state -eq 'unsupported') '坏文件退出码 1 且 state=unsupported'

    $dryOut = Join-Path $work 'out_dry'
    $r = Run-Cli @('convert', '--dry-run', '--json', '-o', $dryOut, $flac)
    $j = Parse-Json $r.Out
    $dryPath = if ($j -and $j.items.Count -gt 0) { [string]$j.items[0].output } else { '' }
    Assert-True ($r.Exit -eq 0 -and $j.dry_run -eq $true -and $j.planned -eq 1 -and $j.success -eq 0 -and $j.items[0].state -eq 'planned' -and $dryPath.EndsWith('潮汐练习曲-合成乐师.flac')) 'dry-run 只规划并输出 planned 状态与目标路径'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $dryOut '潮汐练习曲-合成乐师.flac'))) 'dry-run 不写出音频文件'

    Write-Host '== convert：JSON 输出、冲突 skip、参数覆盖 =='
    $out1 = Join-Path $work 'out1'
    $r = Run-Cli @('convert', '--json', '-o', $out1, $flac)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.success -eq 1 -and $j.failed -eq 0 -and $j.unsupported -eq 0 -and $j.tool -eq 'NCM-OUI-CLI' -and $j.command -eq 'convert') 'convert --json 汇总字段正确'
    Assert-True ($r.Out -notmatch "`r") 'stdout 无回车刷新字符'
    Assert-True (Test-Path -LiteralPath (Join-Path $out1 '潮汐练习曲-合成乐师.flac')) 'convert 输出文件存在'

    $r = Run-Cli @('convert', '--conflict', 'skip', '--json', '-o', $out1, $flac)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.skipped -eq 1 -and $j.success -eq 0 -and $j.items[0].state -eq 'skipped') '--conflict skip 跳过已存在文件'

    $out3 = Join-Path $work 'out3'
    $r = Run-Cli @('convert', '--json', '-o', $out3, '--no-cover', '--export-cover', '--save-lyrics', '--name-format', 'title', $flac)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.success -eq 1) '参数覆盖组合转换成功'
    $files3 = @(Get-ChildItem -LiteralPath $out3 -File | ForEach-Object { $_.Name } | Sort-Object)
    Assert-True (($files3 -join ',') -eq '潮汐练习曲.flac,潮汐练习曲.jpg,潮汐练习曲.lrc') "参数覆盖产物符合预期（实际：$($files3 -join ',')）"

    Write-Host '== export-cover =='
    $errFile = Join-Path $work 'export_err.txt'
    $r = Run-Cli @('export-cover', $flac) -StdErrFile $errFile
    $errText = if (Test-Path -LiteralPath $errFile) { Get-Content -LiteralPath $errFile -Raw -Encoding UTF8 } else { '' }
    Assert-True ($r.Exit -eq 2 -and $errText -match 'ERROR' -and $errText -match '输出目录') 'export-cover 缺少 -o 退出码 2 且 ERROR 提示'

    $out4 = Join-Path $work 'out4'
    $r = Run-Cli @('export-cover', '-o', $out4, '--json', $flac)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.command -eq 'export-cover' -and $j.success -eq 1) 'export-cover 导出成功'
    Assert-True (Test-Path -LiteralPath (Join-Path $out4 '潮汐练习曲-合成乐师.jpg')) 'export-cover 输出同名封面图'

    $r = Run-Cli @('export-cover', '-o', $out4, (Join-Path $work 'missing.ncm'))
    Assert-True ($r.Exit -eq 2) 'export-cover 不存在路径退出码 2'
    $r = Run-Cli @('export-cover', '-o', $out4, $emptyDir)
    Assert-True ($r.Exit -eq 3) 'export-cover 空目录退出码 3'

    Write-Host '== info / detect / config =='
    $r = Run-Cli @('info', '--json', $flac, $broken)
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.total -eq 2 -and $j.items[0].convertible -eq $true -and $j.items[0].audio_format -eq 'flac' -and $j.items[1].convertible -eq $false) 'info --json 输出容器信息'
    $r = Run-Cli @('info', $flac)
    Assert-True ($r.Exit -eq 0 -and $r.Out -match '可转换: 是' -and $r.Out -match '潮汐练习曲') 'info 文本输出'

    $r = Run-Cli @('detect', '--json')
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $null -ne $j -and $j.command -eq 'detect') 'detect --json 可解析'

    $r = Run-Cli @('config', 'show', '--json')
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.command -eq 'config show' -and $j.config_file -eq $null -and $j.options.cover -eq $true -and $j.options.export_cover -eq $false -and $j.options.layout -eq 'current' -and $j.options.name_format -eq 'title-artist') 'config show --json 展示内置默认'
    $r = Run-Cli @('config', 'path', '--json')
    $j = Parse-Json $r.Out
    Assert-True ($r.Exit -eq 0 -and $j.command -eq 'config path' -and $null -eq $j.config_file) 'config path 表明无配置文件'
    $r = Run-Cli @('config')
    Assert-True ($r.Exit -eq 2) 'config 缺子命令退出码 2'

    Write-Host '== quiet / log-file =='
    $out5 = Join-Path $work 'out5'
    $logFile = Join-Path $work 'cli.log'
    $r = Run-Cli @('convert', '-q', '--log-file', $logFile, '-o', $out5, $wav)
    Assert-True ($r.Exit -eq 0 -and $r.Out -notmatch '\[已完成\]' -and $r.Out -match '共 1 个文件') 'quiet 模式只输出汇总'
    Assert-True ((Test-Path -LiteralPath $logFile) -and ((Get-Item -LiteralPath $logFile).Length -gt 0)) '--log-file 生成非空日志'
}
finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}

if ($script:failures -gt 0) {
    Write-Host ("CLI 测试失败：{0} 项" -f $script:failures)
    exit 1
}
Write-Host 'CLI 测试全部通过'
exit 0
