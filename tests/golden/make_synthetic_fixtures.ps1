# 生成离线合成样本：用 ffmpeg 产出合法 FLAC / WAV 音频，再用 ncm_fixture_pack 按经典 NCM
# 容器格式封装为 .ncm（附带同名 .lrc），用于补齐多格式（FLAC/WAV）离线对拍覆盖。
# 容器构成对齐本地真实 NCM 样本统计（marker 01 70、key 区 128 字节、CRC32 校验头、无封面填充、
# 真实元数据字段集、FLAC 块序 STREAMINFO+SEEKTABLE+VORBIS_COMMENT+PADDING）。
# 用法：pwsh -File tests/golden/make_synthetic_fixtures.ps1 [-Pack <path>] [-Ffmpeg <path>]
param(
    [string]$Pack = (Join-Path $PSScriptRoot '..\..\build\windows-release\Release\ncm_fixture_pack.exe'),
    [string]$Ffmpeg = 'D:\Tools\FFmpeg\bin\ffmpeg.exe',
    [string]$FixturesDir = (Join-Path $PSScriptRoot '..\fixtures')
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Pack)) { throw "找不到 ncm_fixture_pack：$Pack（请先构建工程）" }
if (-not (Test-Path -LiteralPath $Ffmpeg)) {
    $cmd = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($cmd) { $Ffmpeg = $cmd.Source } else { throw "找不到 ffmpeg：$Ffmpeg" }
}
if (-not (Test-Path -LiteralPath $FixturesDir)) { throw "找不到样本目录：$FixturesDir" }

$work = Join-Path ([System.IO.Path]::GetTempPath()) ('ncm-synth-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null

try {
    # 封面：FLAC 样本用 JPEG（真实样本以 JPEG 为主），WAV 样本用 PNG
    $coverJpg = Join-Path $work 'cover.jpg'
    & $Ffmpeg -v error -f lavfi -i 'color=c=0x336699:s=64x64' -frames:v 1 -q:v 5 -y $coverJpg
    if ($LASTEXITCODE -ne 0) { throw '生成 JPEG 封面失败' }
    $coverPng = Join-Path $work 'cover.png'
    & $Ffmpeg -v error -f lavfi -i 'color=c=0x6699cc:s=64x64' -frames:v 1 -y $coverPng
    if ($LASTEXITCODE -ne 0) { throw '生成 PNG 封面失败' }

    # FLAC：1.2 秒 440Hz 正弦波，源内自带 VORBIS_COMMENT 标签（与真实 NCM 内 FLAC 一致）
    $flac = Join-Path $work 'tone.flac'
    & $Ffmpeg -v error -f lavfi -i 'sine=frequency=440:duration=1.2:sample_rate=8000' -ac 1 `
        -c:a flac -metadata 'title=潮汐练习曲' -metadata 'artist=合成乐师' -metadata 'album=离线样本集' `
        -y $flac
    if ($LASTEXITCODE -ne 0) { throw '生成 FLAC 音频失败' }

    # WAV：1.0 秒 523Hz 正弦波
    $wav = Join-Path $work 'tone.wav'
    & $Ffmpeg -v error -f lavfi -i 'sine=frequency=523:duration=1.0:sample_rate=8000' -ac 1 -c:a pcm_s16le -y $wav
    if ($LASTEXITCODE -ne 0) { throw '生成 WAV 音频失败' }

    # 无封面样本用 FLAC：1.5 秒 330Hz 正弦波，源内自带 VORBIS_COMMENT 标签
    $breezeFlac = Join-Path $work 'breeze.flac'
    & $Ffmpeg -v error -f lavfi -i 'sine=frequency=330:duration=1.5:sample_rate=8000' -ac 1 `
        -c:a flac -metadata 'title=微风练习' -metadata 'artist=合成乐师' -metadata 'album=离线样本集' `
        -y $breezeFlac
    if ($LASTEXITCODE -ne 0) { throw '生成无封面 FLAC 音频失败' }

    $samples = @(
        @{
            name  = '潮汐练习曲 - 合成乐师'
            audio = $flac
            cover = $coverJpg
            lrc   = "[00:00.000]潮汐练习曲`n[00:00.600]离线合成的 FLAC 样本歌词`n"
            json  = '{"musicId":"900001","musicName":"潮汐练习曲","artist":[["合成乐师","9000001"]],"albumId":"910001","album":"离线样本集","albumPicDocId":"910001","albumPic":"https://p1.music.126.net/fixture/910001.jpg","bitrate":999000,"mp3DocId":"00000000000000000000000000000001","duration":1200,"mvId":"","alias":[],"transNames":[],"format":"flac","fee":0,"volumeDelta":0,"privilege":{"flag":0}}'
        },
        @{
            name  = '海边白噪 - 合成乐师'
            audio = $wav
            cover = $coverPng
            lrc   = "[00:00.000]海边白噪`n[00:00.500]离线合成的 WAV 样本歌词`n"
            json  = '{"musicId":"900002","musicName":"海边白噪","artist":[["合成乐师","9000001"]],"albumId":"910001","album":"离线样本集","albumPicDocId":"910001","albumPic":"https://p1.music.126.net/fixture/910001.jpg","bitrate":128000,"mp3DocId":"00000000000000000000000000000002","duration":1000,"mvId":"","alias":[],"transNames":[],"format":"wav","fee":0,"volumeDelta":0,"privilege":{"flag":0}}'
        },
        @{
            # 无封面变体：cover_size = frame_size = 0，用于覆盖无内嵌封面的解析与转换路径
            name  = '微风练习 - 合成乐师'
            audio = $breezeFlac
            cover = $null
            lrc   = "[00:00.000]微风练习`n[00:00.750]离线合成的无封面样本歌词`n"
            json  = '{"musicId":"900003","musicName":"微风练习","artist":[["合成乐师","9000001"]],"albumId":"910001","album":"离线样本集","albumPicDocId":"910001","albumPic":"https://p1.music.126.net/fixture/910001.jpg","bitrate":999000,"mp3DocId":"00000000000000000000000000000003","duration":1500,"mvId":"","alias":[],"transNames":[],"format":"flac","fee":0,"volumeDelta":0,"privilege":{"flag":0}}'
        }
    )

    foreach ($sample in $samples) {
        $metaPath = Join-Path $work 'meta.json'
        Set-Content -LiteralPath $metaPath -Value $sample.json -Encoding utf8NoBOM
        $ncmPath = Join-Path $FixturesDir ($sample.name + '.ncm')
        if ($sample.cover) {
            & $Pack $ncmPath $sample.audio $metaPath $sample.cover
        }
        else {
            & $Pack $ncmPath $sample.audio $metaPath
        }
        if ($LASTEXITCODE -ne 0) { throw "打包失败：$($sample.name)" }
        $lrcPath = Join-Path $FixturesDir ($sample.name + '.lrc')
        Set-Content -LiteralPath $lrcPath -Value $sample.lrc -Encoding utf8NoBOM -NoNewline
        Write-Host ("已生成：{0}（{1} 字节）" -f (Split-Path $ncmPath -Leaf), (Get-Item -LiteralPath $ncmPath).Length)
    }
}
finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}
Write-Host '合成样本生成完成'
