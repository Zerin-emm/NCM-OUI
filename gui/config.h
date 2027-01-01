// NCM-OUI GUI 配置模块：settings.json 读写（仅保存与默认不同的项）、配置目录解析、日志。
#pragma once

#include <string>
#include <vector>

#include "core_c.h"

struct GuiOptions {
    bool tags = true;
    bool cover = true;
    bool enrich = false;
    bool replace_existing = false;
    bool save_lyrics = false;
    bool embed_lyrics = false;
    bool translation = false;
    bool romanization = false;
    bool export_cover = false;
    bool playlist = false;
    int layout = 0;         // 0=current 1=source 2=artist-album 4=custom
    int name_format = 1;    // 0=title 1=title-artist 2=artist-title
    int conflict = 0;       // 0=rename 1=skip 2=overwrite
    int source_cleanup = 0; // 0=keep 1=trash 2=delete
    std::wstring templ = L"{artist}/{album}/{track} - {title}";
};

struct GuiSettings {
    int theme_mode = 0;            // 0=跟随系统 1=浅色 2=深色
    std::wstring output_dir;       // 空表示默认（音乐目录\NCM Output）
    std::wstring cover_output_dir; // 空表示未设置（导出封面时每次询问）
    GuiOptions options;
};

std::wstring exe_directory();
std::wstring resolve_config_root();
std::wstring default_output_dir();
void load_settings(const std::wstring &root, GuiSettings &settings);
bool save_settings(const std::wstring &root, const GuiSettings &settings);

/* 将 GUI 选项转换为 core 选项；templ_utf8 必须在 ncm_options 使用期间保持有效 */
void options_to_core(const GuiOptions &in, std::string &templ_utf8, ncm_options &out);
bool validate_options(const GuiOptions &opts, std::wstring &err);
std::wstring preview_output_path(const GuiOptions &opts, const std::wstring &dir);

/* 日志（配置目录 app.log / error.log，追加写） */
void log_init(const std::wstring &root);
void log_info(const wchar_t *fmt, ...);
void log_warn(const wchar_t *fmt, ...);
void log_error(const std::wstring &title, const std::wstring &detail);

/* 路径与系统工具 */
std::wstring lowercase_path(const std::wstring &path);
bool file_exists(const std::wstring &path);
bool directory_exists(const std::wstring &path);
bool ensure_directory(const std::wstring &path);
bool read_file_bytes(const std::wstring &path, std::string &out);
bool write_file_bytes(const std::wstring &path, const std::string &data);
std::wstring to_wide(const std::string &utf8);
std::string to_utf8(const std::wstring &wide);
std::wstring format_bytes(uint64_t bytes);
std::wstring file_name_of(const std::wstring &path);
