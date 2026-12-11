#include <windows.h>

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "hash.h"
#include "worker.h"

namespace {

const wchar_t kWindowClass[] = L"QingyuHashToolWindow";
const wchar_t kWindowTitle[] = L"Hash";

enum ControlId : int {
    kIdFileButton = 1000,
    kIdPathEdit,
    kIdPathCopy,
    kIdProgress,
    kIdHashBase = 2000,
};

struct AppState {
    HWND hwnd = nullptr;
    HWND fileButton = nullptr;
    HWND pathEdit = nullptr;
    HWND pathCopy = nullptr;
    HWND progress = nullptr;
    std::vector<HWND> labels;
    std::vector<HWND> edits;
    std::vector<HWND> copies;
    std::vector<AlgoDef> algos;
    Config config;
    HFONT fontUi = nullptr;
    HFONT fontMono = nullptr;
    int dpi = 96;
    std::wstring iniPath;
    std::thread worker;
    std::atomic<bool> cancel{false};
    std::unique_ptr<ComputeJob> job;
    UINT generation = 0;
};

AppState* g_app = nullptr;

int Scale(int value) { return MulDiv(value, g_app->dpi, 96); }

HFONT CreateUiFont(int dpi) {
    return CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

HFONT CreateMonoFont(int dpi) {
    return CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
}

std::wstring GetControlText(HWND control) {
    int len = GetWindowTextLengthW(control);
    if (len <= 0) return std::wstring();
    std::wstring text;
    text.resize((size_t)len + 1);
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

void ApplyFonts() {
    auto setFont = [](HWND control, HFONT font) {
        if (control) SendMessageW(control, WM_SETFONT, (WPARAM)font, TRUE);
    };
    setFont(g_app->fileButton, g_app->fontUi);
    setFont(g_app->pathEdit, g_app->fontUi);
    setFont(g_app->pathCopy, g_app->fontUi);
    for (HWND label : g_app->labels) setFont(label, g_app->fontUi);
    for (HWND edit : g_app->edits) setFont(edit, g_app->fontMono);
    for (HWND copy : g_app->copies) setFont(copy, g_app->fontUi);
}

int MeasureLabelWidth() {
    HDC dc = GetDC(g_app->hwnd);
    HGDIOBJ old = SelectObject(dc, g_app->fontUi);
    int maxWidth = 0;
    for (const auto& algo : g_app->algos) {
        std::wstring text = algo.label + L":";
        SIZE size = {};
        GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &size);
        if (size.cx > maxWidth) maxWidth = size.cx;
    }
    SelectObject(dc, old);
    ReleaseDC(g_app->hwnd, dc);
    return maxWidth + Scale(10);
}

int RequiredClientHeight() {
    const int margin = Scale(12);
    const int gap = Scale(8);
    const int rowH = Scale(30);
    const int progH = Scale(10);
    int height = margin + rowH + Scale(8) + progH + Scale(12);
    for (size_t i = 0; i < g_app->algos.size(); ++i) height += rowH + gap;
    height -= gap;
    height += margin;
    return height;
}

void Layout() {
    RECT rc = {};
    GetClientRect(g_app->hwnd, &rc);
    const int margin = Scale(12);
    const int gap = Scale(8);
    const int rowH = Scale(30);
    const int btnW = Scale(96);
    const int copyW = Scale(60);
    const int progH = Scale(10);
    const int contentW = rc.right - 2 * margin;
    int y = margin;

    MoveWindow(g_app->fileButton, margin, y, btnW, rowH, TRUE);
    int pathX = margin + btnW + gap;
    int pathW = contentW - btnW - 2 * gap - copyW;
    if (pathW < Scale(80)) pathW = Scale(80);
    MoveWindow(g_app->pathEdit, pathX, y, pathW, rowH, TRUE);
    MoveWindow(g_app->pathCopy, rc.right - margin - copyW, y, copyW, rowH, TRUE);

    y += rowH + Scale(8);
    MoveWindow(g_app->progress, margin, y, contentW, progH, TRUE);
    y += progH + Scale(12);

    int labelW = MeasureLabelWidth();
    for (size_t i = 0; i < g_app->algos.size(); ++i) {
        MoveWindow(g_app->labels[i], margin, y, labelW, rowH, TRUE);
        int editX = margin + labelW + gap;
        int editW = contentW - labelW - 2 * gap - copyW;
        MoveWindow(g_app->edits[i], editX, y, editW, rowH, TRUE);
        MoveWindow(g_app->copies[i], rc.right - margin - copyW, y, copyW, rowH, TRUE);
        y += rowH + gap;
    }
}

void FitWindow() {
    RECT rc = {0, 0, Scale(g_app->config.width), RequiredClientHeight()};
    DWORD style = (DWORD)GetWindowLongPtrW(g_app->hwnd, GWL_STYLE);
    DWORD exStyle = (DWORD)GetWindowLongPtrW(g_app->hwnd, GWL_EXSTYLE);
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
    SetWindowPos(g_app->hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

HWND CreateControl(const wchar_t* className, const wchar_t* text, DWORD style, DWORD exStyle,
                   int id, HINSTANCE instance) {
    return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                           g_app->hwnd, (HMENU)(INT_PTR)id, instance, nullptr);
}

void CreateControls(HINSTANCE instance) {
    g_app->fileButton = CreateControl(L"BUTTON", L"选择文件", WS_TABSTOP | BS_PUSHBUTTON, 0,
                                      kIdFileButton, instance);
    g_app->pathEdit = CreateControl(L"EDIT", L"", WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                    WS_EX_CLIENTEDGE, kIdPathEdit, instance);
    g_app->pathCopy = CreateControl(L"BUTTON", L"复制", WS_TABSTOP | BS_PUSHBUTTON, 0,
                                    kIdPathCopy, instance);

    g_app->progress = CreateControl(PROGRESS_CLASSW, nullptr, PBS_SMOOTH, 0, kIdProgress, instance);
    SendMessageW(g_app->progress, PBM_SETRANGE32, 0, 100);

    for (size_t i = 0; i < g_app->algos.size(); ++i) {
        std::wstring labelText = g_app->algos[i].label + L":";
        int base = kIdHashBase + (int)i * 3;

        HWND label = CreateControl(L"STATIC", labelText.c_str(), SS_RIGHT | SS_CENTERIMAGE, 0,
                                   base, instance);
        HWND edit = CreateControl(L"EDIT", L"", WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
                                  WS_EX_CLIENTEDGE, base + 1, instance);
        HWND copy = CreateControl(L"BUTTON", L"复制", WS_TABSTOP | BS_PUSHBUTTON, 0, base + 2,
                                  instance);

        g_app->labels.push_back(label);
        g_app->edits.push_back(edit);
        g_app->copies.push_back(copy);
    }
    ApplyFonts();
}

void CancelWorker() {
    if (g_app->worker.joinable()) {
        g_app->cancel = true;
        g_app->worker.join();
    }
}

void StartHash(const std::wstring& path) {
    CancelWorker();
    g_app->generation++;

    SetWindowTextW(g_app->pathEdit, path.c_str());
    SendMessageW(g_app->pathEdit, EM_SETSEL, 0, 0);
    for (HWND edit : g_app->edits) {
        SetWindowTextW(edit, L"");
        SendMessageW(edit, EM_SETSEL, 0, 0);
    }
    SendMessageW(g_app->progress, PBM_SETPOS, 0, 0);

    if (g_app->algos.empty()) return;

    g_app->cancel = false;
    g_app->job = std::make_unique<ComputeJob>(path, g_app->algos, g_app->config.bufferKb);
    UINT generation = g_app->generation;
    HWND hwnd = g_app->hwnd;
    ComputeJob* job = g_app->job.get();
    std::atomic<bool>* cancel = &g_app->cancel;
    g_app->worker = std::thread([hwnd, generation, job, cancel]() {
        job->Run(hwnd, generation, cancel);
    });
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

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCCREATE:
            g_app->hwnd = hwnd;
            break;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == kIdFileButton) {
                std::wstring path;
                if (PickFile(path)) StartHash(path);
                return 0;
            }
            if (id == kIdPathCopy) {
                CopyTextToClipboard(hwnd, GetControlText(g_app->pathEdit));
                return 0;
            }
            if (id >= kIdHashBase) {
                int index = (id - kIdHashBase) / 3;
                if (index >= 0 && (size_t)index < g_app->edits.size() &&
                    id == kIdHashBase + index * 3 + 2) {
                    CopyTextToClipboard(hwnd, GetControlText(g_app->edits[index]));
                }
                return 0;
            }
            break;
        }

        case WM_DROPFILES: {
            HDROP drop = (HDROP)wParam;
            UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            UINT pathLen = count > 0 ? DragQueryFileW(drop, 0, nullptr, 0) : 0;
            if (pathLen > 0) {
                std::wstring path(pathLen + 1, L'\0');
                DragQueryFileW(drop, 0, path.data(), pathLen + 1);
                path.resize(pathLen);
                DragFinish(drop);
                StartHash(path);
                return 0;
            }
            DragFinish(drop);
            return 0;
        }

        case kMsgProgress:
            if ((UINT)lParam == g_app->generation) {
                SendMessageW(g_app->progress, PBM_SETPOS, (WPARAM)wParam, 0);
            }
            return 0;

        case kMsgDone:
            if ((UINT)lParam != g_app->generation) return 0;
            if (g_app->worker.joinable()) g_app->worker.join();
            if (!g_app->job) return 0;
            if (!g_app->job->Error().empty()) {
                MessageBoxW(hwnd, g_app->job->Error().c_str(), kWindowTitle,
                            MB_ICONERROR | MB_OK);
                SendMessageW(g_app->progress, PBM_SETPOS, 0, 0);
            } else {
                const auto& results = g_app->job->Results();
                for (size_t i = 0; i < g_app->edits.size() && i < results.size(); ++i) {
                    SetWindowTextW(g_app->edits[i], results[i].c_str());
                    SendMessageW(g_app->edits[i], EM_SETSEL, 0, 0);
                }
                SendMessageW(g_app->progress, PBM_SETPOS, 100, 0);
            }
            return 0;

        case WM_DPICHANGED: {
            g_app->dpi = HIWORD(wParam);
            if (!g_app->fontUi) return 0;
            DeleteObject(g_app->fontUi);
            DeleteObject(g_app->fontMono);
            g_app->fontUi = CreateUiFont(g_app->dpi);
            g_app->fontMono = CreateMonoFont(g_app->dpi);
            ApplyFonts();
            RECT* suggested = (RECT*)lParam;
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            FitWindow();
            Layout();
            return 0;
        }

        case WM_CLOSE:
            CancelWorker();
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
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

    std::vector<std::wstring> unavailable;
    std::vector<AlgoDef> algos = ResolveAlgos(config.hashList, unavailable);

    std::vector<std::wstring> results;
    std::wstring error;
    uint64_t bytes = 0;
    bool ok = ComputeFile(file, algos, config.bufferKb, results, error, bytes, nullptr, nullptr, 0);

    for (const auto& label : unavailable) emit("# skipped=" + ToUtf8(label) + "\r\n");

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

    std::vector<std::wstring> unavailable;
    state.algos = ResolveAlgos(state.config.hashList, unavailable);

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kWindowClass;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle,
                                WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                CW_USEDEFAULT, CW_USEDEFAULT, 600, 400, nullptr, nullptr, instance,
                                nullptr);
    if (!hwnd) return 1;

    state.dpi = GetDpiForWindow(hwnd);
    if (state.dpi <= 0) state.dpi = 96;
    state.fontUi = CreateUiFont(state.dpi);
    state.fontMono = CreateMonoFont(state.dpi);

    CreateControls(instance);
    FitWindow();
    Layout();
    DragAcceptFiles(hwnd, TRUE);

    if (state.config.topmost) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    if (!unavailable.empty()) {
        std::wstring listText;
        for (const auto& item : unavailable) {
            if (!listText.empty()) listText += L", ";
            listText += item;
        }
        std::wstring text = L"以下算法在当前系统不可用，已跳过: " + listText;
        MessageBoxW(hwnd, text.c_str(), kWindowTitle, MB_ICONINFORMATION | MB_OK);
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CancelWorker();
    if (state.fontUi) DeleteObject(state.fontUi);
    if (state.fontMono) DeleteObject(state.fontMono);
    return 0;
}
