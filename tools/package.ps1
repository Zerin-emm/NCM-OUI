# NCM-OUI 发布打包脚本：构建（可选）→ 代码签名（可选）→ 组装 zip → 输出 SHA256。
# 用法：pwsh -File tools/package.ps1 [-SkipBuild] [-SkipSign] [-NoTimestamp] [-BuildPreset windows-release]
#                                  [-CertSubject 'CN=Zerin'] [-CertThumbprint '']
param(
    [switch]$SkipBuild,
    [switch]$SkipSign,
    [switch]$NoTimestamp,
    [string]$BuildPreset = 'windows-release',
    [string]$CertSubject = 'CN=Zerin',
    [string]$CertThumbprint = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
Set-Location $repoRoot

# 版本号来自 CMakeLists.txt 的 project(... VERSION x.y.z)
$cmakeText = Get-Content -LiteralPath (Join-Path $repoRoot 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\(NCM_OUI\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    throw '无法从 CMakeLists.txt 读取项目版本号'
}
$version = $Matches[1]
$packageName = "NCM-OUI-v$version-win-x64"
$distDir = Join-Path $repoRoot 'dist'
$stageRoot = Join-Path $repoRoot 'build\package'
$stageDir = Join-Path $stageRoot $packageName
$zipPath = Join-Path $distDir "$packageName.zip"
$shaPath = Join-Path $distDir "$packageName.zip.sha256"
$releaseDir = Join-Path $repoRoot "build\$BuildPreset\Release"
$artifacts = @('NCM-OUI.exe', 'NCM-OUI-CLI.exe', 'NCM-OUI-Core.dll')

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

function Find-SignTool {
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    if (Test-Path -LiteralPath $kits) {
        $candidates = Get-ChildItem -LiteralPath $kits -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\signtool\.exe$' } |
            Sort-Object {
                try { [version]($_.Directory.Parent.Name) } catch { [version]'0.0.0.0' }
            } -Descending
        if ($candidates) { return $candidates[0].FullName }
    }
    $cmd = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

function Find-SigningCert {
    $certs = @(Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert -ErrorAction SilentlyContinue |
        Where-Object { $_.HasPrivateKey })
    if (-not [string]::IsNullOrWhiteSpace($CertThumbprint)) {
        $matched = $certs | Where-Object { $_.Thumbprint -eq $CertThumbprint }
        if (-not $matched) { throw "未在当前用户代码签名证书中找到指纹为 $CertThumbprint 的证书" }
        return $matched | Select-Object -First 1
    }
    $matched = @($certs | Where-Object { $_.Subject -like "*$CertSubject*" } | Sort-Object NotAfter -Descending)
    if (-not $matched) { throw "未找到主题包含「$CertSubject」且带私钥的代码签名证书" }
    return $matched[0]
}

function Remove-DirUnderRepo([string]$target) {
    if (-not (Test-Path -LiteralPath $target)) { return }
    $full = [System.IO.Path]::GetFullPath($target)
    $rootFull = [System.IO.Path]::GetFullPath($repoRoot)
    if (-not $full.StartsWith($rootFull + [System.IO.Path]::DirectorySeparatorChar, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "拒绝删除仓库目录之外的路径：$full"
    }
    if ($full -eq [System.IO.Path]::GetPathRoot($full)) { throw "拒绝删除根目录：$full" }
    Remove-Item -LiteralPath $full -Recurse -Force
}

if (-not $SkipBuild) {
    $cmake = Find-CMake
    if (-not $cmake) { throw '未找到 cmake，请先安装 CMake 或确认 Visual Studio CMake 组件' }
    Write-Host '== 配置工程 =='
    & $cmake --preset $BuildPreset | Select-Object -Last 3 | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "CMake 配置失败（退出码 $LASTEXITCODE）" }
    Write-Host '== 构建工程 =='
    & $cmake --build --preset $BuildPreset | Select-Object -Last 6 | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "构建失败（退出码 $LASTEXITCODE）" }
}

foreach ($name in $artifacts) {
    $path = Join-Path $releaseDir $name
    if (-not (Test-Path -LiteralPath $path)) { throw "缺少构建产物：$path" }
}

if (-not $SkipSign) {
    $signtool = Find-SignTool
    if (-not $signtool) { throw '未找到 signtool.exe，请安装 Windows SDK 或使用 -SkipSign' }
    $cert = Find-SigningCert
    Write-Host "== 代码签名（$($cert.Subject)，指纹 $($cert.Thumbprint)） =="
    foreach ($name in $artifacts) {
        $path = Join-Path $releaseDir $name
        $signed = $false
        if (-not $NoTimestamp) {
            & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My /tr 'http://timestamp.digicert.com' /td sha256 $path | Out-Null
            if ($LASTEXITCODE -eq 0) {
                $signed = $true
            }
            else {
                Write-Warning "带时间戳签名失败（退出码 $LASTEXITCODE），回退为不带时间戳签名"
            }
        }
        if (-not $signed) {
            & $signtool sign /fd sha256 /sha1 $cert.Thumbprint /s My $path | Out-Null
            if ($LASTEXITCODE -ne 0) { throw "签名失败：$name（退出码 $LASTEXITCODE）" }
        }
        $sig = Get-AuthenticodeSignature -LiteralPath $path
        if (-not $sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $cert.Thumbprint) {
            throw "签名校验失败：$name 的签名者与目标证书不一致"
        }
        if ($sig.Status -ne 'Valid') {
            Write-Warning "$name 已签名，但证书链状态为 $($sig.Status)（自签名证书未加入受信任根时属预期）"
        }
        Write-Host "[PASS] $name 已签名（状态：$($sig.Status)）"
    }
}

Write-Host '== 组装发布包 =='
Remove-DirUnderRepo $stageDir
New-Item -ItemType Directory -Force -Path $stageDir, $distDir | Out-Null
foreach ($name in $artifacts) {
    Copy-Item -LiteralPath (Join-Path $releaseDir $name) -Destination (Join-Path $stageDir $name) -Force
}
$documents = @('LICENSE', 'README.md', 'README.en.md')
foreach ($doc in $documents) {
    $source = Join-Path $repoRoot $doc
    if (-not (Test-Path -LiteralPath $source)) { throw "缺少发布文档：$source" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $stageDir $doc) -Force
}

if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $stageDir, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $true)

$zip = Get-Item -LiteralPath $zipPath
$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -LiteralPath $shaPath -Value "$hash  $packageName.zip" -Encoding ASCII

Write-Host ("发布包：{0}" -f $zipPath)
Write-Host ("大小：{0:N0} 字节（{1:N1} KB）" -f $zip.Length, ($zip.Length / 1KB))
Write-Host ("SHA256：{0}" -f $hash)
Write-Host ("校验文件：{0}" -f $shaPath)
if ($zip.Length -gt 1MB) {
    Write-Warning ("发布包体积 {0:N1} KB 超过 1 MB 目标" -f ($zip.Length / 1KB))
}
Write-Host '打包完成'
