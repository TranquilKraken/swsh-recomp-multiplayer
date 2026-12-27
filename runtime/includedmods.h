// The mods that come with the port: an outfit of the player's choice in Gym challenges, and black menus in two versions.
// All are off until the player turns them on (the start screen's Mods page, runtime/ui/launcher_lg.mm).
//
// A mod is made of changed game files, which a release can't have in it. So a release has a small program that makes
// them from the player's own game (tools/swsh/included_mods, frozen as modbuilder/), and it runs when the game is about
// to start with one of them on: once, then again only after an update of the port or of the game files.
//
// runtime/includedmods.c. runtime/mods.c puts their files in front of the game's, after the player's own mods.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { INCLUDED_GYM_OUTFITS, INCLUDED_BLACK_MENUS, INCLUDED_BLACK_MENUS_SWAPPED_XY, INCLUDED_MODS };

// The folder of the game files (main.c, before anything else here)
void included_mods_game(const char *root);

// The player's choice, kept in g_settings.included. Turning on one version of the black menus turns the other one off.
bool included_mod_on(int mod);
void included_mod_switch(int mod, bool on);

// Why a mod can't be used at the moment, whatever the player chose
typedef enum {
    INCLUDED_USABLE,
    INCLUDED_NEEDS_SWORD_132,  // the port's part of it knows that version only
    INCLUDED_HAS_RIVAL,        // one of the player's own mods changes the same screens (included_mod_rival: its name)
} IncludedState;
IncludedState included_mod_state(int mod);
const char *included_mod_rival(int mod);

// Makes the mods that are on and usable, where that hasn't been done yet. false: one couldn't be made.
bool included_mods_make(void);

// The same on a background thread, for the start screen
typedef enum { INCLUDED_NOT_STARTED, INCLUDED_MAKING, INCLUDED_MADE, INCLUDED_FAILED } IncludedMaking;
void included_mods_make_start(void);
IncludedMaking included_mods_making(void);
int included_mods_failed(void);  // after INCLUDED_FAILED: which one

// The mod's name in the log and its romfs/ folder, if the game is to use it: it is on, usable and made. Else false.
bool included_mod_in_use(int mod, const char **name, char *romfs, size_t cap);

#ifdef __cplusplus
}
#endif
