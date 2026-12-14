#include "worker.h"

#include "text_util.h"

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
                 UINT generation) {
    results.clear();
    error.clear();
    bytesRead = 0;

    std::vector<std::unique_ptr<Hasher>> hashers;
    hashers.reserve(algos.size());
    for (const auto& algo : algos) {
        auto hasher = MakeHasher(algo);
        if (!hasher || !hasher->Error().empty()) {
            error = L"初始化算法失败: " + algo.label;
            if (hasher && !hasher->Error().empty()) error += L" (" + hasher->Error() + L")";
            return false;
        }
        hashers.push_back(std::move(hasher));
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法打开文件: " + textutil::FormatWinError(GetLastError());
        return false;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(file, &size)) {
        error = L"获取文件大小失败: " + textutil::FormatWinError(GetLastError());
        CloseHandle(file);
        return false;
    }
    const uint64_t total = (uint64_t)size.QuadPart;
    if (totalOut) totalOut->store(total, std::memory_order_relaxed);

    std::vector<BYTE> buffer((size_t)bufferKb * 1024);
    uint64_t done = 0;
    int lastPercent = -1;

    for (;;) {
        if (cancel && cancel->load()) {
            CloseHandle(file);
            return false;
        }
        DWORD got = 0;
        if (!ReadFile(file, buffer.data(), (DWORD)buffer.size(), &got, nullptr)) {
            DWORD err = GetLastError();
            if (err != ERROR_HANDLE_EOF) {
                error = L"读取文件失败: " + textutil::FormatWinError(err);
                CloseHandle(file);
                return false;
            }
            break;
        }
        if (got == 0) break;

        for (auto& hasher : hashers) {
            if (!hasher->Update(buffer.data(), got)) {
                error = L"计算失败: " + hasher->Error();
                CloseHandle(file);
                return false;
            }
        }
        done += got;
        if (doneOut) doneOut->store(done, std::memory_order_relaxed);

        if (notifyHwnd) {
            int percent = total ? (int)(done * 100 / total) : 100;
            if (percent > 100) percent = 100;
            if (percent != lastPercent) {
                lastPercent = percent;
                PostMessageW(notifyHwnd, kMsgProgress, (WPARAM)percent, (LPARAM)generation);
            }
        }
    }
    CloseHandle(file);
    bytesRead = done;

    results.reserve(hashers.size());
    for (auto& hasher : hashers) {
        std::wstring hex;
        if (!hasher->Finish(hex)) {
            error = L"计算失败: " + hasher->Error();
            results.clear();
            return false;
        }
        results.push_back(std::move(hex));
    }
    return true;
}

void ComputeJob::Run(HWND hwnd, UINT generation) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    uint64_t bytes = 0;
    ComputeFile(path_, algos_, bufferKb_, results_, error_, bytes, &done_, &total_, &cancel_, hwnd,
                generation);
    if (!cancel_.load()) {
        PostMessageW(hwnd, kMsgDone, 0, (LPARAM)generation);
    }
}
