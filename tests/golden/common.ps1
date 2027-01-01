# 对拍脚本公共辅助（供 generate.ps1 / compare.ps1 点源使用）
Set-StrictMode -Version Latest

function Get-Sha256Hex {
    param([byte[]]$Bytes)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        return ([System.BitConverter]::ToString($sha.ComputeHash($Bytes))).Replace('-', '').ToLowerInvariant()
    }
    finally {
        $sha.Dispose()
    }
}

# 从带标签的音频文件中提取纯音频负载（MP3 去掉 ID3v2 头；FLAC 去掉全部 metadata block）
function Get-AudioPayloadBytes {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes) { return [byte[]]@() }
    $n = $Bytes.Length
    if ($n -ge 10 -and $Bytes[0] -eq 0x49 -and $Bytes[1] -eq 0x44 -and $Bytes[2] -eq 0x33) {
        $size = (($Bytes[6] -band 0x7f) -shl 21) -bor (($Bytes[7] -band 0x7f) -shl 14) -bor (($Bytes[8] -band 0x7f) -shl 7) -bor ($Bytes[9] -band 0x7f)
        $off = 10 + $size
        if ($off -ge $n) { return [byte[]]@() }
        return [byte[]]($Bytes[$off..($n - 1)])
    }
    if ($n -ge 4 -and $Bytes[0] -eq 0x66 -and $Bytes[1] -eq 0x4C -and $Bytes[2] -eq 0x61 -and $Bytes[3] -eq 0x43) {
        $off = 4
        while ($off + 4 -le $n) {
            $h = $Bytes[$off]
            $len = ($Bytes[$off + 1] -shl 16) -bor ($Bytes[$off + 2] -shl 8) -bor $Bytes[$off + 3]
            $off += 4 + $len
            if (($h -band 0x80) -ne 0) { break }
        }
        if ($off -ge $n) { return [byte[]]@() }
        return [byte[]]($Bytes[$off..($n - 1)])
    }
    return [byte[]]$Bytes
}

function ConvertTo-NormalizedText {
    param([byte[]]$Bytes)
    $text = [System.Text.Encoding]::UTF8.GetString($Bytes)
    return ($text -replace "`r`n", "`n")
}

# 收集输出目录中的产物并归一化为可比较的结构
function Get-OutputArtifacts {
    param([string]$OutDir)
    $items = @()
    if (-not (Test-Path -LiteralPath $OutDir)) { return $items }
    $root = (Resolve-Path -LiteralPath $OutDir).Path.TrimEnd('\', '/')
    $files = Get-ChildItem -LiteralPath $OutDir -Recurse -File | Sort-Object FullName
    foreach ($f in $files) {
        $rel = ($f.FullName.Substring($root.Length + 1)) -replace '\\', '/'
        $bytes = [System.IO.File]::ReadAllBytes($f.FullName)
        $ext = $f.Extension.ToLowerInvariant()
        if ($ext -in @('.mp3', '.flac', '.m4a', '.ogg', '.wav')) {
            $payload = Get-AudioPayloadBytes $bytes
            $items += [ordered]@{
                path          = $rel
                kind          = 'audio'
                payloadSha256 = (Get-Sha256Hex $payload)
                payloadSize   = $payload.Length
            }
        }
        elseif ($ext -eq '.lrc' -or $ext -eq '.m3u8') {
            $items += [ordered]@{
                path = $rel
                kind = $ext.TrimStart('.')
                text = (ConvertTo-NormalizedText $bytes)
            }
        }
        elseif ($ext -eq '.png' -or $ext -eq '.jpg' -or $ext -eq '.jpeg' -or $ext -eq '.gif' -or $ext -eq '.bmp') {
            $items += [ordered]@{
                path   = $rel
                kind   = 'image'
                sha256 = (Get-Sha256Hex $bytes)
                size   = $bytes.Length
            }
        }
        else {
            $items += [ordered]@{
                path   = $rel
                kind   = 'file'
                sha256 = (Get-Sha256Hex $bytes)
                size   = $bytes.Length
            }
        }
    }
    return $items
}

# 真实样本列表（排除损坏样本 broken.ncm）
function Get-FixtureNcmPaths {
    param([string]$FixturesDir)
    return @(Get-ChildItem -LiteralPath $FixturesDir -File |
        Where-Object { $_.Extension -ieq '.ncm' -and $_.Name -ne 'broken.ncm' } |
        Sort-Object Name | ForEach-Object { $_.FullName })
}

function New-TempOutDir {
    param([string]$Tag)
    $dir = Join-Path ([System.IO.Path]::GetTempPath()) ("ncm-golden-$Tag-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    return $dir
}
