"""Check the user's Final Fight 3 ROM against the known USA dump and write the clean image.

usage: python3 -I check_rom.py <ff3.sfc> <clean copy out>

Accepted: the 3,145,728-byte USA image, or the same image behind a 512-byte copier header (stripped).
Checked: size, the internal header at $FFC0 (HiROM), its map mode, region and checksum pair, then CRC32, SHA-1 and
SHA-256 of the whole image. Exit 0 and the clean image written; exit 2 and a reason on anything else.
"""
import hashlib
import sys
import zlib

SIZE = 3145728
CRC32 = "a916e708"
SHA1 = "09d542fbb06dcafec26602bdc626bcdaf56b23cb"
SHA256 = "f9dac709b2c2859f828103a0dd980716817e2bde3b9d7e2fdea36e9bb9bed7f2"
TITLE = b"FINAL FIGHT 3        "
HDR = 0xFFC0                       # HiROM internal header
MAP_MODE, REGION = 0x31, 0x01      # HiROM FastROM; North America
CHECKSUM, COMPLEMENT = 0x0E89, 0xF176


def refuse(msg):
    print(f"ROM REFUSED: {msg}", file=sys.stderr)
    print("This builder needs Final Fight 3 (USA) for the Super NES, an unmodified dump "
          f"({SIZE} bytes, CRC32 {CRC32}, SHA-1 {SHA1}).", file=sys.stderr)
    sys.exit(2)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    try:
        d = open(sys.argv[1], "rb").read()
    except OSError as e:
        refuse(f"cannot read {sys.argv[1]}: {e.strerror}")
    note = ""
    if len(d) == SIZE + 512:
        if d[512 + HDR:512 + HDR + len(TITLE)] != TITLE:
            refuse(f"{len(d)} bytes (a 512-byte copier header?), but no FF3 header behind it")
        d, note = d[512:], " (512-byte copier header stripped)"
    if len(d) != SIZE:
        refuse(f"size {len(d)} bytes, want {SIZE}")
    h = d[HDR:HDR + 32]
    if h[:21] != TITLE:
        refuse(f"internal title {h[:21]!r}, want {TITLE!r}")
    if h[21] != MAP_MODE or h[25] != REGION:
        refuse(f"map mode {h[21]:#04x} / region {h[25]:#04x}, want {MAP_MODE:#04x} / {REGION:#04x} (HiROM, USA)")
    comp, cks = int.from_bytes(h[28:30], "little"), int.from_bytes(h[30:32], "little")
    if (comp, cks) != (COMPLEMENT, CHECKSUM):
        refuse(f"header checksum {cks:#06x} / complement {comp:#06x}, want {CHECKSUM:#06x} / {COMPLEMENT:#06x}")
    crc = f"{zlib.crc32(d) & 0xFFFFFFFF:08x}"
    sha1 = hashlib.sha1(d).hexdigest()
    sha = hashlib.sha256(d).hexdigest()
    if crc != CRC32 or sha1 != SHA1 or sha != SHA256:
        refuse(f"CRC32 {crc}, SHA-1 {sha1}: the header is FF3 (USA) but the data differs (bad dump or patched)")
    open(sys.argv[2], "wb").write(d)
    print(f"ROM ok: Final Fight 3 (USA), CRC32 {crc}, SHA-1 {sha1}{note}")


if __name__ == "__main__":
    main()
