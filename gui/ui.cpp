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

const wchar_t *const kFontFamily = L"Microsoft YaHei UI";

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
    has_clip_ = false;
}

void Ui::end()
{
    rt = nullptr;
}

void Ui::clear_caches()
{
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
    ID2D1SolidColorBrush *b = brush(col);
    if (!b) return;
    D2D1_ROUNDED_RECT rr = {d2d(r, scale), rad * scale, rad * scale};
    rt->DrawRoundedRectangle(rr, b, 1.2f * scale, dash_style());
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
                                          bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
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
    if (!rt || !dwrite || s.empty()) return 0.0f;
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

float Ui::button_width(const std::wstring &label, int icon, float size)
{
    float width = 28.0f + text_width(label, size, false);
    if (icon != ICON_NONE) width += 15.0f + 6.0f;
    return width;
}

void Ui::button(RectF r, const std::wstring &label, int icon, int kind, bool enabled, bool active,
                int action, unsigned long long param)
{
    bool hot = enabled && is_hot(action, param);
    bool pressed = enabled && is_pressed(action, param);
    uint32_t fg = pal->text;
    if (kind == BTN_PRIMARY) {
        uint32_t bg;
        if (!enabled)
            bg = pal->elevated;
        else if (pressed)
            bg = pal->primary_pressed;
        else if (hot)
            bg = pal->primary_hover;
        else
            bg = pal->primary;
        fill_round(r, 5.0f, bg);
        fg = enabled ? pal->on_accent : pal->disabled;
    } else if (kind == BTN_SECONDARY) {
        uint32_t bg = pressed ? pal->pressed : (hot ? pal->hover : pal->surface);
        fill_round(r, 5.0f, bg);
        stroke_round(r, 5.0f, hot ? pal->border : pal->border_subtle, 1.0f);
        if (active) stroke_round(r, 5.0f, pal->primary, 1.2f);
        fg = enabled ? pal->text : pal->disabled;
    } else {
        if (active)
            fill_round(r, 5.0f, pal->selection);
        else if (pressed)
            fill_round(r, 5.0f, pal->pressed);
        else if (hot)
            fill_round(r, 5.0f, pal->hover);
        if (active) stroke_round(r, 5.0f, pal->selection_border, 1.0f);
        fg = enabled ? pal->text : pal->disabled;
    }
    float x = r.l + 14.0f;
    if (icon != ICON_NONE) {
        this->icon(icon, x + 7.5f, r.cy(), 15.0f, fg);
        x += 15.0f + 6.0f;
    }
    text(mkrect(x, r.t, r.r - 4.0f, r.b), label, 13.0f, fg, false, 0, true, true);
    if (enabled) add_region(r, action, param, 1);
}

void Ui::checkbox(RectF box, const std::wstring &label, bool value, bool enabled, int action,
                  unsigned long long param, bool tri_indeterminate)
{
    bool hot = enabled && is_hot(action, param);
    float radius = 3.0f;
    if (value || tri_indeterminate) {
        fill_round(box, radius, enabled ? pal->primary : pal->muted);
        if (tri_indeterminate) {
            line(box.l + 4.0f, box.cy(), box.r - 4.0f, box.cy(), pal->on_accent, 1.8f);
        } else {
            float pts[6] = {box.l + 3.9f, box.t + 9.4f, box.l + 7.6f, box.t + 13.0f, box.l + 14.2f,
                            box.t + 5.2f};
            polyline(pts, 3, pal->on_accent, 1.9f);
        }
    } else {
        fill_round(box, radius, pal->surface);
        stroke_round(box, radius, hot ? pal->primary : pal->border, 1.2f);
    }
    float tw = text_width(label, 13.0f, false);
    if (!label.empty()) {
        text(mkrect(box.r + 8.0f, box.t - 2.0f, box.r + 8.0f + tw + 4.0f, box.b + 2.0f), label, 13.0f,
             enabled ? pal->text : pal->disabled, false, 0, false, true);
    }
    if (enabled) add_region(mkrect(box.l - 2.0f, box.t - 2.0f, box.r + 8.0f + tw + 4.0f, box.b + 2.0f),
                            action, param, 1);
}

float Ui::pill_width(const std::wstring &label, float size)
{
    return text_width(label, size, false) + 16.0f;
}

float Ui::pill_at(const std::wstring &label, float x, float cy, uint32_t fg, uint32_t bg, float size)
{
    float w = pill_width(label, size);
    RectF r = mkrect(x, cy - 10.0f, x + w, cy + 10.0f);
    fill_round(r, 10.0f, bg);
    text(r, label, size, fg, false, 1, false, true);
    return w;
}

void Ui::pill(RectF r, const std::wstring &label, uint32_t fg, uint32_t bg, float size)
{
    fill_round(r, r.h() * 0.5f, bg);
    text(r, label, size, fg, false, 1, false, true);
}

void Ui::progress_bar(RectF r, int percent, uint32_t bg, uint32_t fg)
{
    float rad = r.h() * 0.5f;
    fill_round(r, rad, bg);
    if (percent <= 0) return;
    if (percent > 100) percent = 100;
    float w = r.w() * (float)percent / 100.0f;
    if (w < r.h()) w = r.h();
    if (w > r.w()) w = r.w();
    fill_round(mkrect(r.l, r.t, r.l + w, r.b), rad, fg);
}

void Ui::app_mark(float x, float y, float size)
{
    fill_round(mkrect(x, y, x + size, y + size), size * 0.28f, pal->primary);
    text(mkrect(x, y - size * 0.04f, x + size, y + size - size * 0.04f), L"N", size * 0.62f,
         pal->on_accent, true, 1, false, true);
}

void Ui::scrim(RectF r, int action, unsigned long long param)
{
    fill_rect(r, pal->scrim);
    add_region(r, action, param, 0);
}

void Ui::icon(int kind, float cx, float cy, float size, uint32_t col)
{
    float half = size * 0.5f;
    float x0 = cx - half;
    float y0 = cy - half;
    auto px = [&](float nx) { return x0 + nx * size; };
    auto py = [&](float ny) { return y0 + ny * size; };
    float w = std::max(1.15f, size * 0.085f);

    switch (kind) {
    case ICON_FILE_PLUS: {
        float outline[10] = {px(0.26f), py(0.10f), px(0.60f), py(0.10f), px(0.78f), py(0.28f),
                             px(0.78f), py(0.90f), px(0.26f), py(0.90f)};
        polyline(outline, 5, col, w, true);
        line(px(0.42f), py(0.56f), px(0.64f), py(0.56f), col, w);
        line(px(0.53f), py(0.44f), px(0.53f), py(0.68f), col, w);
        break;
    }
    case ICON_FOLDER:
    case ICON_FOLDER_PLUS:
    case ICON_MUSIC_FOLDER:
    case ICON_FOLDER_OPEN: {
        float folder[10] = {px(0.10f), py(0.28f), px(0.40f), py(0.28f), px(0.48f), py(0.38f),
                            px(0.88f), py(0.38f), px(0.88f), py(0.82f)};
        polyline(folder, 5, col, w, false);
        line(px(0.10f), py(0.82f), px(0.88f), py(0.82f), col, w);
        line(px(0.10f), py(0.28f), px(0.10f), py(0.82f), col, w);
        if (kind == ICON_FOLDER_PLUS) {
            line(px(0.42f), py(0.60f), px(0.66f), py(0.60f), col, w);
            line(px(0.54f), py(0.48f), px(0.54f), py(0.72f), col, w);
        } else if (kind == ICON_MUSIC_FOLDER) {
            fill_ellipse(px(0.40f), py(0.65f), size * 0.075f, size * 0.06f, col);
            line(px(0.46f), py(0.64f), px(0.46f), py(0.46f), col, w);
            line(px(0.46f), py(0.46f), px(0.62f), py(0.51f), col, w);
        }
        break;
    }
    case ICON_CHEVRON_DOWN: {
        float pts[6] = {px(0.24f), py(0.38f), px(0.50f), py(0.64f), px(0.76f), py(0.38f)};
        polyline(pts, 3, col, w);
        break;
    }
    case ICON_TRASH: {
        line(px(0.16f), py(0.28f), px(0.84f), py(0.28f), col, w);
        line(px(0.38f), py(0.18f), px(0.62f), py(0.18f), col, w);
        line(px(0.38f), py(0.18f), px(0.38f), py(0.28f), col, w);
        line(px(0.62f), py(0.18f), px(0.62f), py(0.28f), col, w);
        float body[4] = {px(0.28f), py(0.36f), px(0.30f), py(0.86f)};
        polyline(body, 2, col, w);
        line(px(0.30f), py(0.86f), px(0.70f), py(0.86f), col, w);
        line(px(0.70f), py(0.86f), px(0.72f), py(0.36f), col, w);
        line(px(0.43f), py(0.46f), px(0.43f), py(0.74f), col, w * 0.8f);
        line(px(0.57f), py(0.46f), px(0.57f), py(0.74f), col, w * 0.8f);
        break;
    }
    case ICON_IMAGE: {
        stroke_round(mkrect(px(0.10f), py(0.20f), px(0.90f), py(0.80f)), size * 0.1f, col, w);
        fill_ellipse(px(0.34f), py(0.40f), size * 0.07f, size * 0.07f, col);
        float hill[8] = {px(0.16f), py(0.72f), px(0.40f), py(0.50f), px(0.56f), py(0.64f),
                         px(0.68f), py(0.54f)};
        polyline(hill, 4, col, w);
        line(px(0.68f), py(0.54f), px(0.86f), py(0.72f), col, w);
        break;
    }
    case ICON_SETTINGS: {
        stroke_ellipse(cx, cy, size * 0.17f, size * 0.17f, col, w);
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * 3.14159265f / 4.0f;
            float c = cosf(a), s = sinf(a);
            line(cx + c * size * 0.28f, cy + s * size * 0.28f, cx + c * size * 0.42f,
                 cy + s * size * 0.42f, col, w);
        }
        break;
    }
    case ICON_INFO: {
        stroke_ellipse(cx, cy, size * 0.38f, size * 0.38f, col, w);
        fill_ellipse(cx, cy - size * 0.19f, size * 0.055f, size * 0.055f, col);
        line(cx, cy - size * 0.05f, cx, cy + size * 0.22f, col, w * 1.2f);
        break;
    }
    case ICON_REFRESH: {
        arc(cx, cy, size * 0.32f, 40.0f, 280.0f, col, w);
        float ex = cx + cosf(40.0f * 3.14159265f / 180.0f) * size * 0.32f;
        float ey = cy + sinf(40.0f * 3.14159265f / 180.0f) * size * 0.32f;
        line(ex, ey, ex - size * 0.05f, ey - size * 0.18f, col, w);
        line(ex, ey, ex + size * 0.17f, ey + size * 0.03f, col, w);
        break;
    }
    case ICON_EXTERNAL: {
        float pts[6] = {px(0.40f), py(0.16f), px(0.84f), py(0.16f), px(0.84f), py(0.60f)};
        polyline(pts, 3, col, w);
        line(px(0.84f), py(0.16f), px(0.46f), py(0.54f), col, w);
        float box[6] = {px(0.60f), py(0.34f), px(0.24f), py(0.34f), px(0.24f), py(0.84f)};
        polyline(box, 3, col, w);
        line(px(0.24f), py(0.84f), px(0.74f), py(0.84f), col, w);
        break;
    }
    case ICON_DROPZONE: {
        fill_ellipse(px(0.34f), py(0.72f), size * 0.15f, size * 0.11f, col);
        line(px(0.48f), py(0.72f), px(0.48f), py(0.20f), col, size * 0.09f);
        float flag[8] = {px(0.48f), py(0.22f), px(0.80f), py(0.34f), px(0.72f), py(0.46f),
                         px(0.80f), py(0.58f)};
        polyline(flag, 4, col, size * 0.075f);
        line(px(0.80f), py(0.34f), px(0.48f), py(0.34f), col, size * 0.06f);
        break;
    }
    default:
        break;
    }
}
