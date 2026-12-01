#include "scan.hpp"
#include "utilities.hpp"
#include "../../platform/goldhen.h"

#include <stdio.h>
#include <string.h>

namespace scan {
namespace {

constexpr uint64_t kMaxScan = 128ULL * 1024 * 1024;
constexpr size_t kChunk = 64u * 1024;

bool readAt(uintptr_t addr, void* out, size_t len) {
    return gh_read(out, (uint64_t)addr, (uint32_t)len) == 0;
}

uint8_t byteAt(uintptr_t addr) {
    uint8_t b = 0;
    return readAt(addr, &b, 1) ? b : 0;
}

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

bool aob(const char* pattern, uintptr_t start, uintptr_t size, uintptr_t* out) {
    if (!pattern || !start || !out) return false;
    uint8_t want[256] = {};
    uint8_t mask[256] = {};
    size_t n = 0;
    for (const char* p = pattern; *p && n < sizeof(want); ) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if ((*p == '?' || *p == '*') && p[1] == p[0]) {
            want[n] = 0; mask[n] = 0; ++n; p += 2;
        } else {
            int hi = hexNibble(p[0]);
            int lo = p[1] ? hexNibble(p[1]) : -1;
            if (hi < 0 || lo < 0) return false;
            want[n] = (uint8_t)((hi << 4) | lo); mask[n] = 0xFF; ++n; p += 2;
        }
    }
    if (!n) return false;
    if (size > kMaxScan) size = kMaxScan;

    uint8_t buf[kChunk + 256];
    size_t carry = 0;
    for (uintptr_t off = 0; off < size; off += kChunk) {
        size_t take = (size - off < kChunk) ? (size_t)(size - off) : kChunk;
        if (!readAt(start + off, buf + carry, take)) break;
        size_t total = carry + take;
        for (size_t i = 0; i + n <= total; ++i) {
            bool hit = true;
            for (size_t j = 0; j < n; ++j) {
                if (mask[j] && buf[i + j] != want[j]) { hit = false; break; }
            }
            if (hit) {
                *out = start + off + i - carry;
                DO_DBG("scan", "aob '%s' -> 0x%llX", pattern,
                       (unsigned long long)*out);
                return true;
            }
        }
        if (total > n - 1) {
            carry = n - 1;
            memmove(buf, buf + total - carry, carry);
        } else carry = total;
    }
    DO_DBG("scan", "aob '%s' -> NOT FOUND (base 0x%llX size 0x%llX)",
           pattern, (unsigned long long)start, (unsigned long long)size);
    return false;
}

uintptr_t string(const char* needle, uintptr_t start, uintptr_t size) {
    if (!needle || !*needle || !start) return 0;
    const size_t nlen = strlen(needle);
    if (size > kMaxScan) size = kMaxScan;
    uint8_t buf[kChunk + 256];
    size_t carry = 0;
    for (uintptr_t off = 0; off < size; off += kChunk) {
        size_t take = (size - off < kChunk) ? (size_t)(size - off) : kChunk;
        if (!readAt(start + off, buf + carry, take)) break;
        size_t total = carry + take;
        for (size_t i = 0; i + nlen <= total; ++i) {
            if (!memcmp(buf + i, needle, nlen)) return start + off + i - carry;
        }
        if (total > nlen - 1) {
            carry = nlen - 1;
            memmove(buf, buf + total - carry, carry);
        } else carry = total;
    }
    return 0;
}

uintptr_t stringXref(const char* needle, uintptr_t start, uintptr_t size) {
    const uintptr_t str = string(needle, start, size);
    if (!str) return 0;
    const int32_t delta = (int32_t)(str - (start + 7));
    // Match RIP-relative LEA/modrm with the exact displacement below.
    uint8_t buf[kChunk + 16];
    for (uintptr_t off = 0; off < size; off += kChunk) {
        size_t take = (size - off < kChunk) ? (size_t)(size - off) : kChunk;
        if (!readAt(start + off, buf, take)) break;
        for (size_t i = 0; i + 7 <= take; ++i) {
            if ((buf[i] != 0x48 && buf[i] != 0x4C) ||
                (buf[i + 1] != 0x8D && buf[i + 1] != 0x8B)) continue;
            if ((buf[i + 2] & 0xC7) != 0x05) continue;
            int32_t disp = 0;
            memcpy(&disp, buf + i + 3, 4);
            if (start + off + i + 7 + disp == str) return start + off + i;
        }
    }
    (void)delta;
    return 0;
}

uintptr_t ripTarget(uintptr_t insn) {
    if (!insn) return 0;
    int32_t disp = 0;
    if (!readAt(insn + 3, &disp, 4)) return 0;
    return insn + 7 + disp;
}

uintptr_t funcStart(uintptr_t addr) {
    if (!addr) return 0;
    for (int i = 0; i < 0x400; ++i) {
        uintptr_t p = addr - i;
        if (byteAt(p) == 0x55) {
            uint8_t a = byteAt(p + 1), b = byteAt(p + 2), c = byteAt(p + 3);
            if ((a == 0x48 && b == 0x89 && c == 0xE5) ||
                (a == 0x48 && b == 0x8B && c == 0xEC)) return p;
        }
    }
    return 0;
}

uintptr_t callTarget(uintptr_t insn) {
    if (!insn) return 0;
    uint8_t op = byteAt(insn);
    if (op != 0xE8 && op != 0xE9) return 0;
    int32_t rel = 0;
    if (!readAt(insn + 1, &rel, 4)) return 0;
    return insn + 5 + rel;
}

uintptr_t calleeAfterString(const char* needle, uintptr_t start, uintptr_t size) {
    const uintptr_t xref = stringXref(needle, start, size);
    if (!xref) return 0;
    for (uintptr_t p = xref; p < xref + 0x400; ++p) {
        uintptr_t t = callTarget(p);
        if (t) return t;
    }
    return 0;
}

uintptr_t findSetText(uintptr_t base, uintptr_t size) {
    const uintptr_t xref = stringXref("Hud Elem String", base, size);
    if (!xref) return 0;
    uintptr_t f = funcStart(xref);
    return f ? f : xref;
}

} // namespace scan
