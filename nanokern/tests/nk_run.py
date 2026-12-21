"""run.txt for nanokern in RAM (kmain.c RUN_OVERRIDE_PA): "NKRN", length,
CRC-32 (kmain.c's crc32_le: no inversion), the text. For tests: NanoEmu's
loader puts it at 0x09ef0000 (NK_RUN=FILE in nk_emu.py and nk_osx.py)."""
import struct

def crc32_raw(b):
    c = 0
    for x in b:
        c ^= x
        for _ in range(8):
            c = (c >> 1) ^ (0xedb88320 & -(c & 1))
    return c & 0xffffffff

def blob(text_path, out_path):
    t = open(text_path, "rb").read()
    open(out_path, "wb").write(struct.pack("<III", 0x4e524b4e, len(t), crc32_raw(t)) + t)
    return ["-device", "loader,file=%s,addr=0x09ef0000,force-raw=on" % out_path]
