// Tests for destroying textures, programs and memory pools without waiting for the render thread (runtime/nvn/objects.c, vulkan/renderthread.c), with
// a stand-in renderer whose command lists can be held, as a list held up by the display is.
// A "list" here is one look at texture-pool slot 0: it notes which texture it would have drawn.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static void test_free(void *p);
#define free test_free  // (to see when a program goes)
#include "../../runtime/nvn/objects.c"
#include "../../runtime/nvn/vulkan/renderthread.c"
#undef free

static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fflush(stdout);
    g_failures += !ok;
}
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void nap(int ms) { struct timespec t = {0, ms * 1000000l}; nanosleep(&t, NULL); }

// ------------------------------------------------------------------ the stand-in renderer
static void *_Atomic watched;  // the program a list draws with
static atomic_int watched_freed, freed_before_list;
static void test_free(void *p) {
    if (p && p == watched) watched_freed = 1;
    free(p);
}
static atomic_int held, destroyed;
static NvnTexEntry slots[4];
static NvnDescPool pool = {.count = 4, .entries = slots};
static uint32_t drawn[4096];  // the width of the texture each list saw (0: none)
void backend_execute(uint64_t handle) {
    while (held) nap(1);
    if (watched_freed) freed_before_list = 1;
    NvnTexture *t = slots[0].tex;
    drawn[handle % 4096] = t ? t->width : 0;
}
void backend_texture_destroyed(NvnTexture *t) { t->backend = NULL; t->width = 0xDEAD; destroyed++; }
// The rest of the port, as far as these two files call it.
volatile int g_rt_unwind;
Settings g_settings = {.render_thread = 1};
void rt_log(const char *fmt, ...) { (void)fmt; }
void backend_init(void) {}
void backend_present(NvnTexture *t) { (void)t; }
void backend_pool_written(uint64_t addr, uint64_t size) { (void)addr, (void)size; }
uint64_t backend_dirty_seq(void) { return 0; }
void backend_set_dirty_limit(uint64_t seq) { (void)seq; }
void renderer_sync(void) {}
void renderer_flush(void) {}
uint64_t renderer_fence_seq(void) { return 0; }
void renderer_wait_seq(uint64_t seq) { (void)seq; }
uint64_t renderer_present_count(void) { return 0; }
void renderer_stage_seen(uint64_t hash, uint64_t code, uint32_t off, uint32_t size) { (void)hash, (void)code, (void)off, (void)size; }
void renderer_stage_set(uint64_t code) { (void)code; }
void crash_handler_install(void) {}
void sampler_add_thread(void) {}
void input_frame(uint64_t n) { (void)n; }
void fnprof_frame(uint64_t n) { (void)n; }
void reboot_test_frame(uint64_t n) { (void)n; }
bool fps60_enabled(void) { return false; }
bool fps60_world(void) { return false; }
void fps60_present(void) {}
int swsh60_interval(int asked) { return asked; }
uint64_t plat_now_ns(void) { return 0; }
void plat_sleep_until_ns(uint64_t t) { (void)t; }

// ------------------------------------------------------------------ the game's side
typedef struct { uint64_t words[24]; } Guest;  // NVNtexture / NVNtextureBuilder
static void create(Guest *tex, uint32_t width) {
    Guest b = {0};
    uint32_t *f = (uint32_t *)&b;
    f[0xC / 4] = 1, f[0x10 / 4] = width, f[0x14 / 4] = 4, f[0x18 / 4] = 1, f[0x1C / 4] = 1, f[0x20 / 4] = 0x25;
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)tex, c.x[1] = (uint64_t)(uintptr_t)&b;
    hle_nvnTextureInitialize(&c);
}
static void destroy(Guest *tex) { Cpu c = {0}; c.x[0] = (uint64_t)(uintptr_t)tex; hle_nvnTextureFinalize(&c); }
static void put_in_slot(Guest *tex) {
    static uint64_t guest_pool[8];
    *(void **)guest_pool = &pool;
    SET_HOST((uint64_t)(uintptr_t)guest_pool, &pool);
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)guest_pool, c.x[2] = (uint64_t)(uintptr_t)tex;
    hle_nvnTexturePoolRegisterTexture(&c);
}

int main(void) {
    g_texture_pools[0] = &pool;
    Guest a = {0}, b = {0};
    static Guest many[600];

    create(&a, 100);
    put_in_slot(&a);
    held = 1;
    rt_submit(1);
    double t0 = now_ms();
    destroy(&a);
    check(now_ms() - t0 < 50, "destroying a texture doesn't wait for a held render thread");
    check(destroyed == 0, "a list queued before still has its texture");
    create(&a, 200);  // the bigger version, in the same object and never registered again
    rt_submit(2);
    held = 0;
    rt_drain();
    check(drawn[1] == 100, "the list queued before draws the old texture");
    check(drawn[2] == 200, "the list queued after draws the new texture");
    check(destroyed == 1, "the old texture is destroyed once");

    create(&b, 300);
    held = 1;
    rt_submit(3);
    destroy(&a);
    put_in_slot(&b);  // the slot goes to another texture before the old one's end has run
    held = 0;
    rt_drain();
    check(slots[0].tex && slots[0].tex->width == 300, "a late end leaves a slot given to another texture alone");

    for (int i = 0; i < 600; i++) create(&many[i], 16);
    int before = destroyed;
    held = 1;
    rt_submit(4);
    t0 = now_ms();
    for (int i = 0; i < 600; i++) destroy(&many[i]);
    double took = now_ms() - t0;
    held = 0;
    rt_drain();
    check(took < 200, "600 textures destroyed in a row don't wait either");
    check(destroyed - before == 600, "and all of them are destroyed");

    // A compute program: 0x30 bytes that aren't a graphics shader's header, and its control section.
    static uint32_t code[64], control[0x800 / 4];
    control[0x748 / 4] = 8, control[0x74C / 4] = 4, control[0x750 / 4] = 2;
    uint64_t shader[2] = {(uint64_t)(uintptr_t)code, (uint64_t)(uintptr_t)control};
    Guest prog = {0};
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)&prog;
    hle_nvnProgramInitialize(&c);
    c.x[0] = (uint64_t)(uintptr_t)&prog, c.x[1] = 1, c.x[2] = (uint64_t)(uintptr_t)shader;
    hle_nvnProgramSetShaders(&c);
    memset(control, 0xDD, sizeof control);  // (the game reuses it)
    const uint32_t *g = HOST(NvnProgram, (uint64_t)(uintptr_t)&prog)->stages[5].group_size;
    check(g[0] == 8 && g[1] == 4 && g[2] == 2, "a compute program keeps its group size when the game reuses that memory");
    watched = HOST(void, (uint64_t)(uintptr_t)&prog);
    held = 1;
    rt_submit(5);
    t0 = now_ms();
    c.x[0] = (uint64_t)(uintptr_t)&prog;
    hle_nvnProgramFinalize(&c);
    check(now_ms() - t0 < 50 && !watched_freed, "destroying a program doesn't wait, and a list queued before still has it");
    held = 0;
    rt_drain();
    check(watched_freed && !freed_before_list, "the program goes once that list has run");
    watched = NULL, watched_freed = 0;

    Guest mem = {0}, builder = {0};
    c.x[0] = (uint64_t)(uintptr_t)&mem, c.x[1] = (uint64_t)(uintptr_t)&builder;
    hle_nvnMemoryPoolInitialize(&c);
    held = 1;
    rt_submit(6);
    t0 = now_ms();
    c.x[0] = (uint64_t)(uintptr_t)&mem;
    hle_nvnMemoryPoolFinalize(&c);
    check(now_ms() - t0 < 50, "destroying a memory pool doesn't wait");
    held = 0;
    rt_drain();

    int wrong = 0;
    destroy(&b);
    create(&a, 1);
    put_in_slot(&a);
    for (uint32_t i = 0; i < 3000; i++) {  // (slots, lists and ends interleaved with the render thread running freely)
        rt_submit(i + 8);
        destroy(&a);
        create(&a, i + 2);
    }
    rt_drain();
    for (uint32_t i = 0; i < 3000; i++) wrong += drawn[i + 8] != i + 1;
    check(wrong == 0, "3,000 replacements: every list drew the texture of its time");
    printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures != 0;
}
