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

std::wstring elide_path_chars(const std::wstring &s, size_t limit)
{
    const size_t count = s.size();
    if (count <= limit) return s;
    size_t end = limit / 3;
    if (end < 8) end = 8;
    if (limit <= end + 1) return s.substr(0, limit);
    return s.substr(0, limit - end - 1) + L"…" + s.substr(count - end);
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
    ui_.key_focus_action = key_focus_action_;
    ui_.key_focus_param = key_focus_param_;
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
    if (menu_kind_ != 0) {
        ui_.clear_tooltips();
        draw_menu();
    }
    if (dialog_ != 0) {
        ui_.clear_tooltips();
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
    ui_.draw_tooltip(w, h);
}

void App::draw_header(float w)
{
    const Palette &p = *ui_.pal;
    float hh = 52.0f;
    ui_.fill_rect(mkrect(0.0f, 0.0f, w, hh), p.chrome);
    ui_.line(0.0f, hh - 0.5f, w, hh - 0.5f, p.border_subtle, 1.0f);
    ui_.app_mark(20.0f, 12.0f, 28.0f);
    ui_.text(mkrect(58.0f, 10.0f, 200.0f, 42.0f), L"NCM OUI", 15.0f, p.text, true, 0, false, true);

    /* 顶部标签：在窗口水平中线居中，仅「本地转换」 */
    {
        const float tw = ui_.text_width(L"本地转换", 13.5f, true);
        const float tab_w = tw + 32.0f;
        const float start = std::max(20.0f, (w - tab_w) * 0.5f);
        RectF tab = mkrect(start, 8.0f, start + tab_w, 44.0f);
        const bool active = true;
        const bool hot = ui_.is_hot(ACT_TAB_CONVERT, 0);
        if (hot && !active) {
            ui_.fill_round(mkrect(tab.l, tab.t + 4.0f, tab.r, tab.b - 4.0f), 4.0f, p.hover);
        }
        const uint32_t color = active || hot ? p.text : p.muted;
        ui_.text(mkrect(tab.l, tab.t - 1.0f, tab.r, tab.b - 1.0f), L"本地转换", 13.5f, color, active, 1, false, true);
        if (active) {
            const float uw = std::max(tab_w - 24.0f, 18.0f);
            ui_.fill_round(mkrect(tab.cx() - uw * 0.5f, tab.b - 4.0f, tab.cx() + uw * 0.5f, tab.b - 1.0f), 1.5f,
                           p.primary);
        }
        if (key_focus_action_ == ACT_TAB_CONVERT && key_focus_param_ == 0)
            ui_.stroke_round(tab.inset(2.0f, 2.0f), 4.0f, p.primary, 1.5f);
        ui_.add_region(tab, ACT_TAB_CONVERT, 0);
    }

    /* 右侧图标按钮：信息在右、设置在左 */
    auto icon_button = [&](RectF r, int icon, const wchar_t *tip, int action) {
        const bool hot = ui_.is_hot(action, 0);
        if (hot) ui_.fill_round(r, 4.0f, p.hover);
        ui_.icon(icon, r.cx(), r.cy(), 16.0f, hot ? p.text : p.muted);
        if (key_focus_action_ == action && key_focus_param_ == 0)
            ui_.stroke_round(r, 4.0f, p.primary, 1.5f);
        ui_.add_region(r, action, 0, 1);
        ui_.tooltip(r, tip);
    };
    float ix = w - 20.0f - 32.0f;
    icon_button(mkrect(ix, 10.0f, ix + 32.0f, 42.0f), ICON_INFO, L"关于 NCM OUI", ACT_TOP_ABOUT);
    ix -= 32.0f + 8.0f;
    icon_button(mkrect(ix, 10.0f, ix + 32.0f, 42.0f), ICON_SETTINGS, L"设置", ACT_TOP_SETTINGS);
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
        draw_empty_state(mkrect(card_l, toolbar_b, card_r, card_b));
    } else {
        draw_table(mkrect(card_l, card_t, card_r, card_b), toolbar_b);
    }
}

void App::draw_toolbar(RectF card)
{
    bool bsy = busy();
    bool has_rows = !entries_.empty();
    float y = card.t + 12.0f, bh = 32.0f;
    float x = card.l + 14.0f;
    auto place_left = [&](const wchar_t *label, int icon, bool enabled, int action) {
        float bw = ui_.button_width(label, icon);
        RectF r = mkrect(x, y, x + bw, y + bh);
        ui_.button(r, label, icon, BTN_SECONDARY, enabled, false, action);
        if (action == ACT_NETEASE) ui_.tooltip(r, L"自动探测并扫描网易云音乐本地下载目录");
        x += bw + 8.0f;
    };
    place_left(L"添加文件", ICON_FILE_PLUS, !bsy, ACT_ADD_FILES);
    place_left(L"添加文件夹", ICON_FOLDER_PLUS, !bsy, ACT_ADD_FOLDER);
    place_left(L"网易云目录", ICON_MUSIC_FOLDER, !bsy, ACT_NETEASE);
    {
        float bw = ui_.button_width(L"批量选择", ICON_CHEVRON_DOWN);
        select_anchor_ = mkrect(x, y, x + bw, y + bh);
        ui_.button(select_anchor_, L"批量选择", ICON_CHEVRON_DOWN, BTN_SECONDARY, !bsy && has_rows, false,
                   ACT_SELECT_MENU);
        x += bw + 8.0f;
    }

    float rx = card.r - 14.0f;
    auto place_right = [&](const wchar_t *label, int icon, int kind, bool enabled, int action) {
        float bw = ui_.button_width(label, icon, kind);
        RectF r = mkrect(rx - bw, y, rx, y + bh);
        ui_.button(r, label, icon, kind, enabled, false, action);
        rx = r.l - 8.0f;
    };
    place_right(L"清空列表", ICON_NONE, BTN_GHOST, !bsy && has_rows, ACT_CLEAR);
    place_right(L"移除所选", ICON_TRASH, BTN_GHOST, !bsy && any_selected(), ACT_REMOVE_SELECTED);
    place_right(L"导出封面", ICON_IMAGE, BTN_GHOST, !bsy && !selected_convertible().empty(), ACT_EXPORT_COVER);

    if (has_rows) {
        const float fw = 170.0f;
        /* 对齐 Rust：导出封面按钮与筛选框之间 add_space(2)，总间距 = item_spacing(8) + 2 */
        RectF fr = mkrect(rx - 2.0f - fw, y, rx - 2.0f, y + bh);
        const bool ffocus = focus_field_ == 1;
        int sel_lo = -1, sel_hi = -1;
        if (ffocus && has_selection()) {
            sel_lo = (int)selection_lo();
            sel_hi = (int)selection_hi();
        }
        const std::wstring *pre = (ffocus && !preedit_.empty()) ? &preedit_ : nullptr;
        ui_.search_box(fr, filter_text_, L"筛选文件…", ffocus, caret_on_, ACT_FILTER, 0, ACT_FILTER_CLEAR,
                       ffocus ? (int)caret_pos_ : -1, ffocus ? &field_scroll_ : nullptr, sel_lo, sel_hi, 0, pre,
                       ffocus ? (int)preedit_caret_ : 0);
    }
}

void App::draw_empty_state(RectF area)
{
    const Palette &p = *ui_.pal;
    RectF outer = area.inset(28.0f, 28.0f);
    float box_w = std::min(outer.w(), 820.0f);
    float box_h = 320.0f;
    if (box_h > outer.h()) box_h = std::max(180.0f, outer.h());
    if (box_h < 180.0f || box_w < 300.0f) return;
    RectF box = mkrect(outer.cx() - box_w / 2.0f, outer.cy() - box_h / 2.0f, outer.cx() + box_w / 2.0f,
                       outer.cy() + box_h / 2.0f);
    ui_.fill_round(box, 8.0f, p.surface_soft);
    ui_.stroke_dashed_round(box, 8.0f, drag_hover_ ? p.primary : p.border);

    RectF inner = box.inset(56.0f, 34.0f);
    float y = inner.t + 14.0f;
    ui_.icon(ICON_DROPZONE, inner.cx(), y + 26.0f, 52.0f, p.primary);
    y += 52.0f + 16.0f;
    ui_.text(mkrect(inner.l, y, inner.r, y + 22.0f), L"拖入 .ncm 文件或文件夹到这里", 16.0f, p.text, true, 1, true,
             true);
    y += 22.0f + 6.0f;
    ui_.text(mkrect(inner.l, y, inner.r, y + 18.0f),
             L"支持自动递归扫描子目录，识别 MP3 / FLAC 容器并写入音乐标签与封面", 13.0f, p.muted, false, 1, true,
             true);
    y += 18.0f + 20.0f;

    const wchar_t *labels[3] = {L"添加 NCM 文件", L"添加文件夹", L"扫描网易云目录"};
    int icons[3] = {ICON_FILE_PLUS, ICON_FOLDER_PLUS, ICON_MUSIC_FOLDER};
    int kinds[3] = {BTN_PRIMARY, BTN_SECONDARY, BTN_SECONDARY};
    int actions[3] = {ACT_EMPTY_FILES, ACT_EMPTY_FOLDER, ACT_EMPTY_NETEASE};
    float widths[3];
    for (int i = 0; i < 3; ++i) widths[i] = ui_.button_width(labels[i], icons[i], kinds[i]);
    float bx = inner.l + std::max(0.0f, (inner.w() - 450.0f) * 0.5f);
    for (int i = 0; i < 3; ++i) {
        ui_.button(mkrect(bx, y, bx + widths[i], y + 32.0f), labels[i], icons[i], kinds[i], !busy(), false,
                   actions[i]);
        bx += widths[i] + 8.0f;
    }
    y += 32.0f + 10.0f;
    float ow = ui_.button_width(L"转换设置", ICON_SETTINGS, BTN_GHOST);
    float ox = inner.l + std::max(0.0f, (inner.w() - 96.0f) * 0.5f);
    ui_.button(mkrect(ox, y, ox + ow, y + 32.0f), L"转换设置", ICON_SETTINGS, BTN_GHOST, !busy(), false,
               ACT_EMPTY_OPTIONS);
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
    float file_w = std::max(160.0f, card.w() - 46.0f - fixed);
    float cb_x = card.l;
    float file_x = cb_x + 44.0f;
    float profile_x = file_x + file_w;
    float audio_x = profile_x + profile_w;
    float cover_x = audio_x + 72.0f;
    float size_x = cover_x + 72.0f;
    float status_x = size_x + 88.0f;

    /* 表头：仅 surface_soft 底色，无额外下边框（与 Rust 表头列填充一致） */
    ui_.fill_rect(mkrect(card.l + 1.0f, head_t, card.r - 1.0f, head_b), p.surface_soft);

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
            ui_.text(mkrect(gx, head_t, gx + 14.0f, head_b), sort_asc_ ? L"▲" : L"▼", 9.0f, p.muted, false, 0, false,
                     true);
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
    table_list_rect_ = mkrect(card.l + 1.0f, list_t, card.r - 1.0f, list_b);
    table_max_scroll_ = max_scroll;

    ui_.push_clip(table_list_rect_);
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
        RectF file_rect = mkrect(file_x + 12.0f, ry, file_x + file_w - 8.0f, ry + row_h);
        ui_.text(file_rect, e.file_name, 13.0f, p.text, false, 0, true, true);
        {
            std::wstring tip = e.source;
            std::wstring msgw = to_wide(e.message);
            if (!msgw.empty()) tip += L"：" + msgw;
            ui_.tooltip(file_rect, tip);
        }

        ui_.pill_at(profile_text(e.profile), profile_x + 10.0f, cy, p.muted, p.elevated, 11.5f);

        std::wstring af = upper_ascii(to_wide(e.audio_format));
        if (af == L"FLAC")
            ui_.pill_at(af, audio_x + 10.0f, cy, p.primary_hover, p.selection, 11.5f);
        else
            ui_.pill_at(af, audio_x + 10.0f, cy, p.muted, p.elevated, 11.5f);

        std::wstring cf = upper_ascii(to_wide(e.cover_format));
        if (cf.empty() || cf == L"NONE") cf = L"—";
        ui_.pill_at(cf, cover_x + 10.0f, cy, p.muted, p.elevated, 11.5f);

        ui_.text(mkrect(size_x + 12.0f, ry, size_x + 88.0f - 4.0f, ry + row_h), format_bytes(e.source_size), 13.0f,
                 p.text, false, 0, true, true);

        float scx = status_x + 10.0f;
        if (e.state == ST_CONVERTING) {
            std::wstring label = L"转换中 " + std::to_wstring(e.progress) + L"%";
            float w = ui_.pill_width(label, 11.5f);
            ui_.pill(mkrect(scx, ry + 8.0f, scx + w, ry + 28.0f), label, p.primary_hover, p.selection, 11.5f);
            ui_.progress_bar(mkrect(scx, ry + 32.0f, scx + 110.0f, ry + 36.0f), e.progress, p.elevated, p.primary);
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
            ui_.pill_at(state_text(e.state), scx, cy, fg, bg, 11.5f);
        }
    }
    ui_.pop_clip();

    if (max_scroll > 0.5f) {
        float track_x = card.r - 4.0f - 8.0f;
        float thumb_h = std::max(28.0f, view_h * view_h / content_h);
        float thumb_y = list_t + (view_h - thumb_h) * (table_scroll_ / max_scroll);
        table_track_ = mkrect(track_x, list_t + 2.0f, track_x + 8.0f, list_b - 2.0f);
        table_thumb_ = mkrect(track_x, thumb_y, track_x + 8.0f, thumb_y + thumb_h);
        ui_.fill_round(table_track_, 4.0f, p.surface_soft);
        const bool hot = ui_.is_hot(ACT_SCROLL_TABLE, 0);
        ui_.fill_round(table_thumb_, 4.0f, hot || scroll_drag_ == 1 ? p.muted : p.border);
        ui_.add_region(table_track_, ACT_SCROLL_TABLE, 0, 0);
    } else {
        table_track_ = RectF{};
        table_thumb_ = RectF{};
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
    const bool converting = converting_;
    const float cy = h - 27.0f;
    const float inner_l = 20.0f, inner_r = w - 20.0f, inner_w = inner_r - inner_l;

    /* 左区：固定占总宽 52%，保证「更改目录」位置不随转换状态或路径长度变化 */
    const float zone_w = inner_w * 0.52f;
    float lx = inner_l;
    {
        const wchar_t *lab = L"保存到";
        float tw = ui_.text_width(lab, 13.0f, false);
        ui_.text(mkrect(lx, cy - 10.0f, lx + tw, cy + 10.0f), lab, 13.0f, p.muted, false, 0, false, true);
        lx += tw + 8.0f + 2.0f;
    }
    {
        std::wstring path_text = elide_path_chars(output_dir_, 28);
        float tw = ui_.text_width(path_text, 13.0f, false);
        RectF pr = mkrect(lx, cy - 10.0f, lx + tw, cy + 10.0f);
        ui_.text(pr, path_text, 13.0f, p.text, false, 0, false, true);
        ui_.tooltip(pr, output_dir_);
        lx += tw + 8.0f + 6.0f;
    }
    {
        float bw = ui_.button_width(L"更改目录", ICON_FOLDER, BTN_SECONDARY);
        ui_.button(mkrect(lx, cy - 16.0f, lx + bw, cy + 16.0f), L"更改目录", ICON_FOLDER, BTN_SECONDARY, !busy(), false,
                   ACT_CHANGE_DIR);
        lx += bw + 8.0f;
    }
    if (!converting) {
        float bw = ui_.button_width(L"打开目录", ICON_EXTERNAL, BTN_GHOST);
        ui_.button(mkrect(lx, cy - 16.0f, lx + bw, cy + 16.0f), L"打开目录", ICON_EXTERNAL, BTN_GHOST, true, false,
                   ACT_OPEN_DIR);
        lx += bw + 8.0f;
    }
    if (!converting && total > 0) {
        const float slot_x = std::max(inner_l + zone_w + 8.0f, lx);
        float bw2 = ui_.button_width(L"转换设置", ICON_SETTINGS, BTN_SECONDARY);
        ui_.button(mkrect(slot_x, cy - 16.0f, slot_x + bw2, cy + 16.0f), L"转换设置", ICON_SETTINGS, BTN_SECONDARY,
                   !busy(), false, ACT_OPTIONS);
    }

    /* 右侧：从右向左依次为 开始转换 / （转换中：取消 + 进度条 + 摘要）/ 摘要 */
    float rx = inner_r;
    std::wstring start_label =
        selected > 0 ? (L"开始转换 (" + std::to_wstring(selected) + L")") : std::wstring(L"开始转换");
    float sw = ui_.button_width(start_label, ICON_NONE, BTN_PRIMARY);
    RectF sr = mkrect(rx - sw, cy - 17.0f, rx, cy + 17.0f);
    ui_.button(sr, start_label, ICON_NONE, BTN_PRIMARY, !busy() && selected > 0, false, ACT_START);
    rx = sr.l - 8.0f;

    if (converting) {
        float cw = ui_.button_width(L"取消", ICON_NONE, BTN_SECONDARY);
        RectF cr = mkrect(rx - cw, cy - 17.0f, rx, cy + 17.0f);
        ui_.button(cr, L"取消", ICON_NONE, BTN_SECONDARY, true, false, ACT_CANCEL);
        rx = cr.l - 8.0f - 4.0f;
        /* 整体进度（按音频大小加权） */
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
        RectF pr = mkrect(rx - 100.0f, cy - 2.0f, rx, cy + 2.0f);
        ui_.progress_bar(pr, percent, p.elevated, p.primary);
        rx = pr.l - 8.0f - 4.0f;
        const int completed = success + failed;
        std::wstring summary =
            L"已完成 " + std::to_wstring(completed) + L"/" + std::to_wstring(total) + L" 个文件";
        float tw = ui_.text_width(summary, 13.0f, false);
        ui_.text(mkrect(rx - tw, cy - 10.0f, rx, cy + 10.0f), summary, 13.0f, p.muted, false, 2, false, true);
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
        float tw = ui_.text_width(summary, 13.0f, false);
        ui_.text(mkrect(rx - tw, cy - 10.0f, rx, cy + 10.0f), summary, 13.0f, p.muted, false, 2, false, true);
    }
}

void App::draw_toast(float w)
{
    const Palette &p = *ui_.pal;
    if (!toast_active_) return;
    const int level = toast_cur_.level;
    const wchar_t *prefix = level == 1 ? L"WARN" : (level == 2 ? L"ERROR" : L"");
    const uint32_t pcolor = level == 1 ? p.warning : (level == 2 ? p.danger : p.text);
    const float pw = prefix[0] ? ui_.text_width(prefix, 12.5f, true) + 10.0f : 0.0f;
    const float max_text = std::min(440.0f, w - 80.0f) - pw - 32.0f;
    std::wstring body = ui_.elide_end(toast_cur_.text, 13.0f, false, std::max(60.0f, max_text));
    const float bw = ui_.text_width(body, 13.0f, false);
    const float box_w = std::min(440.0f, std::max(120.0f, pw + bw + 32.0f));
    RectF r = mkrect(w / 2.0f - box_w / 2.0f, 60.0f, w / 2.0f + box_w / 2.0f, 98.0f);
    /* 对齐 Rust toast 阴影：offset (0, 6) + blur 20 */
    ui_.draw_shadow(r, 8.0f, 20.0f, 6.0f, p.shadow);
    ui_.fill_round(r, 8.0f, p.surface);
    ui_.stroke_round(r, 8.0f, p.border_subtle, 1.0f);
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
    const bool enabled = combo_enabled(combo_id);
    const bool hot = enabled && ui_.is_hot(ACT_OPT_COMBO, (unsigned long long)combo_id);
    const bool pressed = enabled && ui_.is_pressed(ACT_OPT_COMBO, (unsigned long long)combo_id);
    const bool open = open_combo_ == combo_id;
    /* 对齐 theme.rs make_visuals 的 widgets 状态：open=surface/border_subtle，
     * active=pressed/border_subtle，hovered=hover/border，inactive=elevated/border */
    uint32_t bg, border;
    if (!enabled) {
        bg = p.surface_soft;
        border = p.border_subtle;
    } else if (open) {
        bg = p.surface;
        border = p.border_subtle;
    } else if (pressed) {
        bg = p.pressed;
        border = p.border_subtle;
    } else if (hot) {
        bg = p.hover;
        border = p.border;
    } else {
        bg = p.elevated;
        border = p.border;
    }
    ui_.fill_round(r, 4.0f, bg);
    ui_.stroke_round(r, 4.0f, border, 1.0f);
    /* egui Button 文本内边距 button_padding.x = 12，右侧预留 icon_width(14) + icon_spacing(6) */
    ui_.text(mkrect(r.l + 12.0f, r.t, r.r - 32.0f, r.b), combo_label(combo_id), 13.0f,
             enabled ? p.text : p.disabled, false, 0, true, true);
    /* egui paint_default_icon：向下实心三角（icon_width=14，宽 0.7 倍、高 0.45 倍），颜色取 fg_stroke */
    {
        const float cx = r.r - 12.0f - 7.0f;
        const float cy = r.cy();
        const float hw = 14.0f * 0.7f * 0.5f;
        const float hh = 14.0f * 0.45f * 0.5f;
        float tri[6] = {cx - hw, cy - hh, cx + hw, cy - hh, cx, cy + hh};
        ui_.fill_poly(tri, 3, enabled ? p.text : p.disabled);
    }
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
    const RectF box = combo_rects_[open_combo_];
    /* egui SelectableLabel：高 = max(文本高 + 2*button_padding.y(6), interact_size.y 32) = 32；
     * 纵向 item_spacing = 8；弹层内边距 menu_margin = 4 */
    const float margin = 4.0f;
    const float item_h = 32.0f;
    const float gap_y = 8.0f;
    float pop_w = box.w();
    for (int i = 0; i < count; ++i) {
        const float iw = ui_.text_width(items[i].label, 13.0f, false) + 24.0f + margin * 2.0f;
        if (iw > pop_w) pop_w = iw;
    }
    const float pop_h = margin * 2.0f + (float)count * item_h + (float)(count - 1) * gap_y;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const float cw = (float)(rc.right - rc.left) / scale_;
    const float ch = (float)(rc.bottom - rc.top) / scale_;
    /* 对齐 egui ComboBox：弹层外框紧贴按钮底边（上方空间不足时翻转到按钮顶边），无额外间隙 */
    float l = box.l, t = box.b;
    if (l + pop_w > cw - 8.0f) l = cw - 8.0f - pop_w;
    if (t + pop_h > ch - 8.0f) t = box.t - pop_h;
    if (l < 8.0f) l = 8.0f;
    if (t < 8.0f) t = 8.0f;
    RectF pop = mkrect(l, t, l + pop_w, t + pop_h);
    ui_.draw_shadow(pop, 8.0f, 24.0f, 8.0f, p.shadow);
    ui_.fill_round(pop, 8.0f, p.surface);
    ui_.stroke_round(pop, 8.0f, p.border_subtle, 1.0f);
    const int cur = combo_value(open_combo_);
    float iy = pop.t + margin;
    for (int i = 0; i < count; ++i) {
        RectF ir = mkrect(pop.l + margin, iy, pop.r - margin, iy + item_h);
        const bool selected = items[i].value == cur;
        const bool hot = ui_.is_hot(ACT_COMBO_ITEM, (unsigned long long)items[i].value);
        const bool pressed = ui_.is_pressed(ACT_COMBO_ITEM, (unsigned long long)items[i].value);
        uint32_t fg = p.text;
        if (selected) {
            /* egui interact_selectable：选中填充 selection.bg_fill，文字取 selection.stroke 颜色 */
            ui_.fill_round(ir, 4.0f, p.selection);
            ui_.stroke_round(ir, 4.0f, p.border, 1.0f);
            fg = p.selection_border;
        } else if (pressed) {
            ui_.fill_round(ir, 4.0f, p.pressed);
            ui_.stroke_round(ir, 4.0f, p.border_subtle, 1.0f);
        } else if (hot) {
            ui_.fill_round(ir, 4.0f, p.hover);
            ui_.stroke_round(ir, 4.0f, p.border, 1.0f);
        }
        ui_.text(mkrect(ir.l + 12.0f, ir.t, ir.r - 12.0f, ir.b), items[i].label, 13.0f, fg, false, 0, true, true);
        ui_.add_region(ir, ACT_COMBO_ITEM, (unsigned long long)items[i].value);
        iy += item_h + gap_y;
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
    const bool is_sel = menu_kind_ == 1;
    const wchar_t *const *labels = is_sel ? sel_items : ctx_items;
    const int count = is_sel ? 5 : 4;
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
    const float item_h = 32.0f;
    const float margin = 4.0f;
    float menu_w = 0.0f;
    float gap_y = 0.0f;
    float sep_h = 0.0f;
    if (is_sel) {
        /* Rust selection_menu：Frame(menu_margin=4) 内 set_width(208)，项高 32、纵向 item_spacing 2 */
        menu_w = 208.0f + margin * 2.0f;
        gap_y = 2.0f;
    } else {
        /* 对齐 egui 原生菜单（set_menu_style：button_padding.x=2，项高 interact_size.y=32，
         * 纵向 item_spacing=8；separator 占 1px 高并在前后各留 8px 间距，无最小宽度限制） */
        for (int i = 0; i < count; ++i) {
            float iw = ui_.text_width(labels[i], 13.0f, false) + 4.0f;
            if (iw > menu_w) menu_w = iw;
        }
        menu_w += margin * 2.0f;
        gap_y = 8.0f;
        sep_h = 1.0f + 8.0f; /* 分隔线前的 8px 由普通间距提供，线后另补 8px + 1px */
    }
    const float menu_h = margin * 2.0f + (float)count * item_h + (float)(count - 1) * gap_y + sep_h;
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
    ui_.draw_shadow(pop, 8.0f, 24.0f, 8.0f, p.shadow);
    ui_.fill_round(pop, 8.0f, p.surface);
    ui_.stroke_round(pop, 8.0f, p.border_subtle, 1.0f);
    float iy = pop.t + margin;
    for (int i = 0; i < count; ++i) {
        if (menu_kind_ == 2 && i == 3) {
            /* egui separator：1px 线，前后各 8px 间距（前一个 8px 来自普通间距） */
            ui_.line(pop.l + 8.0f, iy + 0.5f, pop.r - 8.0f, iy + 0.5f, p.border_subtle, 1.0f);
            iy += 1.0f + 8.0f;
        }
        RectF ir = mkrect(pop.l + margin, iy, pop.r - margin, iy + item_h);
        const bool hot = enabled[i] && ui_.is_hot(ACT_MENU_ITEM, (unsigned long long)i);
        const bool pressed = enabled[i] && ui_.is_pressed(ACT_MENU_ITEM, (unsigned long long)i);
        if (is_sel) {
            if (hot) ui_.fill_round(ir.inset(4.0f, 1.0f), 4.0f, p.hover);
            ui_.text(mkrect(ir.l + 12.0f, ir.t, ir.r - 8.0f, ir.b), labels[i], 13.0f,
                     enabled[i] ? p.text : p.disabled, false, 0, true, true);
        } else {
            /* egui 菜单按钮：悬停/按下整行填充，无边框（set_menu_style 移除 bg_stroke），文本左内边距 2 */
            if (pressed)
                ui_.fill_round(ir, 4.0f, p.pressed);
            else if (hot)
                ui_.fill_round(ir, 4.0f, p.hover);
            ui_.text(mkrect(ir.l + 2.0f, ir.t, ir.r - 2.0f, ir.b), labels[i], 13.0f,
                     enabled[i] ? p.text : p.disabled, false, 0, true, true);
        }
        ui_.add_region(ir, ACT_MENU_ITEM, (unsigned long long)i, enabled[i] ? 1 : 0);
        iy += item_h;
        if (i < count - 1) iy += gap_y;
    }
}

void App::draw_dialog_mask(float w, float h)
{
    ui_.scrim(mkrect(0.0f, 0.0f, w, h), ACT_MASK, 0);
}

void App::draw_dialog_frame(RectF r)
{
    const Palette &p = *ui_.pal;
    /* 对齐 Rust 弹窗阴影：offset (0, 10) + blur 32，使用模糊位图阴影 */
    ui_.draw_shadow(r, 8.0f, 32.0f, 10.0f, p.shadow);
    ui_.fill_round(r, 8.0f, p.surface);
    ui_.stroke_round(r, 8.0f, p.border_subtle, 1.0f);
}

void App::draw_options_dialog(float w, float h)
{
    const Palette &p = *ui_.pal;
    const float dw = 620.0f;
    float dh = h - 32.0f;
    if (dh < 460.0f) dh = 460.0f;
    if (dh > 720.0f) dh = 720.0f;
    if (dh > h - 8.0f) dh = h - 8.0f;
    const float dl = (w - dw) / 2.0f;
    const float dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    const float l = dlg.l + 20.0f;
    const float r = dlg.r - 20.0f;

    float y = dlg.t + 20.0f;
    ui_.text(mkrect(l, y, r, y + 22.0f), L"本地转换设置", 16.0f, p.text, true, 0, false, true);
    y += 22.0f + 8.0f + 2.0f;
    ui_.text(mkrect(l, y, r, y + 17.0f), L"配置输出目录、音乐标签、封面与文件命名规则", 12.5f, p.muted, false, 0, false,
             true);
    y += 17.0f + 8.0f + 12.0f;

    const float btn_h = 32.0f;
    const float btn_y = dlg.b - 20.0f - btn_h;
    const float sw = ui_.button_width(L"保存设置", ICON_NONE, BTN_PRIMARY);
    RectF save_r = mkrect(r - sw, btn_y, r, btn_y + btn_h);
    ui_.button(save_r, L"保存设置", ICON_NONE, BTN_PRIMARY, true, false, ACT_OPT_SAVE);
    const float cw = ui_.button_width(L"取消", ICON_NONE, BTN_SECONDARY);
    RectF cancel_r = mkrect(save_r.l - 8.0f - cw, btn_y, save_r.l - 8.0f, btn_y + btn_h);
    ui_.button(cancel_r, L"取消", ICON_NONE, BTN_SECONDARY, true, false, ACT_OPT_CANCEL);

    float body_b = btn_y - 8.0f;
    if (!draft_error_.empty()) {
        const float error_y = body_b - 18.0f;
        ui_.text(mkrect(l, error_y, r, error_y + 18.0f), draft_error_, 12.5f, p.danger, false, 0, true, true);
        body_b = error_y - 4.0f;
    }
    const float body_t = y;
    const float body_h = std::max(40.0f, body_b - body_t);
    opt_view_rect_ = mkrect(dlg.l + 1.0f, body_t, dlg.r - 1.0f, body_b);

    const float max_scroll = std::max(0.0f, opt_content_h_ - body_h);
    opt_max_scroll_ = max_scroll;
    if (opt_scroll_ > max_scroll) opt_scroll_ = max_scroll;
    if (opt_scroll_ < 0.0f) opt_scroll_ = 0.0f;
    const float y0 = body_t - opt_scroll_;
    float cur = y0;

    ui_.push_clip(mkrect(dlg.l + 1.0f, body_t, dlg.r - 1.0f, body_b));

    const float row_h = 32.0f;
    auto label_in_row = [&](float yy, float &x, const wchar_t *label) {
        float tw = ui_.text_width(label, 13.0f, false);
        ui_.text(mkrect(x, yy, x + tw, yy + row_h), label, 13.0f, p.muted, false, 0, false, true);
        x += tw + 8.0f;
    };
    auto section = [&](const wchar_t *title) {
        ui_.text(mkrect(l, cur, r, cur + 18.0f), title, 13.0f, p.text, true, 0, false, true);
        cur += 18.0f + 8.0f + 4.0f;
    };
    auto separator = [&]() {
        ui_.line(l, cur, r, cur, p.border_subtle, 1.0f);
        cur += 1.0f + 8.0f;
    };
    auto check_row = [&](float yy, float &x, const wchar_t *label, bool value, bool enabled, unsigned long long bit) {
        float tw = ui_.text_width(label, 13.0f, false);
        ui_.checkbox(mkrect(x, yy, x + 18.0f, yy + 18.0f), label, value, enabled, ACT_OPT_CHECK, bit);
        x += 18.0f + 8.0f + tw + 8.0f + 12.0f;
    };

    section(L"输出");

    /* 保存目录 */
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"保存目录");
        std::wstring t = elide_path_chars(draft_dir_, 60);
        float tw = ui_.text_width(t, 13.0f, false);
        ui_.text(mkrect(x, yy, x + tw, yy + row_h), t, 13.0f, p.text, false, 0, false, true);
        x += tw + 8.0f;
        float bw = ui_.button_width(L"更改", ICON_FOLDER, BTN_SECONDARY);
        ui_.button(mkrect(x, yy, x + bw, yy + row_h), L"更改", ICON_FOLDER, BTN_SECONDARY, true, false,
                   ACT_OPT_DIR_CHANGE);
        cur += row_h + 8.0f + 6.0f;
    }
    /* 封面保存目录 */
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"封面保存目录");
        if (draft_cover_dir_.empty()) {
            const wchar_t *hint = L"未设置（导出封面时每次询问）";
            float tw = ui_.text_width(hint, 13.0f, false);
            ui_.text(mkrect(x, yy, x + tw, yy + row_h), hint, 13.0f, p.muted, false, 0, false, true);
            x += tw + 8.0f;
            float bw = ui_.button_width(L"选择目录", ICON_FOLDER, BTN_SECONDARY);
            ui_.button(mkrect(x, yy, x + bw, yy + row_h), L"选择目录", ICON_FOLDER, BTN_SECONDARY, true, false,
                       ACT_OPT_COVER_CHOOSE);
        } else {
            std::wstring t = elide_path_chars(draft_cover_dir_, 34);
            float tw = ui_.text_width(t, 13.0f, false);
            ui_.text(mkrect(x, yy, x + tw, yy + row_h), t, 13.0f, p.text, false, 0, false, true);
            x += tw + 8.0f;
            float bw = ui_.button_width(L"更改", ICON_FOLDER, BTN_SECONDARY);
            ui_.button(mkrect(x, yy, x + bw, yy + row_h), L"更改", ICON_FOLDER, BTN_SECONDARY, true, false,
                       ACT_OPT_COVER_CHANGE);
            x += bw + 8.0f;
            float bw2 = ui_.button_width(L"清除", ICON_NONE, BTN_GHOST);
            ui_.button(mkrect(x, yy, x + bw2, yy + row_h), L"清除", ICON_NONE, BTN_GHOST, true, false,
                       ACT_OPT_COVER_CLEAR);
        }
        cur += row_h + 8.0f + 6.0f;
    }
    /* 目录结构 */
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"目录结构");
        draw_combo(mkrect(x, yy, x + 220.0f, yy + row_h), COMBO_LAYOUT);
        cur += row_h + 8.0f + 6.0f;
    }
    /* 命名格式 */
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"命名格式");
        draw_combo(mkrect(x, yy, x + 220.0f, yy + row_h), COMBO_NAME);
        cur += row_h + 8.0f + 6.0f;
    }
    /* 命名模板 */
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"命名模板");
        const bool enabled = draft_.layout == 4;
        const bool focused = enabled && focus_field_ == 2;
        RectF ir = mkrect(x, yy, x + 360.0f, yy + row_h);
        int sel_lo = -1, sel_hi = -1;
        if (focused && has_selection()) {
            sel_lo = (int)selection_lo();
            sel_hi = (int)selection_hi();
        }
        const std::wstring *pre = (focused && !preedit_.empty()) ? &preedit_ : nullptr;
        ui_.text_input(ir, draft_.templ, L"{artist}/{album}/{track} - {title}", enabled, focused, caret_on_,
                       focused ? (int)caret_pos_ : -1, focused ? &field_scroll_ : nullptr, sel_lo, sel_hi, 1, pre,
                       focused ? (int)preedit_caret_ : 0);
        if (enabled) ui_.add_region(ir, ACT_OPT_TEMPLATE, 0);
        ui_.tooltip(ir, L"可用字段：{artist} {albumArtist} {album} {title} {track} {disc} {index} {id} {quality} {format}");
        cur += row_h + 8.0f + 2.0f;
    }
    /* 预览 */
    {
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"预览", 12.0f, p.muted, false, 0, false, true);
        cur += 16.0f + 8.0f;
        std::wstring preview = preview_output_path(draft_, draft_dir_.empty() ? output_dir_ : draft_dir_);
        ui_.text(mkrect(l, cur, r, cur + 16.0f), preview, 12.0f, p.text, false, 0, false, true);
        cur += 16.0f + 8.0f + 5.0f;
    }

    separator();
    section(L"标签与封面");
    {
        const float yy = cur;
        float x = l;
        check_row(yy, x, L"写入音乐标签", draft_.tags, true, OPT_BIT_TAGS);
        check_row(yy, x, L"写入音乐封面", draft_.cover, true, OPT_BIT_COVER);
        check_row(yy, x, L"覆盖已有标签", draft_.replace_existing, true, OPT_BIT_REPLACE);
        cur += 18.0f + 8.0f + 4.0f;
        x = l;
        check_row(cur, x, L"导出独立封面", draft_.export_cover, true, OPT_BIT_EXPORT_COVER);
        check_row(cur, x, L"生成 M3U8 播放列表", draft_.playlist, true, OPT_BIT_PLAYLIST);
        cur += 18.0f + 8.0f + 4.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"优先使用 NCM 内嵌封面；没有时联网获取网易云专辑封面（免登录）",
                 12.0f, p.muted, false, 0, true, true);
        cur += 16.0f + 8.0f + 5.0f;
    }

    separator();
    section(L"歌词");
    {
        const bool lyrics_enabled = draft_.save_lyrics || draft_.embed_lyrics;
        float x = l;
        check_row(cur, x, L"保存 .lrc 歌词", draft_.save_lyrics, true, OPT_BIT_SAVE_LYRICS);
        check_row(cur, x, L"内嵌歌词", draft_.embed_lyrics, true, OPT_BIT_EMBED_LYRICS);
        cur += 18.0f + 8.0f + 4.0f;
        x = l;
        check_row(cur, x, L"翻译歌词", draft_.translation, lyrics_enabled, OPT_BIT_TRANSLATION);
        check_row(cur, x, L"音译歌词", draft_.romanization, lyrics_enabled, OPT_BIT_ROMANIZATION);
        cur += 18.0f + 8.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"优先读取同名 .lrc；本地没有时联网查询网易云歌词（免登录）", 12.0f,
                 p.muted, false, 0, true, true);
        cur += 16.0f + 8.0f + 5.0f;
    }

    separator();
    section(L"冲突与原文件");
    {
        const float yy = cur;
        float x = l;
        label_in_row(yy, x, L"同名文件");
        draw_combo(mkrect(x, yy, x + 160.0f, yy + row_h), COMBO_CONFLICT);
        x += 160.0f + 8.0f + 12.0f;
        label_in_row(yy, x, L"原文件");
        draw_combo(mkrect(x, yy, x + 190.0f, yy + row_h), COMBO_CLEANUP);
        cur += row_h + 8.0f + 4.0f;
        ui_.text(mkrect(l, cur, r, cur + 16.0f), L"转换成功并确认输出文件后才处理原 .ncm", 12.0f, p.muted, false, 0,
                 true, true);
        cur += 16.0f;
    }

    ui_.pop_clip();
    opt_content_h_ = cur - y0;
    opt_view_h_ = body_h;

    if (opt_content_h_ > body_h + 0.5f) {
        const float track_x = r - 8.0f;
        const float thumb_h = std::max(28.0f, body_h * body_h / opt_content_h_);
        const float thumb_y = body_t + (body_h - thumb_h) * (opt_scroll_ / std::max(1.0f, opt_content_h_ - body_h));
        opt_track_ = mkrect(track_x, body_t + 2.0f, track_x + 8.0f, body_b - 2.0f);
        opt_thumb_ = mkrect(track_x, thumb_y, track_x + 8.0f, thumb_y + thumb_h);
        ui_.fill_round(opt_track_, 4.0f, p.surface_soft);
        const bool hot = ui_.is_hot(ACT_SCROLL_OPTIONS, 0);
        ui_.fill_round(opt_thumb_, 4.0f, hot || scroll_drag_ == 2 ? p.muted : p.border);
        ui_.add_region(opt_track_, ACT_SCROLL_OPTIONS, 0, 0);
    } else {
        opt_track_ = RectF{};
        opt_thumb_ = RectF{};
    }
}

void App::draw_settings_dialog(float w, float h)
{
    const Palette &p = *ui_.pal;
    /* 对齐 Rust：Frame 左右内边距各 22，内容区宽 380，总宽 424 */
    const float dw = 424.0f;
    const bool has_err = !settings_error_.empty();
    const float dh = 18.0f + 22.0f + 14.0f + 32.0f + 14.0f + 18.0f + 2.0f + 16.0f + (has_err ? 20.0f : 0.0f) +
                     16.0f + 32.0f + 16.0f;
    const float dl = (w - dw) / 2.0f;
    const float dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    const float l = dlg.l + 22.0f, r = dlg.r - 22.0f;
    float y = dlg.t + 18.0f;
    ui_.text(mkrect(l, y, r, y + 22.0f), L"设置", 16.0f, p.text, true, 0, false, true);
    y += 22.0f + 14.0f;
    {
        const wchar_t *lab = L"程序主题";
        float tw = ui_.text_width(lab, 13.0f, false);
        ui_.text(mkrect(l, y, l + tw, y + 32.0f), lab, 13.0f, p.muted, false, 0, false, true);
        draw_combo(mkrect(l + tw + 8.0f, y, l + tw + 8.0f + 180.0f, y + 32.0f), COMBO_THEME);
    }
    y += 32.0f + 14.0f;
    ui_.checkbox(mkrect(l, y, l + 18.0f, y + 18.0f), L"添加至右键菜单", reg_checked_, true, ACT_SET_CONTEXT_MENU, 0);
    y += 18.0f + 2.0f;
    ui_.text(mkrect(l, y, r, y + 16.0f), L"右键 .ncm 文件时显示，自动添加到待转换列表", 12.0f, p.muted, false, 0,
             false, true);
    y += 16.0f;
    if (has_err) {
        y += 4.0f;
        ui_.text(mkrect(l, y, r, y + 16.0f), settings_error_, 12.0f, p.danger, false, 0, true, true);
        y += 16.0f;
    }
    const float bw = ui_.button_width(L"关闭", ICON_NONE, BTN_PRIMARY);
    ui_.button(mkrect(r - bw, dlg.b - 16.0f - 32.0f, r, dlg.b - 16.0f), L"关闭", ICON_NONE, BTN_PRIMARY, true,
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
    const float dw = 470.0f;
    const float card_h = 144.0f;
    const float dh = 18.0f + 48.0f + 14.0f + card_h + 14.0f + 32.0f + 16.0f;
    const float dl = (w - dw) / 2.0f;
    const float dt = (h - dh) / 2.0f;
    RectF dlg = mkrect(dl, dt, dl + dw, dt + dh);
    draw_dialog_frame(dlg);
    const float l = dlg.l + 22.0f, r = dlg.r - 22.0f;
    float y = dlg.t + 18.0f;
    ui_.app_mark(l, y, 48.0f);
    const float tx = l + 48.0f + 14.0f;
    ui_.text(mkrect(tx, y, tx + 140.0f, y + 26.0f), L"NCM OUI", 18.0f, p.text, true, 0, false, true);
    {
        std::wstring ver = std::wstring(L"v") + to_wide(NCM_OUI_VERSION);
        float vw = ui_.pill_width(ver, 11.5f);
        float px = tx + ui_.text_width(L"NCM OUI", 18.0f, true) + 8.0f;
        ui_.pill(mkrect(px, y + 3.0f, px + vw, y + 23.0f), ver, p.primary_hover, p.selection, 11.5f);
    }
    ui_.text(mkrect(tx, y + 28.0f, r, y + 46.0f), L"网易云音乐本地 NCM 转换工具", 12.5f, p.muted, false, 0, false,
             true);
    y += 48.0f + 14.0f;

    RectF card = mkrect(l, y, r, y + card_h);
    ui_.fill_round(card, 8.0f, p.surface_soft);
    ui_.stroke_round(card, 8.0f, p.border_subtle, 1.0f);
    const float ix = card.l + 16.0f, ir = card.r - 16.0f;
    float iy = card.t + 12.0f;
    const float key_w = ui_.text_width(L"开源许可", 15.0f, false) + 14.0f;
    auto info_row = [&](const wchar_t *key, const std::wstring &value, uint32_t color,
                        const std::wstring &tip) {
        ui_.text(mkrect(ix, iy, ix + key_w, iy + 24.0f), key, 15.0f, p.muted, false, 0, false, true);
        std::wstring v = ui_.elide_end(value, 16.0f, false, std::max(40.0f, ir - (ix + key_w)));
        RectF vr = mkrect(ix + key_w, iy, ir, iy + 24.0f);
        ui_.text(vr, v, 16.0f, color, false, 0, false, true);
        if (!tip.empty()) ui_.tooltip(vr, tip);
        iy += 32.0f;
    };
    info_row(L"开源许可", L"MIT License · Zerin Team", p.text, L"");
#ifdef _M_X64
    const wchar_t *arch = L"x64";
#else
    const wchar_t *arch = L"x86";
#endif
    info_row(L"运行环境", std::wstring(L"C11 / C++17 · Win32 + Direct2D (") + arch + L")", p.text, L"");
    std::wstring data_dir = config_root_.empty() ? std::wstring(L"未选择") : elide_path_chars(config_root_, 38);
    info_row(L"数据目录", data_dir, p.text, config_root_);
    uint32_t scolor = p.muted;
    std::wstring svalue = update_status_text(scolor);
    info_row(L"版本状态", svalue, scolor, update_state_ == UPD_FAILED ? update_error_ : L"");

    const float bh = 32.0f;
    const float by = dlg.b - 16.0f - bh;
    const float cw = ui_.button_width(L"关闭", ICON_NONE, BTN_PRIMARY);
    RectF cr = mkrect(r - cw, by, r, by + bh);
    ui_.button(cr, L"关闭", ICON_NONE, BTN_PRIMARY, true, false, ACT_ABOUT_CLOSE);
    float rx = cr.l - 8.0f;

    const wchar_t *ulabel = L"检查更新";
    int ukind = BTN_SECONDARY;
    int uaction = ACT_ABOUT_CHECK_UPDATE;
    int uicon = ICON_REFRESH;
    bool uenabled = true;
    std::wstring utip;
    if (update_state_ == UPD_CHECKING) {
        uenabled = false;
    } else if (update_state_ == UPD_UPTODATE) {
        ulabel = L"重新检查";
    } else if (update_state_ == UPD_AVAILABLE) {
        ulabel = L"前往下载";
        ukind = BTN_PRIMARY;
        uicon = ICON_EXTERNAL;
        uaction = ACT_ABOUT_DOWNLOAD;
        utip = L"在浏览器中打开 " + update_tag_ + L" 的发布页面";
    }
    const float uw = ui_.button_width(ulabel, uicon, ukind);
    RectF ur = mkrect(rx - uw, by, rx, by + bh);
    ui_.button(ur, ulabel, uicon, ukind, uenabled, false, uaction);
    if (!utip.empty()) ui_.tooltip(ur, utip);

    float bx = l;
    const float bw1 = ui_.button_width(L"配置目录", ICON_FOLDER, BTN_SECONDARY);
    RectF r1 = mkrect(bx, by, bx + bw1, by + bh);
    ui_.button(r1, L"配置目录", ICON_FOLDER, BTN_SECONDARY, true, false, ACT_ABOUT_CONFIG_DIR);
    ui_.tooltip(r1, L"打开用户配置目录");
    bx += bw1 + 8.0f;
    const float bw2 = ui_.button_width(L"GitHub 主页", ICON_EXTERNAL, BTN_SECONDARY);
    ui_.button(mkrect(bx, by, bx + bw2, by + bh), L"GitHub 主页", ICON_EXTERNAL, BTN_SECONDARY, true, false,
               ACT_ABOUT_REPO);
    (void)r;
}
