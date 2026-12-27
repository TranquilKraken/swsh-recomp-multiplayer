"""The Gym outfits mod: the changing room door in Gym lobbies opens a menu for the outfit worn in Gym challenges.

It is four kinds of file:
  - the map objects, with a "press A here" box added at each door;
  - the script the box starts (door_script.py) and its texts, in every language of the game;
  - the game's list of scripts, with this one added.
The outfit itself is the port's part: runtime/hle/gymoutfit.c.
"""
from dataclasses import dataclass

from . import door_script
from .game_formats import (NO_NAME, Archive, GameImage, Tables, f32, name_hash, plain_text, read_texts, u8, u32, u64,
                           write_texts)

MAP_OBJECTS = "bin/archive/field/resident/placement.gfpak"
SCRIPT_LIST = "bin/script/param/script_id/script_id_record.bin"
MODEL_SCRIPT = "bin/script/amx/z_wr0301_i0101.amx"

# The game's own lines, which make the menu in the languages that have no text of their own below
WARDROBE_TEXTS, ITEM_TEXTS = "script/kaifuku_kisekae_room", "common/dressup_item_name"
GAME_LINES = {
    door_script.QUESTION: (WARDROBE_TEXTS, "msg_kaifuku_kisekae_room_01"),       # What would you like to do?
    door_script.CHOOSE_OUTFIT: (WARDROBE_TEXTS, "msg_kaifuku_kisekae_room_03"),  # Change my outfit
    door_script.WHITE_UNIFORM: (ITEM_TEXTS, "SetName_text_01"),                  # Challenger Uniform
    door_script.NEVER_MIND: (WARDROBE_TEXTS, "msg_kaifuku_kisekae_room_04"),     # Nothing
}
OWN_LINES = {
    "English": {
        door_script.QUESTION: "What will you wear in Gym challenges?",
        door_script.CHOOSE_OUTFIT: "Choose an outfit",
        door_script.NEVER_MIND: "Never mind",
    },
}

# Fields of the map's tables
AREA_ZONES = 0
ZONE_OBJECT, ZONE_BOXES = 0, 9
OBJECT_NAME_IN_ZONE = 1


@dataclass
class Door:
    place: str  # as in the names of the game's files: a_<place> is the area, z_<place> the zone in it
    x: float
    z: float
    width: float = 100
    in_side_wall: bool = False  # the door faces left instead of the camera


# Measured from the models of the rooms (bin/field/model/a_<place>). Stow-on-Side and Circhester have two Gyms in the files, one
# for each version of the game.
SAME_LOBBY = ["t0301_g0101",                 # Turffield
              "t0401_g0101",                 # Hulbury
              "t0501_g0101", "t0501_g0201",  # Stow-on-Side
              "t0601_g0101",                 # Ballonlea
              "t0701_g0101", "t0701_g0201"]  # Circhester
DOORS = [
    *(Door(place, x=3240, z=2120) for place in SAME_LOBBY),
    Door("c0101_g0201", x=3302, z=1504),  # Motostoke
    Door("c0201_g0201", x=2010, z=2062, width=200, in_side_wall=True),  # Hammerlocke: the double door before the elevator
    Door("pl0102", x=2951, z=1824, in_side_wall=True),  # Wyndon: the locker room
]


def box_at(door):
    """The "press A here" box, with the fields the game's own ones have (such as a bookshelf's)."""
    thickness = 50
    size_x, size_z = (thickness, door.width) if door.in_side_wall else (door.width, thickness)
    return {0: {
        0: {  # what every object of the map has
            0: f32(door.x), 2: f32(door.z),
            6: f32(1), 7: f32(1), 8: f32(1),  # scale
            9: u64(name_hash(f"z_{door.place}_CHANGING_ROOM_DOOR")),
            10: u64(NO_NAME),
            11: u64(door_script.DOOR_EVENT),
        },
        1: f32(size_x), 2: f32(100), 3: f32(size_z),
        5: u64(NO_NAME),
        6: {0: u32(2)},  # a box, not a cylinder
        7: {0: u8(1), 1: {1: f32(150)}},  # how near the player has to be
    }}


def add_boxes(archive_file):
    archive = Archive(archive_file)
    for door in DOORS:
        path = f"bin/field/param/placement/a_{door.place}.bin"
        area = Tables(archive.read(path))
        zone = next(zone for zone in area.rows(area.root, AREA_ZONES)
                    if area.hash_field(area.follow(area.field(zone, ZONE_OBJECT)), OBJECT_NAME_IN_ZONE)
                    == name_hash(f"z_{door.place}"))
        area.move_and_add_row(zone, ZONE_BOXES, box_at(door))
        archive.replace(path, bytes(area.data))
    return bytes(archive.data)


def add_script_to_list(list_file):
    scripts = Tables(list_file)
    scripts.add_row(scripts.root, 0, {
        0: u64(door_script.DOOR_EVENT),
        1: f"bin/script/amx/{door_script.NAME}.amx",
        2: f"script/{door_script.NAME}.dat",
    })
    return bytes(scripts.data)


def menu_texts(image, language):
    def game_line(file, name):
        path = f"bin/message/{language}/{file}"
        return read_texts(image.read(path + ".dat"), image.read(path + ".tbl"))[name]

    own = OWN_LINES.get(language, {})
    return {name: plain_text(own[name]) if name in own else game_line(*line) for name, line in GAME_LINES.items()}


def languages(image):
    return sorted({path.split("/")[2] for path in image.found
                   if path.startswith("bin/message/") and path.endswith(WARDROBE_TEXTS + ".dat")})


def build(image_path):
    """The mod's files, {path in the game: content}."""
    image = GameImage(image_path)
    files = {
        MAP_OBJECTS: add_boxes(image.read(MAP_OBJECTS)),
        SCRIPT_LIST: add_script_to_list(image.read(SCRIPT_LIST)),
        f"bin/script/amx/{door_script.NAME}.amx": door_script.build(image.read(MODEL_SCRIPT)),
    }
    for language in languages(image):
        lines, names = write_texts(menu_texts(image, language), door_script.NAME)
        files[f"bin/message/{language}/script/{door_script.NAME}.dat"] = lines
        files[f"bin/message/{language}/script/{door_script.NAME}.tbl"] = names
    return files
