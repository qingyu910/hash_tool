#include <windows.h>
#include <windowsx.h>

#include <algorithm>

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <ole2.h>
#include <shellapi.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "hash.h"
#include "worker.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

using namespace Gdiplus;

namespace {

const wchar_t kWindowClass[] = L"QingyuHashToolWindow";
const wchar_t kWindowTitle[] = L"Hash";

enum : UINT { kMsgTray = WM_APP + 10 };
enum : int {
    kCmdOpen = 4001,
    kTrayShow = 4101,
    kTrayExit = 4102,
    kIdFileButton = 1000,
    kIdPathEdit,
    kIdPathCopy,
    kIdPinButton,
    kIdHashBase = 2000,
};
const UINT kTimerTick = 1;

struct Theme {
    bool dark = true;
    COLORREF bg, field, border, text, muted, accent, accentHover, accentPressed, accentText, error;
    COLORREF chips[4];
    HBRUSH fieldBrush = nullptr;
    HBRUSH bgBrush = nullptr;
};

struct Layout {
    RECT fileBtn, pathBtn, pinBtn, pathField, progress, status;
    std::vector<RECT> rows, labels, fields, copies;
    int rowH = 0;
};

struct AppState {
    HWND hwnd = nullptr;
    HWND fileBtn = nullptr;
    HWND pathEdit = nullptr;
    HWND pathCopy = nullptr;
    HWND pinBtn = nullptr;
    std::vector<HWND> edits;
    std::vector<HWND> copies;
    std::vector<AlgoDef> algos;
    Config config;
    Theme theme;
    Layout layout;
    HFONT fontUi = nullptr;
    HFONT fontLabel = nullptr;
    HFONT fontMono = nullptr;
    int dpi = 96;
    int width96 = 520;
    int fixedWindowH = 0;
    int fixedMinW = 0;
    std::wstring iniPath;
    std::shared_ptr<ComputeJob> job;
    UINT generation = 0;
    bool computing = false;
    int percent = 0;
    double speed = 0;
    uint64_t lastBytes = 0;
    ULONGLONG lastTick = 0;
    ULONGLONG startTick = 0;
    std::wstring status;
    bool statusError = false;
    ULONGLONG statusClearTick = 0;
    bool dragHot = false;
    IDropTarget* dropTarget = nullptr;
    HICON icon = nullptr;
    HICON iconSm = nullptr;
    HICON trayIcon = nullptr;
    bool trayAdded = false;
    bool trayHinted = false;
    HACCEL accel = nullptr;
    bool topmost = false;
    bool uiReady = false;
    ULONG_PTR gdiToken = 0;
};

AppState* g_app = nullptr;
std::set<HWND> g_hover;

int Scale(int value) { return MulDiv(value, g_app->dpi, 96); }

COLORREF MixColor(COLORREF a, COLORREF b, double t) {
    auto mix = [t](int x, int y) { return (BYTE)(x + (y - x) * t + 0.5); };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)),
               mix(GetBValue(a), GetBValue(b)));
}

Color Gc(COLORREF c) { return Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }

void AddRoundRect(GraphicsPath& path, float x, float y, float w, float h, float radius) {
    float d = radius * 2;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

int CALLBACK EnumFontProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM param) {
    *reinterpret_cast<bool*>(param) = true;
    return 0;
}

bool FontExists(const wchar_t* face) {
    bool found = false;
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, face);
    HDC dc = GetDC(nullptr);
    EnumFontFamiliesExW(dc, &lf, EnumFontProc, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}

bool SystemUsesDark() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr, (LPBYTE)&value, &size);
        RegCloseKey(key);
    }
    return value == 0;
}

std::wstring GetControlText(HWND control) {
    int len = GetWindowTextLengthW(control);
    if (len <= 0) return std::wstring();
    std::wstring text((size_t)len + 1, L'\0');
    GetWindowTextW(control, text.data(), len + 1);
    text.resize((size_t)len);
    return text;
}

void CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    CloseClipboard();
}

void InvalidateStatus() {
    if (g_app && g_app->uiReady) InvalidateRect(g_app->hwnd, &g_app->layout.status, FALSE);
}

void InvalidateProgress() {
    if (g_app && g_app->uiReady) InvalidateRect(g_app->hwnd, &g_app->layout.progress, FALSE);
}

void SetStatus(const std::wstring& text, bool error = false, UINT clearMs = 0) {
    g_app->status = text;
    g_app->statusError = error;
    g_app->statusClearTick = clearMs ? GetTickCount64() + clearMs : 0;
    InvalidateStatus();
}

void BuildTheme() {
    Theme t;
    bool dark;
    if (g_app->config.theme == 1) dark = true;
    else if (g_app->config.theme == 2) dark = false;
    else dark = SystemUsesDark();
    t.dark = dark;
    if (dark) {
        t.bg = RGB(27, 30, 36);
        t.field = RGB(38, 42, 50);
        t.border = RGB(54, 60, 74);
        t.text = RGB(233, 236, 242);
        t.muted = RGB(148, 156, 172);
        t.error = RGB(230, 170, 100);
    } else {
        t.bg = RGB(245, 243, 238);
        t.field = RGB(255, 255, 255);
        t.border = RGB(219, 214, 203);
        t.text = RGB(47, 52, 58);
        t.muted = RGB(122, 128, 136);
        t.error = RGB(198, 132, 60);
    }
    t.accent = g_app->config.accent;
    t.accentHover = MixColor(t.accent, RGB(255, 255, 255), dark ? 0.18 : 0.12);
    t.accentPressed = MixColor(t.accent, RGB(0, 0, 0), 0.18);
    t.accentText = RGB(255, 255, 255);
    t.chips[0] = RGB(127, 184, 232);
    t.chips[1] = RGB(143, 211, 182);
    t.chips[2] = RGB(185, 166, 224);
    t.chips[3] = RGB(232, 206, 134);
    if (g_app->theme.fieldBrush) DeleteObject(g_app->theme.fieldBrush);
    if (g_app->theme.bgBrush) DeleteObject(g_app->theme.bgBrush);
    t.fieldBrush = CreateSolidBrush(t.field);
    t.bgBrush = CreateSolidBrush(t.bg);
    g_app->theme = t;
}

void ApplyDwm() {
    if (!g_app->hwnd) return;
    BOOL dark = g_app->theme.dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(g_app->hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark,
                                     sizeof(dark)))) {
        DwmSetWindowAttribute(g_app->hwnd, 19, &dark, sizeof(dark));
    }
    if (g_app->config.mica) {
        int backdrop = 2;
        DwmSetWindowAttribute(g_app->hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    }
}

void ApplyTheme() {
    BuildTheme();
    ApplyDwm();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
    for (HWND edit : g_app->edits) InvalidateRect(edit, nullptr, TRUE);
    if (g_app->pathEdit) InvalidateRect(g_app->pathEdit, nullptr, TRUE);
}

void CreateFonts() {
    auto make = [](int pt, int weight, const wchar_t* face) {
        return CreateFontW(-MulDiv(pt, g_app->dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };
    g_app->fontUi = make(9, FW_NORMAL, L"Microsoft YaHei UI");
    g_app->fontLabel = make(9, FW_SEMIBOLD, L"Microsoft YaHei UI");
    const wchar_t* mono = FontExists(L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    g_app->fontMono = CreateFontW(-MulDiv(10, g_app->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                                  FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                                  mono);
}

void DeleteFonts() {
    if (g_app->fontUi) DeleteObject(g_app->fontUi);
    if (g_app->fontLabel) DeleteObject(g_app->fontLabel);
    if (g_app->fontMono) DeleteObject(g_app->fontMono);
    g_app->fontUi = g_app->fontLabel = g_app->fontMono = nullptr;
}

void ApplyFonts() {
    auto setFont = [](HWND control, HFONT font) {
        if (control) SendMessageW(control, WM_SETFONT, (WPARAM)font, TRUE);
    };
    setFont(g_app->fileBtn, g_app->fontUi);
    setFont(g_app->pathEdit, g_app->fontUi);
    setFont(g_app->pathCopy, g_app->fontUi);
    setFont(g_app->pinBtn, g_app->fontUi);
    for (HWND edit : g_app->edits) setFont(edit, g_app->fontMono);
    for (HWND copy : g_app->copies) setFont(copy, g_app->fontUi);
}

int TextWidth(HFONT font, const std::wstring& text) {
    HDC dc = GetDC(g_app->hwnd);
    HGDIOBJ old = SelectObject(dc, font);
    SIZE size = {};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size);
    SelectObject(dc, old);
    ReleaseDC(g_app->hwnd, dc);
    return size.cx;
}

void DrawTextGdi(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT rc,
                 UINT flags) {
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), (int)text.size(), &rc, flags);
    SelectObject(dc, old);
}

int RequiredClientHeight() {
    const int margin = Scale(14);
    const int rowH = Scale(g_app->config.densityCompact ? 26 : 32);
    const int gap = Scale(8);
    const int progH = Scale(8);
    const int statusH = Scale(24);
    int height = margin + rowH + Scale(8) + progH + Scale(10);
    height += (int)g_app->algos.size() * (rowH + gap);
    if (!g_app->algos.empty()) height -= gap;
    height += Scale(6) + statusH + margin;
    return height;
}

void ComputeLayout() {
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    Layout& L = g_app->layout;
    const int margin = Scale(14);
    const int gap = Scale(8);
    const int rowH = Scale(g_app->config.densityCompact ? 26 : 32);
    const int progH = Scale(8);
    const int statusH = Scale(24);
    const int btnW = Scale(96);
    const int copyW = Scale(60);
    const int pinW = Scale(60);
    L.rowH = rowH;
    const int right = rc.right - margin;
    int y = margin;

    L.fileBtn = {margin, y, margin + btnW, y + rowH};
    L.pinBtn = {right - pinW, y, right, y + rowH};
    L.pathBtn = {right - pinW - gap - copyW, y, right - pinW - gap, y + rowH};
    L.pathField = {margin + btnW + gap, y, right - pinW - gap - copyW - gap, y + rowH};

    y += rowH + Scale(8);
    L.progress = {margin, y, right, y + progH};
    y += progH + Scale(10);

    int labelW = Scale(78);
    for (const auto& algo : g_app->algos) {
        int width = TextWidth(g_app->fontLabel, algo.label + L":") + Scale(30);
        if (width > labelW) labelW = width;
    }

    L.rows.clear();
    L.labels.clear();
    L.fields.clear();
    L.copies.clear();
    for (size_t i = 0; i < g_app->algos.size(); ++i) {
        L.rows.push_back({margin, y, right, y + rowH});
        L.labels.push_back({margin, y, margin + labelW, y + rowH});
        L.fields.push_back({margin + labelW + gap, y, right - copyW - gap, y + rowH});
        L.copies.push_back({right - copyW, y, right, y + rowH});
        y += rowH + gap;
    }
    if (!g_app->algos.empty()) y -= gap;
    y += Scale(6);
    L.status = {margin, y, right, y + statusH};
}

void ApplyLayout() {
    const Layout& L = g_app->layout;
    auto inset = [](RECT r, int dx, int dy) {
        return RECT{r.left + dx, r.top + dy, r.right - dx, r.bottom - dy};
    };
    MoveWindow(g_app->fileBtn, L.fileBtn.left, L.fileBtn.top,
               L.fileBtn.right - L.fileBtn.left, L.fileBtn.bottom - L.fileBtn.top, TRUE);
    MoveWindow(g_app->pathCopy, L.pathBtn.left, L.pathBtn.top, L.pathBtn.right - L.pathBtn.left,
               L.pathBtn.bottom - L.pathBtn.top, TRUE);
    MoveWindow(g_app->pinBtn, L.pinBtn.left, L.pinBtn.top, L.pinBtn.right - L.pinBtn.left,
               L.pinBtn.bottom - L.pinBtn.top, TRUE);
    RECT pe = inset(L.pathField, Scale(10), Scale(6));
    MoveWindow(g_app->pathEdit, pe.left, pe.top, pe.right - pe.left, pe.bottom - pe.top, TRUE);
    for (size_t i = 0; i < g_app->edits.size(); ++i) {
        RECT fe = inset(L.fields[i], Scale(10), Scale(6));
        MoveWindow(g_app->edits[i], fe.left, fe.top, fe.right - fe.left, fe.bottom - fe.top, TRUE);
        MoveWindow(g_app->copies[i], L.copies[i].left, L.copies[i].top,
                   L.copies[i].right - L.copies[i].left, L.copies[i].bottom - L.copies[i].top, TRUE);
    }
}

void FitWindow(bool keepPosition) {
    RECT rc = {0, 0, Scale(g_app->width96), RequiredClientHeight()};
    DWORD style = (DWORD)GetWindowLongPtrW(g_app->hwnd, GWL_STYLE);
    DWORD exStyle = (DWORD)GetWindowLongPtrW(g_app->hwnd, GWL_EXSTYLE);
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;
    g_app->fixedWindowH = height;
    RECT minRc = {0, 0, Scale(430), 0};
    AdjustWindowRectEx(&minRc, style, FALSE, exStyle);
    g_app->fixedMinW = minRc.right - minRc.left;
    SetWindowPos(g_app->hwnd, nullptr, 0, 0, width, height,
                 (keepPosition ? SWP_NOMOVE : 0) | SWP_NOZORDER | SWP_NOACTIVATE);
}

void Relayout() {
    if (!g_app->uiReady) return;
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    g_app->width96 = MulDiv(rc.right, 96, g_app->dpi);
    ComputeLayout();
    ApplyLayout();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void DrawProgress(Graphics& g) {
    const RECT& r = g_app->layout.progress;
    float x = (float)r.left;
    float y = (float)r.top;
    float w = (float)(r.right - r.left);
    float h = (float)(r.bottom - r.top);
    float radius = h / 2.0f;
    GraphicsPath track;
    AddRoundRect(track, x, y, w, h, radius);
    SolidBrush trackBrush(Gc(g_app->theme.field));
    g.FillPath(&trackBrush, &track);
    Pen trackPen(Gc(g_app->theme.border), 1.0f);
    g.DrawPath(&trackPen, &track);
    int percent = g_app->percent;
    if (percent > 0) {
        float fillW = w * percent / 100.0f;
        if (fillW < h) fillW = h;
        GraphicsPath fill;
        AddRoundRect(fill, x, y, fillW, h, radius);
        SolidBrush fillBrush(Gc(g_app->theme.accent));
        g.FillPath(&fillBrush, &fill);
    }
}

void PaintTo(HDC hdc) {
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    int width = rc.right;
    int height = rc.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, width, height);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        SolidBrush bg(Gc(g_app->theme.bg));
        g.FillRectangle(&bg, 0, 0, width, height);

        auto fillField = [&](const RECT& r, bool focused) {
            float x = (float)r.left + 0.5f;
            float y = (float)r.top + 0.5f;
            float w = (float)(r.right - r.left) - 1.0f;
            float h = (float)(r.bottom - r.top) - 1.0f;
            GraphicsPath path;
            AddRoundRect(path, x, y, w, h, (float)Scale(7));
            SolidBrush fill(Gc(g_app->theme.field));
            g.FillPath(&fill, &path);
            Pen pen(Gc(focused ? g_app->theme.accent : g_app->theme.border), focused ? 1.6f : 1.0f);
            g.DrawPath(&pen, &path);
        };
        fillField(g_app->layout.pathField, GetFocus() == g_app->pathEdit);
        for (size_t i = 0; i < g_app->layout.fields.size(); ++i) {
            fillField(g_app->layout.fields[i], GetFocus() == g_app->edits[i]);
        }

        for (size_t i = 0; i < g_app->algos.size(); ++i) {
            const RECT& lr = g_app->layout.labels[i];
            std::wstring text = g_app->algos[i].label + L":";
            int textW = TextWidth(g_app->fontLabel, text);
            int chip = Scale(10);
            int gap = Scale(8);
            int chipX = lr.right - textW - gap - chip;
            float cy = (float)(lr.top + lr.bottom) / 2.0f;
            GraphicsPath path;
            AddRoundRect(path, (float)chipX, cy - chip / 2.0f, (float)chip, (float)chip,
                         (float)Scale(3));
            SolidBrush chipBrush(Gc(g_app->theme.chips[i % 4]));
            g.FillPath(&chipBrush, &path);
        }

        DrawProgress(g);

        if (g_app->dragHot) {
            GraphicsPath border;
            AddRoundRect(border, 2.0f, 2.0f, (float)(width - 4), (float)(height - 4),
                         (float)Scale(10));
            Pen pen(Gc(g_app->theme.accent), 2.0f);
            g.DrawPath(&pen, &border);
        }
    }

    for (size_t i = 0; i < g_app->algos.size(); ++i) {
        std::wstring text = g_app->algos[i].label + L":";
        DrawTextGdi(mem, g_app->fontLabel, g_app->theme.text, text, g_app->layout.labels[i],
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    std::wstring statusText = g_app->status;
    COLORREF statusColor = g_app->statusError ? g_app->theme.error : g_app->theme.muted;
    if (statusText.empty() && !g_app->computing) {
        statusText = g_app->dragHot ? L"松开鼠标即开始计算"
                                    : L"拖入文件或点击“选择文件”开始计算";
        statusColor = g_app->theme.muted;
    } else if (!statusText.empty() && !g_app->statusError) {
        statusColor = g_app->theme.text;
    }
    DrawTextGdi(mem, g_app->fontUi, statusColor, statusText, g_app->layout.status,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    BitBlt(hdc, 0, 0, width, height, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void DrawOwnerButton(const DRAWITEMSTRUCT* item) {
    Theme& t = g_app->theme;
    RECT r = item->rcItem;
    FillRect(item->hDC, &r, t.bgBrush);

    bool primary = item->CtlID == kIdFileButton;
    bool pin = item->CtlID == kIdPinButton;
    bool pressed = (item->itemState & ODS_SELECTED) != 0;
    bool focused = (item->itemState & ODS_FOCUS) != 0;
    bool hover = g_hover.count(item->hwndItem) > 0;

    COLORREF fill;
    COLORREF textColor = t.text;
    COLORREF border = t.border;
    if (primary) {
        fill = pressed ? t.accentPressed : hover ? t.accentHover : t.accent;
        textColor = t.accentText;
        border = fill;
    } else if (pin && g_app->topmost) {
        fill = pressed ? t.accentPressed : hover ? t.accentHover : t.accent;
        textColor = t.accentText;
        border = fill;
    } else {
        fill = hover ? MixColor(t.field, t.accent, 0.18) : t.field;
    }

    {
        Graphics g(item->hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        GraphicsPath path;
        AddRoundRect(path, (float)r.left + 0.5f, (float)r.top + 0.5f,
                     (float)(r.right - r.left) - 1.0f, (float)(r.bottom - r.top) - 1.0f,
                     (float)Scale(7));
        SolidBrush brush(Gc(fill));
        g.FillPath(&brush, &path);
        Pen pen(Gc(focused ? t.accent : border), focused ? 1.6f : 1.0f);
        g.DrawPath(&pen, &path);
    }

    std::wstring text = GetControlText(item->hwndItem);
    DrawTextGdi(item->hDC, g_app->fontUi, textColor, text, r,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void ApplyTopmost(HWND hwnd) {
    SetWindowPos(hwnd, g_app->topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void RestoreFromTray() {
    ShowWindow(g_app->hwnd, SW_SHOW);
    SetForegroundWindow(g_app->hwnd);
}

void AddTrayIcon() {
    if (g_app->trayAdded) return;
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof(data);
    data.hWnd = g_app->hwnd;
    data.uID = 1;
    data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    data.uCallbackMessage = kMsgTray;
    data.hIcon = g_app->trayIcon;
    wcscpy_s(data.szTip, kWindowTitle);
    if (Shell_NotifyIconW(NIM_ADD, &data)) {
        g_app->trayAdded = true;
        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }
}

void RemoveTrayIcon() {
    if (!g_app->trayAdded) return;
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof(data);
    data.hWnd = g_app->hwnd;
    data.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &data);
    g_app->trayAdded = false;
}

void ShowTrayHint() {
    if (g_app->trayHinted) return;
    g_app->trayHinted = true;
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof(data);
    data.hWnd = g_app->hwnd;
    data.uID = 1;
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO;
    wcscpy_s(data.szInfoTitle, kWindowTitle);
    wcscpy_s(data.szInfo, L"已最小化到托盘，拖入文件到托盘图标可直接计算");
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void HideToTray() {
    ShowWindow(g_app->hwnd, SW_HIDE);
    ShowTrayHint();
}

void ShowTrayMenu() {
    SetForegroundWindow(g_app->hwnd);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kTrayShow, L"显示主窗口");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"退出");
    POINT pt = {};
    GetCursorPos(&pt);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_app->hwnd,
                             nullptr);
    DestroyMenu(menu);
    if (cmd == kTrayShow) RestoreFromTray();
    else if (cmd == kTrayExit) PostMessageW(g_app->hwnd, WM_CLOSE, 0, 0);
}

void StartHash(const std::wstring& path);
void SaveWindowState();

class FileDropTarget final : public IDropTarget {
public:
    explicit FileDropTarget(HWND hwnd) : hwnd_(hwnd) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG refs = --refs_;
        if (refs == 0) delete this;
        return refs;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        dropOk_ = HasHdrop(data);
        SetHot(dropOk_);
        *effect = dropOk_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        *effect = dropOk_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override {
        dropOk_ = false;
        SetHot(false);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        SetHot(false);
        dropOk_ = false;
        *effect = DROPEFFECT_NONE;
        FORMATETC fmt = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        STGMEDIUM stg = {};
        if (!data || FAILED(data->GetData(&fmt, &stg))) return S_OK;
        HDROP drop = (HDROP)GlobalLock(stg.hGlobal);
        if (drop) {
            UINT len = DragQueryFileW(drop, 0, nullptr, 0);
            if (len > 0) {
                std::wstring path((size_t)len + 1, L'\0');
                DragQueryFileW(drop, 0, path.data(), len + 1);
                path.resize(len);
                GlobalUnlock(stg.hGlobal);
                ReleaseStgMedium(&stg);
                RestoreFromTray();
                StartHash(path);
                *effect = DROPEFFECT_COPY;
                return S_OK;
            }
            GlobalUnlock(stg.hGlobal);
        }
        ReleaseStgMedium(&stg);
        return S_OK;
    }

private:
    static bool HasHdrop(IDataObject* data) {
        FORMATETC fmt = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        return data && data->QueryGetData(&fmt) == S_OK;
    }

    void SetHot(bool hot) {
        if (g_app->dragHot == hot) return;
        g_app->dragHot = hot;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    ULONG refs_ = 1;
    HWND hwnd_;
    bool dropOk_ = false;
};

LRESULT CALLBACK HoverSubclass(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                               DWORD_PTR) {
    if (message == WM_MOUSEMOVE) {
        if (g_hover.insert(hwnd).second) {
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (message == WM_MOUSELEAVE) {
        g_hover.erase(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (message == WM_LBUTTONDBLCLK) {
        return 0;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK EditSubclass(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                              DWORD_PTR ref) {
    int index = (int)ref;
    switch (message) {
        case WM_LBUTTONDBLCLK: {
            std::wstring text = GetControlText(hwnd);
            CopyTextToClipboard(g_app->hwnd, text);
            std::wstring msg = index < 0 ? L"已复制路径"
                                         : L"已复制 " + g_app->algos[(size_t)index].label;
            SetStatus(msg, false, 1600);
            if (index < 0) SendMessageW(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
        case WM_SETFOCUS:
            DefSubclassProc(hwnd, message, wParam, lParam);
            if (index < 0) SendMessageW(hwnd, EM_SETSEL, 0, -1);
            InvalidateRect(GetParent(hwnd), nullptr, FALSE);
            return 0;
        case WM_KILLFOCUS:
            InvalidateRect(GetParent(hwnd), nullptr, FALSE);
            break;
        case WM_LBUTTONDOWN:
            if (index < 0) {
                LRESULT r = DefSubclassProc(hwnd, message, wParam, lParam);
                SendMessageW(hwnd, EM_SETSEL, 0, -1);
                return r;
            }
            break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

HWND CreateControl(const wchar_t* className, const wchar_t* text, DWORD style, int id,
                   HINSTANCE instance) {
    return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                           g_app->hwnd, (HMENU)(INT_PTR)id, instance, nullptr);
}

void CreateControls(HINSTANCE instance) {
    g_app->fileBtn =
        CreateControl(L"BUTTON", L"选择文件", WS_TABSTOP | BS_OWNERDRAW, kIdFileButton, instance);
    g_app->pathEdit = CreateControl(L"EDIT", L"", WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                    kIdPathEdit, instance);
    g_app->pathCopy =
        CreateControl(L"BUTTON", L"复制", WS_TABSTOP | BS_OWNERDRAW, kIdPathCopy, instance);
    g_app->pinBtn =
        CreateControl(L"BUTTON", L"置顶", WS_TABSTOP | BS_OWNERDRAW, kIdPinButton, instance);

    SetWindowSubclass(g_app->fileBtn, HoverSubclass, 1, 0);
    SetWindowSubclass(g_app->pathCopy, HoverSubclass, 2, 0);
    SetWindowSubclass(g_app->pinBtn, HoverSubclass, 3, 0);
    SetWindowSubclass(g_app->pathEdit, EditSubclass, 4, (DWORD_PTR)-1);

    for (size_t i = 0; i < g_app->algos.size(); ++i) {
        int base = kIdHashBase + (int)i * 2;
        HWND edit = CreateControl(L"EDIT", L"", WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                  base, instance);
        HWND copy = CreateControl(L"BUTTON", L"复制", WS_TABSTOP | BS_OWNERDRAW, base + 1,
                                  instance);
        SetWindowSubclass(edit, EditSubclass, 100 + (UINT_PTR)i, (DWORD_PTR)i);
        SetWindowSubclass(copy, HoverSubclass, 200 + (UINT_PTR)i, 0);
        g_app->edits.push_back(edit);
        g_app->copies.push_back(copy);
    }
    ApplyFonts();
}

bool PickFile(std::wstring& outPath) {
    wchar_t buffer[32768] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_app->hwnd;
    ofn.lpstrFilter = L"所有文件\0*.*\0\0";
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = 32768;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    outPath = buffer;
    return true;
}

void StartHash(const std::wstring& path) {
    if (g_app->job) g_app->job->Cancel();
    g_app->generation++;
    g_app->computing = true;
    g_app->percent = 0;
    g_app->speed = 0;
    g_app->lastBytes = 0;
    g_app->lastTick = GetTickCount64();
    g_app->startTick = g_app->lastTick;

    SetWindowTextW(g_app->pathEdit, path.c_str());
    SendMessageW(g_app->pathEdit, EM_SETSEL, 0, 0);
    for (HWND edit : g_app->edits) {
        SetWindowTextW(edit, L"");
        SendMessageW(edit, EM_SETSEL, 0, 0);
    }
    SetStatus(L"正在计算…");

    if (g_app->algos.empty()) {
        g_app->computing = false;
        SetStatus(L"配置中没有可用算法", true);
        return;
    }

    auto job = std::make_shared<ComputeJob>(path, g_app->algos, g_app->config.bufferKb);
    g_app->job = job;
    UINT generation = g_app->generation;
    HWND hwnd = g_app->hwnd;
    std::thread([job, hwnd, generation]() { job->Run(hwnd, generation); }).detach();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void CancelCurrent() {
    if (!g_app->computing) return;
    if (g_app->job) g_app->job->Cancel();
    g_app->generation++;
    g_app->computing = false;
    g_app->percent = 0;
    SetStatus(L"已取消", false, 2200);
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void SaveWindowState() {
    if (!g_app->hwnd || IsIconic(g_app->hwnd)) return;
    RECT wr = {};
    RECT cr = {};
    GetWindowRect(g_app->hwnd, &wr);
    GetClientRect(g_app->hwnd, &cr);
    std::wstring ini = g_app->iniPath;
    auto write = [&](const wchar_t* key, const std::wstring& value) {
        WritePrivateProfileStringW(L"ui", key, value.c_str(), ini.c_str());
    };
    write(L"x", std::to_wstring(wr.left));
    write(L"y", std::to_wstring(wr.top));
    write(L"width", std::to_wstring(MulDiv(cr.right, 96, g_app->dpi)));
    write(L"topmost", g_app->topmost ? L"1" : L"0");
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCCREATE:
            g_app->hwnd = hwnd;
            break;

        case WM_CREATE:
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (g_app->uiReady) PaintTo(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_PRINTCLIENT:
            if (g_app->uiReady && lParam & PRF_CLIENT) PaintTo((HDC)wParam);
            return 0;

        case WM_SIZE:
            if (g_app->uiReady && wParam != SIZE_MINIMIZED) Relayout();
            return 0;

        case WM_GETMINMAXINFO: {
            if (g_app->fixedWindowH <= 0) break;
            MINMAXINFO* info = (MINMAXINFO*)lParam;
            info->ptMinTrackSize.y = info->ptMaxTrackSize.y = g_app->fixedWindowH;
            if (g_app->fixedMinW > 0) info->ptMinTrackSize.x = g_app->fixedMinW;
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)wParam;
            SetTextColor(dc, g_app->theme.text);
            SetBkColor(dc, g_app->theme.field);
            return (LRESULT)g_app->theme.fieldBrush;
        }

        case WM_DRAWITEM: {
            const DRAWITEMSTRUCT* item = (const DRAWITEMSTRUCT*)lParam;
            if (item && item->CtlType == ODT_BUTTON) {
                DrawOwnerButton(item);
                return TRUE;
            }
            break;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == kCmdOpen) {
                std::wstring path;
                if (PickFile(path)) StartHash(path);
                return 0;
            }
            if (id == kIdFileButton) {
                std::wstring path;
                if (PickFile(path)) StartHash(path);
                return 0;
            }
            if (id == kIdPathCopy) {
                CopyTextToClipboard(hwnd, GetControlText(g_app->pathEdit));
                SetStatus(L"已复制路径", false, 1600);
                return 0;
            }
            if (id == kIdPinButton) {
                g_app->topmost = !g_app->topmost;
                ApplyTopmost(hwnd);
                InvalidateRect(g_app->pinBtn, nullptr, FALSE);
                WritePrivateProfileStringW(L"ui", L"topmost", g_app->topmost ? L"1" : L"0",
                                           g_app->iniPath.c_str());
                SetStatus(g_app->topmost ? L"窗口已置顶" : L"已取消置顶", false, 1600);
                return 0;
            }
            if (id >= kIdHashBase) {
                int offset = id - kIdHashBase;
                int index = offset / 2;
                if ((offset % 2) == 1 && index >= 0 && (size_t)index < g_app->edits.size()) {
                    CopyTextToClipboard(hwnd, GetControlText(g_app->edits[(size_t)index]));
                    SetStatus(L"已复制 " + g_app->algos[(size_t)index].label, false, 1600);
                }
                return 0;
            }
            break;
        }

        case WM_LBUTTONDBLCLK: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            for (size_t i = 0; i < g_app->layout.labels.size(); ++i) {
                if (PtInRect(&g_app->layout.labels[i], pt)) {
                    CopyTextToClipboard(hwnd, GetControlText(g_app->edits[i]));
                    SetStatus(L"已复制 " + g_app->algos[i].label, false, 1600);
                    return 0;
                }
            }
            break;
        }

        case WM_DROPFILES: {
            HDROP drop = (HDROP)wParam;
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            UINT pathLen = count > 0 ? DragQueryFileW(drop, 0, nullptr, 0) : 0;
            if (pathLen > 0) {
                std::wstring path((size_t)pathLen + 1, L'\0');
                DragQueryFileW(drop, 0, path.data(), pathLen + 1);
                path.resize(pathLen);
                DragFinish(drop);
                RestoreFromTray();
                StartHash(path);
                return 0;
            }
            DragFinish(drop);
            return 0;
        }

        case kMsgProgress:
            if ((UINT)lParam == g_app->generation) {
                g_app->percent = (int)wParam;
                InvalidateProgress();
                InvalidateStatus();
            }
            return 0;

        case kMsgDone: {
            if ((UINT)lParam != g_app->generation || !g_app->job) return 0;
            g_app->computing = false;
            const auto& job = g_app->job;
            if (!job->Error().empty()) {
                g_app->percent = 0;
                SetStatus(job->Error(), true);
            } else {
                const auto& results = job->Results();
                for (size_t i = 0; i < g_app->edits.size() && i < results.size(); ++i) {
                    SetWindowTextW(g_app->edits[i], results[i].c_str());
                    SendMessageW(g_app->edits[i], EM_SETSEL, 0, 0);
                }
                g_app->percent = 100;
                double seconds = (GetTickCount64() - g_app->startTick) / 1000.0;
                if (seconds < 0.05) seconds = 0.05;
                double mb = (double)job->Done() / 1048576.0;
                wchar_t buf[200];
                swprintf_s(buf, L"完成 · %.1f MB · %.1f 秒 · %.1f MB/s", mb, seconds, mb / seconds);
                SetStatus(buf);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case kMsgTray: {
            switch (LOWORD(lParam)) {
                case WM_LBUTTONUP:
                case WM_LBUTTONDBLCLK:
                    RestoreFromTray();
                    break;
                case WM_RBUTTONUP:
                    ShowTrayMenu();
                    break;
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kTimerTick) {
                ULONGLONG now = GetTickCount64();
                if (g_app->computing && g_app->job) {
                    uint64_t done = g_app->job->Done();
                    uint64_t total = g_app->job->Total();
                    if (now - g_app->lastTick >= 150) {
                        double inst = (double)(done - g_app->lastBytes) * 1000.0 /
                                      (double)std::max<ULONGLONG>(now - g_app->lastTick, 1);
                        g_app->speed = g_app->speed <= 0 ? inst : g_app->speed * 0.7 + inst * 0.3;
                        g_app->lastBytes = done;
                        g_app->lastTick = now;
                    }
                    if (total) {
                        g_app->percent = (int)(done * 100 / total);
                    }
                    wchar_t buf[220];
                    if (total) {
                        double eta = g_app->speed > 1.0
                                         ? (double)(total - done) / g_app->speed
                                         : 0.0;
                        swprintf_s(buf, L"计算中 %d%% · %.1f MB/s · 剩余 %.0f 秒 · %.1f / %.1f MB",
                                   g_app->percent, g_app->speed / 1048576.0, eta,
                                   (double)done / 1048576.0, (double)total / 1048576.0);
                    } else {
                        swprintf_s(buf, L"计算中 · %.1f MB", (double)done / 1048576.0);
                    }
                    if (g_app->statusClearTick == 0) SetStatus(buf);
                    InvalidateProgress();
                    InvalidateStatus();
                } else if (g_app->statusClearTick && now >= g_app->statusClearTick) {
                    g_app->status.clear();
                    g_app->statusClearTick = 0;
                    InvalidateStatus();
                }
            }
            return 0;

        case WM_SETTINGCHANGE:
            if (g_app->config.theme == 0 && lParam &&
                wcscmp((const wchar_t*)lParam, L"ImmersiveColorSet") == 0) {
                ApplyTheme();
            }
            return 0;

        case WM_DPICHANGED: {
            g_app->dpi = HIWORD(wParam);
            DeleteFonts();
            CreateFonts();
            ApplyFonts();
            FitWindow(true);
            Relayout();
            RECT* suggested = (RECT*)lParam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_MINIMIZE && g_app->config.minimizeToTray) {
                HideToTray();
                return 0;
            }
            break;

        case WM_CLOSE:
            SaveWindowState();
            if (g_app->job) g_app->job->Cancel();
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerTick);
            RemoveTrayIcon();
            if (g_app->dropTarget) {
                RevokeDragDrop(hwnd);
                g_app->dropTarget->Release();
                g_app->dropTarget = nullptr;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr,
                                   nullptr);
    std::string out((size_t)size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size, nullptr,
                        nullptr);
    return out;
}

int RunCli(const Config& config, const std::wstring& file) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == nullptr || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              0, nullptr);
        }
    }
    auto emit = [out](const std::string& line) {
        if (out == nullptr || out == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(out, line.data(), (DWORD)line.size(), &written, nullptr);
    };

    std::vector<AlgoDef> algos = ResolveAlgos(config.hashList);
    std::vector<std::wstring> results;
    std::wstring error;
    uint64_t bytes = 0;
    bool ok = ComputeFile(file, algos, config.bufferKb, results, error, bytes, nullptr, nullptr,
                          nullptr, nullptr, 0);
    if (ok) {
        for (size_t i = 0; i < algos.size() && i < results.size(); ++i) {
            emit(ToUtf8(algos[i].label) + "\t" + ToUtf8(results[i]) + "\r\n");
        }
        emit("# bytes=" + std::to_string(bytes) + "\r\n");
    } else {
        emit("# error=" + ToUtf8(error) + "\r\n");
    }
    return ok ? 0 : 1;
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    AppState state;
    g_app = &state;
    state.iniPath = GetExeDir() + L"\\hash_tool.ini";
    state.config = LoadConfig(state.iniPath);

    if (argc >= 2 && _wcsicmp(argv[1], L"--cli") == 0) {
        int code = 2;
        if (argc >= 3) code = RunCli(state.config, argv[2]);
        else if (HANDLE h = GetStdHandle(STD_ERROR_HANDLE); h && h != INVALID_HANDLE_VALUE) {
            const char usage[] = "usage: HashTool.exe --cli <file>\r\n";
            DWORD written = 0;
            WriteFile(h, usage, sizeof(usage) - 1, &written, nullptr);
        }
        LocalFree(argv);
        return code;
    }
    LocalFree(argv);

    WriteDefaultConfigIfMissing(state.iniPath);
    state.algos = ResolveAlgos(state.config.hashList);
    state.topmost = state.config.topmost;
    state.width96 = state.config.width;

    GdiplusStartupInput gdiInput;
    if (GdiplusStartup(&state.gdiToken, &gdiInput, nullptr) != Ok) return 1;
    OleInitialize(nullptr);

    HICON icon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    HICON iconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                     0);
    state.icon = icon;
    state.iconSm = iconSm;
    state.trayIcon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    wc.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = iconSm ? iconSm : wc.hIcon;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME;
    HWND hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, style, CW_USEDEFAULT, CW_USEDEFAULT,
                                600, 400, nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    state.dpi = GetDpiForWindow(hwnd);
    if (state.dpi <= 0) state.dpi = 96;
    CreateFonts();
    BuildTheme();
    ApplyDwm();

    CreateControls(instance);
    state.uiReady = true;
    FitWindow(false);
    ComputeLayout();
    ApplyLayout();

    RECT wr = {};
    GetWindowRect(hwnd, &wr);
    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int x = 0;
    int y = 0;
    if (state.config.hasPos) {
        x = state.config.x;
        y = state.config.y;
    } else {
        RECT work = {};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + ((work.right - work.left) - winW) / 2;
        y = work.top + ((work.bottom - work.top) - winH) / 2;
    }
    MONITORINFO mi = {sizeof(mi)};
    HMONITOR monitor = MonitorFromPoint({x + winW / 2, y + 30}, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(monitor, &mi)) {
        if (x < mi.rcWork.left) x = mi.rcWork.left;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
        if (x + winW > mi.rcWork.right) x = mi.rcWork.right - winW;
        if (y + winH > mi.rcWork.bottom) y = mi.rcWork.bottom - winH;
    }
    SetWindowPos(hwnd, nullptr, x, y, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);

    if (state.topmost) ApplyTopmost(hwnd);

    auto* target = new FileDropTarget(hwnd);
    if (SUCCEEDED(RegisterDragDrop(hwnd, target))) state.dropTarget = target;
    else target->Release();
    DragAcceptFiles(hwnd, TRUE);
    AddTrayIcon();

    ACCEL accelEntry = {FVIRTKEY | FCONTROL, 'O', kCmdOpen};
    state.accel = CreateAcceleratorTableW(&accelEntry, 1);

    SetTimer(hwnd, kTimerTick, 120, nullptr);

    if (state.config.fadeIn) {
        AnimateWindow(hwnd, 140, AW_BLEND | AW_ACTIVATE);
    } else {
        ShowWindow(hwnd, SW_SHOW);
    }
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (g_app->computing && msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            CancelCurrent();
            continue;
        }
        if (!TranslateAcceleratorW(hwnd, state.accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (state.job) state.job->Cancel();
    if (state.dropTarget) {
        RevokeDragDrop(hwnd);
        state.dropTarget->Release();
        state.dropTarget = nullptr;
    }
    if (state.accel) DestroyAcceleratorTable(state.accel);
    if (g_app->theme.fieldBrush) DeleteObject(g_app->theme.fieldBrush);
    if (g_app->theme.bgBrush) DeleteObject(g_app->theme.bgBrush);
    DeleteFonts();
    if (state.icon) DestroyIcon(state.icon);
    if (state.iconSm) DestroyIcon(state.iconSm);
    if (state.trayIcon) DestroyIcon(state.trayIcon);
    OleUninitialize();
    GdiplusShutdown(state.gdiToken);
    return 0;
}
