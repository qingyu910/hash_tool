#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

enum class XxhKind { Xxh32, Xxh64, Xxh3_64, Xxh3_128 };

struct AlgoDef {
    std::wstring name;
    std::wstring label;
    bool isCng = false;
    LPCWSTR cngAlg = nullptr;
    XxhKind xxhKind = XxhKind::Xxh64;
    int hexLen = 0;
};

class Hasher {
public:
    virtual ~Hasher() = default;
    virtual bool Update(const void* data, size_t len) = 0;
    virtual bool Finish(std::wstring& outHex) = 0;
    const std::wstring& Error() const { return error_; }

protected:
    std::wstring error_;
};

const std::vector<AlgoDef>& AllAlgoDefs();
bool IsAlgoAvailable(const AlgoDef& def);
std::vector<AlgoDef> ResolveAlgos(const std::vector<std::wstring>& names,
                                  std::vector<std::wstring>& unavailable);
std::unique_ptr<Hasher> MakeHasher(const AlgoDef& def);
