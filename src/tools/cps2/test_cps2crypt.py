"""Self-test for cps2crypt.py.

usage: python3 -I tools/cps2/test_cps2crypt.py [--harness PATH] [--quick]

(a) Round trip: for random master keys and addresses, decrypt(encrypt(w)) == w and encrypt(decrypt(w)) == w for all
    65536 words (the cipher is a bijection per address).
(b) Key files: make_key_file -> parse_key_file returns the same master key, limit and watchdog for random keys and
    every limit step; the limit field rejects bad values.
(c) MAME consistency (only with --harness): PATH is a small C++ program built outside the repo from MAME 0.264's own
    source; it is called as ``PATH keyfile rom_be out_be``, prints ``key %08x %08x lower %06x upper %06x`` and writes
    MAME's opcode space for the image (68000 byte order). Checked: our decrypt_program equals MAME's on random images
    (covering the 128 KB subkey wrap, the limit word and the words beyond it), and MAME's decrypt of our
    encrypt_program output gives back our program on every encrypted word outside the plain ranges, while the plain
    ranges and everything above the limit stay byte-identical. This is the check that catches table transcription
    errors; (a) and (b) would pass with any consistent bijection.
No ROM data is used: images are random bytes.

Rebuilding the harness (in a temp directory, never in the repo; M = MAME's src/mame/capcom):
  1. Preamble: ``#include <cstdint> <cstdio> <cstdlib> <vector>``;
     ``#define BIT(x,n) (((x)>>(n))&1)``;
     ``template <int B, typename T, typename... U> T bitswap(T val, U... b) { int bits[] = {int(b)...}; T r = 0;
     for (int i = 0; i < B; i++) r = (r << 1) | BIT(val, bits[i]); return r; }`` (MSB first, like MAME's);
     ``#define logerror(...) fprintf(stderr, __VA_ARGS__)``.
  2. ``sed -n '123,664p;670,713p' $M/cps2crypt.cpp | sed 's/running_machine &machine, //'`` -- the cipher, minus the
     include lines, the UI progress block (665-669) and the machine parameter; nothing else changed.
  3. ``static void parse_key(const uint8_t *keybase, uint32_t *key_out, uint32_t &lower_out, uint32_t &upper_out) {``
     + ``sed -n 10862,10892p $M/cps2.cpp | sed 's/m_region_key->base()/keybase/'`` (init_cps2crypt's unpacking and
     limit computation) + ``key_out[0] = key[0]; key_out[1] = key[1]; lower_out = lower; upper_out = upper; }``.
  4. main(): read the 20-byte key and the image (big-endian words), parse_key, print the line above, call
     ``cps2_decrypt(rom, dec, length, key, lower / 2, upper / 2)`` exactly as cps2.cpp:10896 does, write dec big-endian.
  5. ``g++ -O2 -std=c++17 -o harness harness.cpp``.
"""
import argparse
import os
import random
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps2crypt as c  # noqa: E402


def test_roundtrip(rng, n_keys):
    for _ in range(n_keys):
        ci = c.Cipher(rng.getrandbits(64))
        for addr in (0, 0x1fffe, 0x20000, rng.randrange(0, 0x400000, 2)):
            for w in range(65536):
                e = ci.encrypt_word(w, addr)
                assert ci.decrypt_word(e, addr) == w, (hex(ci.master), hex(addr), hex(w))
                assert ci.encrypt_word(ci.decrypt_word(w, addr), addr) == w
    # the subkey depends on (addr >> 1) & 0xffff only: addresses 128 KB apart share it
    ci = c.Cipher(rng.getrandbits(64))
    for _ in range(200):
        a = rng.randrange(0, 0x20000, 2)
        w = rng.getrandbits(16)
        assert ci.decrypt_word(w, a) == ci.decrypt_word(w, a + 0x20000) == ci.decrypt_word(w, a + 0x3e0000)
    print("(a) round trip: ok (%d keys x 4 addresses x 65536 words)" % n_keys)


def test_keyfile(rng):
    for _ in range(50):
        m = rng.getrandbits(64)
        up = rng.randrange(1, 0x401) * c.LIMIT_STEP
        wd = tuple(rng.getrandbits(16) for _ in range(3))
        k = c.parse_key_file(c.make_key_file(m, up, wd))
        assert (k.master, k.lower, k.upper, k.watchdog) == (m, 0, up, wd)
        assert k.words[7] == 0x4000 and k.words[8] == 0x0900 and k.words[9] >> 10 == 0
    for up in range(c.LIMIT_MIN, c.LIMIT_MAX + 1, c.LIMIT_STEP):
        assert c.parse_key_file(c.make_key_file(1, up)).upper == up
    for bad in (0, 0x2000, 0x4001, 0x1004000):
        try:
            c.limit_field(bad)
        except ValueError:
            continue
        raise AssertionError("limit 0x%x accepted" % bad)
    words = [rng.getrandbits(16) for _ in range(10)]
    assert c.parse_key_file(c.pack_key_words(words)).words == tuple(words)
    dead = c.parse_key_file(c.pack_key_words([0] * 9 + [0xffff]))
    assert (dead.lower, dead.upper) == (0xff0000, 0xffffff)
    print("(b) key files: ok")


def run_harness(harness, keyfile_bytes, rom, tmp):
    kf, rf, of = (os.path.join(tmp, n) for n in ("k.key", "rom.bin", "out.bin"))
    open(kf, "wb").write(keyfile_bytes)
    open(rf, "wb").write(rom)
    out = subprocess.run([harness, kf, rf, of], check=True, capture_output=True, text=True).stdout.strip()
    return open(of, "rb").read(), out


def test_mame(harness, rng, quick):
    cases = [(0x4000, 0x10000), (0x40000, 0x80000), (0x100000, 0x140000)]
    if not quick:
        cases.append((0x400000, 0x400000))
    with tempfile.TemporaryDirectory() as tmp:
        for upper, size in cases:
            m = rng.getrandbits(64)
            kfb = c.make_key_file(m, upper, tuple(rng.getrandbits(16) for _ in range(3)))
            key = c.parse_key_file(kfb)
            # (c1) decrypt of a random image: ours == MAME's
            rom = rng.randbytes(size)
            mame, info = run_harness(harness, kfb, rom, tmp)
            ours = c.decrypt_program(rom, key)
            assert mame == ours, "decrypt mismatch (upper 0x%x)" % upper
            assert info == "key %08x %08x lower 000000 upper %06x" % (m & 0xffffffff, m >> 32, upper), info
            n_enc = sum(1 for a in range(0, size, 2) if key.is_encrypted(a))
            changed = sum(1 for a in range(0, size, 2) if mame[a:a + 2] != rom[a:a + 2])
            # (c2) MAME decrypts our encrypted program back to the program
            prog = rng.randbytes(size)
            plain = list(c.DEFAULT_PLAIN_RANGES) + [(0x2000, 0x2100)]
            img = c.encrypt_program(prog, key, plain)
            mame2, _ = run_harness(harness, kfb, img, tmp)
            for a in range(0, size, 2):
                in_plain = any(s <= a < e for s, e in plain)
                if key.is_encrypted(a) and not in_plain:
                    assert mame2[a:a + 2] == prog[a:a + 2], "opcode word 0x%x" % a     # opcode fetch -> program
                else:
                    assert img[a:a + 2] == prog[a:a + 2], "data word 0x%x" % a         # raw ROM == program
            assert key.is_encrypted(upper) and not key.is_encrypted(upper + 2)
            print("(c) MAME harness: upper 0x%06x, image 0x%06x bytes: decrypt identical (%d words in range, %d "
                  "changed); MAME decrypts our encryption back to the program" % (upper, size, n_enc, changed))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--harness", help="C++ harness built from MAME's cps2crypt.cpp (outside the repo)")
    ap.add_argument("--quick", action="store_true")
    a = ap.parse_args()
    rng = random.Random(0xC952)
    test_roundtrip(rng, 1 if a.quick else 3)
    test_keyfile(rng)
    if a.harness:
        test_mame(a.harness, rng, a.quick)
    else:
        print("(c) MAME harness: skipped (no --harness)")
    print("all ok")


if __name__ == "__main__":
    main()
