# NCM-OUI 测试统一入口：CMake 构建（可选）→ core 单元测试（ctest：core_tests、dll_demo）
# → 真实样本 golden 对拍 → CLI 端到端测试 → GUI 无交互冒烟测试。
# 用法：pwsh -File tests/run_tests.ps1 [-SkipBuild] [-SkipGolden] [-SkipCli] [-SkipGui] [-BuildPreset windows-release]
param(
    [switch]$SkipBuild,
    [switch]$SkipGolden,
    [switch]$SkipCli,
    [switch]$SkipGui,
    [string]$BuildPreset = 'windows-release'
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
Set-Location $repoRoot

function Find-CMake {
    $candidates = @(
        'D:\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'),
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe')
    )
    foreach ($c in $candidates) { if ($c -and (Test-Path -LiteralPath $c)) { return $c } }
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

$cmake = Find-CMake
if (-not $cmake) { throw '未找到 cmake，请先安装 CMake 或确认 Visual Studio CMake 组件' }
$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
if (-not (Test-Path -LiteralPath $ctest)) { throw "未找到 ctest：$ctest" }

$failed = 0

if (-not $SkipBuild) {
    Write-Host '== 配置工程 =='
    & $cmake --preset $BuildPreset | Select-Object -Last 3 | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "CMake 配置失败（退出码 $LASTEXITCODE）" }
    Write-Host '== 构建工程 =='
    & $cmake --build --preset $BuildPreset | Select-Object -Last 6 | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "构建失败（退出码 $LASTEXITCODE）" }
}

Write-Host '== core 单元测试（ctest） =='
& $ctest --test-dir (Join-Path $repoRoot "build\$BuildPreset") -C Release --output-on-failure 2>&1 |
    Select-Object -Last 6 | Out-Host
if ($LASTEXITCODE -ne 0) {
    Write-Host '[FAIL] ctest 未通过'
    $failed++
}
else {
    Write-Host '[PASS] ctest 通过'
}

if (-not $SkipGolden) {
    $runner = Join-Path $repoRoot "build\$BuildPreset\Release\ncm_fixture_runner.exe"
    $golden = Join-Path $repoRoot 'tests\golden\golden.json'
    $compare = Join-Path $repoRoot 'tests\compare.ps1'
    if ((Test-Path -LiteralPath $runner) -and (Test-Path -LiteralPath $golden)) {
        Write-Host '== golden 对拍 =='
        & $compare -Runner $runner
        if ($LASTEXITCODE -ne 0) {
            $failed++
        }
    }
    else {
        Write-Host '[SKIP] golden 对拍（缺少 ncm_fixture_runner.exe 或 tests\golden\golden.json）'
    }
}

if (-not $SkipCli) {
    $cli = Join-Path $repoRoot "build\$BuildPreset\Release\NCM-OUI-CLI.exe"
    if (Test-Path -LiteralPath $cli) {
        Write-Host '== CLI 端到端测试 =='
        & (Join-Path $repoRoot 'tests\cli_tests.ps1') -Cli $cli
        if ($LASTEXITCODE -ne 0) {
            $failed++
        }
    }
    else {
        Write-Host '[SKIP] CLI 端到端测试（缺少 NCM-OUI-CLI.exe）'
    }
}

if (-not $SkipGui) {
    $gui = Join-Path $repoRoot "build\$BuildPreset\Release\NCM-OUI.exe"
    if (Test-Path -LiteralPath $gui) {
        Write-Host '== GUI 冒烟测试 =='
        & (Join-Path $repoRoot 'tests\gui_tests.ps1') -Gui $gui
        if ($LASTEXITCODE -ne 0) {
            $failed++
        }
    }
    else {
        Write-Host '[SKIP] GUI 冒烟测试（缺少 NCM-OUI.exe）'
    }
}

if ($failed -gt 0) {
    Write-Host ("测试未全部通过：{0} 项失败" -f $failed)
    exit 1
}
Write-Host '所有测试通过'
exit 0
