"""Generates gitignored src/isop_secret_local.hpp with MBA-obfuscated appKey/appSecret
and pure-C++ RFC-1321 MD5 signing + SecureZeroMemory stack wiping.

Usage (PowerShell):
  $env:ISOP_APP_KEY="..."; $env:ISOP_APP_SECRET="..."; python tools/gen_isop_secret.py
"""
import getpass
import os
import random
import subprocess
import sys


def mba_byte_expr(target: int, rng: random.Random) -> str:
    """Emit a randomized Mixed Boolean-Arithmetic (MBA) C++ uint8_t expression
    that evaluates to `target` without storing the literal byte in .rdata."""
    # Identity: x ^ y == (x | y) - (x & y), x + y == (x ^ y) + 2*(x & y)
    k1 = rng.randint(17, 240)
    k2 = rng.randint(17, 240)
    v = (target ^ k1)
    v = (v - k2) & 0xFF
    mode = rng.randint(0, 2)
    if mode == 0:
        # ((v + k2) & 0xFF) ^ k1  written with MBA add & xor
        a, b = v, k2
        s = f"((((uint32_t){a}u ^ {b}u) + 2u * ((uint32_t){a}u & {b}u)) & 0xFFu)"
        return f"(uint8_t)((({s} | {k1}u) - ({s} & {k1}u)) & 0xFFu)"
    elif mode == 1:
        # ((target + k1) - k1) via bit-inverted arithmetic
        t1 = (target + k1) & 0xFF
        return f"(uint8_t)((((uint32_t){t1}u + (~(uint32_t){k1}u + 1u)) ^ 0u) & 0xFFu)"
    else:
        # Three-way split XOR with MBA
        m1 = rng.randint(1, 254)
        m2 = rng.randint(1, 254)
        m3 = target ^ m1 ^ m2
        p1 = f"(((uint32_t){m1}u | {m2}u) - ((uint32_t){m1}u & {m2}u))"
        return f"(uint8_t)((({p1} | {m3}u) - ({p1} & {m3}u)) & 0xFFu)"


def emit_reconstruct_fn(name: str, secret: str, rng: random.Random) -> str:
    data = secret.encode("utf-8")
    # Shuffle write order so sequential byte scanning is thwarted
    indices = list(range(len(data)))
    rng.shuffle(indices)
    lines = [
        f"inline void {name}(std::string& out) {{",
        f"    volatile uint8_t buf[{len(data)}];",
    ]
    for idx in indices:
        expr = mba_byte_expr(data[idx], rng)
        lines.append(f"    buf[{idx}] = {expr};")
    lines += [
        f"    out.assign({len(data)}, '\\0');",
        f"    for (size_t i = 0; i < {len(data)}; ++i) out[i] = (char)buf[i];",
        f"    SecureZeroMemory((void*)buf, sizeof(buf));",
        "}",
    ]
    return "\n".join(lines)


TEMPLATE = r"""#pragma once
// AUTO-GENERATED LOCAL SECRET MODULE (GITIGNORED - NEVER COMMIT)
// MBA-obfuscated key reconstruction + RFC-1321 MD5 + SecureZeroMemory wiping.

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace isop_local {

namespace detail {

struct Md5Ctx {
    uint32_t s[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    uint64_t bits = 0;
    uint8_t buf[64] = {};
    size_t idx = 0;

    static inline uint32_t rotl(uint32_t x, uint32_t n) { return (x << n) | (x >> (32u - n)); }

    void transform(const uint8_t block[64]) {
        static const uint32_t K[64] = {
            0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
            0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
            0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
            0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
            0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
            0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
            0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
            0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
        };
        static const uint32_t R[64] = {
            7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
            5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
            4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
            6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
        };
        uint32_t M[16];
        for (int i = 0; i < 16; ++i) {
            M[i] = (uint32_t)block[i*4] | ((uint32_t)block[i*4+1] << 8)
                 | ((uint32_t)block[i*4+2] << 16) | ((uint32_t)block[i*4+3] << 24);
        }
        uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t f, g;
            if (i < 16)      { f = (b & c) | ((~b) & d); g = i; }
            else if (i < 32) { f = (d & b) | ((~d) & c); g = (5*i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d;            g = (3*i + 5) & 15; }
            else             { f = c ^ (b | (~d));       g = (7*i) & 15; }
            uint32_t tmp = d;
            d = c; c = b;
            b = b + rotl(a + f + K[i] + M[g], R[i]);
            a = tmp;
        }
        s[0] += a; s[1] += b; s[2] += c; s[3] += d;
        SecureZeroMemory(M, sizeof(M));
    }

    void update(const uint8_t* data, size_t len) {
        bits += (uint64_t)len * 8ULL;
        for (size_t i = 0; i < len; ++i) {
            buf[idx++] = data[i];
            if (idx == 64) { transform(buf); idx = 0; }
        }
    }

    std::string final_hex() {
        uint8_t pad = 0x80;
        uint64_t totalBits = bits;
        update(&pad, 1);
        uint8_t zero = 0;
        while (idx != 56) update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) lenBytes[i] = (uint8_t)((totalBits >> (i * 8)) & 0xFFu);
        update(lenBytes, 8);
        static const char* H = "0123456789abcdef";
        std::string out(32, '0');
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                uint8_t b = (uint8_t)((s[i] >> (j * 8)) & 0xFFu);
                out[(i * 4 + j) * 2]     = H[(b >> 4) & 0xFu];
                out[(i * 4 + j) * 2 + 1] = H[b & 0xFu];
            }
        }
        SecureZeroMemory(s, sizeof(s));
        SecureZeroMemory(buf, sizeof(buf));
        return out;
    }
};

__APP_KEY_FN__

__APP_SECRET_FN__

} // namespace detail

inline std::string get_app_key() {
    std::string k;
    detail::reconstruct_key(k);
    return k;
}

inline std::string sign(const std::string& query) {
    std::string sec;
    detail::reconstruct_secret(sec);
    detail::Md5Ctx md5;
    md5.update(reinterpret_cast<const uint8_t*>(query.data()), query.size());
    md5.update(reinterpret_cast<const uint8_t*>(sec.data()), sec.size());
    if (!sec.empty()) SecureZeroMemory(&sec[0], sec.size());
    sec.clear();
    return md5.final_hex();
}

} // namespace isop_local
"""


def main():
    build_and_wipe = "--build-and-wipe" in sys.argv
    app_key = os.environ.get("ISOP_APP_KEY", "").strip()
    app_secret = os.environ.get("ISOP_APP_SECRET", "").strip()
    if not app_key:
        app_key = getpass.getpass("ISOP appKey (hidden): ").strip()
    if not app_secret:
        app_secret = getpass.getpass("ISOP appSecret (hidden): ").strip()
    if not app_key or not app_secret:
        print("Aborted: empty appKey or appSecret.", file=sys.stderr)
        sys.exit(1)

    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    rng = random.SystemRandom()
    key_fn = emit_reconstruct_fn("reconstruct_key", app_key, rng)
    sec_fn = emit_reconstruct_fn("reconstruct_secret", app_secret, rng)
    code = TEMPLATE.replace("__APP_KEY_FN__", key_fn).replace("__APP_SECRET_FN__", sec_fn)
    out_path = os.path.join(root, "src", "isop_secret_local.hpp")
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(code)
    print(f"Generated MBA-obfuscated {out_path} ({len(code)} bytes).")

    if build_and_wipe:
        try:
            subprocess.run(["cmd", "/c", "build.bat"], cwd=root, check=True)
        finally:
            if os.path.exists(out_path):
                # Overwrite with zeros before deleting
                sz = os.path.getsize(out_path)
                with open(out_path, "wb") as f:
                    f.write(b"\x00" * sz)
                os.remove(out_path)
                print("Wiped and deleted temporary src/isop_secret_local.hpp.")


if __name__ == "__main__":
    main()
