# NCM-OUI 功能规格基线（Phase 0）

本文件是 C 重写版的唯一功能契约，逐项对齐本地 Rust 版（`ncm-breaker-egui`，仅作参考与对拍基准，不再发布）。
实现遵循公开格式规范（FLAC / ID3v2.3·2.4 / RIFF 等），不参考 ncmdump 源码。

语言约定：`core` / `cli` / `dll` 为纯 C11；`gui` 为 C++17（Direct2D / DirectWrite 官方头文件仅支持 C++，禁用异常与 RTTI、静态 CRT）。
版本号：全新起算 `0.2.0`（当前 `0.2.1`）。

Phase 0 体积/内存基线（Win32 + Direct2D/DirectWrite PoC，960×640、1002 行虚拟表格）：
- exe 156.5 KB（zip 84.8 KB）；首帧 159 ms；
- 工作集 44.8 MB、私有字节 55.7 MB（对比 Rust/egui 版空窗：工作集 161.6 MB、私有字节 158.8 MB）；
- 目标：GUI ≤ 1.5 MB、CLI ≤ 500 KB、zip ≤ 1 MB、空窗工作集 ≤ 60 MB。

## 1. 配置策略

- **CLI / DLL**：不读取、不依赖任何本地配置文件。以内置默认配置为起点，只有调用端显式指定的参数/字段覆盖对应项，其余保持默认。
- **GUI**：唯一读写 `settings.json` 的组件；默认 `%APPDATA%\NCM-OUI\settings.json`，若程序目录存在 `config\location.txt`（内容 `portable`）则使用程序目录 `config\settings.json`。配置文件仅保存与内置默认不同的设置项：用户把某项改回默认值时从文件删除该键；缺失键加载时按内置默认处理；无旧版本兼容负担。GUI 界面设置（主题等）与转换选项统一按此规则。

### 1.1 内置默认配置（`ncm_options_default`）

| 字段 | 默认值 |
|---|---|
| tags / cover | true / true（写入音乐标签 / 写入音乐封面：内嵌） |
| enrich / replace_existing | false / false |
| save_lyrics / embed_lyrics / translation / romanization | false（全关） |
| export_cover / playlist | false（全关；导出独立封面为附加项） |
| cover_output_dir | 空（仅用于独立「导出封面」；GUI 未设置时每次询问，CLI 独立导出必须显式指定输出目录） |
| name_format | `title-artist`（歌曲名-歌手） |
| layout | `current`（保持原目录结构） |
| template | `{artist}/{album}/{track} - {title}` |
| conflict | `rename` |
| source_cleanup | `keep` |
| 输出目录 | 系统「音乐」目录（注册表 My Music，失败回退 `%USERPROFILE%\Music`）`\NCM Output` |

### 1.2 命名与布局

- 命名格式三种：`title`（歌曲名）、`title-artist`（歌曲名-歌手）、`artist-title`（歌手-歌曲名）；另支持自定义模板 `template`。
- 布局：`current`（保持现状，不保留源子目录，默认）、`source`（保留输入目录结构）、`artist-album`（按歌手/专辑整理）、`playlist`（按歌单整理）、`custom`（自定义模板）。
- 文件名清洗：非法字符替换、去除首尾空白与点、保留合法 UTF-8 字符（含表情符号）、长度限制、空名回退。

### 1.3 冲突与提交

- 冲突策略：`rename`（自动追加序号）、`skip`（跳过）、`overwrite`（覆盖）。
- 所有输出先在目标目录写临时文件，完成（含标签、封面、歌词）后原子替换提交；失败清理临时文件，保留已有输出与源文件。
- 附加文件（`.lrc`、封面图、M3U8）参与同名冲突处理。

### 1.4 标签、封面、歌词

- 标签字段：title、artist、album、album_artist、track、disk、year、lyrics；`replace_existing=false` 时仅在原字段为空时写入。
- 封面：PNG/JPEG/GIF/BMP 原始字节内嵌（CoverFront），已有封面且 `replace_existing=false` 时保留。
- 写入音乐封面（`cover`）：把封面内嵌到音频标签；显式关闭（`--no-cover`）时不内嵌，联网获取的封面同样不内嵌。
- 导出独立封面（`export_cover`）：附加动作，额外另存图片；转换时与音频输出同目录、同主文件名（跟随目录结构与命名格式），扩展名按图片实际格式（`.jpg`/`.png`/…）。
- 在线封面获取（自动行为，无开关）：NCM 无内嵌封面且需要封面（内嵌或导出）时联网获取——优先下载元数据 `albumPic` 地址（http 自动升级为 https），失败或缺失时回退网易云公开歌曲详情接口 `https://music.163.com/api/song/detail?id={id}&ids=[{id}]` 取 `album.picUrl` 再下载；仅接受 PNG/JPEG；失败不中断转换，追加 WARN「在线封面获取失败：…」；CLI/DLL 在整批转换结束后输出 WARN，GUI 顶部 toast 显示 `WARN` 前缀 3 秒自动消失（ERROR 同理）。三端说明文案：优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录）。
- 独立「导出封面」操作（不转换音频）：读取 NCM 内嵌封面导出，无内嵌封面时同样自动联网获取，失败则该任务报错；输出目录——GUI 未设置「封面保存目录」时每次询问、设置后不再询问，CLI 必须显式指定 `-o/--output` 否则报错，DLL 由调用方传入；导出相对路径按当前目录结构与命名格式生成。
- 已删除「按专辑合并封面」选项（`album_cover` / `--album-cover`）。
- 首期写标签格式：FLAC（VORBIS_COMMENT + PICTURE）、MP3（ID3v2.3/2.4）、WAV（`ID3 ` 块）；M4A/OGG 首期跳过标签写入并给出 warning。
- 歌词：本地同名 `.lrc` 优先；缺失或启用译文/音译时请求网易云公开接口 `https://music.163.com/api/song/lyric?id={id}&lv=-1&kv=-1&tv=-1&rv=-1`；支持译文/音译时间轴合并、纯音乐/无歌词判定；可保存 `.lrc` 与内嵌歌词（`ItemKey::Lyrics`）。
- 源文件处理：`keep`（保留）、`trash`（回收站）、`delete`（删除），仅在输出提交成功后执行。

### 1.5 探测与更新检查

- 网易云下载目录探测：读取 `%LOCALAPPDATA%\NetEase\CloudMusic\Library\library.dat`（SQLite，`track` 表）中 `.ncm` 路径反推目录；失败回退 `conf/setting*` 配置与默认目录。
- 更新检查：WinHTTP 请求 `https://api.github.com/repos/Zerin-emm/NCM-OUI/releases/latest`（Header：`Accept: application/vnd.github+json`、`X-GitHub-Api-Version: 2022-11-28`），比较 tag 版本。

## 2. CLI 契约（NCM-OUI-CLI.exe）

- 子命令：`convert PATH...`、`info PATH...`、`export-cover PATH...`、`detect`、`config show|path`。
- `config show` 展示内置默认配置（`config_file: null`，含默认输出目录与全部选项）；`config path` 说明 CLI 不读取本地配置文件（无配置文件路径）。CLI 不读写任何本地配置文件。
- `convert` 参数：`-o/--output DIR`（缺省为系统「音乐」目录 `\NCM Output`）、`--threads N`、`--layout`（current|source|artist-album|playlist|custom）、`--template TPL`、`--name-format`（title|title-artist|artist-title）、`--conflict`（rename|skip|overwrite）、`--source-cleanup`（keep|trash|delete）、`--tags/--no-tags`、`--cover/--no-cover`（写入音乐封面：内嵌）、`--replace-existing/--no-replace-existing`、`--save-lyrics/--no-save-lyrics`、`--embed-lyrics/--no-embed-lyrics`、`--translation/--no-translation`、`--romanization/--no-romanization`、`--export-cover/--no-export-cover`（附加导出独立封面：与音频输出同目录同主名）、`--playlist/--no-playlist`、`--dry-run`。已删除 `--album-cover`。
- `export-cover` 参数：必须显式指定 `-o/--output DIR`（未指定则退出码 2 且 stderr 输出 `ERROR: 导出封面必须指定输出目录（-o/--output DIR）`）；可选 `--layout`、`--template`、`--name-format`、`--conflict`。无内嵌封面时自动联网获取，失败则该项失败。
- 全局参数（可出现在子命令前后）：`--json`、`-q/--quiet`、`-v/--verbose`、`--log-file FILE`、`--version`、`--help`（含各子命令 `--help`）。
- 输出：stdout 结果（人类可读或 `--json` 单对象）；stderr 进度/警告/错误。`--json` 时 stdout 仅含 JSON（字段：`tool/version/command/output_dir/dry_run/cancelled/total/success/skipped/failed/unsupported/planned/duration_ms/playlist/warning/items`，item 为 `source/state/output/message`；`state` 取值 done/skipped/failed/cancelled/unsupported/planned）。
- 错误/警告前缀：stderr `ERROR: ...`、`WARN: ...`；转换中的 WARN（如联网封面失败）写入 item 的 `message`（文本与 JSON 均有），并在批结束时以 `WARN` 输出。
- 退出码：0 全部成功；1 存在失败或不支持项；2 参数/路径错误；3 无输入或无可用项；4 输出目录/配置校验失败；130 用户中断（Ctrl+C）。
- 日志：默认不写日志文件；`--log-file FILE` 写入 UTF-8 带时间戳日志（命令启动、扫描、每项结果、结束汇总）；`-v` 增加 stderr 诊断。
- 控制台 UTF-8 输出，管道重定向无 `\r` 刷新字符。

## 3. DLL 契约（NCM-OUI-Core.dll）

导出 `include/ncm_oui_core.h` 全部公开 C API（C ABI，UTF-16 宽路径 + UTF-8 文本，显式分配/释放）。导入库 `NCM-OUI-Core.lib`；调用方定义 `NCM_OUI_USE_DLL`（`dllimport`），DLL 自身定义 `NCM_OUI_BUILD_DLL`（`dllexport`），静态库使用无需任何宏。

```c
void ncm_options_default(ncm_options *options);
int  ncm_task_fill_meta(const wchar_t *source, char **out_format,
                        unsigned long long *out_audio_size, ncm_track_meta *out_meta,
                        char *err, size_t err_cap);
int  ncm_convert_one(const ncm_task *task, const ncm_options *options,
                     const wchar_t *output_directory, ncm_cancel_check cancelled,
                     void *cancel_user, ncm_progress_cb progress, void *progress_user,
                     ncm_result *out, char *err, size_t err_cap);
int  ncm_convert_file(const wchar_t *source, const wchar_t *output_directory,
                      const ncm_options *options, ncm_result *out, char *err, size_t err_cap);
int  ncm_export_cover_only(const wchar_t *source, const ncm_track_meta *metadata,
                           const ncm_options *options, const wchar_t *output_directory,
                           unsigned index, const wchar_t *input_root, wchar_t **out_path,
                           char *err, size_t err_cap);
int  ncm_collect_files(const wchar_t *const *roots, size_t root_count, ncm_file_list *out);
void ncm_file_list_free(ncm_file_list *list);
ncm_session *ncm_session_start(const ncm_task *tasks, size_t count, const wchar_t *output_dir,
                               const ncm_options *options, int threads, char *err, size_t err_cap);
int  ncm_session_poll(ncm_session *session, ncm_event *out, int timeout_ms);
void ncm_session_cancel(ncm_session *session);
void ncm_session_destroy(ncm_session *session);
void ncm_event_free(ncm_event *event);
void ncm_track_meta_free(ncm_track_meta *meta);
void ncm_result_free(ncm_result *result);
void ncm_warnings_list_free(ncm_warnings_list *warnings);
void ncm_set_log_callback(ncm_log_cb callback, void *user);
void ncm_free(void *ptr);
```

- 不读取本地配置；调用方 `ncm_options_default()` 后按需改字段即完成覆盖。
- 不写日志文件；日志通过 `ncm_set_log_callback` 或结果 `warnings` 数组返回。
- 单文件便捷接口 `ncm_convert_file` 自动读取 NCM 元数据（以源文件所在目录为输入根、序号 1）并转换。
- 独立导出封面 `ncm_export_cover_only` 必须提供非空输出目录（否则失败，err「必须指定封面输出目录」）；无内嵌封面时自动联网获取，失败返回 -1。
- 批量转换流程：`ncm_collect_files` 扫描 → `ncm_task_fill_meta` 填任务元数据 → `ncm_session_start` / `ncm_session_poll` / `ncm_session_cancel` / `ncm_session_destroy`。
- 示例与冒烟：`tests/dll-demo.c`（ctest `dll_demo`）。

## 4. GUI 契约（NCM-OUI.exe，Win32 + Direct2D/DirectWrite 自绘）

- 窗口：默认 960×640，最小 880×580，创建前居中，Per-Monitor V2 DPI；浅/深主题跟随系统或由设置覆盖；强调色 `#60CDFF`（黑前景），四边距 20，卡片圆角，顶部/底部分割线。
- 顶部：导航仅「本地转换」标签 + 右侧设置（滑杆图标）与关于（感叹号）图标按钮（悬停 tooltip）。
- 工具栏：添加文件、添加文件夹、网易云目录、批量选择、筛选框、导出封面、移除所选、清空。
- 空状态与文件表格：表头排序；行复选框与全选（三态，筛选下只作用于可见项，取消全选清除隐藏项）；列：复选框、文件（自适应像素省略）、容器类型（112px；有 UnsupportedVariant 时 157px）、状态徽章（128px）；列表裁剪在圆角卡片内；1002+ 行虚拟滚动；行右键：定位输出文件、定位源 NCM 文件、打开输出目录、从列表移除（禁用项不可点，后两项之间有分隔线）。
- 底栏：保存到 + 路径（字符省略，悬停 tooltip 显示完整路径）+「更改目录」+「打开目录」+「转换设置」+ 右侧「开始转换 (N)」；转换中隐藏「打开目录」「转换设置」、「更改目录」位置固定不动，显示「取消」+ 进度条 + 「已完成 N/M 个文件」；结束后恢复显示与「已选 … / 完成 …」摘要。
- 文本输入与提示：筛选框与命名模板输入框支持光标定位、选区（Shift+方向键 / 鼠标拖选 / 双击选词 / Ctrl+A）、复制剪切粘贴、长文本水平滚动、输入法内联预编辑与候选窗定位；Tab/Shift+Tab 在可交互控件间遍历键盘焦点、空格/回车激活；按钮、图标、路径、文件名与字段等提供悬停 tooltip；主题「跟随系统」在 `WM_SETTINGCHANGE` 之外由定时器兜底检测系统主题变化。
- 弹窗：转换设置（全套选项、命名格式下拉与预览；封面区：写入音乐封面 / 导出独立封面，附说明「优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录）」；歌词区：保存/内嵌/翻译/音译）；设置（程序主题：跟随系统/浅色/深色；添加至右键菜单复选框）；关于（4 行信息卡：开源许可/运行环境/数据目录/版本状态，检查更新状态机）。
- 目录默认：歌曲保存目录缺省为系统「音乐」目录 `\NCM Output`；手动设置后写入配置覆盖默认。封面保存目录缺省不写入配置，独立「导出封面」时每次询问；设置后写入配置、不再询问。
- 系统集成：`HKCU\Software\Classes\.ncm\shell\NCMOUI.Convert` 传统 verb（名称「通过 NCM-OUI转换」、图标、`MultiSelectModel=Player`）；单实例命名管道（已运行时前置并转交文件）；命令行传入 ncm 路径启动加载；`IFileDialog` 文件/目录选择；打开输出目录；回收站清理。
- 拖放/右键菜单/单实例均不弹控制台窗口。
- 自检开关（供自动化冒烟与测试隔离，不影响普通启动）：`--selftest [--convert] [--out FILE] [--config DIR] [路径...]`，隐藏窗口执行扫描（可选转换）后写出报告（`ok/reason/entries/done/skipped/failed/unsupported`）并退出（0 通过；3 无条目；1 失败/超时）；`--config DIR` 等价于设置环境变量 `NCM_OUI_CONFIG_DIR`，用于覆盖配置目录（便携/隔离测试）。

## 5. 日志策略

- GUI：写入配置目录 `app.log`、`error.log`（脱敏，追加写）。
- CLI：默认仅 stderr；`--log-file` 写文件。
- DLL：`ncm_set_log_callback`；默认无输出。

## 6. 提交信息规范

`<type>: <中文具体描述>`，`type` 为英文（feat / fix / style / refactor / docs / test / chore / build），英文冒号 + 一个空格，后接中文说明。
例：`style: 将顶部 5 个徽章改为居中等距排列并清理冗余引用`

## 7. 测试要求

- 统一入口：`tests/run_tests.ps1` → 构建 → ctest（`core_tests`、`dll_demo`）→ golden 对拍（`tests/compare.ps1`）→ CLI e2e（`tests/cli_tests.ps1`）→ GUI 冒烟（`tests/gui_tests.ps1`）；可 `-SkipBuild` / `-SkipGolden` / `-SkipCli` / `-SkipGui`。
- 单元测试（core）：`ncm_core_tests` 覆盖 AES/RC4/base64、JSON、NCM 解析与解密、标签（FLAC/ID3v2/WAV）、规划与冲突、歌词（本地 + 在线 mock）、探测、更新检查（mock）、转换、会话与在线封面（路由 mock）。
- golden 对拍：`tests/fixtures` 共 6 个样本（3 个真实 MP3 + 3 个离线合成 FLAC/WAV/无封面 FLAC，合成容器构成对齐本地真实 NCM 统计）；Rust 旧版 CLI 生成 `tests/golden/golden.json`；比对 audio/tagged/broken 三场景的退出码、文件名集合、音频负载 SHA256（MP3 去 ID3v2、FLAC 去 metadata blocks、WAV 去 ID3 chunk）、`.lrc`/`.m3u8` 文本并交叉校验标签写入未改变音频负载。
- CLI e2e（`tests/cli_tests.ps1`）：版本/帮助、参数错误（未知选项/子命令/不存在路径 2、空目录 3、非法模板 4）、坏文件 1、`--dry-run`、`--json` 解析与无 `\r`、冲突 skip、参数覆盖（`--no-cover --export-cover --save-lyrics --name-format title`）、`export-cover`（缺 `-o` 报错 2、导出成功、路径/空目录错误）、`info`/`detect`/`config`、`-q`、`--log-file`。Ctrl+C（130）需真实控制台手工验证。
- DLL demo：`tests/dll-demo.c`（ctest `dll_demo`）覆盖 `ncm_options_default`、`ncm_convert_file`、`ncm_collect_files` + `ncm_task_fill_meta` + 批量会话事件。
- GUI 冒烟（`tests/gui_tests.ps1`）：通过 `--selftest` 无交互验证样本目录扫描（7 条目、1 不支持）、转换（6 成功且 FLAC/WAV/MP3 产物齐全）、配置文件加载与自定义模板命名（`{title}` 生效）、空目录退出码 3。
- GUI 人工验证：窗口截图对照现版逐屏；1002 文件批量；浅色/深色主题与下拉切换；右键菜单/单实例转交/拖放；体积与空窗内存达标（GUI ≤1.5MB、CLI ≤500KB、zip ≤1MB、空窗 WorkSet ≤60MB）。
