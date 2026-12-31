# 标签字段映射表（自研实现规格）

按公开格式规范实现；字段名以常见播放器兼容为准，行为对齐 Rust 版（golden 对拍）。

## 1. 逻辑字段 → 各容器键名

| 逻辑字段 | FLAC (Vorbis Comment) | MP3 / WAV (ID3v2) | 说明 |
|---|---|---|---|
| title | `TITLE` | `TIT2` | |
| artist | `ARTIST` | `TPE1` | 多歌手以 `/` 连接 |
| album | `ALBUM` | `TALB` | |
| album_artist | `ALBUMARTIST` | `TPE2` | 无则取 artist |
| track | `TRACKNUMBER` | `TRCK`（可带 `/tot`） | 仅写入 >0 |
| disk | `DISCNUMBER` | `TPOS`（可带 `/tot`） | 仅写入 >0 |
| year | `DATE` | `TDRC`（2.4）/`TYER`（2.3） | 4 位数字 |
| lyrics | `LYRICS` | `USLT` | 内嵌歌词文本 |

## 2. 封面

| 容器 | 结构 |
|---|---|
| FLAC | `PICTURE` metadata block：type=3 (CoverFront)、MIME（`image/png`/`image/jpeg`/`image/gif`/`image/bmp`）、description 空、宽高深 0、数据为原始字节 |
| MP3/WAV | ID3v2 `APIC`：encoding、MIME（Latin-1）、picture type=3、description 空、图片原始字节 |

`replace_existing=false` 且已有封面（任意 type）时不写入；写入前移除已有 CoverFront（type=3）。

## 3. 文本编码

- FLAC VORBIS_COMMENT：UTF-8（`key=value`，小端 `uint32le` 长度）。
- ID3v2 文本帧：2.3 用 UTF-16（BOM）或 ISO-8859-1；2.4 优先 UTF-8。写入中文时 2.3 用 UTF-16LE+BOM，2.4 用 UTF-8；读取时兼容 3 种编码。
- MP3 回写保持原有主版本（2.3/2.4）；无标签时新建 ID3v2.4（或 2.3，以 golden 对齐为准）。

## 4. 保留规则

- 写入标签时保留原有未涉及字段、未知帧与原有 padding 策略（重写文件时保持/生成足够 padding 供后续修改）。
- 不改动音频帧数据；FLAC 保留 STREAMINFO 与其他 metadata blocks；WAV 保留除 `ID3 ` 块外所有 RIFF 块。

## 5. 文件布局要点

- FLAC：`fLaC` → 依次 metadata block（最后一块 clear 最高位）→ 音频帧；重写时替换/新增 VORBIS_COMMENT 与 PICTURE。
- MP3：可选前置 ID3v2 → 音频帧 → 可选尾部 ID3v1（保留或按策略更新）；新 ID3v2 大小用 syncsafe 整数，帧大小 2.4 用 syncsafe、2.3 用 plain。
- WAV：`RIFF`/`WAVE` 块遍历；`ID3 ` 块承载 ID3v2 数据；重写时更新 RIFF 总长度。
