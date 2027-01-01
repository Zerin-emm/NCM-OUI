// NCM-OUI GUI 内部共享声明：状态、线程消息、动作枚举。
#pragma once

#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "config.h"
#include "ui.h"

enum RowState {
    ST_READY = 0,
    ST_QUEUED,
    ST_CONVERTING,
    ST_DONE,
    ST_SKIPPED,
    ST_FAILED,
    ST_CANCELLED,
    ST_UNSUPPORTED
};

enum IncomingKind {
    IN_SCAN_ENTRY = 1,
    IN_SCAN_DONE,
    IN_EXPORT_STAGE,
    IN_EXPORT_ITEM,
    IN_EXPORT_DONE,
    IN_UPDATE_DONE,
    IN_PIPE_PATHS
};

enum Action {
    ACT_NONE = 0,
    ACT_TAB_CONVERT,
    ACT_TAB_ABOUT,
    ACT_TOP_SETTINGS,
    ACT_TOP_ABOUT,
    ACT_ADD_FILES,
    ACT_ADD_FOLDER,
    ACT_NETEASE,
    ACT_SELECT_MENU,
    ACT_FILTER,
    ACT_FILTER_CLEAR,
    ACT_CLEAR,
    ACT_REMOVE_SELECTED,
    ACT_EXPORT_COVER,
    ACT_SELECT_ALL,
    ACT_SORT,
    ACT_ROW,
    ACT_ROW_CHECK,
    ACT_SCROLL_TABLE,
    ACT_SCROLL_OPTIONS,
    ACT_EMPTY_FILES,
    ACT_EMPTY_FOLDER,
    ACT_EMPTY_NETEASE,
    ACT_EMPTY_OPTIONS,
    ACT_CHANGE_DIR,
    ACT_OPEN_DIR,
    ACT_OPTIONS,
    ACT_START,
    ACT_CANCEL,
    ACT_MENU_ITEM,
    ACT_MASK,
    ACT_OPT_SAVE,
    ACT_OPT_CANCEL,
    ACT_OPT_DIR_CHANGE,
    ACT_OPT_COVER_CHANGE,
    ACT_OPT_COVER_CHOOSE,
    ACT_OPT_COVER_CLEAR,
    ACT_OPT_TEMPLATE,
    ACT_OPT_COMBO,
    ACT_OPT_CHECK,
    ACT_COMBO,
    ACT_COMBO_ITEM,
    ACT_SET_CLOSE,
    ACT_SET_CONTEXT_MENU,
    ACT_ABOUT_CLOSE,
    ACT_ABOUT_CONFIG_DIR,
    ACT_ABOUT_REPO,
    ACT_ABOUT_CHECK_UPDATE,
    ACT_ABOUT_DOWNLOAD
};

enum OptionBit {
    OPT_BIT_TAGS = 0,
    OPT_BIT_COVER,
    OPT_BIT_REPLACE,
    OPT_BIT_EXPORT_COVER,
    OPT_BIT_PLAYLIST,
    OPT_BIT_SAVE_LYRICS,
    OPT_BIT_EMBED_LYRICS,
    OPT_BIT_TRANSLATION,
    OPT_BIT_ROMANIZATION
};

enum ComboId {
    COMBO_LAYOUT = 0,
    COMBO_NAME,
    COMBO_CONFLICT,
    COMBO_CLEANUP,
    COMBO_THEME,
    COMBO_COUNT
};

enum UpdateState {
    UPD_IDLE = 0,
    UPD_CHECKING,
    UPD_UPTODATE,
    UPD_AVAILABLE,
    UPD_FAILED
};

struct ComboItem {
    int value;
    const wchar_t *label;
};

struct MetaHolder {
    ncm_track_meta meta = {};
    bool valid = false;
    ~MetaHolder()
    {
        if (valid) ncm_track_meta_free(&meta);
    }
};

struct Entry {
    unsigned long long id = 0;
    std::wstring source;
    std::wstring input_root;
    std::wstring file_name;
    bool selected = false;
    int profile = 0;
    std::string audio_format;
    std::string cover_format;
    uint64_t audio_size = 0;
    uint64_t source_size = 0;
    std::shared_ptr<MetaHolder> meta;
    RowState state = ST_READY;
    int progress = 0;
    std::string message;
    std::wstring output;
    bool source_removed = false;
};

struct Incoming {
    int kind = 0;
    // 扫描条目
    std::wstring source;
    std::wstring input_root;
    int profile = 0;
    std::string audio_format;
    std::string cover_format;
    std::string detail;
    uint64_t audio_size = 0;
    uint64_t source_size = 0;
    bool has_meta = false;
    ncm_track_meta meta = {};
    // 扫描完成
    size_t found = 0;
    // 导出封面
    unsigned long long entry_id = 0;
    bool ok = false;
    std::wstring path;
    std::wstring message;
    // 更新检查
    int update_status = 0;
    std::wstring tag;
    std::wstring url;
    std::wstring error;
    // 管道路径
    std::vector<std::wstring> paths;

    Incoming() = default;
    ~Incoming() { cleanup(); }
    Incoming(const Incoming &) = delete;
    Incoming &operator=(const Incoming &) = delete;
    Incoming(Incoming &&other) noexcept { move_from(std::move(other)); }
    Incoming &operator=(Incoming &&other) noexcept
    {
        if (this != &other) {
            cleanup();
            move_from(std::move(other));
        }
        return *this;
    }
    void cleanup()
    {
        if (has_meta) {
            ncm_track_meta_free(&meta);
            meta = ncm_track_meta{};
            has_meta = false;
        }
    }
    void move_from(Incoming &&o)
    {
        kind = o.kind;
        source = std::move(o.source);
        input_root = std::move(o.input_root);
        profile = o.profile;
        audio_format = std::move(o.audio_format);
        cover_format = std::move(o.cover_format);
        detail = std::move(o.detail);
        audio_size = o.audio_size;
        source_size = o.source_size;
        has_meta = o.has_meta;
        if (has_meta) {
            meta = o.meta;
            o.meta = ncm_track_meta{};
            o.has_meta = false;
        }
        found = o.found;
        entry_id = o.entry_id;
        ok = o.ok;
        path = std::move(o.path);
        message = std::move(o.message);
        update_status = o.update_status;
        tag = std::move(o.tag);
        url = std::move(o.url);
        error = std::move(o.error);
        paths = std::move(o.paths);
    }
};

struct Inbox {
    std::mutex m;
    std::deque<Incoming> q;
    HWND hwnd = NULL;
    std::atomic<bool> posted{false};
    void push(Incoming &&msg)
    {
        {
            std::lock_guard<std::mutex> lock(m);
            q.push_back(std::move(msg));
        }
        /* 合并通知：队列非空期间只保留一个待处理的 WM_APP 消息，避免逐条触发重绘 */
        HWND target = hwnd;
        if (target && !posted.exchange(true)) PostMessageW(target, WM_APP + 1, 0, 0);
    }
};

struct PathLess {
    bool operator()(const std::wstring &a, const std::wstring &b) const { return a < b; }
};

struct ScanShared {
    std::mutex path_mutex;
    std::set<std::wstring, PathLess> known;
    std::mutex job_mutex;
    std::condition_variable cv;
    std::deque<std::vector<std::wstring>> jobs;
    std::atomic<bool> stop{false};
};

class GuiDropTarget;

class App {
public:
    App(HINSTANCE inst, const GuiLaunch &launch);
    ~App();
    int run();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    // ---------------- 逻辑（app.cpp） ----------------
    void on_action(int action, unsigned long long param);
    void on_mouse_down(float x, float y);
    void on_mouse_up(float x, float y);
    void on_right_click(float x, float y);
    void on_mouse_move(float x, float y);
    void on_mouse_wheel(int delta, float x, float y);
    void begin_scroll_drag(int target, float x, float y);
    void update_scroll_drag(float x, float y);
    std::wstring *active_field();
    bool has_selection() const;
    size_t selection_lo() const;
    size_t selection_hi() const;
    void delete_selection();
    size_t hit_text_index(const std::wstring &value, float rel_x);
    size_t hit_text_char_index(const std::wstring &value, float rel_x);
    void on_double_click(float x, float y);
    void clear_preedit();
    void update_ime_position();
    void on_ime_composition(LPARAM lparam);
    void move_tab_focus(bool backwards);
    bool activate_key_focus();
    void on_char(wchar_t ch);
    void on_key_down(WPARAM key);
    void drain_inbox();
    void handle_incoming(Incoming &msg);
    void add_paths(const std::vector<std::wstring> &paths);
    void choose_files_dialog();
    void choose_folder_dialog();
    bool choose_folder_dialog_title(const wchar_t *title, const std::wstring &initial,
                                    std::wstring &out);
    void choose_output_dir();
    void detect_netease();
    void open_output();
    void open_folder(const std::wstring &path);
    void reveal_file(const std::wstring &path);
    void open_url(const std::wstring &url);
    void clear_entries();
    void remove_entry(unsigned long long id);
    void remove_selected();
    void apply_selection_mode(int mode);
    void toggle_visible_selectable();
    void start_conversion();
    void cancel_conversion();
    void poll_session();
    void handle_session_event(ncm_event *ev);
    void finish_session();
    void export_covers();
    void open_options();
    void save_options();
    void open_settings();
    void toggle_shell_menu(bool enabled);
    void start_update_check();
    void poll_update_watchdog();
    void selftest_tick();
    void write_selftest_report(bool ok, const wchar_t *reason);
    void apply_theme();
    void apply_title_bar_theme();
    void check_system_theme_change();
    void invalidate();
    void set_toast(int level, const std::wstring &text);
    void next_toast();
    void clear_popups();
    void start_threads();
    void stop_threads();

    bool busy() const { return scanning_jobs_ > 0 || converting_ || exporting_; }
    bool is_convertible(const Entry &e) const
    {
        return e.profile == NCM_PROFILE_CLASSIC && !e.source_removed;
    }
    std::vector<size_t> visible_rows() const;
    std::vector<size_t> selected_convertible() const;
    bool all_visible_selected() const;
    bool any_selected() const;
    Entry *find_entry(unsigned long long id);
    static const wchar_t *profile_text(int profile);
    static const wchar_t *state_text(RowState state);
    static const wchar_t *layout_label(int v);
    static const wchar_t *name_format_label(int v);
    static const wchar_t *conflict_label(int v);
    static const wchar_t *cleanup_label(int v);
    static const wchar_t *theme_label(int v);
    int combo_value(int combo_id) const;
    std::wstring combo_label(int combo_id) const;
    bool combo_enabled(int combo_id) const;
    const ComboItem *combo_items(int combo_id, int &count) const;
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    // ---------------- 绘制（app_draw.cpp） ----------------
    void paint();
    void ensure_render_target();
    void draw_all();
    void draw_header(float w);
    void draw_central(float w, float h);
    void draw_toolbar(RectF card);
    void draw_empty_state(RectF area);
    void draw_table(RectF card, float top);
    void draw_footer(float w, float h);
    void draw_toast(float w);
    void draw_menu();
    void draw_combo(RectF r, int combo_id);
    void draw_combo_popup();
    void draw_dialog_mask(float w, float h);
    void draw_options_dialog(float w, float h);
    void draw_settings_dialog(float w, float h);
    void draw_about_dialog(float w, float h);
    void draw_dialog_frame(RectF r);
    std::wstring filter_lower() const;
    std::wstring update_status_text(uint32_t &color) const;

    // ---------------- 状态 ----------------
    HINSTANCE inst_ = nullptr;
    HWND hwnd_ = nullptr;
    ID2D1Factory *d2d_ = nullptr;
    IDWriteFactory *dwrite_ = nullptr;
    ID2D1HwndRenderTarget *rt_ = nullptr;
    Ui ui_;
    float scale_ = 1.0f;

    std::shared_ptr<Inbox> inbox_;
    std::shared_ptr<ScanShared> scan_;
    std::thread scan_thread_;
    HANDLE pipe_ = NULL;
    std::thread pipe_thread_;
    HANDLE pipe_stop_event_ = NULL;

    std::wstring config_root_;
    GuiSettings settings_;
    std::wstring output_dir_;
    bool dark_ = false;

    std::vector<Entry> entries_;
    unsigned long long next_id_ = 1;
    unsigned long long selected_id_ = 0;
    int sort_col_ = 0;
    bool sort_asc_ = true;
    std::wstring filter_text_;
    int focus_field_ = 0;
    size_t caret_pos_ = 0;
    size_t sel_anchor_ = 0;
    float field_scroll_ = 0.0f;
    std::wstring preedit_;
    size_t preedit_caret_ = 0;
    bool mouse_selecting_ = false;
    int key_focus_action_ = 0;
    unsigned long long key_focus_param_ = 0;
    bool caret_on_ = true;
    float table_scroll_ = 0.0f;
    int scanning_jobs_ = 0;

    bool converting_ = false;
    bool batch_cancelled_ = false;
    ncm_session *session_ = nullptr;
    std::vector<unsigned long long> active_ids_;
    std::vector<std::wstring> batch_warnings_;
    int batch_errors_ = 0;
    std::wstring first_error_;

    bool exporting_ = false;
    std::wstring export_dir_;
    int export_total_ = 0;
    int export_done_ = 0;
    int export_fail_ = 0;
    std::wstring export_first_error_;

    int dialog_ = 0; // 0=无 1=转换设置 2=设置 3=关于
    GuiOptions draft_;
    std::wstring draft_dir_;
    std::wstring draft_cover_dir_;
    std::wstring draft_error_;
    float opt_scroll_ = 0.0f;
    float opt_content_h_ = 0.0f;
    float opt_view_h_ = 0.0f;
    bool reg_checked_ = false;
    std::wstring settings_error_;

    int open_combo_ = -1;
    RectF combo_rects_[COMBO_COUNT];
    int menu_kind_ = 0; // 0=无 1=批量选择 2=行右键
    unsigned long long menu_entry_ = 0;
    float menu_x_ = 0.0f;
    float menu_y_ = 0.0f;
    RectF menu_rect_;
    RectF select_anchor_;
    int menu_item_count_ = 0;
    bool menu_item_enabled_[6] = {};

    struct Toast {
        int level = 0;
        std::wstring text;
    };
    std::deque<Toast> toast_queue_;
    bool toast_active_ = false;
    Toast toast_cur_;

    int update_state_ = UPD_IDLE;
    std::wstring update_tag_;
    std::wstring update_url_;
    std::wstring update_error_;
    std::shared_ptr<std::atomic<bool>> update_done_flag_;

    bool selftest_ = false;
    bool selftest_convert_ = false;
    std::wstring selftest_out_;
    int selftest_stage_ = 0;
    ULONGLONG selftest_start_ = 0;
    bool selftest_finished_ = false;
    int selftest_code_ = 0;
    bool selftest_scan_started_ = false;
    std::vector<std::wstring> launch_paths_;

    bool mouse_tracking_ = false;
    int scroll_drag_ = 0; // 0=无 1=表格 2=选项弹窗
    float scroll_drag_dy_ = 0.0f;
    float table_max_scroll_ = 0.0f;
    float opt_max_scroll_ = 0.0f;
    RectF table_list_rect_;
    RectF table_track_;
    RectF table_thumb_;
    RectF opt_view_rect_;
    RectF opt_track_;
    RectF opt_thumb_;
    bool drag_hover_ = false;
    GuiDropTarget *drop_target_ = nullptr;
    bool ole_drop_registered_ = false;
};
