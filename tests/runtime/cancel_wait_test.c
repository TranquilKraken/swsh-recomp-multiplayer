// Tests for the waits in runtime/kernel.c when a CancelSynchronization is still pending. The SDK's WaitAny can leave one
// behind (a job that finishes while the wait is being set up). The console keeps it for the thread's next
// WaitSynchronization; here it once ended whichever wait came next, and the SDK aborted with svcBreak 0xec01 when that
// was a wait for a heap lock.
#include "../../runtime/kernel.c"

#include <stdio.h>

// ------------------------------------------------------------------ the rest of the runtime, which no wait here reaches
Module g_modules[4];
int g_nmodules;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_log_flush(void) {}
void rt_fatal_trace(void) { abort(); }
void rt_fault_report(const char *what, uint64_t fault, uint64_t pc, uint64_t lr) { (void)what; (void)fault; (void)pc; (void)lr; abort(); }
bool rt_fault_watch(uint64_t fault, uint64_t pc) { (void)fault; (void)pc; return false; }
const char *rt_host_fn_name(uint64_t pc, uint64_t *offset) { (void)pc; (void)offset; return NULL; }
void crash_handler_install(void) {}
void sampler_start(void) {}
void fs_dump_recent(void) {}
uint32_t vi_vsync_handle(void) { return 0; }
void guest_call(Cpu *c, uint64_t addr) { (void)c; (void)addr; abort(); }
void *hle_alloc(uint64_t size) { return calloc(1, size); }
uint32_t ipc_connect_named_port(const char *name) { (void)name; abort(); }
int ipc_handle_request(Cpu *c, uint32_t handle) { (void)c; (void)handle; abort(); }
int SDL_GetNumLogicalCPUCores(void) { return 8; }
bool SDL_ShowSimpleMessageBox(SDL_MessageBoxFlags flags, const char *title, const char *message, SDL_Window *window) {
    (void)flags; (void)title; (void)message; (void)window;  // (runtime/platform/linux.c, when it crashes)
    return true;
}

static int g_failures_seen;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_failures_seen += !ok;
}

// ------------------------------------------------------------------ guest threads, played by host threads
enum { SVC_WAIT_SYNC = 0x18, SVC_CANCEL_SYNC = 0x19, SVC_LOCK = 0x1A, SVC_UNLOCK = 0x1B, SVC_WAIT_KEY = 0x1C,
       SVC_SIGNAL_KEY = 0x1D, SVC_WAIT_ADDRESS = 0x34, SVC_SIGNAL_ADDRESS = 0x35 };
#define MS 1000000ll
#define ADDR(p) ((uint64_t)(uintptr_t)(p))

static KThread *become_guest_thread(void) {
    KThread *t = thread_new(0, 0, 0x1000, 44, 0);
    t->handle = kernel_new_handle(&t->obj);
    return t_cur = t;
}
static uint32_t svc(uint32_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    Cpu *cpu = &t_cur->cpu;
    cpu->x[0] = a; cpu->x[1] = b; cpu->x[2] = c; cpu->x[3] = d;
    svc_impl(cpu, number, 0);
    return (uint32_t)cpu->x[0];
}

static uint32_t g_event_word, g_mutex, g_key;
static uint32_t g_never_signaled[1];
static KThread *g_waiter;

// Each helper lets the waiter fall asleep first, then ends its wait the ordinary way.
static void nap(void) { struct timespec s = {0, 50 * MS}; nanosleep(&s, NULL); }
static void *signal_event(void *arg) { (void)arg; become_guest_thread(); nap(); svc(SVC_SIGNAL_ADDRESS, ADDR(&g_event_word), ARB_SIGNAL, 0, 1); return NULL; }
static void *signal_key(void *arg) { (void)arg; become_guest_thread(); nap(); svc(SVC_SIGNAL_KEY, ADDR(&g_key), 1, 0, 0); return NULL; }
static void *cancel_then_signal_event(void *arg) {
    (void)arg;
    become_guest_thread();
    nap();
    svc(SVC_CANCEL_SYNC, g_waiter->handle, 0, 0, 0);
    nap();
    svc(SVC_SIGNAL_ADDRESS, ADDR(&g_event_word), ARB_SIGNAL, 0, 1);
    return NULL;
}
static _Atomic bool g_owner_ready;
static void *own_mutex_for_a_while(void *arg) {
    (void)arg;
    g_mutex = become_guest_thread()->handle;
    g_owner_ready = true;
    nap();
    svc(SVC_UNLOCK, ADDR(&g_mutex), 0, 0, 0);
    return NULL;
}

static void cancel_waiter(void) { svc(SVC_CANCEL_SYNC, g_waiter->handle, 0, 0, 0); }
static uint32_t wait_event(int64_t timeout) { return svc(SVC_WAIT_ADDRESS, ADDR(&g_event_word), ARB_WAIT_EQ, 1, (uint64_t)timeout); }
static uint32_t multi_wait(void) { return svc(SVC_WAIT_SYNC, 0, ADDR(g_never_signaled), 1, 20 * MS); }
// The pending cancel must still reach the next multi-wait, and only that one.
static void check_cancel_kept(void) {
    check(multi_wait() == R_CANCELLED, "  the next multi-wait gets the cancel");
    check(multi_wait() == R_TIMEOUT, "  and the one after it doesn't");
}

int main(void) {
    pthread_t other;
    uint32_t writable;
    g_waiter = become_guest_thread();
    kernel_create_event_pair(&writable, &g_never_signaled[0]);
    g_event_word = 1;

    cancel_waiter();
    pthread_create(&other, NULL, signal_event, NULL);
    check(wait_event(-1) == R_OK, "a light event wait after a cancel ends when it is signaled");
    pthread_join(other, NULL);
    check_cancel_kept();

    pthread_create(&other, NULL, cancel_then_signal_event, NULL);
    check(wait_event(-1) == R_OK, "a cancel during a light event wait doesn't end it");
    pthread_join(other, NULL);
    check_cancel_kept();

    cancel_waiter();
    check(wait_event(20 * MS) == R_TIMEOUT, "a light event wait after a cancel still times out");
    check_cancel_kept();

    cancel_waiter();
    g_mutex = g_waiter->handle;
    pthread_create(&other, NULL, signal_key, NULL);
    check(svc(SVC_WAIT_KEY, ADDR(&g_mutex), ADDR(&g_key), g_waiter->handle, (uint64_t)-1) == R_OK && g_mutex == g_waiter->handle,
          "a condition variable wait after a cancel ends when it is signaled, holding the mutex");
    pthread_join(other, NULL);
    check_cancel_kept();

    cancel_waiter();
    pthread_create(&other, NULL, own_mutex_for_a_while, NULL);
    while (!g_owner_ready) nanosleep(&(struct timespec){0, MS}, NULL);
    uint32_t owner = g_mutex;
    g_mutex = owner | WAITERS_BIT;  // (as the SDK marks it before it asks the kernel)
    check(svc(SVC_LOCK, owner, ADDR(&g_mutex), g_waiter->handle, 0) == R_OK && (g_mutex & ~WAITERS_BIT) == g_waiter->handle,
          "a mutex wait after a cancel ends holding the mutex");
    pthread_join(other, NULL);
    check_cancel_kept();

    printf("%d failures\n", g_failures_seen);
    return g_failures_seen != 0;
}
