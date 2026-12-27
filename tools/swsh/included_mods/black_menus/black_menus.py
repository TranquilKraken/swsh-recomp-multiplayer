"""The Black menus mod: black menus, a dark battle interface (battle_ui.py), and grey dialogue boxes, choice boxes, EXP
screen, move-swap screen and Pokédex pages. It also hides the Y-Comm button and stamps.

Only a few colour values change in the game's screen files. Lower DIALOGUE_GREY to make everything grey darker.
"""
from functools import partial

from . import battle_ui
from .game_files import (BLACK, MATERIAL_COLOURS, WHITE, animation_curves,
                        change_black_colour, change_tint, find_in_archive, find_textures,
                        invert_keys, list_game_files, recolour_animations, sections,
                        shrink_to_nothing, text_at, u16, u32)

MENU_FOLDER = "bin/appli/xmenu/bin/"
MENU_PREFIX = "xmenu_top_00"  # one archive per language: _eng, _fre, ...

BUTTON_LAYOUT = "blyt/xmenu_button_00.bflyt"
CIRCLE_ANIMATIONS = ("anim/xmenu_button_00_select.bflan",
                     "anim/xmenu_button_00_unselect.bflan")
CIRCLE_PANE = "P_bg_02"
LABEL_PANE = "T_text_l_00"

# The white screen behind the red panel, seen while the menu opens and closes.
# The game shares it with the Pokémon, Bag and Options screens.
BACKGROUND_ARCHIVE = "bin/appli/common_bg/bin/common_bg_white_00.arc"
BACKGROUND_LAYOUT = "blyt/common_bg_white_00.bflyt"

# The Bag's title and icon are one black picture, invisible on a black background.
BAG_PREFIX = "bin/appli/bag/bin/bag_top_00"  # one archive per language
BAG_LAYOUT = "blyt/bag_top_00.bflyt"
BAG_TITLE_MATERIAL = "P_bag_title_00"

# The Y-Comm button shown while walking around: these four pictures make it up.
YCOMM_ARCHIVE = "bin/appli/live_comm/bin/live_comm_top_00.arc"
YCOMM_PICTURES = ("button_icon_Y_00^t", "live_comm_logo_00^s",
                  "live_comm_icon_shadow_00^s", "live_comm_windowS_body_00^s")

# The stamps that pop up above that button. The game calls each one a balloon: a
# stamp picture with the player's name. "all" is the group holding both.
STAMP_LAYOUT = "blyt/live_comm_balloon_00.bflyt"
STAMP_GROUP = "all"

# The screen going white as a battle starts. Wild and trainer battles each have
# their own version, both in the archive of shared screen fades.
FADE_ARCHIVE = "bin/appli/fade/bin/fade_common_00.arc"
FADE_LAYOUT = "blyt/fade_common_00.bflyt"
WILD_FADE_ANIMATIONS = ("anim/fade_common_00_btl_out.bflan",
                        "anim/fade_common_00_btl_exc_out.bflan")
WILD_FADE_SNAPSHOT = "P_fade_cross_texture_01"
TRAINER_FADE_SHEET = "P_white_02"

# The boxes people talk in. Lower the grey for a darker box; black text needs at
# least 118 to stay readable (4.5:1 contrast).
DIALOGUE_GREY = bytes([184, 184, 184, 255])
# {archive: (layout, the materials that draw its boxes)}. The space at the end of
# some names is really there in the game.
DIALOGUE_BOXES = {
    "bin/appli/msg/bin/msg_00.arc": (  # the box at the bottom of the screen
        "blyt/msg_00.bflyt",
        ("P_window_bg_00", "P_win_edge_L_00", "P_win_edge_R_00",  # normal
         "W_00C ", "W_00LT")),                                    # shouting
    "bin/appli/msg_pop/bin/msg_pop_00.arc": (  # speech bubbles as you walk past
        "blyt/msg_pop_00.bflyt",
        ("W_window_00C ", "W_window_00LT", "W_window_01C ", "W_window_01LT")),
}

# The screen after a battle, showing the EXP and levels your Pokémon gained.
EXP_PREFIX = "bin/appli/lvup/bin/lvup_window_00"  # one archive per language
EXP_WINDOW_LAYOUT = "blyt/lvup_window_00.bflyt"
EXP_ROW_LAYOUT = "blyt/lvup_pokeplate_00.bflyt"  # one row per Pokémon
EXP_BACKDROP = "P_bg_01"
EXP_BACKDROP_SHADE = bytes([244, 244, 244, 0])
# {material: its colour in the game}
EXP_WINDOW_PARTS = {"P_bg_00": WHITE,  # the stats shown on a level up
                    EXP_BACKDROP: WHITE,
                    **{f"P_bar_0{i}": WHITE for i in range(6)}}  # lines between rows
EXP_ROW_PARTS = {"P_button_base_00": bytes([224, 224, 224, 255]),
                 "P_bag_pokelist_obon": bytes([178, 178, 178, 255])}  # behind the icon
# "Level Up!" is bright red, which is hard to read on the darker rows.
LEVEL_UP_TEXT = "P_grptxt_lvup_00"
LEVEL_UP_RED = bytes([253, 10, 47, 255])
DEEP_RED = bytes([150, 0, 20, 255])

# The small box for picking an answer, such as "Forget an old move".
CHOICE_ARCHIVE = "bin/appli/context/bin/context_00.arc"
CHOICE_LAYOUT = "blyt/context_00.bflyt"
CHOICE_PARTS = {"W_window_00LT": WHITE, "W_window_00C ": WHITE}  # border, middle

# The screen for swapping an old move for a new one.
MOVE_SWAP_PREFIX = "bin/appli/status/bin/status_poke_wazaomoidashi_00"  # one per language
MOVE_SWAP_LAYOUT = "blyt/status_poke_wazaomoidashi_00.bflyt"
MOVE_SWAP_LABEL = bytes([220, 220, 220, 255])
MOVE_SWAP_PARTS = {
    "P_00": WHITE, "P_02": WHITE, "P_06": WHITE,  # category, power, accuracy
    "P_01": MOVE_SWAP_LABEL, "P_03": MOVE_SWAP_LABEL, "P_07": MOVE_SWAP_LABEL,  # their labels
    "P_04": WHITE,                                # what the move does
    "P_bg_pokeinfo_00": WHITE, "P_hp_hbase_00": MOVE_SWAP_LABEL,  # stats, their labels
    "P_05": WHITE}                                # behind the Pokémon's current moves
MOVE_BUTTON = "common_button_skill"
MOVE_BUTTON_BASE = "P_button_base_00"
CLEAR_WHITE = bytes([255, 255, 255, 0])

# A Pokémon's page in the Pokédex. It also appears when you catch a new species.
DEX_PAGE_PREFIX = "bin/appli/pokedex/bin/pokedex_details"
DEX_PAGE_LAYOUT = "blyt/pokedex_details.bflyt"
DEX_PAGE_LABEL = bytes([220, 220, 220, 255])
DEX_PAGE_PARTS = {
    "W_base_poke_name_00": DEX_PAGE_LABEL,  # category, such as "Tiny Bird Pokémon"
    "W_base_name_form_00": WHITE,           # form name
    "W_base_type_00": WHITE, "P_base_type_01": DEX_PAGE_LABEL,  # type and size, their labels
    "W_base_name_form_01": WHITE}           # description


# --- The changes -------------------------------------------------------------

def swap_circle_colour(archive, animation):
    """Swap black and white in an animation's colour keys for the icon circle.

    Values are edited in place, so file sizes and offsets never change.
    """
    changed = 0
    # FLVC = corner colours of a pane.
    for curve, channel in animation_curves(archive, animation, CIRCLE_PANE, b"FLVC"):
        # Channels 0-15 are red, green, blue, alpha for each corner; 16 is the
        # whole pane's alpha. Leave every alpha alone.
        if channel < 16 and channel % 4 != 3:
            invert_keys(archive, curve)
            changed += 1
    return changed


def blacken_labels(archive):
    """Set the icon labels' text colour from white to black."""
    for kind, section in sections(archive, find_in_archive(archive, BUTTON_LAYOUT)):
        if kind == b"txt1" and text_at(archive, section + 12) == LABEL_PANE:
            colours = section + 104  # top colour, then bottom colour (a gradient)
            if archive[colours:colours + 8] != WHITE * 2:
                raise ValueError("The label isn't white: is this game version 1.3.2?")
            archive[colours:colours + 8] = BLACK * 2
            return
    raise ValueError(f"{LABEL_PANE} not found")


def blacken_background(archive):
    """Turn every picture in the shared background black, keeping its opacity.

    There are four: the plain backdrop and three soft glows (white, pink, blue).
    A picture is multiplied by its corner colours, so black corners make it black.
    """
    for kind, section in sections(archive, find_in_archive(archive, BACKGROUND_LAYOUT)):
        if kind != b"pic1":
            continue
        for corner in range(4):
            colour = section + 84 + 4 * corner
            archive[colour:colour + 3] = bytes(3)


def whiten_bag_title(archive):
    change_tint(archive, BAG_LAYOUT, BAG_TITLE_MATERIAL, BLACK, WHITE)


def blacken_battle_fades(archive):
    """Make the screen go black instead of white as a battle starts."""
    for animation in WILD_FADE_ANIMATIONS:
        darken_wild_fade(archive, animation)
    # Trainer battles just fade in a plain white sheet, so tint the sheet black.
    change_tint(archive, FADE_LAYOUT, TRAINER_FADE_SHEET, WHITE, BLACK)


def darken_wild_fade(archive, animation):
    """Make the wild battle fade darken its snapshot of the screen.

    A material draws black as its "black colour" and white as its "white colour".
    The game raises the black colour to white, which washes the picture out. This
    lowers the white colour to black instead, at the same speed: the same curves
    are pointed at the other colour, and their values inverted.
    """
    changed = 0
    # FLMC = material colours. Channels 0-3 are the black colour's red, green,
    # blue and alpha; 4-7 are the white colour's.
    for curve, channel in animation_curves(archive, animation, WILD_FADE_SNAPSHOT, b"FLMC"):
        if channel < 3:
            archive[curve + 1] = channel + 4
            invert_keys(archive, curve)
            changed += 1
    if changed != 3:
        raise ValueError(f"Unexpected colours in {animation}")


def grey_dialogue_boxes(archive, path):
    """Tint the white dialogue boxes grey. The text on them stays black."""
    layout, materials = DIALOGUE_BOXES[path]
    for material in materials:
        change_tint(archive, layout, material, WHITE, DIALOGUE_GREY)


def shade(colour):
    """Darken a colour by as much as the dialogue grey darkens white."""
    grey = DIALOGUE_GREY[0]
    return bytes(round(channel * grey / 255) for channel in colour[:3]) + colour[3:]


def grey_parts(archive, layout, parts):
    """Darken the given materials. parts is {material: its colour in the game}."""
    for material, colour in parts.items():
        change_tint(archive, layout, material, colour, shade(colour))


def grey_choice_box(archive):
    grey_parts(archive, CHOICE_LAYOUT, CHOICE_PARTS)


def grey_dex_page(archive):
    grey_parts(archive, DEX_PAGE_LAYOUT, DEX_PAGE_PARTS)


def grey_move_swap_screen(archive):
    """Darken the move-swap screen, keeping the colours of move types."""
    grey_parts(archive, MOVE_SWAP_LAYOUT, MOVE_SWAP_PARTS)
    # A move button is a two-tone picture, so both of its colours need changing.
    layout = f"blyt/{MOVE_BUTTON}.bflyt"
    change_tint(archive, layout, MOVE_BUTTON_BASE, WHITE, shade(WHITE))
    change_black_colour(archive, layout, MOVE_BUTTON_BASE, CLEAR_WHITE, shade(CLEAR_WHITE))
    # Moving off a button fades it from black back to white. Now it stops at grey.
    # The selected button is pure black, which shading leaves alone.
    recolour_animations(archive, MOVE_BUTTON, MOVE_BUTTON_BASE, MATERIAL_COLOURS,
                        lambda *colour: tuple(shade(bytes(colour))))


def grey_exp_screen(archive):
    """Darken the EXP screen to match the dialogue boxes.

    Every part is darkened by the same proportion, so the rows still stand out
    from the backdrop. The text stays black.
    """
    grey_parts(archive, EXP_WINDOW_LAYOUT, EXP_WINDOW_PARTS)
    grey_parts(archive, EXP_ROW_LAYOUT, EXP_ROW_PARTS)
    # The backdrop's picture also has black in it, which the game draws off-white.
    change_black_colour(archive, EXP_WINDOW_LAYOUT, EXP_BACKDROP,
                        EXP_BACKDROP_SHADE, shade(EXP_BACKDROP_SHADE))
    change_tint(archive, EXP_ROW_LAYOUT, LEVEL_UP_TEXT, LEVEL_UP_RED, DEEP_RED)


def hide_ycomm_button(archive):
    """Make the Y-Comm button's pictures fully transparent.

    These pictures take their opacity from the pixel data itself, so all zeros
    means invisible. The button still works; it just isn't drawn.
    """
    textures = find_textures(archive)
    for name in YCOMM_PICTURES:
        pixels = textures[name]
        archive[pixels] = bytes(pixels.stop - pixels.start)


def hide_ycomm(archive):
    """Hide the Y-Comm button and the stamps that pop up above it.

    The stamps can't be blanked like the button: the game loads their pictures from
    separate files, which the Y-Comm menu uses too. So their layout is shrunk instead.
    """
    hide_ycomm_button(archive)
    shrink_to_nothing(archive, STAMP_LAYOUT, STAMP_GROUP)


def recolour_menu(archive):
    if not sum(swap_circle_colour(archive, name) for name in CIRCLE_ANIMATIONS):
        raise ValueError("No circle colours found")
    blacken_labels(archive)


def change_for(path):
    """The function that changes this file of the game, or None if it stays as it is."""
    if path == BACKGROUND_ARCHIVE:
        return blacken_background
    if path == YCOMM_ARCHIVE:
        return hide_ycomm
    if path == FADE_ARCHIVE:
        return blacken_battle_fades
    if path == CHOICE_ARCHIVE:
        return grey_choice_box
    if path in DIALOGUE_BOXES:
        return partial(grey_dialogue_boxes, path=path)
    if path.endswith(".arc"):
        for prefix, change in ONE_PER_LANGUAGE.items():
            if path.startswith(prefix):
                return change
    return battle_ui.change_for(path)


ONE_PER_LANGUAGE = {
    MENU_FOLDER + MENU_PREFIX: recolour_menu,
    BAG_PREFIX: whiten_bag_title,
    EXP_PREFIX: grey_exp_screen,
    MOVE_SWAP_PREFIX: grey_move_swap_screen,
    DEX_PAGE_PREFIX: grey_dex_page,
}


def build(image_path):
    """The mod's files, {path in the game: content}."""
    files = {}
    with open(image_path, "rb") as image:
        for path, (offset, size) in list_game_files(image).items():
            change = change_for(path)
            if change:
                image.seek(offset)
                files[path] = bytearray(image.read(size))
                change(files[path])
    return files
