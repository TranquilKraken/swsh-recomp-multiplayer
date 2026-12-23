// vnet_test.c: the virtual network (runtime/vnet.c) between real processes, without the game.
// tests/runtime/vnet_test.sh builds it and runs the scenarios. Roles:
//   echo   <port> <room> <peers> <lan 0|1> <seconds>    sends every datagram back to who sent it
//   client <port> <room> <peers> <lan 0|1> <players>    waits for that many players, then checks the socket calls
//   alone  <port> <room> <peers> <lan 0|1>              passes when nobody is found in 3 s
//   fuzz                                                damaged and hostile packets, straight into the parser
//   addresses                                           what the settings screen accepts as an address
#include "../../runtime/vnet.c"  // (included: fuzz needs its internal functions)

#include <stdarg.h>

#define GAME_PORT 12345

static bool g_quiet;
void rt_log(const char *fmt, ...) {
    if (g_quiet) return;
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
}
uint64_t plat_now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    g_failures += !ok;
}

static void sleep_ms(int ms) {
    struct timespec t = {ms / 1000, ms % 1000 * 1000000L};
    nanosleep(&t, NULL);
}

static void run_echo(int seconds) {
    int s = vnet_socket();
    vnet_bind(s, GAME_PORT);
    uint64_t end = plat_now_ns() + seconds * 1000000000ull;
    static uint8_t data[VNET_MAX_DATAGRAM];
    while (plat_now_ns() < end) {
        VnetAddr from;
        int n = vnet_recvfrom(s, data, sizeof data, &from, false, 200);
        if (n >= 0) vnet_sendto(s, data, (size_t)n, from);
    }
}

static void *close_soon(void *sock) {
    sleep_ms(200);
    vnet_close(*(int *)sock);
    return NULL;
}

static void check_sockets(int players) {
    static uint8_t out[VNET_MAX_DATAGRAM + 1], in[VNET_MAX_DATAGRAM];
    for (size_t i = 0; i < sizeof out; i++) out[i] = (uint8_t)(i * 7);
    VnetAddr everyone = {vnet_broadcast_ip(), GAME_PORT}, from = {0};
    int s = vnet_socket(), other = vnet_socket();
    check(vnet_bind(s, 5000) == 0 && vnet_bind(other, 5000) == VNET_ADDR_IN_USE, "a port can be bound once");

    check(vnet_sendto(s, "hi", 2, everyone) == 2, "broadcast sent");
    int answers = 0;
    while (vnet_recvfrom(s, in, sizeof in, &from, false, 1000) == 2 && !memcmp(in, "hi", 2)) answers++;
    printf("      %d answers\n", answers);
    check(answers == players, "every player got the broadcast once and answered");

    vnet_sendto(s, out, VNET_MAX_DATAGRAM, from);
    bool ready;
    check(vnet_poll(&s, &ready, 1, 1000) == 1 && ready, "poll reports the answer");
    check(vnet_recvfrom(s, in, 10, NULL, true, 0) == 10, "peek, cut to the buffer");
    check(vnet_recvfrom(s, in, sizeof in, NULL, false, 0) == VNET_MAX_DATAGRAM && !memcmp(in, out, sizeof in),
          "the largest datagram comes back whole after a peek");
    check(vnet_sendto(s, out, VNET_MAX_DATAGRAM + 1, from) == VNET_TOO_BIG, "a larger one is refused");
    check(vnet_recvfrom(s, in, sizeof in, NULL, false, 0) == VNET_WOULD_BLOCK, "an empty queue would block");

    uint64_t t0 = plat_now_ns();
    int n = vnet_recvfrom(s, in, sizeof in, NULL, false, 100);
    double ms = (double)(plat_now_ns() - t0) / 1e6;
    check(n == VNET_WOULD_BLOCK && ms > 80 && ms < 200, "a 100 ms timeout takes about that");

    enum { ROUNDS = 200 };
    t0 = plat_now_ns();
    int back = 0;
    for (int i = 0; i < ROUNDS; i++) {
        vnet_sendto(s, &i, sizeof i, from);
        int echoed = -1;
        back += vnet_recvfrom(s, &echoed, sizeof echoed, NULL, false, 500) == sizeof echoed && echoed == i;
    }
    printf("      round trip %.3f ms\n", (double)(plat_now_ns() - t0) / 1e6 / ROUNDS);
    check(back == ROUNDS, "200 round trips, none lost or out of order");

    pthread_t closer;
    pthread_create(&closer, NULL, close_soon, &s);
    check(vnet_recvfrom(s, in, sizeof in, NULL, false, -1) == VNET_BAD_SOCKET, "closing wakes a waiting reader");
    pthread_join(closer, NULL);
}

static void run_client(int players) {
    for (int i = 0; i < 80 && vnet_peer_count() < players; i++) sleep_ms(100);
    check(vnet_peer_count() == players, "found the expected players");
    if (!g_failures) check_sockets(players);
}

static void run_fuzz(void) {
    g_quiet = true;  // (thousands of players join and leave)
    g_room = room_id("fuzz");
    g_node = 1;
    g_ip = ip_for_node(g_node);
    int s = vnet_socket();
    vnet_bind(s, GAME_PORT);
    struct sockaddr_in from = host_address(INADDR_LOOPBACK, 9);
    static uint8_t packet[2048];
    for (int i = 0; i < 2000000; i++) {
        size_t size = arc4random_uniform(sizeof packet + 1);
        for (size_t k = 0; k < 64; k++) packet[k] = (uint8_t)arc4random();
        // Mostly valid headers, so the damage gets past the first checks
        WireHeader h = {.version = WIRE_VERSION, .type = (uint8_t)arc4random_uniform(5), .room = g_room,
                        .node = arc4random_uniform(40), .dst_ip = g_ip, .dst_port = GAME_PORT};
        memcpy(h.magic, k_magic, 4);
        h.payload_size = (uint16_t)(arc4random_uniform(4) ? size - sizeof h : arc4random());
        if (arc4random_uniform(8)) memcpy(packet, &h, sizeof h);
        // An exact-size copy, so that the address sanitizer sees a read past the end
        uint8_t *exact = malloc(size ? size : 1);
        memcpy(exact, packet, size);
        handle_packet(exact, size, &from);
        free(exact);
        if (i % 100 == 0) while (vnet_recvfrom(s, packet, sizeof packet, NULL, false, 0) >= 0) {}
    }
    check(true, "2 million damaged packets");
}

// What the settings screen accepts as a friend's address
static void run_addresses(void) {
    const char *good[] = {"", "   ", "100.101.102.103", " 192.168.1.20 ", "192.168.1.20:27770", "a-friend.example.net:80",
                          "10.0.0.1, 10.0.0.2:5000,friend-pc"};
    const char *bad[] = {"100.101.102", "100.101.102.300", "1.2.3.4.5", "1.2.3.4.", "0.1.2.3", "12", "1.2.3.4:", "1.2.3.4:0",
                         "1.2.3.4:70000", "1.2.3.4:999999999999", "1.2.3.4:5x", "my pc", "http://1.2.3.4", "1.2.3.4,", ",", ":5",
                         "-pc", "fe80::1", "1.2.3.4;1.2.3.5"};
    char label[96];
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        snprintf(label, sizeof label, "accepts \"%s\"", good[i]);
        check(vnet_peers_valid(good[i]), label);
    }
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        snprintf(label, sizeof label, "refuses \"%s\"", bad[i]);
        check(!vnet_peers_valid(bad[i]), label);
    }
    VnetHostAddresses own = vnet_host_addresses();  // (either may be missing on a PC without a network, or Tailscale)
    check(!own.local[0] || vnet_peers_valid(own.local), "this PC's address is one a friend can enter");
    check(!own.tailscale[0] || !strncmp(own.tailscale, "100.", 4), "a Tailscale address is in Tailscale's range");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 2 && !strcmp(argv[1], "addresses")) { run_addresses(); return g_failures != 0; }
    if (argc == 2 && !strcmp(argv[1], "fuzz")) { run_fuzz(); return g_failures != 0; }
    if (argc < 6) return 2;
    VnetConfig cfg = {.port = (uint16_t)atoi(argv[2]), .room = argv[3], .peers = argv[4], .lan_discovery = atoi(argv[5])};
    if (!vnet_start(&cfg)) return 2;
    int number = argc > 6 ? atoi(argv[6]) : 0;
    if (!strcmp(argv[1], "echo")) run_echo(number);
    else if (!strcmp(argv[1], "client")) run_client(number);
    else { sleep_ms(3000); check(vnet_peer_count() == 0, "nobody found"); }
    vnet_stop();
    return g_failures != 0;
}
