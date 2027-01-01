# GUI 无交互冒烟测试（NCM-OUI.exe --selftest）：
# 覆盖扫描、转换、配置加载、自定义模板命名与空目录处理。
# 用法：pwsh -File tests/gui_tests.ps1 [-Gui <NCM-OUI.exe 路径>]
param(
    [string]$Gui = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Gui)) {
    foreach ($preset in @('windows-release', 'windows-debug')) {
        $candidate = Join-Path $repoRoot "build\$preset\Release\NCM-OUI.exe"
        if (Test-Path -LiteralPath $candidate) { $Gui = $candidate; break }
        $candidate = Join-Path $repoRoot "build\$preset\Debug\NCM-OUI.exe"
        if (Test-Path -LiteralPath $candidate) { $Gui = $candidate; break }
    }
}
if ([string]::IsNullOrWhiteSpace($Gui) -or -not (Test-Path -LiteralPath $Gui)) {
    Write-Host '[SKIP] GUI 测试（缺少 NCM-OUI.exe）'
    exit 0
}
$fixtures = Join-Path $repoRoot 'tests\fixtures'

$base = Join-Path ([System.IO.Path]::GetTempPath()) ("ncm-oui-gui-tests-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $base | Out-Null

$passed = 0
$failed = 0
function Assert-True($cond, $name) {
    if ($cond) {
        Write-Host "[PASS] $name"
        $script:passed++
    }
    else {
        Write-Host "[FAIL] $name"
        $script:failed++
    }
}
function Read-Report($path) {
    $map = @{}
    if (Test-Path -LiteralPath $path) {
        foreach ($line in Get-Content -LiteralPath $path -Encoding UTF8) {
            $idx = $line.IndexOf('=')
            if ($idx -gt 0) { $map[$line.Substring(0, $idx)] = $line.Substring($idx + 1) }
        }
    }
    return $map
}
function Invoke-SelfTest([string[]]$extraArgs) {
    $argList = @('--selftest') + $extraArgs
    $p = Start-Process -FilePath $Gui -ArgumentList $argList -PassThru -Wait
    return $p.ExitCode
}

try {
    # 1) 仅扫描样本目录
    $cfg1 = Join-Path $base 'cfg1'
    New-Item -ItemType Directory -Force -Path $cfg1 | Out-Null
    $report1 = Join-Path $base 'report1.txt'
    $code = Invoke-SelfTest @('--out', $report1, '--config', $cfg1, $fixtures)
    $r1 = Read-Report $report1
    Assert-True ($code -eq 0) '扫描自检退出码为 0'
    Assert-True ($r1['entries'] -eq '7') '扫描到 7 个 NCM 条目'
    Assert-True ($r1['unsupported'] -eq '1') '识别 1 个不支持项（broken.ncm）'

    # 2) 转换：配置输出目录 + 自定义模板与命名格式（配置只含变动项）
    $cfg2 = Join-Path $base 'cfg2'
    $out2 = Join-Path $base 'out2'
    New-Item -ItemType Directory -Force -Path $cfg2, $out2 | Out-Null
    $settings2 = @{
        theme      = 'dark'
        output_dir = $out2
        options    = @{ tags = $false; cover = $false; name_format = 'title'; layout = 'custom'; template = '{title}' }
    } | ConvertTo-Json -Depth 4 -Compress
    Set-Content -LiteralPath (Join-Path $cfg2 'settings.json') -Value $settings2 -Encoding UTF8
    $report2 = Join-Path $base 'report2.txt'
    $code = Invoke-SelfTest @('--convert', '--out', $report2, '--config', $cfg2, $fixtures)
    $r2 = Read-Report $report2
    Assert-True ($code -eq 0) '转换自检退出码为 0'
    Assert-True ($r2['done'] -eq '6' -and $r2['failed'] -eq '0') '6 个文件转换成功且无失败'
    $files2 = @(Get-ChildItem -LiteralPath $out2 -File -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name)
    Assert-True ($files2.Count -eq 6) '输出目录包含 6 个转换结果'
    Assert-True ($files2 -contains '潮汐练习曲.flac') '自定义模板 {title} 生效（潮汐练习曲.flac）'
    Assert-True ($files2 -contains '微风练习.flac') 'FLAC 输出存在（微风练习.flac）'
    Assert-True ($files2 -contains '海边白噪.wav') 'WAV 输出存在（海边白噪.wav）'
    Assert-True (@($files2 | Where-Object { $_ -like '*.mp3' }).Count -eq 3) 'MP3 输出共 3 个'

    # 3) 空目录：没有可扫描项
    $emptyDir = Join-Path $base 'empty'
    New-Item -ItemType Directory -Force -Path $emptyDir | Out-Null
    $cfg3 = Join-Path $base 'cfg3'
    New-Item -ItemType Directory -Force -Path $cfg3 | Out-Null
    $report3 = Join-Path $base 'report3.txt'
    $code = Invoke-SelfTest @('--out', $report3, '--config', $cfg3, $emptyDir)
    $r3 = Read-Report $report3
    Assert-True ($code -eq 3) '空目录自检退出码为 3'
    Assert-True ($r3['ok'] -eq '0' -and $r3['entries'] -eq '0') '空目录报告无条目'
}
finally {
    if (Test-Path -LiteralPath $base) {
        $full = [System.IO.Path]::GetFullPath($base)
        if ($full -ne [System.IO.Path]::GetPathRoot($full)) {
            Remove-Item -LiteralPath $full -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

Write-Host ("GUI 测试结果：通过 {0} 项，失败 {1} 项" -f $passed, $failed)
if ($failed -gt 0) { exit 1 }
exit 0
