// NCM-OUI GUI 自绘基础实现。
#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

D2D1_RECT_F d2d(const RectF &r, float scale)
{
    return D2D1::RectF(r.l * scale, r.t * scale, r.r * scale, r.b * scale);
}

const wchar_t *const kFontFamily = L"DengXian";

} // namespace

void Ui::begin(ID2D1HwndRenderTarget *target, ID2D1Factory *f, IDWriteFactory *dw, const Palette *p,
               float sc)
{
    rt = target;
    factory = f;
    dwrite = dw;
    pal = p;
    scale = sc;
    regions.clear();
    tooltips_.clear();
    has_clip_ = false;
}

void Ui::end()
{
    rt = nullptr;
}

void Ui::clear_caches()
{
    if (shadow_bmp_) {
        shadow_bmp_->Release();
        shadow_bmp_ = nullptr;
    }
    shadow_w_ = 0.0f;
    shadow_h_ = 0.0f;
    shadow_rounding_ = -1.0f;
    shadow_color_ = 0;
    for (auto &it : brushes_) {
        if (it.second) it.second->Release();
    }
    brushes_.clear();
    for (auto &it : formats_) {
        if (it.second) it.second->Release();
    }
    formats_.clear();
    if (dash_) {
        dash_->Release();
        dash_ = nullptr;
    }
}

D2D1_COLOR_F Ui::color(uint32_t value) const
{
    D2D1_COLOR_F c;
    if (value <= 0x00FFFFFFu) {
        c.a = 1.0f;
        c.r = (FLOAT)((value >> 16) & 0xFF) / 255.0f;
        c.g = (FLOAT)((value >> 8) & 0xFF) / 255.0f;
        c.b = (FLOAT)(value & 0xFF) / 255.0f;
    } else {
        c.a = (FLOAT)((value >> 24) & 0xFF) / 255.0f;
        c.r = (FLOAT)((value >> 16) & 0xFF) / 255.0f;
        c.g = (FLOAT)((value >> 8) & 0xFF) / 255.0f;
        c.b = (FLOAT)(value & 0xFF) / 255.0f;
    }
    return c;
}

ID2D1SolidColorBrush *Ui::brush(uint32_t value)
{
    auto it = brushes_.find(value);
    if (it != brushes_.end()) return it->second;
    if (!rt) return nullptr;
    ID2D1SolidColorBrush *b = nullptr;
    D2D1_COLOR_F c = color(value);
    if (FAILED(rt->CreateSolidColorBrush(&c, NULL, &b)) || !b) return nullptr;
    brushes_[value] = b;
    return b;
}

void Ui::fill_rect(RectF r, uint32_t col)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (b) rt->FillRectangle(d2d(r, scale), b);
}

void Ui::fill_round(RectF r, float rad, uint32_t col)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    D2D1_ROUNDED_RECT rr = {d2d(r, scale), rad * scale, rad * scale};
    rt->FillRoundedRectangle(rr, b);
}

void Ui::stroke_round(RectF r, float rad, uint32_t col, float width)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    D2D1_ROUNDED_RECT rr = {d2d(r, scale), rad * scale, rad * scale};
    rt->DrawRoundedRectangle(rr, b, width * scale, NULL);
}

void Ui::stroke_rect(RectF r, uint32_t col, float width)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (b) rt->DrawRectangle(d2d(r, scale), b, width * scale, NULL);
}

ID2D1StrokeStyle *Ui::dash_style()
{
    if (dash_) return dash_;
    if (!factory) return nullptr;
    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND, 10.0f,
        D2D1_DASH_STYLE_DASH, 0.0f);
    factory->CreateStrokeStyle(&props, NULL, 0, &dash_);
    return dash_;
}

void Ui::stroke_dashed_round(RectF r, float rad, uint32_t col)
{
    if (!rt) return;
    struct Pt {
        float x, y;
    };
    const float rr = std::min(rad, std::min(r.w(), r.h()) * 0.5f);
    const Pt path[9] = {
        {r.l + rr, r.t}, {r.r - rr, r.t}, {r.r, r.t + rr}, {r.r, r.b - rr}, {r.r - rr, r.b},
        {r.l + rr, r.b}, {r.l, r.b - rr}, {r.l, r.t + rr}, {r.l + rr, r.t},
    };
    const float dash = 6.0f;
    const float gap = 6.0f;
    float carry = 0.0f;
    for (int i = 0; i < 8; ++i) {
        const Pt a = path[i];
        const Pt b = path[i + 1];
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float length = sqrtf(dx * dx + dy * dy);
        if (length <= 0.0001f) continue;
        float t = carry;
        while (t < length) {
            const float t0 = t / length;
            const float t1 = std::min(t + dash, length) / length;
            line(a.x + dx * t0, a.y + dy * t0, a.x + dx * t1, a.y + dy * t1, col, 1.2f);
            t += dash + gap;
        }
        carry = fmodf(carry - length, dash + gap);
        if (carry < 0.0f) carry += dash + gap;
    }
}

void Ui::line(float x1, float y1, float x2, float y2, uint32_t col, float width)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (b) rt->DrawLine(D2D1::Point2F(x1 * scale, y1 * scale), D2D1::Point2F(x2 * scale, y2 * scale),
                        b, width * scale, NULL);
}

void Ui::polyline(const float *pts, int count, uint32_t col, float width, bool closed)
{
    if (!rt || !factory || count < 2) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    ID2D1PathGeometry *geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
    ID2D1GeometrySink *sink = nullptr;
    if (SUCCEEDED(geo->Open(&sink))) {
        sink->BeginFigure(D2D1::Point2F(pts[0] * scale, pts[1] * scale),
                          closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        for (int i = 1; i < count; ++i)
            sink->AddLine(D2D1::Point2F(pts[i * 2] * scale, pts[i * 2 + 1] * scale));
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        sink->Close();
        sink->Release();
        rt->DrawGeometry(geo, b, width * scale, NULL);
    }
    geo->Release();
}

void Ui::fill_poly(const float *pts, int count, uint32_t col)
{
    if (!rt || !factory || count < 3) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    ID2D1PathGeometry *geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
    ID2D1GeometrySink *sink = nullptr;
    if (SUCCEEDED(geo->Open(&sink))) {
        sink->BeginFigure(D2D1::Point2F(pts[0] * scale, pts[1] * scale), D2D1_FIGURE_BEGIN_FILLED);
        for (int i = 1; i < count; ++i)
            sink->AddLine(D2D1::Point2F(pts[i * 2] * scale, pts[i * 2 + 1] * scale));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
        sink->Release();
        rt->FillGeometry(geo, b, NULL);
    }
    geo->Release();
}

void Ui::fill_ellipse(float cx, float cy, float rx, float ry, uint32_t col)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (b) rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx * scale, cy * scale), rx * scale, ry * scale), b);
}

void Ui::stroke_ellipse(float cx, float cy, float rx, float ry, uint32_t col, float width)
{
    if (!rt) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (b)
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx * scale, cy * scale), rx * scale, ry * scale), b,
                        width * scale, NULL);
}

void Ui::arc(float cx, float cy, float r, float start_deg, float sweep_deg, uint32_t col, float width)
{
    if (!rt || !factory) return;
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    ID2D1PathGeometry *geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
    ID2D1GeometrySink *sink = nullptr;
    if (SUCCEEDED(geo->Open(&sink))) {
        const float pi = 3.14159265358979323846f;
        float a0 = start_deg * pi / 180.0f;
        float a1 = (start_deg + sweep_deg) * pi / 180.0f;
        sink->BeginFigure(D2D1::Point2F((cx + cosf(a0) * r) * scale, (cy + sinf(a0) * r) * scale),
                          D2D1_FIGURE_BEGIN_HOLLOW);
        D2D1_ARC_SEGMENT seg = {};
        seg.point = D2D1::Point2F((cx + cosf(a1) * r) * scale, (cy + sinf(a1) * r) * scale);
        seg.size = D2D1::SizeF(r * scale, r * scale);
        seg.rotationAngle = 0.0f;
        seg.sweepDirection = sweep_deg >= 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
        seg.arcSize = fabsf(sweep_deg) > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
        sink->AddArc(&seg);
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();
        sink->Release();
        rt->DrawGeometry(geo, b, width * scale, NULL);
    }
    geo->Release();
}

void Ui::push_clip(RectF r)
{
    if (!rt) return;
    RectF effective = r;
    if (has_clip_) {
        effective.l = std::max(effective.l, clip_.l);
        effective.t = std::max(effective.t, clip_.t);
        effective.r = std::min(effective.r, clip_.r);
        effective.b = std::min(effective.b, clip_.b);
    }
    rt->PushAxisAlignedClip(d2d(effective, scale), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    clip_ = effective;
    has_clip_ = true;
}

void Ui::pop_clip()
{
    if (!rt) return;
    rt->PopAxisAlignedClip();
    has_clip_ = false;
    clip_ = RectF{};
}

IDWriteTextFormat *Ui::format(float size, bool bold, int align, bool vcenter, bool trim)
{
    if (!dwrite) return nullptr;
    unsigned int size10 = (unsigned int)(size * 10.0f + 0.5f);
    unsigned long long key = (unsigned long long)size10 | ((unsigned long long)(bold ? 1 : 0) << 12) |
                             ((unsigned long long)(align & 3) << 13) |
                             ((unsigned long long)(vcenter ? 1 : 0) << 15) |
                             ((unsigned long long)(trim ? 1 : 0) << 16);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;
    IDWriteTextFormat *fmt = nullptr;
    HRESULT hr = dwrite->CreateTextFormat(kFontFamily, NULL,
                                          bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          size * scale, L"zh-cn", &fmt);
    if (FAILED(hr) || !fmt) return nullptr;
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    fmt->SetTextAlignment(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER
                                     : (align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
    fmt->SetParagraphAlignment(vcenter ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (trim) {
        DWRITE_TRIMMING trimming = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        fmt->SetTrimming(&trimming, NULL);
    }
    formats_[key] = fmt;
    return fmt;
}

void Ui::text(RectF r, const std::wstring &s, float size, uint32_t col, bool bold, int align,
              bool trim, bool vcenter)
{
    if (!rt || s.empty()) return;
    IDWriteTextFormat *fmt = format(size, bold, align, vcenter, trim);
    ID2D1SolidColorBrush *b = brush(col);
    if (!fmt || !b) return;
    rt->DrawText(s.c_str(), (UINT32)s.size(), fmt, d2d(r, scale), b, D2D1_DRAW_TEXT_OPTIONS_CLIP,
                 DWRITE_MEASURING_MODE_NATURAL);
}

float Ui::text_width(const std::wstring &s, float size, bool bold)
{
    if (!dwrite || s.empty()) return 0.0f;
    IDWriteTextFormat *fmt = format(size, bold, 0, false, false);
    if (!fmt) return 0.0f;
    IDWriteTextLayout *layout = nullptr;
    if (FAILED(dwrite->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, 100000.0f, 200.0f * scale,
                                        &layout)) ||
        !layout)
        return 0.0f;
    DWRITE_TEXT_METRICS metrics = {};
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics.widthIncludingTrailingWhitespace / scale;
}

std::wstring Ui::elide_end(const std::wstring &s, float size, bool bold, float max_width)
{
    if (max_width <= 0.0f) return L"";
    if (text_width(s, size, bold) <= max_width) return s;
    const std::wstring ellipsis = L"…";
    if (text_width(ellipsis, size, bold) > max_width) return L"";
    size_t lo = 0, hi = s.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (text_width(s.substr(0, mid) + ellipsis, size, bold) <= max_width)
            lo = mid;
        else
            hi = mid - 1;
    }
    return s.substr(0, lo) + ellipsis;
}

std::wstring Ui::elide_middle(const std::wstring &s, float size, bool bold, float max_width)
{
    if (max_width <= 0.0f) return L"";
    if (text_width(s, size, bold) <= max_width) return s;
    const std::wstring ellipsis = L"…";
    if (text_width(ellipsis, size, bold) > max_width) return L"";
    size_t lo = 0, hi = s.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        size_t front = (mid + 1) / 2;
        size_t back = mid - front;
        std::wstring candidate = s.substr(0, front) + ellipsis + s.substr(s.size() - back);
        if (text_width(candidate, size, bold) <= max_width)
            lo = mid;
        else
            hi = mid - 1;
    }
    size_t front = (lo + 1) / 2;
    size_t back = lo - front;
    return s.substr(0, front) + ellipsis + s.substr(s.size() - back);
}

void Ui::add_region_internal(RectF r, int action, unsigned long long param, int cursor)
{
    if (has_clip_) {
        r.l = std::max(r.l, clip_.l);
        r.t = std::max(r.t, clip_.t);
        r.r = std::min(r.r, clip_.r);
        r.b = std::min(r.b, clip_.b);
        if (r.r <= r.l || r.b <= r.t) return;
    }
    Region region;
    region.rect = r;
    region.action = action;
    region.param = param;
    region.cursor = cursor;
    regions.push_back(region);
}

void Ui::add_region(RectF r, int action, unsigned long long param, int cursor)
{
    add_region_internal(r, action, param, cursor);
}

float Ui::button_width(const std::wstring &label, int icon, int kind, float size)
{
    const float pad_x = kind == BTN_GHOST ? 8.0f : 12.0f;
    float width = pad_x * 2.0f + text_width(label, size, kind == BTN_PRIMARY);
    if (icon != ICON_NONE) width += 16.0f + 6.0f;
    return width;
}

void Ui::button(RectF r, const std::wstring &label, int icon, int kind, bool enabled, bool active,
                int action, unsigned long long param)
{
    (void)active;
    const bool hot = enabled && is_hot(action, param);
    const bool pressed = enabled && is_pressed(action, param);
    const float pad_x = kind == BTN_GHOST ? 8.0f : 12.0f;
    uint32_t fg = pal->text;
    uint32_t bg = 0;
    uint32_t border = 0;
    bool has_bg = true;
    bool has_border = true;
    const uint32_t transparent = 0x00000000u;
    if (kind == BTN_PRIMARY) {
        if (!enabled) {
            bg = pal->surface_soft;
            border = pal->border_subtle;
        } else if (pressed) {
            bg = pal->primary_pressed;
            border = bg;
        } else if (hot) {
            bg = pal->primary_hover;
            border = bg;
        } else {
            bg = pal->primary;
            border = bg;
        }
        fg = enabled ? pal->on_accent : pal->disabled;
    } else if (kind == BTN_SECONDARY) {
        if (!enabled) {
            bg = pal->surface_soft;
            border = pal->border_subtle;
        } else if (pressed) {
            bg = pal->pressed;
            border = pal->border_subtle;
        } else if (hot) {
            bg = pal->hover;
            border = pal->border;
        } else {
            bg = pal->elevated;
            border = pal->border;
        }
        fg = enabled ? pal->text : pal->disabled;
    } else {
        if (!enabled) {
            bg = transparent;
            border = transparent;
            has_bg = false;
            has_border = false;
        } else if (pressed) {
            bg = pal->pressed;
            border = transparent;
            has_border = false;
        } else if (hot) {
            bg = pal->hover;
            border = transparent;
            has_border = false;
        } else {
            has_bg = false;
            has_border = false;
        }
        fg = enabled ? pal->text : pal->disabled;
    }
    const float rounding = 4.0f;
    if (has_bg) fill_round(r, rounding, bg);
    if (has_border) stroke_round(r, rounding, border, 1.0f);
    float x = r.l + pad_x;
    if (icon != ICON_NONE) {
        this->icon(icon, x + 8.0f, r.cy(), 16.0f, fg);
        x += 16.0f + 6.0f;
    }
    text(mkrect(x, r.t, r.r - 4.0f, r.b), label, 13.0f, fg, kind == BTN_PRIMARY, 0, true, true);
    if (enabled) add_region(r, action, param, 1);
    if (enabled && key_focus_action == action && key_focus_param == param) {
        stroke_round(mkrect(r.l + 1.0f, r.t + 1.0f, r.r - 1.0f, r.b - 1.0f), 4.0f, pal->primary, 1.5f);
    }
}

void Ui::checkbox(RectF box, const std::wstring &label, bool value, bool enabled, int action,
                  unsigned long long param, bool tri_indeterminate)
{
    const bool hot = enabled && is_hot(action, param);
    const bool pressed = enabled && is_pressed(action, param);
    const float rounding = 4.0f;
    if (value || tri_indeterminate) {
        uint32_t fill;
        if (!enabled)
            fill = pal->surface_soft;
        else if (pressed)
            fill = pal->primary_pressed;
        else if (hot)
            fill = pal->primary_hover;
        else
            fill = pal->primary;
        const uint32_t border = enabled ? fill : pal->border_subtle;
        fill_round(box, rounding, fill);
        stroke_round(box, rounding, border, 1.0f);
        const uint32_t mark = enabled ? pal->on_accent : pal->disabled;
        if (tri_indeterminate) {
            line(box.l + 4.0f, box.cy(), box.r - 4.0f, box.cy(), mark, 1.8f);
        } else {
            float p1[4] = {box.l + 4.0f, box.cy() + 0.2f, box.cx() - 0.8f, box.b - 5.0f};
            float p2[4] = {box.cx() - 0.8f, box.b - 5.0f, box.r - 4.0f, box.t + 5.0f};
            polyline(p1, 2, mark, 1.9f);
            polyline(p2, 2, mark, 1.9f);
        }
    } else if (!enabled) {
        fill_round(box, rounding, pal->surface_soft);
        stroke_round(box, rounding, pal->border_subtle, 1.3f);
    } else if (hot) {
        fill_round(box, rounding, pal->hover);
        stroke_round(box, rounding, pal->muted, 1.3f);
    } else {
        fill_round(box, rounding, pal->elevated);
        stroke_round(box, rounding, pal->border_strong, 1.3f);
    }
    float tw = text_width(label, 13.0f, false);
    if (!label.empty()) {
        text(mkrect(box.r + 8.0f, box.t - 2.0f, box.r + 8.0f + tw + 4.0f, box.b + 2.0f), label, 13.0f,
             enabled ? pal->text : pal->muted, false, 0, false, true);
    }
    if (enabled) add_region(mkrect(box.l - 2.0f, box.t - 2.0f, box.r + 8.0f + tw + 4.0f, box.b + 2.0f),
                            action, param, 1);
    if (enabled && key_focus_action == action && key_focus_param == param) {
        stroke_round(mkrect(box.l - 3.0f, box.t - 3.0f, box.r + 3.0f, box.b + 3.0f), 5.0f, pal->primary, 1.5f);
    }
}

float Ui::pill_width(const std::wstring &label, float size)
{
    return text_width(label, size, true) + 16.0f;
}

float Ui::pill_at(const std::wstring &label, float x, float cy, uint32_t fg, uint32_t bg, float size)
{
    float w = pill_width(label, size);
    RectF r = mkrect(x, cy - 10.0f, x + w, cy + 10.0f);
    fill_round(r, 4.0f, bg);
    text(r, label, size, fg, true, 1, false, true);
    return w;
}

void Ui::pill(RectF r, const std::wstring &label, uint32_t fg, uint32_t bg, float size)
{
    fill_round(r, 4.0f, bg);
    text(r, label, size, fg, true, 1, false, true);
}

void Ui::progress_bar(RectF r, int percent, uint32_t bg, uint32_t fg)
{
    float rad = r.h() * 0.5f;
    fill_round(r, rad, bg);
    if (percent <= 0) return;
    if (percent > 100) percent = 100;
    float w = r.w() * (float)percent / 100.0f;
    fill_round(mkrect(r.l, r.t, r.l + w, r.b), rad, fg);
}

void Ui::app_mark(float x, float y, float size)
{
    const uint32_t brand = 0xFF60CDFF;
    fill_round(mkrect(x, y, x + size, y + size), size * 0.24f, brand);
    const float stroke = std::max(size * 0.09f, 2.0f);
    const float ratios[4] = {0.28f, 0.43f, 0.58f, 0.73f};
    const float heights[4] = {0.30f, 0.52f, 0.52f, 0.30f};
    const float cx = x + size * 0.5f;
    const float cy = y + size * 0.5f;
    for (int i = 0; i < 4; ++i) {
        const float px = x + size * ratios[i];
        const float half = size * heights[i] * 0.5f;
        line(px, cy - half, px, cy + half, 0xFF000000, stroke);
    }
    (void)cx;
}

void Ui::search_box(RectF r, const std::wstring &value, const std::wstring &hint, bool focused,
                    bool caret_on, int action, unsigned long long param, int clear_action, int caret_pos,
                    float *scroll_x, int sel_start, int sel_end, int field_id, const std::wstring *preedit,
                    int preedit_caret)
{
    const Palette &p = *pal;
    const bool hovered = r.contains(mx, my);
    fill_round(r, 4.0f, hovered ? p.hover : p.elevated);
    stroke_round(r, 4.0f, p.border, 1.0f);
    const float icon_cx = r.l + 10.0f + 7.0f;
    icon(ICON_SEARCH, icon_cx, r.cy(), 14.0f, p.muted);
    const float text_l = icon_cx + 7.0f + 2.0f;
    const float text_r = value.empty() ? r.r - 10.0f : r.r - 30.0f;
    if (field_id >= 0 && field_id < 4) field_text_rect_[field_id] = mkrect(text_l, r.t, text_r, r.b);

    const bool has_pre = focused && preedit && !preedit->empty() && caret_pos >= 0;
    if (value.empty() && !has_pre) {
        text(mkrect(text_l, r.t, text_r, r.b), hint, 13.0f, p.muted, false, 0, true, true);
        if (scroll_x) *scroll_x = 0.0f;
        if (focused && caret_on && (caret_pos <= 0 || caret_pos < 0))
            line(text_l, r.t + 7.0f, text_l, r.b - 7.0f, p.text, 1.2f);
        add_region(r, action, param, 0);
    } else {
        const size_t size = value.size();
        const size_t pos = caret_pos >= 0 && (size_t)caret_pos <= size ? (size_t)caret_pos : size;
        const std::wstring prefix = value.substr(0, pos);
        const std::wstring suffix = pos < size ? value.substr(pos) : std::wstring();
        const float prefix_w = text_width(prefix, 13.0f, false);
        const float pre_w = has_pre ? text_width(*preedit, 13.0f, false) : 0.0f;
        const float suffix_w = text_width(suffix, 13.0f, false);
        const float total_w = prefix_w + pre_w + suffix_w;
        const float view_w = std::max(1.0f, text_r - text_l);
        const size_t pc = has_pre ? (preedit_caret >= 0 && (size_t)preedit_caret <= preedit->size()
                                         ? (size_t)preedit_caret
                                         : preedit->size())
                                  : 0;
        float sc = scroll_x ? *scroll_x : 0.0f;
        if (focused && caret_pos >= 0) {
            const float cx = prefix_w + (has_pre ? text_width(preedit->substr(0, pc), 13.0f, false) : 0.0f);
            if (cx - sc > view_w - 2.0f) sc = cx - (view_w - 2.0f);
            if (cx - sc < 0.0f) sc = cx;
        }
        const float max_scroll = std::max(0.0f, total_w - view_w);
        if (sc < 0.0f) sc = 0.0f;
        if (sc > max_scroll) sc = max_scroll;
        if (scroll_x) *scroll_x = sc;

        push_clip(mkrect(text_l, r.t + 1.0f, text_r, r.b - 1.0f));
        if (sel_start >= 0 && sel_end > sel_start) {
            const size_t s0 = (size_t)sel_start <= size ? (size_t)sel_start : size;
            const size_t s1 = (size_t)sel_end <= size ? (size_t)sel_end : size;
            if (s1 > s0) {
                const float x0 = text_l - sc + text_width(value.substr(0, s0), 13.0f, false);
                const float x1 = text_l - sc + text_width(value.substr(0, s1), 13.0f, false);
                fill_rect(mkrect(x0, r.t + 5.0f, x1, r.b - 5.0f), p.selection);
            }
        }
        if (!prefix.empty()) {
            text(mkrect(text_l - sc, r.t, text_l - sc + prefix_w + 4.0f, r.b), prefix, 13.0f, p.text, false, 0,
                 false, true);
        }
        if (has_pre) {
            const float px = text_l - sc + prefix_w;
            text(mkrect(px, r.t, px + pre_w + 4.0f, r.b), *preedit, 13.0f, p.text, false, 0, false, true);
            line(px, r.cy() + 8.0f, px + pre_w, r.cy() + 8.0f, p.text, 1.0f);
        }
        if (!suffix.empty()) {
            const float sx = text_l - sc + prefix_w + pre_w;
            text(mkrect(sx, r.t, sx + suffix_w + 4.0f, r.b), suffix, 13.0f, p.text, false, 0, false, true);
        }
        if (focused && (caret_on || has_pre)) {
            const float cx = prefix_w + (has_pre ? text_width(preedit->substr(0, pc), 13.0f, false) : 0.0f);
            const float caret_x = text_l - sc + cx;
            line(caret_x, r.t + 7.0f, caret_x, r.b - 7.0f, p.text, 1.2f);
        }
        pop_clip();

        if (!value.empty()) {
            RectF cr = mkrect(r.r - 26.0f, r.cy() - 9.0f, r.r - 8.0f, r.cy() + 9.0f);
            const bool chot = is_hot(clear_action, param);
            const uint32_t ccol = chot ? p.text : p.muted;
            const float cx = cr.cx(), cy = cr.cy(), s = 4.0f;
            line(cx - s, cy - s, cx + s, cy + s, ccol, 1.4f);
            line(cx + s, cy - s, cx - s, cy + s, ccol, 1.4f);
            add_region(r, action, param, 0);
            add_region(cr, clear_action, param, 1);
        } else {
            add_region(r, action, param, 0);
        }
    }
    if (focused) line(r.l + 1.0f, r.b - 1.0f, r.r - 1.0f, r.b - 1.0f, p.primary, 2.0f);
}

void Ui::text_input(RectF r, const std::wstring &value, const std::wstring &hint, bool enabled,
                    bool focused, bool caret_on, int caret_pos, float *scroll_x, int sel_start,
                    int sel_end, int field_id, const std::wstring *preedit, int preedit_caret)
{
    const Palette &p = *pal;
    const bool hovered = enabled && r.contains(mx, my);
    const uint32_t bg = !enabled ? p.surface_soft : (hovered ? p.hover : p.elevated);
    const uint32_t border = enabled ? p.border : p.border_subtle;
    fill_round(r, 4.0f, bg);
    stroke_round(r, 4.0f, border, 1.0f);
    line(r.l + 1.0f, r.b - 0.5f, r.r - 1.0f, r.b - 0.5f, enabled ? p.border_strong : p.border_subtle, 1.0f);
    const RectF inner = mkrect(r.l + 10.0f, r.t + 3.0f, r.r - 10.0f, r.b - 3.0f);
    if (field_id >= 0 && field_id < 4) field_text_rect_[field_id] = inner;

    const bool has_pre = enabled && focused && preedit && !preedit->empty() && caret_pos >= 0;
    if (value.empty() && !has_pre) {
        text(mkrect(inner.l, inner.t, inner.r, inner.b), hint, 13.0f, enabled ? p.disabled : p.muted, false, 0,
             true, true);
        if (scroll_x) *scroll_x = 0.0f;
        if (focused && caret_on && enabled && (caret_pos <= 0 || caret_pos < 0))
            line(inner.l, inner.t + 4.0f, inner.l, inner.b - 4.0f, p.text, 1.2f);
    } else {
        const size_t size = value.size();
        const size_t pos = caret_pos >= 0 && (size_t)caret_pos <= size ? (size_t)caret_pos : size;
        const std::wstring prefix = value.substr(0, pos);
        const std::wstring suffix = pos < size ? value.substr(pos) : std::wstring();
        const float prefix_w = text_width(prefix, 13.0f, false);
        const float pre_w = has_pre ? text_width(*preedit, 13.0f, false) : 0.0f;
        const float suffix_w = text_width(suffix, 13.0f, false);
        const float total_w = prefix_w + pre_w + suffix_w;
        const float view_w = std::max(1.0f, inner.w());
        const size_t pc = has_pre ? (preedit_caret >= 0 && (size_t)preedit_caret <= preedit->size()
                                         ? (size_t)preedit_caret
                                         : preedit->size())
                                  : 0;
        float sc = scroll_x ? *scroll_x : 0.0f;
        if (focused && enabled && caret_pos >= 0) {
            const float cx = prefix_w + (has_pre ? text_width(preedit->substr(0, pc), 13.0f, false) : 0.0f);
            if (cx - sc > view_w - 2.0f) sc = cx - (view_w - 2.0f);
            if (cx - sc < 0.0f) sc = cx;
        }
        const float max_scroll = std::max(0.0f, total_w - view_w);
        if (sc < 0.0f) sc = 0.0f;
        if (sc > max_scroll) sc = max_scroll;
        if (scroll_x) *scroll_x = sc;

        push_clip(mkrect(inner.l, inner.t + 1.0f, inner.r, inner.b - 1.0f));
        if (enabled && focused && sel_start >= 0 && sel_end > sel_start) {
            const size_t s0 = (size_t)sel_start <= size ? (size_t)sel_start : size;
            const size_t s1 = (size_t)sel_end <= size ? (size_t)sel_end : size;
            if (s1 > s0) {
                const float x0 = inner.l - sc + text_width(value.substr(0, s0), 13.0f, false);
                const float x1 = inner.l - sc + text_width(value.substr(0, s1), 13.0f, false);
                fill_rect(mkrect(x0, inner.t + 1.0f, x1, inner.b - 1.0f), p.selection);
            }
        }
        if (!prefix.empty()) {
            text(mkrect(inner.l - sc, inner.t, inner.l - sc + prefix_w + 4.0f, inner.b), prefix, 13.0f,
                 enabled ? p.text : p.disabled, false, 0, false, true);
        }
        if (has_pre) {
            const float px = inner.l - sc + prefix_w;
            text(mkrect(px, inner.t, px + pre_w + 4.0f, inner.b), *preedit, 13.0f, p.text, false, 0, false, true);
            line(px, inner.cy() + 8.0f, px + pre_w, inner.cy() + 8.0f, p.text, 1.0f);
        }
        if (!suffix.empty()) {
            const float sx = inner.l - sc + prefix_w + pre_w;
            text(mkrect(sx, inner.t, sx + suffix_w + 4.0f, inner.b), suffix, 13.0f, enabled ? p.text : p.disabled,
                 false, 0, false, true);
        }
        if (focused && enabled && (caret_on || has_pre)) {
            const float cx = prefix_w + (has_pre ? text_width(preedit->substr(0, pc), 13.0f, false) : 0.0f);
            const float caret_x = inner.l - sc + cx;
            line(caret_x, inner.t + 4.0f, caret_x, inner.b - 4.0f, p.text, 1.2f);
        }
        pop_clip();
    }
    if (focused) line(r.l + 1.0f, r.b - 1.0f, r.r - 1.0f, r.b - 1.0f, p.primary, 2.0f);
}

void Ui::tooltip(RectF r, const std::wstring &text)
{
    if (text.empty()) return;
    TooltipInfo info;
    info.rect = r;
    info.text = text;
    tooltips_.push_back(info);
}

void Ui::clear_tooltips()
{
    tooltips_.clear();
}

Ui::~Ui()
{
    if (shadow_bmp_) {
        shadow_bmp_->Release();
        shadow_bmp_ = nullptr;
    }
}

void Ui::draw_shadow(RectF rect, float rounding, float blur, float offset_y, uint32_t color)
{
    if (!rt) return;
    const uint32_t base_a = (color >> 24) & 0xFFu;
    if (base_a == 0) return;
    const float pad = blur + 2.0f;
    const float logical_w = rect.w() + pad * 2.0f;
    const float logical_h = rect.h() + pad * 2.0f;
    if (logical_w <= 0.0f || logical_h <= 0.0f) return;
    if (!shadow_bmp_ || std::fabs(shadow_w_ - logical_w) > 0.01f || std::fabs(shadow_h_ - logical_h) > 0.01f ||
        std::fabs(shadow_rounding_ - rounding) > 0.01f || shadow_color_ != color) {
        if (shadow_bmp_) {
            shadow_bmp_->Release();
            shadow_bmp_ = nullptr;
        }
        const UINT32 pxw = (UINT32)std::max(1.0f, ceilf(logical_w * scale));
        const UINT32 pxh = (UINT32)std::max(1.0f, ceilf(logical_h * scale));
        std::vector<uint32_t> bits((size_t)pxw * pxh, 0);
        const float hw = rect.w() * 0.5f;
        const float hh = rect.h() * 0.5f;
        const float scx = pad + hw;
        const float scy = pad + hh;
        const float r = std::min(rounding, std::min(hw, hh));
        const float sigma = std::max(blur * 0.5f, 0.5f);
        const float inv = 1.0f / (sigma * 1.41421356237f);
        for (UINT32 py = 0; py < pxh; ++py) {
            const float ly = ((float)py + 0.5f) / scale;
            for (UINT32 px = 0; px < pxw; ++px) {
                const float lx = ((float)px + 0.5f) / scale;
                const float qx = fabsf(lx - scx) - hw + r;
                const float qy = fabsf(ly - scy) - hh + r;
                const float ox = std::max(qx, 0.0f);
                const float oy = std::max(qy, 0.0f);
                const float dist = sqrtf(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
                const float coverage = 0.5f * erfc(dist * inv);
                float alpha = (float)base_a * coverage;
                if (alpha < 0.0f) alpha = 0.0f;
                if (alpha > 255.0f) alpha = 255.0f;
                const uint32_t a = (uint32_t)(alpha + 0.5f);
                /* 阴影颜色为纯黑：预乘 alpha 后 RGB 仍为 0 */
                bits[(size_t)py * pxw + px] = (a << 24);
            }
        }
        D2D1_SIZE_U size = D2D1::SizeU(pxw, pxh);
        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        if (SUCCEEDED(rt->CreateBitmap(size, bits.data(), pxw * 4, &props, &shadow_bmp_))) {
            shadow_w_ = logical_w;
            shadow_h_ = logical_h;
            shadow_rounding_ = rounding;
            shadow_color_ = color;
        }
    }
    if (!shadow_bmp_) return;
    const RectF bounds = mkrect(rect.l - pad, rect.t + offset_y - pad, rect.r + pad, rect.b + offset_y + pad);
    rt->DrawBitmap(shadow_bmp_, d2d(bounds, scale), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, NULL);
}

void Ui::draw_tooltip(float client_w, float client_h)
{
    if (tooltips_.empty() || !pal || !rt) return;
    if (mx < 0.0f || my < 0.0f) return;
    for (auto it = tooltips_.rbegin(); it != tooltips_.rend(); ++it) {
        if (!it->rect.contains(mx, my)) continue;
        const Palette &p = *pal;
        /* 对齐 egui Tooltip：使用 Frame::popup 样式（menu_margin 4、menu_rounding 8、
         * popup_shadow offset(0,8) blur 24、surface + border_subtle），文本 13 号；
         * egui 默认 tooltip_width = 600，单行超出窗口可用宽度时截断避免溢出 */
        const float max_text_w = std::max(80.0f, std::min(600.0f, client_w - 16.0f) - 8.0f);
        std::wstring shown = it->text;
        float tw = text_width(shown, 13.0f, false);
        if (tw > max_text_w) {
            shown = elide_end(shown, 13.0f, false, max_text_w);
            tw = text_width(shown, 13.0f, false);
        }
        const float w = tw + 8.0f;
        const float h = 26.0f;
        float x = mx + 12.0f;
        float y = my + 20.0f;
        if (x + w > client_w - 4.0f) x = client_w - 4.0f - w;
        if (y + h > client_h - 4.0f) y = my - 8.0f - h;
        if (x < 4.0f) x = 4.0f;
        if (y < 4.0f) y = 4.0f;
        RectF box = mkrect(x, y, x + w, y + h);
        draw_shadow(box, 8.0f, 24.0f, 8.0f, p.shadow);
        fill_round(box, 8.0f, p.surface);
        stroke_round(box, 8.0f, p.border_subtle, 1.0f);
        text(box, shown, 13.0f, p.text, false, 1, false, true);
        return;
    }
}

void Ui::scrim(RectF r, int action, unsigned long long param)
{
    fill_rect(r, pal->scrim);
    add_region(r, action, param, 0);
}

void Ui::icon(int kind, float cx, float cy, float size, uint32_t col)
{
    if (kind == ICON_DROPZONE) {
        const float sc = size / 48.0f;
        const float l = cx - size * 0.5f;
        const float t = cy - size * 0.5f;
        RectF box = mkrect(l + 4.0f * sc, t + 4.0f * sc, l + 44.0f * sc, t + 44.0f * sc);
        fill_round(box, 12.0f * sc, pal->selection);
        stroke_round(box, 12.0f * sc, pal->selection_border, 1.3f * sc);
        const float bars[4][3] = {
            {15.0f, 22.0f, 28.0f}, {21.0f, 16.0f, 32.0f}, {27.0f, 13.0f, 35.0f}, {33.0f, 20.0f, 29.0f}};
        for (int i = 0; i < 4; ++i) {
            line(l + bars[i][0] * sc, t + bars[i][1] * sc, l + bars[i][0] * sc, t + bars[i][2] * sc,
                 pal->primary, 2.6f * sc);
        }
        return;
    }
    const float sc = size / 16.0f;
    const float l = cx - size * 0.5f;
    const float t = cy - size * 0.5f;
    auto X = [&](float v) { return l + v * sc; };
    auto Y = [&](float v) { return t + v * sc; };
    const float w = 1.55f * sc;
    auto seg = [&](float x1, float y1, float x2, float y2) { line(X(x1), Y(y1), X(x2), Y(y2), col, w); };

    switch (kind) {
    case ICON_FILE_PLUS: {
        float outline[10] = {X(4.0f),  Y(2.2f),  X(9.5f),  Y(2.2f),  X(12.5f), Y(5.2f),
                             X(12.5f), Y(13.8f), X(4.0f),  Y(13.8f)};
        polyline(outline, 5, col, w, true);
        seg(9.3f, 2.3f, 9.3f, 5.4f);
        seg(9.3f, 5.4f, 12.4f, 5.4f);
        seg(8.2f, 7.6f, 8.2f, 11.4f);
        seg(6.3f, 9.5f, 10.1f, 9.5f);
        break;
    }
    case ICON_FOLDER:
    case ICON_FOLDER_PLUS:
    case ICON_MUSIC_FOLDER:
    case ICON_FOLDER_OPEN: {
        float folder[12] = {X(2.2f),  Y(4.2f),  X(6.2f),  Y(4.2f),  X(7.6f),  Y(5.8f),
                            X(13.8f), Y(5.8f),  X(13.8f), Y(12.8f), X(2.2f),  Y(12.8f)};
        polyline(folder, 6, col, w, true);
        if (kind == ICON_FOLDER_PLUS) {
            seg(8.0f, 7.4f, 8.0f, 11.2f);
            seg(6.1f, 9.3f, 9.9f, 9.3f);
        } else if (kind == ICON_MUSIC_FOLDER) {
            seg(8.8f, 7.1f, 8.8f, 10.7f);
            seg(8.8f, 7.1f, 10.8f, 6.7f);
            fill_ellipse(X(7.75f), Y(10.5f), 1.25f * sc, 1.25f * sc, col);
        }
        break;
    }
    case ICON_CHEVRON_DOWN: {
        float pts[6] = {X(3.5f), Y(5.8f), X(8.0f), Y(10.4f), X(12.5f), Y(5.8f)};
        polyline(pts, 3, col, 1.5f * (size / 14.0f));
        break;
    }
    case ICON_IMAGE: {
        stroke_round(mkrect(X(2.3f), Y(2.8f), X(13.7f), Y(13.2f)), 2.0f * sc, col, w);
        stroke_ellipse(X(5.65f), Y(6.15f), 1.05f * sc, 1.05f * sc, col, w);
        float hill[10] = {X(2.8f),  Y(12.4f), X(6.8f),  Y(8.6f),  X(9.4f),  Y(11.0f),
                          X(11.2f), Y(9.3f),  X(13.3f), Y(12.4f)};
        polyline(hill, 5, col, w);
        break;
    }
    case ICON_TRASH: {
        seg(2.8f, 4.4f, 13.2f, 4.4f);
        seg(6.2f, 2.6f, 9.8f, 2.6f);
        float body[8] = {X(4.2f), Y(4.6f), X(4.8f), Y(13.2f), X(11.2f), Y(13.2f), X(11.8f), Y(4.6f)};
        polyline(body, 4, col, w);
        seg(6.8f, 7.0f, 6.8f, 11.0f);
        seg(9.2f, 7.0f, 9.2f, 11.0f);
        break;
    }
    case ICON_EXTERNAL: {
        float box[10] = {X(7.2f),  Y(3.4f),  X(3.4f),  Y(3.4f),  X(3.4f),  Y(12.6f),
                         X(12.6f), Y(12.6f), X(12.6f), Y(8.8f)};
        polyline(box, 5, col, w);
        seg(8.0f, 8.0f, 13.0f, 3.0f);
        float arrow[6] = {X(9.6f), Y(3.0f), X(13.0f), Y(3.0f), X(13.0f), Y(6.4f)};
        polyline(arrow, 3, col, w);
        break;
    }
    case ICON_SETTINGS: {
        seg(2.5f, 4.5f, 13.5f, 4.5f);
        seg(2.5f, 8.0f, 13.5f, 8.0f);
        seg(2.5f, 11.5f, 13.5f, 11.5f);
        fill_ellipse(X(6.4f), Y(4.5f), 1.6f * sc, 1.6f * sc, col);
        fill_ellipse(X(10.6f), Y(8.0f), 1.6f * sc, 1.6f * sc, col);
        fill_ellipse(X(7.2f), Y(11.5f), 1.6f * sc, 1.6f * sc, col);
        break;
    }
    case ICON_INFO: {
        stroke_ellipse(X(8.0f), Y(8.0f), 5.8f * sc, 5.8f * sc, col, w);
        seg(8.0f, 7.3f, 8.0f, 11.0f);
        fill_ellipse(X(8.0f), Y(5.3f), 0.8f * sc, 0.8f * sc, col);
        break;
    }
    case ICON_SEARCH: {
        stroke_ellipse(X(6.9f), Y(6.9f), 4.1f * sc, 4.1f * sc, col, w);
        seg(9.8f, 9.8f, 13.2f, 13.2f);
        break;
    }
    case ICON_REFRESH: {
        const float thin = 1.5f * sc;
        const float radius = 4.9f * sc;
        const float start_deg = -40.0f;
        const float sweep_deg = 285.0f;
        const int steps = 28;
        const float pi = 3.14159265358979323846f;
        float pts[(28 + 1) * 2];
        for (int i = 0; i <= steps; ++i) {
            const float angle = (start_deg + sweep_deg * ((float)i / (float)steps)) * pi / 180.0f;
            pts[i * 2] = X(8.0f) + radius * cosf(angle);
            pts[i * 2 + 1] = Y(8.0f) + radius * sinf(angle);
        }
        polyline(pts, steps + 1, col, thin);
        const float end_angle = (start_deg + sweep_deg) * pi / 180.0f;
        const float bx = X(8.0f) + radius * cosf(end_angle);
        const float by = Y(8.0f) + radius * sinf(end_angle);
        const float tx = -sinf(end_angle), ty = cosf(end_angle);
        const float nx = -ty, ny = tx;
        const float tipx = bx + tx * 2.6f * sc, tipy = by + ty * 2.6f * sc;
        const float lx = bx - tx * 0.4f * sc + nx * 1.9f * sc;
        const float ly = by - ty * 0.4f * sc + ny * 1.9f * sc;
        const float rx = bx - tx * 0.4f * sc - nx * 1.9f * sc;
        const float ry = by - ty * 0.4f * sc - ny * 1.9f * sc;
        float tri[6] = {tipx, tipy, lx, ly, rx, ry};
        fill_poly(tri, 3, col);
        break;
    }
    default:
        break;
    }
}
