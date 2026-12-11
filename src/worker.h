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
                 std::atomic<uint64_t>* doneOut,
                 std::atomic<uint64_t>* totalOut,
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
    uint64_t Done() const { return done_.load(std::memory_order_relaxed); }
    uint64_t Total() const { return total_.load(std::memory_order_relaxed); }

private:
    std::wstring path_;
    std::vector<AlgoDef> algos_;
    int bufferKb_;
    std::atomic<bool> cancel_{false};
    std::atomic<uint64_t> done_{0};
    std::atomic<uint64_t> total_{0};
    std::vector<std::wstring> results_;
    std::wstring error_;
};
