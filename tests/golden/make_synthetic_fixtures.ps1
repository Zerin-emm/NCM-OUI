# 生成离线合成样本：用 ffmpeg 产出合法 FLAC / WAV 音频，再用 ncm_fixture_pack 按经典 NCM
# 容器格式封装为 .ncm（附带同名 .lrc），用于补齐多格式（FLAC/WAV）离线对拍覆盖。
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
    # 封面：64x64 纯色 PNG
    $cover = Join-Path $work 'cover.png'
    & $Ffmpeg -v error -f lavfi -i 'color=c=0x336699:s=64x64' -frames:v 1 -y $cover
    if ($LASTEXITCODE -ne 0) { throw '生成封面 PNG 失败' }

    # FLAC：1.2 秒 440Hz 正弦波
    $flac = Join-Path $work 'tone.flac'
    & $Ffmpeg -v error -f lavfi -i 'sine=frequency=440:duration=1.2:sample_rate=8000' -ac 1 -c:a flac -y $flac
    if ($LASTEXITCODE -ne 0) { throw '生成 FLAC 音频失败' }

    # WAV：1.0 秒 523Hz 正弦波
    $wav = Join-Path $work 'tone.wav'
    & $Ffmpeg -v error -f lavfi -i 'sine=frequency=523:duration=1.0:sample_rate=8000' -ac 1 -c:a pcm_s16le -y $wav
    if ($LASTEXITCODE -ne 0) { throw '生成 WAV 音频失败' }

    $samples = @(
        @{
            name  = '潮汐练习曲 - 合成乐师'
            audio = $flac
            lrc   = "[00:00.000]潮汐练习曲`n[00:00.600]离线合成的 FLAC 样本歌词`n"
            json  = '{"musicName":"潮汐练习曲","artist":[["合成乐师",1]],"album":"离线样本集","format":"flac","musicId":"900001","albumId":"910001","trackNumber":1,"discNumber":1,"duration":1200,"year":"2024"}'
        },
        @{
            name  = '海边白噪 - 合成乐师'
            audio = $wav
            lrc   = "[00:00.000]海边白噪`n[00:00.500]离线合成的 WAV 样本歌词`n"
            json  = '{"musicName":"海边白噪","artist":[["合成乐师",1]],"album":"离线样本集","format":"wav","musicId":"900002","albumId":"910001","trackNumber":2,"discNumber":1,"duration":1000,"year":"2024"}'
        }
    )

    foreach ($sample in $samples) {
        $metaPath = Join-Path $work 'meta.json'
        Set-Content -LiteralPath $metaPath -Value $sample.json -Encoding utf8NoBOM
        $ncmPath = Join-Path $FixturesDir ($sample.name + '.ncm')
        & $Pack $ncmPath $sample.audio $metaPath $cover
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
