"""Reads the game's files and changes them: the RomFS image, archives (.gfpak), tables (flatbuffers) and texts.

Changes to a file only add to its end and point the old part at the addition. Nothing else in it moves, so whatever is
not understood stays as the game wrote it.
"""
import struct
from typing import NamedTuple

NO_ENTRY = 0xFFFFFFFF
NO_NAME = 0xCBF29CE484222645  # the hash of an empty text


def name_hash(text):
    """The game's 64-bit hash (FNV-1a with its own start value). Names are nearly always stored as this."""
    value = NO_NAME
    for byte in text.encode():
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


# ---- The RomFS image: every file of the game

class GameImage:
    def __init__(self, path):
        self.file = open(path, "rb")
        header = struct.unpack("<10Q", self.file.read(80))
        self.folders = self._part(header[3], header[4])
        self.files = self._part(header[7], header[8])
        self.data_start = header[9]
        self.found = {}
        self._list_folder(0, "")

    def _part(self, start, size):
        self.file.seek(start)
        return self.file.read(size)

    def _list_folder(self, folder, path):
        """Folders and files are linked lists: each entry names its next sibling."""
        _, _, child, file, _, _ = struct.unpack_from("<6I", self.folders, folder)
        while file != NO_ENTRY:
            _, next_file, start, size, _, length = struct.unpack_from("<IIQQII", self.files, file)
            self.found[path + self.files[file + 32:file + 32 + length].decode()] = (self.data_start + start, size)
            file = next_file
        while child != NO_ENTRY:
            _, next_child, _, _, _, length = struct.unpack_from("<6I", self.folders, child)
            self._list_folder(child, path + self.folders[child + 24:child + 24 + length].decode() + "/")
            child = next_child

    def read(self, path):
        return self._part(*self.found[path])


# ---- LZ4, the compression inside archives

def lz4_unpack(packed, size):
    out, at = bytearray(), 0

    def long_length(length, at):
        if length == 15:
            while True:
                length += packed[at]
                at += 1
                if packed[at - 1] != 255:
                    break
        return length, at

    while len(out) < size:
        token = packed[at]
        literals, at = long_length(token >> 4, at + 1)
        out += packed[at:at + literals]
        at += literals
        if len(out) >= size:
            break
        distance = struct.unpack_from("<H", packed, at)[0]
        length, at = long_length(token & 15, at + 2)
        for _ in range(length + 4):  # (byte by byte: a copy may overlap what it writes)
            out.append(out[-distance])
    return bytes(out)


def lz4_pack(data):
    """One long run of literal bytes: valid LZ4 that saves no space, which a few kilobytes don't need."""
    if len(data) < 15:
        return bytes([len(data) << 4]) + data
    rest = len(data) - 15
    return b"\xF0" + b"\xFF" * (rest // 255) + bytes([rest % 255]) + data


# ---- Archives (.gfpak)

class Archive:
    ENTRY = struct.Struct("<HHIIIQ")  # level, compression (2 = LZ4), size, packed size, filler, position

    def __init__(self, data):
        if data[:8] != b"GFLXPACK":
            raise ValueError("not an archive")
        self.data = bytearray(data)
        count = struct.unpack_from("<I", data, 0x10)[0]
        self.entries, hashes = struct.unpack_from("<QQ", data, 0x18)
        self.hashes = struct.unpack_from(f"<{count}Q", data, hashes)

    def _entry(self, path):
        return self.entries + self.ENTRY.size * self.hashes.index(name_hash(path))

    def read(self, path):
        _, compression, size, packed_size, _, start = self.ENTRY.unpack_from(self.data, self._entry(path))
        if compression != 2:
            raise ValueError(f"{path}: unexpected compression {compression}")
        return lz4_unpack(self.data[start:start + packed_size], size)

    def replace(self, path, content):
        entry = self._entry(path)
        level, compression, _, _, filler, _ = self.ENTRY.unpack_from(self.data, entry)
        self.data += bytes(-len(self.data) % 16)
        packed = lz4_pack(content)
        self.ENTRY.pack_into(self.data, entry, level, compression, len(content), len(packed), filler, len(self.data))
        self.data += packed


# ---- Tables (flatbuffers)
# A table is a list of numbered fields, each of which may be missing. Text, lists and tables inside it are stored
# elsewhere, as a distance forward from the field to them.

def u8(value): return struct.pack("<B", value)
def u32(value): return struct.pack("<I", value)
def u64(value): return struct.pack("<Q", value)
def f32(value): return struct.pack("<f", value)


class Tables:
    def __init__(self, data):
        self.data = bytearray(data)
        self.root = self.follow(0)

    def _u32(self, at):
        return struct.unpack_from("<I", self.data, at)[0]

    def follow(self, at):
        return at + self._u32(at)

    def point(self, at, target):
        if target <= at:
            raise ValueError("a flatbuffer can only point forward")
        struct.pack_into("<I", self.data, at, target - at)

    def field(self, table, number):
        """Where this field of the table is, or None if the table doesn't have it."""
        layout = table - struct.unpack_from("<i", self.data, table)[0]
        if 4 + 2 * number >= struct.unpack_from("<H", self.data, layout)[0]:
            return None
        offset = struct.unpack_from("<H", self.data, layout + 4 + 2 * number)[0]
        return table + offset if offset else None

    def hash_field(self, table, number):
        at = self.field(table, number)
        return struct.unpack_from("<Q", self.data, at)[0] if at else 0

    def rows(self, table, number):
        """The tables in this list field."""
        start = self.follow(self.field(table, number))
        return [self.follow(start + 4 + 4 * i) for i in range(self._u32(start))]

    def append(self, value):
        """Writes a table ({field number: value}), a list of tables or a text at the end. Returns where it is."""
        if isinstance(value, dict):
            return self._append_table(value)
        self.data += bytes(-len(self.data) % 4)
        start = len(self.data)
        if isinstance(value, str):
            self.data += u32(len(value)) + value.encode() + b"\0"
        else:
            self.data += u32(len(value)) + bytes(4 * len(value))
            for i, row in enumerate(value):
                self.point(start + 4 + 4 * i, self.append(row))
        return start

    def _append_table(self, fields):
        def size(value):
            return len(value) if isinstance(value, bytes) else 4  # (numbers are bytes already; the rest is a distance)

        # Largest first, so that every number lands on a multiple of its own size
        offsets, table_size = {}, 4
        for number in sorted(fields, key=lambda number: -size(fields[number])):
            offsets[number] = table_size
            table_size += size(fields[number])
        layout = struct.pack("<HH", 4 + 2 * (max(fields) + 1), table_size)
        layout += b"".join(struct.pack("<H", offsets.get(i, 0)) for i in range(max(fields) + 1))

        self.data += bytes(-(len(self.data) + len(layout) + 4) % 8)
        self.data += layout
        table = len(self.data)
        self.data += struct.pack("<i", len(layout)) + bytes(table_size - 4)
        for number, value in fields.items():
            at = table + offsets[number]
            if isinstance(value, bytes):
                self.data[at:at + len(value)] = value
            else:
                self.point(at, self.append(value))
        return table

    def add_row(self, table, number, row):
        """Adds a row to a list whose rows all come after it in the file, as in the tables the game's tools write."""
        start = self.follow(self.field(table, number))
        count = self._u32(start)
        end = start + 4 + 4 * count
        if any(target < end for target in self.rows(table, number)):
            raise ValueError("this list's rows are not all after it")
        self.data[end:end] = bytes(8)  # (room for one more, and 8 so that what follows stays aligned)
        struct.pack_into("<I", self.data, start, count + 1)
        for at in range(start + 4, end, 4):
            struct.pack_into("<I", self.data, at, self._u32(at) + 8)
        self.point(end, self.append(row))

    def move_and_add_row(self, table, number, row):
        """Adds a row to a list anywhere in the file: the list moves to the end, where it can grow without shifting the rest.
        Its old rows are copied along, because the format can only point forward."""
        old_rows = self.rows(table, number)
        self.data += bytes(-len(self.data) % 4)
        start = len(self.data)
        self.data += u32(len(old_rows) + 1) + bytes(4 * (len(old_rows) + 1))
        for i, old_row in enumerate(old_rows):
            self.point(start + 4 + 4 * i, self._copy(old_row, row))
        self.point(start + 4 + 4 * len(old_rows), self.append(row))
        self.point(self.field(table, number), start)

    def _copy(self, table, example):
        """Copies a table to the end, with the tables inside it. The file doesn't say which fields those are, so `example`
        does: a table of the same kind, as for append."""
        layout = table - struct.unpack_from("<i", self.data, table)[0]
        table_size = struct.unpack_from("<H", self.data, layout + 2)[0]
        self.data += bytes((table - len(self.data)) % 8)  # (its numbers stay as aligned as they were)
        copied = len(self.data)
        self.data += self.data[table:table + table_size]
        struct.pack_into("<i", self.data, copied, copied - layout)  # (the layout can be shared: this one may point back)
        for number, value in example.items():
            if not isinstance(value, bytes) and self.field(table, number):
                if not isinstance(value, dict):
                    raise ValueError("copying texts and lists is not written yet")
                self.point(self.field(copied, number), self._copy(self.follow(self.field(table, number)), value))
        return copied


# ---- Texts
# Two files: .dat holds the lines, scrambled; .tbl their names, in the same order.

FIRST_KEY, KEY_STEP = 0x7C89, 0x2983


class Line(NamedTuple):
    characters: list  # 16-bit numbers, with a 0 at the end
    grammar: int = 0  # what the game knows about the words, such as their gender


def _scramble(characters, line):
    """Scrambles a line, or unscrambles it: it is the same step both ways."""
    key = (FIRST_KEY + KEY_STEP * line) & 0xFFFF
    out = []
    for character in characters:
        out.append(character ^ key)
        key = ((key << 3) | (key >> 13)) & 0xFFFF
    return out


def read_texts(lines_file, names_file):
    """{name: Line}"""
    names, at = [], 8
    for _ in range(struct.unpack_from("<I", names_file, 4)[0]):
        length = struct.unpack_from("<H", names_file, at + 8)[0]
        names.append(names_file[at + 10:at + 10 + length - 1].decode())
        at += 10 + length
    count, start = struct.unpack_from("<2xH8xI", lines_file)
    texts = {}
    for line, name in zip(range(count), names):
        offset, length, grammar = struct.unpack_from("<iHH", lines_file, start + 4 + 8 * line)
        texts[name] = Line(_scramble(struct.unpack_from(f"<{length}H", lines_file, start + offset), line), grammar)
    return texts


def plain_text(text):
    encoded = text.encode("utf-16-le")
    return Line([*struct.unpack(f"<{len(encoded) // 2}H", encoded), 0])


def write_texts(texts, file_name):
    """The two files for {name: Line}."""
    table, lines = b"", b""
    lines_start = 4 + 8 * len(texts)
    for line, (characters, grammar) in enumerate(texts.values()):
        table += struct.pack("<iHH", lines_start + len(lines), len(characters), grammar)
        lines += struct.pack(f"<{len(characters)}H", *_scramble(characters, line))
        lines += bytes(-len(lines) % 4)
    size = lines_start + len(lines)
    lines_file = struct.pack("<HHIII", 1, len(texts), size, 0, 16) + struct.pack("<I", size) + table + lines

    names = [*texts, f"msg_{file_name}_max"]  # (the game's own files end with this one, which has no line)
    names_file = b"AHTB" + struct.pack("<I", len(names))
    for name in names:
        names_file += struct.pack("<QH", name_hash(name), len(name) + 1) + name.encode() + b"\0"
    return lines_file, names_file
