"""Gives battles a dark interface: black panels, white text.

It follows the pause menu's rule: black normally, white when selected. HP bars,
status and gender icons, Dynamax pink and the colours of move types all stay.

Most parts have their colour in two places, and both have to change: the layout
(how it starts) and the animations (which set it again whenever it appears).
"""
from .game_files import (BLACK, CORNER_COLOURS, MATERIAL_COLOURS, WHITE, change_black_colour,
                        change_corners, change_tint, recolour_animations)

FOLDER = "bin/appli/battle/bin/"

# Normal is the only type with a white move button. Its icon has to become lighter
# than the button, as it is for every other type.
NORMAL_BUTTON = bytes([205, 209, 214, 255])
NORMAL_ICON = bytes([240, 244, 248, 255])
OLD_NORMAL_ICON = bytes([208, 217, 225, 255])

HP_BAR_EMPTY = bytes([112, 112, 112, 255])  # the old dark grey vanishes on black
OLD_HP_BAR_EMPTY = bytes([51, 51, 51, 255])
DARK_GREY_TEXT = bytes([35, 35, 35, 255])
HEADER_GREY = bytes([51, 51, 51, 255])

# Colours the game uses on the Info screen.
INFO_GREY = bytes([102, 102, 102, 255])  # small text, L and R icons
INFO_DIVIDER = bytes([0, 0, 0, 150])
INFO_BUTTON_EDGE = bytes([238, 238, 238, 0])

CLEAR_WHITE = bytes([255, 255, 255, 0])
CLEAR_BLACK = bytes([0, 0, 0, 0])


# --- Colour rules, for recolour_animations --------------------------------------

def invert(red, green, blue):
    return 255 - red, 255 - green, 255 - blue


def white_to_black(red, green, blue):
    """Change only pure white, so that Dynamax pink and the like survive."""
    return (0, 0, 0) if (red, green, blue) == (255, 255, 255) else (red, green, blue)


def black_to_white(red, green, blue):
    return (255, 255, 255) if (red, green, blue) == (0, 0, 0) else (red, green, blue)


def any_to_white(red, green, blue):
    return 255, 255, 255


def replace(old, new):
    """Make a rule that changes one exact colour."""
    return lambda *colour: tuple(new[:3]) if colour == tuple(old[:3]) else colour


# --- Fight, Pokémon, Bag, Run ----------------------------------------------------

def darken_command_buttons(archive):
    layout = "blyt/battle_button_command_00.bflyt"
    change_tint(archive, layout, "P_button_base_00", WHITE, BLACK)  # not selected
    change_tint(archive, layout, "P_command_03", BLACK, WHITE)      # its label
    change_tint(archive, layout, "P_select_02", BLACK, WHITE)       # selected
    change_tint(archive, layout, "P_command_00", WHITE, BLACK)      # its label
    recolour_command_select(archive)
    invert_plain_button(archive)


def recolour_command_select(archive):
    # The same animation also sets the icon's own colour, as the material's black
    # colour. Raid cheering uses white there, and no icon is black, so changing
    # only black leaves every icon alone.
    recolour_animations(archive, "battle_button_command_00", "P_select_02",
                        MATERIAL_COLOURS, black_to_white)


def invert_plain_button(archive):
    """Invert the plain button, used for "Catch" and in the ball picker."""
    name = "battle_button_std06_00"
    layout = f"blyt/{name}.bflyt"
    change_black_colour(archive, layout, "P_button_base_00", CLEAR_WHITE, CLEAR_BLACK)
    change_tint(archive, layout, "P_button_base_00", WHITE, BLACK)
    change_corners(archive, layout, "T_pokeName_00", BLACK, WHITE)
    recolour_animations(archive, name, "P_button_base_00", MATERIAL_COLOURS, invert)
    recolour_animations(archive, name, "T_pokeName_00", CORNER_COLOURS, invert)


# --- The small X and Y buttons ---------------------------------------------------

def darken_shortcut_buttons(archive):
    for name in ("battle_button_ball_00", "battle_button_info_00"):
        layout = f"blyt/{name}.bflyt"
        change_black_colour(archive, layout, "P_bg_00", CLEAR_WHITE, CLEAR_BLACK)
        change_tint(archive, layout, "P_bg_00", BLACK, WHITE)
    # The Y button blinks from its normal colour to light blue.
    recolour_animations(archive, "battle_button_info_00", "P_bg_00",
                        MATERIAL_COLOURS, black_to_white)
    # Its label was black, and white while pressed. Now it is always white.
    change_tint(archive, "blyt/battle_button_info_00.bflyt", "P_grptxt_battle_info00", BLACK, WHITE)
    recolour_animations(archive, "battle_button_info_00", "P_grptxt_battle_info00",
                        MATERIAL_COLOURS, any_to_white)


# --- Moves -------------------------------------------------------------------------

def darken_normal_moves(archive):
    """Darken Normal-type move buttons a little. All other types are unchanged."""
    name = "battle_button_skill_00"
    layout = f"blyt/{name}.bflyt"
    change_tint(archive, layout, "P_button_base_00", WHITE, NORMAL_BUTTON)
    change_tint(archive, layout, "P_iconType_00", OLD_NORMAL_ICON, NORMAL_ICON)
    recolour_animations(archive, name, "P_button_base_00", MATERIAL_COLOURS,
                        replace(WHITE, NORMAL_BUTTON))
    recolour_animations(archive, name, "P_iconType_00", MATERIAL_COLOURS,
                        replace(OLD_NORMAL_ICON, NORMAL_ICON))


# --- HP panels -----------------------------------------------------------------------

def darken_hp_panels(archive):
    text = ("T_pokeName_00", "T_lv_00", "T_lvNum_00")
    darken_panel(archive, "battle_info_enemy_00", text)
    darken_panel(archive, "battle_info_player_00", text + ("T_HPNum_00",))
    darken_panel(archive, "battle_info_player_raid_00", text + ("T_HPNum_00",))
    darken_ally_panel(archive)
    lighten_empty_bars(archive)


def lighten_empty_bars(archive):
    """Keep the empty part of the HP and EXP bars visible on a black panel."""
    for gauge in ("battle_gauge_hp_00", "battle_gauge_exp_00"):
        change_tint(archive, f"blyt/{gauge}.bflyt", "P_bg_00", OLD_HP_BAR_EMPTY, HP_BAR_EMPTY)


def darken_panel(archive, name, text_panes):
    layout = f"blyt/{name}.bflyt"
    for pane in ("W_bg_00", "W_bg_01", "P_line_00"):
        change_corners(archive, layout, pane, WHITE, BLACK)
        recolour_animations(archive, name, pane, CORNER_COLOURS, white_to_black)
    # A stripe that crosses the panel: pink when Dynamaxing, white when it ends.
    recolour_animations(archive, name, "P_BG_slash_01", CORNER_COLOURS, white_to_black)
    for pane in text_panes:
        change_corners(archive, layout, pane, BLACK, WHITE)
        recolour_animations(archive, name, pane, CORNER_COLOURS, any_to_white)


def darken_ally_panel(archive):
    """The small panels of the other players in a Max Raid Battle."""
    name = "battle_info_friends_00"
    for pane in ("P_bg_00", "P_BG_slash_01"):
        change_corners(archive, f"blyt/{name}.bflyt", pane, WHITE, BLACK)
        recolour_animations(archive, name, pane, CORNER_COLOURS, white_to_black)


# --- Pop-ups and pickers -----------------------------------------------------------------

def darken_ability_popup(archive):
    layout = "blyt/battle_tokusei_00.bflyt"
    for panel, text in (("P_base_00", "T_info_00"), ("P_base_04", "T_info_01")):
        change_tint(archive, layout, panel, WHITE, BLACK)
        change_corners(archive, layout, text, DARK_GREY_TEXT, WHITE)


def darken_ball_picker(archive):
    layout = "blyt/battle_ballselect_00.bflyt"
    change_tint(archive, layout, "P_base_00", WHITE, BLACK)
    # The title bar was already black. Grey keeps it apart from the black panel.
    change_tint(archive, layout, "P_base_01", BLACK, HEADER_GREY)
    change_corners(archive, layout, "T_item_info_00", BLACK, WHITE)
    invert_plain_button(archive)


def darken_target_picker(archive):
    """Choosing which Pokémon to hit in a Double Battle."""
    name = "battle_button_target_00"
    layout = f"blyt/{name}.bflyt"
    change_tint(archive, layout, "W_bg_00LT", WHITE, BLACK)
    change_corners(archive, layout, "T_poke_00", BLACK, WHITE)
    recolour_animations(archive, name, "W_bg_00LT", MATERIAL_COLOURS, invert)
    recolour_animations(archive, name, "T_poke_00", CORNER_COLOURS, invert)


# --- The Info screen ------------------------------------------------------------------------

def darken_info_screen(archive):
    """The screen listing a Pokémon's stat changes, ability and active effects.

    It has no backdrop of its own: it shows the shared one, which black_menus.py
    turns black.
    """
    layout = "blyt/battle_info_00.bflyt"
    # A plain sheet that covers the screen as it opens, then fades away.
    change_tint(archive, layout, "P_00", WHITE, BLACK)
    # Attack, Defense and so on are written straight onto the background.
    for i in range(7):
        change_corners(archive, layout, f"T_para_0{i}", BLACK, WHITE)
    darken_info_header(archive)
    darken_info_button(archive, "battle_button_tokusei_00", ("T_tokusei_00", "T_joutai_00"))
    darken_info_button(archive, "battle_button_fb_00", ("T_joutai_00", "T_num_00"))


def darken_info_header(archive):
    """The panel along the top, with the Pokémon's name, level and HP."""
    name = "battle_info_00"
    layout = f"blyt/{name}.bflyt"
    for pane in ("P_bg_00", "P_bg_06"):
        change_corners(archive, layout, pane, WHITE, BLACK)
        # Its animation holds two colours: white, and pink for Dynamax.
        recolour_animations(archive, name, pane, CORNER_COLOURS, white_to_black)
    for pane, old in (("T_name_00", DARK_GREY_TEXT), ("T_lv_00", INFO_GREY),
                      ("T_lvNum_00", INFO_GREY), ("T_HPNum_00", INFO_GREY)):
        change_corners(archive, layout, pane, old, WHITE)
        recolour_animations(archive, name, pane, CORNER_COLOURS, any_to_white)
    # These were dark, so they would fade into the black panel.
    change_tint(archive, layout, "P_line_00", INFO_DIVIDER, WHITE[:3] + INFO_DIVIDER[3:])
    for icon in ("P_cursor_L_00", "P_cursor_R_00"):
        change_tint(archive, layout, icon, INFO_GREY, WHITE)
    lighten_empty_bars(archive)


def darken_info_button(archive, name, text_panes):
    """Invert the buttons for the ability, held item and active effects."""
    layout = f"blyt/{name}.bflyt"
    change_tint(archive, layout, "P_button_base_00", WHITE, BLACK)
    change_black_colour(archive, layout, "P_button_base_00", INFO_BUTTON_EDGE,
                        bytes(invert(*INFO_BUTTON_EDGE[:3])) + INFO_BUTTON_EDGE[3:])
    recolour_animations(archive, name, "P_button_base_00", MATERIAL_COLOURS, invert)
    # The selected colour wipes away as you move off a button. Only the wipe's
    # opacity is animated, so its colour is changed here.
    change_tint(archive, layout, "P_button_color_00", CLEAR_BLACK, CLEAR_WHITE)
    change_black_colour(archive, layout, "P_button_color_00", CLEAR_BLACK, CLEAR_WHITE)
    for pane in text_panes:
        change_corners(archive, layout, pane, BLACK, WHITE)
        recolour_animations(archive, name, pane, CORNER_COLOURS, invert)


# Some of these have one archive per language: _eng, _fre, ...
CHANGES = {
    "battle_commandSelect_00": darken_command_buttons,
    "battle_commandSelect_01": darken_shortcut_buttons,
    "battle_skillSelect_00": darken_normal_moves,
    "battle_top_00": darken_hp_panels,
    "battle_tokusei_00": darken_ability_popup,
    "battle_ballselect_00": darken_ball_picker,
    "battle_target_select_00": darken_target_picker,
    "battle_info_00": darken_info_screen,
}


def change_for(path):
    """Return the function that darkens this file, or None if it isn't one of ours."""
    if path.endswith(".arc"):
        for name, change in CHANGES.items():
            if path.startswith(FOLDER + name):
                return change
    return None
