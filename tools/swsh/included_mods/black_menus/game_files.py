"""Reads and recolours the game's packed files. Used by the other scripts here.

The game keeps everything in one big image, romfs.bin. Inside it, each screen of
the interface is an archive (.arc) holding layouts (.bflyt: which pictures and
text go where, in which colours), animations (.bflan) and textures (.bntx).

Every change is made in place: files keep their size and nothing moves.
"""
import struct

# Every UI archive keeps its textures together in this one file.
TEXTURE_FILE = "timg/__Combined.bntx"

NO_ENTRY = 0xFFFFFFFF
WHITE = bytes([255, 255, 255, 255])
BLACK = bytes([0, 0, 0, 255])

# What an animation can recolour.
CORNER_COLOURS = b"FLVC"    # the corners of a picture, window or text
MATERIAL_COLOURS = b"FLMC"  # a material's "black colour" and "white colour"


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def text_at(data, offset):
    return bytes(data[offset:data.index(b"\0", offset)]).decode("ascii")


# --- Reading ------------------------------------------------------------------

def list_game_files(image):
    """Return {path: (offset, size)} for every file in the RomFS image."""
    header = struct.unpack("<10Q", image.read(80))
    image.seek(header[3])
    folders = image.read(header[4])
    image.seek(header[7])
    files = image.read(header[8])
    data_start = header[9]

    found = {}
    pending = [(0, "")]
    while pending:
        folder, parent = pending.pop()
        # Folders and files are linked lists: each entry points to its next sibling.
        while folder != NO_ENTRY:
            _, sibling, child, file, _, length = struct.unpack_from("<6I", folders, folder)
            name = folders[folder + 24:folder + 24 + length].decode()
            path = f"{parent}{name}/" if name else parent
            if child != NO_ENTRY:
                pending.append((child, path))
            while file != NO_ENTRY:
                _, next_file, start, size, _, length = struct.unpack_from("<IIQQII", files, file)
                name = files[file + 32:file + 32 + length].decode()
                found[path + name] = (data_start + start, size)
                file = next_file
            folder = sibling
    return found


def list_archive(archive):
    """Return {name: offset} for the files in a SARC, Nintendo's UI archive format."""
    data_start = u32(archive, 0x0C)
    count = u16(archive, 0x1A)
    names_start = 0x20 + 16 * count + 8
    files = {}
    for i in range(count):
        _, name_info, start, _ = struct.unpack_from("<4I", archive, 0x20 + 16 * i)
        name = text_at(archive, names_start + (name_info & 0xFFFFFF) * 4)
        files[name] = data_start + start
    return files


def find_in_archive(archive, wanted):
    files = list_archive(archive)
    if wanted not in files:
        raise ValueError(f"{wanted} is not in this archive")
    return files[wanted]


def find_textures(archive):
    """Return {texture name: slice of the archive holding its pixels}.

    BNTX is Nintendo's texture container: a table of pointers, one per texture,
    each leading to a header (BRTI) with the name, the size and the pixel data's
    position. Pointers are 64-bit, but these files are small enough to read as 32.
    """
    if TEXTURE_FILE.encode() not in archive:
        return {}
    bntx = find_in_archive(archive, TEXTURE_FILE)
    count, table = u32(archive, bntx + 0x24), bntx + u32(archive, bntx + 0x28)

    textures = {}
    for i in range(count):
        header = bntx + u32(archive, table + 8 * i)
        name = bntx + u32(archive, header + 0x60)
        length = u16(archive, name)
        name = bytes(archive[name + 2:name + 2 + length]).decode()
        size = u32(archive, header + 0x50)
        pixels = bntx + u32(archive, bntx + u32(archive, header + 0x70))
        textures[name] = slice(pixels, pixels + size)
    return textures


def sections(data, file_start):
    """Yield (type, offset) for each section of a layout or animation file."""
    offset = file_start + u16(data, file_start + 6)
    for _ in range(u16(data, file_start + 16)):
        yield bytes(data[offset:offset + 4]), offset
        offset += u32(data, offset + 4)


# --- Recolouring layouts -------------------------------------------------------

def find_material(archive, layout, name):
    """Return the offset of a material: the settings for how a picture is drawn."""
    for kind, section in sections(archive, find_in_archive(archive, layout)):
        if kind != b"mat1":
            continue
        for i in range(u16(archive, section + 8)):
            material = section + u32(archive, section + 12 + 4 * i)
            if text_at(archive, material) == name:
                return material
    raise ValueError(f"{name} not found in {layout}")


def replace_colour(archive, offset, old, new, name):
    """Change a colour, but only if it is the one we expect to find there."""
    if archive[offset:offset + len(old)] != old:
        raise ValueError(f"{name} has an unexpected colour: is this game version 1.3.2?")
    archive[offset:offset + len(new)] = new


def change_tint(archive, layout, material_name, old, new):
    """Change a material's "white colour": what the white in its picture becomes."""
    material = find_material(archive, layout, material_name)
    replace_colour(archive, material + 40, old, new, material_name)


def change_black_colour(archive, layout, material_name, old, new):
    """Change a material's "black colour": what the black in its picture becomes."""
    material = find_material(archive, layout, material_name)
    replace_colour(archive, material + 36, old, new, material_name)


def change_corners(archive, layout, pane, old, new):
    """Change the colours a picture, window or text is multiplied by."""
    for kind, section in sections(archive, find_in_archive(archive, layout)):
        if kind not in (b"pic1", b"wnd1", b"txt1") or text_at(archive, section + 12) != pane:
            continue
        if kind == b"txt1":
            colours, count = section + 104, 2  # top and bottom of the letters
        elif kind == b"wnd1":
            colours, count = section + u32(archive, section + 104), 4
        else:
            colours, count = section + 84, 4
        replace_colour(archive, colours, old * count, new * count, pane)
        return
    raise ValueError(f"{pane} not found in {layout}")


def shrink_to_nothing(archive, layout, pane):
    """Hide a group of panes by scaling it to zero, along with everything inside it.

    Scale is used rather than the visible flag or the opacity because the game
    may set those itself to show the group. The group must be a plain pane (pan1).
    """
    for kind, section in sections(archive, find_in_archive(archive, layout)):
        if kind == b"pan1" and text_at(archive, section + 12) == pane:
            scale = section + 68  # width, then height
            if struct.unpack_from("<ff", archive, scale) != (1.0, 1.0):
                raise ValueError(f"{pane} has an unexpected scale: is this game version 1.3.2?")
            struct.pack_into("<ff", archive, scale, 0.0, 0.0)
            return
    raise ValueError(f"{pane} not found in {layout}")


# --- Recolouring animations ----------------------------------------------------

def animation_tags(archive, animation, target, kind):
    """Yield the offset of each block that animates one kind of property of a
    pane or material."""
    for section_type, section in sections(archive, find_in_archive(archive, animation)):
        if section_type != b"pai1":
            continue
        entry_table = section + u32(archive, section + 16)
        for i in range(u16(archive, section + 14)):
            entry = section + u32(archive, entry_table + 4 * i)
            if text_at(archive, entry) != target:
                continue
            for t in range(archive[entry + 28]):
                tag = entry + u32(archive, entry + 32 + 4 * t)
                if archive[tag:tag + 4] == kind:
                    yield tag


def tag_curves(archive, tag):
    """Return {channel: offset} for a tag's curves. A curve is a list of keys for
    a single number, such as "red"."""
    curves = [tag + u32(archive, tag + 8 + 4 * c) for c in range(archive[tag + 4])]
    return {archive[curve + 1]: curve for curve in curves}


def animation_curves(archive, animation, target, kind):
    """Yield (offset, channel) of each curve that animates a target."""
    for tag in animation_tags(archive, animation, target, kind):
        for channel, curve in tag_curves(archive, tag).items():
            yield curve, channel


def invert_keys(archive, curve):
    """Turn every colour value in a curve into its opposite: 255 becomes 0."""
    if archive[curve + 2] != 2:
        raise ValueError("Unexpected key type in a colour animation")
    first_key = curve + u32(archive, curve + 8)
    for k in range(u16(archive, curve + 4)):
        # A key is three floats: frame, value, slope.
        key = first_key + 12 * k
        value, slope = struct.unpack_from("<ff", archive, key + 4)
        struct.pack_into("<ff", archive, key + 4, 255.0 - value, -slope)


def read_keys(archive, curve):
    """Return a curve's keys as (frame, value, slope)."""
    if archive[curve + 2] != 2:
        raise ValueError("Unexpected key type in a colour animation")
    first_key = curve + u32(archive, curve + 8)
    return [struct.unpack_from("<fff", archive, first_key + 12 * k)
            for k in range(u16(archive, curve + 4))]


def key_moments(curves):
    """List every moment any of the curves has a key, as (frame, repeat).

    Two keys on one frame make an instant jump, so a repeated frame counts twice.
    """
    moments = set()
    for keys in curves:
        frames = [key[0] for key in keys]
        moments.update((frame, frames[:i].count(frame)) for i, frame in enumerate(frames))
    return sorted(moments)


def value_at(keys, moment):
    """Return a curve's value at a moment, filling in between keys in a straight line."""
    frame, repeat = moment
    on_frame = [value for key_frame, value, _ in keys if key_frame == frame]
    if on_frame:
        return on_frame[min(repeat, len(on_frame) - 1)]
    before = [key for key in keys if key[0] < frame]
    after = [key for key in keys if key[0] > frame]
    if not before or not after:
        return (before[-1] if before else after[0])[1]
    (start, first, _), (end, last, _) = before[-1], after[0]
    return first + (last - first) * (frame - start) / (end - start)


def drop_idle_keys(keys):
    """Remove the keys in the middle of a flat stretch: they do nothing."""
    if len({value for _, value, _ in keys}) == 1:
        return keys[:1]
    return [key for i, key in enumerate(keys)
            if i in (0, len(keys) - 1) or not keys[i - 1][1] == key[1] == keys[i + 1][1]]


def recolour_tag(archive, tag, change):
    """Apply change(red, green, blue) to every colour in an animation block.

    The game stores red, green and blue as separate curves, and gives a curve one
    key when its value never moves. White fading to pink has a red that stays at
    255, so turning the white black needs more keys than that curve has room for.
    To make room, the block is rewritten with identical key lists stored once:
    opposite corners always match, so it ends up no bigger than before.
    """
    curves = tag_curves(archive, tag)
    keys = {channel: read_keys(archive, curve) for channel, curve in curves.items()}

    for red in range(0, 16, 4):  # each colour is 4 channels: red, green, blue, alpha
        channels = [red, red + 1, red + 2]
        if red not in keys:
            continue
        moments = key_moments([keys[c] for c in channels])
        old_colours = [tuple(round(value_at(keys[c], m)) for c in channels) for m in moments]
        colours = [change(*colour) for colour in old_colours]
        if colours == old_colours:
            continue  # keep its original keys, which are shorter
        for i, channel in enumerate(channels):
            keys[channel] = drop_idle_keys(
                [(m[0], float(colour[i]), 0.0) for m, colour in zip(moments, colours)])

    write_curves(archive, tag, curves, keys)


def write_curves(archive, tag, curves, keys):
    start = min(curves.values())
    end = max(curve + u32(archive, curve + 8) + 12 * u16(archive, curve + 4)
              for curve in curves.values())
    headers = {channel: bytes(archive[curve:curve + 4]) for channel, curve in curves.items()}

    block = bytearray(12 * len(curves))
    stored = {}  # key list -> where it was written
    for i, channel in enumerate(curves):
        packed = b"".join(struct.pack("<fff", *key) for key in keys[channel])
        if packed not in stored:
            stored[packed] = len(block)
            block += packed
        header = 12 * i
        block[header:header + 4] = headers[channel]
        struct.pack_into("<HHI", block, header + 4, len(keys[channel]), 0, stored[packed] - header)
        struct.pack_into("<I", archive, tag + 8 + 4 * i, start + header - tag)
    if len(block) > end - start:
        raise ValueError("The new colours don't fit in this animation")
    archive[start:start + len(block)] = block


def recolour_animations(archive, layout_name, target, kind, change):
    """Recolour one pane or material in every animation of a layout."""
    changed = 0
    for name in list_archive(archive):
        if name.startswith(f"anim/{layout_name}_"):
            for tag in animation_tags(archive, name, target, kind):
                try:
                    recolour_tag(archive, tag, change)
                except ValueError as error:
                    raise ValueError(f"{name}, {target}: {error}") from None
                changed += 1
    if not changed:
        raise ValueError(f"{layout_name} has no colour animation for {target}")
