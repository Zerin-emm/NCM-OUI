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

# 从带标签的音频文件中提取纯音频负载
#   MP3  -> 去掉 ID3v2 头
#   FLAC -> 去掉全部 metadata block
#   WAV  -> 去掉 RIFF 中的 ID3 / id3 chunk 并重建规范 RIFF 头
function Get-AudioPayloadBytes {
    param([byte[]]$Bytes)
    if ($null -eq $Bytes) { return [byte[]]@() }
    $n = $Bytes.Length
    if ($n -ge 10 -and $Bytes[0] -eq 0x49 -and $Bytes[1] -eq 0x44 -and $Bytes[2] -eq 0x33) {
        $size = ((([int]$Bytes[6]) -band 0x7f) * 2097152) + ((([int]$Bytes[7]) -band 0x7f) * 16384) +
            ((([int]$Bytes[8]) -band 0x7f) * 128) + (([int]$Bytes[9]) -band 0x7f)
        $off = 10 + $size
        if ($off -ge $n) { return [byte[]]@() }
        return [byte[]]($Bytes[$off..($n - 1)])
    }
    if ($n -ge 4 -and $Bytes[0] -eq 0x66 -and $Bytes[1] -eq 0x4C -and $Bytes[2] -eq 0x61 -and $Bytes[3] -eq 0x43) {
        $off = 4
        while ($off + 4 -le $n) {
            $h = [int]$Bytes[$off]
            $len = ([int]$Bytes[$off + 1] * 65536) + ([int]$Bytes[$off + 2] * 256) + [int]$Bytes[$off + 3]
            $off += 4 + $len
            if (($h -band 0x80) -ne 0) { break }
        }
        if ($off -ge $n) { return [byte[]]@() }
        return [byte[]]($Bytes[$off..($n - 1)])
    }
    if ($n -ge 12 -and $Bytes[0] -eq 0x52 -and $Bytes[1] -eq 0x49 -and $Bytes[2] -eq 0x46 -and $Bytes[3] -eq 0x46 -and
        $Bytes[8] -eq 0x57 -and $Bytes[9] -eq 0x41 -and $Bytes[10] -eq 0x56 -and $Bytes[11] -eq 0x45) {
        $kept = New-Object System.Collections.Generic.List[byte]
        $pos = 12
        while ($pos + 8 -le $n) {
            $id = [System.Text.Encoding]::ASCII.GetString($Bytes, $pos, 4)
            $csize = ([int]$Bytes[$pos + 4]) + ([int]$Bytes[$pos + 5] * 256) +
                ([int]$Bytes[$pos + 6] * 65536) + ([int]$Bytes[$pos + 7] * 16777216)
            $payload = $pos + 8
            if ($csize -lt 0 -or $payload + $csize -gt $n) { break }
            $total = 8 + $csize + ($csize % 2)
            if ($pos + $total -gt $n) { $total = $n - $pos }
            if ($id -ne 'ID3 ' -and $id -ne 'id3 ') {
                for ($i = 0; $i -lt $total; $i++) { $kept.Add($Bytes[$pos + $i]) }
            }
            $pos += $total
        }
        $out = New-Object System.Collections.Generic.List[byte]
        foreach ($c in [System.Text.Encoding]::ASCII.GetBytes('RIFF')) { $out.Add($c) }
        $riffSize = [int]4 + $kept.Count
        $out.Add([byte]($riffSize -band 0xFF))
        $out.Add([byte](($riffSize -shr 8) -band 0xFF))
        $out.Add([byte](($riffSize -shr 16) -band 0xFF))
        $out.Add([byte](($riffSize -shr 24) -band 0xFF))
        foreach ($c in [System.Text.Encoding]::ASCII.GetBytes('WAVE')) { $out.Add($c) }
        foreach ($c in $kept) { $out.Add($c) }
        return [byte[]]$out.ToArray()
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
