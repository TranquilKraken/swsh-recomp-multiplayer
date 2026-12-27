// The outfit the player wears in gym challenges, instead of the white uniform. Sword 1.3.2 only: the addresses are its.
//
// The game never changes the player's own clothes for a gym. Its scripts only mark the player as "in uniform", and each
// time a model of the player is built (field, battle, cutscene) the game copies the player's clothes to the model and,
// if the mark is set, calls WEAR_UNIFORM to put the white uniform over that copy. This file replaces that one call, so
// the outfit lasts exactly as long as the uniform would have, and the save is not touched.
//
// WEAR_UNIFORM is also called for the other trainers of a battle who are in uniform. Those keep the white one: only a
// model that has the player's own looks gets the outfit.
//
// After WEAR_UNIFORM the game runs CHECK_CLOTHES, and a model that fails it gets the starting clothes instead: all of them,
// not only the item at fault. An outfit that was fine when it was chosen can fail later (some hairstyles can't be worn
// with a hat, and the player can get a new haircut), so the hook asks CHECK_CLOTHES itself first and gives way.
//
// The outfit is chosen at the changing room door of a Gym (the Gym outfits mod: runtime/includedmods.h), on the game's own
// clothing screen. That screen only knows the player's own clothes, so they are swapped for as long as it is open: see
// "The door" below. The choice is kept in gym-outfit.txt, in the save's folder. Without that file nobody has chosen
// anything, and the uniform is the white one.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../hle.h"
#include "../includedmods.h"

void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);
void fs_save_path(char *out, size_t cap, const char *sub);  // runtime/services/fs.c

#define WEAR_UNIFORM 0x7000bc17e0ull   // (x0 = a model's Clothes): writes the white uniform over them
#define CHECK_CLOTHES 0x7000b963b0ull  // (x0 = Clothes) -> bit 0 of x0: they can be worn together
#define COMMAND_NOP 0x7001475810ull    // a script command that does nothing. (x1 = the size of its arguments, then those)
#define READ_FLAG 0x7001410f00ull      // (x1 = the hash of one of the story's flags) -> bit 0 of x0: it is set
#define HAS_LEAGUE_CARD 0x627252f20dde1e67ull
#define GAME_DATA 0x70026364f0ull      // -> the game's shared objects
#define GAME_DATA_PLAYER 0x1e8         // -> the player's status, in there
#define PLAYER_CLOTHES 0x60            // the player's own Clothes, in the status
#define PLAYER_TRAINER 0x100           // the trainer number, in the status

// What can be worn, in the order the game keeps it
enum { GLASSES, HAT, JACKET, TOP, BAG, GLOVES, BOTTOM, SOCKS, SHOES, N_WORN };

#define NOTHING 0xae652fb65c121b9bull  // an empty slot. (Bare hands and bare feet are items of their own.)

// How a person looks. Each part is the id of an item in the game's clothing tables; an item exists for one body only.
typedef struct {
    uint8_t body;
    uint8_t shirt_number[3];  // (digits, as text)
    uint8_t unknown_04[4];
    uint64_t skin, hair, brows, lashes, contacts, lips;
    uint64_t worn[N_WORN];
    uint64_t unknown_80[2];
} Clothes;
_Static_assert(sizeof(Clothes) == 0x90, "the game copies 0x90 bytes");

typedef struct { uint64_t worn[N_WORN]; } Outfit;

static bool g_active;  // this boot is Sword 1.3.2 (the hooks stay registered when the player switches games)

typedef struct {
    Clothes *clothes;
    uint32_t trainer;
} Player;

static bool get_player(Player *player) {
    uint64_t data = *(const uint64_t *)(uintptr_t)GAME_DATA;
    uint64_t status = data ? *(const uint64_t *)(uintptr_t)(data + GAME_DATA_PLAYER) : 0;
    if (!status) return false;
    player->clothes = (Clothes *)(uintptr_t)(status + PLAYER_CLOTHES);
    player->trainer = *(const uint32_t *)(uintptr_t)(status + PLAYER_TRAINER);
    return player->clothes->body <= 1;
}

// ---- The file: a line for each thing, "hat = 727c339a2c7e74fa". It names whose outfit it is, so a new game started in the
// same folder doesn't get the clothes of the last one.

#define OUTFIT_FILE "gym-outfit.txt"

static const char *const k_slot_names[N_WORN] = {
    [GLASSES] = "glasses", [HAT] = "hat", [JACKET] = "jacket", [TOP] = "top", [BAG] = "bag",
    [GLOVES] = "gloves", [BOTTOM] = "bottom", [SOCKS] = "socks", [SHOES] = "shoes",
};

static bool read_outfit(const Player *player, Outfit *outfit) {
    char path[1200], line[128], name[16];
    fs_save_path(path, sizeof path, OUTFIT_FILE);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    unsigned found = 0;
    bool trainer = false, body = false;
    while (fgets(line, sizeof line, f)) {
        unsigned long long value;
        if (sscanf(line, " %15[a-z] = %llx", name, &value) != 2) continue;
        if (!strcmp(name, "trainer")) trainer = value == player->trainer;
        else if (!strcmp(name, "body")) body = value == player->clothes->body;
        for (int i = 0; i < N_WORN; i++)
            if (!strcmp(name, k_slot_names[i])) outfit->worn[i] = value, found |= 1u << i;
    }
    fclose(f);
    return trainer && body && found == (1u << N_WORN) - 1;
}

// Written to a second file first: if that fails halfway, the last choice is still there
static bool write_outfit(const Player *player, const Outfit *outfit) {
    char path[1200], unfinished[1210];
    fs_save_path(path, sizeof path, OUTFIT_FILE);
    snprintf(unfinished, sizeof unfinished, "%s.tmp", path);
    FILE *f = fopen(unfinished, "w");
    if (!f) return false;
    fprintf(f, "# The outfit for Gym challenges, chosen at the changing room door. Delete this file for the white uniform.\n");
    fprintf(f, "trainer = %x\nbody = %x\n", player->trainer, player->clothes->body);
    for (int i = 0; i < N_WORN; i++) fprintf(f, "%s = %016llx\n", k_slot_names[i], (unsigned long long)outfit->worn[i]);
    bool written = !ferror(f);
    if (fclose(f) || !written) { remove(unfinished); return false; }
    remove(path);  // (Windows doesn't rename over a file)
    return !rename(unfinished, path);
}

static void forget_outfit(void) {
    char path[1200];
    fs_save_path(path, sizeof path, OUTFIT_FILE);
    remove(path);
}

// ---- The uniform

// The bag doesn't count: battles take it off the player's model before they dress it
static bool is_player(const Clothes *model, const Clothes *player) {
    if (model->body != player->body || model->skin != player->skin || model->hair != player->hair ||
        model->brows != player->brows || model->lashes != player->lashes || model->contacts != player->contacts ||
        model->lips != player->lips) return false;
    for (int i = 0; i < N_WORN; i++)
        if (i != BAG && model->worn[i] != player->worn[i]) return false;
    return true;
}

// Runs the game's own check on a copy of the registers: the caller of the hook must not see them change
static bool can_be_worn(const Cpu *c, const Clothes *clothes) {
    Cpu call = *c;
    call.x[0] = (uint64_t)(uintptr_t)clothes;
    rt_call_original(&call, CHECK_CLOTHES);
    return call.x[0] & 1;
}

// The outfit on the player's model: never with a bag, as with the white uniform, and without the hat if their hair doesn't
// allow one. False, with nothing changed: it can't be worn at all.
static bool dress(const Cpu *c, Clothes *model, const Outfit *outfit) {
    Clothes dressed = *model;
    memcpy(dressed.worn, outfit->worn, sizeof dressed.worn);
    dressed.worn[BAG] = NOTHING;
    if (!can_be_worn(c, &dressed)) {
        dressed.worn[HAT] = NOTHING;
        if (!can_be_worn(c, &dressed)) return false;
    }
    *model = dressed;
    return true;
}

static bool g_screen_open;  // the clothing screen, from the door: see below

static int wear_uniform_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (g_screen_open) return 1;  // the door can be used in uniform (in Wyndon), and the screen has to show what is tried on
    Clothes *model = (Clothes *)(uintptr_t)c->x[0];
    Player player;
    Outfit outfit;
    return g_active && get_player(&player) && is_player(model, player.clothes) &&
           read_outfit(&player, &outfit) && dress(c, model, &outfit);  // (0: the game puts the white uniform on)
}

// ---- The door
// The mod's script (door_script.py) opens the clothing screen, and says so before and after with COMMAND_NOP: a command
// that ignores what it is given, and that nothing else in the game uses. The numbers are the same as in the script.

#define DOOR 0x7a5ddad718ca4fadull  // (the hash of GYM_CHANGING_ROOM_DOOR: the first argument, so that nothing else is taken for it)
enum { BEFORE_SCREEN = 1, AFTER_SCREEN, WHITE_UNIFORM };
#define READY 2                     // the answer to BEFORE_SCREEN. (The command itself always answers 1.)

static Outfit g_own_clothes, g_shown;  // while the screen is open: what the player really wears, what the screen began with

// The screen shows what the player wears in Gym challenges now
static void before_screen(const Cpu *c, const Player *player) {
    Clothes gym = *player->clothes;
    Outfit outfit;
    if (!read_outfit(player, &outfit) || !dress(c, &gym, &outfit)) {
        Cpu call = *c;
        call.x[0] = (uint64_t)(uintptr_t)&gym;
        rt_call_original(&call, WEAR_UNIFORM);
    }
    memcpy(g_own_clothes.worn, player->clothes->worn, sizeof g_own_clothes.worn);
    gym.worn[BAG] = NOTHING;
    memcpy(g_shown.worn, gym.worn, sizeof g_shown.worn);
    memcpy(player->clothes->worn, gym.worn, sizeof gym.worn);
    g_screen_open = true;
}

// The player has their own clothes back, whatever happened on the screen. Leaving it without a change saves nothing.
static void after_screen(const Player *player) {
    Outfit chosen;
    memcpy(chosen.worn, player->clothes->worn, sizeof chosen.worn);
    memcpy(player->clothes->worn, g_own_clothes.worn, sizeof g_own_clothes.worn);
    g_screen_open = false;
    chosen.worn[BAG] = NOTHING;  // (the screen offers bags too, but this outfit has none)
    if (memcmp(&chosen, &g_shown, sizeof chosen) && !write_outfit(player, &chosen))
        LOG("[gymoutfit] could not write %s\n", OUTFIT_FILE);
}

static int door_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    const uint64_t *arguments = (const uint64_t *)(uintptr_t)c->x[1];
    Player player;
    if (!g_active || arguments[0] != 2 * sizeof *arguments || arguments[1] != DOOR || !get_player(&player)) return 0;
    switch (arguments[2]) {
    case BEFORE_SCREEN:
        before_screen(c, &player);
        c->x[0] = READY;
        return 1;
    case AFTER_SCREEN:
        if (g_screen_open) after_screen(&player);
        return 0;
    case WHITE_UNIFORM:
        forget_outfit();
        return 0;
    default: return 0;
    }
}

// After a change the screen offers to put the new look on the League Card, if the player has one. Not for this outfit.
static int flag_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_screen_open || c->x[1] != HAS_LEAGUE_CARD) return 0;
    c->x[0] = false;
    return 1;
}

// runtime/hle/swsh60.c, before each boot
void gymoutfit_configure(bool sword132) {
    static bool hooked;
    // (without the mod there is no door to change the outfit at, so a saved one waits until the mod is on again)
    g_active = sword132 && included_mod_in_use(INCLUDED_GYM_OUTFITS, NULL, NULL, 0);
    g_screen_open = false;
    if (!g_active || hooked) return;
    hooked = true;
    rt_register_fnhook_abs(WEAR_UNIFORM, wear_uniform_hook);
    rt_register_fnhook_abs(COMMAND_NOP, door_hook);
    rt_register_fnhook_abs(READ_FLAG, flag_hook);
}
