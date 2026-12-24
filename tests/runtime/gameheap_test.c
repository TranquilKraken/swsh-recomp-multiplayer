// Tests for runtime/hle/gameheap.c, with a stand-in for the game's heap: it hands out memory until its capacity is used,
// then asks its backup heap.
// gameheap_test: the fix on.   gameheap_test nofix: the fix off, a full model heap must stay without a backup.
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/hle/gameheap.c"

volatile int g_fnhook, g_fnprof;
static _Atomic int g_logged;
void rt_log(const char *fmt, ...) { (void)fmt; g_logged++; }
void rt_log_flush(void) {}
void rt_fatal_trace(void) { abort(); }

static int g_registered;
void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr)) {
    g_registered += (addr == HEAP_ALLOCATE && fn == allocate_hook) || (addr == HEAP_INIT && fn == init_hook);
}

static int g_failures_seen;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_failures_seen += !ok;
}

// ------------------------------------------------------------------ the stand-in heap, laid out as the game's
typedef struct { uint8_t pad0[0x20]; uint64_t backup; uint8_t pad1[0x30]; uint64_t start, capacity; uint8_t pad2[0x18]; uint64_t used; } Heap;
_Static_assert(offsetof(Heap, backup) == HEAP_BACKUP && offsetof(Heap, start) == HEAP_START, "heap");
_Static_assert(offsetof(Heap, capacity) == HEAP_CAPACITY && offsetof(Heap, used) == HEAP_USED, "heap");

#define MEMORY 0x1234000ull
void rt_call_original(Cpu *c, uint64_t addr) {
    Heap *h = (Heap *)(uintptr_t)c->x[0];
    uint64_t size = c->x[1];
    bool fits = size && h->used + size <= h->capacity;
    if (fits) h->used += size;
    c->x[0] = fits ? MEMORY : 0;
    if (!fits && h->backup) {
        c->x[0] = h->backup, c->x[1] = size;
        if (!allocate_hook(c, addr)) rt_call_original(c, addr);  // (entered as any function is: through its hook)
    }
    c->x[1] = c->x[30] = 0xdead;  // (a real call leaves nothing in them to rely on)
}

static uint64_t allocate(Heap *h, uint64_t size) {
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)h, c.x[1] = size, c.x[2] = 8, c.x[30] = 0x70005dd7bcull;
    if (!allocate_hook(&c, HEAP_ALLOCATE)) return 1;  // (left to the game)
    return c.x[0];
}

// The game making a heap: what init_hook leaves as its backup is what the game's own code would store
static uint64_t backup_given(Heap *h, uint64_t maker, uint64_t backup) {
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)h, c.x[3] = backup, c.x[30] = maker;
    check(init_hook(&c, HEAP_INIT) == 0 && c.x[0] == (uint64_t)(uintptr_t)h, "making a heap is left to the game");
    return c.x[3];
}

static const char *described(void) {
    static char text[256];
    gameheap_describe(text, sizeof text);
    return text;
}

static void *fail_often(void *heap) {
    for (int i = 0; i < 10000; i++) allocate(heap, 1 << 30);
    return NULL;
}

// A model heap inside the screens' heap, as in the game
static void test_backup(bool fix) {
    static struct { Heap screens; uint8_t before[64]; Heap model; uint8_t after[64]; } m;
    static Heap elsewhere;
    uint64_t screens = (uint64_t)(uintptr_t)&m.screens;
    m.screens.start = (uint64_t)(uintptr_t)m.before, m.screens.capacity = 87 << 20, m.screens.used = 47 << 20;
    m.model.capacity = 27 << 19;

    check(backup_given(&m.model, MAKES_MODEL_HEAP, 0) == 0, "no backup before the screens' heap exists");
    check(backup_given(&m.screens, MAKES_SCREENS_HEAP, 0) == 0, "the screens' heap itself gets none");
    check(backup_given(&m.model, 0x7001612ef4ull, 0) == 0, "nor does any other heap");
    check(backup_given(&m.model, MAKES_MODEL_HEAP, 0x1234) == 0x1234, "a backup the game chose is kept");
    uint64_t given = backup_given(&m.model, MAKES_MODEL_HEAP, 0);
    check(given == (fix ? screens : 0), fix ? "the model heap gets the screens' heap" : "the fix off: no backup");
    if (!fix) return;
    m.screens.capacity = 16;  // (`model` is now past its end)
    check(backup_given(&m.model, MAKES_MODEL_HEAP, 0) == 0, "a heap outside of it gets none");
    check(backup_given(&elsewhere, MAKES_MODEL_HEAP, 0) == 0, "nor does one somewhere else");
    m.screens.capacity = 87 << 20;

    m.model.backup = given;
    check(allocate(&m.model, 13 << 20) == MEMORY && m.screens.used == 47 << 20, "the backup isn't touched while there is room");
    check(allocate(&m.model, 6 << 20) == MEMORY && m.screens.used == 53 << 20, "a full model heap borrows");
    check(!strcmp(described(), "no game heap ran out"), "and that is no failure");
    check(allocate(&m.model, 40 << 20) == 0, "both full: NULL as before");
    check(strstr(described(), "13.0 of 13.5 MB used, the backup heap too (1 in all)") != NULL, "noted once, for the model heap");
    gameheap_reset();
    check(backup_given(&m.model, MAKES_MODEL_HEAP, 0) == 0, "a new boot forgets the old screens' heap");
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "nofix")) {
        putenv("LARECOMP_HEAP_FIX=0");
        gameheap_configure(true);
        test_backup(false);
        return g_failures_seen != 0;
    }
    Heap h = {.capacity = 27 << 19};  // 13.5 MB, the Pokemon screen's

    gameheap_configure(false);
    check(allocate(&h, 16) == 1 && !g_registered, "another version of the game is left alone");
    check(strstr(described(), "not watched") != NULL, "and the report says it isn't watched");

    gameheap_configure(true);
    gameheap_configure(true);  // a second boot
    check(g_registered == 2, "the two hooks are registered once");
    check(allocate(&h, 13 << 20) == MEMORY && h.used == 13 << 20, "memory that fits is handed out as before");
    check(allocate(&h, 0) == 0 && !strcmp(described(), "no game heap ran out"), "0 bytes is not a failure");

    check(allocate(&h, 29400 + (1 << 19)) == 0, "a full heap still answers NULL");
    check(strstr(described(), "553688 bytes asked for by 70005dd7bc, 13.0 of 13.5 MB used (1 in all)") != NULL,
          "the report has the size, the caller and the heap");
    check(strstr(described(), "ran out 0.0 s before this") != NULL, "and how long ago");

    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, fail_often, &h);
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    check(strstr(described(), "(40001 in all)") != NULL, "failures on several threads are all counted");
    check(g_logged == MAX_LOGGED, "the log gets the first ones only");

    gameheap_reset();
    check(!strcmp(described(), "no game heap ran out"), "a new boot starts afresh");
    test_backup(true);
    return g_failures_seen != 0;
}
