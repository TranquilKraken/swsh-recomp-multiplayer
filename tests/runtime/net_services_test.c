// net_services_test.c: the game-facing network services (runtime/services/bsd.c, network.c) without the game: requests
// are built as the game's sdk builds them. Built and run by tests/runtime/vnet_test.sh.
#include "../../runtime/services/bsd.c"
#include "../../runtime/services/network.c"

#include <stdarg.h>
#include <time.h>

// ---- the parts of the runtime the services call
pthread_mutex_t g_klock = PTHREAD_MUTEX_INITIALIZER;
volatile int g_rt_unwind;
static KEvent g_events[64];
static uint32_t g_event_count;
KEvent *kernel_create_event_pair(uint32_t *w, uint32_t *r) {
    *w = *r = g_event_count;
    return &g_events[g_event_count++];
}
void kernel_signal(KObject *o) { o->signaled = true; }
Service *service_new(const char *name, ServiceHandler h, void *state) {
    Service *s = calloc(1, sizeof *s);
    *s = (Service){.name = name, .handler = h, .state = state};
    return s;
}
void ipc_return_object(IpcResp *resp, Service *s) { resp->objects[resp->nobjects++] = s; }
void rt_log(const char *fmt, ...) { (void)fmt; }
uint64_t plat_now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

// ---- helpers
static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failures += !ok;
}
static IpcBuf buf(const void *p, size_t n) { return (IpcBuf){(uint64_t)(uintptr_t)p, n}; }

typedef struct { int32_t result, error; uint32_t extra; } Reply;
static Reply call(uint32_t cmd, const int32_t args[3], IpcBuf in0, IpcBuf in1, IpcBuf out0, IpcBuf out1) {
    IpcReq req = {.cmd = cmd, .data = (const uint8_t *)args, .data_size = 12, .a = {in0, in1}, .na = 2, .b = {out0, out1}, .nb = 2};
    IpcResp resp = {0};
    bsd_u(NULL, &req, &resp);
    Reply r;
    memcpy(&r, resp.data, sizeof r);
    return r;
}
#define ARGS(...) (const int32_t[3]){__VA_ARGS__}
#define NONE ((IpcBuf){0})

static double g_started;
static double now_ms(void) { return (double)plat_now_ns() / 1e6; }
static void timer(void) { g_started = now_ms(); }
static bool took(double lo, double hi) { double ms = now_ms() - g_started; return ms >= lo && ms <= hi; }

static SockAddrIn address(uint32_t ip, uint16_t port) {
    SockAddrIn a = {0};
    IpcBuf b = buf(&a, sizeof a);
    write_address(&b, (VnetAddr){ip, port});
    return a;
}

static void test_offline(void) {
    check(call(2, ARGS(2, 2, 0), NONE, NONE, NONE, NONE).error == ERR_NET_DOWN, "multiplayer off: no sockets");
    check(call(9, ARGS(-1, 0), NONE, NONE, NONE, NONE).result == 1, "multiplayer off: a receive answers one byte, as before");
}

static uint32_t request_state(Service *request) {
    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    request->handler(request, &req, &resp);
    return *(uint32_t *)resp.data;
}

static void test_network_request(bool lan, bool expect_accepted, const char *what) {
    IpcReq req = {.cmd = 4};
    IpcResp resp = {0};
    nifm_general(NULL, &req, &resp);
    Service *request = resp.objects[0];
    uint8_t option = lan ? 1 : 4;
    IpcReq events = {.cmd = 2}, confirm = {.cmd = 11, .data = &option}, submit = {.cmd = 4}, result = {.cmd = 1}, cancel = {.cmd = 3};
    IpcResp r[5] = {0};
    request->handler(request, &events, &r[0]);
    KEvent *changed = &g_events[r[0].copy_handles[0]];
    request->handler(request, &confirm, &r[1]);
    changed->signaled = false;
    request->handler(request, &submit, &r[2]);
    request->handler(request, &result, &r[3]);
    check(changed->signaled && (request_state(request) == REQUEST_ACCEPTED) == expect_accepted &&
          (r[3].result == 0) == expect_accepted, what);
    request->handler(request, &cancel, &r[4]);
    check(request_state(request) == REQUEST_FREE, "... and cancelled");
    request->on_close(request);
}

static void test_ip_config(void) {
    IpcReq req = {.cmd = 15};
    IpcResp resp = {0};
    nifm_general(NULL, &req, &resp);
    uint32_t ip = vnet_local_ip();
    uint8_t expect[8] = {ip >> 24, ip >> 16, ip >> 8, ip, 255, 255, 0, 0};
    check(resp.data_size == 0x16 && !memcmp(resp.data + 1, expect, 8), "address and mask");
}

static void test_sockets(void) {
    check(call(2, ARGS(2, 1, 6), NONE, NONE, NONE, NONE).error == ERR_NET_DOWN, "TCP is refused");
    int a = call(2, ARGS(2, 2, 17), NONE, NONE, NONE, NONE).result, b = call(2, ARGS(2, 2, 17), NONE, NONE, NONE, NONE).result;
    check(a > 0 && b > 0 && a != b, "two UDP sockets");
    SockAddrIn any = address(0, 30000), elsewhere = address(0x08080808, 30001);
    check(call(13, ARGS(b), buf(&elsewhere, 16), NONE, NONE, NONE).error == ERR_ADDR_UNAVAILABLE, "someone else's address can't be bound");
    check(call(13, ARGS(b), buf(&any, 16), NONE, NONE, NONE).error == 0, "bind");
    check(call(13, ARGS(a), buf(&any, 16), NONE, NONE, NONE).error == ERR_ADDR_IN_USE, "bind to a used port");
    SockAddrIn name = {0};
    Reply r = call(16, ARGS(b), NONE, NONE, buf(&name, 16), NONE);
    SockAddrIn mine = address(vnet_local_ip(), 30000);
    check(r.extra == 16 && !memcmp(&name, &mine, 16), "getsockname");

    char data[32] = {0};
    PollFd fds[3] = {{b, POLL_IN, 0}, {-1, POLL_IN, 0}, {b, POLL_IN, 99}}, answer[3];
    timer();
    r = call(6, ARGS(1, 150), buf(fds, 8), NONE, buf(answer, 8), NONE);
    check(r.result == 0 && answer[0].revents == 0 && took(130, 260), "poll times out after 150 ms");
    check(call(11, ARGS(a, 0), buf("hello", 5), buf(&mine, 16), NONE, NONE).result == 5, "sendto");
    r = call(6, ARGS(3, -1), buf(fds, 24), NONE, buf(answer, 24), NONE);
    check(r.result == 2 && answer[0].revents == POLL_IN && answer[1].revents == 0 && answer[2].revents == POLL_IN, "poll finds data, skips -1");
    fds[0] = (PollFd){a, POLL_IN | POLL_OUT, 0};
    fds[1] = (PollFd){77, POLL_IN, 0};
    timer();
    r = call(6, ARGS(2, -1), buf(fds, 16), NONE, buf(answer, 16), NONE);
    check(r.result == 2 && answer[0].revents == POLL_OUT && answer[1].revents == POLL_INVALID && took(0, 50), "poll: writable, bad descriptor");

    SockAddrIn from = {0};
    r = call(9, ARGS(b, 0), NONE, NONE, buf(data, sizeof data), buf(&from, 16));
    check(r.result == 5 && r.extra == 16 && !memcmp(data, "hello", 5) && !memcmp(from.ip, mine.ip, 4) && from.port[0] == 0xC0, "recvfrom, with the sender");
    check(call(9, ARGS(b, MSG_DONTWAIT_), NONE, NONE, buf(data, 32), NONE).error == ERR_WOULD_BLOCK, "recvfrom without waiting");
    TimeVal t = {0, 120000};
    call(21, ARGS(b, LEVEL_SOCKET, OPT_RECEIVE_TIMEOUT), buf(&t, sizeof t), NONE, NONE, NONE);
    timer();
    check(call(9, ARGS(b, 0), NONE, NONE, buf(data, 32), NONE).error == ERR_WOULD_BLOCK && took(100, 220), "the receive timeout option (120 ms)");
    call(20, ARGS(b, FCNTL_SET_FLAGS, FLAG_NONBLOCK), NONE, NONE, NONE, NONE);
    check(call(20, ARGS(b, FCNTL_GET_FLAGS), NONE, NONE, NONE, NONE).result == FLAG_NONBLOCK, "non-blocking flag kept");
    timer();
    check(call(9, ARGS(b, 0), NONE, NONE, buf(data, 32), NONE).error == ERR_WOULD_BLOCK && took(0, 50), "non-blocking recvfrom");
    check(call(26, ARGS(b), NONE, NONE, NONE, NONE).error == 0 && call(26, ARGS(b), NONE, NONE, NONE, NONE).error == ERR_BAD_SOCKET, "close, once");
    check(call(9, ARGS(b, 0), NONE, NONE, buf(data, 32), NONE).error == ERR_BAD_SOCKET, "a closed socket is refused");
    check(call(9, ARGS(9999, 0), NONE, NONE, buf(data, 32), NONE).error == ERR_BAD_SOCKET, "a made-up descriptor is refused");
    check(call(14, ARGS(a), NONE, NONE, NONE, NONE).error == ERR_UNSUPPORTED, "an unsupported command says so");
    g_rt_unwind = 1;
    timer();
    call(9, ARGS(a, 0), NONE, NONE, buf(data, 32), NONE);
    check(took(0, 200), "a game being shut down isn't kept waiting");
    g_rt_unwind = 0;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    test_offline();
    test_network_request(true, false, "multiplayer off: a LAN request fails");
    if (!vnet_start(&(VnetConfig){.room = "services", .port = 28600})) return 2;
    test_network_request(true, true, "a LAN request is accepted");
    test_network_request(false, false, "an internet request still fails");
    test_ip_config();
    test_sockets();
    vnet_stop();
    return g_failures != 0;
}
