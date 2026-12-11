#include "cng.h"

#include <bcrypt.h>

#include <cstdint>
#include <vector>

namespace {

std::wstring HexBytes(const BYTE* data, DWORD len) {
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve((size_t)len * 2);
    for (DWORD i = 0; i < len; ++i) {
        out.push_back(kHex[data[i] >> 4]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

class CngHasher final : public Hasher {
public:
    explicit CngHasher(LPCWSTR algorithm) {
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg_, algorithm, nullptr, 0))) return;
        DWORD cb = 0;
        DWORD objLen = 0;
        if (!BCRYPT_SUCCESS(BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen,
                                             sizeof(objLen), &cb, 0))) {
            return;
        }
        if (!BCRYPT_SUCCESS(BCryptGetProperty(alg_, BCRYPT_HASH_LENGTH, (PUCHAR)&digestLen_,
                                             sizeof(digestLen_), &cb, 0))) {
            return;
        }
        obj_.resize(objLen);
        if (!BCRYPT_SUCCESS(
                BCryptCreateHash(alg_, &hash_, obj_.data(), objLen, nullptr, 0, 0))) {
            return;
        }
        ready_ = true;
    }

    ~CngHasher() override {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }

    bool Ready() const { return ready_; }

    bool Update(const void* data, size_t len) override {
        if (!ready_) return false;
        if (len == 0) return true;
        if (!BCRYPT_SUCCESS(BCryptHashData(hash_, (PUCHAR)data, (ULONG)len, 0))) {
            error_ = L"BCryptHashData failed";
            return false;
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        if (!ready_) return false;
        std::vector<BYTE> digest(digestLen_);
        if (!BCRYPT_SUCCESS(BCryptFinishHash(hash_, digest.data(), digestLen_, 0))) {
            error_ = L"BCryptFinishHash failed";
            return false;
        }
        outHex = HexBytes(digest.data(), digestLen_);
        return true;
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<BYTE> obj_;
    DWORD digestLen_ = 0;
    bool ready_ = false;
};

}  // namespace

std::unique_ptr<Hasher> CreateCngHasher(LPCWSTR algorithm) {
    auto hasher = std::make_unique<CngHasher>(algorithm);
    if (!hasher->Ready()) return nullptr;
    return hasher;
}
