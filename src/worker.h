#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "hash.h"

enum : UINT {
    kMsgProgress = WM_APP + 1,
    kMsgDone = WM_APP + 2,
};

bool ComputeFile(const std::wstring& path,
                 const std::vector<AlgoDef>& algos,
                 int bufferKb,
                 std::vector<std::wstring>& results,
                 std::wstring& error,
                 uint64_t& bytesRead,
                 std::atomic<bool>* cancel,
                 HWND notifyHwnd,
                 UINT generation);

class ComputeJob {
public:
    ComputeJob(std::wstring path, std::vector<AlgoDef> algos, int bufferKb)
        : path_(std::move(path)), algos_(std::move(algos)), bufferKb_(bufferKb) {}

    void Run(HWND hwnd, UINT generation);
    void Cancel() { cancel_.store(true); }

    const std::vector<std::wstring>& Results() const { return results_; }
    const std::wstring& Error() const { return error_; }

private:
    std::wstring path_;
    std::vector<AlgoDef> algos_;
    int bufferKb_;
    std::atomic<bool> cancel_{false};
    std::vector<std::wstring> results_;
    std::wstring error_;
};
