#pragma once

#include <windows.h>

#include <string>
#include <vector>

struct Config {
    bool topmost = true;
    int width = 420;
    int bufferKb = 4096;
    std::vector<std::wstring> hashList;

    int theme = 0;  // 0 auto, 1 dark, 2 light
    COLORREF accent = RGB(0x5E, 0x9B, 0xD8);
    bool minimizeToTray = true;
    bool fadeIn = true;
    int undoSeconds = 5;
    int sliverW = 8;
    int sliverH = 80;
    bool edgeCollapsed = false;
    int edgeSide = 0;  // 1 left, 2 right
    int x = 0;
    int y = 0;
    bool hasPos = false;
};

std::wstring GetExeDir();
Config LoadConfig(const std::wstring& iniPath);
void WriteDefaultConfigIfMissing(const std::wstring& iniPath);
