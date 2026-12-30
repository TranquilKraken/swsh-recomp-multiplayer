// The game's own heaps: more room for the ones Pokemon models are shown from, and a note for the crash report when any
// heap runs out. Version 1.3.2 only; the addresses are Sword's.
//
// The game splits its memory into many heaps of fixed sizes, often one per screen (the Pokemon screen's holds 13.5 MB).
// A full heap answers NULL, and much of the game never checks for that: it crashes later, in code that says nothing
// about memory. Seen with mods whose models or textures are bigger than the game's own.
//
// More room: a heap can have a backup heap, which the game's own code asks when the heap is full (and gives the memory
// back to: freeing looks at whose it is). The model heap is made without one. It gets the heap that all screens are cut
// from, which has 39.5 MB to spare under the Pokemon screen and 13.4 MB under the Pokedex. Nothing changes until the
// 13.5 MB are full, which the game's own models never do (7.7 MB). LARECOMP_HEAP_FIX=0 turns this off.
//
// Battles have the same limit: each Pokemon in one is loaded into a slot of 15 MB. Two were measured at 7.3 and 8.0 MB,
// but a player's slot ran out in a wild battle, with none of the bigger-model mods. A slot borrows from one of the two
// heaps the battle gets for itself (battle_lender).
//
// The note: a NULL can also be harmless (the caller may have another plan). So the crash report tells how long before
// the crash it was, and leaves the conclusion to the reader.
//
// These heaps are the game's own class. runtime/hle/heaps.c does the same for the SDK's (nn::mem, nn::lmem).
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../hle.h"

void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);
uint64_t swsh132_addr(uint64_t sword132);  // runtime/hle/swsh60.c: that address in the running build (Sword or Shield 1.3.2)

#define HEAP_ALLOCATE 0x7000661260ull  // (x0 = heap, x1 = size, x2 = alignment) -> x0 = the memory, or NULL
#define HEAP_INIT 0x7000660770ull      // (x0 = heap, x1 = its memory, x2 = the size of that, x3 = backup heap or NULL)

// Who makes the two heaps, as the return address of their call to HEAP_INIT
#define MAKES_SCREENS_HEAP 0x70000015e4ull  // once, as the game starts: 87 MB, kept until it ends
#define MAKES_MODEL_HEAP 0x7001612f50ull    // each time a screen with a Pokemon model opens (f_7001612ba0)

// The Pokemon slots of a battle, all made by f_7000961cf0 with the battle in x19. The fifth is only in some battles.
static const uint64_t MAKES_BATTLE_SLOT[] = {0x7000961eb4ull, 0x7000961f14ull, 0x7000961f74ull, 0x7000961fd8ull, 0x70009620fcull};

// The battle's two heaps. Its caller makes them before the battle and still has them after the slots are gone.
#define BATTLE_MAIN_HEAP 0x2b8   // 109 MB: the battle itself. What the game takes of it at the start leaves 27 or 2 MB
#define BATTLE_SLOTS_HEAP 0x2c0  // 134 or 214 MB: the slots are cut from it. 8 MB are left in a usual battle

#define HEAP_BACKUP 0x20
#define HEAP_START 0x58
#define HEAP_CAPACITY 0x60
#define HEAP_USED 0x80

#define R64(p, o) (*(const uint64_t *)(uintptr_t)((p) + (o)))
#define MB(bytes) ((double)(bytes) / (1 << 20))

#define MAX_LOGGED 20  // failures written to the log as they happen: a game that retries every frame must not fill it

typedef struct { uint64_t size, used, capacity, caller; bool had_backup; struct timespec when; } Failure;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;  // guards the two below: any thread can run out
static Failure g_last;
static uint64_t g_failures;

static bool g_active;  // this boot is version 1.3.2 (the hook stays registered when the player switches games)

// ---- more room for models
static _Atomic uint64_t g_screens_heap;  // 0 until the game has made it

static bool fix_enabled(void) {
    const char *setting = ENV("LARECOMP_HEAP_FIX");
    return !setting || strcmp(setting, "0") != 0;
}

static bool heap_contains(uint64_t heap, uint64_t p) {
    uint64_t start = R64(heap, HEAP_START);
    return p >= start && p - start < R64(heap, HEAP_CAPACITY);
}

static bool makes_battle_slot(uint64_t maker) {
    for (size_t i = 0; i < sizeof MAKES_BATTLE_SLOT / sizeof *MAKES_BATTLE_SLOT; i++)
        if (maker == MAKES_BATTLE_SLOT[i]) return true;
    return false;
}

// The heap a battle's slot borrows from: the main one, unless the battle has left it with next to nothing. Its big parts
// are taken before the first slot is made, so what is free now is what there is to lend. (The slots' own heap can't be
// judged that way: the other slots are still to come out of it.)
static uint64_t battle_lender(uint64_t battle, uint64_t slot) {
    const uint64_t enough = 8 << 20;  // what the slots' heap has left at the least
    uint64_t main_heap = R64(battle, BATTLE_MAIN_HEAP), slots_heap = R64(battle, BATTLE_SLOTS_HEAP);
    // Not the battle this file knows, if the slot isn't where it should be
    if (!main_heap || !slots_heap || !heap_contains(slots_heap, slot)) return 0;
    return R64(main_heap, HEAP_CAPACITY) - R64(main_heap, HEAP_USED) >= enough ? main_heap : slots_heap;
}

// The backup for a heap that is being made, or 0. Only one that is sure to outlive it, and so whatever it lends.
static uint64_t backup_for(uint64_t heap, uint64_t maker, const Cpu *c) {
    if (maker == swsh132_addr(MAKES_MODEL_HEAP)) {
        uint64_t screens = g_screens_heap;
        return screens && heap_contains(screens, heap) ? screens : 0;
    }
    return makes_battle_slot(maker) ? battle_lender(c->x[19], heap) : 0;
}

static int init_hook(Cpu *c, uint64_t addr) {
    (void)addr;
    if (!g_active || !fix_enabled()) return 0;
    uint64_t heap = c->x[0], maker = c->x[30];
    if (maker == MAKES_SCREENS_HEAP) g_screens_heap = heap;
    if (!c->x[3]) c->x[3] = backup_for(heap, maker, c);
    return 0;  // (the game's own code does the rest)
}

// ---- noticing a full heap
static double seconds_since(const struct timespec *then) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - then->tv_sec) + (double)(now.tv_nsec - then->tv_nsec) / 1e9;
}

static void note_failure(uint64_t heap, uint64_t size, uint64_t caller) {
    Failure f = {.size = size, .used = R64(heap, HEAP_USED), .capacity = R64(heap, HEAP_CAPACITY), .caller = caller,
                 .had_backup = R64(heap, HEAP_BACKUP) != 0};
    clock_gettime(CLOCK_MONOTONIC, &f.when);
    pthread_mutex_lock(&g_lock);
    g_last = f;
    uint64_t count = ++g_failures;
    pthread_mutex_unlock(&g_lock);
    if (count <= MAX_LOGGED)
        LOG("[gameheap] full: %llu bytes asked for by %llx, %.1f of %.1f MB used%s\n", (unsigned long long)size,
            (unsigned long long)caller, MB(f.used), MB(f.capacity), f.had_backup ? ", the backup heap too" : "");
}

static int allocate_hook(Cpu *c, uint64_t addr) {
    // A full heap asks its backup with this same function: one request, so only the outer call is noted
    static __thread bool inside;
    if (!g_active || inside) return 0;
    uint64_t heap = c->x[0], size = c->x[1], caller = c->x[30];  // (the call overwrites them)
    inside = true;
    rt_call_original(c, addr);
    inside = false;
    if (!c->x[0] && size) note_failure(heap, size, caller);  // (0 bytes: the game's heap answers NULL on purpose)
    return 1;
}

// The crash report's line about memory (runtime/dispatch.c)
void gameheap_describe(char *out, size_t cap) {
    if (!g_active) { snprintf(out, cap, "not watched in this version of the game"); return; }
    pthread_mutex_lock(&g_lock);
    Failure f = g_last;
    uint64_t count = g_failures;
    pthread_mutex_unlock(&g_lock);
    if (!count) { snprintf(out, cap, "no game heap ran out"); return; }
    snprintf(out, cap, "a game heap ran out %.1f s before this: %llu bytes asked for by %llx, %.1f of %.1f MB used%s (%llu in all)",
             seconds_since(&f.when), (unsigned long long)f.size, (unsigned long long)f.caller, MB(f.used), MB(f.capacity),
             f.had_backup ? ", the backup heap too" : "", (unsigned long long)count);
}

// runtime/hle/swsh60.c, before each boot
void gameheap_configure(bool v132) {
    static bool hooked;  // (once is enough: these two are at the same addresses in Sword and Shield)
    g_active = v132;
    if (!v132 || hooked) return;
    hooked = true;
    rt_register_fnhook_abs(swsh132_addr(HEAP_ALLOCATE), allocate_hook);
    rt_register_fnhook_abs(swsh132_addr(HEAP_INIT), init_hook);
}

// The next boot has new heaps, and a thread stopped inside note_failure would have left the lock taken
RT_ON_RESET(gameheap_reset) {
    g_failures = 0;
    g_screens_heap = 0;
    pthread_mutex_init(&g_lock, NULL);
}
