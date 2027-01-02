#include "internal.h"

/* ---- SHA-256 (FIPS 180-4) ---- */

static const uint32_t fes_sha256_k[64] = {
    0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U, 0x3956C25BU, 0x59F111F1U, 0x923F82A4U,
    0xAB1C5ED5U, 0xD807AA98U, 0x12835B01U, 0x243185BEU, 0x550C7DC3U, 0x72BE5D74U, 0x80DEB1FEU,
    0x9BDC06A7U, 0xC19BF174U, 0xE49B69C1U, 0xEFBE4786U, 0x0FC19DC6U, 0x240CA1CCU, 0x2DE92C6FU,
    0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU, 0x983E5152U, 0xA831C66DU, 0xB00327C8U, 0xBF597FC7U,
    0xC6E00BF3U, 0xD5A79147U, 0x06CA6351U, 0x14292967U, 0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU,
    0x53380D13U, 0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U, 0xA2BFE8A1U, 0xA81A664BU,
    0xC24B8B70U, 0xC76C51A3U, 0xD192E819U, 0xD6990624U, 0xF40E3585U, 0x106AA070U, 0x19A4C116U,
    0x1E376C08U, 0x2748774CU, 0x34B0BCB5U, 0x391C0CB3U, 0x4ED8AA4AU, 0x5B9CCA4FU, 0x682E6FF3U,
    0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U, 0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U,
    0xC67178F2U,
};

static uint32_t fes_rotr(uint32_t value, uint32_t bits) {
    return (value >> bits) | (value << (32U - bits));
}

static void fes_sha256_block(uint32_t h[8], const uint8_t* block) {
    uint32_t w[64];
    for (size_t i = 0U; i < 16U; ++i) {
        w[i] = ((uint32_t)block[4U * i] << 24U) | ((uint32_t)block[4U * i + 1U] << 16U) |
               ((uint32_t)block[4U * i + 2U] << 8U) | (uint32_t)block[4U * i + 3U];
    }
    for (size_t i = 16U; i < 64U; ++i) {
        const uint32_t a = w[i - 15U];
        const uint32_t b = w[i - 2U];
        const uint32_t s0 = fes_rotr(a, 7U) ^ fes_rotr(a, 18U) ^ (a >> 3U);
        const uint32_t s1 = fes_rotr(b, 17U) ^ fes_rotr(b, 19U) ^ (b >> 10U);
        w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
    }

    uint32_t v[8];
    memcpy(v, h, sizeof(v));
    for (size_t i = 0U; i < 64U; ++i) {
        const uint32_t s1 = fes_rotr(v[4], 6U) ^ fes_rotr(v[4], 11U) ^ fes_rotr(v[4], 25U);
        const uint32_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
        const uint32_t t1 = v[7] + s1 + choice + fes_sha256_k[i] + w[i];
        const uint32_t s0 = fes_rotr(v[0], 2U) ^ fes_rotr(v[0], 13U) ^ fes_rotr(v[0], 22U);
        const uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        memmove(&v[1], &v[0], 7U * sizeof(v[0]));
        v[4] += t1;
        v[0] = t1 + s0 + majority;
    }
    for (size_t i = 0U; i < 8U; ++i) {
        h[i] += v[i];
    }
}

void fes_sha256(const void* data, size_t size, uint8_t out[FES_SHA256_BYTES]) {
    uint32_t h[8] = {
        0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
        0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U,
    };
    const uint8_t* bytes = (const uint8_t*)data;
    size_t left = size;
    for (; left >= 64U; left -= 64U, bytes += 64U) {
        fes_sha256_block(h, bytes);
    }

    uint8_t tail[128] = {0U};
    if (left > 0U) {
        memcpy(tail, bytes, left);
    }
    tail[left] = 0x80U;
    const size_t tail_size = left < 56U ? 64U : 128U;
    const uint64_t bits = (uint64_t)size * 8U;
    for (size_t i = 0U; i < 8U; ++i) {
        tail[tail_size - 1U - i] = (uint8_t)(bits >> (8U * i));
    }
    for (size_t i = 0U; i < tail_size; i += 64U) {
        fes_sha256_block(h, tail + i);
    }
    for (size_t i = 0U; i < FES_SHA256_BYTES; ++i) {
        out[i] = (uint8_t)(h[i / 4U] >> (24U - 8U * (i % 4U)));
    }
}

/* ---- CRC-32 ---- */

static const uint32_t fes_crc32_table[8][256] = {
#include "crc32_table.inc"
};

uint32_t fes_crc32(uint32_t crc, const void* data, size_t size) {
    const uint8_t* p = (const uint8_t*)data;
    crc = ~crc;
    for (; size >= 8U; size -= 8U, p += 8U) {
        crc ^= (uint32_t)p[0] | ((uint32_t)p[1] << 8U) | ((uint32_t)p[2] << 16U) |
               ((uint32_t)p[3] << 24U);
        crc = fes_crc32_table[7][crc & 0xFFU] ^ fes_crc32_table[6][(crc >> 8U) & 0xFFU] ^
              fes_crc32_table[5][(crc >> 16U) & 0xFFU] ^ fes_crc32_table[4][crc >> 24U] ^
              fes_crc32_table[3][p[4]] ^ fes_crc32_table[2][p[5]] ^ fes_crc32_table[1][p[6]] ^
              fes_crc32_table[0][p[7]];
    }
    for (; size > 0U; --size, ++p) {
        crc = (crc >> 8U) ^ fes_crc32_table[0][(crc ^ *p) & 0xFFU];
    }
    return ~crc;
}

/* ---- UTF-8 ---- */

/* Length of the valid UTF-8 sequence at `in`, or 0. Rejects overlong forms and surrogates. */
static size_t fes_utf8_sequence(const uint8_t* in, size_t left) {
    const uint8_t lead = in[0];
    if (lead < 0x80U) {
        return lead == 0U ? 0U : 1U;
    }
    size_t length = 0U;
    uint8_t low = 0x80U;
    uint8_t high = 0xBFU;
    if (lead >= 0xC2U && lead <= 0xDFU) {
        length = 2U;
    } else if ((lead & 0xF0U) == 0xE0U) {
        length = 3U;
        low = lead == 0xE0U ? 0xA0U : low;
        high = lead == 0xEDU ? 0x9FU : high;
    } else if (lead >= 0xF0U && lead <= 0xF4U) {
        length = 4U;
        low = lead == 0xF0U ? 0x90U : low;
        high = lead == 0xF4U ? 0x8FU : high;
    }
    if (length == 0U || left < length || in[1] < low || in[1] > high) {
        return 0U;
    }
    for (size_t i = 2U; i < length; ++i) {
        if ((in[i] & 0xC0U) != 0x80U) {
            return 0U;
        }
    }
    return length;
}

size_t fes_utf8_copy(char* out, size_t out_size, const uint8_t* in, size_t size) {
    size_t written = 0U;
    size_t pos = 0U;
    while (pos < size) {
        const size_t length = fes_utf8_sequence(in + pos, size - pos);
        const size_t needed = length == 0U ? 1U : length;
        if (written + needed >= out_size) {
            break;
        }
        if (length == 0U) {
            out[written] = '?';
        } else {
            memcpy(out + written, in + pos, length);
        }
        written += needed;
        pos += needed;
    }
    out[written] = '\0';
    return written;
}

/* ---- Checked sizes ---- */

bool fes_size_add(uint64_t* total, uint64_t size, uint64_t max) {
    if (*total > max || size > max - *total) {
        return false;
    }
    *total += size;
    return true;
}

bool fes_size_add_table(uint64_t* total, uint32_t capacity, uint64_t max) {
    return fes_size_add(total, 4U + 4U * (uint64_t)capacity, max);
}

/* ---- Byte streams ---- */

uint8_t* fes_put_span(fes_writer_t* w, uint64_t size) {
    uint8_t* span = w->out == NULL ? NULL : w->out + (size_t)w->pos;
    if (!fes_size_add(&w->pos, size, UINT64_MAX)) {
        w->pos = UINT64_MAX;
    }
    return span;
}

void fes_put_bytes(fes_writer_t* w, const void* data, size_t size) {
    uint8_t* span = fes_put_span(w, size);
    if (span != NULL && size > 0U) {
        memcpy(span, data, size);
    }
}

void fes_put_zeros(fes_writer_t* w, size_t size) {
    uint8_t* span = fes_put_span(w, size);
    if (span != NULL && size > 0U) {
        memset(span, 0, size);
    }
}

static void fes_put_uint(fes_writer_t* w, uint64_t value, size_t size) {
    uint8_t* span = fes_put_span(w, size);
    for (size_t i = 0U; span != NULL && i < size; ++i) {
        span[i] = (uint8_t)(value >> (8U * i));
    }
}

void fes_put_u8(fes_writer_t* w, uint8_t value) {
    fes_put_uint(w, value, 1U);
}

void fes_put_bool(fes_writer_t* w, bool value) {
    fes_put_uint(w, value ? 1U : 0U, 1U);
}

void fes_put_u16(fes_writer_t* w, uint16_t value) {
    fes_put_uint(w, value, 2U);
}

void fes_put_u32(fes_writer_t* w, uint32_t value) {
    fes_put_uint(w, value, 4U);
}

void fes_put_u64(fes_writer_t* w, uint64_t value) {
    fes_put_uint(w, value, 8U);
}

const uint8_t* fes_get_span(fes_reader_t* r, size_t size) {
    if (!r->ok || size > r->size - r->pos) {
        r->ok = false;
        return NULL;
    }
    const uint8_t* span = r->in + r->pos;
    r->pos += size;
    return span;
}

void fes_get_bytes(fes_reader_t* r, void* out, size_t size) {
    const uint8_t* span = fes_get_span(r, size);
    if (span != NULL) {
        memcpy(out, span, size);
    } else {
        memset(out, 0, size);
    }
}

static uint64_t fes_get_uint(fes_reader_t* r, size_t size) {
    const uint8_t* span = fes_get_span(r, size);
    uint64_t value = 0U;
    for (size_t i = 0U; span != NULL && i < size; ++i) {
        value |= (uint64_t)span[i] << (8U * i);
    }
    return value;
}

uint8_t fes_get_u8(fes_reader_t* r) {
    return (uint8_t)fes_get_uint(r, 1U);
}

uint8_t fes_get_u8_max(fes_reader_t* r, uint8_t max) {
    const uint8_t value = fes_get_u8(r);
    fes_require(r, value <= max);
    return value;
}

bool fes_get_bool(fes_reader_t* r) {
    return fes_get_u8_max(r, 1U) != 0U;
}

uint16_t fes_get_u16(fes_reader_t* r) {
    return (uint16_t)fes_get_uint(r, 2U);
}

uint32_t fes_get_u32(fes_reader_t* r) {
    return (uint32_t)fes_get_uint(r, 4U);
}

uint64_t fes_get_u64(fes_reader_t* r) {
    return fes_get_uint(r, 8U);
}

void fes_require(fes_reader_t* r, bool condition) {
    r->ok = r->ok && condition;
}
