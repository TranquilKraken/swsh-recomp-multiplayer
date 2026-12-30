// Fix for a crash in the game's own string pool (upstream #26, #11: "no function at 72bbd6b3a8", or a null read at 0x18
// in f_70005cf9a0; often as a Poke Ball hits). Version 1.3.2 only; the addresses are Sword's.
//
// The game keeps one shared, reference-counted copy of each path string. Dropping the last reference is two steps, and
// only the second one holds the pool's lock:
//   1. release: the count goes 1 -> 0 (no lock), then calls POOL_DISPOSE;
//   2. POOL_DISPOSE: takes the lock, removes the string from the pool's table, frees it.
// Between them another thread's POOL_LOOKUP still finds the string and takes it (0 -> 1): a "rescue". Step 2 doesn't
// look at the count again, so it frees a string that is in use.
//
// The fix: every drop to 0 calls POOL_DISPOSE exactly once, so every rescue leaves exactly one such call that must not
// free. The lookup hook notes each rescue, and the dispose hook lets one call pass without effect per rescue noted.
// Checking the count in POOL_DISPOSE instead is not enough: a rescued string can drop to 0 again while the first call is
// still on its way, and the second call would then touch a string the first one freed.
//
// The release functions themselves are left alone: 270 of the game's class tables share them.
//
// Testing: LARECOMP_STRING_TEST=1 acts out a rescue at every disposal, in the order that crashes the game;
// LARECOMP_STRING_FIX=0 turns the fix off (with the test: the crash, within seconds).
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "../hle.h"

void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr));  // runtime/fnhook.c
void rt_call_original(Cpu *c, uint64_t addr);
uint64_t swsh132_addr(uint64_t sword132);  // runtime/hle/swsh60.c: that address in the running build (Sword or Shield 1.3.2)

#define POOL_LOOKUP 0x70005cf520ull   // (x0 = pool, x1 = text, x8 -> out): the shared string, one reference added
#define POOL_DISPOSE 0x70005cf3e0ull  // (x0 = string): its count reached 0
#define POOL_POINTER 0x7002636100ull  // -> the pool

// The pool: a hash table from the text's hash to the string (libc++'s unordered_map)
#define POOL_BUCKETS 0x68
#define POOL_BUCKET_COUNT 0x70
#define NODE_NEXT 0x00
#define NODE_KEY 0x10
#define NODE_STRING 0x18
#define STRING_COUNT 0x50
#define STRING_TEXT 0x60

#define R64(p, o) (*(const uint64_t *)(uintptr_t)((p) + (o)))

// Held during every lookup and disposal, so the table and the rescues change together. The game's own lock is only taken
// inside it, never the other way round.
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// Strings with disposals still on their way that must not free. Nearly always empty.
typedef struct { uint64_t string; uint32_t pending; } Rescue;
static Rescue *g_rescues;
static size_t g_nrescues, g_rescues_cap;
static uint64_t g_total_rescues;

static bool g_active;  // this boot is version 1.3.2 (the hooks stay registered when the player switches games)
static bool g_fix = true;
static bool g_test;

// The game's hash of a text (FNV-1a with the game's own start value)
static uint64_t text_hash(const char *text) {
    uint64_t h = 0xcbf29ce484222645ull;
    for (; *text; text++) h = (h ^ (uint8_t)*text) * 0x100000001b3ull;
    return h;
}

// The pooled string with this hash, 0 if there is none. Like the game, two texts with one hash count as the same.
static uint64_t find_string(uint64_t pool, uint64_t hash) {
    uint64_t nbuckets = R64(pool, POOL_BUCKET_COUNT);
    if (!nbuckets) return 0;
    uint64_t bucket = hash % nbuckets;
    uint64_t before = R64(R64(pool, POOL_BUCKETS), 8 * bucket);  // the node before the bucket's first one
    if (!before) return 0;
    // All nodes are in one list, each bucket's next to each other: another bucket's node is the end of this one
    for (uint64_t node = R64(before, NODE_NEXT); node; node = R64(node, NODE_NEXT)) {
        uint64_t key = R64(node, NODE_KEY);
        if (key == hash) return R64(node, NODE_STRING);
        if (key % nbuckets != bucket) return 0;
    }
    return 0;
}

static void note_rescue(uint64_t string) {
    if (g_total_rescues++ < 20)
        LOG("[stringpool] kept a string another thread was freeing: %s\n", (const char *)(uintptr_t)R64(string, STRING_TEXT));
    for (size_t i = 0; i < g_nrescues; i++)
        if (g_rescues[i].string == string) { g_rescues[i].pending++; return; }
    if (g_nrescues == g_rescues_cap) {
        size_t cap = g_rescues_cap ? 2 * g_rescues_cap : 16;
        Rescue *r = realloc(g_rescues, cap * sizeof *r);
        if (!r) FATAL("[stringpool] out of memory\n");
        g_rescues = r, g_rescues_cap = cap;
    }
    g_rescues[g_nrescues++] = (Rescue){string, 1};
}

// True if this disposal belongs to a rescue, which it uses up
static bool use_rescue(uint64_t string) {
    for (size_t i = 0; i < g_nrescues; i++) {
        if (g_rescues[i].string != string) continue;
        if (!--g_rescues[i].pending) g_rescues[i] = g_rescues[--g_nrescues];
        return true;
    }
    return false;
}

static int lookup_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    pthread_mutex_lock(&g_lock);
    uint64_t string = find_string(c->x[0], text_hash((const char *)(uintptr_t)c->x[1]));
    if (string) {
        // One atomic step: releases don't take g_lock, so the old count must come from the same operation that adds ours
        uint32_t old = atomic_fetch_add((_Atomic uint32_t *)(uintptr_t)(string + STRING_COUNT), 1);
        if (!old) note_rescue(string);
        *(uint64_t *)(uintptr_t)c->x[8] = string;
    } else {
        rt_call_original(c, addr);  // creates it
    }
    pthread_mutex_unlock(&g_lock);
    return 1;
}

static void dispose(Cpu *c, uint64_t addr) {
    if (!g_fix) { rt_call_original(c, addr); return; }
    pthread_mutex_lock(&g_lock);
    if (!use_rescue(c->x[0])) rt_call_original(c, addr);
    pthread_mutex_unlock(&g_lock);
}

// LARECOMP_STRING_TEST: what a second thread does at the worst moment, done here in the same order
static void dispose_with_rescue(Cpu *c, uint64_t addr) {
    uint64_t string = c->x[0], taken = 0;
    Cpu other = *c;  // (runs on the same guest stack, below this call's part of it)
    other.x[0] = R64(POOL_POINTER, 0);
    other.x[1] = R64(string, STRING_TEXT);
    other.x[8] = (uint64_t)(uintptr_t)&taken;
    if (!g_fix || !lookup_hook(&other, POOL_LOOKUP)) rt_call_original(&other, POOL_LOOKUP);  // takes the string: 0 -> 1
    dispose(c, addr);                                                                       // the first thread goes on
    if (atomic_fetch_sub((_Atomic uint32_t *)(uintptr_t)(taken + STRING_COUNT), 1) != 1) return;  // the second is done: 1 -> 0
    other = *c;
    other.x[0] = taken;
    dispose(&other, addr);
}

static int dispose_hook(Cpu *c, uint64_t addr) {
    if (!g_active) return 0;
    if (g_test) dispose_with_rescue(c, addr);
    else dispose(c, addr);
    return 1;
}

// runtime/hle/swsh60.c, before each boot
void stringpool_configure(bool v132) {
    static bool hooked;  // (once is enough: these two are at the same addresses in Sword and Shield)
    g_active = v132;
    if (!v132 || hooked) return;
    const char *fix = getenv("LARECOMP_STRING_FIX"), *test = getenv("LARECOMP_STRING_TEST");
    g_fix = !fix || atoi(fix);
    g_test = test && atoi(test);
    if (!g_fix && !g_test) return;
    hooked = true;
    if (g_fix) rt_register_fnhook_abs(swsh132_addr(POOL_LOOKUP), lookup_hook);
    rt_register_fnhook_abs(swsh132_addr(POOL_DISPOSE), dispose_hook);
    LOG("[stringpool] shared strings: fix %s%s\n", g_fix ? "on" : "off", g_test ? ", test on" : "");
}

// The next boot has a new pool, and a thread stopped inside a hook would have left the lock taken
RT_ON_RESET(stringpool_reset) {
    g_nrescues = 0;
    pthread_mutex_init(&g_lock, NULL);
}
