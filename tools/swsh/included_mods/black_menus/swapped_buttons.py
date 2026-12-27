"""The Black menus mod, and the X and Y button pictures trade places on every screen that shows them.

For an Xbox controller with the "Western" layout: there the button marked Y does what the game calls X.
"""
from . import black_menus
from .game_files import find_textures, list_game_files

X_ICON = "button_icon_X_00^t"
Y_ICON = "button_icon_Y_00^t"


def find_icons(archive):
    textures = find_textures(archive)
    return {name: textures[name] for name in (X_ICON, Y_ICON) if name in textures}


def read_prompt_archives(image_path):
    """Return {path: archive} for every game archive with an X or Y icon."""
    archives = {}
    with open(image_path, "rb") as image:
        for path, (offset, size) in list_game_files(image).items():
            if path.endswith(".arc"):
                image.seek(offset)
                archive = bytearray(image.read(size))
                if find_icons(archive):
                    archives[path] = archive
    return archives


def collect_pictures(archives):
    """Return {icon name: pixels}, checking that every archive has the same ones.

    Some archives hold only one of the two icons, so the other has to come from
    elsewhere. That is safe only while all the copies are identical.
    """
    pictures = {}
    for path, archive in archives.items():
        for name, pixels in find_icons(archive).items():
            if pictures.setdefault(name, bytes(archive[pixels])) != archive[pixels]:
                raise ValueError(f"{path} has a different {name}: is this game version 1.3.2?")
    if len(pictures[X_ICON]) != len(pictures[Y_ICON]):
        raise ValueError("The X and Y pictures are not the same size")
    return pictures


def swap_icons(archive, pictures):
    """Put Y's picture under X's name and the other way round.

    Only pixels are replaced, so file sizes and offsets never change.
    """
    for name, pixels in find_icons(archive).items():
        if not any(archive[pixels]):
            continue  # blanked by black_menus.py (the Y-Comm button): keep it hidden
        archive[pixels] = pictures[Y_ICON if name == X_ICON else X_ICON]


def build(image_path):
    """The mod's files, {path in the game: content}."""
    archives = read_prompt_archives(image_path)
    pictures = collect_pictures(archives)  # (from the game's own files: the black menu's have blanked a Y)
    archives.update(black_menus.build(image_path))
    for archive in archives.values():
        swap_icons(archive, pictures)
    return archives
