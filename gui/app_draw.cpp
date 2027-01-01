// NCM-OUI GUI 绘制：Direct2D 自绘全部界面。
#include "app_internal.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace {

std::wstring upper_ascii(std::wstring s)
{
    for (auto &c : s) {
        if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
    }
    return s;
}

} // namespace

void App::ensure_render_target()
{
    if (!hwnd_ || !d2d_) return;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    UINT32 w = (UINT32)(rc.right - rc.left);
    UINT32 h = (UINT32)(rc.bottom - rc.top);
    if (w == 0 || h == 0) return;
    if (!rt_) {
        D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties();
        rtp.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hrtp = D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h));
        if (FAILED(d2d_->CreateHwndRenderTarget(rtp, hrtp, &rt_)) || !rt_) {
            rt_ = nullptr;
            return;
        }
        rt_->SetDpi(96.0f, 96.0f);
    } else {
        D2D1_SIZE_F size = rt_->GetSize();
        if ((UINT32)size.width != w || (UINT32)size.height != h) rt_->Resize(D2D1::SizeU(w, h));
    }
}

void App::paint()
{
    ensure_render_target();
    if (!rt_) return;
    const Palette &pal = palette_for(dark_);
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    ui_.begin(rt_, d2d_, dwrite_, &pal, scale_);
    rt_->Clear(ui_.color(pal.window));
    draw_all();
    ui_.end();
    HRESULT hr = rt_->EndDraw(NULL, NULL);
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET) {
        ui_.clear_caches();
        rt_->Release();
        rt_ = nullptr;
    }
}

void App::draw_all()
{
    RECT rc;
    GetClientRect(hwnd_, &rc);
    float w = (float)(rc.right - rc.left) / scale_;
    float h = (float)(rc.bottom - rc.top) / scale_;
    if (w < 1.0f || h < 1.0f) return;
    draw_header(w);
    draw_central(w, h);
    draw_footer(w, h);
    if (menu_kind_ != 0) draw_menu();
    if (dialog_ != 0) {
        draw_dialog_mask(w, h);
        if (dialog_ == 1)
            draw_options_dialog(w, h);
        else if (dialog_ == 2)
            draw_settings_dialog(w, h);
        else if (dialog_ == 3)
            draw_about_dialog(w, h);
    }
    if (toast_active_) draw_toast(w);
    if (open_combo_ >= 0) draw_combo_popup();
}

void App::draw_header(float w)
{
    const Palette &p = *ui_.pal;
    float hh = 52.0f;
    ui_.fill_rect(mkrect(0.0f, 0.0f, w, hh), p.chrome);
    ui_.line(0.0f, hh - 0.5f, w, hh - 0.5f, p.border_subtle, 1.0f);
    ui_.app_mark(20.0f, 12.0f, 28.0f);
    ui_.text(mkrect(58.0f, 10.0f, 200.0f, 42.0f), L"NCM OUI", 15.0f, p.text, true, 0, false, true);

    float tx = 270.0f;
    {
        float tw = ui_.text_width(L"本地转换", 14.0f, true);
        RectF r = mkrect(tx, 10.0f, tx + tw + 8.0f, 42.0f);
        bool active = dialog_ != 3;
        bool hot = ui_.is_hot(ACT_TAB_CONVERT, 0);
        ui_.text(mkrect(r.l, r.t, r.r, r.b - 2.0f), L"本地转换", 14.0f, active || hot ? p.text : p.muted, active, 0,
                 false, true);
        if (active)
            ui_.fill_round(mkrect(tx + 4.0f, 48.0f, tx + tw + 4.0f, 50.5f), 1.2f, p.primary);
        else if (hot)
            ui_.fill_round(mkrect(tx + 4.0f, 49.0f, tx + tw + 4.0f, 50.5f), 1.2f, p.border);
        ui_.add_region(r, ACT_TAB_CONVERT, 0);
        tx = r.r + 18.0f;
    }
    {
        float tw = ui_.text_width(L"关于", 14.0f, false);
        RectF r = mkrect(tx, 10.0f, tx + tw + 8.0f, 42.0f);
        bool active = dialog_ == 3;
        bool hot = ui_.is_hot(ACT_TAB_ABOUT, 0);
        ui_.text(mkrect(r.l, r.t, r.r, r.b - 2.0f), L"关于", 14.0f, active || hot ? p.text : p.muted, active, 0, false,
                 true);
        if (active)
            ui_.fill_round(mkrect(tx + 4.0f, 48.0f, tx + tw + 4.0f, 50.5f), 1.2f, p.primary);
        else if (hot)
            ui_.fill_round(mkrect(tx + 4.0f, 49.0f, tx + tw + 4.0f, 50.5f), 1.2f, p.border);
        ui_.add_region(r, ACT_TAB_ABOUT, 0);
    }

    float ix = w - 20.0f - 32.0f;
    {
        RectF r = mkrect(ix, 10.0f, ix + 32.0f, 42.0f);
        if (ui_.is_hot(ACT_TOP_ABOUT, 0)) ui_.fill_round(r, 5.0f, p.hover);
        ui_.icon(ICON_INFO, r.cx(), r.cy(), 17.0f, p.muted);
        ui_.add_region(r, ACT_TOP_ABOUT, 0);
        ix -= 32.0f + 6.0f;
    }
    {
        RectF r = mkrect(ix, 10.0f, ix + 32.0f, 42.0f);
        if (ui_.is_hot(ACT_TOP_SETTINGS, 0)) ui_.fill_round(r, 5.0f, p.hover);
        ui_.icon(ICON_SETTINGS, r.cx(), r.cy(), 17.0f, p.muted);
        ui_.add_region(r, ACT_TOP_SETTINGS, 0);
    }
}

void App::draw_central(float w, float h)
{
    const Palette &p = *ui_.pal;
    float card_l = 20.0f, card_t = 72.0f, card_r = w - 20.0f, card_b = h - 74.0f;
    if (card_b <= card_t + 120.0f) return;
    ui_.fill_round(mkrect(card_l, card_t, card_r, card_b), 8.0f, p.surface);
    ui_.stroke_round(mkrect(card_l, card_t, card_r, card_b), 8.0f, p.border_subtle, 1.0f);
    float toolbar_b = card_t + 56.0f;
    ui_.line(card_l + 1.0f, toolbar_b, card_r - 1.0f, toolbar_b, p.border_subtle, 1.0f);
    draw_toolbar(mkrect(card_l, card_t, card_r, toolbar_b));
    if (entries_.empty()) {
        draw_empty_state(mkrect(card_l + 1.0f, toolbar_b + 1.0f, card_r - 1.0f, card_b - 1.0f));
    } else {
        draw_table(mkrect(card_l, card_t, card_r, card_b), toolbar_b);
    }
}

void App::draw_toolbar(RectF card)
{
    const Palette &p = *ui_.pal;
    bool bsy = busy();
    bool has_rows = !entries_.empty();
    float y = card.t + 12.0f, bh = 32.0f;
    float x = card.l + 14.0f;
    auto place_left = [&](const wchar_t *label, int icon, bool enabled, bool active, int action) {
        float bw = ui_.button_width(label, icon, 13.0f);
        ui_.button(mkrect(x, y, x + bw, y + bh), label, icon, BTN_SECONDARY, enabled, active, action);
        x += bw + 6.0f;
    };
    place_left(L"添加文件", ICON_FILE_PLUS, !bsy, false, ACT_ADD_FILES);
    place_left(L"添加文件夹", ICON_FOLDER_PLUS, !bsy, false, ACT_ADD_FOLDER);
    place_left(L"网易云目录", ICON_MUSIC_FOLDER, !bsy, false, ACT_NETEASE);
    {
        float bw = ui_.button_width(L"批量选择", ICON_CHEVRON_DOWN, 13.0f);
        select_anchor_ = mkrect(x, y, x + bw, y + bh);
        ui_.button(select_anchor_, L"批量选择", ICON_CHEVRON_DOWN, BTN_SECONDARY, !bsy && has_rows,
                   menu_kind_ == 1, ACT_SELECT_MENU);
        x += bw + 6.0f;
    }

    float rx = card.r - 14.0f;
    auto place_right = [&](const wchar_t *label, int icon, int kind, bool enabled, int action) {
        float bw = ui_.button_width(label, icon, 13.0f);
        RectF r = mkrect(rx - bw, y, rx, y + bh);
        ui_.button(r, label, icon, kind, enabled, false, action);
        rx = r.l - 6.0f;
    };
    place_right(L"清空列表", ICON_NONE, BTN_GHOST, !bsy && has_rows, ACT_CLEAR);
    place_right(L"移除所选", ICON_TRASH, BTN_GHOST, !bsy && any_selected(), ACT_REMOVE_SELECTED);
    place_right(L"导出封面", ICON_IMAGE, BTN_GHOST, !bsy && !selected_convertible().empty(), ACT_EXPORT_COVER);

    if (has_rows) {
        // 窗口较窄时按剩余空间收缩筛选框，避免覆盖左侧按钮
        float available = rx - x - 2.0f;
        float fw = std::min(140.0f, available);
        if (fw >= 56.0f) {
            RectF fr = mkrect(rx - fw, y + 1.0f, rx, y + bh - 1.0f);
            bool focused = focus_field_ == 1;
            ui_.fill_round(fr, 6.0f, p.surface_soft);
            ui_.stroke_round(fr, 6.0f, focused ? p.primary : p.border_subtle, focused ? 1.3f : 1.0f);
            if (filter_text_.empty()) {
                ui_.text(mkrect(fr.l + 10.0f, fr.t, fr.r - 8.0f, fr.b), L"筛选文件…", 13.0f, p.disabled, false, 0, true,
                         true);
            } else {
                ui_.text(mkrect(fr.l + 10.0f, fr.t, fr.r - 8.0f, fr.b), filter_text_, 13.0f, p.text, false, 0, false, true);
            }
            if (focused && caret_on_) {
                float tw = ui_.text_width(filter_text_, 13.0f, false);
                float cx = fr.l + 10.0f + tw;
                if (cx > fr.r - 8.0f) cx = fr.r - 8.0f;
                ui_.line(cx, fr.t + 6.0f, cx, fr.b - 6.0f, p.text, 1.2f);
            }
            ui_.add_region(fr, ACT_FILTER, 0);
        }
    }
}

void App::draw_empty_state(RectF area)
{
    const Palette &p = *ui_.pal;
    RectF inner = area.inset(28.0f, 28.0f);
    float box_w = std::min(inner.w(), 820.0f);
    float box_h = 320.0f;
    if (box_h > inner.h()) box_h = std::max(180.0f, inner.h());
    if (box_h < 180.0f || box_w < 300.0f) return;
    RectF box = mkrect(inner.cx() - box_w / 2.0f, inner.cy() - box_h / 2.0f, inner.cx() + box_w / 2.0f,
                       inner.cy() + box_h / 2.0f);
    ui_.fill_round(box, 8.0f, p.surface_soft);
    ui_.stroke_dashed_round(box, 8.0f, p.border);

    ui_.push_clip(box.inset(2.0f, 2.0f));
    float cy = box.t + 18.0f;
    ui_.icon(ICON_DROPZONE, box.cx(), cy + 26.0f, 52.0f, p.primary_hover);
    cy += 52.0f + 18.0f;
    ui_.text(mkrect(box.l + 20.0f, cy, box.r - 20.0f, cy + 26.0f), L"拖入 .ncm 文件或文件夹到这里", 16.0f, p.text,
             true, 1, true, true);
    cy += 30.0f;
    ui_.text(mkrect(box.l + 20.0f, cy, box.r - 20.0f, cy + 20.0f),
             L"支持自动递归扫描子目录，识别 MP3 / FLAC 容器并写入音乐标签与封面", 13.0f, p.muted, false, 1, true,
             true);
    cy += 26.0f;

    const wchar_t *labels[3] = {L"添加 NCM 文件", L"添加文件夹", L"扫描网易云目录"};
    int icons[3] = {ICON_FILE_PLUS, ICON_FOLDER_PLUS, ICON_MUSIC_FOLDER};
    int kinds[3] = {BTN_PRIMARY, BTN_SECONDARY, BTN_SECONDARY};
    int actions[3] = {ACT_EMPTY_FILES, ACT_EMPTY_FOLDER, ACT_EMPTY_NETEASE};
    float widths[3];
    float total = 0.0f;
    for (int i = 0; i < 3; ++i) {
        widths[i] = std::max(150.0f, ui_.button_width(labels[i], icons[i], 13.0f));
        total += widths[i] + (i ? 8.0f : 0.0f);
    }
    float bx = box.cx() - total / 2.0f;
    for (int i = 0; i < 3; ++i) {
        ui_.button(mkrect(bx, cy, bx + widths[i], cy + 34.0f), labels[i], icons[i], kinds[i], !busy(), false,
                   actions[i]);
        bx += widths[i] + 8.0f;
    }
    cy += 46.0f;
    float ow = ui_.button_width(L"转换设置", ICON_SETTINGS, 13.0f);
    ui_.button(mkrect(box.cx() - ow / 2.0f, cy, box.cx() + ow / 2.0f, cy + 32.0f), L"转换设置", ICON_SETTINGS,
               BTN_GHOST, !busy(), false, ACT_EMPTY_OPTIONS);
    ui_.pop_clip();
}

void App::draw_table(RectF card, float top)
{
    const Palette &p = *ui_.pal;
    bool bsy = busy();
    auto rows = visible_rows();
    float head_h = 36.0f;
    float head_t = top, head_b = top + head_h;
    float row_h = 46.0f;
    float status_w = 128.0f;
    bool has_variant = false;
    for (const auto &e : entries_) {
        if (e.profile == NCM_PROFILE_UNSUPPORTED_VARIANT) {
            has_variant = true;
            break;
        }
    }
    float profile_w = has_variant ? 157.0f : 112.0f;
    float fixed = 44.0f + profile_w + 72.0f + 72.0f + 88.0f + status_w;
    float file_w = std::max(160.0f, card.w() - 48.0f - fixed);
    float cb_x = card.l;
    float file_x = cb_x + 44.0f;
    float profile_x = file_x + file_w;
    float audio_x = profile_x + profile_w;
    float cover_x = audio_x + 72.0f;
    float size_x = cover_x + 72.0f;
    float status_x = size_x + 88.0f;

    /* 表头 */
    ui_.fill_round(mkrect(card.l + 1.0f, head_t, card.r - 1.0f, head_b), 7.0f, p.surface_soft);
    ui_.line(card.l + 1.0f, head_b, card.r - 1.0f, head_b, p.border_subtle, 1.0f);

    bool any_conv = false, all_sel = true, any_sel = false;
    for (size_t idx : rows) {
        const Entry &e = entries_[idx];
        if (!is_convertible(e)) continue;
        any_conv = true;
        if (e.selected)
            any_sel = true;
        else
            all_sel = false;
    }
    bool some_sel = any_sel && !all_sel;
    ui_.checkbox(mkrect(cb_x + 14.0f, head_t + 9.0f, cb_x + 32.0f, head_t + 27.0f), L"", all_sel && any_conv,
                 !bsy && any_conv, ACT_SELECT_ALL, 0, some_sel);

    struct Col {
        const wchar_t *label;
        float x;
        float w;
        int sort;
    };
    Col cols[6] = {
        {L"文件", file_x, file_w, 1},       {L"容器类型", profile_x, profile_w, 2},
        {L"音频", audio_x, 72.0f, 3},       {L"封面", cover_x, 72.0f, 4},
        {L"大小", size_x, 88.0f, 5},        {L"状态", status_x, status_w, 6},
    };
    for (const auto &c : cols) {
        float label_x = c.x + 12.0f;
        ui_.text(mkrect(label_x, head_t, c.x + c.w - 4.0f, head_b), c.label, 12.5f, p.muted, false, 0, true, true);
        if (sort_col_ == c.sort) {
            float tw = ui_.text_width(c.label, 12.5f, false);
            float gx = label_x + tw + 6.0f;
            float gy = head_t + head_h / 2.0f;
            if (sort_asc_) {
                float tri[6] = {gx, gy + 3.0f, gx + 4.0f, gy + 3.0f, gx + 2.0f, gy - 2.5f};
                ui_.fill_poly(tri, 3, p.muted);
            } else {
                float tri[6] = {gx, gy - 3.0f, gx + 4.0f, gy - 3.0f, gx + 2.0f, gy + 2.5f};
                ui_.fill_poly(tri, 3, p.muted);
            }
        }
        ui_.add_region(mkrect(c.x, head_t, c.x + c.w, head_b), ACT_SORT, (unsigned long long)c.sort, 0);
    }

    /* 行区 */
    float list_t = head_b;
    float list_b = card.b - 8.0f;
    float view_h = list_b - list_t;
    if (view_h < row_h) return;
    float content_h = (float)rows.size() * row_h;
    float max_scroll = std::max(0.0f, content_h - view_h);
    if (table_scroll_ > max_scroll) table_scroll_ = max_scroll;
    if (table_scroll_ < 0.0f) table_scroll_ = 0.0f;

    ui_.push_clip(mkrect(card.l + 1.0f, list_t, card.r - 1.0f, list_b));
    int first = (int)(table_scroll_ / row_h);
    float y_off = list_t - (table_scroll_ - (float)first * row_h);
    for (int i = first; i < (int)rows.size(); ++i) {
        float ry = y_off + (float)(i - first) * row_h;
        if (ry >= list_b) break;
        if (ry + row_h <= list_t) continue;
        const Entry &e = entries_[rows[i]];
        float cy = ry + row_h / 2.0f;
        ui_.add_region(mkrect(card.l + 1.0f, ry, card.r - 1.0f, ry + row_h), ACT_ROW, e.id, 0);
        if (selected_id_ == e.id)
            ui_.fill_rect(mkrect(card.l + 1.0f, ry, card.r - 1.0f, ry + row_h), p.selection);
        ui_.line(card.l + 1.0f, ry + row_h - 0.5f, card.r - 1.0f, ry + row_h - 0.5f, p.border_subtle, 1.0f);

        bool can = is_convertible(e) && !bsy;
        ui_.checkbox(mkrect(cb_x + 14.0f, ry + (row_h - 18.0f) / 2.0f, cb_x + 32.0f, ry + (row_h - 18.0f) / 2.0f + 18.0f),
                     L"", e.selected, can, ACT_ROW_CHECK, e.id);
        ui_.text(mkrect(file_x + 12.0f, ry, file_x + file_w - 8.0f, ry + row_h), e.file_name, 13.0f, p.text, false, 0,
                 true, true);

        ui_.pill_at(profile_text(e.profile), profile_x + 10.0f, cy, p.muted, p.elevated, 12.0f);

        std::wstring af = upper_ascii(to_wide(e.audio_format));
        if (af.empty()) af = L"—";
        if (af == L"FLAC")
            ui_.pill_at(af, audio_x + 10.0f, cy, p.primary_hover, p.selection, 12.0f);
        else
            ui_.pill_at(af, audio_x + 10.0f, cy, p.muted, p.elevated, 12.0f);

        std::wstring cf = upper_ascii(to_wide(e.cover_format));
        if (cf.empty() || cf == L"NONE") cf = L"—";
        ui_.pill_at(cf, cover_x + 10.0f, cy, p.muted, p.elevated, 12.0f);

        ui_.text(mkrect(size_x + 12.0f, ry, size_x + 88.0f - 4.0f, ry + row_h), format_bytes(e.source_size), 13.0f,
                 p.text, false, 0, true, true);

        float scx = status_x + 10.0f;
        if (e.state == ST_CONVERTING) {
            std::wstring label = L"转换中 " + std::to_wstring(e.progress) + L"%";
            float w = ui_.pill_width(label, 12.0f);
            ui_.pill(mkrect(scx, ry + 7.0f, scx + w, ry + 27.0f), label, p.primary_hover, p.selection, 12.0f);
            ui_.progress_bar(mkrect(scx, ry + 32.0f, scx + 110.0f, ry + 35.0f), e.progress, p.elevated, p.primary);
        } else {
            uint32_t fg = p.muted, bg = p.elevated;
            switch (e.state) {
            case ST_DONE:
                fg = p.success;
                bg = p.success_bg;
                break;
            case ST_SKIPPED:
                fg = p.warning;
                bg = p.warning_bg;
                break;
            case ST_FAILED:
            case ST_UNSUPPORTED:
                fg = p.danger;
                bg = p.danger_bg;
                break;
            default:
                break;
            }
            ui_.pill_at(state_text(e.state), scx, cy, fg, bg, 12.0f);
        }
    }
    ui_.pop_clip();

    if (max_scroll > 0.5f) {
        float track_x = card.r - 7.0f;
        float thumb_h = std::max(28.0f, view_h * view_h / content_h);
        float thumb_y = list_t + (view_h - thumb_h) * (table_scroll_ / max_scroll);
        ui_.fill_round(mkrect(track_x, list_t + 2.0f, track_x + 4.0f, list_b - 2.0f), 2.0f, p.border_subtle);
        ui_.fill_round(mkrect(track_x, thumb_y, track_x + 4.0f, thumb_y + thumb_h), 2.0f, p.border);
    }
}

void App::draw_footer(float w, float h)
{
    const Palette &p = *ui_.pal;
    float ft = h - 54.0f;
    ui_.fill_rect(mkrect(0.0f, ft, w, h), p.chrome);
    ui_.line(0.0f, ft + 0.5f, w, ft + 0.5f, p.border_subtle, 1.0f);

    int selected = (int)selected_convertible().size();
    int total = (int)entries_.size();
    int success = 0, failed = 0;
    for (const auto &e : entries_) {
        if (e.state == ST_DONE)
            success++;
        else if (e.state == ST_FAILED)
            failed++;
    }
    bool converting = converting_;
    float by = ft + 11.0f, bh = 32.0f;
    float cy = ft + 27.0f;

    float x = 20.0f;
    ui_.text(mkrect(x, ft, x + 60.0f, h), L"保存到", 13.0f, p.muted, false, 0, false, true);
    x += ui_.text_width(L"保存到", 13.0f, false) + 6.0f;
    float path_w = 150.0f;
    std::wstring path_text = ui_.elide_middle(output_dir_, 13.0f, false, path_w);
    ui_.text(mkrect(x, ft, x + path_w, h), path_text, 13.0f, p.text, false, 0, false, true);
    x += path_w + 6.0f;
    {
        float bw = ui_.button_width(L"更改目录", ICON_FOLDER, 13.0f);
        ui_.button(mkrect(x, by, x + bw, by + bh), L"更改目录", ICON_FOLDER, BTN_SECONDARY, !busy(), false,
                   ACT_CHANGE_DIR);
        x += bw + 6.0f;
    }
    if (!converting) {
        float bw = ui_.button_width(L"打开目录", ICON_EXTERNAL, 13.0f);
        ui_.button(mkrect(x, by, x + bw, by + bh), L"打开目录", ICON_EXTERNAL, BTN_GHOST, true, false, ACT_OPEN_DIR);
        x += bw + 6.0f;
        if (total > 0) {
            float bw2 = ui_.button_width(L"转换设置", ICON_SETTINGS, 13.0f);
            ui_.button(mkrect(x, by, x + bw2, by + bh), L"转换设置", ICON_SETTINGS, BTN_SECONDARY, !busy(), false,
                       ACT_OPTIONS);
            x += bw2 + 6.0f;
        }
    }
    float left_end = x;

    float right = w - 20.0f;
    std::wstring start_label =
        selected > 0 ? (L"开始转换 (" + std::to_wstring(selected) + L")") : std::wstring(L"开始转换");
    float sw = std::max(128.0f, ui_.button_width(start_label, ICON_NONE, 13.0f));
    float sb_y = ft + 10.0f, sb_h = 34.0f;
    RectF sr = mkrect(right - sw, sb_y, right, sb_y + sb_h);
    ui_.button(sr, start_label, ICON_NONE, BTN_PRIMARY, !busy() && selected > 0, false, ACT_START);
    float left_of_start = sr.l - 12.0f;

    if (converting) {
        float cw = ui_.button_width(L"取消", ICON_NONE, 13.0f);
        RectF cr = mkrect(left_of_start - cw, sb_y, left_of_start, sb_y + sb_h);
        ui_.button(cr, L"取消", ICON_NONE, BTN_SECONDARY, true, false, ACT_CANCEL);
        float px = cr.l - 12.0f;
        RectF pr = mkrect(px - 100.0f, cy - 3.0f, px, cy + 3.0f);
        // 整体进度（按音频大小加权）
        uint64_t weight_total = 0, weight_done = 0;
        for (const auto &e : entries_) {
            bool active = false;
            for (unsigned long long id : active_ids_) {
                if (id == e.id) {
                    active = true;
                    break;
                }
            }
            if (!active) continue;
            uint64_t wt = e.audio_size ? e.audio_size : 1;
            weight_total += wt;
            weight_done += wt * (uint64_t)(e.progress < 0 ? 0 : (e.progress > 100 ? 100 : e.progress)) / 100;
        }
        int percent = weight_total ? (int)(weight_done * 100 / weight_total) : 0;
        if (percent > 100) percent = 100;
        ui_.progress_bar(pr, percent, p.elevated, p.primary);
        int completed = 0;
        for (const auto &e : entries_) {
            if (e.state == ST_DONE || e.state == ST_FAILED || e.state == ST_SKIPPED || e.state == ST_CANCELLED)
                completed++;
        }
        std::wstring summary = L"已完成 " + std::to_wstring(completed) + L" / " + std::to_wstring(total) + L" 个文件";
        summary = ui_.elide_end(summary, 13.0f, false, std::max(0.0f, pr.l - 12.0f - left_end));
        float tw = ui_.text_width(summary, 13.0f, false);
        if (tw > 0.0f)
            ui_.text(mkrect(pr.l - 12.0f - tw, ft, pr.l - 12.0f, h), summary, 13.0f, p.muted, false, 2, false, true);
    } else {
        std::wstring summary;
        if (total == 0) {
            summary = scanning_jobs_ > 0 ? L"正在扫描文件…" : L"未添加文件";
        } else {
            summary = L"已选 " + std::to_wstring(selected) + L" / " + std::to_wstring(total) + L" 个";
            if (!filter_lower().empty()) {
                summary += L"（筛选显示 " + std::to_wstring(visible_rows().size()) + L" 个）";
            }
            if (success > 0 || failed > 0) {
                summary += L"  ·  完成 " + std::to_wstring(success);
                if (failed > 0) summary += L"，失败 " + std::to_wstring(failed);
            } else if (scanning_jobs_ > 0) {
                summary += L"  ·  正在检测";
            }
        }
        summary = ui_.elide_end(summary, 13.0f, false, std::max(0.0f, left_of_start - left_end));
        float tw = ui_.text_width(summary, 13.0f, false);
        if (tw > 0.0f)
            ui_.text(mkrect(left_of_start - tw, ft, left_of_start, h), summary, 13.0f, p.muted, false, 2, false, true);
    }
}

void App::draw_toast(float w)
{
    const Palette &p = *ui_.pal;
    if (!toast_active_) return;
    int level = toast_cur_.level;
    const wchar_t *prefix = level == 1 ? L"WARN" : (level == 2 ? L"ERROR" : L"");
    uint32_t pcolor = level == 1 ? p.warning : (level == 2 ? p.danger : p.text);
    float pw = prefix[0] ? ui_.text_width(prefix, 12.5f, true) + 10.0f : 0.0f;
    float max_text = std::min(520.0f, w - 80.0f) - pw - 34.0f;
    std::wstring body = ui_.elide_end(toast_cur_.text, 13.0f, false, std::max(60.0f, max_text));
    float bw = ui_.text_width(body, 13.0f, false);
    float box_w = std::max(140.0f, std::min(520.0f, pw + bw + 34.0f));
    RectF r = mkrect(w / 2.0f - box_w / 2.0f, 60.0f, w / 2.0f + box_w / 2.0f, 96.0f);
    ui_.fill_round(mkrect(r.l, r.t + 3.0f, r.r, r.b + 3.0f), 8.0f, p.shadow);
    ui_.fill_round(r, 8.0f, p.surface);
    ui_.stroke_round(r, 8.0f, level == 1 ? p.warning : (level == 2 ? p.danger : p.border_subtle), 1.0f);
    float tx = r.l + 16.0f;
    if (prefix[0]) {
        ui_.text(mkrect(tx, r.t, tx + pw, r.b), prefix, 12.5f, pcolor, true, 0, false, true);
        tx += pw;
    }
    ui_.text(mkrect(tx, r.t, r.r - 16.0f, r.b), body, 13.0f, p.text, false, 0, true, true);
}

void App::draw_combo(RectF r, int combo_id)
{
    const Palette &p = *ui_.pal;
    bool enabled = combo_enabled(combo_id);
    bool hot = enabled && ui_.is_hot(ACT_OPT_COMBO, (unsigned long long)combo_id);
    bool open = open_combo_ == combo_id;
    ui_.fill_round(r, 6.0f, enabled ? p.surface_soft : p.elevated);
    ui_.stroke_round(r, 6.0f, open ? p.primary : (hot ? p.border : p.border_subtle), open ? 1.3f : 1.0f);
    ui_.text(mkrect(r.l + 10.0f, r.t, r.r - 28.0f, r.b), combo_label(combo_id), 13.0f, enabled ? p.text : p.disabled,
             false, 0, true, true);
    ui_.icon(ICON_CHEVRON_DOWN, r.r - 14.0f, r.cy(), 11.0f, enabled ? p.muted : p.disabled);
    if (enabled) ui_.add_region(r, ACT_OPT_COMBO, (unsigned long long)combo_id);
    combo_rects_[combo_id] = r;
}

void App::draw_combo_popup()
{
    if (open_combo_ < 0 || open_combo_ >= COMBO_COUNT) return;
    const Palette &p = *ui_.pal;
    int count = 0;
    const ComboItem *items = combo_items(open_combo_, count);
    if (!items || count <= 0) return;
    RectF box = combo_rects_[open_combo_];
    float item_h = 30.0f;
    float pop_w = box.w();
    for (int i = 0; i < count; ++i) {
        float iw = ui_.text_width(items[i].label, 13.0f, false) + 50.0f;
        if (iw > pop_w) pop_w = iw;
    }
    if (pop_w < 140.0f) pop_w = 140.0f;
    float pop_h = (float)count * item_h + 8.0f;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    float cw = (float)(rc.right - rc.left) / scale_;
    float ch = (float)(rc.bottom - rc.top) / scale_;
    float l = box.l, t = box.b + 4.0f;
    if (l + pop_w > cw - 8.0f) l = cw - 8.0f - pop_w;
    if (t + pop_h > ch - 8.0f) t = box.t - 4.0f - pop_h;
    if (l < 8.0f) l = 8.0f;
    if (t < 8.0f) t = 8.0f;
    RectF pop = mkrect(l, t, l + pop_w, t + pop_h);
    ui_.fill_round(mkrect(pop.l, pop.t + 4.0f, pop.r, pop.b + 4.0f), 8.0f, p.shadow);
    ui_.fill_round(pop, 7.0f, p.surface);
    ui_.stroke_round(pop, 7.0f, p.border_subtle, 1.0f);
    int cur = combo_value(open_combo_);
    for (int i = 0; i < count; ++i) {
        RectF ir = mkrect(pop.l + 4.0f, pop.t + 4.0f + (float)i * item_h, pop.r - 4.0f,
                          pop.t + 4.0f + (float)(i + 1) * item_h);
        bool hot = ui_.is_hot(ACT_COMBO_ITEM, (unsigned long long)items[i].value);
        if (hot) ui_.fill_round(ir, 4.0f, p.hover);
        ui_.text(mkrect(ir.l + 10.0f, ir.t, ir.r - 26.0f, ir.b), items[i].label, 13.0f, p.text, false, 0, true, true);
        if (items[i].value == cur) {
            float cx = ir.r - 14.0f, cy = ir.cy();
            float chk[6] = {cx - 5.0f, cy, cx - 1.0f, cy + 4.0f, cx + 6.0f, cy - 4.0f};
            ui_.polyline(chk, 3, p.primary, 1.8f);
        }
        ui_.add_region(ir, ACT_COMBO_ITEM, (unsigned long long)items[i].value);
    }
}

void App::draw_menu()
{
    if (menu_kind_ == 0) return;
    const Palette &p = *ui_.pal;
    static const wchar_t *const sel_items[5] = {L"选择全部可转换文件", L"只选择失败文件", L"只选择未完成文件",
                                                L"取消已完成文件的选择", L"取消全部选择"};
    static const wchar_t *const ctx_items[4] = {L"定位输出文件", L"定位源 NCM 文件", L"打开输出目录",
                                                L"从列表移除"};
    const wchar_t *const *labels = menu_kind_ == 1 ? sel_items : ctx_items;
    int count = menu_kind_ == 1 ? 5 : 4;
    bool enabled[6] = {true, true, true, true, true, true};
    if (menu_kind_ == 2) {
        Entry *e = find_entry(menu_entry_);
        bool out_ok = e && !e->output.empty() && file_exists(e->output);
        bool src_ok = e && !e->source_removed && file_exists(e->source);
        enabled[0] = out_ok;
        enabled[1] = src_ok;
        enabled[2] = true;
        enabled[3] = !busy();
    }
    float item_h = 30.0f;
    float menu_w = 0.0f;
    for (int i = 0; i < count; ++i) {
        float iw = ui_.text_width(labels[i], 13.0f, false) + 32.0f;
        if (iw > menu_w) menu_w = iw;
    }
    if (menu_w < 150.0f) menu_w = 150.0f;
    float menu_h = (float)count * item_h + 8.0f;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    float cw = (float)(rc.right - rc.left) / scale_;
    float ch = (float)(rc.bottom - rc.top) / scale_;
    float l = menu_x_, t = menu_y_;
    if (l + menu_w > cw - 8.0f) l = cw - 8.0f - menu_w;
    if (t + menu_h > ch - 8.0f) t = ch - 8.0f - menu_h;
    if (l < 8.0f) l = 8.0f;
    if (t < 8.0f) t = 8.0f;
    RectF pop = mkrect(l, t, l + menu_w, t + menu_h);
    menu_rect_ = pop;
    menu_item_count_ = count;
    for (int i = 0; i < count; ++i) menu_item_enabled_[i] = enabled[i];
    ui_.fill_round(mkrect(pop.l, pop.t + 4.0f, pop.r, pop.b + 4.0f), 8.0f, p.shadow);
    ui_.fill_round(pop, 7.0f, p.surface);
    ui_.stroke_round(pop, 7.0f, p.border_subtle, 1.0f);
    for (int i = 0; i < count; ++i) {
        float iy = pop.t + 4.0f + (float)i * item_h;
        RectF ir = mkrect(pop.l + 4.0f, iy, pop.r - 4.0f, iy + item_h);
        bool hot = enabled[i] && ui_.is_hot(ACT_MENU_ITEM, (unsigned long long)i);
        if (hot) ui_.fill_round(ir, 4.0f, p.hover);
        ui_.text(mkrect(ir.l + 10.0f, ir.t, ir.r - 8.0f, ir.b), labels[i], 13.0f, enabled[i] ? p.text : p.disabled,
                 false, 0, true, true);
        if (enabled[i]) ui_.add_region(ir, ACT_MENU_ITEM, (unsigned long long)i);
    }
}

void App::draw_dialog_mask(float w, float h)
{
    ui_.scrim(mkrect(0.0f, 0.0f, w, h), ACT_MASK, 0);
}

void App::draw_dialog_frame(RectF r)
{
    const Palette &p = *ui_.pal;
    ui_.fill_round(mkrect(r.l, r.t + 8.0f, r.r, r.b + 8.0f), 10.0f, p.shadow);
    ui_.fill_round(r, 8.0f, p.surface);
    ui_.stroke_round(r, 8.0f, p.border_subtle, 1.0f);
}

void App::draw_options_dialog(float w, float h)
{
    const Palette &p = *ui_.pal;
    float dw = 620.0f;
    float dh = std::min(h - 32.0f, 720.0f);
    if (dh < 420.0f) dh = std::max(300.0f, h - 16.0f);
    float dl = (w - dw) / 2.0f, dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    float pad = 20.0f;
    float l = dlg.l + pad, r = dlg.r - pad;
    float y = dlg.t + 18.0f;
    ui_.text(mkrect(l, y, r, y + 24.0f), L"本地转换设置", 16.0f, p.text, true, 0, false, true);
    y += 24.0f;
    ui_.text(mkrect(l, y, r, y + 18.0f), L"配置输出目录、音乐标签、封面与文件命名规则", 12.5f, p.muted, false, 0, true,
             true);
    y += 26.0f;

    float footer_h = 34.0f;
    float btn_y = dlg.b - 18.0f - footer_h;
    float error_y = btn_y - 20.0f;
    float body_t = y;
    float body_b = error_y - 4.0f;
    float body_h = body_b - body_t;
    if (body_h < 60.0f) body_h = 60.0f;

    float sw = ui_.button_width(L"保存设置", ICON_NONE, 13.0f);
    RectF save_r = mkrect(r - sw, btn_y, r, btn_y + footer_h);
    ui_.button(save_r, L"保存设置", ICON_NONE, BTN_PRIMARY, true, false, ACT_OPT_SAVE);
    float cw = ui_.button_width(L"取消", ICON_NONE, 13.0f);
    RectF cancel_r = mkrect(save_r.l - 8.0f - cw, btn_y, save_r.l - 8.0f, btn_y + footer_h);
    ui_.button(cancel_r, L"取消", ICON_NONE, BTN_SECONDARY, true, false, ACT_OPT_CANCEL);
    if (!draft_error_.empty()) {
        ui_.text(mkrect(l, error_y, r, error_y + 18.0f), draft_error_, 12.5f, p.danger, false, 0, true, true);
    }

    float max_scroll = std::max(0.0f, opt_content_h_ - body_h);
    if (opt_scroll_ > max_scroll) opt_scroll_ = max_scroll;
    if (opt_scroll_ < 0.0f) opt_scroll_ = 0.0f;
    float y0 = body_t - opt_scroll_;
    float cur = y0;

    ui_.push_clip(mkrect(dlg.l + 1.0f, body_t, dlg.r - 1.0f, body_b));

    auto row_label = [&](float yy, const wchar_t *label) {
        ui_.text(mkrect(l, yy, l + 88.0f, yy + 30.0f), label, 13.0f, p.muted, false, 0, true, true);
    };
    auto section = [&](const wchar_t *title) {
        ui_.text(mkrect(l, cur, r, cur + 20.0f), title, 13.0f, p.text, true, 0, false, true);
        cur += 22.0f;
    };
    auto sep = [&]() {
        ui_.line(l, cur + 6.0f, r, cur + 6.0f, p.border_subtle, 1.0f);
        cur += 14.0f;
    };

    /* 保存目录 */
    {
        float yy = cur;
        row_label(yy, L"保存目录");
        float bw = ui_.button_width(L"更改", ICON_FOLDER, 13.0f);
        RectF br = mkrect(r - bw, yy + 1.0f, r, yy + 29.0f);
        ui_.button(br, L"更改", ICON_FOLDER, BTN_SECONDARY, true, false, ACT_OPT_DIR_CHANGE);
        float tw = br.l - 8.0f - (l + 92.0f);
        std::wstring t = ui_.elide_middle(draft_dir_, 13.0f, false, std::max(40.0f, tw));
        ui_.text(mkrect(l + 92.0f, yy, br.l - 8.0f, yy + 30.0f), t, 13.0f, p.text, false, 0, false, true);
        cur += 36.0f;
    }
    /* 封面保存目录 */
    {
        float yy = cur;
        row_label(yy, L"封面保存目录");
        if (draft_cover_dir_.empty()) {
            float bw = ui_.button_width(L"选择目录", ICON_FOLDER, 13.0f);
            RectF br = mkrect(r - bw, yy + 1.0f, r, yy + 29.0f);
            ui_.button(br, L"选择目录", ICON_FOLDER, BTN_SECONDARY, true, false, ACT_OPT_COVER_CHOOSE);
            ui_.text(mkrect(l + 92.0f, yy, br.l - 8.0f, yy + 30.0f), L"未设置（导出封面时每次询问）", 13.0f,
                     p.muted, false, 0, true, true);
        } else {
            float bw2 = ui_.button_width(L"清除", ICON_NONE, 13.0f);
            RectF br2 = mkrect(r - bw2, yy + 1.0f, r, yy + 29.0f);
            ui_.button(br2, L"清除", ICON_NONE, BTN_GHOST, true, false, ACT_OPT_COVER_CLEAR);
            float bw = ui_.button_width(L"更改", ICON_FOLDER, 13.0f);
            RectF br = mkrect(br2.l - 6.0f - bw, yy + 1.0f, br2.l - 6.0f, yy + 29.0f);
            ui_.button(br, L"更改", ICON_FOLDER, BTN_SECONDARY, true, false, ACT_OPT_COVER_CHANGE);
            float tw = br.l - 8.0f - (l + 92.0f);
            std::wstring t = ui_.elide_middle(draft_cover_dir_, 13.0f, false, std::max(20.0f, tw));
            ui_.text(mkrect(l + 92.0f, yy, br.l - 8.0f, yy + 30.0f), t, 13.0f, p.text, false, 0, false, true);
        }
        cur += 36.0f;
    }
    /* 目录结构 */
    {
        float yy = cur;
        row_label(yy, L"目录结构");
        draw_combo(mkrect(l + 92.0f, yy, l + 92.0f + 220.0f, yy + 30.0f), COMBO_LAYOUT);
        cur += 36.0f;
    }
    /* 命名格式 */
    {
        float yy = cur;
        row_label(yy, L"命名格式");
        draw_combo(mkrect(l + 92.0f, yy, l + 92.0f + 220.0f, yy + 30.0f), COMBO_NAME);
        cur += 36.0f;
    }
    /* 命名模板 */
    {
        float yy = cur;
        row_label(yy, L"命名模板");
        bool enabled = draft_.layout == 4;
        bool focused = enabled && focus_field_ == 2;
        RectF ir = mkrect(l + 92.0f, yy, l + 92.0f + 340.0f, yy + 30.0f);
        ui_.fill_round(ir, 6.0f, enabled ? p.surface_soft : p.elevated);
        ui_.stroke_round(ir, 6.0f, focused ? p.primary : p.border_subtle, focused ? 1.3f : 1.0f);
        if (draft_.templ.empty()) {
            ui_.text(mkrect(ir.l + 10.0f, ir.t, ir.r - 8.0f, ir.b), L"{artist}/{album}/{track} - {title}", 13.0f,
                     p.disabled, false, 0, true, true);
        } else {
            float maxw = ir.w() - 18.0f;
            std::wstring shown = draft_.templ;
            if (ui_.text_width(shown, 13.0f, false) > maxw) {
                size_t cut = 0;
                while (cut < shown.size() && ui_.text_width(shown.substr(cut), 13.0f, false) > maxw) cut++;
                shown = shown.substr(cut);
            }
            ui_.text(mkrect(ir.l + 10.0f, ir.t, ir.r - 8.0f, ir.b), shown, 13.0f, enabled ? p.text : p.disabled, false,
                     0, false, true);
        }
        if (focused && caret_on_) {
            float tw = ui_.text_width(draft_.templ, 13.0f, false);
            float cx = ir.l + 10.0f + tw;
            if (cx > ir.r - 8.0f) cx = ir.r - 8.0f;
            ui_.line(cx, ir.t + 7.0f, cx, ir.b - 7.0f, p.text, 1.2f);
        }
        if (enabled) ui_.add_region(ir, ACT_OPT_TEMPLATE, 0);
        cur += 36.0f;
    }
    /* 预览 */
    {
        float yy = cur;
        ui_.text(mkrect(l, yy, r, yy + 16.0f), L"预览", 12.0f, p.muted, false, 0, false, true);
        yy += 17.0f;
        std::wstring preview = preview_output_path(draft_, draft_dir_.empty() ? output_dir_ : draft_dir_);
        preview = ui_.elide_middle(preview, 12.0f, false, r - l);
        ui_.text(mkrect(l, yy, r, yy + 18.0f), preview, 12.0f, p.text, false, 0, false, true);
        cur += 40.0f;
    }

    sep();
    section(L"标签与封面");
    {
        auto chk = [&](float cx, float cy, const wchar_t *label, bool value, bool enabled, unsigned long long bit) {
            ui_.checkbox(mkrect(cx, cy, cx + 18.0f, cy + 18.0f), label, value, enabled, ACT_OPT_CHECK, bit);
        };
        chk(l, cur, L"写入音乐标签", draft_.tags, true, OPT_BIT_TAGS);
        chk(l + 150.0f, cur, L"写入音乐封面", draft_.cover, true, OPT_BIT_COVER);
        chk(l + 310.0f, cur, L"覆盖已有标签", draft_.replace_existing, true, OPT_BIT_REPLACE);
        cur += 28.0f;
        chk(l, cur, L"导出独立封面", draft_.export_cover, true, OPT_BIT_EXPORT_COVER);
        chk(l + 150.0f, cur, L"生成 M3U8 播放列表", draft_.playlist, true, OPT_BIT_PLAYLIST);
        cur += 28.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录）",
                 12.0f, p.muted, false, 0, true, true);
        cur += 24.0f;
    }

    sep();
    section(L"歌词");
    {
        auto chk = [&](float cx, float cy, const wchar_t *label, bool value, bool enabled, unsigned long long bit) {
            ui_.checkbox(mkrect(cx, cy, cx + 18.0f, cy + 18.0f), label, value, enabled, ACT_OPT_CHECK, bit);
        };
        bool lyrics_enabled = draft_.save_lyrics || draft_.embed_lyrics;
        chk(l, cur, L"保存 .lrc 歌词", draft_.save_lyrics, true, OPT_BIT_SAVE_LYRICS);
        chk(l + 150.0f, cur, L"内嵌歌词", draft_.embed_lyrics, true, OPT_BIT_EMBED_LYRICS);
        cur += 28.0f;
        chk(l, cur, L"翻译歌词", draft_.translation, lyrics_enabled, OPT_BIT_TRANSLATION);
        chk(l + 150.0f, cur, L"音译歌词", draft_.romanization, lyrics_enabled, OPT_BIT_ROMANIZATION);
        cur += 28.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"优先读取同名 .lrc；本地没有时联网查询网易云歌词（免登录）", 12.0f,
                 p.muted, false, 0, true, true);
        cur += 24.0f;
    }

    sep();
    section(L"冲突与原文件");
    {
        float yy = cur;
        ui_.text(mkrect(l, yy, l + 88.0f, yy + 30.0f), L"同名文件", 13.0f, p.muted, false, 0, true, true);
        draw_combo(mkrect(l + 92.0f, yy, l + 92.0f + 160.0f, yy + 30.0f), COMBO_CONFLICT);
        float lx = l + 92.0f + 160.0f + 16.0f;
        ui_.text(mkrect(lx, yy, lx + 60.0f, yy + 30.0f), L"原文件", 13.0f, p.muted, false, 0, true, true);
        draw_combo(mkrect(lx + 60.0f, yy, lx + 60.0f + 190.0f, yy + 30.0f), COMBO_CLEANUP);
        cur += 36.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"转换成功并确认输出文件后才处理原 .ncm", 12.0f, p.muted, false, 0,
                 true, true);
        cur += 22.0f;
    }

    ui_.pop_clip();
    opt_content_h_ = cur - y0;
    opt_view_h_ = body_h;

    if (opt_content_h_ > body_h + 0.5f) {
        float track_x = dlg.r - 8.0f;
        float thumb_h = std::max(28.0f, body_h * body_h / opt_content_h_);
        float thumb_y = body_t + (body_h - thumb_h) * (opt_scroll_ / std::max(1.0f, opt_content_h_ - body_h));
        ui_.fill_round(mkrect(track_x, body_t + 2.0f, track_x + 4.0f, body_b - 2.0f), 2.0f, p.border_subtle);
        ui_.fill_round(mkrect(track_x, thumb_y, track_x + 4.0f, thumb_y + thumb_h), 2.0f, p.border);
    }
}

void App::draw_settings_dialog(float w, float h)
{
    const Palette &p = *ui_.pal;
    float dw = 380.0f;
    bool has_err = !settings_error_.empty();
    float dh = 18.0f + 24.0f + 14.0f + 30.0f + 14.0f + 24.0f + 2.0f + 18.0f + (has_err ? 22.0f : 0.0f) + 16.0f +
               34.0f + 16.0f;
    float dl = (w - dw) / 2.0f, dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    float l = dlg.l + 22.0f, r = dlg.r - 22.0f;
    float y = dlg.t + 18.0f;
    ui_.text(mkrect(l, y, r, y + 24.0f), L"设置", 16.0f, p.text, true, 0, false, true);
    y += 24.0f + 14.0f;
    ui_.text(mkrect(l, y, l + 80.0f, y + 30.0f), L"程序主题", 13.0f, p.muted, false, 0, true, true);
    draw_combo(mkrect(l + 88.0f, y, l + 88.0f + 180.0f, y + 30.0f), COMBO_THEME);
    y += 30.0f + 14.0f;
    ui_.checkbox(mkrect(l, y + 2.0f, l + 18.0f, y + 20.0f), L"添加至右键菜单", reg_checked_, true,
                 ACT_SET_CONTEXT_MENU, 0);
    y += 24.0f + 2.0f;
    ui_.text(mkrect(l, y, r, y + 18.0f), L"右键 .ncm 文件时显示，自动添加到待转换列表", 12.0f, p.muted, false, 0,
             true, true);
    y += 18.0f + 4.0f;
    if (has_err) {
        ui_.text(mkrect(l, y, r, y + 18.0f), settings_error_, 12.0f, p.danger, false, 0, true, true);
        y += 22.0f;
    }
    float bw = ui_.button_width(L"关闭", ICON_NONE, 13.0f);
    ui_.button(mkrect(r - bw, dlg.b - 16.0f - 34.0f, r, dlg.b - 16.0f), L"关闭", ICON_NONE, BTN_PRIMARY, true,
               false, ACT_SET_CLOSE);
}

std::wstring App::update_status_text(uint32_t &color) const
{
    const Palette &p = palette_for(dark_);
    switch (update_state_) {
    case UPD_CHECKING:
        color = p.muted;
        return L"正在连接 GitHub 检查最新版本…";
    case UPD_UPTODATE:
        color = p.text;
        return L"当前已是最新版本（v" + to_wide(NCM_OUI_VERSION) + L"）";
    case UPD_AVAILABLE:
        color = p.success;
        return L"发现新版本 " + update_tag_;
    case UPD_FAILED:
        color = p.warning;
        return update_error_.empty() ? L"检查更新失败" : update_error_;
    default:
        color = p.muted;
        return L"点击“检查更新”获取最新版本信息";
    }
}

void App::draw_about_dialog(float w, float h)
{
    const Palette &p = *ui_.pal;
    float dw = 470.0f;
    float dh = 18.0f + 48.0f + 14.0f + 140.0f + 14.0f + 34.0f + 16.0f;
    float dl = (w - dw) / 2.0f, dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    float l = dlg.l + 22.0f, r = dlg.r - 22.0f;
    float y = dlg.t + 18.0f;
    ui_.app_mark(l, y, 48.0f);
    float tx = l + 48.0f + 14.0f;
    ui_.text(mkrect(tx, y, tx + 130.0f, y + 26.0f), L"NCM OUI", 18.0f, p.text, true, 0, false, true);
    {
        std::wstring ver = std::wstring(L"v") + to_wide(NCM_OUI_VERSION);
        float vw = ui_.pill_width(ver, 12.0f);
        float px = tx + ui_.text_width(L"NCM OUI", 18.0f, true) + 8.0f;
        ui_.pill(mkrect(px, y + 3.0f, px + vw, y + 23.0f), ver, p.primary_hover, p.selection, 12.0f);
    }
    ui_.text(mkrect(tx, y + 28.0f, r, y + 46.0f), L"网易云音乐本地 NCM 转换工具", 12.5f, p.muted, false, 0, true,
             true);
    y += 48.0f + 14.0f;

    RectF card = mkrect(l, y, r, y + 140.0f);
    ui_.fill_round(card, 8.0f, p.surface_soft);
    ui_.stroke_round(card, 8.0f, p.border_subtle, 1.0f);
    float ix = card.l + 16.0f, ir = card.r - 16.0f;
    float iy = card.t + 12.0f;
    float key_w = ui_.text_width(L"开源许可", 13.0f, false) + 14.0f;
    auto info_row = [&](const wchar_t *key, const std::wstring &value, uint32_t color) {
        ui_.text(mkrect(ix, iy, ix + key_w, iy + 24.0f), key, 13.0f, p.muted, false, 0, false, true);
        std::wstring v = ui_.elide_end(value, 13.5f, false, std::max(40.0f, ir - (ix + key_w)));
        ui_.text(mkrect(ix + key_w, iy, ir, iy + 24.0f), v, 13.5f, color, false, 0, false, true);
        iy += 30.0f;
    };
    info_row(L"开源许可", L"MIT License · Zerin Team", p.text);
#ifdef _M_X64
    const wchar_t *arch = L"x64";
#else
    const wchar_t *arch = L"x86";
#endif
    info_row(L"运行环境", std::wstring(L"C11 / C++17 · Win32 + Direct2D (") + arch + L")", p.text);
    info_row(L"数据目录", config_root_, p.text);
    uint32_t scolor = p.muted;
    std::wstring svalue = update_status_text(scolor);
    info_row(L"版本状态", svalue, scolor);

    float bh = 34.0f, by = dlg.b - 16.0f - bh;
    float cw = ui_.button_width(L"关闭", ICON_NONE, 13.0f);
    RectF cr = mkrect(r - cw, by, r, by + bh);
    ui_.button(cr, L"关闭", ICON_NONE, BTN_PRIMARY, true, false, ACT_ABOUT_CLOSE);
    float rx = cr.l - 8.0f;

    const wchar_t *ulabel = L"检查更新";
    int ukind = BTN_SECONDARY;
    int uaction = ACT_ABOUT_CHECK_UPDATE;
    int uicon = ICON_REFRESH;
    bool uenabled = true;
    if (update_state_ == UPD_CHECKING) {
        uenabled = false;
    } else if (update_state_ == UPD_UPTODATE) {
        ulabel = L"重新检查";
    } else if (update_state_ == UPD_AVAILABLE) {
        ulabel = L"前往下载";
        ukind = BTN_PRIMARY;
        uicon = ICON_EXTERNAL;
        uaction = ACT_ABOUT_DOWNLOAD;
    }
    float uw = ui_.button_width(ulabel, uicon, 13.0f);
    RectF ur = mkrect(rx - uw, by, rx, by + bh);
    ui_.button(ur, ulabel, uicon, ukind, uenabled, false, uaction);
    rx = ur.l - 8.0f;

    float bx = l;
    float bw1 = ui_.button_width(L"配置目录", ICON_FOLDER, 13.0f);
    ui_.button(mkrect(bx, by, bx + bw1, by + bh), L"配置目录", ICON_FOLDER, BTN_SECONDARY, true, false,
               ACT_ABOUT_CONFIG_DIR);
    bx += bw1 + 8.0f;
    float bw2 = ui_.button_width(L"GitHub 主页", ICON_EXTERNAL, 13.0f);
    ui_.button(mkrect(bx, by, bx + bw2, by + bh), L"GitHub 主页", ICON_EXTERNAL, BTN_SECONDARY, true, false,
               ACT_ABOUT_REPO);
    (void)rx;
}
