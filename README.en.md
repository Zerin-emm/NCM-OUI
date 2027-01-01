<a id="readme-top"></a>

<p align="center">
  <a href="https://github.com/Zerin-emm/NCM-OUI/graphs/contributors"><img src="https://img.shields.io/github/contributors/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Contributors"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/network/members"><img src="https://img.shields.io/github/forks/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Forks"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/stargazers"><img src="https://img.shields.io/github/stars/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Stargazers"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/issues"><img src="https://img.shields.io/github/issues/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="Issues"></a>
  <a href="https://github.com/Zerin-emm/NCM-OUI/blob/main/LICENSE"><img src="https://img.shields.io/github/license/Zerin-emm/NCM-OUI.svg?style=for-the-badge" alt="MIT License"></a>
</p>


<br />
<div align="center">
  <a href="https://github.com/Zerin-emm/NCM-OUI">
    <img src="images/logo.png" alt="Project Logo" width="80" height="80">
  </a>

  <h3 align="center">NCM-OUI</h3>

  <p align="center">
    Convert NetEase Cloud Music .ncm files into playable MP3 / FLAC / WAV locally, with music tags, covers and lyrics written automatically.
    <br />
    <a href="README.md">中文</a> &middot; English
  </p>
  <p align="center">
    Visit Website (TBD)
  </p>
  <p align="center">
    <a href="https://example.com">View Demo</a>
    &middot;
    <a href="https://github.com/Zerin-emm/NCM-OUI/issues/new?labels=bug&template=bug-report---.md">Report Bug</a>
    &middot;
    <a href="https://github.com/Zerin-emm/NCM-OUI/issues/new?labels=enhancement&template=feature-request---.md">Request Feature</a>
  </p>
</div>



<details>
  <summary>Table of Contents</summary>
  <ol>
    <li>
      <a href="#about-the-project">About The Project</a>
      <ul>
        <li><a href="#built-with">Built With</a></li>
      </ul>
    </li>
    <li>
      <a href="#getting-started">Getting Started</a>
      <ul>
        <li><a href="#prerequisites">Prerequisites</a></li>
        <li><a href="#installation">Installation</a></li>
      </ul>
    </li>
    <li><a href="#usage">Usage</a></li>
    <li><a href="#building-and-packaging">Building and Packaging</a></li>
    <li><a href="#roadmap">Roadmap</a></li>
    <li><a href="#contributing">Contributing</a></li>
    <li><a href="#license">License</a></li>
    <li><a href="#contact">Contact</a></li>
    <li><a href="#acknowledgments">Acknowledgments</a></li>
  </ol>
</details>



## About The Project

[![Product Screenshot][product-screenshot]](images/screenshot.png)

NCM-OUI is a local NetEase Cloud Music NCM converter for Windows, shipped as three components: a Fluent-style custom-drawn graphical interface, a command-line tool, and a public C API dynamic library. Everything is implemented from scratch in C11 / C++17, runs as a single executable, and requires no third-party runtime.

**Key Features:**
* **Local Decryption & Restoration**: Parses classic NCM containers and restores the original MP3 / FLAC / WAV audio payload, with multi-threaded batch conversion, per-file progress, and cancellation.
* **Tags & Covers**: Writes title, artist, album, track, year and other tags for FLAC (VORBIS_COMMENT + PICTURE), MP3 (ID3v2.3/2.4) and WAV (ID3 chunk). The embedded NCM cover is preferred; when absent, the NetEase Cloud album cover is fetched online (no login required).
* **Lyrics**: Prefers a local `.lrc` with the same name; falls back to online NetEase Cloud lyrics. Supports translation / romanization timeline merging, saving `.lrc`, and embedded lyrics.
* **Flexible Output Planning**: Keep current layout, preserve input directory structure, organize by artist / album, or use a custom template; three naming formats; three conflict policies (rename / skip / overwrite); optional standalone cover export, M3U8 playlist generation, and source cleanup (keep / recycle bin / delete).
* **One Core, Three Frontends**: `NCM-OUI.exe` (GUI), `NCM-OUI-CLI.exe` (CLI) and `NCM-OUI-Core.dll` (C ABI shared library) share the same pure C core; the CLI and DLL never read or write local configuration files.
* **Lightweight & Native**: Win32 + Direct2D / DirectWrite custom-drawn UI, statically linked CRT, a main executable around 0.6 MB and a release archive under 1 MB; supports Per-Monitor V2 DPI, light / dark themes, drag and drop, Explorer context menu, and single-instance forwarding.

See [docs/spec.md](docs/spec.md) for the complete functional specification.

<p align="right">(<a href="#readme-top">back to top</a>)</p>



### Built With

| Category | Technology / Framework | Purpose |
| --- | --- | --- |
| Languages | C11 (core / CLI / DLL), C++17 (GUI) | Core logic and user interface, exceptions and RTTI disabled |
| UI | Win32 + Direct2D / DirectWrite | Fluent-style custom-drawn interface without any third-party UI framework |
| Networking | WinHTTP | Lyrics lookup, online cover fetching, GitHub update check |
| Built-in Modules | AES-128-ECB, RC4, Base64, JSON parser, ID3v2 / VORBIS_COMMENT / RIFF writers | NCM decryption, metadata parsing and tag writing, no external crypto or parser libraries |
| Build | CMake ≥ 3.21 + MSVC 2022 (CMakePresets) | Static CRT, LTCG optimized builds |
| Testing | CTest + PowerShell end-to-end scripts | Unit tests, golden comparison, CLI end-to-end and GUI smoke tests |

* [![C][C-badge]][C-url]
* [![C++][Cpp-badge]][Cpp-url]
* [![Windows][Windows-badge]][Windows-url]

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Getting Started

### Prerequisites

* Runtime: Windows 10 (1809 or later) / Windows 11, x64. Uses the built-in Direct2D, DirectWrite and WinHTTP, so no runtime needs to be installed.
* Build environment (developers only): Visual Studio 2022 Build Tools (MSVC v143 and Windows SDK) and CMake ≥ 3.21.

### Installation

**Option 1: Prebuilt Package (Recommended for Users)**

1. Download the latest `NCM-OUI-v<version>-win-x64.zip` from the [Releases page](https://github.com/Zerin-emm/NCM-OUI/releases).
2. Extract the archive and launch `NCM-OUI.exe` for the GUI; use `NCM-OUI-CLI.exe` for the command line, or reference `NCM-OUI-Core.dll` together with [include/ncm_oui_core.h](include/ncm_oui_core.h) for integration.

**Option 2: Build from Source (For Developers)**

1. Clone the repository
   ```sh
   git clone https://github.com/Zerin-emm/NCM-OUI.git
   cd NCM-OUI
   ```
2. Configure and build (Release preset; artifacts are placed in `build/windows-release/Release/`)
   ```sh
   cmake --preset windows-release
   cmake --build --preset windows-release
   ```

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Usage

**For GUI software:**

1. Launch `NCM-OUI.exe` and load `.ncm` files or folders with "添加文件", "添加文件夹", "网易云目录" or by dragging them onto the window; you can also right-click a `.ncm` file in Explorer and choose "通过 NCM-OUI转换" (enable "添加至右键菜单" in Settings first).
2. Check the files to convert. Open "转换设置" in the footer to adjust the output folder, cover output folder, directory layout, naming format and template, tag / cover / lyrics options, conflict policy and source cleanup, with a live output path preview.
3. Click "开始转换 (N)" to watch per-file states and overall progress, and cancel at any time. After completion, the row context menu can reveal the output file, reveal the source `.ncm`, or open the output folder.
4. Use "导出封面" in the toolbar to export cover images only, without converting audio. If no cover output folder is configured, you are asked each time; once set, it is remembered.
5. Output defaults to the `NCM Output` folder inside the system Music folder. Settings are stored in `%APPDATA%\NCM-OUI\settings.json` as a minimal diff against the defaults; if `config\location.txt` exists next to the executable, a portable `config` folder is used instead.

**For CLI tools:**

```sh
# Show help and version
NCM-OUI-CLI.exe --help
NCM-OUI-CLI.exe --version

# Batch convert into a target folder and print JSON output
NCM-OUI-CLI.exe convert "D:\Music\CloudMusic" -o "D:\Music\NCM Output" --json

# Show NCM container information / detect the NetEase Cloud download folder
NCM-OUI-CLI.exe info sample.ncm
NCM-OUI-CLI.exe detect

# Export the cover only (an output folder must be given explicitly)
NCM-OUI-CLI.exe export-cover sample.ncm -o "D:\Covers"
```

Common options:

| Option / Flag | Default | Description |
| --- | --- | --- |
| `-o, --output DIR` | `NCM Output` under the system Music folder | Output directory (required for `export-cover`) |
| `--threads N` | Auto (up to 4 and no more than CPU cores) | Number of parallel conversion threads |
| `--layout` | `current` | Directory layout: `current` / `source` / `artist-album` / `custom` |
| `--name-format` | `title-artist` | Naming format: `title` / `title-artist` / `artist-title` |
| `--template TPL` | `{artist}/{album}/{track} - {title}` | Custom naming template (effective with `--layout custom`) |
| `--conflict` | `rename` | Conflict policy: `rename` / `skip` / `overwrite` |
| `--source-cleanup` | `keep` | Source handling: `keep` / `trash` / `delete` |
| `--tags/--no-tags`, `--cover/--no-cover` | On / On | Write music tags, write music cover (embedded in audio tags) |
| `--replace-existing` | Off | Overwrite existing tags / cover / lyrics |
| `--save-lyrics`, `--embed-lyrics`, `--translation`, `--romanization` | All off | Save `.lrc`, embed lyrics, translated lyrics, romanized lyrics |
| `--export-cover`, `--playlist` | All off | Additionally export a standalone cover (same folder and base name as audio), generate an M3U8 playlist |
| `--json`, `-q`, `-v`, `--log-file FILE` | — | Global flags: JSON output, quiet, verbose, write a log file |

Cover and lyrics defaults: **the embedded NCM cover is preferred; when absent, the NetEase Cloud album cover is fetched online (no login required)**; for lyrics, **a local `.lrc` with the same name is preferred; otherwise online NetEase Cloud lyrics are queried (no login required)**. A failed online lookup never aborts the conversion — it is reported as a `WARN` (shown as a top `WARN` toast for 3 seconds in the GUI).

**For the DLL:**

`NCM-OUI-Core.dll` exports the public C API declared in [include/ncm_oui_core.h](include/ncm_oui_core.h) (UTF-16 wide paths + UTF-8 text, explicit allocation and release), ready for third-party integration; see [tests/dll-demo.c](tests/dll-demo.c) for an example.

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Building and Packaging

```sh
# Configure and build (Windows Release preset)
cmake --preset windows-release
cmake --build --preset windows-release

# Run all tests (core unit tests, golden comparison, CLI end-to-end, GUI smoke)
pwsh -File tests/run_tests.ps1

# Code-sign and build the release package (dist/NCM-OUI-v<version>-win-x64.zip and SHA256 file)
pwsh -File tools/package.ps1
```

* Build artifacts are placed in `build/windows-release/Release/`: `NCM-OUI.exe`, `NCM-OUI-CLI.exe`, `NCM-OUI-Core.dll`.
* `tools/package.ps1` builds the project (skip with `-SkipBuild`), signs the three artifacts with the local code-signing certificate (skip with `-SkipSign`), then packages the executables, `LICENSE`, `README.md` and `README.en.md` into `dist/` and writes a `.sha256` checksum file. Select the certificate with `-CertSubject` (default `CN=Zerin`) or `-CertThumbprint`; if the timestamp server is unreachable, signing falls back to an untimestamped signature automatically.

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Roadmap

- [x] Phase 0: Functional specification baseline, field mapping, and Win32 + Direct2D performance PoC
- [x] Phase 1: Pure C11 core (NCM parsing and decryption, tags, cover, lyrics, path planning, session thread pool)
- [x] Phase 2: Command-line tool and public C API dynamic library
- [x] Phase 3: C++17 Win32 + Direct2D custom-drawn GUI and system integration
- [x] Phase 4: README, code signing and release package
- [ ] Later: M4A / OGG tag writing and more convenience features

See the [open issues](https://github.com/Zerin-emm/NCM-OUI/issues) for a full list of proposed features and known issues.

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Contributing

Contributions are welcome! Whether fixing bugs, adding features, or improving documentation, your help is **greatly appreciated**.

If you have a suggestion, fork the repo and open a pull request, or simply open an issue with the "enhancement" label.

1. Fork the Project
2. Create your Feature Branch (`git checkout -b feature/AmazingFeature`)
3. Commit your Changes (`git commit -m 'Add some AmazingFeature'`)
4. Push to the Branch (`git push origin feature/AmazingFeature`)
5. Open a Pull Request

### Top Contributors

<a href="https://github.com/Zerin-emm/NCM-OUI/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=Zerin-emm/NCM-OUI" alt="Contributors avatars" />
</a>

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## License

Distributed under the MIT License. See the `LICENSE` file for more information.

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Contact

Zerin-emm - [@Zerin-emm](https://github.com/Zerin-emm)

Project Link: [https://github.com/Zerin-emm/NCM-OUI](https://github.com/Zerin-emm/NCM-OUI)

<p align="right">(<a href="#readme-top">back to top</a>)</p>



## Acknowledgments

* [Windows SDK (Direct2D / DirectWrite / WinHTTP)](https://developer.microsoft.com/windows/downloads/windows-sdk/) - Native UI rendering and network requests
* [Img Shields](https://shields.io) - README badges
* [contrib.rocks](https://contrib.rocks) - Contributor avatars
* [Best-README-Template](https://github.com/Zerin-emm/Best-README-Template) - README template

<p align="right">(<a href="#readme-top">back to top</a>)</p>



[product-screenshot]: images/screenshot.png
[C-badge]: https://img.shields.io/badge/C-C11-00599C?style=for-the-badge&logo=c&logoColor=white
[C-url]: https://en.wikipedia.org/wiki/C_%28programming_language%29
[Cpp-badge]: https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=cplusplus&logoColor=white
[Cpp-url]: https://isocpp.org/
[Windows-badge]: https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=for-the-badge&logo=windows&logoColor=white
[Windows-url]: https://www.microsoft.com/windows
