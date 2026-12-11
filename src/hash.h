#pragma once

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

enum class XxhKind { Xxh32, Xxh64, Xxh3_64, Xxh3_128 };

enum class Backend { Xxh, Md5, Sha1, Sha256, Sha384, Sha512, Sm3 };

struct AlgoDef {
    std::wstring name;
    std::wstring label;
    Backend backend = Backend::Xxh;
    bool preferCng = false;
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
std::vector<AlgoDef> ResolveAlgos(const std::vector<std::wstring>& names);
std::unique_ptr<Hasher> MakeHasher(const AlgoDef& def);
