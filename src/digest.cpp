#include "digest.h"

#include <immintrin.h>
#include <intrin.h>

#include <cstring>

namespace {

using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;

const u32 kMd5T[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

const u32 kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

const u32 kSha256IV[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
};

const u64 kSha512K[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

const u64 kSha512IV[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull,
};

const u64 kSha384IV[8] = {
    0xcbbb9d5dc1059ed8ull, 0x629a292a367cd507ull, 0x9159015a3070dd17ull, 0x152fecd8f70e5939ull,
    0x67332667ffc00b31ull, 0x8eb44a8768581511ull, 0xdb0c2e0d64f98fa7ull, 0x47b5481dbefa4fa4ull,
};

const u32 kSm3IV[8] = {
    0x7380166fu, 0x4914b2b9u, 0x172442d7u, 0xda8a0600u,
    0xa96f30bcu, 0x163138aau, 0xe38dee4du, 0xb0fb0e4eu,
};

u32 Rotl32(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
u32 Rotr32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
u64 Rotr64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

u32 LoadLE32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

u32 LoadBE32(const u8* p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

u64 LoadBE64(const u8* p) {
    u64 v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

void StoreLE32(u8* p, u32 v) {
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

void StoreBE32(u8* p, u32 v) {
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
}

void StoreBE64(u8* p, u64 v) {
    for (int i = 7; i >= 0; --i) {
        p[i] = (u8)v;
        v >>= 8;
    }
}

std::wstring HexBytes(const u8* data, size_t len) {
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[data[i] >> 4]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

class Md5Hasher final : public Hasher {
public:
    Md5Hasher() {
        state_[0] = 0x67452301u;
        state_[1] = 0xefcdab89u;
        state_[2] = 0x98badcfeu;
        state_[3] = 0x10325476u;
    }

    bool Update(const void* data, size_t len) override {
        const u8* p = static_cast<const u8*>(data);
        total_ += len;
        while (len > 0) {
            size_t take = sizeof(buf_) - fill_;
            if (take > len) take = len;
            memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            len -= take;
            if (fill_ == sizeof(buf_)) {
                Block(buf_);
                fill_ = 0;
            }
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        u64 bits = total_ * 8;
        u8 pad[72] = {};
        size_t padLen = fill_ < 56 ? 56 - fill_ : 120 - fill_;
        pad[0] = 0x80;
        StoreLE64(pad + padLen, bits);
        Update(pad, padLen + 8);
        u8 out[16];
        for (int i = 0; i < 4; ++i) StoreLE32(out + i * 4, state_[i]);
        outHex = HexBytes(out, sizeof(out));
        return true;
    }

private:
    static void StoreLE64(u8* p, u64 v) {
        for (int i = 0; i < 8; ++i) {
            p[i] = (u8)v;
            v >>= 8;
        }
    }

    void Block(const u8* block) {
        u32 m[16];
        for (int i = 0; i < 16; ++i) m[i] = LoadLE32(block + i * 4);
        static const int kS[64] = {
            7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
            5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
            4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
            6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
        };
        u32 a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        for (int i = 0; i < 64; ++i) {
            u32 f;
            int g;
            if (i < 16) {
                f = (b & c) | (~b & d);
                g = i;
            } else if (i < 32) {
                f = (d & b) | (~d & c);
                g = (5 * i + 1) & 15;
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = (3 * i + 5) & 15;
            } else {
                f = c ^ (b | ~d);
                g = (7 * i) & 15;
            }
            u32 tmp = d;
            d = c;
            c = b;
            b = b + Rotl32(a + f + kMd5T[i] + m[g], kS[i]);
            a = tmp;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
    }

    u32 state_[4];
    u64 total_ = 0;
    u8 buf_[64];
    size_t fill_ = 0;
};

class Sha1Hasher final : public Hasher {
public:
    Sha1Hasher() {
        state_[0] = 0x67452301u;
        state_[1] = 0xefcdab89u;
        state_[2] = 0x98badcfeu;
        state_[3] = 0x10325476u;
        state_[4] = 0xc3d2e1f0u;
        useNi_ = CpuHasShaNi();
    }

    bool Update(const void* data, size_t len) override {
        const u8* p = static_cast<const u8*>(data);
        total_ += len;
        while (len > 0) {
            size_t take = sizeof(buf_) - fill_;
            if (take > len) take = len;
            memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            len -= take;
            if (fill_ == sizeof(buf_)) {
                if (useNi_) {
                    BlockNi(buf_);
                } else {
                    BlockPortable(buf_);
                }
                fill_ = 0;
            }
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        u64 bits = total_ * 8;
        u8 pad[72] = {};
        size_t padLen = fill_ < 56 ? 56 - fill_ : 120 - fill_;
        pad[0] = 0x80;
        StoreBE64(pad + padLen, bits);
        Update(pad, padLen + 8);
        u8 out[20];
        for (int i = 0; i < 5; ++i) StoreBE32(out + i * 4, state_[i]);
        outHex = HexBytes(out, sizeof(out));
        return true;
    }

private:
    void BlockPortable(const u8* block) {
        u32 w[80];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE32(block + i * 4);
        for (int i = 16; i < 80; ++i) w[i] = Rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        u32 a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
        for (int i = 0; i < 80; ++i) {
            u32 f;
            u32 k;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5a827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ed9eba1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8f1bbcdcu;
            } else {
                f = b ^ c ^ d;
                k = 0xca62c1d6u;
            }
            u32 tmp = Rotl32(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = Rotl32(b, 30);
            b = a;
            a = tmp;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
    }

    void BlockNi(const u8* block) {
        // Adapted from sha1-x86.c (public domain, Jeffrey Walton),
        // based on Intel and miTLS SHA extension samples.
        __m128i abcd = _mm_loadu_si128((const __m128i*)state_);
        __m128i e0 = _mm_set_epi32((int)state_[4], 0, 0, 0);
        abcd = _mm_shuffle_epi32(abcd, 0x1B);
        __m128i abcdSave = abcd;
        __m128i e0Save = e0;
        __m128i e1;
        __m128i msg0, msg1, msg2, msg3;
        const __m128i mask = _mm_set_epi64x((long long)0x0001020304050607ULL,
                                            (long long)0x08090a0b0c0d0e0fULL);

        msg0 = _mm_loadu_si128((const __m128i*)(block + 0));
        msg0 = _mm_shuffle_epi8(msg0, mask);
        e0 = _mm_add_epi32(e0, msg0);
        e1 = abcd;
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 0);

        msg1 = _mm_loadu_si128((const __m128i*)(block + 16));
        msg1 = _mm_shuffle_epi8(msg1, mask);
        e1 = _mm_sha1nexte_epu32(e1, msg1);
        e0 = abcd;
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 0);
        msg0 = _mm_sha1msg1_epu32(msg0, msg1);

        msg2 = _mm_loadu_si128((const __m128i*)(block + 32));
        msg2 = _mm_shuffle_epi8(msg2, mask);
        e0 = _mm_sha1nexte_epu32(e0, msg2);
        e1 = abcd;
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 0);
        msg1 = _mm_sha1msg1_epu32(msg1, msg2);
        msg0 = _mm_xor_si128(msg0, msg2);

        msg3 = _mm_loadu_si128((const __m128i*)(block + 48));
        msg3 = _mm_shuffle_epi8(msg3, mask);
        e1 = _mm_sha1nexte_epu32(e1, msg3);
        e0 = abcd;
        msg0 = _mm_sha1msg2_epu32(msg0, msg3);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 0);
        msg2 = _mm_sha1msg1_epu32(msg2, msg3);
        msg1 = _mm_xor_si128(msg1, msg3);

        e0 = _mm_sha1nexte_epu32(e0, msg0);
        e1 = abcd;
        msg1 = _mm_sha1msg2_epu32(msg1, msg0);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 0);
        msg3 = _mm_sha1msg1_epu32(msg3, msg0);
        msg2 = _mm_xor_si128(msg2, msg0);

        e1 = _mm_sha1nexte_epu32(e1, msg1);
        e0 = abcd;
        msg2 = _mm_sha1msg2_epu32(msg2, msg1);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 1);
        msg0 = _mm_sha1msg1_epu32(msg0, msg1);
        msg3 = _mm_xor_si128(msg3, msg1);

        e0 = _mm_sha1nexte_epu32(e0, msg2);
        e1 = abcd;
        msg3 = _mm_sha1msg2_epu32(msg3, msg2);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 1);
        msg1 = _mm_sha1msg1_epu32(msg1, msg2);
        msg0 = _mm_xor_si128(msg0, msg2);

        e1 = _mm_sha1nexte_epu32(e1, msg3);
        e0 = abcd;
        msg0 = _mm_sha1msg2_epu32(msg0, msg3);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 1);
        msg2 = _mm_sha1msg1_epu32(msg2, msg3);
        msg1 = _mm_xor_si128(msg1, msg3);

        e0 = _mm_sha1nexte_epu32(e0, msg0);
        e1 = abcd;
        msg1 = _mm_sha1msg2_epu32(msg1, msg0);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 1);
        msg3 = _mm_sha1msg1_epu32(msg3, msg0);
        msg2 = _mm_xor_si128(msg2, msg0);

        e1 = _mm_sha1nexte_epu32(e1, msg1);
        e0 = abcd;
        msg2 = _mm_sha1msg2_epu32(msg2, msg1);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 1);
        msg0 = _mm_sha1msg1_epu32(msg0, msg1);
        msg3 = _mm_xor_si128(msg3, msg1);

        e0 = _mm_sha1nexte_epu32(e0, msg2);
        e1 = abcd;
        msg3 = _mm_sha1msg2_epu32(msg3, msg2);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 2);
        msg1 = _mm_sha1msg1_epu32(msg1, msg2);
        msg0 = _mm_xor_si128(msg0, msg2);

        e1 = _mm_sha1nexte_epu32(e1, msg3);
        e0 = abcd;
        msg0 = _mm_sha1msg2_epu32(msg0, msg3);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 2);
        msg2 = _mm_sha1msg1_epu32(msg2, msg3);
        msg1 = _mm_xor_si128(msg1, msg3);

        e0 = _mm_sha1nexte_epu32(e0, msg0);
        e1 = abcd;
        msg1 = _mm_sha1msg2_epu32(msg1, msg0);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 2);
        msg3 = _mm_sha1msg1_epu32(msg3, msg0);
        msg2 = _mm_xor_si128(msg2, msg0);

        e1 = _mm_sha1nexte_epu32(e1, msg1);
        e0 = abcd;
        msg2 = _mm_sha1msg2_epu32(msg2, msg1);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 2);
        msg0 = _mm_sha1msg1_epu32(msg0, msg1);
        msg3 = _mm_xor_si128(msg3, msg1);

        e0 = _mm_sha1nexte_epu32(e0, msg2);
        e1 = abcd;
        msg3 = _mm_sha1msg2_epu32(msg3, msg2);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 2);
        msg1 = _mm_sha1msg1_epu32(msg1, msg2);
        msg0 = _mm_xor_si128(msg0, msg2);

        e1 = _mm_sha1nexte_epu32(e1, msg3);
        e0 = abcd;
        msg0 = _mm_sha1msg2_epu32(msg0, msg3);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 3);
        msg2 = _mm_sha1msg1_epu32(msg2, msg3);
        msg1 = _mm_xor_si128(msg1, msg3);

        e0 = _mm_sha1nexte_epu32(e0, msg0);
        e1 = abcd;
        msg1 = _mm_sha1msg2_epu32(msg1, msg0);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 3);
        msg3 = _mm_sha1msg1_epu32(msg3, msg0);
        msg2 = _mm_xor_si128(msg2, msg0);

        e1 = _mm_sha1nexte_epu32(e1, msg1);
        e0 = abcd;
        msg2 = _mm_sha1msg2_epu32(msg2, msg1);
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 3);
        msg3 = _mm_xor_si128(msg3, msg1);

        e0 = _mm_sha1nexte_epu32(e0, msg2);
        e1 = abcd;
        msg3 = _mm_sha1msg2_epu32(msg3, msg2);
        abcd = _mm_sha1rnds4_epu32(abcd, e0, 3);

        e1 = _mm_sha1nexte_epu32(e1, msg3);
        e0 = abcd;
        abcd = _mm_sha1rnds4_epu32(abcd, e1, 3);

        e0 = _mm_sha1nexte_epu32(e0, e0Save);
        abcd = _mm_add_epi32(abcd, abcdSave);
        abcd = _mm_shuffle_epi32(abcd, 0x1B);
        _mm_storeu_si128((__m128i*)state_, abcd);
        state_[4] = (u32)_mm_extract_epi32(e0, 3);
    }

    u32 state_[5];
    u64 total_ = 0;
    u8 buf_[64];
    size_t fill_ = 0;
    bool useNi_ = false;
};

class Sha256Hasher final : public Hasher {
public:
    Sha256Hasher() {
        for (int i = 0; i < 8; ++i) state_[i] = kSha256IV[i];
    }

    bool Update(const void* data, size_t len) override {
        const u8* p = static_cast<const u8*>(data);
        total_ += len;
        while (len > 0) {
            size_t take = sizeof(buf_) - fill_;
            if (take > len) take = len;
            memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            len -= take;
            if (fill_ == sizeof(buf_)) {
                Block(buf_);
                fill_ = 0;
            }
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        u64 bits = total_ * 8;
        u8 pad[72] = {};
        size_t padLen = fill_ < 56 ? 56 - fill_ : 120 - fill_;
        pad[0] = 0x80;
        StoreBE64(pad + padLen, bits);
        Update(pad, padLen + 8);
        u8 out[32];
        for (int i = 0; i < 8; ++i) StoreBE32(out + i * 4, state_[i]);
        outHex = HexBytes(out, sizeof(out));
        return true;
    }

private:
    void Block(const u8* block) {
        u32 w[64];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE32(block + i * 4);
        for (int i = 16; i < 64; ++i) {
            u32 s0 = Rotr32(w[i - 15], 7) ^ Rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            u32 s1 = Rotr32(w[i - 2], 17) ^ Rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        u32 a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        u32 e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            u32 s1 = Rotr32(e, 6) ^ Rotr32(e, 11) ^ Rotr32(e, 25);
            u32 ch = (e & f) ^ (~e & g);
            u32 t1 = h + s1 + ch + kSha256K[i] + w[i];
            u32 s0 = Rotr32(a, 2) ^ Rotr32(a, 13) ^ Rotr32(a, 22);
            u32 maj = (a & b) ^ (a & c) ^ (b & c);
            u32 t2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    u32 state_[8];
    u64 total_ = 0;
    u8 buf_[64];
    size_t fill_ = 0;
};

class Sha512Hasher final : public Hasher {
public:
    explicit Sha512Hasher(bool is384) : is384_(is384) {
        const u64* iv = is384 ? kSha384IV : kSha512IV;
        for (int i = 0; i < 8; ++i) state_[i] = iv[i];
    }

    bool Update(const void* data, size_t len) override {
        const u8* p = static_cast<const u8*>(data);
        total_ += len;
        while (len > 0) {
            size_t take = sizeof(buf_) - fill_;
            if (take > len) take = len;
            memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            len -= take;
            if (fill_ == sizeof(buf_)) {
                Block(buf_);
                fill_ = 0;
            }
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        u64 bitsHi = total_ >> 61;
        u64 bitsLo = total_ << 3;
        u8 pad[144] = {};
        size_t padLen = fill_ < 112 ? 112 - fill_ : 240 - fill_;
        pad[0] = 0x80;
        StoreBE64(pad + padLen, bitsHi);
        StoreBE64(pad + padLen + 8, bitsLo);
        Update(pad, padLen + 16);
        u8 out[64];
        for (int i = 0; i < 8; ++i) StoreBE64(out + i * 8, state_[i]);
        outHex = HexBytes(out, is384_ ? 48 : 64);
        return true;
    }

private:
    void Block(const u8* block) {
        u64 w[80];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE64(block + i * 8);
        for (int i = 16; i < 80; ++i) {
            u64 s0 = Rotr64(w[i - 15], 1) ^ Rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
            u64 s1 = Rotr64(w[i - 2], 19) ^ Rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        u64 a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        u64 e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 80; ++i) {
            u64 s1 = Rotr64(e, 14) ^ Rotr64(e, 18) ^ Rotr64(e, 41);
            u64 ch = (e & f) ^ (~e & g);
            u64 t1 = h + s1 + ch + kSha512K[i] + w[i];
            u64 s0 = Rotr64(a, 28) ^ Rotr64(a, 34) ^ Rotr64(a, 39);
            u64 maj = (a & b) ^ (a & c) ^ (b & c);
            u64 t2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    bool is384_;
    u64 state_[8];
    u64 total_ = 0;
    u8 buf_[128];
    size_t fill_ = 0;
};

class Sm3Hasher final : public Hasher {
public:
    Sm3Hasher() {
        for (int i = 0; i < 8; ++i) state_[i] = kSm3IV[i];
    }

    bool Update(const void* data, size_t len) override {
        const u8* p = static_cast<const u8*>(data);
        total_ += len;
        while (len > 0) {
            size_t take = sizeof(buf_) - fill_;
            if (take > len) take = len;
            memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            len -= take;
            if (fill_ == sizeof(buf_)) {
                Block(buf_);
                fill_ = 0;
            }
        }
        return true;
    }

    bool Finish(std::wstring& outHex) override {
        u64 bits = total_ * 8;
        u8 pad[72] = {};
        size_t padLen = fill_ < 56 ? 56 - fill_ : 120 - fill_;
        pad[0] = 0x80;
        StoreBE64(pad + padLen, bits);
        Update(pad, padLen + 8);
        u8 out[32];
        for (int i = 0; i < 8; ++i) StoreBE32(out + i * 4, state_[i]);
        outHex = HexBytes(out, sizeof(out));
        return true;
    }

private:
    static u32 P0(u32 x) { return x ^ Rotl32(x, 9) ^ Rotl32(x, 17); }
    static u32 P1(u32 x) { return x ^ Rotl32(x, 15) ^ Rotl32(x, 23); }

    void Block(const u8* block) {
        u32 w[68];
        u32 wp[64];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE32(block + i * 4);
        for (int i = 16; i < 68; ++i) {
            w[i] = P1(w[i - 16] ^ w[i - 9] ^ Rotl32(w[i - 3], 15)) ^ Rotl32(w[i - 13], 7) ^ w[i - 6];
        }
        for (int i = 0; i < 64; ++i) wp[i] = w[i] ^ w[i + 4];

        u32 a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        u32 e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int j = 0; j < 64; ++j) {
            u32 t = j < 16 ? 0x79cc4519u : 0x7a879d8au;
            u32 ss1 = Rotl32(Rotl32(a, 12) + e + Rotl32(t, j & 31), 7);
            u32 ss2 = ss1 ^ Rotl32(a, 12);
            u32 ff = j < 16 ? (a ^ b ^ c) : ((a & b) | (a & c) | (b & c));
            u32 gg = j < 16 ? (e ^ f ^ g) : ((e & f) | (~e & g));
            u32 tt1 = ff + d + ss2 + wp[j];
            u32 tt2 = gg + h + ss1 + w[j];
            d = c;
            c = Rotl32(b, 9);
            b = a;
            a = tt1;
            h = g;
            g = Rotl32(f, 19);
            f = e;
            e = P0(tt2);
        }
        state_[0] ^= a;
        state_[1] ^= b;
        state_[2] ^= c;
        state_[3] ^= d;
        state_[4] ^= e;
        state_[5] ^= f;
        state_[6] ^= g;
        state_[7] ^= h;
    }

    u32 state_[8];
    u64 total_ = 0;
    u8 buf_[64];
    size_t fill_ = 0;
};

}  // namespace

bool CpuHasShaNi() {
    static const bool available = []() {
        wchar_t value[8] = {};
        DWORD len = GetEnvironmentVariableW(L"HASHTOOL_DISABLE_SHA_NI", value, 8);
        if (len == 1 && value[0] == L'1') return false;
        int regs[4] = {};
        __cpuidex(regs, 7, 0);
        return (regs[1] & (1 << 29)) != 0;
    }();
    return available;
}

std::unique_ptr<Hasher> CreateDigestHasher(Backend backend) {
    switch (backend) {
        case Backend::Md5:
            return std::make_unique<Md5Hasher>();
        case Backend::Sha1:
            return std::make_unique<Sha1Hasher>();
        case Backend::Sha256:
            return std::make_unique<Sha256Hasher>();
        case Backend::Sha384:
            return std::make_unique<Sha512Hasher>(true);
        case Backend::Sha512:
            return std::make_unique<Sha512Hasher>(false);
        case Backend::Sm3:
            return std::make_unique<Sm3Hasher>();
        default:
            return nullptr;
    }
}
