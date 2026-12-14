#include "config.h"

#include <cwchar>
#include <cwctype>

namespace {

const wchar_t kDefaultList[] = L"xxh,xxh3,md5,sha1";

std::vector<std::wstring> SplitList(const std::wstring& text) {
    std::vector<std::wstring> out;
    std::wstring cur;
    auto flush = [&]() {
        if (cur.empty()) return;
        for (wchar_t& ch : cur) ch = (wchar_t)towlower(ch);
        for (const auto& item : out) {
            if (item == cur) {
                cur.clear();
                return;
            }
        }
        out.push_back(cur);
        cur.clear();
    };
    for (wchar_t ch : text) {
        if (ch == L',' || iswspace(ch)) {
            flush();
        } else {
            cur.push_back(ch);
        }
    }
    flush();
    return out;
}

bool ParseColor(const wchar_t* text, COLORREF* out) {
    if (!text || !*text) return false;
    if (*text == L'#') ++text;
    wchar_t* end = nullptr;
    unsigned long value = wcstoul(text, &end, 16);
    if (end == text || *end != 0 || value > 0xFFFFFFul) return false;
    *out = RGB((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
    return true;
}

}  // namespace

std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, n);
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : path.substr(0, pos);
}

Config LoadConfig(const std::wstring& iniPath) {
    Config cfg;
    const wchar_t* ini = iniPath.c_str();

    cfg.topmost = GetPrivateProfileIntW(L"ui", L"topmost", 1, ini) != 0;

    int width = GetPrivateProfileIntW(L"ui", L"width", 420, ini);
    if (width < 380) width = 380;
    if (width > 1000) width = 1000;
    cfg.width = width;

    int bufferKb = GetPrivateProfileIntW(L"ui", L"buffer_kb", 4096, ini);
    if (bufferKb < 64) bufferKb = 64;
    if (bufferKb > 65536) bufferKb = 65536;
    cfg.bufferKb = bufferKb;

    wchar_t list[512] = {};
    GetPrivateProfileStringW(L"hash", L"list", kDefaultList, list, 512, ini);
    cfg.hashList = SplitList(list);
    if (cfg.hashList.empty()) cfg.hashList = SplitList(kDefaultList);

    wchar_t theme[16] = {};
    GetPrivateProfileStringW(L"ui", L"theme", L"auto", theme, 16, ini);
    if (_wcsicmp(theme, L"dark") == 0) cfg.theme = 1;
    else if (_wcsicmp(theme, L"light") == 0) cfg.theme = 2;
    else cfg.theme = 0;

    wchar_t accent[16] = {};
    GetPrivateProfileStringW(L"ui", L"accent", L"", accent, 16, ini);
    COLORREF accentColor = cfg.accent;
    if (ParseColor(accent, &accentColor)) cfg.accent = accentColor;

    cfg.minimizeToTray = GetPrivateProfileIntW(L"ui", L"minimize_to_tray", 1, ini) != 0;
    cfg.fadeIn = GetPrivateProfileIntW(L"ui", L"fade", 1, ini) != 0;

    int undoSeconds = GetPrivateProfileIntW(L"ui", L"undo_seconds", 5, ini);
    if (undoSeconds < 2) undoSeconds = 2;
    if (undoSeconds > 30) undoSeconds = 30;
    cfg.undoSeconds = undoSeconds;

    int sliverW = GetPrivateProfileIntW(L"ui", L"sliver_w", 8, ini);
    if (sliverW < 6) sliverW = 6;
    if (sliverW > 16) sliverW = 16;
    cfg.sliverW = sliverW;

    int sliverH = GetPrivateProfileIntW(L"ui", L"sliver_h", 80, ini);
    if (sliverH < 60) sliverH = 60;
    if (sliverH > 240) sliverH = 240;
    cfg.sliverH = sliverH;

    cfg.edgeCollapsed = GetPrivateProfileIntW(L"ui", L"edge", 0, ini) != 0;
    wchar_t edgeSide[16] = {};
    GetPrivateProfileStringW(L"ui", L"edge_side", L"right", edgeSide, 16, ini);
    if (_wcsicmp(edgeSide, L"left") == 0) cfg.edgeSide = 1;
    else if (_wcsicmp(edgeSide, L"right") == 0) cfg.edgeSide = 2;
    else cfg.edgeSide = 0;

    wchar_t xbuf[16] = {};
    wchar_t ybuf[16] = {};
    GetPrivateProfileStringW(L"ui", L"x", L"", xbuf, 16, ini);
    GetPrivateProfileStringW(L"ui", L"y", L"", ybuf, 16, ini);
    if (xbuf[0] && ybuf[0]) {
        cfg.x = _wtoi(xbuf);
        cfg.y = _wtoi(ybuf);
        cfg.hasPos = true;
    }
    return cfg;
}

void WriteDefaultConfigIfMissing(const std::wstring& iniPath) {
    if (GetFileAttributesW(iniPath.c_str()) != INVALID_FILE_ATTRIBUTES) return;

    static const char kDefaultIni[] =
        "; Hash Tool configuration\r\n"
        "; width / buffer_kb are in pixels at 96 DPI / KB\r\n"
        "; list = comma separated algorithm names, order defines UI row order\r\n"
        "; supported: xxh xxh_32 xxh_64 xxh3 xxh3_64 xxh3_128 md5 sha1 sha256 sha384 sha512 sm3\r\n"
        "; theme = auto | dark | light; accent = #RRGGBB\r\n"
        "[ui]\r\n"
        "topmost=1\r\n"
        "width=420\r\n"
        "buffer_kb=4096\r\n"
        "theme=auto\r\n"
        "accent=#5E9BD8\r\n"
        "minimize_to_tray=1\r\n"
        "fade=1\r\n"
        "undo_seconds=5\r\n"
        "sliver_w=8\r\n"
        "sliver_h=80\r\n"
        "edge=0\r\n"
        "edge_side=right\r\n"
        "\r\n"
        "[hash]\r\n"
        "list=xxh,xxh3,md5,sha1\r\n";

    HANDLE file = CreateFileW(iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, kDefaultIni, (DWORD)(sizeof(kDefaultIni) - 1), &written, nullptr);
    CloseHandle(file);
}
