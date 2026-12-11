#include "hash.h"

#include <cstdint>
#include <cstdio>

#include "cng.h"
#include "digest.h"
#include "xxhash.h"

namespace {

const AlgoDef kDefs[] = {
    {L"xxh_32", L"XXH-32", Backend::Xxh, false, nullptr, XxhKind::Xxh32, 8},
    {L"xxh", L"XXH", Backend::Xxh, false, nullptr, XxhKind::Xxh64, 16},
    {L"xxh3_64", L"XXH3-64", Backend::Xxh, false, nullptr, XxhKind::Xxh3_64, 16},
    {L"xxh3", L"XXH3", Backend::Xxh, false, nullptr, XxhKind::Xxh3_128, 32},
    {L"md5", L"MD5", Backend::Md5, true, L"MD5", XxhKind::Xxh64, 32},
    {L"sha1", L"SHA1", Backend::Sha1, true, L"SHA1", XxhKind::Xxh64, 40},
    {L"sha256", L"SHA256", Backend::Sha256, true, L"SHA256", XxhKind::Xxh64, 64},
    {L"sha384", L"SHA384", Backend::Sha384, true, L"SHA384", XxhKind::Xxh64, 96},
    {L"sha512", L"SHA512", Backend::Sha512, true, L"SHA512", XxhKind::Xxh64, 128},
    {L"sm3", L"SM3", Backend::Sm3, true, L"SM3", XxhKind::Xxh64, 64},
};

bool ForceBuiltin() {
    static const bool forced = []() {
        wchar_t value[8] = {};
        DWORD len = GetEnvironmentVariableW(L"HASHTOOL_FORCE_BUILTIN", value, 8);
        return len == 1 && value[0] == L'1';
    }();
    return forced;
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

std::vector<AlgoDef> ResolveAlgos(const std::vector<std::wstring>& names) {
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
        out.push_back(*def);
    }
    return out;
}

std::unique_ptr<Hasher> MakeHasher(const AlgoDef& def) {
    if (def.backend == Backend::Xxh) return std::make_unique<XxhHasher>(def.xxhKind);
    if (def.backend == Backend::Sha1 && CpuHasShaNi()) {
        return CreateDigestHasher(Backend::Sha1);
    }
    if (def.preferCng && def.cngAlg && !ForceBuiltin()) {
        if (auto hasher = CreateCngHasher(def.cngAlg)) return hasher;
    }
    return CreateDigestHasher(def.backend);
}
