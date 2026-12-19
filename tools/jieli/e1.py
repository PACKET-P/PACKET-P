# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Bluetooth E1 (SAFER+ Ar / Ar'), written from the Bluetooth Core specification (Vol 2 Part H 6.1-6.3), for JieLi
RCSP authentication: getEncryptedAuthData(00 || RAND) = 01 || E1(K, RAND, ADDR) with the library's defaults."""

EXP = [0] * 256
LOG = [0] * 256
v = 1
for i in range(256):
    EXP[i] = v % 256                    # 45^i mod 257, with 256 -> 0
    LOG[v % 256] = i
    v = v * 45 % 257

XOR_POS = (0, 3, 4, 7, 8, 11, 12, 15)   # bytes 1,4,5,8,9,12,13,16 (1-indexed)
PERM = (8, 11, 12, 15, 2, 1, 6, 5, 10, 9, 14, 13, 0, 7, 4, 3)   # Armenian shuffle


def bias(p, i):
    """B_p[i], p = 2..17, i = 0..15: 45^(45^(17p+i+1)) mod 257, mod 256"""
    inner = pow(45, 17 * p + i + 1, 257)
    return pow(45, inner, 257) % 256


def key_schedule(key):
    reg = list(key) + [0]
    for b in key:
        reg[16] ^= b
    keys = [list(key)]
    for p in range(2, 18):
        reg = [((b << 3) | (b >> 5)) & 0xFF for b in reg]
        keys.append([(reg[(p - 1 + i) % 17] + bias(p, i)) & 0xFF for i in range(16)])
    return keys                         # K1..K17


def pht_layers(x):
    for layer in range(4):
        y = []
        for j in range(0, 16, 2):
            a, b = x[j], x[j + 1]
            y += [(2 * a + b) & 0xFF, (a + b) & 0xFF]
        x = y if layer == 3 else [y[PERM[i]] for i in range(16)]
    return x


def ar(key, block, prime=False):
    k = key_schedule(key)
    x = list(block)
    first = list(block)
    for r in range(8):
        if prime and r == 2:            # Ar': round 1's input added to round 3's
            x = [(x[i] ^ first[i]) if i in XOR_POS else (x[i] + first[i]) & 0xFF for i in range(16)]
        k1, k2 = k[2 * r], k[2 * r + 1]
        x = [EXP[x[i] ^ k1[i]] if i in XOR_POS else LOG[(x[i] + k1[i]) & 0xFF] for i in range(16)]
        x = [(x[i] + k2[i]) & 0xFF if i in XOR_POS else x[i] ^ k2[i] for i in range(16)]
        x = pht_layers(x)
    k17 = k[16]
    return [(x[i] ^ k17[i]) if i in XOR_POS else (x[i] + k17[i]) & 0xFF for i in range(16)]


OFFSET = (233, 229, 223, 193, 179, 167, 149, 131)


def key_offset(key):
    out = []
    for i in range(16):
        c = OFFSET[i % 8]
        add = (i < 8 and i % 2 == 0) or (i >= 8 and i % 2 == 1)
        out.append((key[i] + c) & 0xFF if add else key[i] ^ c)
    return out


def e1(key, rand, addr):
    t = ar(key, rand)
    x = [((t[i] ^ rand[i]) + addr[i % 6]) & 0xFF for i in range(16)]
    return bytes(ar(key_offset(key), x, prime=True))     # SRES (4) || ACO (12)


JL_KEY = bytes.fromhex("06775f87918dd423005df1d8cf0c142b")
JL_ADDR = bytes.fromhex("112233332211")


def jl_auth_reply(challenge17):
    """01 || E1 for a 00 || RAND challenge"""
    assert len(challenge17) == 17 and challenge17[0] == 0
    return b"\x01" + e1(JL_KEY, challenge17[1:], JL_ADDR)


# A DM-36 module's own answer to a challenge (2026-12-19), the check that this E1 is JieLi's
VECTOR = ("00b9fc665b4eafe4bae08e8b09cee69c2a", "01ccadf91554a350f47ae69f6e066cc0b5")

if __name__ == "__main__":
    import sys
    if len(sys.argv) > 1 and sys.argv[1] != "--test":
        print(jl_auth_reply(bytes.fromhex(sys.argv[1])).hex())
    else:
        got = jl_auth_reply(bytes.fromhex(VECTOR[0])).hex()
        print("e1 self-test:", "pass" if got == VECTOR[1] else "FAIL " + got)
        sys.exit(got != VECTOR[1])
