// Sword / Shield at 60 fps (the launcher's 60 fps option). What the community's 60 fps patch does (Fl4sh9174's
// "60FPS v1.3.2" pchtxt), mapped to each build, done by the runtime instead of patching the executable:
//  - the game asks for a present interval of 2 (30 fps) through a small wrapper (1.0.0: main+0x178e098, 1.3.2:
//    main+0x18a2c88, `mov w1, w21` before the call); the patch passes 1. Here nvnWindowSetPresentInterval gets 1.
//  - the game keeps a table of frame durations in ns by interval (16666667, 33333334, 50000000, ...); the patch makes
//    the interval-2 entry (index 1) 1/60 s. Verified against the patch's own addresses in 1.3.2
//    (docs/DIAGNOSTICO-SWSH.md).
//
// That second change goes too far. The game reads index 1 for two different things:
//  - the time step: how much time this update covers (1.3.2: f_70005df580). 1/60 s is right here at 60 fps;
//  - the length of one animation frame, for animations made at 30 fps: the menus' layouts (f_7000687f80) and animation
//    files (f_7000680f20) advance by "time step / frame length" frames per update. This one must stay 1/30 s: with the
//    patch it is 1/60 s too, so they still advance a whole frame per update, 60 times a second - double speed.
// So where the time step's function is known (1.3.2) the table is left alone and only the step changes: those animations
// advance half a frame per update. Without it (1.0.0) the table is changed as the patch does, double speed included.
// What counts updates without looking at the time is not covered by either.
//
// Half frames have a side effect of their own: the stadium crowd flickered (known issue G3). A material's animation keeps
// one value per 1/30 s frame, and between two frames the game blends them - at 30 fps that never happened. For a texture
// that slides the blend is right. The crowd is a sheet of pictures, and its value jumps from one picture to the next: the
// blend shows half of each, one update in four. So across such a jump the frame number is rounded down, and the picture
// stays until the next one is due (1.3.2: f_7000599650, sample_track_hook below).
//
// Battles count updates, which are twice as many per second here. One of those counts stopped the fight for good: a
// Pokemon that grows (Dynamax) has a landing effect with a time limit, and at 60 fps the limit ran out before the landing
// was over (1.3.2: f_70009b77d0). A Pokemon that comes out has one too (f_70009b5580). Both: landing_hook below.
//
// The battle's scenes (attacks, a Pokemon coming out, Dynamax) are timelines written in 1/60 s, and the game turns them
// into 30 updates per second in several places: two steps of the timeline per update, each command's length halved, and so
// on. At 60 updates per second each of those has to be undone, or the scenes run at double speed (1.3.2: "Battle scenes"
// below).
//
// The other players in the Wild Area walk a fixed distance per update, twice as fast here: halve_other_player_speeds below.
#include <stdio.h>
#include <string.h>

#include "../hle.h"
#include "../settings.h"

void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);

// The battle scenes' functions, and two places they are called from (the address the call returns to).
typedef struct {
    uint64_t step, first_step_return;        // the timeline's step, and the first of the two steps in one update
    uint64_t read_command, perform_return;   // reads a command of the timeline, and the read that is followed by doing it
    uint64_t preroll, state;                 // the count before a scene starts, and what the scene is doing
} BattleScenes;

// A landing effect: its update, and where it counts them. Its limit comes right after the count.
typedef struct { uint64_t update; uint32_t count; } LandingEffect;
#define N_LANDINGS 2

// table2: the table's entry for interval 2. The rest is 0 where it is not known in that build:
// set_step: the function that sets the time step. sample_track: the one that reads an animation's value at a frame, and
// material_return: where it returns to when a material's animation called it (cameras and skeletons use it too).
// landing: the two landing effects, of a Pokemon that grows and of one that comes out.
// other_player_speeds: how far another player moves per update, by what they ride.
typedef struct {
    uint8_t build[8];
    uint64_t table2, set_step, sample_track, material_return;
    LandingEffect landing[N_LANDINGS];
    BattleScenes battle;
    uint64_t other_player_speeds;
    const char *name;
} Swsh60Build;
static const Swsh60Build k_builds[] = {
    {{0x8d, 0xaf, 0xed, 0xbb, 0x5b, 0xe8, 0x1c, 0x2c}, 0x7001f07578ull, 0, 0, 0, {{0}}, {0}, 0, "Sword 1.0.0"},
    {{0xa3, 0xb7, 0x5b, 0xcd, 0x33, 0x11, 0x38, 0x5a}, 0x700203eeb8ull, 0x70005df580ull, 0x7000599650ull, 0x70005a53fcull,
     {{0x70009b77d0ull, 0xc0}, {0x70009b5580ull, 0xb8}},
     {0x70014d43f0ull, 0x7000a17d2cull, 0x70014d3fc0ull, 0x70014d4478ull, 0x700096dbc0ull, 0x700096dd30ull},
     0x700206128cull, "Sword 1.3.2"},
    // Shield's main is the same code with a few places moved (k_moved_in_shield below)
    {{0xa1, 0x68, 0x02, 0x62, 0x5e, 0x78, 0x26, 0xbf}, 0x700203eeb8ull, 0x70005df580ull, 0x7000599650ull, 0x70005a53fcull,
     {{0x70009b77d0ull, 0xc0}, {0x70009b5580ull, 0xb8}},
     {0x70014d4420ull, 0x7000a17d2cull, 0x70014d3ff0ull, 0x70014d44a8ull, 0x700096dbc0ull, 0x700096dd30ull},
     0x700206128cull, "Shield 1.3.2"},
};
enum { SWORD_100, SWORD_132, SHIELD_132 };  // (in k_builds)

#define TABLE_INDEX_60HZ 0  // 16666667 ns
#define TABLE_INDEX_30HZ 1  // 33333334 ns

static const Swsh60Build *g_build;  // the running build, when it is in the table
static bool g_on, g_applied;

static const Swsh60Build *build_of(const char *exefs) {
    char p[1100];
    snprintf(p, sizeof p, "%s/main", exefs);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    uint8_t id[8] = {0};
    fseek(f, 0x40, SEEK_SET);  // (NSO header: the module id)
    size_t n = fread(id, 1, 8, f);
    fclose(f);
    for (size_t i = 0; n == 8 && i < sizeof k_builds / sizeof *k_builds; i++)
        if (!memcmp(id, k_builds[i].build, 8)) return &k_builds[i];
    return NULL;
}

bool swsh60_supported(const char *exefs) { return build_of(exefs) != NULL; }
bool swsh60_is_sword132(const char *exefs) { return build_of(exefs) == &k_builds[SWORD_132]; }

// The other files' hooks are written with the addresses of Sword 1.3.2. Shield 1.3.2 has the same functions, with the same
// layouts of the game's objects: up to LAST_UNMOVED at the same addresses, after it moved by a few instructions. Only the
// addresses in use are listed, each one checked in Shield's main.
#define LAST_UNMOVED 0x7000c940b0ull
static const uint64_t k_moved_in_shield[][2] = {
    // storyscenes.c
    {0x7000cf2740, 0x7000cf2770}, {0x7000cf30e0, 0x7000cf3110}, {0x7000cfdde0, 0x7000cfde10},
    {0x7000cfdf50, 0x7000cfdf80}, {0x7000d34b40, 0x7000d34b70}, {0x7000d34fc0, 0x7000d34ff0},
    {0x7000d35150, 0x7000d35180}, {0x7000d35360, 0x7000d35390}, {0x7000d45710, 0x7000d45740},
    {0x7000d65990, 0x7000d659c0}, {0x7000d65a90, 0x7000d65ac0}, {0x7000d65ad0, 0x7000d65b00},
    {0x7000d65d30, 0x7000d65d60}, {0x7000d880f0, 0x7000d88120}, {0x7000d89d20, 0x7000d89d50},
    {0x7000d8b200, 0x7000d8b230}, {0x7000d8c4f0, 0x7000d8c520},
    // textspeed.c, gameheap.c
    {0x70013bcfa0, 0x70013bcfd0}, {0x7001612f50, 0x7001612fe0},
};

// What is at this address of Sword 1.3.2, in the running build. 0: not known there (a hook at 0 is not registered).
uint64_t swsh132_addr(uint64_t sword132) {
    if (g_build != &k_builds[SHIELD_132] || sword132 <= LAST_UNMOVED) return sword132;
    for (size_t i = 0; i < sizeof k_moved_in_shield / sizeof *k_moved_in_shield; i++)
        if (k_moved_in_shield[i][0] == sword132) return k_moved_in_shield[i][1];
    LOG("[swsh60] %llx: not known in Shield 1.3.2\n", (unsigned long long)sword132);
    return 0;
}

// set_step(x0 = the timers, w1 = which timer, w2 = table index): timer.step = table[index]. A step of 1/30 s becomes one
// of 1/60 s by asking for the other entry; the game's own function then does the rest.
static int set_step_hook(Cpu *c, uint64_t addr) {
    // (the hook stays registered if the next boot is another build, where this address is some other function)
    if (g_on && g_build->set_step == addr && (int32_t)c->x[2] == TABLE_INDEX_30HZ) c->x[2] = TABLE_INDEX_60HZ;
    return 0;  // the game's function runs
}

// A track's values, one per frame, and how many. The track is a FlatBuffers table (the format of the game's animation
// files): it starts with the distance back to a list of offsets, and the first field listed is the array of values.
static const float *track_values(uint64_t track, uint32_t *count) {
    if (!track) return NULL;
    const uint8_t *table = (const uint8_t *)(uintptr_t)track;
    const uint16_t *fields = (const uint16_t *)(table - *(const int32_t *)table);  // [0] = its size in bytes, [2] = field 0
    if (fields[0] < 6 || !fields[2]) return NULL;
    const uint8_t *array = table + fields[2];
    array += *(const uint32_t *)array;
    *count = *(const uint32_t *)array;
    return (const float *)(array + 4);
}

// Between frames i and i+1 the value goes from one picture to the next: it changes there, and rests on both sides. (A
// texture that slides changes on every frame.) At the track's ends the side that exists decides.
static bool jumps_after(const float *v, uint32_t count, uint32_t i) {
    if (count < 3 || i + 1 >= count || v[i] == v[i + 1]) return false;
    bool rests_before = i == 0 || v[i - 1] == v[i], rests_after = i + 2 >= count || v[i + 1] == v[i + 2];
    return rests_before && rests_after;
}

// sample_track(x0 = track, s0 = frame number): the value at that frame, blended when the number is not whole.
static int sample_track_hook(Cpu *c, uint64_t addr) {
    if (!g_on || g_build->sample_track != addr || c->x[30] != g_build->material_return) return 0;
    uint32_t count = 0;
    const float *v = track_values(c->x[0], &count);
    float frame;
    memcpy(&frame, &c->v[0], sizeof frame);
    if (!v || !(frame >= 0 && frame < (float)count)) return 0;
    float whole = (float)(uint32_t)frame;
    if (frame != whole && jumps_after(v, count, (uint32_t)frame)) memcpy(&c->v[0], &whole, sizeof whole);
    return 0;  // the game's function runs
}

// landing(x0 = the effect), once per update. It gives up when its count (updates so far; the game skips from 4 to 100)
// reaches its limit. When that happens too early the game cleans the effect up but forgets one of its parts, and the
// battle waits for that part for ever: no next turn. So the limit is doubled, once, on the effect's first update.
//  - A Pokemon that grows: limit 480, or more for a long landing. Milo's Eldegoss lands at count 366 at 30 fps, 632 at 60.
//  - A Pokemon that comes out: limit 280. Usual landings end at 125 to 146 at 30 fps and at 152 to 193 at 60, so only a
//    much longer one would reach it. It forgets its part only when it gives up in the 5 updates that part takes.
#define LANDING_STEP 0x80  // which part of the landing it is in, 0 = not started
static int landing_hook(Cpu *c, uint64_t addr) {
    if (!g_on) return 0;
    for (int i = 0; i < N_LANDINGS; i++) {
        if (g_build->landing[i].update != addr) continue;
        uint8_t *effect = (uint8_t *)(uintptr_t)c->x[0];
        int32_t *count = (int32_t *)(effect + g_build->landing[i].count), *limit = count + 1;
        bool first_update = *(int32_t *)(effect + LANDING_STEP) == 0 && *count == 0;
        if (first_update) *limit *= 2;
    }
    return 0;  // the game's function runs
}

// Battle scenes. A scene is a timeline of commands ("play this animation from 20 to 80", in 1/60 s) and a player that
// steps through it. The four hooks below undo the game's four conversions to 30 updates per second. They belong together:
// with single steps but halved lengths, a thrown Poke Ball was removed before the command that animates it, and the game
// crashed.
#define COMMAND_START 0x8  // in what read_command fills in
#define COMMAND_END 0xc
#define SCENE_PREROLL 0x1778    // counts up to the scene's start
#define SCENE_PAUSE 0x1dd0      // one byte: updates left of a pause for a message
#define SCENE_OVERTIME 0x18f4   // updates since the timeline's end, while something is still busy; at 1801 it stops waiting

static int32_t *field32(uint64_t object, uint32_t offset) { return (int32_t *)(uintptr_t)(object + offset); }

// step(x0 = the player): the timeline moves on by 1/60 s. The game calls it twice per update; here the first call is
// skipped. (Its other callers, which bring a player level with another one, are left alone.)
static int scene_step_hook(Cpu *c, uint64_t addr) {
    bool skip = g_on && g_build->battle.step == addr && c->x[30] == g_build->battle.first_step_return;
    return skip ? 1 : 0;  // 1 = the game's function does not run
}

// read_command(x0 = the player, x1 = the command to fill in). Every command takes (end - start) / 2 updates; with an end
// twice as far away that is end - start, the length in 1/60 s.
static int scene_command_hook(Cpu *c, uint64_t addr) {
    if (!g_on || g_build->battle.read_command != addr || c->x[30] != g_build->battle.perform_return) return 0;
    uint64_t command = c->x[1];
    rt_call_original(c, addr);
    int32_t start = *field32(command, COMMAND_START), *end = field32(command, COMMAND_END);
    *end += *end - start;
    return 1;
}

// preroll(x0 = the scene): adds 2 per update until the scene starts. Here 1.
static int scene_preroll_hook(Cpu *c, uint64_t addr) {
    if (!g_on || g_build->battle.preroll != addr) return 0;
    int32_t *count = field32(c->x[0], SCENE_PREROLL), before = *count;
    rt_call_original(c, addr);
    if (*count == before + 2) *count = before + 1;
    return 1;
}

// state(x0 = the scene), once per update. Two of its counts are plain updates: on every other update they are put back, so
// they last as long as at 30 fps.
static int scene_state_hook(Cpu *c, uint64_t addr) {
    if (!g_on || g_build->battle.state != addr) return 0;
    static bool hold;
    hold = !hold;
    int8_t *pause = (int8_t *)(uintptr_t)(c->x[0] + SCENE_PAUSE), pause_before = *pause;
    int32_t *overtime = field32(c->x[0], SCENE_OVERTIME), overtime_before = *overtime;
    rt_call_original(c, addr);
    if (hold && pause_before > 0 && *pause == pause_before - 1) *pause = pause_before;
    if (hold && *overtime == overtime_before + 1) *overtime = overtime_before;
    return 1;
}

static void hook_game(void) {
    if (!g_on || !g_build->set_step) return;  // (registering a hook again changes nothing)
    rt_register_fnhook_abs(g_build->set_step, set_step_hook);
    rt_register_fnhook_abs(g_build->sample_track, sample_track_hook);
    for (int i = 0; i < N_LANDINGS; i++) rt_register_fnhook_abs(g_build->landing[i].update, landing_hook);
    rt_register_fnhook_abs(g_build->battle.step, scene_step_hook);
    rt_register_fnhook_abs(g_build->battle.read_command, scene_command_hook);
    rt_register_fnhook_abs(g_build->battle.preroll, scene_preroll_hook);
    rt_register_fnhook_abs(g_build->battle.state, scene_state_hook);
}

// runtime/main.c, before each boot: the option and the build
void swsh60_configure(const char *exefs) {
    extern void settings_load(void);
    settings_load();  // (read once; with --play nothing has read larecomp.ini yet)
    g_build = build_of(exefs);
    g_on = g_build && g_settings.fps == 60;
    g_applied = false;
    if (g_build) LOG("[swsh60] %s: 60 fps %s\n", g_build->name, g_on ? "on" : "off");
    hook_game();
    extern void uimouse_configure(bool sword132);  // (runtime/hle/uimouse.c: the mouse in the menus)
    uimouse_configure(g_build == &k_builds[SWORD_132]);
    bool v132 = g_build == &k_builds[SWORD_132] || g_build == &k_builds[SHIELD_132];
    extern void stringpool_configure(bool v132);  // (runtime/hle/stringpool.c: a crash in the game's shared strings)
    stringpool_configure(v132);
    extern void gameheap_configure(bool v132);  // (runtime/hle/gameheap.c: more room for models, and notices a full heap)
    gameheap_configure(v132);
    extern void textspeed_configure(bool v132);  // (runtime/hle/textspeed.c: how fast messages type)
    textspeed_configure(v132);
    extern void storyscenes_configure(bool v132);  // (runtime/hle/storyscenes.c: story scenes at 60 fps)
    storyscenes_configure(v132);
    extern void gymoutfit_configure(bool sword132);  // (runtime/hle/gymoutfit.c: the outfit worn in gym challenges)
    gymoutfit_configure(g_build == &k_builds[SWORD_132]);
}

const char *swsh60_build_name(void) { return g_build ? g_build->name : NULL; }  // (the crash report)
bool swsh60_enabled(void) { return g_on; }
bool swsh60_known(void) { return g_build != NULL; }  // (the F12 menu: the 60 fps choice is offered)

// The builds without a known set_step: the frame time of interval 2 becomes 1/60 s, as in the community's patch.
static void write_frame_time(void) {
    uint64_t *e = (uint64_t *)(uintptr_t)g_build->table2;
    if (*e == 33333334ull) { *e = 16666667ull; LOG("[swsh60] frame time of interval 2: 1/60 s\n"); }
    else LOG("[swsh60] unexpected table value %llu at %llx: left alone\n", (unsigned long long)*e,
             (unsigned long long)g_build->table2);
}

// Another player in the Wild Area follows the positions received over the network, a fixed distance per update (1.3.2:
// f_7000dd7b10, the only reader of this table). At 60 updates per second they would run ahead at double speed, then stand
// and wait for the next position. Checked first: writing over anything else would be worse than the wrong speed.
static void halve_other_player_speeds(void) {
    static const float k_at_30[3] = {19, 32, 24};
    if (!g_build->other_player_speeds) return;
    float *speeds = (float *)(uintptr_t)g_build->other_player_speeds;
    if (memcmp(speeds, k_at_30, sizeof k_at_30)) { LOG("[swsh60] other players' speeds: unexpected values, left alone\n"); return; }
    for (int i = 0; i < 3; i++) speeds[i] /= 2;
    LOG("[swsh60] other players' speeds halved\n");
}

// nvnWindowSetPresentInterval (runtime/nvn/objects.c): the interval the game asked for -> the one to use. The game's
// own tables are changed here the first time: its main is loaded by then.
int swsh60_interval(int asked) {
    if (!g_on) return asked;
    if (!g_applied) {
        g_applied = true;
        if (!g_build->set_step) write_frame_time();
        halve_other_player_speeds();
    }
    return asked == 2 ? 1 : asked;
}
