"""Assembles event scripts for the game.

The game's event scripts are written in Pawn, a small C-like language, and compiled to bytecode (.amx files). There is
no Pawn compiler here that makes the game's variant, so a script is put together from single instructions instead.

How the bytecode works, as far as it is needed here:
  - The machine has a main register (PRI) and a stack. A call's arguments are pushed last one first, then their size in
    bytes. Every value, or "cell", is 8 bytes.
  - The game's own functions ("natives": show a message, open a menu...) are called with SYSREQ_N. The script lists the
    natives it uses, by a hash of their names.
  - Instructions from 162 up are "packed": the argument sits in the upper half of the instruction's own cell.
  - In the file every cell is written 7 bits at a time, so small numbers take one byte ("compact encoding").
"""
import struct
from contextlib import contextmanager

CELL = 8
STACK_BYTES = 8192

# Instructions, by the numbers the game's scripts use
PUSH_C, PROC, RETN, CALL, JUMP, JZER, JNZ = 39, 46, 48, 49, 51, 53, 54
ZERO_PRI, ZERO_ALT, EQ_C_PRI, HALT, SYSREQ_N = 89, 90, 105, 120, 135
PACKED_LOAD_GLOBAL, PACKED_PUSH_C, PACKED_PUSH_ARGUMENT, PACKED_HALT = 162, 188, 190, 210

# Halting with this number pauses the script; it goes on after the halt when the game resumes it
SLEEP = 12
FIRST_ARGUMENT = 3 * CELL  # (above the saved frame, the return address and the arguments' size)

HEADER = struct.Struct("<iHBBHH12i")
TABLE_ROW = struct.Struct("<QI")  # an address and a name's hash


def native_hash(name):
    value = 0
    for byte in name.encode():
        value = ((value * 0x83) ^ byte) & 0xFFFFFFFF
    return value


def compact(cells):
    """The cells in the file's encoding: 7 bits a byte, highest first, the top bit set on all but the last byte."""
    out = bytearray()
    for cell in cells:
        cell = (cell + (1 << 63)) % (1 << 64) - (1 << 63)  # (as a signed number: small negative ones stay short)
        groups = [cell & 0x7F]
        rest = cell >> 7
        while rest != (-1 if groups[-1] & 0x40 else 0):  # (until the last group's sign bit says the rest)
            groups.append(rest & 0x7F)
            rest >>= 7
        if len(groups) == 10:
            groups[-1] &= 1  # (a cell has only one bit left for the tenth byte)
        out += bytes(group | 0x80 for group in groups[:0:-1]) + bytes([groups[0]])
    return bytes(out)


class Script:
    def __init__(self):
        self.cells = [PACKED_HALT]  # (every script starts with a stop, for returning from its main function)
        self.natives = []
        self.labels = {}
        self.jumps = []  # (cell holding the distance, label): filled in at the end, when every label is known
        self.unnamed = 0

    # ---- Instructions

    def op(self, opcode, *arguments):
        self.cells += [opcode, *arguments]

    def packed(self, opcode, argument):
        self.cells.append((argument << 32) | opcode)

    def jump(self, opcode, label):
        self.jumps.append((len(self.cells) + 1, label))
        self.op(opcode, 0)

    def label(self):
        self.unnamed += 1
        return f"label {self.unnamed}"

    def place(self, label):
        self.labels[label] = len(self.cells)

    # ---- What the scripts are written with

    @contextmanager
    def function(self, name):
        self.place(name)
        self.op(PROC)
        yield
        self.op(ZERO_PRI)
        self.op(RETN)

    def push(self, value):
        if 0 <= value < 1 << 31:
            self.packed(PACKED_PUSH_C, value)
        else:
            self.op(PUSH_C, value)

    def native(self, name, *arguments):
        """Calls a function of the game. What it returns is in PRI afterwards."""
        for value in reversed(arguments):
            self.push(value)
        self.op(SYSREQ_N, self._native_index(name), len(arguments) * CELL)

    def call(self, function, *arguments):
        """Calls a function of this script."""
        for value in reversed(arguments):
            self.push(value)
        self.push(len(arguments) * CELL)
        self.jump(CALL, function)

    def load_event(self):
        """Puts the event that the game started this script for in PRI. (The script's first global has it.)"""
        self.packed(PACKED_LOAD_GLOBAL, 0)

    @contextmanager
    def only_if(self, value):
        """The part inside runs only when PRI is this value."""
        end = self.label()
        self.op(EQ_C_PRI, value)
        self.jump(JZER, end)
        yield
        self.place(end)

    def add_pause_function(self):
        """Adds pause(frames), which wait_until uses."""
        with self.function("pause"):
            self.packed(PACKED_PUSH_ARGUMENT, FIRST_ARGUMENT)
            self.op(SYSREQ_N, self._native_index("_Suspend"), CELL)
            self.op(ZERO_PRI)
            self.op(ZERO_ALT)
            self.op(HALT, SLEEP)

    def wait_until(self, native):
        """Asks the game once a frame until the answer is yes."""
        ask, done = self.label(), self.label()
        self.place(ask)
        self.native(native)
        self.jump(JNZ, done)
        self.call("pause", 1)
        self.jump(JUMP, ask)
        self.place(done)

    def _native_index(self, name):
        hashed = native_hash(name)
        if hashed not in self.natives:
            self.natives.append(hashed)
        return self.natives.index(hashed)

    # ---- The file

    def build(self, main, model):
        """The .amx file. The tables that are the same in every script of the game are taken from `model`, one of them."""
        cells = list(self.cells)
        for cell, label in self.jumps:
            cells[cell] = (self.labels[label] - (cell - 1)) * CELL  # (counted from the jump instruction itself)

        size, *kind, model_code, model_data, _, _, _, _, _, libraries, variables, tags, names, overlays = \
            HEADER.unpack_from(model)
        shared_tables = model[libraries:model_code]
        variable_count = (tags - variables) // TABLE_ROW.size
        model_cells = _expand(model[model_code:size])
        first_global = (model_data - model_code) // CELL
        script_globals = model_cells[first_global:first_global + variable_count]

        natives = HEADER.size
        native_table = b"".join(TABLE_ROW.pack(0, hashed) for hashed in self.natives)
        moved = natives + len(native_table) - libraries
        code = natives + len(native_table) + len(shared_tables)
        data = code + CELL * len(cells)
        heap = data + CELL * len(script_globals)
        body = compact(cells + script_globals)
        header = HEADER.pack(code + len(body), *kind, code, data, heap, heap + STACK_BYTES, self.labels[main] * CELL,
                             natives, natives,  # (no public functions: that table is empty)
                             *(table + moved for table in (libraries, variables, tags, names, overlays)))
        return header + native_table + shared_tables + body


def _expand(encoded):
    """The cells of a compact-encoded file."""
    cells, value, start = [], 0, True
    for byte in encoded:
        group = byte & 0x7F
        value = (group - 0x80 if group & 0x40 else group) if start else (value << 7) | group
        start = not byte & 0x80
        if start:
            cells.append(value)
    return cells
