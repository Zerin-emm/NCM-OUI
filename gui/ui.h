// NCM-OUI GUI 自绘基础：Direct2D/DirectWrite 封装、控件与命中区域。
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
#include <d2d1.h>
#include <dwrite.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "theme.h"

struct RectF {
    float l = 0.0f;
    float t = 0.0f;
    float r = 0.0f;
    float b = 0.0f;
    float w() const { return r - l; }
    float h() const { return b - t; }
    float cx() const { return (l + r) * 0.5f; }
    float cy() const { return (t + b) * 0.5f; }
    bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
    RectF inset(float dx, float dy) const { return RectF{l + dx, t + dy, r - dx, b - dy}; }
};

inline RectF mkrect(float l, float t, float r, float b)
{
    return RectF{l, t, r, b};
}

struct Region {
    RectF rect;
    int action = 0;
    unsigned long long param = 0;
    int cursor = 0; // 0=箭头 1=手型
};

enum UiIcon {
    ICON_NONE = 0,
    ICON_FILE_PLUS,
    ICON_FOLDER,
    ICON_FOLDER_PLUS,
    ICON_MUSIC_FOLDER,
    ICON_CHEVRON_DOWN,
    ICON_TRASH,
    ICON_IMAGE,
    ICON_SETTINGS,
    ICON_INFO,
    ICON_REFRESH,
    ICON_EXTERNAL,
    ICON_FOLDER_OPEN,
    ICON_DROPZONE,
    ICON_SEARCH
};

enum UiButtonKind {
    BTN_PRIMARY = 0,
    BTN_SECONDARY = 1,
    BTN_GHOST = 2
};

class Ui {
public:
    ID2D1HwndRenderTarget *rt = nullptr;
    ID2D1Factory *factory = nullptr;
    IDWriteFactory *dwrite = nullptr;
    const Palette *pal = nullptr;
    float scale = 1.0f;
    float mx = -1.0f;
    float my = -1.0f;
    int hot_action = 0;
    unsigned long long hot_param = 0;
    bool mouse_down = false;
    int pressed_action = 0;
    unsigned long long pressed_param = 0;
    std::vector<Region> regions;

    void begin(ID2D1HwndRenderTarget *target, ID2D1Factory *f, IDWriteFactory *dw,
               const Palette *p, float sc);
    void end();
    void clear_caches();

    /* 基础图元（逻辑坐标） */
    D2D1_COLOR_F color(uint32_t value) const;
    ID2D1SolidColorBrush *brush(uint32_t value);
    void fill_rect(RectF r, uint32_t col);
    void fill_round(RectF r, float rad, uint32_t col);
    void stroke_round(RectF r, float rad, uint32_t col, float width = 1.0f);
    void stroke_rect(RectF r, uint32_t col, float width = 1.0f);
    void stroke_dashed_round(RectF r, float rad, uint32_t col);
    void line(float x1, float y1, float x2, float y2, uint32_t col, float width = 1.0f);
    void polyline(const float *pts, int count, uint32_t col, float width, bool closed = false);
    void fill_poly(const float *pts, int count, uint32_t col);
    void fill_ellipse(float cx, float cy, float rx, float ry, uint32_t col);
    void stroke_ellipse(float cx, float cy, float rx, float ry, uint32_t col, float width = 1.0f);
    void arc(float cx, float cy, float r, float start_deg, float sweep_deg, uint32_t col, float width);
    void push_clip(RectF r);
    void pop_clip();

    /* 文本 */
    void text(RectF r, const std::wstring &s, float size, uint32_t col, bool bold = false,
              int align = 0, bool trim = false, bool vcenter = true);
    float text_width(const std::wstring &s, float size, bool bold = false);
    std::wstring elide_middle(const std::wstring &s, float size, bool bold, float max_width);
    std::wstring elide_end(const std::wstring &s, float size, bool bold, float max_width);

    /* 命中区域 */
    bool is_hot(int action, unsigned long long param) const
    {
        return hot_action == action && hot_param == param;
    }
    bool is_pressed(int action, unsigned long long param) const
    {
        return mouse_down && pressed_action == action && pressed_param == param;
    }
    void add_region(RectF r, int action, unsigned long long param, int cursor = 1);
    RectF clip_rect() const { return has_clip_ ? clip_ : RectF{-1e9f, -1e9f, 1e9f, 1e9f}; }

    /* 控件 */
    float button_width(const std::wstring &label, int icon, int kind = BTN_SECONDARY, float size = 13.0f);
    void button(RectF r, const std::wstring &label, int icon, int kind, bool enabled, bool active,
                int action, unsigned long long param = 0);
    void checkbox(RectF box, const std::wstring &label, bool value, bool enabled, int action,
                  unsigned long long param = 0, bool tri_indeterminate = false);
    float pill_width(const std::wstring &label, float size = 11.5f);
    float pill_at(const std::wstring &label, float x, float cy, uint32_t fg, uint32_t bg,
                  float size = 11.5f);
    void pill(RectF r, const std::wstring &label, uint32_t fg, uint32_t bg, float size = 11.5f);
    void progress_bar(RectF r, int percent, uint32_t bg, uint32_t fg);
    void icon(int kind, float cx, float cy, float size, uint32_t col);
    void app_mark(float x, float y, float size);
    void scrim(RectF r, int action, unsigned long long param);

    /* 文本框（自绘 Fluent 风格）与 Tooltip */
    void search_box(RectF r, const std::wstring &value, const std::wstring &hint, bool focused,
                    bool caret_on, int action, unsigned long long param, int clear_action,
                    int caret_pos = -1, float *scroll_x = nullptr, int sel_start = -1, int sel_end = -1,
                    int field_id = 0, const std::wstring *preedit = nullptr, int preedit_caret = 0);
    void text_input(RectF r, const std::wstring &value, const std::wstring &hint, bool enabled,
                    bool focused, bool caret_on, int caret_pos = -1, float *scroll_x = nullptr,
                    int sel_start = -1, int sel_end = -1, int field_id = 1,
                    const std::wstring *preedit = nullptr, int preedit_caret = 0);
    void tooltip(RectF r, const std::wstring &text);
    void clear_tooltips();
    void draw_tooltip(float client_w, float client_h);
    /* 模糊阴影（CPU 生成 SDF 高斯近似位图并缓存） */
    void draw_shadow(RectF rect, float rounding, float blur, float offset_y, uint32_t color);
    ~Ui();

    /* 键盘焦点与文本输入命中区（由绘制阶段记录，供鼠标定位光标使用） */
    RectF field_text_rect_[4] = {};
    int key_focus_action = 0;
    unsigned long long key_focus_param = 0;

private:
    IDWriteTextFormat *format(float size, bool bold, int align, bool vcenter, bool trim);
    ID2D1StrokeStyle *dash_style();
    void add_region_internal(RectF r, int action, unsigned long long param, int cursor);
    struct TooltipInfo {
        RectF rect;
        std::wstring text;
    };
    std::vector<TooltipInfo> tooltips_;
    std::unordered_map<unsigned int, ID2D1SolidColorBrush *> brushes_;
    std::unordered_map<unsigned long long, IDWriteTextFormat *> formats_;
    ID2D1StrokeStyle *dash_ = nullptr;
    ID2D1Bitmap *shadow_bmp_ = nullptr;
    float shadow_w_ = 0.0f;
    float shadow_h_ = 0.0f;
    float shadow_rounding_ = -1.0f;
    uint32_t shadow_color_ = 0;
    bool has_clip_ = false;
    RectF clip_;
};
