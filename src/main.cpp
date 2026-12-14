#include <windows.h>
#include <windowsx.h>

#include <commdlg.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <ole2.h>
#include <shellapi.h>

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "hash.h"
#include "text_util.h"
#include "worker.h"

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef NIN_SELECT
#define NIN_SELECT (WM_USER + 0)
#endif
#ifndef NIN_KEYSELECT
#define NIN_KEYSELECT (WM_USER + 1)
#endif
#ifndef NIF_SHOWTIP
#define NIF_SHOWTIP 0x00000080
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
};
const UINT kTimerTick = 1;
const wchar_t kSliverClass[] = L"QingyuHashSliver";
const int kEdgeLeft = 1;
const int kEdgeRight = 2;

enum HitKind {
    kNone = 0,
    kClose,
    kMin,
    kPin,
    kSettings,
    kBack,
    kRename,
    kCopy,
    kSwitch,
    kTheme,
    kStepMinus,
    kStepPlus,
    kUndo,
    kReset,
};
const int kGlyphCheck = 100;

struct Theme {
    COLORREF bg, field, border, text, muted, accent, accentHover, accentText, error;
    COLORREF chips[4];
};

struct UiLayout {
    int width = 0;
    int height = 0;
    RECT header{};
    RECT contentClip{};
    RECT logo{};
    RECT iconClose{}, iconMin{}, iconPin{}, iconSettings{}, iconBack{};
    RECT progress{}, statusRow{};
    std::vector<RECT> rows, renameBtns, copyBtns;
    RECT footer{}, undoBtn{}, resetBtn{};
    RECT sectionAppearance{}, sectionBehavior{}, sectionAlgorithms{};
    RECT themeRow{}, themeAuto{}, themeDark{}, themeLight{};
    RECT undoRow{}, undoMinus{}, undoPlus{};
    RECT sliverWRow{}, sliverWMinus{}, sliverWPlus{};
    RECT sliverHRow{}, sliverHMinus{}, sliverHPlus{};
    std::vector<RECT> switchRows, switches;
};

struct SettingItem {
    AlgoDef def;
    bool on = false;
};

struct Hit {
    int kind = kNone;
    int index = -1;
};

struct AppState {
    HWND hwnd = nullptr;
    Config config;
    Theme theme;
    UiLayout layout;
    std::vector<AlgoDef> algos;
    std::vector<std::wstring> results;
    std::vector<SettingItem> settings;
    bool settingsPage = false;
    std::wstring currentPath;
    uint64_t fileSize = 0;
    bool hasSize = false;

    int windowWidth96 = 420;
    bool dragging = false;
    bool dragMoved = false;
    POINT dragStartPoint{};
    RECT dragStartRect{};
    bool edgeCollapsed = false;
    bool edgeSession = false;
    bool dialogOpen = false;
    bool windowActive = true;
    bool suppressNextUp = false;
    int scrollOffset = 0;
    int scrollMax = 0;
    int edgeSide = 0;
    RECT edgeRestoreRect{};
    RECT edgeWork{};
    HWND sliver = nullptr;
    IDropTarget* sliverDrop = nullptr;
    bool sliverHover = false;
    bool sliverWide = false;
    bool sliverTracking = false;

    HFONT fontUi = nullptr;
    HFONT fontTitle = nullptr;
    HFONT fontLabel = nullptr;
    HFONT fontMono = nullptr;
    int dpi = 96;

    std::wstring iniPath;
    std::shared_ptr<ComputeJob> job;
    UINT generation = 0;
    UINT taskbarCreatedMsg = 0;
    bool computing = false;
    int percent = 0;
    double speed = 0;
    uint64_t lastBytes = 0;
    ULONGLONG lastTick = 0;
    ULONGLONG startTick = 0;

    std::wstring baseStatus;
    bool baseError = false;
    std::wstring transient;
    bool transientError = false;
    ULONGLONG transientUntil = 0;

    std::wstring undoOld, undoNew;
    ULONGLONG undoUntil = 0;
    int copyFlashRow = -1;
    ULONGLONG copyFlashUntil = 0;

    int hoverRow = -1;
    int hoverKind = kNone;
    int hoverIndex = -1;
    bool trackingMouse = false;

    bool dragHot = false;
    IDropTarget* dropTarget = nullptr;
    HICON icon = nullptr, iconSm = nullptr, trayIcon = nullptr;
    bool trayAdded = false;
    bool trayHinted = false;
    HACCEL accel = nullptr;
    bool topmost = false;
    bool uiReady = false;
    ULONG_PTR gdiToken = 0;
};

AppState* g_app = nullptr;

void PositionSliver();
void AddTrayIcon();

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

bool PtIn(const RECT& r, POINT pt) {
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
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

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (SetClipboardData(CF_UNICODETEXT, mem)) {
                ok = true;
                mem = nullptr;
            }
        }
        if (mem) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

std::wstring BaseName(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring FormatSize(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes >= 1024ull * 1024 * 1024) {
        swprintf_s(buf, L"%.2f GB", bytes / (1024.0 * 1024 * 1024));
    } else if (bytes >= 1024ull * 1024) {
        swprintf_s(buf, L"%.1f MB", bytes / (1024.0 * 1024));
    } else if (bytes >= 1024ull) {
        swprintf_s(buf, L"%.1f KB", bytes / 1024.0);
    } else {
        swprintf_s(buf, L"%llu B", (unsigned long long)bytes);
    }
    return buf;
}

void BuildTheme() {
    Theme t;
    bool dark;
    if (g_app->config.theme == 1) dark = true;
    else if (g_app->config.theme == 2) dark = false;
    else dark = SystemUsesDark();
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
    t.accentText = RGB(255, 255, 255);
    t.chips[0] = RGB(127, 184, 232);
    t.chips[1] = RGB(143, 211, 182);
    t.chips[2] = RGB(185, 166, 224);
    t.chips[3] = RGB(232, 206, 134);
    g_app->theme = t;
}

void ApplyWindowChrome() {
    if (!g_app->hwnd) return;
    int corner = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(g_app->hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    COLORREF border = MixColor(g_app->theme.border, g_app->theme.bg, 0.25);
    DwmSetWindowAttribute(g_app->hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

void ApplyTheme() {
    BuildTheme();
    ApplyWindowChrome();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
    if (g_app->sliver) InvalidateRect(g_app->sliver, nullptr, FALSE);
}

void CreateFonts() {
    auto make = [](int pt, int weight, const wchar_t* face) {
        return CreateFontW(-MulDiv(pt, g_app->dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };
    g_app->fontUi = make(9, FW_NORMAL, L"Microsoft YaHei UI");
    g_app->fontTitle = make(10, FW_SEMIBOLD, L"Microsoft YaHei UI");
    g_app->fontLabel = make(9, FW_SEMIBOLD, L"Microsoft YaHei UI");
    g_app->fontMono = CreateFontW(-MulDiv(10, g_app->dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                                  FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                                  L"Consolas");
}

void DeleteFonts() {
    if (g_app->fontUi) DeleteObject(g_app->fontUi);
    if (g_app->fontTitle) DeleteObject(g_app->fontTitle);
    if (g_app->fontLabel) DeleteObject(g_app->fontLabel);
    if (g_app->fontMono) DeleteObject(g_app->fontMono);
    g_app->fontUi = g_app->fontTitle = g_app->fontLabel = g_app->fontMono = nullptr;
}

void DrawTextGdi(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT rc,
                 UINT flags) {
    flags |= DT_NOPREFIX;
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), (int)text.size(), &rc, flags);
    SelectObject(dc, old);
}

struct Metrics {
    int pad, headerH, logoSize, logoTop, iconSz, iconTop, iconGap;
    int barTopGap, barH, statusGap, statusH, listGap;
    int rowH, footerGap, footerH, bottomPad;
};

Metrics GetMetrics() {
    Metrics m;
    m.pad = Scale(14);
    m.headerH = Scale(58);
    m.logoSize = Scale(30);
    m.logoTop = Scale(14);
    m.iconSz = Scale(26);
    m.iconTop = Scale(16);
    m.iconGap = Scale(6);
    m.barTopGap = Scale(8);
    m.barH = Scale(6);
    m.statusGap = Scale(6);
    m.statusH = Scale(18);
    m.listGap = Scale(8);
    m.rowH = Scale(38);
    m.footerGap = Scale(6);
    m.footerH = Scale(30);
    m.bottomPad = Scale(10);
    return m;
}

int DesiredHeight() {
    Metrics m = GetMetrics();
    int rowH = Scale(34);
    int secH = Scale(22);
    int h = m.headerH;
    if (!g_app->settingsPage) {
        h += m.barTopGap + m.barH + m.statusGap + m.statusH + m.listGap;
        h += (int)g_app->algos.size() * m.rowH;
    } else {
        h += m.listGap;
        h += 3 * secH;
        h += (4 + (int)g_app->settings.size()) * rowH;
    }
    h += m.footerGap + m.footerH + m.bottomPad;
    return h;
}

void ComputeLayout() {
    if (!g_app->hwnd) return;
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    Metrics m = GetMetrics();
    UiLayout L;
    L.width = rc.right;
    L.height = rc.bottom;

    L.header = {0, 0, rc.right, m.headerH};
    L.contentClip = {0, m.headerH, rc.right, rc.bottom};
    L.logo = {m.pad, m.logoTop, m.pad + m.logoSize, m.logoTop + m.logoSize};

    int s = m.iconSz;
    int x = rc.right - m.pad - s;
    int y = m.iconTop;
    L.iconClose = {x, y, x + s, y + s};
    x -= m.iconGap + s;
    L.iconMin = {x, y, x + s, y + s};
    x -= m.iconGap + s;
    if (!g_app->settingsPage) {
        L.iconPin = {x, y, x + s, y + s};
        x -= m.iconGap + s;
        L.iconSettings = {x, y, x + s, y + s};
        L.iconBack = {};
    } else {
        L.iconBack = {x, y, x + s, y + s};
        L.iconPin = {};
        L.iconSettings = {};
    }

    int contentTop = m.headerH - g_app->scrollOffset;
    if (!g_app->settingsPage) {
        L.progress = {m.pad, contentTop + m.barTopGap, rc.right - m.pad,
                      contentTop + m.barTopGap + m.barH};
        L.statusRow = {m.pad, L.progress.bottom + m.statusGap, rc.right - m.pad,
                       L.progress.bottom + m.statusGap + m.statusH};
        int yy = L.statusRow.bottom + m.listGap;
        int icon = Scale(24);
        int iconGap = Scale(4);
        for (size_t i = 0; i < g_app->algos.size(); ++i) {
            L.rows.push_back({m.pad - Scale(4), yy, rc.right - m.pad + Scale(4), yy + m.rowH});
            int iy = yy + (m.rowH - icon) / 2;
            int cx = rc.right - m.pad - icon;
            L.copyBtns.push_back({cx, iy, cx + icon, iy + icon});
            cx -= iconGap + icon;
            L.renameBtns.push_back({cx, iy, cx + icon, iy + icon});
            yy += m.rowH;
        }
        L.footer = {m.pad, yy + m.footerGap, rc.right - m.pad, yy + m.footerGap + m.footerH};
        L.undoBtn = {L.footer.right - Scale(54), L.footer.top + Scale(4),
                     L.footer.right - Scale(8), L.footer.bottom - Scale(4)};
    } else {
        int yy = contentTop + m.listGap;
        int rowH = Scale(34);
        int secH = Scale(22);
        int right = rc.right - m.pad;

        L.sectionAppearance = {m.pad, yy, right, yy + secH};
        yy += secH;
        L.themeRow = {m.pad - Scale(4), yy, right + Scale(4), yy + rowH};
        {
            int bw = Scale(46);
            int bh = Scale(24);
            int gap = Scale(6);
            int bx = right - bw;
            int by = yy + (rowH - bh) / 2;
            L.themeLight = {bx, by, bx + bw, by + bh};
            bx -= gap + bw;
            L.themeDark = {bx, by, bx + bw, by + bh};
            bx -= gap + bw;
            L.themeAuto = {bx, by, bx + bw, by + bh};
        }
        yy += rowH;

        L.sectionBehavior = {m.pad, yy, right, yy + secH};
        yy += secH;
        auto layoutStepper = [&](RECT& rowRc, RECT& minus, RECT& plus) {
            rowRc = {m.pad - Scale(4), yy, right + Scale(4), yy + rowH};
            int bw = Scale(24);
            int bh = Scale(24);
            int gap = Scale(8);
            int valueW = Scale(64);
            int bx = right - bw;
            int by = yy + (rowH - bh) / 2;
            plus = {bx, by, bx + bw, by + bh};
            int valueRight = bx - gap;
            int valueLeft = valueRight - valueW;
            int minusRight = valueLeft - gap;
            minus = {minusRight - bw, by, minusRight, by + bh};
            yy += rowH;
        };
        layoutStepper(L.undoRow, L.undoMinus, L.undoPlus);
        layoutStepper(L.sliverWRow, L.sliverWMinus, L.sliverWPlus);
        layoutStepper(L.sliverHRow, L.sliverHMinus, L.sliverHPlus);

        L.sectionAlgorithms = {m.pad, yy, right, yy + secH};
        yy += secH;
        int swW = Scale(34);
        int swH = Scale(20);
        for (size_t i = 0; i < g_app->settings.size(); ++i) {
            L.switchRows.push_back({m.pad - Scale(4), yy, right + Scale(4), yy + rowH});
            int sx = right - swW;
            int sy = yy + (rowH - swH) / 2;
            L.switches.push_back({sx, sy, sx + swW, sy + swH});
            yy += rowH;
        }
        L.footer = {m.pad, yy + m.footerGap, right, yy + m.footerGap + m.footerH};
        L.resetBtn = {L.footer.right - Scale(90), L.footer.top + Scale(2), L.footer.right,
                      L.footer.bottom - Scale(2)};
    }
    g_app->layout = L;
}

int WorkAreaMaxHeight() {
    if (!g_app->hwnd) return 0;
    MONITORINFO mi = {sizeof(mi)};
    HMONITOR mon = MonitorFromWindow(g_app->hwnd, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi)) return 0;
    int height = mi.rcWork.bottom - mi.rcWork.top;
    int margin = Scale(8);
    if (height > margin * 2) height -= margin;
    return height;
}

int TargetWindowHeight() {
    int desired = DesiredHeight();
    int maxHeight = WorkAreaMaxHeight();
    if (maxHeight > 0 && desired > maxHeight) return maxHeight;
    return desired;
}

void ClampScroll() {
    if (g_app->scrollOffset < 0) g_app->scrollOffset = 0;
    if (g_app->scrollOffset > g_app->scrollMax) g_app->scrollOffset = g_app->scrollMax;
}

void ResizeToContent() {
    if (!g_app->hwnd) return;
    int width = Scale(g_app->windowWidth96);
    int desired = DesiredHeight();
    int height = TargetWindowHeight();
    g_app->scrollMax = desired > height ? desired - height : 0;
    ClampScroll();
    SetWindowPos(g_app->hwnd, nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ComputeLayout();
}

void SetTransient(const std::wstring& text, bool error = false, UINT ms = 1600) {
    g_app->transient = text;
    g_app->transientError = error;
    g_app->transientUntil = GetTickCount64() + ms;
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void ClearTransient() {
    g_app->transient.clear();
    g_app->transientError = false;
    g_app->transientUntil = 0;
}

bool UndoActive() {
    return !g_app->undoOld.empty() && GetTickCount64() < g_app->undoUntil;
}

void BuildSettingsList() {
    static const wchar_t* kOrder[] = {L"xxh",  L"xxh_32", L"xxh3",   L"xxh3_64", L"md5",
                                      L"sha1", L"sha256", L"sha384", L"sha512",  L"sm3"};
    g_app->settings.clear();
    auto add = [&](const AlgoDef& def) {
        for (const auto& existing : g_app->settings) {
            if (existing.def.name == def.name) return;
        }
        bool on = false;
        for (const auto& a : g_app->algos) {
            if (a.name == def.name) {
                on = true;
                break;
            }
        }
        SettingItem item;
        item.def = def;
        item.on = on;
        g_app->settings.push_back(item);
    };
    for (const wchar_t* name : kOrder) {
        for (const auto& d : AllAlgoDefs()) {
            if (d.name == name) {
                add(d);
                break;
            }
        }
    }
    for (const auto& d : AllAlgoDefs()) add(d);
}

bool SettingEnabled(const std::wstring& name) {
    for (const auto& item : g_app->settings) {
        if (item.def.name == name) return item.on;
    }
    return false;
}

void ApplySettingsFromItems() {
    std::vector<std::wstring> names;
    for (const auto& algo : g_app->algos) {
        if (SettingEnabled(algo.name)) names.push_back(algo.name);
    }
    for (const auto& item : g_app->settings) {
        if (!item.on) continue;
        bool present = false;
        for (const auto& name : names) {
            if (name == item.def.name) {
                present = true;
                break;
            }
        }
        if (!present) names.push_back(item.def.name);
    }

    std::wstring list;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) list += L',';
        list += names[i];
    }
    WritePrivateProfileStringW(L"hash", L"list", list.c_str(), g_app->iniPath.c_str());
    g_app->config.hashList = names;

    std::vector<std::wstring> oldResults = g_app->results;
    std::vector<AlgoDef> oldAlgos = g_app->algos;
    g_app->algos = ResolveAlgos(names);
    std::vector<std::wstring> next(g_app->algos.size());
    if (!g_app->computing) {
        for (size_t i = 0; i < g_app->algos.size(); ++i) {
            for (size_t j = 0; j < oldAlgos.size() && j < oldResults.size(); ++j) {
                if (oldAlgos[j].name == g_app->algos[i].name) {
                    next[i] = oldResults[j];
                    break;
                }
            }
        }
    }
    g_app->results = next;
    if (g_app->computing) {
        if (g_app->job) g_app->job->Cancel();
        g_app->generation++;
        g_app->computing = false;
        g_app->percent = 0;
    }
    g_app->baseStatus = L"设置已更新 · 下次计算生效";
    g_app->baseError = false;
    ClearTransient();
    if (!g_app->settingsPage) ResizeToContent();
    ComputeLayout();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void EnterSettings() {
    BuildSettingsList();
    g_app->settingsPage = true;
    g_app->hoverKind = kNone;
    g_app->hoverIndex = -1;
    g_app->hoverRow = -1;
    g_app->scrollOffset = 0;
    ResizeToContent();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void LeaveSettings() {
    g_app->settingsPage = false;
    g_app->hoverKind = kNone;
    g_app->hoverIndex = -1;
    g_app->hoverRow = -1;
    g_app->scrollOffset = 0;
    ResizeToContent();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void ToggleSetting(int index) {
    if (index < 0 || index >= (int)g_app->settings.size()) return;
    bool next = !g_app->settings[(size_t)index].on;
    if (!next) {
        int count = 0;
        for (const auto& item : g_app->settings) {
            if (item.on) ++count;
        }
        if (count <= 1) {
            SetTransient(L"至少保留一个算法", true, 1800);
            return;
        }
    }
    g_app->settings[(size_t)index].on = next;
    ApplySettingsFromItems();
}

void ResetSettings() {
    g_app->config.theme = 0;
    g_app->config.undoSeconds = 5;
    g_app->config.sliverW = 8;
    g_app->config.sliverH = 80;
    WritePrivateProfileStringW(L"ui", L"theme", L"auto", g_app->iniPath.c_str());
    WritePrivateProfileStringW(L"ui", L"undo_seconds", L"5", g_app->iniPath.c_str());
    WritePrivateProfileStringW(L"ui", L"sliver_w", L"8", g_app->iniPath.c_str());
    WritePrivateProfileStringW(L"ui", L"sliver_h", L"80", g_app->iniPath.c_str());
    ApplyTheme();
    static const wchar_t* kDefault[] = {L"xxh", L"xxh3", L"md5", L"sha1"};
    for (auto& item : g_app->settings) {
        item.on = false;
        for (const wchar_t* name : kDefault) {
            if (item.def.name == name) {
                item.on = true;
                break;
            }
        }
    }
    ApplySettingsFromItems();
    if (g_app->sliver) PositionSliver();
}

void SetThemeChoice(int index) {
    if (index < 0 || index > 2) return;
    static const wchar_t* kNames[] = {L"auto", L"dark", L"light"};
    g_app->config.theme = index;
    WritePrivateProfileStringW(L"ui", L"theme", kNames[index], g_app->iniPath.c_str());
    ApplyTheme();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void StepSetting(int index, int dir) {
    wchar_t buf[16] = {};
    if (index == 0) {
        int value = g_app->config.undoSeconds + dir;
        if (value < 2) value = 2;
        if (value > 30) value = 30;
        g_app->config.undoSeconds = value;
        swprintf_s(buf, L"%d", value);
        WritePrivateProfileStringW(L"ui", L"undo_seconds", buf, g_app->iniPath.c_str());
    } else if (index == 1) {
        int value = g_app->config.sliverW + dir * 2;
        if (value < 6) value = 6;
        if (value > 16) value = 16;
        g_app->config.sliverW = value;
        swprintf_s(buf, L"%d", value);
        WritePrivateProfileStringW(L"ui", L"sliver_w", buf, g_app->iniPath.c_str());
        if (g_app->sliver) PositionSliver();
    } else if (index == 2) {
        int value = g_app->config.sliverH + dir * 10;
        if (value < 60) value = 60;
        if (value > 240) value = 240;
        g_app->config.sliverH = value;
        swprintf_s(buf, L"%d", value);
        WritePrivateProfileStringW(L"ui", L"sliver_h", buf, g_app->iniPath.c_str());
        if (g_app->sliver) PositionSliver();
    }
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

int CountEnabled() {
    int count = 0;
    for (const auto& item : g_app->settings) {
        if (item.on) ++count;
    }
    return count;
}

std::wstring BuildHashPath(const std::wstring& path, const std::wstring& hash) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? L"" : path.substr(0, slash + 1);
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    std::wstring ext;
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) ext = name.substr(dot);
    return dir + hash + ext;
}

void CopyRow(int index) {
    if (index < 0 || index >= (int)g_app->results.size()) return;
    const std::wstring& value = g_app->results[(size_t)index];
    if (value.empty()) {
        SetTransient(L"该算法尚无结果", true, 1600);
        return;
    }
    if (!CopyTextToClipboard(g_app->hwnd, value)) {
        SetTransient(L"复制失败（剪贴板被占用）", true, 2000);
        return;
    }
    g_app->copyFlashRow = index;
    g_app->copyFlashUntil = GetTickCount64() + 1200;
    SetTransient(L"已复制 " + g_app->algos[(size_t)index].label, false, 1500);
}

void UndoRename() {
    if (g_app->undoOld.empty() || GetTickCount64() > g_app->undoUntil) return;
    if (GetFileAttributesW(g_app->undoOld.c_str()) != INVALID_FILE_ATTRIBUTES) {
        SetTransient(L"原文件名已被占用，无法撤销", true, 2200);
        return;
    }
    if (!MoveFileW(g_app->undoNew.c_str(), g_app->undoOld.c_str())) {
        SetTransient(L"撤销失败: " + textutil::FormatWinError(GetLastError()), true, 2400);
        return;
    }
    g_app->currentPath = g_app->undoOld;
    g_app->undoOld.clear();
    g_app->undoNew.clear();
    g_app->undoUntil = 0;
    SetTransient(L"已撤销重命名", false, 1600);
}

void RenameRow(int index) {
    if (index < 0 || index >= (int)g_app->results.size()) return;
    if (g_app->currentPath.empty()) {
        SetTransient(L"请先选择文件", true, 1600);
        return;
    }
    if (g_app->computing) {
        SetTransient(L"计算中无法重命名", true, 1600);
        return;
    }
    const std::wstring& hash = g_app->results[(size_t)index];
    if (hash.empty()) {
        SetTransient(L"该算法尚无结果", true, 1600);
        return;
    }
    std::wstring target = BuildHashPath(g_app->currentPath, hash);
    if (target == g_app->currentPath) {
        SetTransient(L"文件已是该名称", false, 1600);
        return;
    }
    if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES) {
        SetTransient(L"目标文件已存在，未重命名", true, 2200);
        return;
    }
    if (!MoveFileW(g_app->currentPath.c_str(), target.c_str())) {
        SetTransient(L"重命名失败: " + textutil::FormatWinError(GetLastError()), true, 2600);
        return;
    }
    g_app->undoOld = g_app->currentPath;
    g_app->undoNew = target;
    g_app->undoUntil =
        GetTickCount64() + (ULONGLONG)g_app->config.undoSeconds * 1000ull;
    g_app->currentPath = target;
    ClearTransient();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void QueryFileSize(const std::wstring& path) {
    g_app->fileSize = 0;
    g_app->hasSize = false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size = {};
    if (GetFileSizeEx(file, &size)) {
        g_app->fileSize = (uint64_t)size.QuadPart;
        g_app->hasSize = true;
    }
    CloseHandle(file);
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
    g_app->currentPath = path;
    g_app->results.assign(g_app->algos.size(), L"");
    g_app->undoOld.clear();
    g_app->undoNew.clear();
    g_app->undoUntil = 0;
    g_app->copyFlashRow = -1;
    g_app->copyFlashUntil = 0;
    ClearTransient();
    QueryFileSize(path);
    if (g_app->settingsPage) LeaveSettings();
    g_app->scrollOffset = 0;
    if (g_app->algos.empty()) {
        g_app->computing = false;
        g_app->baseStatus = L"没有启用的算法";
        g_app->baseError = true;
        InvalidateRect(g_app->hwnd, nullptr, FALSE);
        return;
    }
    g_app->baseStatus = L"正在计算…";
    g_app->baseError = false;
    auto job = std::make_shared<ComputeJob>(path, g_app->algos, g_app->config.bufferKb);
    g_app->job = job;
    UINT generation = g_app->generation;
    HWND hwnd = g_app->hwnd;
    try {
        std::thread([job, hwnd, generation]() { job->Run(hwnd, generation); }).detach();
    } catch (const std::exception&) {
        g_app->computing = false;
        g_app->baseStatus = L"无法创建计算线程";
        g_app->baseError = true;
    }
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void CancelCurrent() {
    if (!g_app->computing) return;
    if (g_app->job) g_app->job->Cancel();
    g_app->generation++;
    g_app->computing = false;
    g_app->percent = 0;
    g_app->results.assign(g_app->algos.size(), L"");
    g_app->baseStatus = L"已取消";
    g_app->baseError = false;
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void PersistEdgeState() {
    if (g_app->iniPath.empty()) return;
    int side = g_app->edgeSide;
    if (side != kEdgeLeft && side != kEdgeRight) side = kEdgeRight;
    g_app->config.edgeCollapsed = g_app->edgeCollapsed;
    g_app->config.edgeSide = side;
    WritePrivateProfileStringW(L"ui", L"edge", g_app->edgeCollapsed ? L"1" : L"0",
                               g_app->iniPath.c_str());
    WritePrivateProfileStringW(L"ui", L"edge_side", side == kEdgeLeft ? L"left" : L"right",
                               g_app->iniPath.c_str());
}

void SavePlacement() {
    if (!g_app->hwnd) return;
    PersistEdgeState();
    RECT wr = {};
    WINDOWPLACEMENT wp = {sizeof(wp)};
    if (GetWindowPlacement(g_app->hwnd, &wp)) {
        wr = wp.rcNormalPosition;
    } else {
        GetWindowRect(g_app->hwnd, &wr);
    }
    std::wstring ini = g_app->iniPath;
    auto write = [&](const wchar_t* key, const std::wstring& value) {
        WritePrivateProfileStringW(L"ui", key, value.c_str(), ini.c_str());
    };
    write(L"x", std::to_wstring(wr.left));
    write(L"y", std::to_wstring(wr.top));
    write(L"width", std::to_wstring(MulDiv(wr.right - wr.left, 96, g_app->dpi)));
    write(L"topmost", g_app->topmost ? L"1" : L"0");
}

void ApplyTopmost(HWND hwnd) {
    SetWindowPos(hwnd, g_app->topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void PositionSliver() {
    if (!g_app->edgeCollapsed || !g_app->sliver) return;
    int w = Scale(g_app->config.sliverW + (g_app->sliverWide ? 4 : 0));
    int h = Scale(g_app->config.sliverH);
    RECT rr = g_app->edgeRestoreRect;
    int y = rr.top + ((rr.bottom - rr.top) - h) / 2;
    int minY = g_app->edgeWork.top + Scale(8);
    int maxY = g_app->edgeWork.bottom - Scale(8) - h;
    if (y < minY) y = minY;
    if (y > maxY) y = maxY;
    int x = g_app->edgeSide == kEdgeLeft ? g_app->edgeWork.left : g_app->edgeWork.right - w;
    SetWindowPos(g_app->sliver, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    HRGN region = CreateRoundRectRgn(0, 0, w + 1, h + 1, Scale(8), Scale(8));
    SetWindowRgn(g_app->sliver, region, TRUE);
}

void PaintSliver(HDC hdc) {
    RECT rc = {};
    GetClientRect(g_app->sliver, &rc);
    int w = rc.right;
    int h = rc.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        COLORREF color =
            (g_app->sliverHover || g_app->dragHot) ? g_app->theme.accentHover : g_app->theme.accent;
        SolidBrush bg(Gc(color));
        g.FillRectangle(&bg, 0, 0, w, h);
        SolidBrush dot(Gc(g_app->theme.accentText));
        float cx = w / 2.0f;
        float r = (float)Scale(2);
        for (int i = -1; i <= 1; ++i) {
            float cy = h / 2.0f + i * (float)Scale(10);
            g.FillEllipse(&dot, cx - r, cy - r, r * 2, r * 2);
        }
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void RestoreFromEdge() {
    if (!g_app->edgeCollapsed) return;
    g_app->edgeCollapsed = false;
    g_app->edgeSession = true;
    g_app->windowActive = true;
    PersistEdgeState();
    g_app->sliverHover = false;
    g_app->sliverWide = false;
    ShowWindow(g_app->sliver, SW_HIDE);
    RECT r = g_app->edgeRestoreRect;
    MONITORINFO mi = {sizeof(mi)};
    HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(mon, &mi)) {
        int w = r.right - r.left;
        int h = r.bottom - r.top;
        if (r.left < mi.rcWork.left) r.left = mi.rcWork.left;
        if (r.top < mi.rcWork.top) r.top = mi.rcWork.top;
        if (r.left + w > mi.rcWork.right) r.left = mi.rcWork.right - w;
        if (r.top + h > mi.rcWork.bottom) r.top = mi.rcWork.bottom - h;
        r.right = r.left + w;
        r.bottom = r.top + h;
    }
    SetWindowPos(g_app->hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(g_app->hwnd, SW_SHOW);
    SetForegroundWindow(g_app->hwnd);
    RECT cr = {};
    GetClientRect(g_app->hwnd, &cr);
    g_app->windowWidth96 = MulDiv(cr.right, 96, g_app->dpi);
    g_app->scrollOffset = 0;
    ResizeToContent();
    ComputeLayout();
    InvalidateRect(g_app->hwnd, nullptr, FALSE);
}

void CollapseToEdge() {
    g_app->edgeCollapsed = true;
    g_app->edgeSession = false;
    g_app->windowActive = false;
    g_app->sliverHover = false;
    g_app->sliverWide = false;
    PersistEdgeState();
    ShowWindow(g_app->hwnd, SW_HIDE);
    PositionSliver();
    ShowWindow(g_app->sliver, SW_SHOWNA);
}

void CollapseEdgeSession() {
    if (!g_app->edgeSession || g_app->edgeCollapsed || !g_app->hwnd) return;
    if (g_app->computing) return;
    RECT wr = {};
    GetWindowRect(g_app->hwnd, &wr);
    HMONITOR mon = MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return;
    int side = g_app->edgeSide;
    if (side != kEdgeLeft && side != kEdgeRight) {
        int distLeft = wr.left - mi.rcWork.left;
        int distRight = mi.rcWork.right - wr.right;
        side = distLeft <= distRight ? kEdgeLeft : kEdgeRight;
    }
    g_app->edgeSide = side;
    g_app->edgeWork = mi.rcWork;
    g_app->edgeRestoreRect = wr;
    CollapseToEdge();
}

void CheckEdgeCollapse() {
    if (g_app->edgeCollapsed || !g_app->hwnd) return;
    if (!IsWindowVisible(g_app->hwnd) || IsIconic(g_app->hwnd)) return;
    RECT wr = {};
    GetWindowRect(g_app->hwnd, &wr);
    HMONITOR mon = MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return;
    int threshold = Scale(6);
    int side = 0;
    if (wr.left <= mi.rcWork.left + threshold) side = kEdgeLeft;
    else if (wr.right >= mi.rcWork.right - threshold) side = kEdgeRight;
    if (!side) {
        g_app->edgeSession = false;
        return;
    }
    g_app->edgeRestoreRect = wr;
    g_app->edgeWork = mi.rcWork;
    g_app->edgeSide = side;
    CollapseToEdge();
}

LRESULT CALLBACK SliverProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            PaintSliver(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE:
            if (!g_app->sliverTracking) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                g_app->sliverTracking = true;
            }
            if (!g_app->sliverHover) {
                g_app->sliverHover = true;
                g_app->sliverWide = true;
                PositionSliver();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return 0;
        case WM_MOUSELEAVE:
            g_app->sliverTracking = false;
            g_app->sliverHover = false;
            g_app->sliverWide = false;
            PositionSliver();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        case WM_DPICHANGED: {
            if (!g_app->edgeCollapsed) break;
            g_app->dpi = HIWORD(wParam);
            DeleteFonts();
            CreateFonts();
            MONITORINFO mi = {sizeof(mi)};
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            if (GetMonitorInfoW(mon, &mi)) g_app->edgeWork = mi.rcWork;
            PositionSliver();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP:
            RestoreFromEdge();
            return 0;
        case WM_DROPFILES: {
            HDROP drop = (HDROP)wParam;
            UINT len = DragQueryFileW(drop, 0, nullptr, 0);
            if (len > 0) {
                std::wstring path((size_t)len + 1, L'\0');
                DragQueryFileW(drop, 0, path.data(), len + 1);
                path.resize(len);
                DragFinish(drop);
                RestoreFromEdge();
                StartHash(path);
                return 0;
            }
            DragFinish(drop);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void RestoreFromTray() {
    if (g_app->edgeCollapsed) {
        RestoreFromEdge();
        return;
    }
    g_app->windowActive = true;
    ShowWindow(g_app->hwnd, IsIconic(g_app->hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_app->hwnd);
}

void AddTrayIcon() {
    if (g_app->trayAdded) return;
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof(data);
    data.hWnd = g_app->hwnd;
    data.uID = 1;
    data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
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
    wcscpy_s(data.szInfo, L"已最小化到托盘，点击托盘图标恢复");
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void HideToTray() {
    g_app->edgeSession = false;
    g_app->windowActive = false;
    ShowWindow(g_app->hwnd, SW_HIDE);
    ShowTrayHint();
}

void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kTrayShow, L"显示主窗口");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"退出");
    POINT pt = {};
    GetCursorPos(&pt);
    UINT align = TPM_BOTTOMALIGN;
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi)) {
        LONG bottomLimit = mi.rcWork.bottom;
        HWND under = WindowFromPoint(pt);
        if (under) {
            HWND root = GetAncestor(under, GA_ROOT);
            if (!root) root = under;
            wchar_t cls[64] = {};
            GetClassNameW(root, cls, 64);
            if (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcsstr(cls, L"Overflow") != nullptr) {
                RECT ur = {};
                if (GetWindowRect(root, &ur) && ur.top < bottomLimit) bottomLimit = ur.top;
            }
        }
        if (pt.y > bottomLimit) {
            pt.y = bottomLimit;
            align = TPM_BOTTOMALIGN;
        } else if (pt.y < mi.rcWork.top) {
            pt.y = mi.rcWork.top;
            align = TPM_TOPALIGN;
        }
        if (pt.x < mi.rcWork.left) pt.x = mi.rcWork.left;
        if (pt.x > mi.rcWork.right) pt.x = mi.rcWork.right;
    }
    bool wasHidden = !IsWindowVisible(g_app->hwnd);
    LONG_PTR oldEx = 0;
    if (wasHidden) {
        oldEx = GetWindowLongPtrW(g_app->hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(g_app->hwnd, GWL_EXSTYLE, oldEx | WS_EX_LAYERED);
        SetLayeredWindowAttributes(g_app->hwnd, 0, 0, LWA_ALPHA);
        ShowWindow(g_app->hwnd, SW_SHOWNA);
    }
    SetForegroundWindow(g_app->hwnd);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | align, pt.x, pt.y, 0,
                             g_app->hwnd, nullptr);
    if (wasHidden) {
        ShowWindow(g_app->hwnd, SW_HIDE);
        SetWindowLongPtrW(g_app->hwnd, GWL_EXSTYLE, oldEx);
    }
    DestroyMenu(menu);
    if (g_app->trayAdded) {
        NOTIFYICONDATAW focus = {};
        focus.cbSize = sizeof(focus);
        focus.hWnd = g_app->hwnd;
        focus.uID = 1;
        Shell_NotifyIconW(NIM_SETFOCUS, &focus);
    }
    if (cmd == kTrayShow) RestoreFromTray();
    else if (cmd == kTrayExit) PostMessageW(g_app->hwnd, WM_CLOSE, 0, 0);
}

Hit HitTestAt(POINT pt) {
    const UiLayout& L = g_app->layout;
    if (!g_app->uiReady) return {};
    if (PtIn(L.iconClose, pt)) return {kClose, -1};
    if (PtIn(L.iconMin, pt)) return {kMin, -1};
    if (!g_app->settingsPage) {
        if (PtIn(L.iconPin, pt)) return {kPin, -1};
        if (PtIn(L.iconSettings, pt)) return {kSettings, -1};
        if (!PtIn(L.contentClip, pt)) return {};
        for (size_t i = 0; i < L.copyBtns.size(); ++i) {
            if (PtIn(L.copyBtns[i], pt)) return {kCopy, (int)i};
            if (PtIn(L.renameBtns[i], pt)) return {kRename, (int)i};
        }
        if (UndoActive() && PtIn(L.undoBtn, pt)) return {kUndo, -1};
    } else {
        if (PtIn(L.iconBack, pt)) return {kBack, -1};
        if (!PtIn(L.contentClip, pt)) return {};
        if (PtIn(L.themeAuto, pt)) return {kTheme, 0};
        if (PtIn(L.themeDark, pt)) return {kTheme, 1};
        if (PtIn(L.themeLight, pt)) return {kTheme, 2};
        if (PtIn(L.undoMinus, pt)) return {kStepMinus, 0};
        if (PtIn(L.undoPlus, pt)) return {kStepPlus, 0};
        if (PtIn(L.sliverWMinus, pt)) return {kStepMinus, 1};
        if (PtIn(L.sliverWPlus, pt)) return {kStepPlus, 1};
        if (PtIn(L.sliverHMinus, pt)) return {kStepMinus, 2};
        if (PtIn(L.sliverHPlus, pt)) return {kStepPlus, 2};
        for (size_t i = 0; i < L.switches.size(); ++i) {
            RECT r = L.switches[i];
            InflateRect(&r, Scale(4), Scale(6));
            if (PtIn(r, pt)) return {kSwitch, (int)i};
        }
        if (PtIn(L.resetBtn, pt)) return {kReset, -1};
    }
    return {};
}

int RowAt(POINT pt) {
    if (g_app->settingsPage) return -1;
    if (!PtIn(g_app->layout.contentClip, pt)) return -1;
    const auto& rows = g_app->layout.rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (PtIn(rows[i], pt)) return (int)i;
    }
    return -1;
}

void UpdateHover(POINT pt) {
    Hit hit = HitTestAt(pt);
    int row = RowAt(pt);
    if (hit.kind != g_app->hoverKind || hit.index != g_app->hoverIndex ||
        row != g_app->hoverRow) {
        g_app->hoverKind = hit.kind;
        g_app->hoverIndex = hit.index;
        g_app->hoverRow = row;
        InvalidateRect(g_app->hwnd, nullptr, FALSE);
    }
}

void DrawGlyph(Graphics& g, int kind, const RECT& r, COLORREF color) {
    float w = (float)(r.right - r.left);
    float h = (float)(r.bottom - r.top);
    auto X = [&](float v) { return (float)r.left + v * w / 16.0f; };
    auto Y = [&](float v) { return (float)r.top + v * h / 16.0f; };
    float stroke = w * 0.11f < 1.0f ? 1.0f : w * 0.11f;
    Pen pen(Gc(color), stroke);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    switch (kind) {
        case kBack:
            g.DrawLine(&pen, X(10), Y(3), X(5), Y(8));
            g.DrawLine(&pen, X(5), Y(8), X(10), Y(13));
            break;
        case kSettings:
            g.DrawLine(&pen, X(2.5f), Y(4.5f), X(13.5f), Y(4.5f));
            g.DrawLine(&pen, X(2.5f), Y(8), X(13.5f), Y(8));
            g.DrawLine(&pen, X(2.5f), Y(11.5f), X(13.5f), Y(11.5f));
            for (float cy : {4.5f, 8.0f, 11.5f}) {
                float cx = cy == 4.5f ? 6.0f : cy == 8.0f ? 10.0f : 5.2f;
                float rad = 1.7f;
                g.DrawEllipse(&pen, RectF(X(cx - rad), Y(cy - rad), X(cx + rad) - X(cx - rad),
                                          Y(cy + rad) - Y(cy - rad)));
            }
            break;
        case kPin:
            g.DrawLine(&pen, X(3), Y(2.5f), X(13), Y(2.5f));
            g.DrawLine(&pen, X(8), Y(13), X(8), Y(5));
            g.DrawLine(&pen, X(5), Y(8), X(8), Y(5));
            g.DrawLine(&pen, X(8), Y(5), X(11), Y(8));
            break;
        case kMin:
            g.DrawLine(&pen, X(4), Y(8), X(12), Y(8));
            break;
        case kClose:
            g.DrawLine(&pen, X(4.2f), Y(4.2f), X(11.8f), Y(11.8f));
            g.DrawLine(&pen, X(11.8f), Y(4.2f), X(4.2f), Y(11.8f));
            break;
        case kRename: {
            GraphicsPath path;
            path.AddLine(X(3), Y(13), X(4.1f), Y(9.4f));
            path.AddLine(X(4.1f), Y(9.4f), X(11.4f), Y(2.1f));
            path.AddLine(X(11.4f), Y(2.1f), X(13.9f), Y(4.6f));
            path.AddLine(X(13.9f), Y(4.6f), X(6.6f), Y(11.9f));
            path.CloseFigure();
            g.DrawPath(&pen, &path);
            g.DrawLine(&pen, X(10.3f), Y(3.2f), X(12.8f), Y(5.7f));
            break;
        }
        case kCopy: {
            GraphicsPath path;
            float d = X(8) - X(5.6f);
            path.AddArc(X(5.6f), Y(5.6f), d, d, 180, 90);
            path.AddArc(X(13.5f) - d, Y(5.6f), d, d, 270, 90);
            path.AddArc(X(13.5f) - d, Y(13.5f) - d, d, d, 0, 90);
            path.AddArc(X(5.6f), Y(13.5f) - d, d, d, 90, 90);
            path.CloseFigure();
            g.DrawPath(&pen, &path);
            GraphicsPath back;
            back.AddLine(X(3.5f), Y(10.4f), X(3.5f), Y(3.6f));
            back.AddLine(X(3.5f), Y(3.6f), X(10.3f), Y(3.6f));
            g.DrawPath(&pen, &back);
            break;
        }
        case kGlyphCheck:
            g.DrawLine(&pen, X(3.5f), Y(8.6f), X(6.5f), Y(11.6f));
            g.DrawLine(&pen, X(6.5f), Y(11.6f), X(12.5f), Y(4.6f));
            break;
    }
}

void FillRound(Graphics& g, float x, float y, float w, float h, float radius, Color color) {
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    SolidBrush brush(color);
    g.FillPath(&brush, &path);
}

void StrokeRound(Graphics& g, float x, float y, float w, float h, float radius, Color color,
                 float stroke) {
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, radius);
    Pen pen(color, stroke);
    g.DrawPath(&pen, &path);
}

void DrawIconButton(Graphics& g, const RECT& r, int glyph, bool active, bool hovered) {
    Theme& t = g_app->theme;
    float x = (float)r.left;
    float y = (float)r.top;
    float w = (float)(r.right - r.left);
    float h = (float)(r.bottom - r.top);
    if (active) {
        FillRound(g, x, y, w, h, (float)Scale(7), Gc(t.accent));
    } else if (hovered) {
        FillRound(g, x, y, w, h, (float)Scale(7), Gc(t.field));
    }
    COLORREF color = active ? t.accentText : hovered ? t.text : t.muted;
    RECT gr = {r.left + Scale(5), r.top + Scale(5), r.right - Scale(5), r.bottom - Scale(5)};
    DrawGlyph(g, glyph, gr, color);
}

void DrawSwitch(Graphics& g, const RECT& r, bool on, bool hovered) {
    Theme& t = g_app->theme;
    float x = (float)r.left;
    float y = (float)r.top;
    float w = (float)(r.right - r.left);
    float h = (float)(r.bottom - r.top);
    float radius = h / 2.0f;
    COLORREF track = on ? t.accent : t.field;
    if (!on && hovered) track = MixColor(t.field, t.accent, 0.12);
    FillRound(g, x, y, w, h, radius, Gc(track));
    StrokeRound(g, x + 0.5f, y + 0.5f, w - 1, h - 1, radius, Gc(t.border), 1.0f);
    float knobR = h / 2.0f - 2.0f;
    float knobX = on ? x + w - 2.0f - knobR * 2 : x + 2.0f;
    SolidBrush brush(Gc(on ? t.accentText : t.muted));
    g.FillEllipse(&brush, knobX, y + 2.0f, knobR * 2, knobR * 2);
}

void PaintTo(HDC hdc) {
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    int width = rc.right;
    int height = rc.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, width, height);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    Theme& t = g_app->theme;
    const UiLayout& L = g_app->layout;
    Metrics m = GetMetrics();
    ULONGLONG now = GetTickCount64();

    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        SolidBrush bg(Gc(t.bg));
        g.FillRectangle(&bg, 0, 0, width, height);

        // header icons
        bool hov;
        hov = g_app->hoverKind == kClose;
        DrawIconButton(g, L.iconClose, kClose, false, hov);
        hov = g_app->hoverKind == kMin;
        DrawIconButton(g, L.iconMin, kMin, false, hov);
        if (!g_app->settingsPage) {
            DrawIconButton(g, L.iconPin, kPin, g_app->topmost, g_app->hoverKind == kPin);
            DrawIconButton(g, L.iconSettings, kSettings, false, g_app->hoverKind == kSettings);
        } else {
            DrawIconButton(g, L.iconBack, kBack, false, g_app->hoverKind == kBack);
        }

        // logo
        {
            RectF lr((float)L.logo.left, (float)L.logo.top, (float)(L.logo.right - L.logo.left),
                     (float)(L.logo.bottom - L.logo.top));
            GraphicsPath path;
            AddRoundRect(path, lr.X, lr.Y, lr.Width, lr.Height, (float)Scale(9));
            LinearGradientBrush brush(PointF(lr.X, lr.Y), PointF(lr.GetRight(), lr.GetBottom()),
                                      Gc(t.accentText), Gc(t.accent));
            g.FillPath(&brush, &path);
        }

        g.SetClip(RectF(0.0f, (float)m.headerH, (float)width, (float)(height - m.headerH)));

        if (!g_app->settingsPage) {
            // progress track and fill
            float px = (float)L.progress.left;
            float py = (float)L.progress.top;
            float pw = (float)(L.progress.right - L.progress.left);
            float ph = (float)(L.progress.bottom - L.progress.top);
            float radius = ph / 2.0f;
            FillRound(g, px, py, pw, ph, radius, Gc(t.field));
            StrokeRound(g, px + 0.5f, py + 0.5f, pw - 1, ph - 1, radius, Gc(t.border), 1.0f);
            int percent = g_app->percent;
            if (percent > 100) percent = 100;
            if (percent > 0) {
                float fillW = pw * percent / 100.0f;
                if (fillW < ph) fillW = ph;
                if (fillW > pw) fillW = pw;
                FillRound(g, px, py, fillW, ph, radius, Gc(t.accent));
            }
            // rows
            for (size_t i = 0; i < L.rows.size(); ++i) {
                const RECT& row = L.rows[i];
                if ((int)i == g_app->hoverRow) {
                    FillRound(g, (float)row.left, (float)row.top,
                              (float)(row.right - row.left), (float)(row.bottom - row.top),
                              (float)Scale(8), Gc(t.field));
                }
                // chip
                int chip = Scale(8);
                int cy = (row.top + row.bottom) / 2;
                FillRound(g, (float)(m.pad), (float)(cy - chip / 2), (float)chip, (float)chip,
                          (float)Scale(2), Gc(t.chips[i % 4]));
                // row action icons
                bool hoverRename = g_app->hoverKind == kRename && g_app->hoverIndex == (int)i;
                bool hoverCopy = g_app->hoverKind == kCopy && g_app->hoverIndex == (int)i;
                if (hoverRename) {
                    FillRound(g, (float)L.renameBtns[i].left, (float)L.renameBtns[i].top,
                              (float)(L.renameBtns[i].right - L.renameBtns[i].left),
                              (float)(L.renameBtns[i].bottom - L.renameBtns[i].top),
                              (float)Scale(6), Gc(t.field));
                }
                if (hoverCopy) {
                    FillRound(g, (float)L.copyBtns[i].left, (float)L.copyBtns[i].top,
                              (float)(L.copyBtns[i].right - L.copyBtns[i].left),
                              (float)(L.copyBtns[i].bottom - L.copyBtns[i].top),
                              (float)Scale(6), Gc(t.field));
                }
                RECT rg = {L.renameBtns[i].left + Scale(4), L.renameBtns[i].top + Scale(4),
                           L.renameBtns[i].right - Scale(4), L.renameBtns[i].bottom - Scale(4)};
                DrawGlyph(g, kRename, rg, hoverRename ? t.text : t.muted);
                bool flash = g_app->copyFlashRow == (int)i && now < g_app->copyFlashUntil;
                rg = {L.copyBtns[i].left + Scale(4), L.copyBtns[i].top + Scale(4),
                      L.copyBtns[i].right - Scale(4), L.copyBtns[i].bottom - Scale(4)};
                DrawGlyph(g, flash ? kGlyphCheck : kCopy, rg,
                          flash ? RGB(120, 190, 160) : hoverCopy ? t.text : t.muted);

                int sepY = row.bottom - 1;
                Pen sep(Color(90, GetRValue(t.border), GetGValue(t.border), GetBValue(t.border)),
                        1.0f);
                g.DrawLine(&sep, (float)(m.pad), (float)sepY, (float)(L.width - m.pad),
                           (float)sepY);
            }
            // footer toast or hint background
            if (UndoActive()) {
                FillRound(g, (float)L.footer.left, (float)L.footer.top,
                          (float)(L.footer.right - L.footer.left),
                          (float)(L.footer.bottom - L.footer.top), (float)Scale(8), Gc(t.field));
                StrokeRound(g, (float)L.footer.left + 0.5f, (float)L.footer.top + 0.5f,
                            (float)(L.footer.right - L.footer.left) - 1,
                            (float)(L.footer.bottom - L.footer.top) - 1, (float)Scale(8),
                            Gc(t.accent), 1.2f);
                if (g_app->hoverKind == kUndo) {
                    FillRound(g, (float)L.undoBtn.left, (float)L.undoBtn.top,
                              (float)(L.undoBtn.right - L.undoBtn.left),
                              (float)(L.undoBtn.bottom - L.undoBtn.top), (float)Scale(6),
                              Gc(MixColor(t.field, t.accent, 0.25)));
                }
            }
        } else {
            auto pillBg = [&](const RECT& r, bool hovered, bool selected) {
                float x = (float)r.left;
                float y = (float)r.top;
                float w = (float)(r.right - r.left);
                float h = (float)(r.bottom - r.top);
                COLORREF fill =
                    selected ? t.accent : hovered ? MixColor(t.field, t.accent, 0.18) : t.field;
                FillRound(g, x, y, w, h, (float)Scale(7), Gc(fill));
                if (!selected) {
                    StrokeRound(g, x + 0.5f, y + 0.5f, w - 1, h - 1, (float)Scale(7),
                                Gc(t.border), 1.0f);
                }
            };
            auto stepBg = [&](const RECT& r, bool hovered) {
                float x = (float)r.left;
                float y = (float)r.top;
                float w = (float)(r.right - r.left);
                float h = (float)(r.bottom - r.top);
                COLORREF fill = hovered ? MixColor(t.field, t.accent, 0.18) : t.field;
                FillRound(g, x, y, w, h, (float)Scale(7), Gc(fill));
                StrokeRound(g, x + 0.5f, y + 0.5f, w - 1, h - 1, (float)Scale(7), Gc(t.border),
                            1.0f);
            };
            auto themeHover = [&](int idx) {
                return g_app->hoverKind == kTheme && g_app->hoverIndex == idx;
            };
            pillBg(L.themeAuto, themeHover(0), g_app->config.theme == 0);
            pillBg(L.themeDark, themeHover(1), g_app->config.theme == 1);
            pillBg(L.themeLight, themeHover(2), g_app->config.theme == 2);
            auto stepHover = [&](int kind, int idx) {
                return g_app->hoverKind == kind && g_app->hoverIndex == idx;
            };
            stepBg(L.undoMinus, stepHover(kStepMinus, 0));
            stepBg(L.undoPlus, stepHover(kStepPlus, 0));
            stepBg(L.sliverWMinus, stepHover(kStepMinus, 1));
            stepBg(L.sliverWPlus, stepHover(kStepPlus, 1));
            stepBg(L.sliverHMinus, stepHover(kStepMinus, 2));
            stepBg(L.sliverHPlus, stepHover(kStepPlus, 2));

            for (size_t i = 0; i < L.switchRows.size(); ++i) {
                const RECT& row = L.switchRows[i];
                if (g_app->hoverKind == kSwitch && g_app->hoverIndex == (int)i) {
                    FillRound(g, (float)row.left, (float)row.top,
                              (float)(row.right - row.left), (float)(row.bottom - row.top),
                              (float)Scale(8), Gc(t.field));
                }
                int chip = Scale(8);
                int cy = (row.top + row.bottom) / 2;
                FillRound(g, (float)m.pad, (float)(cy - chip / 2), (float)chip, (float)chip,
                          (float)Scale(2), Gc(t.chips[i % 4]));
                DrawSwitch(g, L.switches[i], g_app->settings[i].on,
                           g_app->hoverKind == kSwitch && g_app->hoverIndex == (int)i);
                int sepY = row.bottom - 1;
                Pen sep(Color(90, GetRValue(t.border), GetGValue(t.border), GetBValue(t.border)),
                        1.0f);
                g.DrawLine(&sep, (float)m.pad, (float)sepY, (float)(L.width - m.pad),
                           (float)sepY);
            }
            if (g_app->hoverKind == kReset) {
                FillRound(g, (float)L.resetBtn.left, (float)L.resetBtn.top,
                          (float)(L.resetBtn.right - L.resetBtn.left),
                          (float)(L.resetBtn.bottom - L.resetBtn.top), (float)Scale(6),
                          Gc(t.field));
            }
        }

        if (g_app->scrollMax > 0) {
            float trackW = (float)Scale(3);
            float trackX = (float)width - trackW - (float)Scale(3);
            float trackTop = (float)m.headerH + (float)Scale(6);
            float trackH = (float)(height - m.headerH) - (float)Scale(12);
            int fullHeight = height + g_app->scrollMax;
            float thumbH = trackH * (float)height / (float)fullHeight;
            if (thumbH < (float)Scale(24)) thumbH = (float)Scale(24);
            if (thumbH > trackH) thumbH = trackH;
            float ratio = g_app->scrollMax > 0
                              ? (float)g_app->scrollOffset / (float)g_app->scrollMax
                              : 0.0f;
            float thumbY = trackTop + (trackH - thumbH) * ratio;
            FillRound(g, trackX, trackTop, trackW, trackH, trackW / 2.0f,
                      Gc(MixColor(t.field, t.border, 0.35)));
            FillRound(g, trackX, thumbY, trackW, thumbH, trackW / 2.0f, Gc(t.muted));
        }
        g.ResetClip();
        if (g_app->dragHot) {
            GraphicsPath path;
            AddRoundRect(path, 2.0f, 2.0f, (float)(width - 4), (float)(height - 4),
                         (float)Scale(12));
            Pen pen(Gc(t.accent), 2.0f);
            g.DrawPath(&pen, &path);
        }
    }

    // GDI text
    RECT logoText = L.logo;
    DrawTextGdi(mem, g_app->fontTitle, RGB(14, 19, 26), L"#", logoText,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (!g_app->settingsPage) {
        // header title/sub
        std::wstring title = g_app->currentPath.empty() ? L"拖入文件开始计算"
                                                        : BaseName(g_app->currentPath);
        std::wstring sub;
        if (g_app->currentPath.empty()) {
            sub = L"支持任意文件 · Ctrl+O 选择";
        } else {
            std::wstring size = g_app->hasSize ? FormatSize(g_app->fileSize) : L"—";
            sub = size + L" · " + (g_app->computing ? L"计算中" : L"拖入文件可替换");
        }
        RECT titleRect = {L.logo.right + Scale(10), Scale(11), L.iconSettings.left - Scale(8),
                          Scale(31)};
        RECT subRect = {titleRect.left, Scale(32), titleRect.right, Scale(50)};
        DrawTextGdi(mem, g_app->fontTitle, t.text, title, titleRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextGdi(mem, g_app->fontUi, t.muted, sub, subRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        int saved = SaveDC(mem);
        IntersectClipRect(mem, 0, m.headerH, width, height);

        // effective status
        bool transientActive = !g_app->transient.empty() && now < g_app->transientUntil;
        std::wstring status = transientActive ? g_app->transient : g_app->baseStatus;
        bool error = transientActive ? g_app->transientError : g_app->baseError;
        if (g_app->dragHot) {
            status = L"松开鼠标开始计算";
            error = false;
        }
        if (status.empty()) status = L"拖入文件或 Ctrl+O";
        RECT statusRect = {L.statusRow.left, L.statusRow.top, L.statusRow.right - Scale(90),
                           L.statusRow.bottom};
        COLORREF statusColor =
            error ? t.error : (status.find(L"完成") == 0 || g_app->computing ? t.text : t.muted);
        DrawTextGdi(mem, g_app->fontUi, statusColor, status, statusRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (g_app->hasSize) {
            std::wstring size = FormatSize(g_app->fileSize);
            RECT sizeRect = {L.statusRow.right - Scale(90), L.statusRow.top, L.statusRow.right,
                             L.statusRow.bottom};
            DrawTextGdi(mem, g_app->fontUi, t.muted, size, sizeRect,
                        DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }

        // rows text
        int hashLeft = Scale(78);
        for (size_t i = 0; i < L.rows.size(); ++i) {
            const RECT& row = L.rows[i];
            RECT labelRect = {m.pad + Scale(16), row.top, m.pad + hashLeft - Scale(10),
                              row.bottom};
            DrawTextGdi(mem, g_app->fontLabel, t.text, g_app->algos[i].label, labelRect,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT hashRect = {m.pad + hashLeft, row.top, L.renameBtns[i].left - Scale(8),
                             row.bottom};
            std::wstring value = i < g_app->results.size() ? g_app->results[i] : L"";
            if (value.empty()) {
                value = g_app->computing ? L"…" : L"—";
                DrawTextGdi(mem, g_app->fontMono, t.muted, value, hashRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            } else {
                DrawTextGdi(mem, g_app->fontMono, t.text, value, hashRect,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
        }

        // footer
        if (UndoActive()) {
            RECT textRect = {L.footer.left + Scale(10), L.footer.top,
                             L.undoBtn.left - Scale(6), L.footer.bottom};
            std::wstring text = L"已重命名为 " + BaseName(g_app->undoNew);
            DrawTextGdi(mem, g_app->fontUi, t.text, text, textRect,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            DrawTextGdi(mem, g_app->fontUi,
                        g_app->hoverKind == kUndo ? t.accentHover : t.accent, L"撤销",
                        L.undoBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            std::wstring hint = g_app->computing
                                    ? L"计算中 · Esc 取消"
                                    : L"拖入文件 · Ctrl+O 选择 · 双击结果复制";
            DrawTextGdi(mem, g_app->fontUi, t.muted, hint, L.footer,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        RestoreDC(mem, saved);
    } else {
        std::wstring title = L"算法设置";
        wchar_t sub[64];
        swprintf_s(sub, L"已启用 %d/%d", CountEnabled(), (int)g_app->settings.size());
        RECT titleRect = {L.logo.right + Scale(10), Scale(11), L.iconBack.left - Scale(8),
                          Scale(31)};
        RECT subRect = {titleRect.left, Scale(32), titleRect.right, Scale(50)};
        DrawTextGdi(mem, g_app->fontTitle, t.text, title, titleRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextGdi(mem, g_app->fontUi, t.muted, sub, subRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        int saved = SaveDC(mem);
        IntersectClipRect(mem, 0, m.headerH, width, height);

        auto sectionText = [&](const RECT& r, const wchar_t* text) {
            RECT tr = r;
            tr.left += Scale(2);
            DrawTextGdi(mem, g_app->fontUi, t.muted, text, tr,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        };
        sectionText(L.sectionAppearance, L"外观");
        sectionText(L.sectionBehavior, L"行为");
        sectionText(L.sectionAlgorithms, L"算法");

        auto rowLabel = [&](const RECT& row, const wchar_t* text) {
            RECT tr = {m.pad + Scale(16), row.top, m.pad + Scale(130), row.bottom};
            DrawTextGdi(mem, g_app->fontLabel, t.text, text, tr,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        };
        rowLabel(L.themeRow, L"主题");
        auto themeText = [&](const RECT& r, const wchar_t* text, int idx) {
            bool selected = g_app->config.theme == idx;
            DrawTextGdi(mem, g_app->fontUi, selected ? t.accentText : t.text, text, r,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };
        themeText(L.themeAuto, L"自动", 0);
        themeText(L.themeDark, L"深色", 1);
        themeText(L.themeLight, L"浅色", 2);

        rowLabel(L.undoRow, L"撤销时长");
        rowLabel(L.sliverWRow, L"贴边条宽");
        rowLabel(L.sliverHRow, L"贴边条高");
        auto stepText = [&](const RECT& btn, const wchar_t* text, int kind, int idx) {
            bool hovered = g_app->hoverKind == kind && g_app->hoverIndex == idx;
            DrawTextGdi(mem, g_app->fontUi, hovered ? t.text : t.muted, text, btn,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };
        stepText(L.undoMinus, L"−", kStepMinus, 0);
        stepText(L.undoPlus, L"+", kStepPlus, 0);
        stepText(L.sliverWMinus, L"−", kStepMinus, 1);
        stepText(L.sliverWPlus, L"+", kStepPlus, 1);
        stepText(L.sliverHMinus, L"−", kStepMinus, 2);
        stepText(L.sliverHPlus, L"+", kStepPlus, 2);
        auto stepValue = [&](const RECT& minus, const RECT& plus, const RECT& row,
                             const std::wstring& text) {
            RECT vr = {minus.right + Scale(8), row.top, plus.left - Scale(8), row.bottom};
            DrawTextGdi(mem, g_app->fontUi, t.text, text, vr,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };
        wchar_t value[32];
        swprintf_s(value, L"%d 秒", g_app->config.undoSeconds);
        stepValue(L.undoMinus, L.undoPlus, L.undoRow, value);
        swprintf_s(value, L"%d px", g_app->config.sliverW);
        stepValue(L.sliverWMinus, L.sliverWPlus, L.sliverWRow, value);
        swprintf_s(value, L"%d px", g_app->config.sliverH);
        stepValue(L.sliverHMinus, L.sliverHPlus, L.sliverHRow, value);
        for (size_t i = 0; i < L.switchRows.size(); ++i) {
            const RECT& row = L.switchRows[i];
            RECT labelRect = {m.pad + Scale(16), row.top, m.pad + Scale(96), row.bottom};
            DrawTextGdi(mem, g_app->fontLabel, t.text, g_app->settings[i].def.label, labelRect,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            wchar_t hint[32];
            swprintf_s(hint, L"%d 字符", g_app->settings[i].def.hexLen);
            RECT hintRect = {m.pad + Scale(96), row.top, L.switches[i].left - Scale(8),
                             row.bottom};
            DrawTextGdi(mem, g_app->fontUi, t.muted, hint, hintRect,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        std::wstring hint = L"调整立即写入 ini · 只重置本页";
        RECT hintRect = {L.footer.left, L.footer.top, L.resetBtn.left - Scale(6), L.footer.bottom};
        DrawTextGdi(mem, g_app->fontUi, t.muted, hint, hintRect,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT resetText = L.resetBtn;
        resetText.left += Scale(4);
        resetText.right -= Scale(4);
        DrawTextGdi(mem, g_app->fontUi,
                    g_app->hoverKind == kReset ? t.text : t.accent, L"恢复本页默认", resetText,
                    DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        RestoreDC(mem, saved);
    }

    BitBlt(hdc, 0, 0, width, height, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void HandleClick(POINT pt) {
    Hit hit = HitTestAt(pt);
    switch (hit.kind) {
        case kClose:
            PostMessageW(g_app->hwnd, WM_CLOSE, 0, 0);
            break;
        case kMin:
            if (g_app->config.minimizeToTray) HideToTray();
            else ShowWindow(g_app->hwnd, SW_MINIMIZE);
            break;
        case kPin:
            g_app->topmost = !g_app->topmost;
            ApplyTopmost(g_app->hwnd);
            WritePrivateProfileStringW(L"ui", L"topmost", g_app->topmost ? L"1" : L"0",
                                       g_app->iniPath.c_str());
            InvalidateRect(g_app->hwnd, nullptr, FALSE);
            break;
        case kSettings:
            EnterSettings();
            break;
        case kBack:
            LeaveSettings();
            break;
        case kRename:
            RenameRow(hit.index);
            break;
        case kCopy:
            CopyRow(hit.index);
            break;
        case kSwitch:
            ToggleSetting(hit.index);
            break;
        case kTheme:
            SetThemeChoice(hit.index);
            break;
        case kStepMinus:
            StepSetting(hit.index, -1);
            break;
        case kStepPlus:
            StepSetting(hit.index, 1);
            break;
        case kUndo:
            UndoRename();
            break;
        case kReset:
            ResetSettings();
            break;
        default:
            break;
    }
}

class FileDropTarget final : public IDropTarget {
public:
    FileDropTarget(HWND hwnd, bool sliver, std::function<void()> onRestore)
        : hwnd_(hwnd), sliver_(sliver), onRestore_(std::move(onRestore)) {}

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

    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }

    ULONG STDMETHODCALLTYPE Release() override {
        LONG refs = InterlockedDecrement(&refs_);
        if (refs == 0) delete this;
        return (ULONG)refs;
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
                onRestore_();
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
        if (sliver_) {
            if (g_app->sliverHover == hot) return;
            g_app->sliverHover = hot;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (g_app->dragHot == hot) return;
        g_app->dragHot = hot;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    LONG refs_ = 1;
    HWND hwnd_;
    bool sliver_ = false;
    std::function<void()> onRestore_;
    bool dropOk_ = false;
};

bool PickFile(std::wstring& outPath) {
    wchar_t buffer[32768] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_app->hwnd;
    ofn.lpstrFilter = L"所有文件\0*.*\0\0";
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = 32768;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    g_app->dialogOpen = true;
    BOOL ok = GetOpenFileNameW(&ofn);
    g_app->dialogOpen = false;
    g_app->windowActive = true;
    if (!ok) return false;
    outPath = buffer;
    return true;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message != 0 && message == g_app->taskbarCreatedMsg) {
        g_app->trayAdded = false;
        AddTrayIcon();
        return 0;
    }
    switch (message) {
        case WM_NCCREATE:
            g_app->hwnd = hwnd;
            break;

        case WM_NCCALCSIZE:
            if (wParam) return 0;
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
            if (g_app->uiReady && (lParam & PRF_CLIENT)) PaintTo((HDC)wParam);
            return 0;

        case WM_SIZE:
            if (g_app->uiReady && wParam != SIZE_MINIMIZED) {
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                int width96 = MulDiv(rc.right, 96, g_app->dpi);
                if (width96 < 380) width96 = 380;
                if (width96 > 1000) width96 = 1000;
                g_app->windowWidth96 = width96;
                int desired = DesiredHeight();
                g_app->scrollMax = desired > rc.bottom ? desired - rc.bottom : 0;
                ClampScroll();
                ComputeLayout();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO* info = (MINMAXINFO*)lParam;
            info->ptMinTrackSize.x = Scale(380);
            info->ptMaxTrackSize.x = Scale(1000);
            int height = TargetWindowHeight();
            info->ptMinTrackSize.y = height;
            info->ptMaxTrackSize.y = height;
            return 0;
        }

        case WM_NCHITTEST: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            POINT client = pt;
            ScreenToClient(hwnd, &client);
            if (g_app->uiReady) {
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                int edge = Scale(5);
                if (client.x < edge) return HTLEFT;
                if (client.x >= rc.right - edge) return HTRIGHT;
                if (client.y < edge || client.y >= rc.bottom - edge) return HTCLIENT;
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }

        case WM_NCLBUTTONDBLCLK:
            return 0;

        case WM_ENTERSIZEMOVE:
            return 0;

        case WM_EXITSIZEMOVE:
            ResizeToContent();
            CheckEdgeCollapse();
            return 0;

        case WM_MOUSEMOVE: {
            if (g_app->dragging) {
                POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ClientToScreen(hwnd, &pt);
                int dx = pt.x - g_app->dragStartPoint.x;
                int dy = pt.y - g_app->dragStartPoint.y;
                if (dx != 0 || dy != 0) g_app->dragMoved = true;
                SetWindowPos(hwnd, nullptr, g_app->dragStartRect.left + dx,
                             g_app->dragStartRect.top + dy, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            if (!g_app->trackingMouse) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                g_app->trackingMouse = true;
            }
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            UpdateHover(pt);
            return 0;
        }

        case WM_MOUSELEAVE:
            g_app->trackingMouse = false;
            g_app->hoverKind = kNone;
            g_app->hoverIndex = -1;
            g_app->hoverRow = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_ACTIVATE:
            g_app->windowActive = LOWORD(wParam) != WA_INACTIVE;
            if (LOWORD(wParam) == WA_INACTIVE && g_app->edgeSession && !g_app->computing &&
                !g_app->dialogOpen) {
                CollapseEdgeSession();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (g_app->uiReady && !g_app->dragging && PtIn(g_app->layout.header, pt) &&
                HitTestAt(pt).kind == kNone) {
                g_app->dragging = true;
                g_app->dragMoved = false;
                GetCursorPos(&g_app->dragStartPoint);
                GetWindowRect(hwnd, &g_app->dragStartRect);
                SetCapture(hwnd);
                return 0;
            }
            break;
        }

        case WM_CAPTURECHANGED:
            g_app->dragging = false;
            return 0;

        case WM_LBUTTONUP: {
            if (g_app->suppressNextUp) {
                g_app->suppressNextUp = false;
                return 0;
            }
            if (g_app->dragging) {
                g_app->dragging = false;
                ReleaseCapture();
                bool moved = g_app->dragMoved;
                g_app->dragMoved = false;
                if (moved) {
                    ResizeToContent();
                    CheckEdgeCollapse();
                }
                return 0;
            }
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            HandleClick(pt);
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            Hit hit = HitTestAt(pt);
            if (hit.kind != kNone) {
                g_app->suppressNextUp = true;
                return 0;
            }
            int row = RowAt(pt);
            if (row >= 0) {
                CopyRow(row);
                return 0;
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
                if (g_app->percent != (int)wParam) {
                    g_app->percent = (int)wParam;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case kMsgDone: {
            if ((UINT)lParam != g_app->generation || !g_app->job) return 0;
            g_app->computing = false;
            const auto& job = g_app->job;
            if (!job->Error().empty()) {
                g_app->percent = 0;
                g_app->baseStatus = job->Error();
                g_app->baseError = true;
                g_app->results.assign(g_app->algos.size(), L"");
            } else {
                g_app->results = job->Results();
                if (g_app->results.size() != g_app->algos.size()) {
                    g_app->results.resize(g_app->algos.size());
                }
                g_app->percent = 100;
                uint64_t total = job->Total();
                uint64_t bytes = job->Done();
                if (total || bytes) {
                    g_app->fileSize = bytes;
                    g_app->hasSize = true;
                }
                double seconds = (GetTickCount64() - g_app->startTick) / 1000.0;
                if (seconds < 0.05) seconds = 0.05;
                double mb = (double)job->Done() / 1048576.0;
                wchar_t buf[200];
                swprintf_s(buf, L"完成 · %.1f 秒 · %.1f MB/s", seconds, mb / seconds);
                g_app->baseStatus = buf;
                g_app->baseError = false;
            }
            if (g_app->edgeSession && !g_app->dialogOpen && !g_app->windowActive) {
                CollapseEdgeSession();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case kMsgTray: {
            switch (LOWORD(lParam)) {
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case WM_LBUTTONUP:
                case WM_LBUTTONDBLCLK:
                    RestoreFromTray();
                    break;
                case WM_CONTEXTMENU:
                case WM_RBUTTONUP:
                    ShowTrayMenu();
                    break;
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (g_app->uiReady && g_app->scrollMax > 0) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                int lines = delta / WHEEL_DELTA;
                if (lines == 0) lines = delta > 0 ? 1 : -1;
                int step = Scale(34) * 3;
                g_app->scrollOffset -= lines * step;
                ClampScroll();
                g_app->hoverKind = kNone;
                g_app->hoverIndex = -1;
                g_app->hoverRow = -1;
                ComputeLayout();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        }

        case WM_TIMER:
            if (wParam == kTimerTick) {
                ULONGLONG now = GetTickCount64();
                bool need = false;
                if (g_app->computing && g_app->job) {
                    uint64_t done = g_app->job->Done();
                    uint64_t total = g_app->job->Total();
                    if (total) {
                        g_app->fileSize = total;
                        g_app->hasSize = true;
                    }
                    if (now - g_app->lastTick >= 150) {
                        ULONGLONG elapsed = now - g_app->lastTick;
                        if (elapsed < 1) elapsed = 1;
                        double inst = (double)(done - g_app->lastBytes) * 1000.0 /
                                      (double)elapsed;
                        g_app->speed =
                            g_app->speed <= 0 ? inst : g_app->speed * 0.7 + inst * 0.3;
                        g_app->lastBytes = done;
                        g_app->lastTick = now;
                    }
                    uint64_t shownDone = (total && done > total) ? total : done;
                    if (total) g_app->percent = (int)(shownDone * 100 / total);
                    wchar_t buf[220];
                    if (total) {
                        double eta = (total > shownDone && g_app->speed > 1.0)
                                         ? (double)(total - shownDone) / g_app->speed
                                         : 0.0;
                        swprintf_s(buf, L"计算中 %d%% · %.1f MB/s · 剩余 %.0f 秒",
                                   g_app->percent, g_app->speed / 1048576.0, eta);
                    } else {
                        swprintf_s(buf, L"计算中 · %.1f MB", (double)done / 1048576.0);
                    }
                    g_app->baseStatus = buf;
                    g_app->baseError = false;
                    need = true;
                }
                if (!g_app->transient.empty() && now >= g_app->transientUntil) {
                    g_app->transient.clear();
                    need = true;
                }
                if (g_app->undoUntil && now > g_app->undoUntil) {
                    g_app->undoOld.clear();
                    g_app->undoNew.clear();
                    g_app->undoUntil = 0;
                    need = true;
                }
                if (g_app->copyFlashUntil && now > g_app->copyFlashUntil) {
                    g_app->copyFlashRow = -1;
                    g_app->copyFlashUntil = 0;
                    need = true;
                }
                if (need) InvalidateRect(hwnd, nullptr, FALSE);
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
            RECT* suggested = (RECT*)lParam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            g_app->scrollOffset = 0;
            ResizeToContent();
            if (g_app->edgeCollapsed && g_app->sliver) {
                MONITORINFO mi = {sizeof(mi)};
                HMONITOR mon = MonitorFromRect(&g_app->edgeRestoreRect, MONITOR_DEFAULTTONEAREST);
                if (GetMonitorInfoW(mon, &mi)) g_app->edgeWork = mi.rcWork;
                PositionSliver();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_MINIMIZE && g_app->config.minimizeToTray) {
                HideToTray();
                return 0;
            }
            break;

        case WM_CLOSE:
            SavePlacement();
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
            if (g_app->sliverDrop) {
                RevokeDragDrop(g_app->sliver);
                g_app->sliverDrop->Release();
                g_app->sliverDrop = nullptr;
            }
            if (g_app->sliver) {
                DestroyWindow(g_app->sliver);
                g_app->sliver = nullptr;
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
    if (algos.empty()) {
        emit("# error=no algorithms\r\n");
        return 1;
    }
    std::vector<std::wstring> results;
    std::wstring error;
    uint64_t bytes = 0;
    bool ok = ComputeFile(file, algos, config.bufferKb, results, error, bytes, nullptr, nullptr,
                          nullptr, nullptr, 0);
    UINT oldCp = 0;
    DWORD consoleMode = 0;
    if (out && out != INVALID_HANDLE_VALUE && GetConsoleMode(out, &consoleMode)) {
        oldCp = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
    }
    if (ok) {
        for (size_t i = 0; i < algos.size() && i < results.size(); ++i) {
            emit(ToUtf8(algos[i].label) + "\t" + ToUtf8(results[i]) + "\r\n");
        }
        emit("# bytes=" + std::to_string(bytes) + "\r\n");
    } else {
        emit("# error=" + ToUtf8(error) + "\r\n");
    }
    if (oldCp) SetConsoleOutputCP(oldCp);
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

    if (argv && argc >= 2 && _wcsicmp(argv[1], L"--cli") == 0) {
        int code = 2;
        if (argc == 3) code = RunCli(state.config, argv[2]);
        else if (HANDLE h = GetStdHandle(STD_ERROR_HANDLE); h && h != INVALID_HANDLE_VALUE) {
            const char usage[] = "usage: HashTool.exe --cli <file>\r\n";
            DWORD written = 0;
            WriteFile(h, usage, sizeof(usage) - 1, &written, nullptr);
        }
        LocalFree(argv);
        return code;
    }
    std::wstring startupFile;
    if (argv && argc >= 2 && argv[1] && argv[1][0]) startupFile = argv[1];
    LocalFree(argv);

    state.taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
    WriteDefaultConfigIfMissing(state.iniPath);
    state.algos = ResolveAlgos(state.config.hashList);
    state.topmost = state.config.topmost;
    state.windowWidth96 = state.config.width;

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
    wc.style = CS_DROPSHADOW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    wc.hIcon = icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = iconSm ? iconSm : wc.hIcon;
    RegisterClassExW(&wc);

    DWORD style = WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, kWindowClass, kWindowTitle, style,
                                CW_USEDEFAULT, CW_USEDEFAULT, Scale(state.windowWidth96), 420,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;

    state.dpi = GetDpiForWindow(hwnd);
    if (state.dpi <= 0) state.dpi = 96;
    CreateFonts();
    BuildTheme();
    ApplyWindowChrome();
    state.uiReady = true;
    ResizeToContent();
    ComputeLayout();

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
        x = work.right - winW - 40;
        y = work.top + 60;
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
    ResizeToContent();

    if (state.topmost) ApplyTopmost(hwnd);

    auto* target = new FileDropTarget(hwnd, false, []() { RestoreFromTray(); });
    if (SUCCEEDED(RegisterDragDrop(hwnd, target))) state.dropTarget = target;
    else target->Release();
    DragAcceptFiles(hwnd, TRUE);

    WNDCLASSEXW sc = {sizeof(sc)};
    sc.lpfnWndProc = SliverProc;
    sc.hInstance = instance;
    sc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    sc.hbrBackground = nullptr;
    sc.lpszClassName = kSliverClass;
    RegisterClassExW(&sc);
    state.sliver = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kSliverClass, L"", WS_POPUP,
                                   0, 0, Scale(state.config.sliverW),
                                   Scale(state.config.sliverH), nullptr, nullptr, instance,
                                   nullptr);
    if (state.sliver) {
        DragAcceptFiles(state.sliver, TRUE);
        auto* sliverTarget = new FileDropTarget(state.sliver, true, []() { RestoreFromEdge(); });
        if (SUCCEEDED(RegisterDragDrop(state.sliver, sliverTarget))) state.sliverDrop = sliverTarget;
        else sliverTarget->Release();
        ShowWindow(state.sliver, SW_HIDE);
    }

    AddTrayIcon();

    ACCEL accelEntry = {FVIRTKEY | FCONTROL, 'O', kCmdOpen};
    state.accel = CreateAcceleratorTableW(&accelEntry, 1);

    SetTimer(hwnd, kTimerTick, 120, nullptr);

    bool startCollapsed = state.config.edgeCollapsed && startupFile.empty() && state.sliver != nullptr;
    if (startCollapsed) {
        GetWindowRect(hwnd, &wr);
        HMONITOR mon = MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST);
        int side = state.config.edgeSide;
        if (GetMonitorInfoW(mon, &mi)) {
            state.edgeWork = mi.rcWork;
            if (side != kEdgeLeft && side != kEdgeRight) {
                int leftDist = wr.left - mi.rcWork.left;
                int rightDist = mi.rcWork.right - wr.right;
                side = leftDist <= rightDist ? kEdgeLeft : kEdgeRight;
            }
        } else if (side != kEdgeLeft && side != kEdgeRight) {
            side = kEdgeRight;
        }
        state.edgeSide = side;
        state.edgeRestoreRect = wr;
        CollapseToEdge();
        if (state.sliver) UpdateWindow(state.sliver);
    } else {
        if (state.config.edgeCollapsed) {
            state.edgeCollapsed = false;
            state.edgeSession = false;
            PersistEdgeState();
        }
        bool shown = false;
        if (state.config.fadeIn) {
            shown = AnimateWindow(hwnd, 140, AW_BLEND | AW_ACTIVATE) != FALSE;
        }
        if (!shown) ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    if (!startupFile.empty()) StartHash(startupFile);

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
    if (state.sliverDrop) {
        RevokeDragDrop(state.sliver);
        state.sliverDrop->Release();
        state.sliverDrop = nullptr;
    }
    if (state.sliver) {
        DestroyWindow(state.sliver);
        state.sliver = nullptr;
    }
    if (state.accel) DestroyAcceleratorTable(state.accel);
    DeleteFonts();
    if (state.icon) DestroyIcon(state.icon);
    if (state.iconSm) DestroyIcon(state.iconSm);
    if (state.trayIcon) DestroyIcon(state.trayIcon);
    OleUninitialize();
    GdiplusShutdown(state.gdiToken);
    return 0;
}
