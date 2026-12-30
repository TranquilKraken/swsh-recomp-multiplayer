// Tests for runtime/hle/stringpool.c, with a stand-in for the game's string pool that has the game's race: the count is
// dropped without the lock, and dispose frees without looking at the count again.
// stringpool_test: the fix on, everything must pass.   stringpool_test nofix: the fix off, the race must show.
// Freed strings are kept and marked instead of given back, so that a late use is seen and never crashes the test.
#include <sched.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../../runtime/hle/stringpool.c"

uint64_t swsh132_addr(uint64_t sword132) { return sword132; }  // (as in Sword)

volatile int g_fnhook, g_fnprof;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_log_flush(void) {}
void rt_fatal_trace(void) { abort(); }
void rt_register_fnhook_abs(uint64_t addr, int (*fn)(Cpu *c, uint64_t addr)) { (void)addr, (void)fn; }

static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_failures += !ok;
}

// ------------------------------------------------------------------ the stand-in pool, laid out as the game's
#define NBUCKETS 3  // (few, so that strings share buckets)
typedef struct Node { struct Node *next; uint64_t hash, key, string; } Node;
typedef struct { uint8_t pad[0x68]; Node **buckets; uint64_t nbuckets; Node *first; } Pool;
typedef struct { uint64_t freed; uint8_t pad[0x48]; _Atomic uint32_t count; uint64_t hash; const char *text; } String;
_Static_assert(offsetof(Pool, buckets) == POOL_BUCKETS && offsetof(Pool, nbuckets) == POOL_BUCKET_COUNT, "pool");
_Static_assert(offsetof(Node, key) == NODE_KEY && offsetof(Node, string) == NODE_STRING, "node");
_Static_assert(offsetof(String, count) == STRING_COUNT && offsetof(String, text) == STRING_TEXT, "string");

static Node *g_buckets[NBUCKETS];
static Pool g_pool = {.buckets = g_buckets, .nbuckets = NBUCKETS};
static pthread_mutex_t g_game_lock = PTHREAD_MUTEX_INITIALIZER;  // the game's own
static _Atomic int g_created, g_freed, g_bad;  // g_bad: a freed string used, or one freed twice

// The list and the buckets are rebuilt after every change: slow, but plainly right
static void rebuild(void) {
    static Node head;
    Node *all = g_pool.first, **tail = &head.next;
    memset(g_buckets, 0, sizeof g_buckets);
    head.next = NULL;
    Node *last = &head;
    for (uint64_t b = 0; b < NBUCKETS; b++)
        for (Node **p = &all; *p;) {
            Node *n = *p;
            if (n->key % NBUCKETS != b) { p = &n->next; continue; }
            *p = n->next, n->next = NULL;
            if (!g_buckets[b]) g_buckets[b] = last;
            *tail = n, tail = &n->next, last = n;
        }
    g_pool.first = head.next;
}

static void game_lookup(Cpu *c) {
    const char *text = (const char *)(uintptr_t)c->x[1];
    uint64_t h = text_hash(text);
    pthread_mutex_lock(&g_game_lock);
    Node *n = g_pool.first;
    while (n && n->key != h) n = n->next;
    if (!n) {
        String *s = calloc(1, sizeof *s);
        s->hash = h, s->text = text;
        n = calloc(1, sizeof *n);
        *n = (Node){g_pool.first, h, h, (uint64_t)(uintptr_t)s};
        g_pool.first = n;
        rebuild();
        g_created++;
    }
    atomic_fetch_add(&((String *)(uintptr_t)n->string)->count, 1);
    *(uint64_t *)(uintptr_t)c->x[8] = n->string;
    pthread_mutex_unlock(&g_game_lock);
}

static void game_dispose(Cpu *c) {
    String *s = (String *)(uintptr_t)c->x[0];
    pthread_mutex_lock(&g_game_lock);
    if (s->freed) g_bad++;
    for (Node **p = &g_pool.first; *p; p = &(*p)->next)
        if ((*p)->string == c->x[0]) { *p = (*p)->next; break; }
    rebuild();
    if (!s->freed) g_freed++;
    s->freed = 1;
    pthread_mutex_unlock(&g_game_lock);
}

void rt_call_original(Cpu *c, uint64_t addr) { addr == POOL_LOOKUP ? game_lookup(c) : game_dispose(c); }

// ------------------------------------------------------------------ calls as the game makes them
static String *take(const char *text) {
    uint64_t out = 0;
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)&g_pool, c.x[1] = (uint64_t)(uintptr_t)text, c.x[8] = (uint64_t)(uintptr_t)&out;
    if (!g_fix || !lookup_hook(&c, POOL_LOOKUP)) game_lookup(&c);
    return (String *)(uintptr_t)out;
}
static bool drop_count(String *s) { return atomic_fetch_sub(&s->count, 1) == 1; }  // true: dispose is due
static void drop_last(String *s) {
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)s;
    if (!dispose_hook(&c, POOL_DISPOSE)) game_dispose(&c);
}

// ------------------------------------------------------------------ the race, step by step
static void test_steps(void) {
    String *a = take("one");
    check(take("one") == a && a->count == 2, "the same text gives the same string");
    drop_count(a);
    check(drop_count(a), "the last reference is dropped");
    String *b = take("one");  // rescued before the dispose
    check(b == a, "the string is still found");
    drop_last(a);
    check(!b->freed, "a rescued string is not freed");
    check(drop_count(b), "it is dropped again");
    drop_last(b);
    check(b->freed && g_nrescues == 0, "then it is freed");

    a = take("two");  // rescued and dropped twice: three disposals on their way at once
    drop_count(a), take("two"), drop_count(a), take("two"), drop_count(a);
    drop_last(a), drop_last(a);
    check(!a->freed, "earlier disposals don't free");
    drop_last(a);
    check(a->freed && !g_bad && g_nrescues == 0, "the last one frees, once");
    check(take("two") != a, "the text then gets a new string");
    a = take("two"), drop_count(a), drop_count(a), drop_last(a);

    static const char *k_many[] = {"a", "b", "c", "d", "e", "f", "g", "h"};
    String *s[8];
    for (int i = 0; i < 8; i++) s[i] = take(k_many[i]);
    bool found = true;
    for (int i = 0; i < 8; i++) found &= find_string((uint64_t)(uintptr_t)&g_pool, text_hash(k_many[i])) == (uint64_t)(uintptr_t)s[i];
    check(found, "strings that share a bucket are all found");
    check(!find_string((uint64_t)(uintptr_t)&g_pool, text_hash("missing")), "a missing one is not");
    for (int i = 0; i < 8; i++) drop_count(s[i]), drop_last(s[i]);
}

// ------------------------------------------------------------------ the race, with real threads
#define NTHREADS 8
#define ROUNDS 200000
static void *worker(void *arg) {
    static const char *k_texts[] = {"data:/bin/battle/waza/model/anm/", "data:/bin/a/", "data:/bin/b/"};
    uint32_t seed = (uint32_t)(uintptr_t)arg * 2654435761u + 1;
    for (int i = 0; i < ROUNDS; i++) {
        seed = seed * 1664525u + 1013904223u;
        String *s = take(k_texts[(seed >> 16) % 3]);
        if (s->freed) g_bad++;
        if (seed >> 30 == 0) sched_yield();
        if (s->freed) g_bad++;
        if (drop_count(s)) {
            if ((seed >> 28 & 3) == 0) sched_yield();  // between the two steps
            drop_last(s);
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    bool nofix = argc > 1 && !strcmp(argv[1], "nofix");
    g_active = true;
    g_fix = !nofix;
    if (!nofix) test_steps();
    pthread_t t[NTHREADS];
    for (uintptr_t i = 0; i < NTHREADS; i++) pthread_create(&t[i], NULL, worker, (void *)i);
    for (int i = 0; i < NTHREADS; i++) pthread_join(t[i], NULL);
    printf("threads: %d strings made, %d freed, %llu rescued, %d bad uses\n", g_created, g_freed, (unsigned long long)g_total_rescues, g_bad);
    if (nofix) check(g_bad > 0, "without the fix, the race shows");
    else {
        check(!g_bad, "no string is used after it was freed, or freed twice");
        check(g_created == g_freed && !g_pool.first && !g_nrescues, "every string is freed in the end");
        check(g_total_rescues > 100, "the race did come up");
    }
    return g_failures != 0;
}
