#pragma once

#include <windows.h>

#include <string>
#include <vector>

struct Config {
    bool topmost = true;
    int width = 520;
    int bufferKb = 4096;
    std::vector<std::wstring> hashList;
};

std::wstring GetExeDir();
Config LoadConfig(const std::wstring& iniPath);
void WriteDefaultConfigIfMissing(const std::wstring& iniPath);
