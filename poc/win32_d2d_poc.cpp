// Phase 0 PoC：Win32 + Direct2D/DirectWrite 自绘界面（960x640、1002 行虚拟表格、Fluent 浅色主题）
// 用于测量：exe 体积、空窗/满载工作集、首帧耗时。
// 说明：Direct2D/DirectWrite 的官方头文件仅支持 C++，故 GUI 使用 C++；core/cli/dll 为纯 C。
// 用法：win32_d2d_poc.exe --selftest [--out poc_result.txt]

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <psapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

#define ROW_TOTAL 1002
#define ROW_HEIGHT 30.0f
#define CARD_MARGIN 20.0f
#define FOOTER_H 54.0f

static ID2D1Factory *g_factory;
static IDWriteFactory *g_dwrite;
static ID2D1HwndRenderTarget *g_rt;
static IDWriteTextFormat *g_fmt_title;
static IDWriteTextFormat *g_fmt_body;
static IDWriteTextFormat *g_fmt_small;

static int g_selftest;
static int g_first_painted;
static double g_first_frame_ms;
static LARGE_INTEGER g_start;
static LARGE_INTEGER g_freq;
static wchar_t g_out_path[MAX_PATH] = L"poc_result.txt";

static wchar_t g_names[ROW_TOTAL][72];

static D2D1_COLOR_F rgb(UINT32 hex)
{
    D2D1_COLOR_F c;
    c.r = (FLOAT)((hex >> 16) & 0xFF) / 255.0f;
    c.g = (FLOAT)((hex >> 8) & 0xFF) / 255.0f;
    c.b = (FLOAT)(hex & 0xFF) / 255.0f;
    c.a = 1.0f;
    return c;
}

static D2D1_RECT_F rf(FLOAT l, FLOAT t, FLOAT r, FLOAT b)
{
    D2D1_RECT_F v;
    v.left = l;
    v.top = t;
    v.right = r;
    v.bottom = b;
    return v;
}

static void fill_rect(ID2D1RenderTarget *rt, D2D1_RECT_F r, UINT32 hex)
{
    ID2D1SolidColorBrush *b = NULL;
    D2D1_COLOR_F color = rgb(hex);
    if (FAILED(rt->CreateSolidColorBrush(&color, NULL, &b)) || !b) return;
    rt->FillRectangle(r, b);
    b->Release();
}

static void fill_round(ID2D1RenderTarget *rt, D2D1_RECT_F r, FLOAT rad, UINT32 hex)
{
    ID2D1SolidColorBrush *b = NULL;
    D2D1_ROUNDED_RECT rr;
    D2D1_COLOR_F color = rgb(hex);
    if (FAILED(rt->CreateSolidColorBrush(&color, NULL, &b)) || !b) return;
    rr.rect = r;
    rr.radiusX = rad;
    rr.radiusY = rad;
    rt->FillRoundedRectangle(rr, b);
    b->Release();
}

static void stroke_round(ID2D1RenderTarget *rt, D2D1_RECT_F r, FLOAT rad, UINT32 hex)
{
    ID2D1SolidColorBrush *b = NULL;
    D2D1_ROUNDED_RECT rr;
    D2D1_COLOR_F color = rgb(hex);
    if (FAILED(rt->CreateSolidColorBrush(&color, NULL, &b)) || !b) return;
    rr.rect = r;
    rr.radiusX = rad;
    rr.radiusY = rad;
    rt->DrawRoundedRectangle(rr, b, 1.0f, NULL);
    b->Release();
}

static void draw_text(ID2D1RenderTarget *rt, const wchar_t *text, IDWriteTextFormat *fmt,
                      D2D1_RECT_F r, UINT32 hex)
{
    ID2D1SolidColorBrush *b = NULL;
    D2D1_COLOR_F color = rgb(hex);
    if (FAILED(rt->CreateSolidColorBrush(&color, NULL, &b)) || !b) return;
    rt->DrawText(text, (UINT32)wcslen(text), fmt, r, b, D2D1_DRAW_TEXT_OPTIONS_CLIP,
                 DWRITE_MEASURING_MODE_NATURAL);
    b->Release();
}

static void init_rows(void)
{
    static const wchar_t *samples[] = {
        L"夜曲 - 周杰伦.flac",
        L"밤편지 - 아이유.flac",
        L"คิดถึง - ตัวอย่าง.flac",
        L"Café del Mar — 周杰伦 (Live).flac",
        L"晴天 - 周杰伦.mp3",
        L"告白气球 - 周杰伦.flac",
    };
    for (int i = 0; i < ROW_TOTAL; ++i) {
        _snwprintf(g_names[i], 71, L"%s (%04d)", samples[i % 6], i + 1);
        g_names[i][71] = 0;
    }
}

static void render(HWND hwnd)
{
    if (!g_rt) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    FLOAT w = (FLOAT)(rc.right - rc.left);
    FLOAT h = (FLOAT)(rc.bottom - rc.top);
    if (w < 1.0f || h < 1.0f) return;

    ID2D1RenderTarget *rt = g_rt;
    rt->BeginDraw();
    rt->Clear(rgb(0xF3F3F3));

    /* 顶部导航 */
    draw_text(rt, L"NCM OUI", g_fmt_title, rf(20.0f, 14.0f, 150.0f, 44.0f), 0x1A1A1A);
    draw_text(rt, L"本地转换", g_fmt_title, rf(150.0f, 14.0f, 250.0f, 44.0f), 0x1A1A1A);
    fill_round(rt, rf(150.0f, 50.0f, 224.0f, 52.5f), 1.0f, 0x60CDFF);
    draw_text(rt, L"关于", g_fmt_body, rf(250.0f, 15.0f, 320.0f, 44.0f), 0x666666);
    fill_round(rt, rf(w - 88.0f, 12.0f, w - 56.0f, 44.0f), 4.0f, 0xE8E8E8);
    fill_round(rt, rf(w - 44.0f, 12.0f, w - 12.0f, 44.0f), 4.0f, 0xE8E8E8);
    fill_rect(rt, rf(0.0f, 55.0f, w, 56.0f), 0xE0E0E0);

    /* 工具栏 */
    static const wchar_t *tools[4] = {L"添加文件", L"添加文件夹", L"网易云目录", L"清空"};
    FLOAT bx = CARD_MARGIN;
    for (int i = 0; i < 4; ++i) {
        FLOAT bw = (i == 2) ? 108.0f : 84.0f;
        fill_round(rt, rf(bx, 70.0f, bx + bw, 102.0f), 4.0f, 0xFFFFFF);
        stroke_round(rt, rf(bx, 70.0f, bx + bw, 102.0f), 4.0f, 0xD8D8D8);
        draw_text(rt, tools[i], g_fmt_body, rf(bx + 10.0f, 78.0f, bx + bw - 4.0f, 100.0f), 0x1A1A1A);
        bx += bw + 8.0f;
    }

    /* 表格卡片 */
    FLOAT card_l = CARD_MARGIN, card_t = 116.0f;
    FLOAT card_r = w - CARD_MARGIN, card_b = h - FOOTER_H - CARD_MARGIN;
    fill_round(rt, rf(card_l, card_t, card_r, card_b), 8.0f, 0xFFFFFF);
    stroke_round(rt, rf(card_l, card_t, card_r, card_b), 8.0f, 0xE5E5E5);

    FLOAT head_h = 36.0f;
    FLOAT col_x = card_l + 44.0f;
    FLOAT status_w = 128.0f;
    FLOAT type_w = 112.0f;
    FLOAT status_l = card_r - status_w;
    FLOAT type_l = status_l - type_w - 8.0f;
    fill_round(rt, rf(card_l + 14.0f, card_t + 11.0f, card_l + 30.0f, card_t + 27.0f), 3.0f, 0x60CDFF);
    draw_text(rt, L"文件", g_fmt_small, rf(col_x, card_t + 9.0f, type_l - 8.0f, card_t + 32.0f), 0x333333);
    draw_text(rt, L"容器类型", g_fmt_small, rf(type_l, card_t + 9.0f, status_l - 8.0f, card_t + 32.0f), 0x333333);
    draw_text(rt, L"状态", g_fmt_small, rf(status_l + 6.0f, card_t + 9.0f, card_r - 8.0f, card_t + 32.0f), 0x333333);
    fill_rect(rt, rf(card_l + 1.0f, card_t + head_h, card_r - 1.0f, card_t + head_h + 1.0f), 0xEEEEEE);

    /* 可见行（虚拟滚动） */
    FLOAT rows_t = card_t + head_h;
    FLOAT rows_b = card_b;
    int visible = (int)((rows_b - rows_t) / ROW_HEIGHT);
    if (visible > ROW_TOTAL) visible = ROW_TOTAL;
    for (int i = 0; i < visible; ++i) {
        FLOAT ry = rows_t + (FLOAT)i * ROW_HEIGHT;
        if (i % 2 == 1) fill_rect(rt, rf(card_l + 1.0f, ry, card_r - 1.0f, ry + ROW_HEIGHT), 0xFAFAFA);
        fill_round(rt, rf(card_l + 14.0f, ry + 7.0f, card_l + 30.0f, ry + 23.0f), 3.0f, 0x60CDFF);
        draw_text(rt, g_names[i], g_fmt_body, rf(col_x, ry + 4.0f, type_l - 8.0f, ry + ROW_HEIGHT - 1.0f), 0x1A1A1A);
        draw_text(rt, L"FLAC", g_fmt_body, rf(type_l, ry + 4.0f, status_l - 8.0f, ry + ROW_HEIGHT - 1.0f), 0x666666);
        fill_round(rt, rf(status_l, ry + 5.0f, status_l + 66.0f, ry + 25.0f), 6.0f, 0xDFF6DD);
        draw_text(rt, L"已完成", g_fmt_small, rf(status_l + 8.0f, ry + 7.0f, status_l + 66.0f, ry + 26.0f), 0x0F7B0F);
    }

    /* 底栏 */
    FLOAT foot_t = h - FOOTER_H;
    fill_rect(rt, rf(0.0f, foot_t, w, h), 0xFFFFFF);
    fill_rect(rt, rf(0.0f, foot_t, w, foot_t + 1.0f), 0xE0E0E0);
    draw_text(rt, L"保存到  D:\\Music\\NCM Output", g_fmt_body, rf(20.0f, foot_t + 15.0f, 300.0f, foot_t + 40.0f), 0x555555);
    fill_round(rt, rf(310.0f, foot_t + 11.0f, 378.0f, foot_t + 43.0f), 4.0f, 0xFFFFFF);
    stroke_round(rt, rf(310.0f, foot_t + 11.0f, 378.0f, foot_t + 43.0f), 4.0f, 0xD8D8D8);
    draw_text(rt, L"更改目录", g_fmt_body, rf(318.0f, foot_t + 18.0f, 380.0f, foot_t + 42.0f), 0x1A1A1A);
    fill_round(rt, rf(386.0f, foot_t + 11.0f, 454.0f, foot_t + 43.0f), 4.0f, 0xFFFFFF);
    stroke_round(rt, rf(386.0f, foot_t + 11.0f, 454.0f, foot_t + 43.0f), 4.0f, 0xD8D8D8);
    draw_text(rt, L"打开目录", g_fmt_body, rf(394.0f, foot_t + 18.0f, 456.0f, foot_t + 42.0f), 0x1A1A1A);
    fill_round(rt, rf(462.0f, foot_t + 11.0f, 530.0f, foot_t + 43.0f), 4.0f, 0xFFFFFF);
    stroke_round(rt, rf(462.0f, foot_t + 11.0f, 530.0f, foot_t + 43.0f), 4.0f, 0xD8D8D8);
    draw_text(rt, L"转换设置", g_fmt_body, rf(470.0f, foot_t + 18.0f, 532.0f, foot_t + 42.0f), 0x1A1A1A);
    fill_round(rt, rf(w - 150.0f, foot_t + 11.0f, w - 20.0f, foot_t + 43.0f), 4.0f, 0x60CDFF);
    draw_text(rt, L"开始转换 (1002)", g_fmt_body, rf(w - 144.0f, foot_t + 18.0f, w - 24.0f, foot_t + 42.0f), 0x000000);

    HRESULT hr = rt->EndDraw(NULL, NULL);
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET && g_rt) {
        g_rt->Release();
        g_rt = NULL;
    }
    if (!g_first_painted) {
        LARGE_INTEGER now;
        g_first_painted = 1;
        QueryPerformanceCounter(&now);
        g_first_frame_ms = (double)(now.QuadPart - g_start.QuadPart) * 1000.0 / (double)g_freq.QuadPart;
    }
}

static void create_resources(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties();
    rtp.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
    D2D1_SIZE_U size = D2D1::SizeU((UINT32)(rc.right - rc.left), (UINT32)(rc.bottom - rc.top));
    D2D1_HWND_RENDER_TARGET_PROPERTIES hrtp = D2D1::HwndRenderTargetProperties(hwnd, size);
    if (g_factory) g_factory->CreateHwndRenderTarget(rtp, hrtp, &g_rt);
}

static void write_selftest_result(void)
{
    PROCESS_MEMORY_COUNTERS_EX pmc;
    ZeroMemory(&pmc, sizeof(pmc));
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof(pmc));
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double total_ms = (double)(now.QuadPart - g_start.QuadPart) * 1000.0 / (double)g_freq.QuadPart;
    FILE *f = _wfopen(g_out_path, L"w");
    if (f) {
        fwprintf(f, L"rows=%d\n", ROW_TOTAL);
        fwprintf(f, L"first_frame_ms=%.1f\n", g_first_frame_ms);
        fwprintf(f, L"measure_at_ms=%.1f\n", total_ms);
        fwprintf(f, L"working_set_kb=%llu\n", (unsigned long long)(pmc.WorkingSetSize / 1024));
        fwprintf(f, L"peak_working_set_kb=%llu\n", (unsigned long long)(pmc.PeakWorkingSetSize / 1024));
        fwprintf(f, L"private_bytes_kb=%llu\n", (unsigned long long)(pmc.PrivateUsage / 1024));
        fclose(f);
    }
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        create_resources(hwnd);
        if (g_selftest) SetTimer(hwnd, 1, 1500, NULL);
        return 0;
    case WM_SIZE:
        if (g_rt) {
            D2D1_SIZE_U size = D2D1::SizeU((UINT32)LOWORD(lp), (UINT32)HIWORD(lp));
            if (size.width > 0 && size.height > 0) g_rt->Resize(size);
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        render(hwnd);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1 && g_selftest) {
            KillTimer(hwnd, 1);
            write_selftest_result();
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_fmt_title) { g_fmt_title->Release(); g_fmt_title = NULL; }
        if (g_fmt_body) { g_fmt_body->Release(); g_fmt_body = NULL; }
        if (g_fmt_small) { g_fmt_small->Release(); g_fmt_small = NULL; }
        if (g_rt) { g_rt->Release(); g_rt = NULL; }
        if (g_dwrite) { g_dwrite->Release(); g_dwrite = NULL; }
        if (g_factory) { g_factory->Release(); g_factory = NULL; }
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void parse_cmdline(void)
{
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        if (wcscmp(argv[i], L"--selftest") == 0) {
            g_selftest = 1;
        } else if (wcscmp(argv[i], L"--out") == 0 && i + 1 < argc) {
            wcscpy_s(g_out_path, MAX_PATH, argv[++i]);
        }
    }
    LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev;
    (void)cmd;
    QueryPerformanceCounter(&g_start);
    QueryPerformanceFrequency(&g_freq);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    parse_cmdline();
    init_rows();

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), NULL,
                                 (void **)&g_factory))) {
        return 1;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   (IUnknown **)&g_dwrite))) {
        return 1;
    }
    g_dwrite->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15.0f, L"zh-cn",
                               &g_fmt_title);
    g_dwrite->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_NORMAL,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"zh-cn",
                               &g_fmt_body);
    g_dwrite->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_NORMAL,
                               DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"zh-cn",
                               &g_fmt_small);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"NCMOUI_POC";
    RegisterClassExW(&wc);

    int ww = 960, wh = 640;
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"NCM OUI · PoC", WS_OVERLAPPEDWINDOW,
                                (sx - ww) / 2, (sy - wh) / 2, ww, wh, NULL, NULL, inst, NULL);
    if (!hwnd) return 1;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    (void)show;
    return 0;
}
