// Tests for the local wireless networks (runtime/ldn_network.c). Each player is a process of its own, as in real play.
//   ldn_test host <port> [lossy]    hosts for 2 players and checks what it sees of the guest
//   ldn_test guest <port> [lossy]   finds the host, joins, and checks every way out of a network
//   ldn_test fuzz                    damaged messages from another PC, in every state
// Both of the first two run at once with the same port (the second takes the next free one); vnet_test.sh starts them.
#include "../../runtime/vnet.h"
static int lossy_sendto(int sock, const void *data, size_t size, VnetAddr to);
static bool g_lossy;
#define vnet_sendto lossy_sendto
#include "../../runtime/ldn_network.c"
#undef vnet_sendto

#include <stdarg.h>
#include <stdio.h>

// The first message of each kind that is needed to join, leave or close gets lost, as can happen on a real network.
static int lossy_sendto(int sock, const void *data, size_t size, VnetAddr to) {
    static bool lost[16];
    int type = ((const Message *)data)->type;
    bool can_lose = type == MSG_JOIN || type == MSG_MEMBERS || type == MSG_LEAVE || type == MSG_CLOSED;
    if (g_lossy && can_lose && !lost[type]) { lost[type] = true; return (int)size; }
    return vnet_sendto(sock, data, size, to);
}

uint64_t plat_now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

void rt_log(const char *fmt, ...) {  // LDN_TEST_LOG=1 shows the runtime's own log, with the time in ms
    if (!getenv("LDN_TEST_LOG")) return;
    va_list args;
    va_start(args, fmt);
    printf("     %6llu ", (unsigned long long)(plat_now_ns() / 1000000 % 1000000));
    vprintf(fmt, args);
    va_end(args);
}

static int g_failures;
static void check(bool ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    fflush(stdout);
    g_failures += !ok;
}

static atomic_int g_changes;
static void changed(void) { atomic_fetch_add(&g_changes, 1); }

#define WAIT_FOR(condition, ms) ({ \
    int left_ = (ms); \
    while (!(condition) && left_ > 0) { sleep_ms(20); left_ -= 20; } \
    (condition); })

static const LdnSecurityConfig k_security = {.mode = 2, .passphrase_size = 16, .passphrase = "a shared secret"};
static const LdnSecurityConfig k_other_security = {.mode = 2, .passphrase_size = 16, .passphrase = "another secret!"};
static const LdnUserConfig k_guest_user = {.user_name = "Guest"}, k_host_user = {.user_name = "Host"};
#define GAME 0x0100abf008968000ull

static int members(void) {
    LdnNetworkInfo n;
    return ldn_get_network(&n, NULL) == LDN_OK ? n.node_count : 0;
}

static LdnNetworkConfig config(uint16_t scene) {
    return (LdnNetworkConfig){.intent = {.local_communication_id = GAME, .scene_id = scene}, .node_count_max = 2,
                              .communication_version = 7};
}

// ------------------------------------------------------------------ the host
// Scenes tell the guest which part of the test the host is in.
static void host_scene(uint16_t scene) {
    LdnNetworkConfig c = config(scene);
    check(ldn_create(&c, &k_security, &k_host_user) == LDN_OK, "host: makes a network");
}

static void run_host(void) {
    LdnNetworkInfo n;
    uint8_t updates[LDN_MAX_NODES];
    check(ldn_create(&(LdnNetworkConfig){.node_count_max = 2}, &k_security, &k_host_user) == LDN_BAD_STATE,
          "host: refuses a network before it opens as a host");
    ldn_open(LDN_ACCESS_POINT);
    check(ldn_set_advertise("hello", 5) == LDN_OK, "host: takes advertise data before the network exists");
    host_scene(1);
    check(ldn_get_network(&n, NULL) == LDN_OK && n.node_count == 1 && n.advertise_size == 5 && !memcmp(n.advertise, "hello", 5),
          "host: is alone, and advertises");

    check(WAIT_FOR(members() == 2, 15000), "host: the guest joins");
    ldn_get_network(&n, updates);
    check(!strcmp(n.nodes[1].user_name, "Guest") && n.nodes[1].communication_version == 7, "host: sees who it is");
    check(updates[1] == LDN_NODE_JOINED, "host: is told that a player joined");
    ldn_get_network(&n, updates);
    check(updates[1] == 0, "host: is told once");
    check(atomic_load(&g_changes) >= 3, "host: the change event fires");
    ldn_set_advertise("changed", 7);

    int gone = 0;
    check(WAIT_FOR((ldn_get_network(&n, updates), gone |= updates[1], gone & LDN_NODE_LEFT), 25000), "host: the guest leaves");
    check(WAIT_FOR((ldn_get_network(&n, updates), gone |= updates[1], gone & LDN_NODE_JOINED), 15000) && members() == 2,
          "host: the guest comes back");
    check(ldn_remove_node(n.nodes[1].ip) == LDN_OK && members() == 1, "host: removes the guest");
    check(WAIT_FOR(members() == 2, 15000), "host: the guest comes back again");
    sleep_ms(500);
    check(ldn_destroy() == LDN_OK && ldn_state() == LDN_ACCESS_POINT, "host: closes the network");

    ldn_set_accept_policy(1);
    host_scene(2);
    sleep_ms(3000);
    check(members() == 1, "host: nobody joins a closed door");
}

// ------------------------------------------------------------------ the guest
static bool find(uint16_t scene, LdnNetworkInfo *out) {
    LdnScanFilter f = {.id.intent = {.local_communication_id = GAME, .scene_id = scene}, .flags = LDN_MATCH_GAME | LDN_MATCH_SCENE};
    for (int i = 0; i < 50; i++)
        if (ldn_scan(&f, out, 1) == 1) return true;
    return false;
}

static LdnResult join(const LdnNetworkInfo *n, const LdnSecurityConfig *s) { return ldn_connect(n, s, &k_guest_user, 7); }

static void run_guest(void) {
    LdnNetworkInfo host, n;
    ldn_open(LDN_STATION);
    check(find(1, &host), "guest: finds the host");
    check(!strcmp(host.nodes[0].user_name, "Host") && host.advertise_size == 5, "guest: sees the host's name and data");
    LdnScanFilter other = {.id.intent.local_communication_id = 1, .flags = LDN_MATCH_GAME};
    check(ldn_scan(&other, &n, 1) == 0, "guest: another game's scan finds nothing");
    check(join(&host, &k_other_security) == LDN_REFUSED, "guest: the wrong secret is refused");

    check(join(&host, &k_security) == LDN_OK && ldn_state() == LDN_STATION_CONNECTED, "guest: joins");
    check(ldn_get_network(&n, NULL) == LDN_OK && n.node_count == 2 && n.nodes[1].ip == vnet_local_ip(), "guest: is on the list");
    check(WAIT_FOR(ldn_get_network(&n, NULL) == LDN_OK && n.advertise_size == 7, 3000), "guest: hears the host's new data");
    // Longer than HOST_SILENT_NS: a quiet network must hold
    sleep_ms((int)(HOST_SILENT_NS / 1000000) + 1500);
    check(ldn_state() == LDN_STATION_CONNECTED, "guest: still in after the time a lost host is given");

    check(ldn_disconnect() == LDN_OK && ldn_disconnect_reason() == LDN_LEFT && ldn_state() == LDN_STATION, "guest: leaves");
    sleep_ms(500);
    check(join(&host, &k_security) == LDN_OK, "guest: joins again");
    check(WAIT_FOR(ldn_state() == LDN_STATION, 8000) && ldn_disconnect_reason() == LDN_REMOVED, "guest: notices being removed");
    sleep_ms(300);
    check(join(&host, &k_security) == LDN_OK, "guest: joins once more");
    check(WAIT_FOR(ldn_state() == LDN_STATION, 5000) && ldn_disconnect_reason() == LDN_HOST_CLOSED, "guest: notices the host closing");
    check(ldn_get_network(&n, NULL) == LDN_BAD_STATE, "guest: has no network then");

    check(find(2, &host), "guest: finds the new network");
    check(join(&host, &k_security) == LDN_REFUSED, "guest: is refused when no more players are taken");
}

// ------------------------------------------------------------------ damaged messages
static bool sane(const LdnNetworkInfo *n) {
    bool ok = n->node_count <= LDN_MAX_NODES && n->node_count_max <= LDN_MAX_NODES && n->advertise_size <= LDN_MAX_ADVERTISE &&
              n->ssid.size < sizeof n->ssid.text;
    int count = 0;
    for (int i = 0; i < LDN_MAX_NODES; i++) {
        count += n->nodes[i].connected;
        ok = ok && memchr(n->nodes[i].user_name, 0, sizeof n->nodes[i].user_name);
    }
    return ok && count == n->node_count;
}

static int run_fuzz(void) {
    static const size_t k_sizes[] = {0, sizeof(JoinRequest), sizeof(LdnNetworkInfo), 7, 1400};
    const LdnState k_states[] = {LDN_ACCESS_POINT_CREATED, LDN_STATION, LDN_STATION_CONNECTED};
    bool all_sane = true;
    srand(1);
    ldn_initialize(changed);
    for (int i = 0; i < 300000; i++) {
        uint8_t packet[1500];
        for (size_t b = 0; b < sizeof packet; b++) packet[b] = (uint8_t)rand();
        size_t payload = k_sizes[rand() % 5];
        Message m = {.type = (uint8_t)(rand() % 10), .reason = (uint8_t)rand(), .payload_size = (uint16_t)(payload + (rand() % 20 == 0))};
        memcpy(m.magic, k_magic, 4);
        if (i % 50 == 0) {  // a fresh state, with a network of its own
            memset(&g_net, 0, sizeof g_net);
            g_net.node_count = 1, g_net.node_count_max = LDN_MAX_NODES;
            g_net.nodes[0] = make_node(0, 5, k_host_user.user_name, 1);
            g_state = k_states[rand() % 3];
            g_join = g_state == LDN_STATION ? JOIN_WAITING : JOIN_IDLE;
            g_host_ip = 5;
        }
        // (the session stays zero in half of them, so that they concern our network)
        if (rand() % 2) memcpy(m.session, packet, 16); else if (payload == sizeof(LdnNetworkInfo)) memset(packet + sizeof m, 0, 0x20);
        if (payload == sizeof(JoinRequest)) memcpy(packet + sizeof m, &g_passphrase, 8);
        memcpy(packet, &m, sizeof m);
        handle_message(5 + (uint32_t)(rand() % 12), packet, rand() % 20 ? sizeof m + payload : (size_t)(rand() % 60));
        all_sane = all_sane && sane(&g_net);
        for (int k = 0; k < g_found_count; k++) all_sane = all_sane && sane(&g_found[k]);
    }
    check(all_sane && g_found_count == MAX_FOUND, "300,000 damaged messages leave only valid data for the game");
    return g_failures != 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "fuzz")) return run_fuzz();
    if (argc < 3) return 2;
    VnetConfig c = {.room = "ldn-test", .peers = "", .port = (uint16_t)atoi(argv[2]), .lan_discovery = true};
    if (!vnet_start(&c)) return 2;
    g_lossy = argc > 3;
    ldn_initialize(changed);
    if (!strcmp(argv[1], "host")) run_host(); else run_guest();
    ldn_shutdown();
    check(ldn_state() == LDN_NONE, "shuts down");
    vnet_stop();
    return g_failures != 0;
}
