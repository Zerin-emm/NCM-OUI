<a id="readme-top"></a>

<p align="center">
  <a href="https://github.com/Zerin-emm/NCM-OUI/graphs/contributors"><img src="https://img.shields.io/github/contributors/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="贡献者"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/network/members"><img src="https://img.shields.io/github/forks/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Forks"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/stargazers"><img src="https://img.shields.io/github/stars/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Stargazers"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/issues"><img src="https://img.shields.io/github/issues/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Issues"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/blob/main/LICENSE"><img src="https://img.shields.io/github/license/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="MIT 许可证"></a>
</p>


<div align="center">
  <a href="https://github.com/Zerin-emm/NCM-OUI">
    <img src="images/logo.png" alt="项目 Logo" width="80" height="80">
  </a>
  <h3 align="center">NCM-OUI</h3>
  <p align="center">
    把网易云音乐下载的 .ncm 文件在本地还原为可播放的 MP3 / FLAC / WAV，并自动写入音乐标签、封面与歌词。
    <br />
    中文 &middot; <a href="README.en.md">English</a>
  </p>
  <p align="center">
    查看网站（待补充）
  </p>
  <p align="center">
    <a href="https://example.com">查看演示</a>
    &middot;
    <a href="https://github.com/Zerin-emm/NCM-OUI/issues/new?labels=bug&template=bug-report---.md">报告 Bug</a>
    &middot;
    <a href="https://github.com/Zerin-emm/NCM-OUI/issues/new?labels=enhancement&template=feature-request---.md">请求新功能</a>
  </p>
</div>


<details>
  <summary>目录</summary>
  <ol>
    <li>
      <a href="#项目简介">项目简介</a>
      <ul>
        <li><a href="#技术栈">技术栈</a></li>
      </ul>
    </li>
    <li>
      <a href="#快速开始">快速开始</a>
      <ul>
        <li><a href="#环境要求">环境要求</a></li>
        <li><a href="#安装">安装</a></li>
      </ul>
    </li>
    <li><a href="#使用方法">使用方法</a></li>
    <li><a href="#构建与打包">构建与打包</a></li>
    <li><a href="#路线图">路线图</a></li>
    <li><a href="#参与贡献">参与贡献</a></li>
    <li><a href="#许可证">许可证</a></li>
    <li><a href="#联系方式">联系方式</a></li>
    <li><a href="#致谢">致谢</a></li>
  </ol>
</details>

## 项目简介

[![项目界面截图][product-screenshot]](images/screenshot.png)

NCM-OUI 是一款面向 Windows 的网易云音乐本地 NCM 转换工具，提供自绘 Fluent 风格的图形界面、命令行工具与公开 C API 动态库三个组件。全部逻辑以 C11 / C++17 从零实现，单文件即可运行，不依赖任何第三方运行时库。

**核心功能与亮点：**
* **本地解密与还原**：解析经典 NCM 容器，还原 MP3 / FLAC / WAV 原始音频负载，支持多线程批量转换、逐文件进度与中途取消。
* **标签与封面写入**：为 FLAC（VORBIS_COMMENT + PICTURE）、MP3（ID3v2.3/2.4）、WAV（ID3 块）写入标题、歌手、专辑、音轨、年份等标签；优先使用 NCM 内嵌封面，没有时联网获取网易云专辑封面（免登录）。
* **歌词处理**：优先读取同名 `.lrc`，本地缺失时联网查询网易云歌词，支持译文 / 音译时间轴合并、保存 `.lrc` 与内嵌歌词。
* **灵活的输出规划**：支持保持现状、保留输入目录结构、按歌手 / 专辑整理与自定义模板，三种命名格式，三种同名冲突策略（自动重命名 / 跳过 / 覆盖），可选附加导出独立封面、生成 M3U8 播放列表与清理源文件（保留 / 回收站 / 删除）。
* **三端复用一套核心**：`NCM-OUI.exe`（GUI）、`NCM-OUI-CLI.exe`（CLI）与 `NCM-OUI-Core.dll`（C ABI 动态库）共享同一份纯 C 核心；CLI 与 DLL 不读取任何本地配置文件。
* **轻量原生**：Win32 + Direct2D / DirectWrite 自绘界面，静态链接 CRT，主程序约 0.6 MB、发布包约 1 MB 以内；支持 Per-Monitor V2 DPI、浅色 / 深色主题、拖放、资源管理器右键菜单与单实例转交。

完整的功能契约与行为说明见 [docs/spec.md](docs/spec.md)。

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

### 技术栈

| 类别 | 技术 / 框架 | 用途说明 |
| --- | --- | --- |
| 语言 | C11（core / CLI / DLL）、C++17（GUI） | 核心逻辑与界面实现，禁用异常与 RTTI |
| 界面 | Win32 + Direct2D / DirectWrite | 自绘 Fluent 风格界面，无第三方 UI 框架 |
| 网络 | WinHTTP | 歌词查询、在线封面获取、GitHub 更新检查 |
| 内置模块 | AES-128-ECB、RC4、Base64、JSON 解析、ID3v2 / VORBIS_COMMENT / RIFF 写入 | NCM 解密、元数据解析与标签写入，无外部加密或解析库 |
| 构建 | CMake ≥ 3.21 + MSVC 2022（CMakePresets） | 静态 CRT、LTCG 优化构建 |
| 测试 | CTest + PowerShell 端到端脚本 | 单元测试、golden 对拍、CLI 端到端与 GUI 冒烟测试 |

* [![C][C-badge]][C-url]
* [![C++][Cpp-badge]][Cpp-url]
* [![Windows][Windows-badge]][Windows-url]

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 快速开始

### 环境要求

* 运行环境：Windows 10（1809 及以上）/ Windows 11，x64 架构；直接使用系统自带的 Direct2D、DirectWrite 与 WinHTTP，无需安装任何运行时。
* 构建环境（仅开发者需要）：Visual Studio 2022 Build Tools（MSVC v143 与 Windows SDK）以及 CMake ≥ 3.21。

### 安装

**方式一：下载发布包（推荐普通用户）**

1. 前往 [Releases 发布页](https://github.com/Zerin-emm/NCM-OUI/releases) 下载最新版本的 `NCM-OUI-v<版本>-win-x64.zip`。
2. 解压后直接双击 `NCM-OUI.exe` 启动图形界面；命令行用户可使用 `NCM-OUI-CLI.exe`，二次开发可引用 `NCM-OUI-Core.dll` 与 [include/ncm_oui_core.h](include/ncm_oui_core.h)。

**方式二：从源码构建（开发者）**

1. 克隆仓库
   ```sh
   git clone https://github.com/Zerin-emm/NCM-OUI.git
   cd NCM-OUI
   ```
2. 配置并构建（Release 预设，产物位于 `build/windows-release/Release/`）
   ```sh
   cmake --preset windows-release
   cmake --build --preset windows-release
   ```

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 使用方法

**图形界面（GUI）：**

1. 启动 `NCM-OUI.exe`，通过工具栏的「添加文件」「添加文件夹」「网易云目录」或直接拖入 `.ncm` 文件与文件夹加载待转换列表；也可以在资源管理器中右键 `.ncm` 文件，选择「通过 NCM-OUI转换」（需先在设置中勾选「添加至右键菜单」）。
2. 在列表中勾选需要转换的文件；点击底栏「转换设置」可调整保存目录、封面保存目录、目录结构、命名格式与模板、音乐标签 / 封面 / 歌词选项、同名冲突策略与源文件处理方式，并实时预览输出路径。
3. 点击「开始转换 (N)」查看逐文件状态与整体进度，转换中可随时取消；完成后可在行右键菜单中定位输出文件、定位源 `.ncm` 或打开输出目录。
4. 使用工具栏「导出封面」可只导出封面图片而不转换音频；未设置封面保存目录时每次询问，设置后不再询问。
5. 默认保存到系统「音乐」目录下的 `NCM Output` 文件夹。设置以「仅保存与默认不同的项」写入 `%APPDATA%\NCM-OUI\settings.json`；若程序目录存在 `config\location.txt` 则改用程序目录下的便携配置。

**命令行（CLI）：**

```sh
# 查看帮助与版本
NCM-OUI-CLI.exe --help
NCM-OUI-CLI.exe --version

# 批量转换到指定目录，并输出 JSON 结果
NCM-OUI-CLI.exe convert "D:\Music\CloudMusic" -o "D:\Music\NCM Output" --json

# 查看 NCM 容器信息 / 探测网易云下载目录
NCM-OUI-CLI.exe info sample.ncm
NCM-OUI-CLI.exe detect

# 单独导出封面（必须显式指定输出目录）
NCM-OUI-CLI.exe export-cover sample.ncm -o "D:\Covers"
```

常用参数：

| 参数 / 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `-o, --output DIR` | 系统「音乐」目录 `\NCM Output` | 输出目录（`export-cover` 必须显式指定） |
| `--threads N` | 自动（最多 4，且不超过 CPU 核数） | 并行转换线程数 |
| `--layout` | `current` | 目录结构：`current` / `source` / `artist-album` / `custom` |
| `--name-format` | `title-artist` | 命名格式：`title` / `title-artist` / `artist-title` |
| `--template TPL` | `{artist}/{album}/{track} - {title}` | 自定义命名模板（`--layout custom` 时生效） |
| `--conflict` | `rename` | 同名冲突：`rename` / `skip` / `overwrite` |
| `--source-cleanup` | `keep` | 源文件处理：`keep` / `trash` / `delete` |
| `--tags/--no-tags`、`--cover/--no-cover` | 开启 / 开启 | 写入音乐标签、写入音乐封面（内嵌到音频标签） |
| `--replace-existing` | 关闭 | 覆盖已有标签 / 封面 / 歌词 |
| `--save-lyrics`、`--embed-lyrics`、`--translation`、`--romanization` | 全关 | 保存 `.lrc`、内嵌歌词、翻译歌词、音译歌词 |
| `--export-cover`、`--playlist` | 全关 | 附加导出独立封面（与音频输出同目录同主名）、生成 M3U8 播放列表 |
| `--json`、`-q`、`-v`、`--log-file FILE` | — | 全局参数：JSON 输出、静默、详细输出、写入日志文件 |

关于封面与歌词的默认行为：**优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录）**；歌词**优先读取同名 `.lrc`；本地没有时联网查询网易云歌词（免登录）**。联网获取失败不会中断转换，会以 `WARN` 提示（GUI 顶部显示 `WARN` 提示 3 秒）。

**动态库（DLL）：**

`NCM-OUI-Core.dll` 导出 [include/ncm_oui_core.h](include/ncm_oui_core.h) 中的全部公开 C API（UTF-16 宽路径 + UTF-8 文本，显式分配与释放），可直接用于第三方程序集成；示例见 [tests/dll-demo.c](tests/dll-demo.c)。

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 构建与打包

```sh
# 配置与构建（Windows Release 预设）
cmake --preset windows-release
cmake --build --preset windows-release

# 运行全部测试（core 单元测试、golden 对拍、CLI 端到端、GUI 冒烟）
pwsh -File tests/run_tests.ps1

# 代码签名并生成发布包（dist/NCM-OUI-v<版本>-win-x64.zip 与 SHA256 校验文件）
pwsh -File tools/package.ps1
```

* 构建产物位于 `build/windows-release/Release/`：`NCM-OUI.exe`、`NCM-OUI-CLI.exe`、`NCM-OUI-Core.dll`。
* `tools/package.ps1` 会先构建（可加 `-SkipBuild`）、再使用本机代码签名证书为三个产物签名（可加 `-SkipSign`），随后把可执行文件、`LICENSE`、`README.md`、`README.en.md` 打包到 `dist/` 并生成 `.sha256` 校验文件。签名证书可通过 `-CertSubject`（默认 `CN=Zerin`）或 `-CertThumbprint` 指定；时间戳服务器不可用时会自动回退为不带时间戳的签名。

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 路线图

- [x] Phase 0：功能规格基线、字段映射与 Win32 + Direct2D 性能 PoC
- [x] Phase 1：纯 C11 核心（NCM 解析与解密、标签、封面、歌词、路径规划、会话线程池）
- [x] Phase 2：命令行工具与公开 C API 动态库
- [x] Phase 3：C++17 Win32 + Direct2D 自绘图形界面与系统集成
- [x] Phase 4：README、代码签名与 Release 发布包
- [ ] 后续：M4A / OGG 标签写入与更多便捷功能

完整的功能建议与已知问题请查看 [Issues](https://github.com/Zerin-emm/NCM-OUI/issues)。

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 参与贡献

欢迎为本项目做出贡献！无论是修复 Bug、提交新功能代码，还是完善文档，我们都**非常感谢**。

如果你有改进建议，可以 Fork 本仓库并提交 Pull Request，或者先提一个带有 "enhancement" 标签的 Issue。

1. Fork 本项目
2. 创建你的特性分支（`git checkout -b feature/AmazingFeature`）
3. 提交你的更改（`git commit -m 'Add some AmazingFeature'`）
4. 推送到该分支（`git push origin feature/AmazingFeature`）
5. 发起 Pull Request

### 主要贡献者：

<a href="https://github.com/Zerin-emm/NCM-OUI/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=Zerin-emm/NCM-OUI" alt="贡献者头像列表" />
</a>

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 许可证

本项目依据 MIT License 开源，详细信息请参阅 `LICENSE` 文件。

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 联系方式

Zerin-emm - [@Zerin-emm](https://github.com/Zerin-emm)

项目链接：[https://github.com/Zerin-emm/NCM-OUI](https://github.com/Zerin-emm/NCM-OUI)

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

## 致谢

* [Windows SDK（Direct2D / DirectWrite / WinHTTP）](https://developer.microsoft.com/windows/downloads/windows-sdk/) - 原生界面绘制与网络请求
* [Img Shields](https://shields.io) - README 徽章生成
* [contrib.rocks](https://contrib.rocks) - 贡献者头像展示
* [Best-README-Template](https://github.com/Zerin-emm/Best-README-Template) - README 模板

<p align="right">(<a href="#readme-top">返回顶部</a>)</p>

[product-screenshot]: images/screenshot.png
[C-badge]: https://img.shields.io/badge/C-C11-00599C?style=for-the-badge&logo=c&logoColor=white
[C-url]: https://en.wikipedia.org/wiki/C_%28programming_language%29
[Cpp-badge]: https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=cplusplus&logoColor=white
[Cpp-url]: https://isocpp.org/
[Windows-badge]: https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=for-the-badge&logo=windows&logoColor=white
[Windows-url]: https://www.microsoft.com/windows
