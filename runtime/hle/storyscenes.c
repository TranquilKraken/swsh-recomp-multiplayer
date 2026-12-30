// Story scenes at 60 fps (Sword and Shield 1.3.2; the addresses are Sword's). They are made for 30 updates per second, and
// their lengths are counts of updates: at 60 they ran out in half the time. The hooks below give each count its real length. All movement stays at 60 fps.
//
// There are two kinds of scenes:
//  - scripts: the field's events. A script starts a walk, a camera move or a fade, each with a length, and pauses;
//  - demos: scenes made as one timeline (the opening with Rose and Leon). All their parts read one clock.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"

uint64_t renderer_game_frame(void);
void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);
uint64_t swsh132_addr(uint64_t sword132);  // runtime/hle/swsh60.c: that address in the running build (Sword or Shield 1.3.2)
bool swsh60_enabled(void);  // runtime/hle/swsh60.c: the game runs at 60 fps

// Hooks stay when another game is started, so each one checks this first: this boot is version 1.3.2 at 60 fps.
static bool g_active;

static int32_t *int_at(uint64_t object, uint32_t offset) { return (int32_t *)(uintptr_t)(object + offset); }
static float *float_at(uint64_t object, uint32_t offset) { return (float *)(uintptr_t)(object + offset); }

// ---- demos
// advance(x0 = the demo): its clock is in 1/60 s and moves on by 2 per update, or not at all while a message waits.
#define DEMO_ADVANCE 0x7000c679f0ull
#define DEMO_CLOCK 0x7a4
static int demo_advance_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    int32_t *clock = int_at(c->x[0], DEMO_CLOCK), before = *clock;
    rt_call_original(c, addr);
    if (*clock == before + 2) *clock = before + 1;
    return 1;
}

// ---- scripts
// The scripts' Wait(n) (x0 = the script): it goes on after `sleep` + 1 more updates.
#define SCRIPT_WAIT 0x700066cfc0ull
#define SCRIPT_MACHINE 0x84  // in the script: what runs it
#define MACHINE_SLEEP 0x278
static int script_wait_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    uint64_t machine = *(uint64_t *)(uintptr_t)(c->x[0] + SCRIPT_MACHINE);
    rt_call_original(c, addr);
    int32_t *sleep = int_at(machine, MACHINE_SLEEP);
    *sleep = 2 * *sleep + 1;
    return 1;
}

// camera_move(x0 = the camera, x1 = the move): its rate is the share of the way per update, 1 / length. 1 is a cut.
#define CAMERA_MOVE 0x7000cfdde0ull
#define MOVE_RATE 0x3c
static int camera_move_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    float *rate = float_at(c->x[1], MOVE_RATE);
    if (*rate < 1.0f) *rate *= 0.5f;
    return 0;
}

// camera_return(s0 = length): the way back to the camera the game normally uses. 0 is a cut.
#define CAMERA_RETURN 0x7000cfdf50ull
static int camera_return_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    *(float *)&c->v[0] *= 2;
    return 0;
}

// The camera shakes, up and down (x1 = the shake: the updates each swing takes, and the whole shake) or like a camera held
// by hand (w2, w3 = the shortest and the longest swing), and how long each takes to die down (w1).
#define SHAKE_START 0x7000d65990ull
#define SHAKE_SWING 0x18
#define SHAKE_LENGTH 0x20
#define SHAKE_FADE 0x7000d65a90ull
#define HAND_SHAKE_START 0x7000d65ad0ull
#define HAND_SHAKE_FADE 0x7000d65d30ull
static int shake_start_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    *(int64_t *)(uintptr_t)(c->x[1] + SHAKE_SWING) *= 2;
    *int_at(c->x[1], SHAKE_LENGTH) *= 2;
    return 0;
}
static int hand_shake_start_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    c->x[2] = 2 * (uint32_t)c->x[2];
    c->x[3] = 2 * (uint32_t)c->x[3];
    return 0;
}
static int shake_fade_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    c->x[1] = 2 * (uint32_t)c->x[1];
    return 0;
}

// fade_in(w1 = layer, w2 = kind, w3 = length), fade_out(w1 = layer, w2 = kind, x3, x4 = colours, w5 = length). Only the
// plain kind has a length; for the others that number picks the picture that wipes over the screen.
#define FADE_IN 0x7000c939e0ull
#define FADE_OUT 0x7000c940b0ull
static int fade_in_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    if ((uint32_t)c->x[2] == 0) c->x[3] = 2 * (uint32_t)c->x[3];
    return 0;
}
static int fade_out_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    if ((uint32_t)c->x[2] == 0) c->x[5] = 2 * (uint32_t)c->x[5];
    return 0;
}

// The screen's effects each count updates up to a length (x0 = the object that has all four). A count of 0 is the change's
// first update: that is when the length is doubled, once.
static const struct { uint64_t update; uint32_t running, count, length; } k_effects[] = {
    {0x7000d34b40ull, 0x61, 0x134, 0x130},   // fog
    {0x7000d34fc0ull, 0x181, 0x1ac, 0x1a8},  // focus (depth of field)
    {0x7000d35150ull, 0x1c1, 0x210, 0x20c},  // blur
    {0x7000d35360ull, 0x231, 0x298, 0x294},  // feedback (the last pictures shine through)
};
#define N_EFFECTS (int)(sizeof k_effects / sizeof *k_effects)
static int effect_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    for (int i = 0; i < N_EFFECTS; i++) {
        if (swsh132_addr(k_effects[i].update) != addr) continue;
        bool running = *(uint8_t *)(uintptr_t)(c->x[0] + k_effects[i].running);
        int32_t *length = int_at(c->x[0], k_effects[i].length);
        if (running && *int_at(c->x[0], k_effects[i].count) == 0 && *length > 0) *length *= 2;
    }
    return 0;
}

// look_with_eyes(x0 = a character, w1 = length)
#define EYES_LOOK 0x7000d45710ull
static int eyes_look_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active) return 0;
    c->x[1] = 2 * (uint32_t)c->x[1];
    return 0;
}

// walk_start(x0 = a character's scripted walk): works out the step per update and how many updates it takes.
#define WALK_START 0x7000d8b200ull
#define WALK_STEP 0xa0  // x, y, z, w
static const uint32_t k_walk_counts[] = {0xb0, 0x7c, 0x80};  // updates left; of the whole walk; to speed up and slow down
static int walk_start_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    uint64_t walk = c->x[0];
    rt_call_original(c, addr);
    for (int i = 0; i < 4; i++) float_at(walk, WALK_STEP)[i] *= 0.5f;
    for (int i = 0; i < 3; i++) *int_at(walk, k_walk_counts[i]) *= 2;
    return 1;
}

// The other actions that move or turn a character (x0 = the action) add a step and count one at every update, for as long
// as they stay in the same state. Here every step is half as long and every second update doesn't count. A turn is worked
// out from the count: at the updates that don't count it goes halfway to the next angle, so that it moves at every update.
#define ACTION_STATE 0x60
#define ACTION_CHARACTER 0x70
#define CHARACTER_TURN 0xa0  // a quaternion
#define CHARACTER_PLACE 0xb0
#define MAX_COUNTS 4
static const struct { uint64_t update; uint32_t holder; uint32_t counts[MAX_COUNTS]; } k_actions[] = {
    {0x7000d8c4f0ull, 0x78, {0x34, 0x110}},               // walk to a place (its counts are in another object)
    {0x7000d880f0ull, 0, {0xc8, 0x100, 0x124, 0x140}},    // walk to a place, step by step
    {0x7000d89d20ull, 0, {0x104}},                        // sit down
    {0x7000cf2740ull, 0, {0xb0}},                         // turn, evenly
    {0x7000cf30e0ull, 0, {0xac, 0xb0, 0xe0}},             // turn, with the character's own turning motion
};
#define N_ACTIONS (int)(sizeof k_actions / sizeof *k_actions)

static void turn_halfway(float *turn, const float before[4]) {
    float dot = 0, length = 0;
    for (int i = 0; i < 4; i++) dot += turn[i] * before[i];
    for (int i = 0; i < 4; i++) {
        turn[i] += dot < 0 ? -before[i] : before[i];  // (q and -q are the same turn: take the short way)
        length += turn[i] * turn[i];
    }
    for (int i = 0; i < 4; i++) turn[i] /= sqrtf(length);
}

static int action_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    int a = 0;
    while (a < N_ACTIONS - 1 && swsh132_addr(k_actions[a].update) != addr) a++;
    uint64_t action = c->x[0], character = *(uint64_t *)(uintptr_t)(action + ACTION_CHARACTER);
    uint64_t holder = k_actions[a].holder ? *(uint64_t *)(uintptr_t)(action + k_actions[a].holder) : action;
    if (!character || !holder) return 0;
    float *turn = float_at(character, CHARACTER_TURN), *place = float_at(character, CHARACTER_PLACE), turn_before[4], place_before[4];
    int32_t state = *int_at(action, ACTION_STATE), counts_before[MAX_COUNTS];
    memcpy(turn_before, turn, sizeof turn_before);
    memcpy(place_before, place, sizeof place_before);
    for (int i = 0; i < MAX_COUNTS; i++) counts_before[i] = *int_at(holder, k_actions[a].counts[i]);

    rt_call_original(c, addr);
    if (*int_at(action, ACTION_STATE) != state) return 1;  // (it went on to the next state: what it set there stands)

    for (int i = 0; i < 4; i++) place[i] = (place[i] + place_before[i]) / 2;
    if (renderer_game_frame() & 1) return 1;
    bool counted = false;
    for (int i = 0; i < MAX_COUNTS && k_actions[a].counts[i]; i++) {
        int32_t *count = int_at(holder, k_actions[a].counts[i]);
        if (abs(*count - counts_before[i]) != 1) continue;
        *count = counts_before[i];
        counted = true;
    }
    if (counted && memcmp(turn, turn_before, sizeof turn_before)) turn_halfway(turn, turn_before);
    return 1;
}

// runtime/hle/swsh60.c, before each boot: version 1.3.2 only, and only at 60 fps
void storyscenes_configure(bool v132) {
    g_active = v132 && swsh60_enabled();
    if (!g_active) return;
    rt_register_fnhook_abs(swsh132_addr(DEMO_ADVANCE), demo_advance_hook);
    rt_register_fnhook_abs(swsh132_addr(SCRIPT_WAIT), script_wait_hook);
    rt_register_fnhook_abs(swsh132_addr(CAMERA_MOVE), camera_move_hook);
    rt_register_fnhook_abs(swsh132_addr(CAMERA_RETURN), camera_return_hook);
    rt_register_fnhook_abs(swsh132_addr(SHAKE_START), shake_start_hook);
    rt_register_fnhook_abs(swsh132_addr(SHAKE_FADE), shake_fade_hook);
    rt_register_fnhook_abs(swsh132_addr(HAND_SHAKE_START), hand_shake_start_hook);
    rt_register_fnhook_abs(swsh132_addr(HAND_SHAKE_FADE), shake_fade_hook);
    rt_register_fnhook_abs(swsh132_addr(FADE_IN), fade_in_hook);
    rt_register_fnhook_abs(swsh132_addr(FADE_OUT), fade_out_hook);
    for (int i = 0; i < N_EFFECTS; i++) rt_register_fnhook_abs(swsh132_addr(k_effects[i].update), effect_hook);
    rt_register_fnhook_abs(swsh132_addr(EYES_LOOK), eyes_look_hook);
    rt_register_fnhook_abs(swsh132_addr(WALK_START), walk_start_hook);
    for (int i = 0; i < N_ACTIONS; i++) rt_register_fnhook_abs(swsh132_addr(k_actions[i].update), action_hook);
}
