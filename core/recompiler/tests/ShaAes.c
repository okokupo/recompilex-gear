#include <stdint.h>
#include <string.h>
#include <immintrin.h>

static const uint8_t Sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

static uint64_t Fold(const void* data, size_t size) {
    uint64_t value = 0xcbf29ce484222325ull;
    const uint8_t* bytes = (const uint8_t*)data;
    for (size_t index = 0; index + 8 <= size; index += 8) {
        uint64_t word = 0;
        for (unsigned byte = 0; byte < 8; ++byte) word |= (uint64_t)bytes[index + byte] << (8 * byte);
        value = (value ^ word) * 0x100000001b3ull;
    }
    return value;
}

#define ROTL(value, count) (((value) << (count)) | ((value) >> (32 - (count))))

static const uint32_t Initial[5] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u};

static void ScalarSha1(uint32_t* h, const uint8_t* block) {
    uint32_t w[80];
    for (int index = 0; index < 16; ++index)
        w[index] = ((uint32_t)block[4 * index] << 24) | ((uint32_t)block[4 * index + 1] << 16) | ((uint32_t)block[4 * index + 2] << 8) | (uint32_t)block[4 * index + 3];
    for (int index = 16; index < 80; ++index) w[index] = ROTL(w[index - 3] ^ w[index - 8] ^ w[index - 14] ^ w[index - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int index = 0; index < 80; ++index) {
        const uint32_t f = index < 20 ? (b & c) | (~b & d) : index < 40 ? b ^ c ^ d : index < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
        const uint32_t k = index < 20 ? 0x5a827999u : index < 40 ? 0x6ed9eba1u : index < 60 ? 0x8f1bbcdcu : 0xca62c1d6u;
        const uint32_t t = ROTL(a, 5) + f + e + k + w[index];
        e = d;
        d = c;
        c = ROTL(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

static size_t BlockCount(uint64_t b) { return 1 + (size_t)(b % 500); }

uint64_t rx_sha1_scalar(uint64_t a, uint64_t b, uint64_t c) {
    uint32_t h[5];
    for (int index = 0; index < 5; ++index) h[index] = Initial[index];
    const uint8_t* in = (const uint8_t*)a;
    const size_t blocks = BlockCount(b);
    for (size_t index = 0; index < blocks; ++index) ScalarSha1(h, in + 64 * index);
    uint32_t k[5];
    for (int index = 0; index < 5; ++index) k[index] = h[index] ^ (uint32_t)(c >> (11 * index));
    return Fold(k, sizeof(k));
}

#define RNDS0(s, w) _mm_sha1rnds4_epu32(s, w, 0)
#define RNDS1(s, w) _mm_sha1rnds4_epu32(s, w, 1)
#define RNDS2(s, w) _mm_sha1rnds4_epu32(s, w, 2)
#define RNDS3(s, w) _mm_sha1rnds4_epu32(s, w, 3)

static void FastSha1(uint32_t* h, const uint8_t* block) {
    const __m128i order = _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    __m128i raw[4];
    for (int index = 0; index < 4; ++index) raw[index] = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(block + 16 * index)), order);
    uint32_t state[4];
    for (int index = 0; index < 4; ++index) state[index] = h[index];
    __m128i abcd = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i*)state), 0x1b);
    __m128i next = _mm_add_epi32(raw[0], _mm_set_epi32((int)h[4], 0, 0, 0));
    __m128i before = abcd;
    for (int group = 0; group < 20; ++group) {
        const int slot = group & 3;
        const int imm = group / 5;
        const __m128i fed = next;
        before = abcd;
        abcd = imm == 0 ? RNDS0(abcd, fed) : imm == 1 ? RNDS1(abcd, fed) : imm == 2 ? RNDS2(abcd, fed) : RNDS3(abcd, fed);
        if (group + 1 <= 19) next = _mm_sha1nexte_epu32(before, raw[(slot + 1) & 3]);
        if (group + 4 <= 19) {
            const __m128i t = _mm_xor_si128(_mm_sha1msg1_epu32(raw[slot], raw[(slot + 1) & 3]), raw[(slot + 2) & 3]);
            raw[slot] = _mm_sha1msg2_epu32(t, raw[(slot + 3) & 3]);
        }
    }
    _mm_storeu_si128((__m128i*)state, abcd);
    for (int index = 0; index < 4; ++index) h[index] += state[3 - index];
    h[4] += ROTL((uint32_t)_mm_extract_epi32(before, 3), 30);
}

uint64_t rx_sha1_blocks(uint64_t a, uint64_t b, uint64_t c) {
    uint32_t h[5];
    for (int index = 0; index < 5; ++index) h[index] = Initial[index];
    const uint8_t* in = (const uint8_t*)a;
    const size_t blocks = BlockCount(b);
    for (size_t index = 0; index < blocks; ++index) FastSha1(h, in + 64 * index);
    uint32_t k[5];
    for (int index = 0; index < 5; ++index) k[index] = h[index] ^ (uint32_t)(c >> (11 * index));
    return Fold(k, sizeof(k));
}

uint64_t rx_sha1_ops(uint64_t a, uint64_t b, uint64_t c) {
    const uint8_t* in = (const uint8_t*)a;
    uint8_t* out = (uint8_t*)(a + 32768);
    __m128i acc = _mm_setzero_si128();
    for (size_t offset = 0; offset < 16384; offset += 32) {
        __m128i x = _mm_loadu_si128((const __m128i*)(in + offset));
        const __m128i y = _mm_loadu_si128((const __m128i*)(in + offset + 16));
        const unsigned imm = (unsigned)((offset + b + c) & 3);
        __m128i r = imm == 0 ? RNDS0(x, y) : imm == 1 ? RNDS1(x, y) : imm == 2 ? RNDS2(x, y) : RNDS3(x, y);
        r = _mm_sha1nexte_epu32(r, y);
        r = _mm_xor_si128(_mm_sha1msg1_epu32(r, y), _mm_sha1msg2_epu32(y, r));
        __asm__ volatile("sha1rnds4 $3, %[m], %[d]" : [d] "+x"(r) : [m] "m"(*((const __m128i*)(in + offset + 16))));
        __asm__ volatile("sha1nexte %[m], %[d]" : [d] "+x"(r) : [m] "m"(*((const __m128i*)(in + offset))));
        __asm__ volatile("sha1msg1 %[m], %[d]" : [d] "+x"(r) : [m] "m"(*((const __m128i*)(in + offset + 16))));
        __asm__ volatile("sha1msg2 %[m], %[d]" : [d] "+x"(r) : [m] "m"(*((const __m128i*)(in + offset))));
        _mm_storeu_si128((__m128i*)(out + offset), r);
        acc = _mm_xor_si128(acc, r);
    }
    _mm_storeu_si128((__m128i*)(out + 16384), acc);
    return Fold(out, 16392);
}

static uint8_t Multiply(uint8_t left, uint8_t right) {
    uint8_t product = 0;
    while (right != 0) {
        if (right & 1) product ^= left;
        left = (uint8_t)((left << 1) ^ ((left & 0x80) ? 0x1b : 0));
        right >>= 1;
    }
    return product;
}

static uint32_t SubWord(uint32_t w) {
    return (uint32_t)Sbox[w & 0xff] | (uint32_t)Sbox[(w >> 8) & 0xff] << 8 | (uint32_t)Sbox[(w >> 16) & 0xff] << 16 | (uint32_t)Sbox[(w >> 24) & 0xff] << 24;
}

static uint32_t Load32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void Expand(const uint8_t* key, int nk, uint32_t* w) {
    const int total = 4 * (nk + 7);
    for (int index = 0; index < nk; ++index) w[index] = Load32(key + 4 * index);
    uint8_t rcon = 1;
    for (int index = nk; index < total; ++index) {
        uint32_t t = w[index - 1];
        if (index % nk == 0) {
            t = SubWord((t >> 8) | (t << 24)) ^ rcon;
            rcon = (uint8_t)((rcon << 1) ^ ((rcon & 0x80) ? 0x1b : 0));
        } else if (nk > 6 && index % nk == 4) {
            t = SubWord(t);
        }
        w[index] = w[index - nk] ^ t;
    }
}

static uint32_t Rotate(uint32_t w) { return (w >> 8) | (w << 24); }

static uint32_t Lane(__m128i v, int index) {
    uint32_t words[4];
    _mm_storeu_si128((__m128i*)words, v);
    return words[index];
}

static void ScalarAesEncrypt(const uint8_t* in, const uint32_t* w, int rounds, uint8_t* out) {
    uint8_t s[16];
    uint8_t t[16];
    for (int index = 0; index < 16; ++index) s[index] = (uint8_t)(in[index] ^ (uint8_t)(w[index / 4] >> (8 * (index % 4))));
    for (int round = 1; round <= rounds; ++round) {
        for (int index = 0; index < 16; ++index) t[index] = Sbox[s[index]];
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row) s[4 * column + row] = t[4 * ((column + row) & 3) + row];
        if (round != rounds)
            for (int column = 0; column < 4; ++column) {
                const uint8_t a0 = s[4 * column], a1 = s[4 * column + 1], a2 = s[4 * column + 2], a3 = s[4 * column + 3];
                s[4 * column] = (uint8_t)(Multiply(2, a0) ^ Multiply(3, a1) ^ a2 ^ a3);
                s[4 * column + 1] = (uint8_t)(a0 ^ Multiply(2, a1) ^ Multiply(3, a2) ^ a3);
                s[4 * column + 2] = (uint8_t)(a0 ^ a1 ^ Multiply(2, a2) ^ Multiply(3, a3));
                s[4 * column + 3] = (uint8_t)(Multiply(3, a0) ^ a1 ^ a2 ^ Multiply(2, a3));
            }
        for (int index = 0; index < 16; ++index) s[index] ^= (uint8_t)(w[4 * round + index / 4] >> (8 * (index % 4)));
    }
    for (int index = 0; index < 16; ++index) out[index] = s[index];
}

static __m128i Keygen(__m128i k, unsigned rcon) {
    switch (rcon) {
    case 0x01: return _mm_aeskeygenassist_si128(k, 0x01);
    case 0x02: return _mm_aeskeygenassist_si128(k, 0x02);
    case 0x04: return _mm_aeskeygenassist_si128(k, 0x04);
    case 0x08: return _mm_aeskeygenassist_si128(k, 0x08);
    case 0x10: return _mm_aeskeygenassist_si128(k, 0x10);
    case 0x20: return _mm_aeskeygenassist_si128(k, 0x20);
    case 0x40: return _mm_aeskeygenassist_si128(k, 0x40);
    case 0x80: return _mm_aeskeygenassist_si128(k, 0x80);
    case 0x1b: return _mm_aeskeygenassist_si128(k, 0x1b);
    default: return _mm_aeskeygenassist_si128(k, 0x36);
    }
}

static const unsigned Rcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};

static void BytesOf(__m128i value, uint8_t* out) {
    uint8_t bytes[16];
    _mm_storeu_si128((__m128i*)bytes, value);
    for (int index = 0; index < 16; ++index) out[index] = bytes[index];
}

static __m128i Difference(__m128i left, __m128i right) { return _mm_xor_si128(left, right); }

static uint64_t Spread(__m128i value) {
    uint64_t low = (uint64_t)_mm_cvtsi128_si64(value);
    uint64_t high = (uint64_t)_mm_extract_epi64(value, 1);
    return low ^ (high << 1) ^ (high >> 3);
}

static __m128i Cipher(__m128i block, const __m128i* keys, int rounds) {
    __m128i s = _mm_xor_si128(block, keys[0]);
    for (int round = 1; round < rounds; ++round) s = _mm_aesenc_si128(s, keys[round]);
    return _mm_aesenclast_si128(s, keys[rounds]);
}

static __m128i Decipher(__m128i block, const __m128i* keys, int rounds) {
    __m128i s = _mm_xor_si128(block, keys[rounds]);
    for (int round = rounds - 1; round > 0; --round) s = _mm_aesdec_si128(s, _mm_aesimc_si128(keys[round]));
    return _mm_aesdeclast_si128(s, keys[0]);
}

uint64_t rx_aes(uint64_t a, uint64_t b, uint64_t c) {
    const uint8_t* in = (const uint8_t*)a;
    uint8_t* out = (uint8_t*)(a + 32768);
    uint64_t mismatch = 0;
    __m128i acc = _mm_set_epi64x((long long)b, (long long)c);
    for (size_t offset = 0; offset < 16384; offset += 32) {
        const uint8_t* key = in + offset;
        const uint8_t* plain = in + offset + 16;
        for (int nk = 4; nk <= 8; nk += 4) {
            const int rounds = nk + 6;
            uint32_t w[60];
            Expand(key, nk, w);
            uint8_t stored[15][16];
            __m128i keys[15];
            for (int round = 0; round <= rounds; ++round) {
                for (int index = 0; index < 16; ++index) stored[round][index] = (uint8_t)(w[4 * round + index / 4] >> (8 * (index % 4)));
                keys[round] = _mm_loadu_si128((const __m128i*)stored[round]);
            }
            const __m128i block = _mm_loadu_si128((const __m128i*)plain);
            uint8_t expected[16];
            uint8_t actual[16];
            ScalarAesEncrypt(plain, w, rounds, expected);
            BytesOf(Cipher(block, keys, rounds), actual);
            for (int index = 0; index < 16; ++index) mismatch |= (uint64_t)(expected[index] ^ actual[index]) << (index & 7);
            BytesOf(Decipher(_mm_loadu_si128((const __m128i*)actual), keys, rounds), expected);
            for (int index = 0; index < 16; ++index) mismatch |= (uint64_t)(plain[index] ^ expected[index]) << (index & 7);
            for (int index = 0; index < 10; ++index) {
                const __m128i source = _mm_loadu_si128((const __m128i*)stored[(index * 4 + 3) % (rounds + 1)]);
                const uint32_t first = SubWord(Lane(source, 1));
                const uint32_t third = SubWord(Lane(source, 3));
                const __m128i reference = _mm_set_epi32((int)(Rotate(third) ^ Rcon[index]), (int)third, (int)(Rotate(first) ^ Rcon[index]), (int)first);
                mismatch ^= Spread(Difference(Keygen(source, Rcon[index]), reference)) << (index & 3);
            }
            const __m128i* k2 = (const __m128i*)stored[2];
            const __m128i* k3 = (const __m128i*)stored[3];
            const __m128i* k4 = (const __m128i*)stored[4];
            __m128i state = block;
            __asm__ volatile("aesenc %[k], %[d]" : [d] "+x"(state) : [k] "x"(keys[2]));
            __asm__ volatile("aesenclast %[m], %[d]" : [d] "+x"(state) : [m] "m"(*k3));
            __asm__ volatile("aesdec %[m], %[d]" : [d] "+x"(state) : [m] "m"(*k4));
            __asm__ volatile("aesdeclast %[k], %[d]" : [d] "+x"(state) : [k] "x"(keys[5]));
            __asm__ volatile("aesimc %[m], %[d]" : [d] "+x"(state) : [m] "m"(*k2));
            __asm__ volatile("aeskeygenassist $0x1b, %[m], %[d]" : [d] "+x"(state) : [m] "m"(*k3));
            acc = _mm_xor_si128(acc, state);
            __m128i narrow;
            __asm__ volatile("vaesenc %[k], %[s], %[d]" : [d] "=x"(narrow) : [s] "x"(block), [k] "x"(keys[2]));
            __asm__ volatile("vaesenclast %[k], %[s], %[d]" : [d] "+x"(narrow) : [s] "x"(narrow), [k] "m"(*k3));
            __asm__ volatile("vaesdec %[m], %[s], %[d]" : [d] "+x"(narrow) : [s] "x"(block), [m] "m"(*k4));
            __asm__ volatile("vaesdeclast %[m], %[s], %[d]" : [d] "+x"(narrow) : [s] "x"(narrow), [m] "m"(*k3));
            __asm__ volatile("vaesimc %[s], %[d]" : [d] "+x"(narrow) : [s] "x"(keys[1]));
            __asm__ volatile("vaesimc %[m], %[d]" : [d] "+x"(narrow) : [m] "m"(*k2));
            __asm__ volatile("vaeskeygenassist $0x36, %[s], %[d]" : [d] "+x"(narrow) : [s] "x"(keys[7]));
            __asm__ volatile("vaeskeygenassist $0x1b, %[m], %[d]" : [d] "+x"(narrow) : [m] "m"(*k2));
            acc = _mm_xor_si128(acc, narrow);
            const __m256i wideState = _mm256_loadu_si256((const __m256i*)stored[2]);
            const __m256i wideKey = _mm256_set_m128i(keys[2], block);
            __m256i wide;
            __asm__ volatile("vaesenc %[k], %[s], %[d]" : [d] "=x"(wide) : [s] "x"(wideState), [k] "x"(wideKey));
            __asm__ volatile("vaesenclast %[k], %[s], %[d]" : [d] "+x"(wide) : [s] "x"(wide), [k] "x"(wideKey));
            __asm__ volatile("vaesdec %[m], %[s], %[d]" : [d] "+x"(wide) : [s] "x"(wideState), [m] "m"(*k3));
            __asm__ volatile("vaesdeclast %[k], %[s], %[d]" : [d] "+x"(wide) : [s] "x"(wide), [k] "x"(wideKey));
            acc = _mm_xor_si128(acc, _mm256_castsi256_si128(wide));
            acc = _mm_xor_si128(acc, _mm256_extracti128_si256(wide, 1));
        }
        _mm_storeu_si128((__m128i*)(out + offset), acc);
    }
    for (size_t index = 0; index < 16384; index += 8) {
        uint64_t value = 0;
        for (unsigned byte = 0; byte < 8; ++byte) value |= (uint64_t)out[index + byte] << (8 * byte);
        value = value * 0x9e3779b97f4a7c15ull ^ (uint64_t)(index * (c | 1));
        for (unsigned byte = 0; byte < 8; ++byte) out[index + byte] = (uint8_t)(value >> (8 * byte));
    }
    return mismatch ^ Fold(out, 16384);
}
