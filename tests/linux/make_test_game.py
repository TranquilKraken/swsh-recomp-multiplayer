"""Writes a stand-in for the extracted game: folders and files of the shape the setup looks for, with nothing of the game
in them. Its program is twenty instructions written here: it computes a letter with vector arithmetic, prints "OKB" with
svcOutputDebugString and exits. So the whole way from a picked folder to running game code can be tried without the game
(tests/linux/appimage_test.sh).
Usage: make_test_game.py <folder> [title id, default Sword's]"""
import os
import struct
import sys

START = [
    0xA9BE7BFD,  # stp x29, x30, [sp, #-32]!
    0x910003FD,  # mov x29, sp
    0x94000007,  # bl  calc
    0xF9000BE0,  # str x0, [sp, #16]
    0x910043E0,  # add x0, sp, #16
    0xD2800061,  # mov x1, #3
    0xD40004E1,  # svc #0x27        OutputDebugString
    0xD40000E1,  # svc #0x7         ExitProcess
    0x14000000,  # b   .
    # calc: 2 * 4 + 4 + sqrt(4) = 14, + 52 = 'B'
    0x4F00F400,  # fmov v0.4s, #2.0
    0x4F00F601,  # fmov v1.4s, #4.0
    0x6E21DC00,  # fmul v0.4s, v0.4s, v1.4s
    0x4E21D400,  # fadd v0.4s, v0.4s, v1.4s
    0x6EA1F822,  # fsqrt v2.4s, v1.4s
    0x4E22D400,  # fadd v0.4s, v0.4s, v2.4s
    0x4EA1B800,  # fcvtzs v0.4s, v0.4s
    0x0E1C3C00,  # umov w0, v0.s[3]
    0x1100D000,  # add w0, w0, #52
    0xD28969E1,  # mov x1, #0x4b4f  "OK"
    0xAA004020,  # orr x0, x1, x0, lsl #16
    0xD65F03C0,  # ret
]
RET = [0xD65F03C0]
ENTRY = b'_ZN2nn4init5StartEmmPFvvES2_'
N_FILES = 33000  # (the setup refuses an image with under 30000: runtime/romfs_build.c)


def nso(name, words, symbol):
    text = struct.pack(f'<II{len(words)}I', 0, 0x1000, *words)  # (the second word: where MOD0 is)
    strtab = b'\0' + symbol + b'\0'
    # .rodata at 0x1000: MOD0, then the symbol table, its hash table (only the count is read) and the names
    sym, hsh, strs = 0x1040, 0x1080, 0x10A0
    ro = bytearray(0x200)
    struct.pack_into('<4s6i', ro, 0, b'MOD0', 0x1000, 0x1800, 0x1800, -0x1000, -0x1000, 0x1800)
    struct.pack_into('<IBBHQQ', ro, sym - 0x1000 + 24, 1, 0x12, 0, 1, 8, len(words) * 4)
    struct.pack_into('<II', ro, hsh - 0x1000, 1, 2)
    ro[strs - 0x1000:strs - 0x1000 + len(strtab)] = strtab
    data = struct.pack('<10Q', 4, hsh, 5, strs, 6, sym, 10, len(strtab), 0, 0)  # .dynamic, at 0x2000
    out = bytearray(0x100)
    out[:4] = b'NSO0'
    off = 0x100
    for i, (mem, seg) in enumerate(((0, text), (0x1000, ro), (0x2000, data))):
        struct.pack_into('<III', out, 0x10 + i * 0x10, off, mem, len(seg))
        struct.pack_into('<I', out, 0x60 + i * 4, len(seg))
        off += len(seg)
    struct.pack_into('<I', out, 0x3C, 0x1000)
    out[0x40:0x60] = (b'test ' + name.encode()).ljust(0x20, b'\0')
    return bytes(out) + text + bytes(ro) + data


def main():
    root = sys.argv[1]
    title = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x0100ABF008968000
    exefs, files = os.path.join(root, 'exefs'), os.path.join(root, 'romfs', 'bin', 'test')
    os.makedirs(exefs)
    os.makedirs(os.path.join(root, 'romfs', 'bin', 'message', 'English'))
    npdm = bytearray(0x120)
    npdm[:4] = b'META'
    npdm[0xE] = 44
    struct.pack_into('<I', npdm, 0x1C, 0x100000)
    struct.pack_into('<I', npdm, 0x70, 0x80)
    npdm[0x80:0x84] = b'ACI0'
    struct.pack_into('<Q', npdm, 0x90, title)
    mods = {'main': (RET, b'nnMain'), 'sdk': (START, ENTRY), 'subsdk0': (RET, b'a'), 'subsdk1': (RET, b'b')}
    for name, (words, symbol) in mods.items():
        with open(os.path.join(exefs, name), 'wb') as f:
            f.write(nso(f'{name} {title:x}', words, symbol))
    with open(os.path.join(exefs, 'main.npdm'), 'wb') as f:
        f.write(npdm)
    with open(os.path.join(exefs, 'rtld'), 'wb') as f:
        f.write(b'test')
    for i in range(N_FILES):
        d = os.path.join(files, f'{i // 1000:02d}')
        if i % 1000 == 0:
            os.makedirs(d)
        with open(os.path.join(d, f'{i}'), 'wb') as f:
            f.write(b'%d' % i)


main()
