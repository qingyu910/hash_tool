#include "config.h"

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

    int width = GetPrivateProfileIntW(L"ui", L"width", 520, ini);
    if (width < 320) width = 320;
    if (width > 2000) width = 2000;
    cfg.width = width;

    int bufferKb = GetPrivateProfileIntW(L"ui", L"buffer_kb", 4096, ini);
    if (bufferKb < 64) bufferKb = 64;
    if (bufferKb > 65536) bufferKb = 65536;
    cfg.bufferKb = bufferKb;

    wchar_t list[512] = {};
    GetPrivateProfileStringW(L"hash", L"list", kDefaultList, list, 512, ini);
    cfg.hashList = SplitList(list);
    if (cfg.hashList.empty()) cfg.hashList = SplitList(kDefaultList);
    return cfg;
}

void WriteDefaultConfigIfMissing(const std::wstring& iniPath) {
    if (GetFileAttributesW(iniPath.c_str()) != INVALID_FILE_ATTRIBUTES) return;

    static const char kDefaultIni[] =
        "; Hash Tool configuration\r\n"
        "; width / buffer_kb are in pixels / KB at 96 DPI\r\n"
        "; list = comma separated algorithm names, order defines UI row order\r\n"
        "; supported: xxh xxh_32 xxh_64 xxh3 xxh3_64 xxh3_128 md5 sha1 sha256 sha384 sha512 sm3\r\n"
        "[ui]\r\n"
        "topmost=1\r\n"
        "width=520\r\n"
        "buffer_kb=4096\r\n"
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
