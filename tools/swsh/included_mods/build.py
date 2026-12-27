"""Makes the mods that come with the port, from the player's own copy of the game.

A release can't have the mods themselves: they are the game's files with changes. It has this program instead (frozen as
modbuilder/, see tools/modbuilder.spec), which runtime/includedmods.c runs when one is turned on. By hand:

  python build.py <extracted/romfs.bin> <folder> gym-outfits black-menus     (makes <folder>/<mod>/romfs/...)
"""
import argparse
from pathlib import Path

from black_menus import black_menus, swapped_buttons
from gym_outfits import gym_outfits

# The names are the ones in runtime/includedmods.c. Each function takes the game's image (romfs.bin, which is only read)
# and gives {path in the game: content}.
MODS = {
    "gym-outfits": gym_outfits.build,
    "black-menus": black_menus.build,
    "black-menus-swapped-xy": swapped_buttons.build,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("mods", nargs="+", choices=MODS)
    args = parser.parse_args()
    for mod in args.mods:
        files = MODS[mod](args.image)
        for path, content in files.items():
            target = args.folder / mod / "romfs" / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
        print(f"{mod}: {len(files)} files")


if __name__ == "__main__":
    main()
