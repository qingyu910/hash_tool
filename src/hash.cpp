#include "hash.h"

#include <bcrypt.h>

#include <cstdint>
#include <cstdio>

#include "xxhash.h"

#ifndef BCRYPT_SM3_ALGORITHM
#define BCRYPT_SM3_ALGORITHM L"SM3"
#endif

namespace {

const AlgoDef kDefs[] = {
    {L"xxh_32", L"XXH-32", false, nullptr, XxhKind::Xxh32, 8},
    {L"xxh", L"XXH", false, nullptr, XxhKind::Xxh64, 16},
    {L"xxh3_64", L"XXH3-64", false, nullptr, XxhKind::Xxh3_64, 16},
    {L"xxh3", L"XXH3", false, nullptr, XxhKind::Xxh3_128, 32},
    {L"md5", L"MD5", true, BCRYPT_MD5_ALGORITHM, XxhKind::Xxh64, 32},
    {L"sha1", L"SHA1", true, BCRYPT_SHA1_ALGORITHM, XxhKind::Xxh64, 40},
    {L"sha256", L"SHA256", true, BCRYPT_SHA256_ALGORITHM, XxhKind::Xxh64, 64},
    {L"sha384", L"SHA384", true, BCRYPT_SHA384_ALGORITHM, XxhKind::Xxh64, 96},
    {L"sha512", L"SHA512", true, BCRYPT_SHA512_ALGORITHM, XxhKind::Xxh64, 128},
    {L"sm3", L"SM3", true, BCRYPT_SM3_ALGORITHM, XxhKind::Xxh64, 64},
};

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

std::wstring HexU64(uint64_t value) {
    static const wchar_t kHex[] = L"0123456789abcdef";
    wchar_t buf[17];
    for (int i = 15; i >= 0; --i) {
        buf[i] = kHex[value & 0xF];
        value >>= 4;
    }
    return std::wstring(buf, buf + 16);
}

class CngHasher final : public Hasher {
public:
    explicit CngHasher(LPCWSTR alg) {
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg_, alg, nullptr, 0))) {
            error_ = L"BCryptOpenAlgorithmProvider failed";
            return;
        }
        DWORD cb = 0;
        DWORD objLen = 0;
        BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &cb, 0);
        BCryptGetProperty(alg_, BCRYPT_HASH_LENGTH, (PUCHAR)&digestLen_, sizeof(digestLen_), &cb, 0);
        obj_.resize(objLen);
        if (!BCRYPT_SUCCESS(BCryptCreateHash(alg_, &hash_, obj_.data(), objLen, nullptr, 0, 0))) {
            error_ = L"BCryptCreateHash failed";
            return;
        }
    }

    ~CngHasher() override {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }

    bool Update(const void* data, size_t len) override {
        if (!hash_ || digestLen_ == 0) return false;
        if (len == 0) return true;
        if (!BCRYPT_SUCCESS(BCryptHashData(hash_, (PUCHAR)data, (ULONG)len, 0))) {
            error_ = L"BCryptHashData failed";
            return false;
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        if (!hash_ || digestLen_ == 0) return false;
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
};

class XxhHasher final : public Hasher {
public:
    explicit XxhHasher(XxhKind kind) : kind_(kind) {
        switch (kind_) {
            case XxhKind::Xxh32:
                s32_ = XXH32_createState();
                if (!s32_ || XXH32_reset(s32_, 0) != XXH_OK) error_ = L"XXH32 init failed";
                break;
            case XxhKind::Xxh64:
                s64_ = XXH64_createState();
                if (!s64_ || XXH64_reset(s64_, 0) != XXH_OK) error_ = L"XXH64 init failed";
                break;
            case XxhKind::Xxh3_64:
            case XxhKind::Xxh3_128:
                s3_ = XXH3_createState();
                if (!s3_ || XXH3_64bits_reset(s3_) != XXH_OK) error_ = L"XXH3 init failed";
                break;
        }
    }

    ~XxhHasher() override {
        if (s32_) XXH32_freeState(s32_);
        if (s64_) XXH64_freeState(s64_);
        if (s3_) XXH3_freeState(s3_);
    }

    bool Update(const void* data, size_t len) override {
        if (!error_.empty()) return false;
        switch (kind_) {
            case XxhKind::Xxh32:
                return XXH32_update(s32_, data, len) == XXH_OK;
            case XxhKind::Xxh64:
                return XXH64_update(s64_, data, len) == XXH_OK;
            case XxhKind::Xxh3_64:
            case XxhKind::Xxh3_128:
                return XXH3_64bits_update(s3_, data, len) == XXH_OK;
        }
        return false;
    }

    bool Finish(std::wstring& outHex) override {
        if (!error_.empty()) return false;
        switch (kind_) {
            case XxhKind::Xxh32: {
                wchar_t buf[9] = {};
                swprintf_s(buf, 9, L"%08x", (unsigned)XXH32_digest(s32_));
                outHex = buf;
                return true;
            }
            case XxhKind::Xxh64:
                outHex = HexU64(XXH64_digest(s64_));
                return true;
            case XxhKind::Xxh3_64:
                outHex = HexU64(XXH3_64bits_digest(s3_));
                return true;
            case XxhKind::Xxh3_128: {
                XXH128_hash_t h = XXH3_128bits_digest(s3_);
                outHex = HexU64(h.high64) + HexU64(h.low64);
                return true;
            }
        }
        return false;
    }

private:
    XxhKind kind_;
    XXH32_state_t* s32_ = nullptr;
    XXH64_state_t* s64_ = nullptr;
    XXH3_state_t* s3_ = nullptr;
};

}  // namespace

const std::vector<AlgoDef>& AllAlgoDefs() {
    static const std::vector<AlgoDef> defs(kDefs, kDefs + sizeof(kDefs) / sizeof(kDefs[0]));
    return defs;
}

bool IsAlgoAvailable(const AlgoDef& def) {
    if (!def.isCng) return true;
    BCRYPT_ALG_HANDLE h = nullptr;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&h, def.cngAlg, nullptr, 0);
    if (BCRYPT_SUCCESS(status)) {
        BCryptCloseAlgorithmProvider(h, 0);
        return true;
    }
    return false;
}

std::vector<AlgoDef> ResolveAlgos(const std::vector<std::wstring>& names,
                                  std::vector<std::wstring>& unavailable) {
    std::vector<AlgoDef> out;
    for (const auto& name : names) {
        std::wstring canonical = name;
        if (canonical == L"xxh_64") canonical = L"xxh";
        else if (canonical == L"xxh3_128") canonical = L"xxh3";

        const AlgoDef* def = nullptr;
        for (const auto& d : AllAlgoDefs()) {
            if (d.name == canonical) {
                def = &d;
                break;
            }
        }
        if (!def) continue;

        bool dup = false;
        for (const auto& existing : out) {
            if (existing.name == def->name) {
                dup = true;
                break;
            }
        }
        if (dup) continue;

        if (!IsAlgoAvailable(*def)) {
            unavailable.push_back(def->label);
            continue;
        }
        out.push_back(*def);
    }
    return out;
}

std::unique_ptr<Hasher> MakeHasher(const AlgoDef& def) {
    if (def.isCng) return std::make_unique<CngHasher>(def.cngAlg);
    return std::make_unique<XxhHasher>(def.xxhKind);
}
