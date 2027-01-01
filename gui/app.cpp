// NCM-OUI GUI 逻辑：窗口过程、动作分发、扫描 / 转换 / 导出封面 / 更新检查线程。
#include "app_internal.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <ole2.h>
#include <imm.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace {

const wchar_t *const kMenuVerbKey = L"Software\\Classes\\.ncm\\shell\\NCMOUI.Convert";
const wchar_t *const kRepoUrl = L"https://github.com/Zerin-emm/NCM-OUI";

const ComboItem kLayoutItems[] = {
    {0, L"保持现状"},
    {1, L"保留输入目录结构"},
    {2, L"按歌手 / 专辑整理"},
    {4, L"自定义模板"},
};
const ComboItem kNameItems[] = {
    {0, L"歌曲名"},
    {1, L"歌曲名-歌手"},
    {2, L"歌手-歌曲名"},
};
const ComboItem kConflictItems[] = {
    {0, L"自动重命名"},
    {1, L"跳过已存在"},
    {2, L"覆盖已有文件"},
};
const ComboItem kCleanupItems[] = {
    {0, L"保留原 NCM 文件"},
    {1, L"移入系统回收站"},
    {2, L"直接删除原文件"},
};
const ComboItem kThemeItems[] = {
    {0, L"跟随系统"},
    {1, L"浅色"},
    {2, L"深色"},
};

std::wstring lower_copy(std::wstring s)
{
    for (auto &c : s) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    }
    return s;
}

const Region *hit_region(const Ui &ui, float x, float y)
{
    for (auto it = ui.regions.rbegin(); it != ui.regions.rend(); ++it) {
        if (it->rect.contains(x, y)) return &*it;
    }
    return nullptr;
}

bool system_prefers_dark()
{
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    DWORD value = 1, size = sizeof(value), type = 0;
    bool dark = false;
    if (RegQueryValueExW(key, L"AppsUseLightTheme", NULL, &type, (LPBYTE)&value, &size) == ERROR_SUCCESS &&
        type == REG_DWORD)
        dark = (value == 0);
    RegCloseKey(key);
    return dark;
}

std::wstring reg_error_text(LONG status)
{
    wchar_t buf[64];
    swprintf(buf, 64, L"注册表错误码 0x%08X", (unsigned)status);
    return buf;
}

std::wstring win_error_text(DWORD code)
{
    wchar_t *buf = nullptr;
    const DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                         FORMAT_MESSAGE_IGNORE_INSERTS,
                                     NULL, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&buf, 0,
                                     NULL);
    std::wstring text;
    if (len && buf) {
        text.assign(buf, len);
        while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' '))
            text.pop_back();
    }
    if (buf) LocalFree(buf);
    if (text.empty()) {
        wchar_t fallback[64];
        swprintf(fallback, 64, L"错误码 0x%08X", (unsigned)code);
        text = fallback;
    }
    return text;
}

bool shell_menu_registered()
{
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kMenuVerbKey, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        RegCloseKey(key);
        return true;
    }
    return false;
}

LONG set_reg_sz(HKEY key, const wchar_t *name, const std::wstring &value)
{
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE *)value.c_str(),
                          (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}

bool shell_menu_register(std::wstring &err)
{
    wchar_t exe[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH * 2);
    if (len == 0) {
        const DWORD code = GetLastError();
        err = L"无法获取程序路径：" + win_error_text(code) + L" (os error " + std::to_wstring(code) + L")";
        return false;
    }
    HKEY verb = NULL;
    LONG status = RegCreateKeyExW(HKEY_CURRENT_USER, kMenuVerbKey, 0, NULL, 0, KEY_WRITE | KEY_READ,
                                  NULL, &verb, NULL);
    if (status != ERROR_SUCCESS) {
        err = L"无法创建右键菜单注册表项：" + reg_error_text(status);
        return false;
    }
    DWORD failed = ERROR_SUCCESS;
    failed |= (DWORD)set_reg_sz(verb, NULL, L"通过 NCM-OUI转换");
    failed |= (DWORD)set_reg_sz(verb, L"Icon", std::wstring(L"\"") + exe + L"\",0");
    failed |= (DWORD)set_reg_sz(verb, L"MultiSelectModel", L"Player");
    HKEY command = NULL;
    status = RegCreateKeyExW(verb, L"command", 0, NULL, 0, KEY_WRITE, NULL, &command, NULL);
    if (status == ERROR_SUCCESS) {
        failed |= (DWORD)set_reg_sz(command, NULL, std::wstring(L"\"") + exe + L"\" \"%1\"");
        RegCloseKey(command);
    } else {
        RegCloseKey(verb);
        err = L"无法写入右键菜单命令：" + reg_error_text(status);
        return false;
    }
    RegCloseKey(verb);
    if (failed != ERROR_SUCCESS) {
        err = L"写入右键菜单失败：" + reg_error_text((LONG)failed);
        return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return true;
}

bool shell_menu_unregister(std::wstring &err)
{
    LONG status = RegDeleteTreeW(HKEY_CURRENT_USER, kMenuVerbKey);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        err = L"删除右键菜单注册表项失败：" + reg_error_text(status);
        return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return true;
}

/* ---------------- 后台线程 ---------------- */

void scan_thread_main(std::shared_ptr<Inbox> inbox, std::shared_ptr<ScanShared> shared)
{
    for (;;) {
        std::vector<std::wstring> roots;
        {
            std::unique_lock<std::mutex> lock(shared->job_mutex);
            shared->cv.wait(lock, [&] { return shared->stop || !shared->jobs.empty(); });
            if (shared->stop) break;
            roots = std::move(shared->jobs.front());
            shared->jobs.pop_front();
        }
        std::vector<const wchar_t *> ptrs;
        for (const auto &root : roots) ptrs.push_back(root.c_str());
        ncm_file_list list = {};
        int rc = ncm_collect_files(ptrs.data(), ptrs.size(), &list);
        size_t collected = 0;
        if (rc == 0 && list.count > 0) {
            collected = list.count;
            log_info(L"扫描发现 %zu 个 NCM 文件", collected);
            for (size_t i = 0; i < list.count; ++i) {
                if (shared->stop) break;
                std::wstring source = list.items[i].source ? list.items[i].source : L"";
                std::wstring input_root = list.items[i].input_root ? list.items[i].input_root : L"";
                if (source.empty()) continue;
                {
                    std::lock_guard<std::mutex> lock(shared->path_mutex);
                    if (!shared->known.insert(source).second) continue;
                }
                ncm_inspection ins = {};
                ncm_inspect(source.c_str(), &ins);
                Incoming msg;
                msg.kind = IN_SCAN_ENTRY;
                msg.source = source;
                msg.input_root = input_root;
                msg.profile = (int)ins.profile;
                msg.audio_format = ins.audio_format;
                msg.cover_format = ins.cover_format;
                msg.audio_size = ins.audio_size;
                msg.source_size = ins.source_size;
                msg.detail = ins.detail;
                if (ins.profile == NCM_PROFILE_CLASSIC) {
                    /* 直接复用本次 inspect 已解析出的元数据，避免再次读取/解密 NCM */
                    ncm_track_meta_from_inspection(&ins, &msg.meta);
                    msg.has_meta = true;
                }
                ncm_inspection_free(&ins);
                inbox->push(std::move(msg));
            }
        }
        if (rc == 0) ncm_file_list_free(&list);
        if (collected == 0) {
            std::wstring joined;
            for (const auto &root : roots) {
                if (!joined.empty()) joined += L"；";
                joined += root;
            }
            log_warn(L"扫描未发现 NCM 文件，来源：%s", joined.c_str());
        }
        Incoming done;
        done.kind = IN_SCAN_DONE;
        done.found = collected;
        inbox->push(std::move(done));
    }
}

/* 等待异步管道操作完成；停止事件触发时取消该 OVERLAPPED，保证退出不被阻塞。
 * 返回 true 表示操作成功完成，false 表示失败或已收到停止信号。 */
static bool pipe_wait_overlapped(HANDLE pipe, HANDLE io_event, HANDLE stop_event, OVERLAPPED *ov,
                                 DWORD *transferred)
{
    const HANDLE handles[2] = {io_event, stop_event};
    const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    if (wait == WAIT_OBJECT_0) {
        DWORD count = 0;
        if (GetOverlappedResult(pipe, ov, &count, FALSE)) {
            if (transferred) *transferred = count;
            return true;
        }
        return false;
    }
    if (wait == WAIT_OBJECT_0 + 1) {
        CancelIoEx(pipe, ov);
        DWORD count = 0;
        GetOverlappedResult(pipe, ov, &count, TRUE);
    }
    return false;
}

void pipe_thread_main(std::shared_ptr<Inbox> inbox, HANDLE pipe, HANDLE stop_event)
{
    HANDLE io_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!io_event) return;
    for (;;) {
        if (WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) break;
        OVERLAPPED ov = {};
        ov.hEvent = io_event;
        ResetEvent(io_event);
        BOOL connected = ConnectNamedPipe(pipe, &ov);
        if (!connected) {
            const DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                connected = pipe_wait_overlapped(pipe, io_event, stop_event, &ov, NULL);
                if (!connected && WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) break;
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            } else {
                if (err == ERROR_NO_DATA) DisconnectNamedPipe(pipe);
                if (WaitForSingleObject(stop_event, 30) == WAIT_OBJECT_0) break;
                continue;
            }
        }
        if (!connected) continue;
        std::string data;
        for (;;) {
            if (WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) break;
            char buf[4096];
            DWORD read = 0;
            OVERLAPPED rov = {};
            rov.hEvent = io_event;
            ResetEvent(io_event);
            /* 异步模式下 lpNumberOfBytesRead 必须为空，同步完成时字节数取 InternalHigh */
            BOOL rok = ReadFile(pipe, buf, sizeof(buf), NULL, &rov);
            if (!rok) {
                const DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    rok = pipe_wait_overlapped(pipe, io_event, stop_event, &rov, &read);
                }
            } else {
                read = (DWORD)rov.InternalHigh;
            }
            if (!rok || read == 0) break;
            data.append(buf, read);
        }
        DisconnectNamedPipe(pipe);
        if (WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) break;
        if (data.empty()) continue;
        Incoming msg;
        msg.kind = IN_PIPE_PATHS;
        size_t start = 0;
        while (start <= data.size()) {
            size_t end = data.find('\n', start);
            if (end == std::string::npos) end = data.size();
            std::string line = data.substr(start, end - start);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) msg.paths.push_back(to_wide(line));
            if (end == data.size()) break;
            start = end + 1;
        }
        inbox->push(std::move(msg));
    }
    CloseHandle(io_event);
}

void update_thread_main(std::shared_ptr<Inbox> inbox)
{
    ncm_release_info info;
    memset(&info, 0, sizeof(info));
    char err[512] = {0};
    int rc = ncm_update_check_latest(&info, err, sizeof(err));
    Incoming msg;
    msg.kind = IN_UPDATE_DONE;
    if (rc == 0) {
        if (info.update_available) {
            msg.update_status = UPD_AVAILABLE;
            msg.tag = to_wide(info.tag_name ? info.tag_name : "");
            msg.url = to_wide(info.html_url ? info.html_url : "");
        } else {
            msg.update_status = UPD_UPTODATE;
        }
    } else {
        msg.update_status = UPD_FAILED;
        msg.error = to_wide(err[0] ? err : "检查更新失败");
    }
    ncm_release_info_free(&info);
    inbox->push(std::move(msg));
}

bool entry_matches(const Entry &e, const std::wstring &q)
{
    auto has = [&](const std::wstring &text) { return lower_copy(text).find(q) != std::wstring::npos; };
    if (has(e.file_name)) return true;
    if (has(App::profile_text(e.profile))) return true;
    if (has(to_wide(e.audio_format))) return true;
    if (has(to_wide(e.cover_format))) return true;
    if (has(App::state_text(e.state))) return true;
    if (has(to_wide(e.message))) return true;
    if (e.meta && e.meta->valid) {
        const ncm_track_meta &m = e.meta->meta;
        std::wstring meta = to_wide(m.title ? m.title : "") + L" " + to_wide(m.artist ? m.artist : "") + L" " +
                            to_wide(m.album ? m.album : "");
        if (has(meta)) return true;
    }
    return false;
}

std::wstring sort_key(const Entry &e, int col)
{
    switch (col) {
    case 1: return lower_copy(e.file_name);
    case 2: return lower_copy(App::profile_text(e.profile));
    case 3: return lower_copy(to_wide(e.audio_format));
    case 4: return lower_copy(to_wide(e.cover_format));
    case 5: {
        wchar_t buf[32];
        swprintf(buf, 32, L"%020llu", (unsigned long long)e.source_size);
        return buf;
    }
    case 6: return lower_copy(App::state_text(e.state));
    default: return L"";
    }
}

} // namespace

/* ================= OLE 拖放目标（拖入悬停高亮 + 落点添加） ================= */

class GuiDropTarget : public IDropTarget {
public:
    explicit GuiDropTarget(App *app) : app_(app) {}
    virtual ~GuiDropTarget() = default;
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override
    {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP DragEnter(IDataObject *data, DWORD, POINTL, DWORD *effect) override
    {
        if (!has_files(data)) {
            if (effect) *effect = DROPEFFECT_NONE;
            return S_OK;
        }
        if (effect) *effect = DROPEFFECT_COPY;
        if (app_) {
            app_->drag_hover_ = true;
            app_->invalidate();
        }
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD, POINTL, DWORD *effect) override
    {
        if (effect) *effect = DROPEFFECT_COPY;
        return S_OK;
    }
    STDMETHODIMP DragLeave() override
    {
        if (app_) {
            app_->drag_hover_ = false;
            app_->invalidate();
        }
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject *data, DWORD, POINTL, DWORD *effect) override
    {
        if (effect) *effect = DROPEFFECT_COPY;
        if (app_) app_->drag_hover_ = false;
        std::vector<std::wstring> paths;
        if (data) {
            FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
            STGMEDIUM stg;
            memset(&stg, 0, sizeof(stg));
            if (SUCCEEDED(data->GetData(&fmt, &stg))) {
                HDROP drop = (HDROP)GlobalLock(stg.hGlobal);
                if (drop) {
                    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
                    for (UINT i = 0; i < count; ++i) {
                        UINT len = DragQueryFileW(drop, i, NULL, 0);
                        if (len == 0) continue;
                        std::wstring path(len + 1, L'\0');
                        DragQueryFileW(drop, i, &path[0], len + 1);
                        path.resize(len);
                        paths.push_back(path);
                    }
                    GlobalUnlock(stg.hGlobal);
                }
                ReleaseStgMedium(&stg);
            }
        }
        if (app_) {
            if (!paths.empty() && !app_->busy() && app_->scan_) app_->add_paths(paths);
            app_->invalidate();
        }
        return S_OK;
    }

private:
    bool has_files(IDataObject *data)
    {
        if (!data) return false;
        FORMATETC fmt = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        return data->QueryGetData(&fmt) == S_OK;
    }
    App *app_ = nullptr;
    LONG ref_ = 1;
};

/* ================= App 生命周期 ================= */

App::App(HINSTANCE inst, const GuiLaunch &launch)
    : inst_(inst), pipe_(launch.pipe), selftest_(launch.selftest), selftest_convert_(launch.selftest_convert),
      selftest_out_(launch.selftest_out), launch_paths_(launch.paths)
{
}

App::~App()
{
    stop_threads();
    if (session_) {
        ncm_session_destroy(session_);
        session_ = nullptr;
    }
    ui_.clear_caches();
    if (rt_) {
        rt_->Release();
        rt_ = nullptr;
    }
    if (dwrite_) {
        dwrite_->Release();
        dwrite_ = nullptr;
    }
    if (d2d_) {
        d2d_->Release();
        d2d_ = nullptr;
    }
}

void App::start_threads()
{
    scan_thread_ = std::thread(scan_thread_main, inbox_, scan_);
    if (pipe_) {
        pipe_stop_event_ = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (pipe_stop_event_) {
            HANDLE p = pipe_;
            HANDLE ev = pipe_stop_event_;
            pipe_thread_ = std::thread(pipe_thread_main, inbox_, p, ev);
        } else {
            CloseHandle(pipe_);
            pipe_ = NULL;
        }
    }
}

void App::stop_threads()
{
    if (scan_) {
        scan_->stop = true;
        scan_->cv.notify_all();
    }
    if (scan_thread_.joinable()) scan_thread_.join();
    if (pipe_stop_event_) SetEvent(pipe_stop_event_);
    if (pipe_thread_.joinable()) pipe_thread_.join();
    if (pipe_stop_event_) {
        CloseHandle(pipe_stop_event_);
        pipe_stop_event_ = NULL;
    }
    if (pipe_) {
        CloseHandle(pipe_);
        pipe_ = NULL;
    }
    if (inbox_) inbox_->hwnd = NULL;
}

int App::run()
{
    config_root_ = resolve_config_root();
    log_init(config_root_);
    load_settings(config_root_, settings_);
    output_dir_ = settings_.output_dir.empty() ? default_output_dir() : settings_.output_dir;
    apply_theme();
    log_info(L"启动 NCM-OUI v%hs（主题：%s，配置目录：%s）", NCM_OUI_VERSION, dark_ ? L"深色" : L"浅色",
             config_root_.c_str());
    inbox_ = std::make_shared<Inbox>();
    scan_ = std::make_shared<ScanShared>();

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), NULL,
                                 (void **)&d2d_))) {
        log_error(L"启动失败：无法创建 Direct2D 工厂", L"");
        return 1;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   (IUnknown **)&dwrite_))) {
        log_error(L"启动失败：无法创建 DirectWrite 工厂", L"");
        return 1;
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst_;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"NCMOUI_Main";
    wc.hIcon = LoadIconW(inst_, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    scale_ = dpi ? (float)dpi / 96.0f : 1.0f;
    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT rc = {0, 0, (LONG)(960.0f * scale_), (LONG)(640.0f * scale_)};
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    POINT origin = {0, 0};
    GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi);
    int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - ww) / 2;
    int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - wh) / 2;
    hwnd_ = CreateWindowExW(0, wc.lpszClassName, L"NCM OUI", style, x, y, ww, wh, NULL, NULL, inst_, this);
    if (!hwnd_) {
        log_error(L"启动失败：无法创建主窗口", L"");
        return 1;
    }
    inbox_->hwnd = hwnd_;
    apply_title_bar_theme();
    drop_target_ = new GuiDropTarget(this);
    if (SUCCEEDED(RegisterDragDrop(hwnd_, drop_target_))) {
        ole_drop_registered_ = true;
    } else {
        DragAcceptFiles(hwnd_, TRUE);
    }
    UINT wdpi = GetDpiForWindow(hwnd_);
    if (wdpi) scale_ = (float)wdpi / 96.0f;
    if (scale_ <= 0.0f) scale_ = 1.0f;
    SetTimer(hwnd_, 3, 530, NULL);
    start_threads();
    if (!launch_paths_.empty()) add_paths(launch_paths_);
    if (selftest_) {
        selftest_start_ = GetTickCount64();
        SetTimer(hwnd_, 4, 120, NULL);
    }
    ShowWindow(hwnd_, selftest_ ? SW_HIDE : SW_SHOWNORMAL);
    UpdateWindow(hwnd_);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    stop_threads();
    int code = selftest_ ? selftest_code_ : 0;
    log_info(L"NCM-OUI 已退出");
    return code;
}

LRESULT CALLBACK App::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    App *app = nullptr;
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        app = (App *)cs->lpCreateParams;
        if (app) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
            app->hwnd_ = hwnd;
        }
    } else {
        app = (App *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    if (!app) return DefWindowProcW(hwnd, msg, wp, lp);
    return app->handle_message(msg, wp, lp);
}

LRESULT App::handle_message(UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        paint();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SIZE: {
        if (rt_ && wp != SIZE_MINIMIZED) {
            RECT rc;
            GetClientRect(hwnd_, &rc);
            UINT32 w = (UINT32)(rc.right - rc.left);
            UINT32 h = (UINT32)(rc.bottom - rc.top);
            if (w > 0 && h > 0) rt_->Resize(D2D1::SizeU(w, h));
        }
        InvalidateRect(hwnd_, NULL, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!mouse_tracking_) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            TrackMouseEvent(&tme);
            mouse_tracking_ = true;
        }
        on_mouse_move((float)(short)LOWORD(lp) / scale_, (float)(short)HIWORD(lp) / scale_);
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse_tracking_ = false;
        ui_.hot_action = 0;
        ui_.hot_param = 0;
        ui_.mx = -1.0f;
        ui_.my = -1.0f;
        InvalidateRect(hwnd_, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd_);
        on_mouse_down((float)(short)LOWORD(lp) / scale_, (float)(short)HIWORD(lp) / scale_);
        return 0;
    case WM_LBUTTONDBLCLK:
        SetFocus(hwnd_);
        on_double_click((float)(short)LOWORD(lp) / scale_, (float)(short)HIWORD(lp) / scale_);
        return 0;
    case WM_LBUTTONUP:
        on_mouse_up((float)(short)LOWORD(lp) / scale_, (float)(short)HIWORD(lp) / scale_);
        return 0;
    case WM_RBUTTONDOWN:
        on_right_click((float)(short)LOWORD(lp) / scale_, (float)(short)HIWORD(lp) / scale_);
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt = {};
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        ScreenToClient(hwnd_, &pt);
        on_mouse_wheel((int)GET_WHEEL_DELTA_WPARAM(wp), (float)pt.x / scale_, (float)pt.y / scale_);
        return 0;
    }
    case WM_IME_STARTCOMPOSITION:
        update_ime_position();
        return 0;
    case WM_IME_COMPOSITION:
        on_ime_composition((LPARAM)lp);
        return 0;
    case WM_IME_ENDCOMPOSITION:
        clear_preedit();
        InvalidateRect(hwnd_, NULL, FALSE);
        return 0;
    case WM_CHAR:
        on_char((wchar_t)wp);
        return 0;
    case WM_KEYDOWN:
        on_key_down(wp);
        return 0;
    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT) {
            bool hand = ui_.hot_action != 0 && ui_.hot_action != ACT_MASK && ui_.hot_action != ACT_ROW;
            SetCursor(LoadCursorW(NULL, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    }
    case WM_TIMER: {
        if (wp == 1) {
            poll_session();
        } else if (wp == 2) {
            KillTimer(hwnd_, 2);
            toast_active_ = false;
            next_toast();
            InvalidateRect(hwnd_, NULL, FALSE);
        } else if (wp == 3) {
            poll_update_watchdog();
            check_system_theme_change();
            if (focus_field_ != 0) {
                caret_on_ = !caret_on_;
                InvalidateRect(hwnd_, NULL, FALSE);
            }
        } else if (wp == 4) {
            selftest_tick();
        }
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && wcscmp((const wchar_t *)lp, L"ImmersiveColorSet") == 0) {
            apply_theme();
            InvalidateRect(hwnd_, NULL, FALSE);
        }
        return 0;
    case WM_DPICHANGED: {
        scale_ = (float)HIWORD(wp) / 96.0f;
        if (scale_ <= 0.0f) scale_ = 1.0f;
        ui_.clear_caches();
        RECT *sug = (RECT *)lp;
        SetWindowPos(hwnd_, NULL, sug->left, sug->top, sug->right - sug->left, sug->bottom - sug->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        UINT dpi = GetDpiForWindow(hwnd_);
        float sc = dpi ? (float)dpi / 96.0f : scale_;
        RECT rc = {0, 0, (LONG)(880.0f * sc), (LONG)(580.0f * sc)};
        AdjustWindowRectExForDpi(&rc, (DWORD)GetWindowLongW(hwnd_, GWL_STYLE), FALSE,
                                 (DWORD)GetWindowLongW(hwnd_, GWL_EXSTYLE), dpi);
        mmi->ptMinTrackSize.x = rc.right - rc.left;
        mmi->ptMinTrackSize.y = rc.bottom - rc.top;
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        std::vector<std::wstring> paths;
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(drop, i, NULL, 0);
            if (len == 0) continue;
            std::wstring path(len + 1, L'\0');
            DragQueryFileW(drop, i, &path[0], len + 1);
            path.resize(len);
            paths.push_back(path);
        }
        DragFinish(drop);
        if (!busy()) add_paths(paths);
        return 0;
    }
    case WM_APP + 1:
        drain_inbox();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd_, 1);
        KillTimer(hwnd_, 2);
        KillTimer(hwnd_, 3);
        KillTimer(hwnd_, 4);
        if (ole_drop_registered_ && hwnd_) {
            RevokeDragDrop(hwnd_);
            ole_drop_registered_ = false;
        }
        if (drop_target_) {
            drop_target_->Release();
            drop_target_ = nullptr;
        }
        if (session_) {
            ncm_session_cancel(session_);
            ncm_session_destroy(session_);
            session_ = nullptr;
        }
        stop_threads();
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

/* ================= 基础辅助 ================= */

const wchar_t *App::profile_text(int profile)
{
    switch (profile) {
    case NCM_PROFILE_CLASSIC: return L"CLASSIC_NCM";
    case NCM_PROFILE_DAMAGED: return L"DAMAGED";
    case NCM_PROFILE_NOT_NCM: return L"NOT_NCM";
    case NCM_PROFILE_UNSUPPORTED_VARIANT: return L"UNSUPPORTED_VARIANT";
    default: return L"UNKNOWN";
    }
}

const wchar_t *App::state_text(RowState state)
{
    switch (state) {
    case ST_READY: return L"待转换";
    case ST_QUEUED: return L"排队中";
    case ST_CONVERTING: return L"转换中";
    case ST_DONE: return L"已完成";
    case ST_SKIPPED: return L"已跳过";
    case ST_FAILED: return L"失败";
    case ST_CANCELLED: return L"已取消";
    default: return L"不支持";
    }
}

const wchar_t *App::layout_label(int v)
{
    switch (v) {
    case 1: return L"保留输入目录结构";
    case 2: return L"按歌手 / 专辑整理";
    case 4: return L"自定义模板";
    default: return L"保持现状";
    }
}

const wchar_t *App::name_format_label(int v)
{
    switch (v) {
    case 0: return L"歌曲名";
    case 2: return L"歌手-歌曲名";
    default: return L"歌曲名-歌手";
    }
}

const wchar_t *App::conflict_label(int v)
{
    switch (v) {
    case 1: return L"跳过已存在";
    case 2: return L"覆盖已有文件";
    default: return L"自动重命名";
    }
}

const wchar_t *App::cleanup_label(int v)
{
    switch (v) {
    case 1: return L"移入系统回收站";
    case 2: return L"直接删除原文件";
    default: return L"保留原 NCM 文件";
    }
}

const wchar_t *App::theme_label(int v)
{
    switch (v) {
    case 1: return L"浅色";
    case 2: return L"深色";
    default: return L"跟随系统";
    }
}

const ComboItem *App::combo_items(int combo_id, int &count) const
{
    switch (combo_id) {
    case COMBO_LAYOUT: count = 4; return kLayoutItems;
    case COMBO_NAME: count = 3; return kNameItems;
    case COMBO_CONFLICT: count = 3; return kConflictItems;
    case COMBO_CLEANUP: count = 3; return kCleanupItems;
    case COMBO_THEME: count = 3; return kThemeItems;
    default: count = 0; return NULL;
    }
}

int App::combo_value(int combo_id) const
{
    switch (combo_id) {
    case COMBO_LAYOUT: return draft_.layout;
    case COMBO_NAME: return draft_.name_format;
    case COMBO_CONFLICT: return draft_.conflict;
    case COMBO_CLEANUP: return draft_.source_cleanup;
    case COMBO_THEME: return settings_.theme_mode;
    default: return 0;
    }
}

std::wstring App::combo_label(int combo_id) const
{
    int v = combo_value(combo_id);
    switch (combo_id) {
    case COMBO_LAYOUT: return layout_label(v);
    case COMBO_NAME: return name_format_label(v);
    case COMBO_CONFLICT: return conflict_label(v);
    case COMBO_CLEANUP: return cleanup_label(v);
    case COMBO_THEME: return theme_label(v);
    default: return L"";
    }
}

bool App::combo_enabled(int combo_id) const
{
    (void)combo_id;
    return dialog_ == 1 || dialog_ == 2;
}

Entry *App::find_entry(unsigned long long id)
{
    for (auto &e : entries_) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

void App::apply_theme()
{
    dark_ = settings_.theme_mode == 2 ? true : (settings_.theme_mode == 1 ? false : system_prefers_dark());
    apply_title_bar_theme();
}

void App::apply_title_bar_theme()
{
    if (!hwnd_) return;
    const BOOL dark = dark_ ? TRUE : FALSE;
    /* DWMWA_USE_IMMERSIVE_DARK_MODE：Win10 2004+ 为 20，早期预览版为 19 */
    HRESULT hr = DwmSetWindowAttribute(hwnd_, (DWORD)20, &dark, sizeof(dark));
    if (FAILED(hr)) hr = DwmSetWindowAttribute(hwnd_, (DWORD)19, &dark, sizeof(dark));
    if (SUCCEEDED(hr)) {
        /* 触发非客户区重绘，让标题栏立即跟随主题 */
        SetWindowPos(hwnd_, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

void App::check_system_theme_change()
{
    if (settings_.theme_mode != 0) return;
    const bool sys = system_prefers_dark();
    if (sys != dark_) {
        apply_theme();
        invalidate();
    }
}

void App::invalidate()
{
    if (hwnd_) InvalidateRect(hwnd_, NULL, FALSE);
}

void App::set_toast(int level, const std::wstring &text)
{
    toast_cur_.level = level;
    toast_cur_.text = text;
    toast_active_ = true;
    toast_queue_.clear();
    if (hwnd_) {
        KillTimer(hwnd_, 2);
        SetTimer(hwnd_, 2, 3200, NULL);
    }
}

void App::next_toast()
{
    if (toast_queue_.empty()) {
        toast_active_ = false;
        return;
    }
    toast_cur_ = toast_queue_.front();
    toast_queue_.pop_front();
    toast_active_ = true;
    if (hwnd_) {
        KillTimer(hwnd_, 2);
        SetTimer(hwnd_, 2, 3200, NULL);
    }
}

void App::clear_popups()
{
    open_combo_ = -1;
    menu_kind_ = 0;
    focus_field_ = 0;
}

std::wstring App::filter_lower() const
{
    std::wstring q = filter_text_;
    size_t a = q.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = q.find_last_not_of(L" \t\r\n");
    q = q.substr(a, b - a + 1);
    for (auto &c : q) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    }
    return q;
}

std::vector<size_t> App::visible_rows() const
{
    std::wstring q = filter_lower();
    std::vector<size_t> rows;
    rows.reserve(entries_.size());
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (q.empty() || entry_matches(entries_[i], q)) rows.push_back(i);
    }
    if (sort_col_ != 0) {
        bool asc = sort_asc_;
        int col = sort_col_;
        std::stable_sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
            std::wstring ka = sort_key(entries_[a], col);
            std::wstring kb = sort_key(entries_[b], col);
            return asc ? ka < kb : kb < ka;
        });
    }
    return rows;
}

std::vector<size_t> App::selected_convertible() const
{
    std::vector<size_t> result;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].selected && is_convertible(entries_[i])) result.push_back(i);
    }
    return result;
}

bool App::all_visible_selected() const
{
    auto rows = visible_rows();
    bool any = false;
    for (size_t idx : rows) {
        const Entry &e = entries_[idx];
        if (!is_convertible(e)) continue;
        any = true;
        if (!e.selected) return false;
    }
    return any;
}

bool App::any_selected() const
{
    for (const auto &e : entries_) {
        if (e.selected && is_convertible(e)) return true;
    }
    return false;
}

void App::toggle_visible_selectable()
{
    if (busy()) return;
    if (all_visible_selected()) {
        for (auto &e : entries_) e.selected = false;
    } else {
        auto rows = visible_rows();
        for (size_t idx : rows) {
            if (is_convertible(entries_[idx])) entries_[idx].selected = true;
        }
    }
    invalidate();
}

/* ================= 鼠标 / 键盘 ================= */

static void clipboard_set_text(HWND hwnd, const std::wstring &text)
{
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void *p = GlobalLock(mem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

static std::wstring clipboard_get_text(HWND hwnd)
{
    std::wstring out;
    if (!OpenClipboard(hwnd)) return out;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t *p = (const wchar_t *)GlobalLock(data);
        if (p) {
            for (const wchar_t *q = p; *q && *q != L'\r' && *q != L'\n'; ++q) {
                if (*q >= 32 && *q != 127) out += *q;
            }
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return out;
}

std::wstring *App::active_field()
{
    if (focus_field_ == 1) return &filter_text_;
    if (focus_field_ == 2 && dialog_ == 1 && draft_.layout == 4) return &draft_.templ;
    return nullptr;
}

bool App::has_selection() const
{
    if (caret_pos_ == sel_anchor_) return false;
    const std::wstring *f = nullptr;
    if (focus_field_ == 1)
        f = &filter_text_;
    else if (focus_field_ == 2 && dialog_ == 1 && draft_.layout == 4)
        f = &draft_.templ;
    if (!f) return false;
    const size_t size = f->size();
    return std::min(caret_pos_, sel_anchor_) <= size && std::max(caret_pos_, sel_anchor_) <= size &&
           caret_pos_ != sel_anchor_;
}

size_t App::selection_lo() const
{
    return std::min(caret_pos_, sel_anchor_);
}

size_t App::selection_hi() const
{
    return std::max(caret_pos_, sel_anchor_);
}

void App::delete_selection()
{
    std::wstring *f = active_field();
    if (!f) return;
    const size_t size = f->size();
    size_t lo = std::min(std::min(caret_pos_, sel_anchor_), size);
    size_t hi = std::min(std::max(caret_pos_, sel_anchor_), size);
    if (hi > lo) f->erase(lo, hi - lo);
    caret_pos_ = lo;
    sel_anchor_ = lo;
    if (focus_field_ == 1) table_scroll_ = 0.0f;
}

size_t App::hit_text_index(const std::wstring &value, float rel_x)
{
    if (rel_x <= 0.0f) return 0;
    size_t lo = 0, hi = value.size();
    while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        if (ui_.text_width(value.substr(0, mid), 13.0f, false) <= rel_x)
            lo = mid;
        else
            hi = mid - 1;
    }
    if (lo < value.size()) {
        const float w0 = ui_.text_width(value.substr(0, lo), 13.0f, false);
        const float w1 = ui_.text_width(value.substr(0, lo + 1), 13.0f, false);
        if (rel_x > (w0 + w1) * 0.5f) return lo + 1;
    }
    return lo;
}

void App::clear_preedit()
{
    if (!preedit_.empty() || preedit_caret_ != 0) {
        preedit_.clear();
        preedit_caret_ = 0;
    }
}

void App::update_ime_position()
{
    std::wstring *field = active_field();
    if (!field) return;
    const int id = focus_field_ == 1 ? 0 : 1;
    const RectF tr = ui_.field_text_rect_[id];
    if (tr.w() <= 0.0f) return;
    const size_t pos = caret_pos_ <= field->size() ? caret_pos_ : field->size();
    float cx = tr.l + ui_.text_width(field->substr(0, pos), 13.0f, false);
    if (!preedit_.empty()) {
        const size_t pc = preedit_caret_ <= preedit_.size() ? preedit_caret_ : preedit_.size();
        cx += ui_.text_width(preedit_.substr(0, pc), 13.0f, false);
    }
    cx -= field_scroll_;
    if (cx > tr.r - 4.0f) cx = tr.r - 4.0f;
    if (cx < tr.l) cx = tr.l;
    POINT pt = {(LONG)(cx * scale_), (LONG)(tr.cy() * scale_)};
    ClientToScreen(hwnd_, &pt);
    HIMC himc = ImmGetContext(hwnd_);
    if (himc) {
        COMPOSITIONFORM cf;
        memset(&cf, 0, sizeof(cf));
        cf.dwStyle = CFS_POINT;
        cf.ptCurrentPos = pt;
        ImmSetCompositionWindow(himc, &cf);
        ImmReleaseContext(hwnd_, himc);
    }
}

void App::on_ime_composition(LPARAM lparam)
{
    std::wstring *field = active_field();
    if (!field) {
        clear_preedit();
        invalidate();
        return;
    }
    HIMC himc = ImmGetContext(hwnd_);
    if (!himc) return;
    bool changed = false;
    bool committed = false;
    if (lparam & GCS_RESULTSTR) {
        const LONG bytes = ImmGetCompositionStringW(himc, GCS_RESULTSTR, NULL, 0);
        if (bytes > 0) {
            std::wstring result((size_t)bytes / sizeof(wchar_t), L'\0');
            ImmGetCompositionStringW(himc, GCS_RESULTSTR, &result[0], (DWORD)bytes);
            clear_preedit();
            if (caret_pos_ > field->size()) caret_pos_ = field->size();
            if (has_selection()) delete_selection();
            std::wstring filtered;
            for (wchar_t ch : result) {
                if (ch >= 32 && ch != 127) filtered += ch;
            }
            if (!filtered.empty()) {
                field->insert(caret_pos_, filtered);
                caret_pos_ += filtered.size();
                sel_anchor_ = caret_pos_;
                if (focus_field_ == 1) table_scroll_ = 0.0f;
                committed = true;
            }
            caret_on_ = true;
        }
    }
    if ((lparam & GCS_COMPSTR) && !committed) {
        const LONG bytes = ImmGetCompositionStringW(himc, GCS_COMPSTR, NULL, 0);
        if (bytes > 0) {
            std::wstring comp((size_t)bytes / sizeof(wchar_t), L'\0');
            ImmGetCompositionStringW(himc, GCS_COMPSTR, &comp[0], (DWORD)bytes);
            LONG cur = ImmGetCompositionStringW(himc, GCS_CURSORPOS, NULL, 0);
            if (has_selection()) delete_selection();
            preedit_ = comp;
            if (cur < 0) cur = 0;
            preedit_caret_ = (size_t)cur <= preedit_.size() ? (size_t)cur : preedit_.size();
            caret_on_ = true;
            changed = true;
        } else {
            clear_preedit();
            changed = true;
        }
    }
    if (committed) clear_preedit();
    ImmReleaseContext(hwnd_, himc);
    if (changed || committed) {
        update_ime_position();
        invalidate();
    }
}

static int text_char_class(wchar_t c)
{
    if (c == L' ' || c == L'\t' || c == L'\u3000' || c == L'\r' || c == L'\n') return 0;
    if ((c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_') return 1;
    if ((c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0x20000 && c <= 0x2FA1F))
        return 2;
    if (c >= 0x00C0 && c != 0x00D7 && c != 0x00F7) return 1;
    return 3;
}

size_t App::hit_text_char_index(const std::wstring &value, float rel_x)
{
    if (value.empty()) return 0;
    if (rel_x <= 0.0f) return 0;
    for (size_t i = 0; i < value.size(); ++i) {
        const float w = ui_.text_width(value.substr(0, i + 1), 13.0f, false);
        if (rel_x < w) return i;
    }
    return value.size();
}

void App::on_double_click(float x, float y)
{
    const Region *r = hit_region(ui_, x, y);
    if (!r) return;
    int field = 0;
    if (r->action == ACT_FILTER)
        field = 1;
    else if (r->action == ACT_OPT_TEMPLATE && dialog_ == 1 && draft_.layout == 4)
        field = 2;
    else
        return;
    std::wstring *text = field == 1 ? &filter_text_ : &draft_.templ;
    const bool was_same = focus_field_ == field;
    if (!was_same) {
        focus_field_ = field;
        field_scroll_ = 0.0f;
    }
    clear_preedit();
    key_focus_action_ = 0;
    key_focus_param_ = 0;
    const int id = field == 1 ? 0 : 1;
    const float rel_x = x - ui_.field_text_rect_[id].l + field_scroll_;
    const size_t idx = hit_text_char_index(*text, rel_x);
    mouse_selecting_ = false;
    ui_.mouse_down = false;
    ui_.pressed_action = 0;
    ui_.pressed_param = 0;
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (idx < text->size()) {
        const int cls = text_char_class((*text)[idx]);
        if (cls != 0) {
            size_t lo = idx, hi = idx + 1;
            while (lo > 0 && text_char_class((*text)[lo - 1]) == cls) lo--;
            while (hi < text->size() && text_char_class((*text)[hi]) == cls) hi++;
            sel_anchor_ = lo;
            caret_pos_ = hi;
        } else {
            const size_t p = hit_text_index(*text, rel_x);
            sel_anchor_ = p;
            caret_pos_ = p;
        }
    } else {
        sel_anchor_ = text->size();
        caret_pos_ = text->size();
    }
    caret_on_ = true;
    invalidate();
}

void App::move_tab_focus(bool backwards)
{
    struct Item {
        int action;
        unsigned long long param;
    };
    auto is_focusable = [](int action) {
        switch (action) {
        case 0:
        case ACT_ROW:
        case ACT_SORT:
        case ACT_MASK:
        case ACT_ROW_CHECK:
        case ACT_SELECT_ALL:
        case ACT_FILTER:
        case ACT_FILTER_CLEAR:
        case ACT_OPT_TEMPLATE:
        case ACT_OPT_COMBO:
        case ACT_COMBO_ITEM:
        case ACT_MENU_ITEM:
        case ACT_SCROLL_TABLE:
        case ACT_SCROLL_OPTIONS:
            return false;
        default:
            return true;
        }
    };
    std::vector<Item> rev;
    for (auto it = ui_.regions.rbegin(); it != ui_.regions.rend(); ++it) {
        if (it->action == ACT_MASK) break;
        if (!is_focusable(it->action)) continue;
        rev.push_back(Item{it->action, it->param});
    }
    std::vector<Item> items;
    for (auto it = rev.rbegin(); it != rev.rend(); ++it) {
        bool seen = false;
        for (const auto &u : items) {
            if (u.action == it->action && u.param == it->param) {
                seen = true;
                break;
            }
        }
        if (!seen) items.push_back(*it);
    }
    if (items.empty()) return;
    int cur = -1;
    if (focus_field_ == 0 && key_focus_action_ != 0) {
        for (int i = 0; i < (int)items.size(); ++i) {
            if (items[i].action == key_focus_action_ && items[i].param == key_focus_param_) {
                cur = i;
                break;
            }
        }
    }
    if (cur < 0) {
        cur = backwards ? (int)items.size() - 1 : 0;
    } else if (backwards) {
        cur = (cur - 1 + (int)items.size()) % (int)items.size();
    } else {
        cur = (cur + 1) % (int)items.size();
    }
    key_focus_action_ = items[cur].action;
    key_focus_param_ = items[cur].param;
    focus_field_ = 0;
    mouse_selecting_ = false;
    clear_preedit();
    caret_on_ = true;
    invalidate();
}

bool App::activate_key_focus()
{
    if (key_focus_action_ == 0) return false;
    for (auto it = ui_.regions.rbegin(); it != ui_.regions.rend(); ++it) {
        if (it->action == key_focus_action_ && it->param == key_focus_param_) {
            const int action = key_focus_action_;
            const unsigned long long param = key_focus_param_;
            on_action(action, param);
            return true;
        }
    }
    key_focus_action_ = 0;
    key_focus_param_ = 0;
    return false;
}

void App::begin_scroll_drag(int target, float x, float y)
{
    const RectF &track = target == 1 ? table_track_ : opt_track_;
    const RectF &thumb = target == 1 ? table_thumb_ : opt_thumb_;
    const float max_scroll = target == 1 ? table_max_scroll_ : opt_max_scroll_;
    if (track.h() <= thumb.h() || max_scroll <= 0.0f) return;
    if (!thumb.contains(x, y)) {
        float frac = (y - track.t - thumb.h() * 0.5f) / (track.h() - thumb.h());
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        if (target == 1)
            table_scroll_ = frac * max_scroll;
        else
            opt_scroll_ = frac * max_scroll;
        scroll_drag_dy_ = thumb.h() * 0.5f;
    } else {
        scroll_drag_dy_ = y - thumb.t;
    }
    scroll_drag_ = target;
    ui_.mouse_down = true;
    SetCapture(hwnd_);
}

void App::update_scroll_drag(float x, float y)
{
    (void)x;
    const int target = scroll_drag_;
    const RectF &track = target == 1 ? table_track_ : opt_track_;
    const RectF &thumb = target == 1 ? table_thumb_ : opt_thumb_;
    const float max_scroll = target == 1 ? table_max_scroll_ : opt_max_scroll_;
    const float travel = std::max(1.0f, track.h() - thumb.h());
    float frac = (y - scroll_drag_dy_ - track.t) / travel;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    if (target == 1)
        table_scroll_ = frac * max_scroll;
    else
        opt_scroll_ = frac * max_scroll;
}

void App::on_mouse_move(float x, float y)
{
    ui_.mx = x;
    ui_.my = y;
    if (mouse_selecting_) {
        if (std::wstring *field = active_field()) {
            const int id = focus_field_ == 1 ? 0 : 1;
            const float rel_x = x - ui_.field_text_rect_[id].l + field_scroll_;
            caret_pos_ = hit_text_index(*field, rel_x);
            caret_on_ = true;
        }
        invalidate();
        return;
    }
    if (scroll_drag_) {
        update_scroll_drag(x, y);
        invalidate();
        return;
    }
    const Region *r = hit_region(ui_, x, y);
    int action = r ? r->action : 0;
    unsigned long long param = r ? r->param : 0;
    if (action != ui_.hot_action || param != ui_.hot_param) {
        ui_.hot_action = action;
        ui_.hot_param = param;
    }
    invalidate();
}

void App::on_mouse_down(float x, float y)
{
    ui_.mx = x;
    ui_.my = y;
    key_focus_action_ = 0;
    key_focus_param_ = 0;
    if (open_combo_ >= 0) {
        const Region *r = hit_region(ui_, x, y);
        if (r && r->action == ACT_COMBO_ITEM) {
            on_action(ACT_COMBO_ITEM, r->param);
        } else if (r && r->action == ACT_OPT_COMBO && (int)r->param == open_combo_) {
            open_combo_ = -1;
        } else {
            open_combo_ = -1;
        }
        invalidate();
        return;
    }
    if (menu_kind_ != 0) {
        const Region *r = hit_region(ui_, x, y);
        int kind = menu_kind_;
        if (r && r->action == ACT_MENU_ITEM) {
            int idx = (int)r->param;
            if (idx >= 0 && idx < menu_item_count_ && menu_item_enabled_[idx]) {
                on_action(ACT_MENU_ITEM, (unsigned long long)idx);
            }
        }
        (void)kind;
        menu_kind_ = 0;
        invalidate();
        return;
    }
    const Region *r = hit_region(ui_, x, y);
    if (!r) {
        if (focus_field_ != 0) {
            focus_field_ = 0;
            clear_preedit();
            invalidate();
        }
        return;
    }
    if (r->action == ACT_SCROLL_TABLE || r->action == ACT_SCROLL_OPTIONS) {
        focus_field_ = 0;
        begin_scroll_drag(r->action == ACT_SCROLL_TABLE ? 1 : 2, x, y);
        invalidate();
        return;
    }
    if (r->action == ACT_FILTER || (r->action == ACT_OPT_TEMPLATE && dialog_ == 1 && draft_.layout == 4)) {
        const int field = r->action == ACT_FILTER ? 1 : 2;
        std::wstring *text = field == 1 ? &filter_text_ : &draft_.templ;
        const bool was_same = focus_field_ == field;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (!was_same) {
            focus_field_ = field;
            field_scroll_ = 0.0f;
        }
        clear_preedit();
        const int id = field == 1 ? 0 : 1;
        const float rel_x = x - ui_.field_text_rect_[id].l + field_scroll_;
        caret_pos_ = hit_text_index(*text, rel_x);
        if (!(shift && was_same)) sel_anchor_ = caret_pos_;
        mouse_selecting_ = true;
        caret_on_ = true;
        ui_.pressed_action = 0;
        ui_.pressed_param = 0;
        ui_.mouse_down = true;
        SetCapture(hwnd_);
        invalidate();
        return;
    }
    focus_field_ = 0;
    mouse_selecting_ = false;
    clear_preedit();
    ui_.pressed_action = r->action;
    ui_.pressed_param = r->param;
    ui_.mouse_down = true;
    SetCapture(hwnd_);
    invalidate();
}

void App::on_mouse_up(float x, float y)
{
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (scroll_drag_) {
        scroll_drag_ = 0;
        ui_.mouse_down = false;
        ui_.pressed_action = 0;
        ui_.pressed_param = 0;
        invalidate();
        return;
    }
    if (mouse_selecting_) {
        mouse_selecting_ = false;
        ui_.mouse_down = false;
        invalidate();
        return;
    }
    ui_.mouse_down = false;
    int pa = ui_.pressed_action;
    unsigned long long pp = ui_.pressed_param;
    ui_.pressed_action = 0;
    ui_.pressed_param = 0;
    if (pa != 0 && open_combo_ < 0 && menu_kind_ == 0) {
        const Region *r = hit_region(ui_, x, y);
        if (r && r->action == pa && r->param == pp) on_action(pa, pp);
    }
    invalidate();
}

void App::on_right_click(float x, float y)
{
    if (open_combo_ >= 0 || menu_kind_ != 0) {
        open_combo_ = -1;
        menu_kind_ = 0;
        invalidate();
        return;
    }
    if (dialog_ != 0) return;
    const Region *r = hit_region(ui_, x, y);
    if (r && r->action == ACT_ROW) {
        /* 对齐 Rust egui context_menu：右键不改变当前行选中高亮，仅指定菜单操作目标 */
        menu_kind_ = 2;
        menu_entry_ = r->param;
        menu_x_ = x;
        menu_y_ = y;
        invalidate();
    }
}

void App::on_mouse_wheel(int delta, float x, float y)
{
    if (dialog_ == 1) {
        if (!opt_view_rect_.contains(x, y)) return;
        opt_scroll_ -= (float)delta / 120.0f * 56.0f;
        if (opt_scroll_ < 0.0f) opt_scroll_ = 0.0f;
        if (opt_scroll_ > opt_max_scroll_) opt_scroll_ = opt_max_scroll_;
        invalidate();
    } else if (dialog_ == 0 && menu_kind_ == 0) {
        if (!table_list_rect_.contains(x, y)) return;
        table_scroll_ -= (float)delta / 120.0f * 46.0f * 3.0f;
        if (table_scroll_ < 0.0f) table_scroll_ = 0.0f;
        if (table_scroll_ > table_max_scroll_) table_scroll_ = table_max_scroll_;
        invalidate();
    }
}

void App::on_char(wchar_t ch)
{
    std::wstring *field = active_field();
    if (!field) return;
    if (!preedit_.empty()) clear_preedit();
    if (caret_pos_ > field->size()) caret_pos_ = field->size();
    if (ch == 8) {
        if (has_selection()) {
            delete_selection();
        } else if (caret_pos_ > 0) {
            field->erase(caret_pos_ - 1, 1);
            caret_pos_--;
            sel_anchor_ = caret_pos_;
            if (focus_field_ == 1) table_scroll_ = 0.0f;
        }
    } else if (ch >= 32 && ch != 127) {
        if (has_selection()) delete_selection();
        field->insert(field->begin() + (ptrdiff_t)caret_pos_, ch);
        caret_pos_++;
        sel_anchor_ = caret_pos_;
        if (focus_field_ == 1) table_scroll_ = 0.0f;
    }
    caret_on_ = true;
    invalidate();
}

void App::on_key_down(WPARAM key)
{
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (key == VK_TAB) {
        move_tab_focus(shift);
        return;
    }
    if (key == VK_ESCAPE) {
        clear_preedit();
        if (open_combo_ >= 0)
            open_combo_ = -1;
        else if (menu_kind_ != 0)
            menu_kind_ = 0;
        else if (dialog_ != 0)
            dialog_ = 0;
        else if (key_focus_action_ != 0) {
            key_focus_action_ = 0;
            key_focus_param_ = 0;
        } else if (focus_field_ == 1 && !filter_text_.empty()) {
            filter_text_.clear();
            caret_pos_ = 0;
            sel_anchor_ = 0;
            field_scroll_ = 0.0f;
            table_scroll_ = 0.0f;
        } else {
            focus_field_ = 0;
            mouse_selecting_ = false;
        }
        invalidate();
        return;
    }
    if (std::wstring *field = active_field()) {
        if (caret_pos_ > field->size()) caret_pos_ = field->size();
        if (sel_anchor_ > field->size()) sel_anchor_ = caret_pos_;
        if (ctrl && key == 'A') {
            sel_anchor_ = 0;
            caret_pos_ = field->size();
            caret_on_ = true;
            invalidate();
            return;
        }
        if (ctrl && (key == 'C' || key == 'X')) {
            if (has_selection()) {
                const size_t lo = std::min(selection_lo(), field->size());
                const size_t hi = std::min(selection_hi(), field->size());
                clipboard_set_text(hwnd_, field->substr(lo, hi - lo));
                if (key == 'X') {
                    delete_selection();
                    caret_on_ = true;
                    invalidate();
                }
            }
            return;
        }
        if (ctrl && key == 'V') {
            const std::wstring paste = clipboard_get_text(hwnd_);
            if (!paste.empty()) {
                if (has_selection()) delete_selection();
                if (caret_pos_ > field->size()) caret_pos_ = field->size();
                field->insert(caret_pos_, paste);
                caret_pos_ += paste.size();
                sel_anchor_ = caret_pos_;
                if (focus_field_ == 1) table_scroll_ = 0.0f;
                caret_on_ = true;
                invalidate();
            }
            return;
        }
        if (key == VK_BACK) {
            on_char(8);
            return;
        }
        if (key == VK_DELETE) {
            if (has_selection()) {
                delete_selection();
            } else if (caret_pos_ < field->size()) {
                field->erase(caret_pos_, 1);
                sel_anchor_ = caret_pos_;
                if (focus_field_ == 1) table_scroll_ = 0.0f;
            }
            caret_on_ = true;
            invalidate();
            return;
        }
        if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END) {
            size_t target = caret_pos_;
            if (key == VK_LEFT)
                target = caret_pos_ > 0 ? caret_pos_ - 1 : 0;
            else if (key == VK_RIGHT)
                target = caret_pos_ < field->size() ? caret_pos_ + 1 : field->size();
            else if (key == VK_HOME)
                target = 0;
            else
                target = field->size();
            caret_pos_ = target;
            if (!shift) sel_anchor_ = caret_pos_;
            caret_on_ = true;
            invalidate();
            return;
        }
        if (key == VK_RETURN) {
            if (focus_field_ == 1) {
                focus_field_ = 0;
                mouse_selecting_ = false;
                invalidate();
            }
            return;
        }
    }
    if ((key == VK_SPACE || key == VK_RETURN) && key_focus_action_ != 0) {
        if (activate_key_focus()) return;
    }
}

/* ================= 动作处理 ================= */

void App::on_action(int action, unsigned long long param)
{
    switch (action) {
    case ACT_TAB_CONVERT:
        dialog_ = 0;
        break;
    case ACT_TAB_ABOUT:
    case ACT_TOP_ABOUT:
        dialog_ = 3;
        open_combo_ = -1;
        menu_kind_ = 0;
        break;
    case ACT_TOP_SETTINGS:
        open_settings();
        break;
    case ACT_ADD_FILES:
    case ACT_EMPTY_FILES:
        if (!busy()) choose_files_dialog();
        break;
    case ACT_ADD_FOLDER:
    case ACT_EMPTY_FOLDER:
        if (!busy()) choose_folder_dialog();
        break;
    case ACT_NETEASE:
    case ACT_EMPTY_NETEASE:
        if (!busy()) detect_netease();
        break;
    case ACT_SELECT_MENU:
        if (!busy() && !entries_.empty()) {
            menu_kind_ = 1;
            menu_x_ = select_anchor_.l;
            menu_y_ = select_anchor_.b + 4.0f;
        }
        break;
    case ACT_FILTER:
        focus_field_ = 1;
        caret_pos_ = filter_text_.size();
        sel_anchor_ = caret_pos_;
        clear_preedit();
        key_focus_action_ = 0;
        key_focus_param_ = 0;
        break;
    case ACT_FILTER_CLEAR:
        filter_text_.clear();
        table_scroll_ = 0.0f;
        focus_field_ = 1;
        caret_pos_ = 0;
        sel_anchor_ = 0;
        field_scroll_ = 0.0f;
        clear_preedit();
        break;
    case ACT_CLEAR:
        if (!busy() && !entries_.empty()) clear_entries();
        break;
    case ACT_REMOVE_SELECTED:
        if (!busy()) remove_selected();
        break;
    case ACT_EXPORT_COVER:
        if (!busy()) export_covers();
        break;
    case ACT_SELECT_ALL:
        if (!busy()) toggle_visible_selectable();
        break;
    case ACT_SORT: {
        int col = (int)param;
        if (sort_col_ == col) {
            sort_asc_ = !sort_asc_;
        } else {
            sort_col_ = col;
            sort_asc_ = true;
        }
        break;
    }
    case ACT_ROW:
        selected_id_ = param;
        break;
    case ACT_ROW_CHECK:
        if (!busy()) {
            Entry *e = find_entry(param);
            if (e && is_convertible(*e)) e->selected = !e->selected;
        }
        break;
    case ACT_CHANGE_DIR:
        choose_output_dir();
        break;
    case ACT_OPEN_DIR:
        open_output();
        break;
    case ACT_OPTIONS:
    case ACT_EMPTY_OPTIONS:
        open_options();
        break;
    case ACT_START:
        start_conversion();
        break;
    case ACT_CANCEL:
        cancel_conversion();
        break;
    case ACT_MENU_ITEM: {
        int idx = (int)param;
        if (menu_kind_ == 1) {
            apply_selection_mode(idx);
        } else if (menu_kind_ == 2) {
            Entry *e = find_entry(menu_entry_);
            if (e) {
                switch (idx) {
                case 0:
                    if (!e->output.empty() && file_exists(e->output)) reveal_file(e->output);
                    break;
                case 1:
                    if (!e->source_removed && file_exists(e->source)) reveal_file(e->source);
                    break;
                case 2:
                    open_output();
                    break;
                case 3:
                    if (!busy()) remove_entry(e->id);
                    break;
                default:
                    break;
                }
            }
        }
        menu_kind_ = 0;
        break;
    }
    case ACT_MASK:
        if (dialog_ != 1) {
            dialog_ = 0;
            open_combo_ = -1;
        }
        break;
    case ACT_OPT_SAVE:
        save_options();
        break;
    case ACT_OPT_CANCEL:
        dialog_ = 0;
        open_combo_ = -1;
        break;
    case ACT_OPT_DIR_CHANGE:
        if (dialog_ == 1) {
            std::wstring picked;
            if (choose_folder_dialog_title(L"选择输出目录", draft_dir_, picked)) draft_dir_ = picked;
        }
        break;
    case ACT_OPT_COVER_CHANGE:
    case ACT_OPT_COVER_CHOOSE:
        if (dialog_ == 1) {
            std::wstring picked;
            std::wstring start = draft_cover_dir_.empty() ? draft_dir_ : draft_cover_dir_;
            if (choose_folder_dialog_title(L"选择封面保存目录", start, picked)) draft_cover_dir_ = picked;
        }
        break;
    case ACT_OPT_COVER_CLEAR:
        if (dialog_ == 1) draft_cover_dir_.clear();
        break;
    case ACT_OPT_TEMPLATE:
        if (dialog_ == 1 && draft_.layout == 4) focus_field_ = 2;
        break;
    case ACT_OPT_COMBO: {
        int id = (int)param;
        open_combo_ = (open_combo_ == id) ? -1 : id;
        break;
    }
    case ACT_OPT_CHECK:
        if (dialog_ == 1) {
            switch (param) {
            case OPT_BIT_TAGS: draft_.tags = !draft_.tags; break;
            case OPT_BIT_COVER: draft_.cover = !draft_.cover; break;
            case OPT_BIT_REPLACE: draft_.replace_existing = !draft_.replace_existing; break;
            case OPT_BIT_EXPORT_COVER: draft_.export_cover = !draft_.export_cover; break;
            case OPT_BIT_PLAYLIST: draft_.playlist = !draft_.playlist; break;
            case OPT_BIT_SAVE_LYRICS: draft_.save_lyrics = !draft_.save_lyrics; break;
            case OPT_BIT_EMBED_LYRICS: draft_.embed_lyrics = !draft_.embed_lyrics; break;
            case OPT_BIT_TRANSLATION: draft_.translation = !draft_.translation; break;
            case OPT_BIT_ROMANIZATION: draft_.romanization = !draft_.romanization; break;
            default: break;
            }
        }
        break;
    case ACT_COMBO_ITEM: {
        int id = open_combo_;
        int value = (int)param;
        open_combo_ = -1;
        if (dialog_ == 1) {
            switch (id) {
            case COMBO_LAYOUT: draft_.layout = value; break;
            case COMBO_NAME: draft_.name_format = value; break;
            case COMBO_CONFLICT: draft_.conflict = value; break;
            case COMBO_CLEANUP: draft_.source_cleanup = value; break;
            default: break;
            }
        } else if (dialog_ == 2 && id == COMBO_THEME) {
            settings_.theme_mode = value;
            apply_theme();
            save_settings(config_root_, settings_);
            log_info(L"程序主题切换为：%s", theme_label(value));
        }
        break;
    }
    case ACT_SET_CLOSE:
        dialog_ = 0;
        open_combo_ = -1;
        break;
    case ACT_SET_CONTEXT_MENU:
        toggle_shell_menu(!reg_checked_);
        break;
    case ACT_ABOUT_CLOSE:
        dialog_ = 0;
        break;
    case ACT_ABOUT_CONFIG_DIR:
        ensure_directory(config_root_);
        open_folder(config_root_);
        break;
    case ACT_ABOUT_REPO:
        open_url(kRepoUrl);
        break;
    case ACT_ABOUT_CHECK_UPDATE:
        start_update_check();
        break;
    case ACT_ABOUT_DOWNLOAD:
        if (!update_url_.empty()) open_url(update_url_);
        break;
    default:
        break;
    }
    invalidate();
}

/* ================= 收件箱与后台消息 ================= */

void App::drain_inbox()
{
    if (!inbox_) return;
    inbox_->posted.store(false);
    std::deque<Incoming> local;
    {
        std::lock_guard<std::mutex> lock(inbox_->m);
        local.swap(inbox_->q);
    }
    if (!local.empty()) {
        for (auto &msg : local) handle_incoming(msg);
        invalidate();
    }
    poll_update_watchdog();
}

void App::handle_incoming(Incoming &msg)
{
    switch (msg.kind) {
    case IN_SCAN_ENTRY: {
        Entry e;
        e.id = next_id_++;
        e.source = std::move(msg.source);
        e.input_root = std::move(msg.input_root);
        e.file_name = file_name_of(e.source);
        e.profile = msg.profile;
        e.audio_format = std::move(msg.audio_format);
        e.cover_format = std::move(msg.cover_format);
        e.source_size = msg.source_size;
        e.audio_size = msg.audio_size;
        e.message = msg.detail;
        e.selected = (e.profile == NCM_PROFILE_CLASSIC);
        if (e.profile == NCM_PROFILE_CLASSIC) {
            e.state = ST_READY;
            if (msg.has_meta) {
                auto holder = std::make_shared<MetaHolder>();
                holder->meta = msg.meta;
                holder->valid = true;
                msg.meta = ncm_track_meta{};
                msg.has_meta = false;
                e.meta = holder;
            }
        } else {
            e.state = ST_UNSUPPORTED;
        }
        entries_.push_back(std::move(e));
        break;
    }
    case IN_SCAN_DONE:
        if (scanning_jobs_ > 0) scanning_jobs_--;
        if (msg.found == 0) {
            set_toast(0, L"没有找到 NCM 文件");
        } else {
            log_info(L"扫描完成：共加载 %zu 个文件条目", msg.found);
        }
        break;
    case IN_EXPORT_STAGE: {
        Entry *e = find_entry(msg.entry_id);
        if (e) {
            e->state = ST_CONVERTING;
            e->message = "正在导出封面";
        }
        break;
    }
    case IN_EXPORT_ITEM: {
        export_done_++;
        Entry *e = find_entry(msg.entry_id);
        if (msg.ok) {
            log_info(L"封面已导出：%s -> %s", e ? e->source.c_str() : L"", msg.path.c_str());
            if (e) {
                e->state = ST_DONE;
                e->message = "封面已导出";
                e->output = msg.path;
            }
        } else {
            export_fail_++;
            if (export_first_error_.empty()) export_first_error_ = msg.message;
            log_error(L"导出封面失败：" + (e ? e->source : std::wstring()),
                      L"输出目录：" + export_dir_ + L"\r\n错误详情：" + msg.message);
            if (e) {
                e->state = ST_FAILED;
                e->message = to_utf8(msg.message);
            }
        }
        break;
    }
    case IN_EXPORT_DONE: {
        exporting_ = false;
        if (export_fail_ > 0) {
            std::wstring text = L"已导出 " + std::to_wstring(export_done_ - export_fail_) + L" 个封面，" +
                                std::to_wstring(export_fail_) + L" 个失败";
            set_toast(2, text);
            log_warn(L"批量导出封面结束：成功 %d 个，失败 %d 个", export_done_ - export_fail_, export_fail_);
        } else {
            set_toast(0, L"已导出 " + std::to_wstring(export_done_) + L" 个封面");
            log_info(L"批量导出封面结束：成功 %d 个，失败 0 个", export_done_);
        }
        break;
    }
    case IN_UPDATE_DONE: {
        update_done_flag_.reset();
        update_state_ = msg.update_status;
        update_tag_ = msg.tag;
        update_url_ = msg.url;
        update_error_ = msg.error;
        if (update_state_ == UPD_AVAILABLE) {
            log_info(L"检查更新：发现新版本 %s", update_tag_.c_str());
        } else if (update_state_ == UPD_UPTODATE) {
            log_info(L"检查更新：当前已是最新版本（v%hs）", NCM_OUI_VERSION);
        } else if (update_state_ == UPD_FAILED) {
            log_error(L"检查更新失败", update_error_);
            log_warn(L"检查更新失败：%s", update_error_.c_str());
        }
        break;
    }
    case IN_PIPE_PATHS: {
        if (hwnd_) {
            ShowWindow(hwnd_, SW_RESTORE);
            SetForegroundWindow(hwnd_);
        }
        if (msg.paths.empty()) break;
        if (busy()) {
            log_warn(L"收到右键菜单转交的文件，但当前正忙，已忽略");
            break;
        }
        std::vector<std::wstring> files;
        std::wstring joined;
        for (const auto &p : msg.paths) {
            if (!file_exists(p)) continue;
            files.push_back(p);
            if (!joined.empty()) joined += L"；";
            joined += p;
        }
        if (files.empty()) break;
        log_info(L"从右键菜单添加 %zu 个文件：%s", files.size(), joined.c_str());
        add_paths(files);
        break;
    }
    default:
        break;
    }
}

/* ================= 扫描 / 选择文件 ================= */

void App::add_paths(const std::vector<std::wstring> &paths)
{
    if (paths.empty() || !scan_ || busy()) return;
    std::wstring joined;
    for (const auto &p : paths) {
        if (!joined.empty()) joined += L"；";
        joined += p;
    }
    log_info(L"开始扫描 %zu 个来源：%s", paths.size(), joined.c_str());
    {
        std::lock_guard<std::mutex> lock(scan_->job_mutex);
        scan_->jobs.push_back(paths);
    }
    scanning_jobs_++;
    scan_->cv.notify_one();
    invalidate();
}

void App::choose_files_dialog()
{
    IFileOpenDialog *dlg = NULL;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) ||
        !dlg)
        return;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    COMDLG_FILTERSPEC filters[2] = {{L"网易云 NCM 文件 (*.ncm)", L"*.ncm"}, {L"所有文件", L"*.*"}};
    dlg->SetFileTypes(2, filters);
    dlg->SetFileTypeIndex(1);
    dlg->SetTitle(L"选择 NCM 文件");
    std::vector<std::wstring> paths;
    if (SUCCEEDED(dlg->Show(hwnd_))) {
        IShellItemArray *items = NULL;
        if (SUCCEEDED(dlg->GetResults(&items)) && items) {
            DWORD count = 0;
            items->GetCount(&count);
            for (DWORD i = 0; i < count; ++i) {
                IShellItem *item = NULL;
                if (SUCCEEDED(items->GetItemAt(i, &item)) && item) {
                    PWSTR text = NULL;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text)) && text) {
                        paths.push_back(text);
                        CoTaskMemFree(text);
                    }
                    item->Release();
                }
            }
            items->Release();
        }
    }
    dlg->Release();
    if (!paths.empty()) add_paths(paths);
}

bool App::choose_folder_dialog_title(const wchar_t *title, const std::wstring &initial,
                                     std::wstring &out)
{
    IFileOpenDialog *dlg = NULL;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) ||
        !dlg)
        return false;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title);
    if (!initial.empty()) {
        IShellItem *folder = NULL;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), NULL, IID_PPV_ARGS(&folder))) &&
            folder) {
            dlg->SetFolder(folder);
            folder->Release();
        }
    }
    bool ok = false;
    if (SUCCEEDED(dlg->Show(hwnd_))) {
        IShellItem *result = NULL;
        if (SUCCEEDED(dlg->GetResult(&result)) && result) {
            PWSTR text = NULL;
            if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &text)) && text) {
                out = text;
                CoTaskMemFree(text);
                ok = true;
            }
            result->Release();
        }
    }
    dlg->Release();
    return ok;
}

void App::choose_folder_dialog()
{
    std::wstring picked;
    if (choose_folder_dialog_title(L"选择包含 NCM 文件的文件夹", output_dir_, picked))
        add_paths({picked});
}

void App::choose_output_dir()
{
    if (busy()) return;
    std::wstring picked;
    if (choose_folder_dialog_title(L"选择输出目录", output_dir_, picked)) {
        output_dir_ = picked;
        settings_.output_dir =
            (lowercase_path(picked) == lowercase_path(default_output_dir())) ? L"" : picked;
        save_settings(config_root_, settings_);
        log_info(L"输出目录已更改为：%s", output_dir_.c_str());
        invalidate();
    }
}

void App::detect_netease()
{
    if (busy()) return;
    ncm_path_list list;
    ncm_path_list_init(&list);
    ncm_probe_detect(&list);
    std::vector<std::wstring> found;
    for (size_t i = 0; i < list.count; ++i) {
        if (list.items[i]) found.push_back(list.items[i]);
    }
    ncm_path_list_free(&list);
    if (found.empty()) {
        log_warn(L"未检测到网易云音乐本地下载目录，转为手动选择文件夹");
        set_toast(1, L"未检测到网易云音乐默认下载目录，请手动添加文件夹");
        choose_folder_dialog();
        invalidate();
        return;
    }
    add_paths(found);
}

void App::open_folder(const std::wstring &path)
{
    ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

void App::open_output()
{
    if (!ensure_directory(output_dir_))
        log_warn(L"创建输出目录失败：%s", output_dir_.c_str());
    open_folder(output_dir_);
}

void App::reveal_file(const std::wstring &path)
{
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(NULL, L"open", L"explorer.exe", args.c_str(), NULL, SW_SHOWNORMAL);
}

void App::open_url(const std::wstring &url)
{
    ShellExecuteW(NULL, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

void App::clear_entries()
{
    if (busy()) return;
    if (scan_) {
        std::lock_guard<std::mutex> lock(scan_->path_mutex);
        for (const auto &e : entries_) scan_->known.erase(e.source);
    }
    entries_.clear();
    selected_id_ = 0;
    table_scroll_ = 0.0f;
    log_info(L"已清空列表");
    invalidate();
}

void App::remove_entry(unsigned long long id)
{
    if (busy()) return;
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->id == id) {
            if (scan_) {
                std::lock_guard<std::mutex> lock(scan_->path_mutex);
                scan_->known.erase(it->source);
            }
            entries_.erase(it);
            if (selected_id_ == id) selected_id_ = 0;
            break;
        }
    }
    invalidate();
}

void App::remove_selected()
{
    if (busy()) return;
    if (scan_) {
        std::lock_guard<std::mutex> lock(scan_->path_mutex);
        for (const auto &e : entries_) {
            if (e.selected) scan_->known.erase(e.source);
        }
    }
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const Entry &e) { return e.selected; }),
                   entries_.end());
    if (selected_id_ && !find_entry(selected_id_)) selected_id_ = 0;
    invalidate();
}

void App::apply_selection_mode(int mode)
{
    if (busy()) return;
    if (mode == 4) {
        for (auto &e : entries_) {
            if (is_convertible(e)) e.selected = false;
        }
        invalidate();
        return;
    }
    auto rows = visible_rows();
    for (size_t index : rows) {
        Entry &e = entries_[index];
        if (!is_convertible(e)) continue;
        switch (mode) {
        case 0: e.selected = true; break;
        case 1: e.selected = (e.state == ST_FAILED); break;
        case 2: e.selected = (e.state != ST_DONE && e.state != ST_SKIPPED); break;
        case 3:
            e.selected = e.selected && e.state != ST_DONE && e.state != ST_SKIPPED;
            break;
        default: break;
        }
    }
    invalidate();
}

/* ================= 转换会话 ================= */

void App::start_conversion()
{
    if (busy()) return;
    std::vector<size_t> selected = selected_convertible();
    if (selected.empty()) return;
    std::string templ_utf8;
    ncm_options opt;
    options_to_core(settings_.options, templ_utf8, opt);
    std::vector<ncm_task> tasks;
    tasks.reserve(selected.size());
    active_ids_.clear();
    for (size_t i = 0; i < selected.size(); ++i) {
        Entry &e = entries_[selected[i]];
        ncm_task t = {};
        t.id = e.id;
        t.index = (unsigned)(i + 1);
        t.source = e.source.c_str();
        t.input_root = e.input_root.c_str();
        t.audio_format = e.audio_format.empty() ? NULL : e.audio_format.c_str();
        t.audio_size = e.audio_size;
        if (e.meta && e.meta->valid) t.metadata = e.meta->meta;
        tasks.push_back(t);
        active_ids_.push_back(e.id);
    }
    char err[512] = {0};
    ncm_session *session =
        ncm_session_start(tasks.data(), tasks.size(), output_dir_.c_str(), &opt, 0, err, sizeof(err));
    if (!session) {
        std::wstring msg = to_wide(err[0] ? err : "无法开始转换");
        log_error(L"无法开始转换", msg);
        set_toast(2, L"无法开始转换：" + msg);
        invalidate();
        return;
    }
    session_ = session;
    converting_ = true;
    batch_cancelled_ = false;
    batch_warnings_.clear();
    batch_errors_ = 0;
    first_error_.clear();
    for (unsigned long long id : active_ids_) {
        Entry *e = find_entry(id);
        if (e) {
            e->state = ST_QUEUED;
            e->progress = 0;
            e->message = "等待转换";
        }
    }
    save_settings(config_root_, settings_);
    SetTimer(hwnd_, 1, 40, NULL);
    log_info(L"开始转换：%zu 个文件；输出目录：%s；目录结构：%s；命名格式：%s；冲突策略：%s；原文件处理：%s；写入标签：%d；写入封面：%d；导出封面：%d；M3U8：%d",
             active_ids_.size(), output_dir_.c_str(), layout_label(settings_.options.layout),
             name_format_label(settings_.options.name_format), conflict_label(settings_.options.conflict),
             cleanup_label(settings_.options.source_cleanup), settings_.options.tags ? 1 : 0,
             settings_.options.cover ? 1 : 0, settings_.options.export_cover ? 1 : 0,
             settings_.options.playlist ? 1 : 0);
    invalidate();
}

void App::cancel_conversion()
{
    if (!session_ || !converting_) return;
    batch_cancelled_ = true;
    ncm_session_cancel(session_);
    log_info(L"用户请求取消当前任务");
    set_toast(0, L"正在取消转换并清理临时文件");
    invalidate();
}

void App::poll_session()
{
    if (!session_) return;
    bool changed = false;
    for (;;) {
        ncm_event ev;
        memset(&ev, 0, sizeof(ev));
        int r = ncm_session_poll(session_, &ev, 0);
        if (r <= 0) {
            if (r < 0) finish_session();
            break;
        }
        handle_session_event(&ev);
        ncm_event_free(&ev);
        changed = true;
    }
    if (changed) invalidate();
}

void App::handle_session_event(ncm_event *ev)
{
    switch (ev->type) {
    case NCM_EVENT_STAGE: {
        Entry *e = find_entry(ev->id);
        if (e) {
            e->state = ST_CONVERTING;
            if (ev->message) e->message = ev->message;
        }
        break;
    }
    case NCM_EVENT_PROGRESS: {
        Entry *e = find_entry(ev->id);
        if (e) {
            int p = ev->percent;
            if (p < 0) p = 0;
            if (p > 100) p = 100;
            e->progress = p;
        }
        break;
    }
    case NCM_EVENT_FINISHED: {
        Entry *e = find_entry(ev->id);
        RowState st = ST_FAILED;
        switch (ev->state) {
        case NCM_ROW_DONE: st = ST_DONE; break;
        case NCM_ROW_SKIPPED: st = ST_SKIPPED; break;
        case NCM_ROW_CANCELLED: st = ST_CANCELLED; break;
        default: st = ST_FAILED; break;
        }
        std::string msg = ev->message ? ev->message : "";
        if (e) {
            e->state = st;
            if (st == ST_DONE || st == ST_SKIPPED) e->progress = 100;
            e->message = msg;
            if (ev->output) e->output = ev->output;
            if (ev->source_removed) {
                e->source_removed = true;
                e->selected = false;
            }
        }
        if (st == ST_DONE) {
            const std::string full = "已完成";
            const std::string prefix = "已完成；";
            if (msg.compare(0, prefix.size(), prefix) == 0) {
                std::wstring tail = to_wide(msg.substr(prefix.size()));
                bool cleanup_only = tail.compare(0, 3, L"原文件") == 0 ||
                                    tail.find(L"移入回收站") != std::wstring::npos;
                if (!tail.empty() && !cleanup_only) batch_warnings_.push_back(tail);
            } else if (msg.size() > full.size() && msg.compare(0, full.size(), full) == 0) {
                std::wstring tail = to_wide(msg.substr(full.size()));
                if (!tail.empty()) batch_warnings_.push_back(tail);
            }
        } else if (st == ST_FAILED) {
            batch_errors_++;
            if (first_error_.empty()) first_error_ = to_wide(msg.empty() ? "转换失败" : msg);
            log_error(L"转换失败：" + (e ? e->source : std::wstring()), to_wide(msg));
        } else if (st == ST_SKIPPED) {
            log_warn(L"跳过转换（目标文件已存在）：%s", e ? e->source.c_str() : L"");
        }
        break;
    }
    case NCM_EVENT_BATCH_DONE: {
        if (ev->playlist && ev->playlist[0]) {
            log_info(L"M3U8 已保存：%s", ev->playlist);
            set_toast(0, std::wstring(L"M3U8 已保存：") + ev->playlist);
        } else if (ev->warning && ev->warning[0]) {
            batch_warnings_.push_back(to_wide(ev->warning));
        }
        break;
    }
    default:
        break;
    }
}

void App::finish_session()
{
    if (session_) {
        ncm_session_destroy(session_);
        session_ = nullptr;
    }
    if (hwnd_) KillTimer(hwnd_, 1);
    converting_ = false;
    active_ids_.clear();
    int done = 0, skipped = 0, failed = 0;
    for (const auto &e : entries_) {
        if (e.state == ST_DONE)
            done++;
        else if (e.state == ST_SKIPPED)
            skipped++;
        else if (e.state == ST_FAILED)
            failed++;
    }
    if (batch_errors_ > 0) {
        set_toast(2, std::to_wstring(batch_errors_) + L" 个文件转换失败：" + first_error_);
        log_warn(L"批量转换存在 %d 个失败任务，详情见 error.log", batch_errors_);
    }
    for (const auto &w : batch_warnings_) {
        if (w.empty()) continue;
        log_warn(L"转换警告：%s", w.c_str());
        set_toast(1, w);
    }
    log_info(L"批量转换结束：完成 %d 个，跳过 %d 个，失败 %d 个%s", done, skipped, failed,
             batch_cancelled_ ? L"（已取消）" : L"");
    invalidate();
}

/* ================= 导出封面 ================= */

void App::export_covers()
{
    if (busy()) return;
    std::vector<size_t> selected = selected_convertible();
    if (selected.empty()) return;
    std::wstring target = settings_.cover_output_dir;
    if (!target.empty()) {
        if (!ensure_directory(target)) {
            log_error(L"无法创建封面保存目录", L"封面目录：" + target);
            set_toast(2, L"无法创建封面保存目录：" + target);
            invalidate();
            return;
        }
    } else {
        std::wstring picked;
        if (!choose_folder_dialog_title(L"选择封面保存目录", output_dir_, picked)) return;
        target = picked;
    }
    std::string templ_utf8;
    ncm_options opt;
    options_to_core(settings_.options, templ_utf8, opt);
    struct ExportJob {
        unsigned long long id;
        std::wstring source;
        std::wstring input_root;
        unsigned index;
    };
    std::vector<ExportJob> jobs;
    for (size_t i = 0; i < selected.size(); ++i) {
        Entry &e = entries_[selected[i]];
        jobs.push_back(ExportJob{e.id, e.source, e.input_root, (unsigned)(i + 1)});
        e.state = ST_QUEUED;
        e.message = "等待导出封面";
    }
    exporting_ = true;
    export_dir_ = target;
    export_total_ = (int)jobs.size();
    export_done_ = 0;
    export_fail_ = 0;
    export_first_error_.clear();
    auto inbox = inbox_;
    std::wstring dir = target;
    std::thread([inbox, jobs, opt, templ_utf8, dir]() mutable {
        opt.template_ = templ_utf8.c_str();
        for (const ExportJob &job : jobs) {
            Incoming stage;
            stage.kind = IN_EXPORT_STAGE;
            stage.entry_id = job.id;
            inbox->push(std::move(stage));
            Incoming msg;
            msg.kind = IN_EXPORT_ITEM;
            msg.entry_id = job.id;
            ncm_track_meta meta = {};
            char *fmt = NULL;
            unsigned long long asz = 0;
            char err[512] = {0};
            int rc = ncm_task_fill_meta(job.source.c_str(), &fmt, &asz, &meta, err, sizeof(err));
            if (rc != 0) {
                msg.ok = false;
                msg.message = to_wide(err[0] ? err : "读取元数据失败");
                ncm_track_meta_free(&meta);
            } else {
                wchar_t *out_path = NULL;
                err[0] = 0;
                int r2 = ncm_export_cover_only(job.source.c_str(), &meta, &opt, dir.c_str(), job.index,
                                               job.input_root.c_str(), &out_path, err, sizeof(err));
                if (r2 == 0 && out_path) {
                    msg.ok = true;
                    msg.path = out_path;
                    ncm_free(out_path);
                } else {
                    msg.ok = false;
                    msg.message = to_wide(err[0] ? err : "导出封面失败");
                }
                ncm_track_meta_free(&meta);
            }
            free(fmt);
            inbox->push(std::move(msg));
        }
        Incoming done;
        done.kind = IN_EXPORT_DONE;
        inbox->push(std::move(done));
    }).detach();
    log_info(L"开始批量导出封面：%zu 个文件，输出目录：%s", jobs.size(), target.c_str());
    invalidate();
}

/* ================= 弹窗与设置 ================= */

void App::open_options()
{
    if (busy()) return;
    draft_ = settings_.options;
    draft_dir_ = output_dir_;
    draft_cover_dir_ = settings_.cover_output_dir;
    draft_error_.clear();
    opt_scroll_ = 0.0f;
    dialog_ = 1;
    open_combo_ = -1;
    menu_kind_ = 0;
    focus_field_ = 0;
    invalidate();
}

void App::save_options()
{
    std::wstring err;
    if (!validate_options(draft_, err)) {
        draft_error_ = err;
        log_warn(L"转换设置校验未通过：%s", err.c_str());
        invalidate();
        return;
    }
    if (draft_dir_.empty()) {
        draft_error_ = L"保存目录不能为空";
        invalidate();
        return;
    }
    settings_.options = draft_;
    output_dir_ = draft_dir_;
    settings_.output_dir =
        (lowercase_path(draft_dir_) == lowercase_path(default_output_dir())) ? L"" : draft_dir_;
    settings_.cover_output_dir = draft_cover_dir_;
    save_settings(config_root_, settings_);
    draft_error_.clear();
    dialog_ = 0;
    open_combo_ = -1;
    focus_field_ = 0;
    log_info(L"转换设置已保存");
    invalidate();
}

void App::open_settings()
{
    reg_checked_ = shell_menu_registered();
    settings_error_.clear();
    dialog_ = 2;
    open_combo_ = -1;
    menu_kind_ = 0;
    focus_field_ = 0;
    invalidate();
}

void App::toggle_shell_menu(bool enabled)
{
    std::wstring err;
    bool ok = enabled ? shell_menu_register(err) : shell_menu_unregister(err);
    if (ok) {
        reg_checked_ = enabled;
        settings_error_.clear();
        log_info(L"右键菜单已%s", enabled ? L"启用" : L"取消");
    } else {
        settings_error_ = L"设置右键菜单失败：" + err;
        log_warn(L"%s", settings_error_.c_str());
    }
    invalidate();
}

void App::start_update_check()
{
    if (update_state_ == UPD_CHECKING) return;
    update_state_ = UPD_CHECKING;
    update_tag_.clear();
    update_url_.clear();
    update_error_.clear();
    log_info(L"开始检查更新：请求 GitHub 最新 Release");
    auto inbox = inbox_;
    auto done = std::make_shared<std::atomic<bool>>(false);
    update_done_flag_ = done;
    std::thread([inbox, done]() {
        update_thread_main(inbox);
        done->store(true);
    }).detach();
    invalidate();
}

void App::poll_update_watchdog()
{
    if (update_state_ != UPD_CHECKING) return;
    if (!update_done_flag_ || !update_done_flag_->load()) return;
    /* 队列里可能已有结果消息但尚未派发，避免误判为异常中断 */
    if (inbox_) {
        std::lock_guard<std::mutex> lock(inbox_->m);
        for (const auto &m : inbox_->q) {
            if (m.kind == IN_UPDATE_DONE) return;
        }
    }
    update_done_flag_.reset();
    update_state_ = UPD_FAILED;
    update_error_ = L"后台线程提前退出";
    update_tag_.clear();
    update_url_.clear();
    log_error(L"检查更新异常中断", L"检查更新线程在返回结果前退出，未收到任何更新信息。");
    log_warn(L"检查更新异常中断：后台线程提前退出");
    invalidate();
}

/* ================= 自检 ================= */

void App::selftest_tick()
{
    if (selftest_finished_) return;
    ULONGLONG now = GetTickCount64();
    if (now - selftest_start_ > 45000) {
        write_selftest_report(false, L"timeout");
        return;
    }
    drain_inbox();
    if (scanning_jobs_ > 0 || converting_ || exporting_) return;
    if (selftest_convert_ && selftest_stage_ == 0) {
        selftest_stage_ = 1;
        bool any = false;
        for (auto &e : entries_) {
            if (is_convertible(e)) {
                e.selected = true;
                any = true;
            }
        }
        if (any) {
            start_conversion();
            return;
        }
        write_selftest_report(false, L"no-convertible");
        return;
    }
    if (selftest_convert_ && selftest_stage_ == 1) {
        bool ok = true;
        size_t done = 0;
        for (const auto &e : entries_) {
            if (e.state == ST_FAILED) ok = false;
            if (e.state == ST_DONE) done++;
        }
        if (done == 0) ok = false;
        write_selftest_report(ok, ok ? L"ok" : L"convert-failed");
        return;
    }
    bool ok = !entries_.empty();
    write_selftest_report(ok, ok ? L"ok" : L"no-entries");
}

void App::write_selftest_report(bool ok, const wchar_t *reason)
{
    if (selftest_finished_) return;
    selftest_finished_ = true;
    if (hwnd_) KillTimer(hwnd_, 4);
    size_t total = entries_.size();
    size_t done = 0, failed = 0, skipped = 0, unsupported = 0;
    for (const auto &e : entries_) {
        switch (e.state) {
        case ST_DONE: done++; break;
        case ST_FAILED: failed++; break;
        case ST_SKIPPED: skipped++; break;
        case ST_UNSUPPORTED: unsupported++; break;
        default: break;
        }
    }
    std::wstring report = L"ok=" + std::wstring(ok ? L"1" : L"0") + L"\nreason=" + reason +
                          L"\nentries=" + std::to_wstring(total) + L"\ndone=" + std::to_wstring(done) +
                          L"\nskipped=" + std::to_wstring(skipped) + L"\nfailed=" + std::to_wstring(failed) +
                          L"\nunsupported=" + std::to_wstring(unsupported) + L"\n";
    if (!selftest_out_.empty()) write_file_bytes(selftest_out_, to_utf8(report));
    log_info(L"自检结束：ok=%d，原因：%s，条目 %zu，完成 %zu，失败 %zu", ok ? 1 : 0, reason, total, done,
             failed);
    selftest_code_ = ok ? 0 : (total == 0 ? 3 : 1);
    if (hwnd_) DestroyWindow(hwnd_);
}

int gui_run(HINSTANCE inst, const GuiLaunch &launch)
{
    App app(inst, launch);
    return app.run();
}
