// NCM-OUI GUI 配置实现：仅保存与内置默认不同的设置项。
#include "config.h"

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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <mutex>

namespace {

std::mutex g_log_mutex;
std::wstring g_log_root;

std::string format_time()
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buffer[64];
    snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u %02u:%02u:%02u.%03u", st.wYear, st.wMonth,
             st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buffer;
}

void append_log(const wchar_t *file_name, const char *level, const std::wstring &message)
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_root.empty()) return;
    std::wstring path = g_log_root + L"\\" + file_name;
    HANDLE handle = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return;
    std::string line = "[" + format_time() + "] [" + level + "] " + to_utf8(message) + "\r\n";
    DWORD written = 0;
    WriteFile(handle, line.data(), (DWORD)line.size(), &written, NULL);
    CloseHandle(handle);
}

std::string escape_json(const std::string &text)
{
    ncm_buf buf;
    ncm_buf_init(&buf);
    ncm_json_append_escaped(&buf, text.c_str());
    char *cstr = ncm_buf_cstr(&buf);
    std::string out = cstr ? cstr : "\"\"";
    ncm_buf_free(&buf);
    return out;
}

bool json_bool(const ncm_json *obj, const char *key, bool current)
{
    const ncm_json *v = ncm_json_get(obj, key);
    if (!v) return current;
    if (v->type == NCM_JSON_BOOL) return v->boolean;
    return current;
}

std::string json_string(const ncm_json *obj, const char *key, const char *fallback)
{
    const ncm_json *v = ncm_json_get(obj, key);
    if (!v) return fallback;
    const char *text = ncm_json_string(v);
    return text ? text : fallback;
}

bool json_has(const ncm_json *obj, const char *key)
{
    return ncm_json_get(obj, key) != NULL;
}

int layout_from_json(const std::string &value)
{
    if (value == "source") return 1;
    if (value == "artist-album") return 2;
    if (value == "custom") return 4;
    return 0;
}

const char *layout_to_json(int value)
{
    switch (value) {
    case 1: return "source";
    case 2: return "artist-album";
    case 4: return "custom";
    default: return "current";
    }
}

int name_format_from_json(const std::string &value)
{
    if (value == "title") return 0;
    if (value == "artist-title") return 2;
    return 1;
}

const char *name_format_to_json(int value)
{
    switch (value) {
    case 0: return "title";
    case 2: return "artist-title";
    default: return "title-artist";
    }
}

int conflict_from_json(const std::string &value)
{
    if (value == "skip") return 1;
    if (value == "overwrite") return 2;
    return 0;
}

const char *conflict_to_json(int value)
{
    switch (value) {
    case 1: return "skip";
    case 2: return "overwrite";
    default: return "rename";
    }
}

int cleanup_from_json(const std::string &value)
{
    if (value == "trash") return 1;
    if (value == "delete") return 2;
    return 0;
}

const char *cleanup_to_json(int value)
{
    switch (value) {
    case 1: return "trash";
    case 2: return "delete";
    default: return "keep";
    }
}

std::wstring roaming_dir()
{
    wchar_t buffer[MAX_PATH * 2];
    DWORD len = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2) return std::wstring(buffer, len);
    len = GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2) return std::wstring(buffer, len) + L"\\AppData\\Roaming";
    return L".";
}

std::wstring music_dir_from_registry(const wchar_t *subkey)
{
    HKEY key = NULL;
    std::wstring full = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\") + subkey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, full.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) return L"";
    wchar_t buffer[1024];
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    LONG status = RegQueryValueExW(key, L"My Music", NULL, &type, (LPBYTE)buffer, &size);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return L"";
    size_t chars = size / sizeof(wchar_t);
    if (chars == 0) return L"";
    std::wstring value(buffer, chars);
    while (!value.empty() && value.back() == 0) value.pop_back();
    if (type == REG_EXPAND_SZ) {
        wchar_t expanded[2048];
        DWORD n = ExpandEnvironmentStringsW(value.c_str(), expanded, 2048);
        if (n > 0 && n <= 2048) value = expanded;
    }
    while (!value.empty() && (value.back() == L'\\' || value.back() == L' ')) value.pop_back();
    return value;
}

} // namespace

std::wstring to_wide(const std::string &utf8)
{
    char *copy = ncm_strdup(utf8.c_str());
    wchar_t *wide = ncm_utf8_to_wide(copy);
    std::wstring out = wide ? wide : L"";
    free(copy);
    free(wide);
    return out;
}

std::string to_utf8(const std::wstring &wide)
{
    char *utf8 = ncm_wide_to_utf8(wide.c_str());
    std::string out = utf8 ? utf8 : "";
    free(utf8);
    return out;
}

std::wstring lowercase_path(const std::wstring &path)
{
    std::wstring out = path;
    for (auto &ch : out) {
        if (ch == L'/') ch = L'\\';
        if (ch >= L'A' && ch <= L'Z') ch = (wchar_t)(ch - L'A' + L'a');
    }
    return out;
}

bool file_exists(const std::wstring &path)
{
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool directory_exists(const std::wstring &path)
{
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool ensure_directory(const std::wstring &path)
{
    if (path.empty()) return false;
    if (directory_exists(path)) return true;
    size_t pos = path.find_last_of(L"\\/");
    if (pos != std::wstring::npos && pos > 0) {
        std::wstring parent = path.substr(0, pos);
        if (parent.size() == 2 && parent[1] == L':') {
            // 盘符根目录无需创建
        } else if (!ensure_directory(parent)) {
            return false;
        }
    }
    if (CreateDirectoryW(path.c_str(), NULL)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

bool read_file_bytes(const std::wstring &path, std::string &out)
{
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(handle, &size) || size.QuadPart > 16 * 1024 * 1024) {
        CloseHandle(handle);
        return false;
    }
    out.resize((size_t)size.QuadPart);
    DWORD read = 0;
    BOOL ok = out.empty() ? TRUE : ReadFile(handle, &out[0], (DWORD)out.size(), &read, NULL);
    CloseHandle(handle);
    if (!ok) return false;
    out.resize(read);
    return true;
}

bool write_file_bytes(const std::wstring &path, const std::string &data)
{
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = data.empty() ? TRUE : WriteFile(handle, data.data(), (DWORD)data.size(), &written, NULL);
    CloseHandle(handle);
    return ok && written == data.size();
}

std::wstring exe_directory()
{
    wchar_t buffer[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(NULL, buffer, MAX_PATH * 2);
    std::wstring path(buffer, len);
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : path.substr(0, pos);
}

std::wstring resolve_config_root()
{
    wchar_t env[MAX_PATH * 2];
    DWORD len = GetEnvironmentVariableW(L"NCM_OUI_CONFIG_DIR", env, MAX_PATH * 2);
    if (len > 0 && len < MAX_PATH * 2) return std::wstring(env, len);
    std::wstring portable = exe_directory() + L"\\config";
    std::string marker;
    if (read_file_bytes(portable + L"\\location.txt", marker)) {
        size_t a = marker.find_first_not_of(" \t\r\n");
        size_t b = marker.find_last_not_of(" \t\r\n");
        std::string text = a == std::string::npos ? "" : marker.substr(a, b - a + 1);
        for (auto &c : text) {
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        }
        if (text == "portable") return portable;
    }
    return roaming_dir() + L"\\NCM-OUI";
}

std::wstring default_output_dir()
{
    std::wstring music = music_dir_from_registry(L"User Shell Folders");
    if (music.empty()) music = music_dir_from_registry(L"Shell Folders");
    if (music.empty()) {
        wchar_t buffer[MAX_PATH * 2];
        DWORD len = GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH * 2);
        if (len > 0 && len < MAX_PATH * 2) music = std::wstring(buffer, len) + L"\\Music";
        else music = L".";
    }
    return music + L"\\NCM Output";
}

void load_settings(const std::wstring &root, GuiSettings &settings)
{
    settings = GuiSettings();
    std::string text;
    if (!read_file_bytes(root + L"\\settings.json", text)) return;
    ncm_json *doc = ncm_json_parse(text.c_str(), text.size());
    if (!doc || doc->type != NCM_JSON_OBJECT) {
        log_error(L"读取设置失败：settings.json 解析出错，已回退为默认设置",
                  L"配置文件：" + root + L"\\settings.json");
        ncm_json_free(doc);
        return;
    }
    std::string theme = json_string(doc, "theme", "system");
    {
        size_t a = theme.find_first_not_of(" \t\r\n");
        size_t b = theme.find_last_not_of(" \t\r\n");
        theme = a == std::string::npos ? "" : theme.substr(a, b - a + 1);
        for (auto &c : theme) {
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        }
    }
    settings.theme_mode = theme == "light" ? 1 : (theme == "dark" ? 2 : 0);
    if (json_has(doc, "output_dir")) settings.output_dir = to_wide(json_string(doc, "output_dir", ""));
    if (json_has(doc, "cover_output_dir"))
        settings.cover_output_dir = to_wide(json_string(doc, "cover_output_dir", ""));
    const ncm_json *opts = ncm_json_get(doc, "options");
    if (opts && opts->type == NCM_JSON_OBJECT) {
        GuiOptions &o = settings.options;
        o.tags = json_bool(opts, "tags", o.tags);
        o.cover = json_bool(opts, "cover", o.cover);
        o.enrich = json_bool(opts, "enrich", o.enrich);
        o.replace_existing = json_bool(opts, "replace_existing", o.replace_existing);
        o.save_lyrics = json_bool(opts, "save_lyrics", o.save_lyrics);
        o.embed_lyrics = json_bool(opts, "embed_lyrics", o.embed_lyrics);
        o.translation = json_bool(opts, "translation", o.translation);
        o.romanization = json_bool(opts, "romanization", o.romanization);
        o.export_cover = json_bool(opts, "export_cover", o.export_cover);
        o.playlist = json_bool(opts, "playlist", o.playlist);
        if (json_has(opts, "layout"))
            o.layout = layout_from_json(json_string(opts, "layout", "current"));
        if (json_has(opts, "name_format"))
            o.name_format = name_format_from_json(json_string(opts, "name_format", "title-artist"));
        if (json_has(opts, "conflict"))
            o.conflict = conflict_from_json(json_string(opts, "conflict", "rename"));
        if (json_has(opts, "source_cleanup"))
            o.source_cleanup = cleanup_from_json(json_string(opts, "source_cleanup", "keep"));
        if (json_has(opts, "template")) o.templ = to_wide(json_string(opts, "template", ""));
        if (o.layout == 3) o.layout = 0; // 旧配置里的 playlist 布局不再可选
    }
    ncm_json_free(doc);
}

bool save_settings(const std::wstring &root, const GuiSettings &settings)
{
    if (!ensure_directory(root)) {
        log_error(L"保存设置失败：无法创建配置目录", L"配置目录：" + root);
        return false;
    }
    GuiOptions def;
    std::string json = "{\n";
    std::vector<std::string> top;
    if (settings.theme_mode == 1) top.push_back("  \"theme\": \"light\"");
    else if (settings.theme_mode == 2) top.push_back("  \"theme\": \"dark\"");
    if (!settings.output_dir.empty() && lowercase_path(settings.output_dir) != lowercase_path(default_output_dir()))
        top.push_back("  \"output_dir\": " + escape_json(to_utf8(settings.output_dir)));
    if (!settings.cover_output_dir.empty())
        top.push_back("  \"cover_output_dir\": " + escape_json(to_utf8(settings.cover_output_dir)));

    std::vector<std::string> opts;
    const GuiOptions &o = settings.options;
    auto add_bool = [&](const char *key, bool value, bool fallback) {
        if (value != fallback) opts.push_back(std::string("    \"") + key + "\": " + (value ? "true" : "false"));
    };
    add_bool("tags", o.tags, def.tags);
    add_bool("cover", o.cover, def.cover);
    add_bool("enrich", o.enrich, def.enrich);
    add_bool("replace_existing", o.replace_existing, def.replace_existing);
    add_bool("save_lyrics", o.save_lyrics, def.save_lyrics);
    add_bool("embed_lyrics", o.embed_lyrics, def.embed_lyrics);
    add_bool("translation", o.translation, def.translation);
    add_bool("romanization", o.romanization, def.romanization);
    add_bool("export_cover", o.export_cover, def.export_cover);
    add_bool("playlist", o.playlist, def.playlist);
    if (o.layout != def.layout)
        opts.push_back(std::string("    \"layout\": \"") + layout_to_json(o.layout) + "\"");
    if (o.name_format != def.name_format)
        opts.push_back(std::string("    \"name_format\": \"") + name_format_to_json(o.name_format) + "\"");
    if (o.conflict != def.conflict)
        opts.push_back(std::string("    \"conflict\": \"") + conflict_to_json(o.conflict) + "\"");
    if (o.source_cleanup != def.source_cleanup)
        opts.push_back(std::string("    \"source_cleanup\": \"") + cleanup_to_json(o.source_cleanup) + "\"");
    if (o.templ != def.templ)
        opts.push_back("    \"template\": " + escape_json(to_utf8(o.templ)));

    std::string body;
    for (size_t i = 0; i < top.size(); ++i) {
        if (!body.empty()) body += ",\n";
        body += top[i];
    }
    if (!opts.empty()) {
        if (!body.empty()) body += ",\n";
        body += "  \"options\": {\n";
        for (size_t i = 0; i < opts.size(); ++i) {
            if (i) body += ",\n";
            body += opts[i];
        }
        body += "\n  }";
    }
    json += body;
    json += body.empty() ? "" : "\n";
    json += "}\n";
    if (!write_file_bytes(root + L"\\settings.json", json)) {
        log_error(L"保存设置失败：无法写入 settings.json", L"配置文件：" + root + L"\\settings.json");
        return false;
    }
    return true;
}

void options_to_core(const GuiOptions &in, std::string &templ_utf8, ncm_options &out)
{
    ncm_options_default(&out);
    out.tags = in.tags ? 1 : 0;
    out.cover = in.cover ? 1 : 0;
    out.enrich = in.enrich ? 1 : 0;
    out.replace_existing = in.replace_existing ? 1 : 0;
    out.save_lyrics = in.save_lyrics ? 1 : 0;
    out.embed_lyrics = in.embed_lyrics ? 1 : 0;
    out.translation = in.translation ? 1 : 0;
    out.romanization = in.romanization ? 1 : 0;
    out.export_cover = in.export_cover ? 1 : 0;
    out.playlist = in.playlist ? 1 : 0;
    out.layout = in.layout;
    out.name_format = in.name_format;
    out.conflict = in.conflict;
    out.source_cleanup = in.source_cleanup;
    templ_utf8 = to_utf8(in.templ);
    out.template_ = templ_utf8.c_str();
    out.cover_output_dir = NULL;
}

bool validate_options(const GuiOptions &opts, std::wstring &err)
{
    std::string templ = to_utf8(opts.templ);
    ncm_plan_options plan;
    ncm_plan_options_default(&plan);
    plan.layout = (ncm_layout)opts.layout;
    plan.name_format = (ncm_name_format)opts.name_format;
    plan.conflict = (ncm_conflict_policy)opts.conflict;
    plan.source_cleanup = (ncm_source_cleanup)opts.source_cleanup;
    plan.template_ = templ.c_str();
    char err_buf[512] = {0};
    if (ncm_plan_validate(&plan, err_buf, sizeof(err_buf)) != 0) {
        err = to_wide(err_buf[0] ? err_buf : "选项校验失败");
        return false;
    }
    return true;
}

std::wstring preview_output_path(const GuiOptions &opts, const std::wstring &dir)
{
    std::string templ = to_utf8(opts.templ);
    ncm_plan_options plan;
    ncm_plan_options_default(&plan);
    plan.layout = (ncm_layout)opts.layout;
    plan.name_format = (ncm_name_format)opts.name_format;
    plan.conflict = (ncm_conflict_policy)opts.conflict;
    plan.source_cleanup = (ncm_source_cleanup)opts.source_cleanup;
    plan.template_ = templ.c_str();

    ncm_plan_meta meta;
    memset(&meta, 0, sizeof(meta));
    meta.song_id = 10001;
    meta.title = "示例歌曲";
    meta.artist = "示例歌手";
    meta.album = "示例专辑";
    meta.album_artist = "示例歌手";
    meta.track = 1;
    meta.disc = 1;
    meta.duration_ms = 215000;

    ncm_plan_context ctx;
    ctx.directory = dir.c_str();
    ctx.collection = "本地转换";
    ctx.index = 1;
    ctx.source = L"Music\\示例歌曲-示例歌手.ncm";
    ctx.input_root = L"Music";
    wchar_t *out_path = NULL;
    char err[512] = {0};
    if (ncm_plan_path(&ctx, &meta, "", "flac", &plan, &out_path, err, sizeof(err)) != 0) {
        return std::wstring(L"无法预览：") + to_wide(err[0] ? err : "路径规划失败");
    }
    std::wstring full = out_path ? out_path : L"";
    free(out_path);
    std::wstring prefix = dir;
    while (!prefix.empty() && (prefix.back() == L'\\' || prefix.back() == L'/')) prefix.pop_back();
    if (lowercase_path(full).compare(0, lowercase_path(prefix).size(), lowercase_path(prefix)) == 0 &&
        full.size() > prefix.size() && (full[prefix.size()] == L'\\' || full[prefix.size()] == L'/')) {
        full = full.substr(prefix.size() + 1);
    }
    for (auto &ch : full) {
        if (ch == L'\\') ch = L'/';
    }
    return full;
}

void log_init(const std::wstring &root)
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    g_log_root = root;
    ensure_directory(root);
}

void log_info(const wchar_t *fmt, ...)
{
    wchar_t buffer[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buffer, _TRUNCATE, fmt, ap);
    va_end(ap);
    append_log(L"app.log", "INFO", buffer);
}

void log_warn(const wchar_t *fmt, ...)
{
    wchar_t buffer[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buffer, _TRUNCATE, fmt, ap);
    va_end(ap);
    append_log(L"app.log", "WARN", buffer);
    append_log(L"error.log", "WARN", buffer);
}

void log_error(const std::wstring &title, const std::wstring &detail)
{
    append_log(L"app.log", "ERROR", title);
    append_log(L"error.log", "ERROR", title + (detail.empty() ? L"" : L"\r\n" + detail));
}

std::wstring format_bytes(uint64_t bytes)
{
    char buffer[64];
    ncm_plan_format_bytes(bytes, buffer, sizeof(buffer));
    return to_wide(buffer);
}

std::wstring file_name_of(const std::wstring &path)
{
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}
