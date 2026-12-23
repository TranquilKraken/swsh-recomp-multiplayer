// The virtual network of runtime/vnet.h.
//
// One background thread owns the receiving side of the real socket. Once a second it says HELLO to everyone it might
// know; a HELLO that comes back makes the sender a peer. A HELLO also lists the sender's own peers, so players who
// share one friend find each other (each then sends to the other, which opens most home routers' ports as well).
// The game's datagrams travel as DATA and wait in the target socket's queue until the game reads them.
//
// Trust: the room name is a filter, not encryption. Whoever knows it can join and is then trusted as a player on the
// same local wireless network would be. Every length from the wire is checked before use.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#ifndef SIO_UDP_CONNRESET  // (missing from MinGW's headers)
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
typedef SOCKET HostSocket;
#define HOST_SOCKET_NONE INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int HostSocket;
#define HOST_SOCKET_NONE (-1)
#define closesocket close
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "rt.h"
#include "vnet.h"

#define WIRE_VERSION 1
#define MAX_PEERS 16
#define MAX_TARGETS 32
#define QUEUE_LENGTH 64
#define HELLO_INTERVAL_NS 1000000000ull
#define ROUTE_STALE_NS 3000000000ull   // no HELLO over the current route for this long: take another one
#define PEER_TIMEOUT_NS 15000000000ull  // long, because loading screens and slow PCs must not end a session
#define RECEIVE_TICK_MS 100             // how often the thread looks up from the socket to do its other work

// ------------------------------------------------------------------ wire format (little-endian)
enum { MSG_HELLO = 1, MSG_BYE = 2, MSG_DATA = 3 };

typedef struct __attribute__((packed)) {
    uint8_t magic[4];
    uint8_t version, type;
    uint16_t payload_size;
    uint64_t room, node;
    uint32_t src_ip, dst_ip;
    uint16_t src_port, dst_port;
} WireHeader;
_Static_assert(sizeof(WireHeader) == 36, "the wire format must not change by accident");

typedef struct __attribute__((packed)) { uint32_t ip; uint16_t port; } WireEndpoint;

static const uint8_t k_magic[4] = {'S', 'W', 'V', 'N'};

// ------------------------------------------------------------------ state (all of it under g_lock)
typedef struct {
    uint64_t node;  // 0: free slot
    uint32_t ip;
    struct sockaddr_in route;
    uint64_t route_seen, last_seen;
} Peer;

typedef struct { VnetAddr from; uint16_t size; uint8_t data[VNET_MAX_DATAGRAM]; } Datagram;

typedef struct {
    bool open;
    uint32_t generation;  // tells a waiting reader that its socket was closed and the slot reused
    uint16_t port;
    int head, count;
    Datagram *queue;      // a ring of QUEUE_LENGTH
} Socket;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_activity = PTHREAD_COND_INITIALIZER;  // data arrived, or a socket closed
static Peer g_peers[MAX_PEERS];
static Socket g_sockets[VNET_MAX_SOCKETS];
static struct sockaddr_in g_targets[MAX_TARGETS];  // where a player may be: the configured peers, then learned ones
static int g_target_count;

// Set by vnet_start before the thread exists, constant until vnet_stop has joined it
static HostSocket g_host = HOST_SOCKET_NONE;
static pthread_t g_thread;
static atomic_bool g_running;
static uint64_t g_room, g_node;
static uint32_t g_ip;
static uint16_t g_base_port;
static bool g_lan_discovery;
static char g_peer_config[512];

// ------------------------------------------------------------------ small helpers
static uint8_t lower(char c) { return (uint8_t)(c >= 'A' && c <= 'Z' ? c + 32 : c); }

// FNV-1a. Friends tell each other the name, so "Leon" and "leon " have to be the same room.
static uint64_t room_id(const char *name) {
    uint64_t h = 0xcbf29ce484222325ull;
    while (*name == ' ') name++;
    size_t n = strlen(name);
    while (n && name[n - 1] == ' ') n--;
    for (size_t i = 0; i < n; i++) h = (h ^ lower(name[i])) * 0x100000001b3ull;
    return h;
}

static struct sockaddr_in host_address(uint32_t ip, uint16_t port) {
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(port);
    return a;
}

static bool same_address(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static bool is_loopback(const struct sockaddr_in *a) { return ntohl(a->sin_addr.s_addr) >> 24 == 127; }

static void format_ip(uint32_t ip, char out[16]) {
    snprintf(out, 16, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}

// The virtual address comes from the random node id, so no one has to hand addresses out. 0 and 255 are avoided:
// games may treat them as network and broadcast addresses.
static uint32_t ip_for_node(uint64_t node) {
    return 10u << 24 | 13u << 16 | (uint32_t)(1 + (node >> 8) % 254) << 8 | (uint32_t)(1 + (node >> 32) % 254);
}

// Waits for g_activity (g_lock held). False once the deadline has passed; deadline NULL waits for ever.
static bool wait_activity(const struct timespec *deadline) {
    if (!deadline) return pthread_cond_wait(&g_activity, &g_lock) == 0;
    return pthread_cond_timedwait(&g_activity, &g_lock, deadline) == 0;
}

static struct timespec deadline_after(int ms) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += ms % 1000 * 1000000L;
    if (t.tv_nsec >= 1000000000L) t.tv_sec++, t.tv_nsec -= 1000000000L;
    return t;
}

// LARECOMP_VNET_TRACE=1: a line per datagram of the game, to see which side stops answering
static void trace(const char *what, VnetAddr from, VnetAddr to, size_t size) {
    static int on = -1;
    if (on < 0) on = getenv("LARECOMP_VNET_TRACE") != NULL;
    if (!on) return;
    char a[16], b[16];
    format_ip(from.ip, a);
    format_ip(to.ip, b);
    LOG("[vnet] %s %s:%u -> %s:%u, %zu bytes\n", what, a, from.port, b, to.port, size);
}

// ------------------------------------------------------------------ sending
static void send_message(uint8_t type, const struct sockaddr_in *to, VnetAddr src, VnetAddr dst, const void *payload,
                         size_t size) {
    uint8_t packet[sizeof(WireHeader) + VNET_MAX_DATAGRAM];
    WireHeader h = {.version = WIRE_VERSION, .type = type, .payload_size = (uint16_t)size, .room = g_room,
                    .node = g_node, .src_ip = src.ip, .dst_ip = dst.ip, .src_port = src.port, .dst_port = dst.port};
    memcpy(h.magic, k_magic, sizeof k_magic);
    memcpy(packet, &h, sizeof h);
    if (size) memcpy(packet + sizeof h, payload, size);
    sendto(g_host, (const char *)packet, (int)(sizeof h + size), 0, (const struct sockaddr *)to, sizeof *to);
}

// The payload is the list of our other peers' real addresses. Loopback ones mean nothing on another PC.
static void send_hello(const struct sockaddr_in *to) {
    WireEndpoint known[MAX_PEERS];
    int n = 0;
    for (int i = 0; i < MAX_PEERS; i++) {
        const Peer *p = &g_peers[i];
        if (!p->node || is_loopback(&p->route) || same_address(&p->route, to)) continue;
        known[n++] = (WireEndpoint){ntohl(p->route.sin_addr.s_addr), ntohs(p->route.sin_port)};
    }
    send_message(MSG_HELLO, to, (VnetAddr){g_ip, 0}, (VnetAddr){0, 0}, known, n * sizeof *known);
}

static void send_hellos(void) {
    for (int i = 0; i < g_target_count; i++) send_hello(&g_targets[i]);
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node) send_hello(&g_peers[i].route);
    if (!g_lan_discovery) return;
    for (int i = 0; i < VNET_PORT_TRIES; i++) {
        struct sockaddr_in lan = host_address(INADDR_BROADCAST, g_base_port + i);
        struct sockaddr_in this_pc = host_address(INADDR_LOOPBACK, g_base_port + i);
        send_hello(&lan);
        send_hello(&this_pc);
    }
}

// ------------------------------------------------------------------ peers
static void add_target(struct sockaddr_in a) {
    for (int i = 0; i < g_target_count; i++)
        if (same_address(&g_targets[i], &a)) return;
    if (g_target_count < MAX_TARGETS) g_targets[g_target_count++] = a;
}

static Peer *find_peer(uint64_t node) {
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node == node) return &g_peers[i];
    return NULL;
}

static void drop_peer(Peer *p, const char *why) {
    char ip[16];
    format_ip(p->ip, ip);
    LOG("[vnet] %s left (%s)\n", ip, why);
    memset(p, 0, sizeof *p);
}

static bool ip_taken(uint32_t ip) {
    if (ip == g_ip) return true;
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node && g_peers[i].ip == ip) return true;
    return false;
}

static Peer *add_peer(const WireHeader *h, const struct sockaddr_in *from) {
    uint32_t ip = ip_for_node(h->node);  // (worked out here rather than taken from the packet)
    if (ip_taken(ip)) {
        LOG("[vnet] a player was refused: same virtual address as another. Restarting one copy picks a new one\n");
        return NULL;
    }
    Peer *p = find_peer(0);
    if (!p) return NULL;
    *p = (Peer){.node = h->node, .ip = ip, .route = *from};
    char text[16];
    format_ip(ip, text);
    LOG("[vnet] %s joined\n", text);
    return p;
}

static void handle_hello(const WireHeader *h, const uint8_t *payload, const struct sockaddr_in *from) {
    uint64_t now = plat_now_ns();
    Peer *p = find_peer(h->node);
    bool is_new = !p;
    if (is_new && !(p = add_peer(h, from))) return;
    // The same player can be reachable several ways (LAN and VPN). Stay on one route while it works.
    if (!same_address(&p->route, from) && now - p->route_seen > ROUTE_STALE_NS) p->route = *from;
    if (same_address(&p->route, from)) p->route_seen = now;
    p->last_seen = now;

    for (size_t at = 0; at + sizeof(WireEndpoint) <= h->payload_size; at += sizeof(WireEndpoint)) {
        WireEndpoint e;
        memcpy(&e, payload + at, sizeof e);
        add_target(host_address(e.ip, e.port));
    }
    if (is_new) send_hello(from);  // (they need not wait for our next round)
}

static void drop_silent_peers(uint64_t now) {
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node && now - g_peers[i].last_seen > PEER_TIMEOUT_NS) drop_peer(&g_peers[i], "no answer");
}

// ------------------------------------------------------------------ delivery to the game's sockets
static void deliver(VnetAddr from, uint16_t to_port, const void *data, size_t size) {
    for (int i = 0; i < VNET_MAX_SOCKETS; i++) {
        Socket *s = &g_sockets[i];
        if (!s->open || !s->port || s->port != to_port) continue;
        if (s->count == QUEUE_LENGTH) return;  // full: the new one is lost, as on a real network
        Datagram *d = &s->queue[(s->head + s->count++) % QUEUE_LENGTH];
        d->from = from;
        d->size = (uint16_t)size;
        memcpy(d->data, data, size);
        pthread_cond_broadcast(&g_activity);
        return;
    }
}

static void handle_packet(const uint8_t *packet, size_t size, const struct sockaddr_in *from) {
    WireHeader h;
    if (size < sizeof h) return;
    memcpy(&h, packet, sizeof h);
    const uint8_t *payload = packet + sizeof h;
    if (memcmp(h.magic, k_magic, sizeof k_magic) || h.version != WIRE_VERSION || h.room != g_room) return;
    if (h.payload_size != size - sizeof h || h.payload_size > VNET_MAX_DATAGRAM) return;
    if (!h.node || h.node == g_node) return;  // (our own broadcast)

    Peer *p = find_peer(h.node);
    switch (h.type) {
    case MSG_HELLO: handle_hello(&h, payload, from); break;
    case MSG_BYE: if (p) drop_peer(p, "closed"); break;
    case MSG_DATA:
        // Known by node id, not by route: the two sides may have settled on different routes to each other.
        if (p && (h.dst_ip == g_ip || h.dst_ip == vnet_broadcast_ip())) {
            VnetAddr src = {p->ip, h.src_port};
            trace("received", src, (VnetAddr){h.dst_ip, h.dst_port}, h.payload_size);
            deliver(src, h.dst_port, payload, h.payload_size);
        }
        break;
    }
}

// ------------------------------------------------------------------ the thread
static void resolve_peer(const char *entry) {
    char host[256], port[8];
    snprintf(port, sizeof port, "%u", g_base_port);
    if (sscanf(entry, " %255[^: ] : %7[0-9]", host, port) < 1) return;
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *found = NULL;
    if (getaddrinfo(host, port, &hints, &found) || !found) {
        LOG("[vnet] couldn't find a player's address: check the peers setting\n");
        return;
    }
    struct sockaddr_in a;
    memcpy(&a, found->ai_addr, sizeof a);
    freeaddrinfo(found);
    pthread_mutex_lock(&g_lock);
    add_target(a);
    pthread_mutex_unlock(&g_lock);
}

// (here rather than in vnet_start: looking a name up can take seconds)
static void resolve_configured_peers(void) {
    char list[sizeof g_peer_config];
    snprintf(list, sizeof list, "%s", g_peer_config);
    char *next = list;
    while (next && atomic_load(&g_running)) {
        char *entry = next;
        next = strchr(entry, ',');
        if (next) *next++ = 0;
        resolve_peer(entry);
    }
}

static void *network_thread(void *unused) {
    (void)unused;
    resolve_configured_peers();
    uint64_t next_hello = 0;
    while (atomic_load(&g_running)) {
        uint64_t now = plat_now_ns();
        if (now >= next_hello) {
            next_hello = now + HELLO_INTERVAL_NS;
            pthread_mutex_lock(&g_lock);
            drop_silent_peers(now);
            send_hellos();
            pthread_mutex_unlock(&g_lock);
        }
        uint8_t packet[2048];
        struct sockaddr_in from;
        socklen_t from_size = sizeof from;
        int n = (int)recvfrom(g_host, (char *)packet, sizeof packet, 0, (struct sockaddr *)&from, &from_size);
        if (n <= 0) continue;  // (RECEIVE_TICK_MS passed)
        pthread_mutex_lock(&g_lock);
        handle_packet(packet, (size_t)n, &from);
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

// ------------------------------------------------------------------ start / stop
static void configure_host_socket(HostSocket s) {
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
#ifdef _WIN32
    DWORD tick = RECEIVE_TICK_MS;
    // Without this, sending to a port nobody has open makes the next receive fail with WSAECONNRESET
    BOOL report_unreachable = FALSE;
    DWORD unused;
    WSAIoctl(s, SIO_UDP_CONNRESET, &report_unreachable, sizeof report_unreachable, NULL, 0, &unused, NULL, NULL);
#else
    struct timeval tick = {0, RECEIVE_TICK_MS * 1000};
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tick, sizeof tick);
}

static HostSocket open_host_socket(uint16_t base_port) {
    HostSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == HOST_SOCKET_NONE) return s;
    for (int i = 0; i < VNET_PORT_TRIES; i++) {
        struct sockaddr_in a = host_address(INADDR_ANY, base_port + i);
        if (bind(s, (struct sockaddr *)&a, sizeof a)) continue;
        configure_host_socket(s);
        LOG("[vnet] listening on UDP port %d\n", base_port + i);
        return s;
    }
    closesocket(s);
    return HOST_SOCKET_NONE;
}

bool vnet_start(const VnetConfig *cfg) {
    if (atomic_load(&g_running)) return true;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return false;
#endif
    g_base_port = cfg->port ? cfg->port : VNET_DEFAULT_PORT;
    g_host = open_host_socket(g_base_port);
    if (g_host == HOST_SOCKET_NONE) {
        LOG("[vnet] no free UDP port from %u on: multiplayer is off\n", g_base_port);
        goto fail;
    }
    g_room = room_id(cfg->room ? cfg->room : "");
    do g_node = (uint64_t)arc4random() << 32 | arc4random(); while (!g_node);
    g_ip = ip_for_node(g_node);
    g_lan_discovery = cfg->lan_discovery;
    snprintf(g_peer_config, sizeof g_peer_config, "%s", cfg->peers ? cfg->peers : "");
    g_target_count = 0;
    memset(g_peers, 0, sizeof g_peers);
    atomic_store(&g_running, true);
    if (!pthread_create(&g_thread, NULL, network_thread, NULL)) return true;
    atomic_store(&g_running, false);
    closesocket(g_host);
    g_host = HOST_SOCKET_NONE;
fail:
#ifdef _WIN32
    WSACleanup();
#endif
    return false;
}

void vnet_stop(void) {
    if (!atomic_exchange(&g_running, false)) return;
    pthread_join(g_thread, NULL);
    for (int i = 0; i < VNET_MAX_SOCKETS; i++) vnet_close(i);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node) send_message(MSG_BYE, &g_peers[i].route, (VnetAddr){g_ip, 0}, (VnetAddr){0, 0}, NULL, 0);
    memset(g_peers, 0, sizeof g_peers);
    closesocket(g_host);
    g_host = HOST_SOCKET_NONE;
    g_ip = 0;
    pthread_mutex_unlock(&g_lock);
#ifdef _WIN32
    WSACleanup();
#endif
}

uint32_t vnet_local_ip(void) { return g_ip; }
uint32_t vnet_broadcast_ip(void) { return g_ip | ~VNET_NETMASK; }

// ------------------------------------------------------------------ for the settings screen
static bool host_name_valid(const char *s, size_t n) {
    if (!n || n > 253 || s[0] == '.' || s[0] == '-') return false;
    bool numeric = true;
    for (size_t i = 0; i < n; i++) {
        bool digit = s[i] >= '0' && s[i] <= '9', letter = lower(s[i]) >= 'a' && lower(s[i]) <= 'z';
        if (!digit && !letter && s[i] != '.' && s[i] != '-') return false;
        numeric = numeric && (digit || s[i] == '.');
    }
    if (!numeric) return true;
    unsigned a, b, c, d;  // only digits and dots: it has to be a whole address
    char text[16], end;
    if (n >= sizeof text) return false;
    memcpy(text, s, n);
    text[n] = 0;
    return sscanf(text, "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &end) == 4 && a && a < 256 && b < 256 && c < 256 && d < 256;
}

static bool peer_valid(const char *s, size_t n) {  // host[:port]
    while (n && *s == ' ') s++, n--;
    while (n && s[n - 1] == ' ') n--;
    const char *colon = memchr(s, ':', n);
    if (!colon) return host_name_valid(s, n);
    size_t digits = n - (size_t)(colon + 1 - s);
    unsigned port = 0;
    for (size_t i = 0; i < digits; i++) {
        if (digits > 5 || colon[1 + i] < '0' || colon[1 + i] > '9') return false;
        port = port * 10 + (unsigned)(colon[1 + i] - '0');
    }
    return port > 0 && port < 65536 && host_name_valid(s, (size_t)(colon - s));
}

bool vnet_peers_valid(const char *peers) {
    if (!peers[strspn(peers, " ")]) return true;  // nobody
    for (;;) {
        size_t n = strcspn(peers, ",");
        if (!peer_valid(peers, n)) return false;
        if (!peers[n]) return true;
        peers += n + 1;
    }
}

// The address this PC would send from to reach `to`. Connecting a UDP socket only picks the route: no packet leaves.
static uint32_t source_address_for(uint32_t to) {
    struct sockaddr_in target = host_address(to, 9), own = {0};
    socklen_t size = sizeof own;
    HostSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == HOST_SOCKET_NONE) return 0;
    if (connect(s, (struct sockaddr *)&target, sizeof target) || getsockname(s, (struct sockaddr *)&own, &size)) own.sin_addr.s_addr = 0;
    closesocket(s);
    return ntohl(own.sin_addr.s_addr);
}

VnetHostAddresses vnet_host_addresses(void) {
    VnetHostAddresses out = {"", ""};
#ifdef _WIN32
    WSADATA wsa;  // (counted by Windows: this doesn't disturb a running network)
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return out;
#endif
    const uint32_t tailscale_dns = 100u << 24 | 100u << 16 | 100u << 8 | 100;  // on every Tailscale network
    const uint32_t internet = 192u << 24 | 0u << 16 | 2u << 8 | 1;             // reserved for documentation: nobody's
    uint32_t vpn = source_address_for(tailscale_dns), local = source_address_for(internet);
    bool is_tailscale = vpn >> 22 == (100u << 24 | 64u << 16) >> 22;           // Tailscale's range is 100.64.0.0/10
    if (is_tailscale) format_ip(vpn, out.tailscale);
    if (local && !(is_tailscale && local == vpn)) format_ip(local, out.local);
#ifdef _WIN32
    WSACleanup();
#endif
    return out;
}

int vnet_peer_count(void) {
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_PEERS; i++) n += g_peers[i].node != 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

bool vnet_has_player(uint32_t ip) {
    pthread_mutex_lock(&g_lock);
    bool found = ip != g_ip && ip_taken(ip);
    pthread_mutex_unlock(&g_lock);
    return found;
}

// ------------------------------------------------------------------ the game's sockets
static Socket *open_socket(int id) {  // (g_lock held)
    return id >= 0 && id < VNET_MAX_SOCKETS && g_sockets[id].open ? &g_sockets[id] : NULL;
}

int vnet_socket(void) {
    int result = VNET_TOO_MANY;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < VNET_MAX_SOCKETS && result < 0; i++) {
        Socket *s = &g_sockets[i];
        if (s->open) continue;
        Datagram *queue = malloc(QUEUE_LENGTH * sizeof *queue);
        if (!queue) break;
        *s = (Socket){.open = true, .generation = s->generation + 1, .queue = queue};
        result = i;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

static bool port_taken(uint16_t port) {
    for (int i = 0; i < VNET_MAX_SOCKETS; i++)
        if (g_sockets[i].open && g_sockets[i].port == port) return true;
    return false;
}

static int bind_locked(Socket *s, uint16_t port) {
    if (!port) {
        port = 49152;  // the first of the ports set aside for this; there are far more than sockets
        while (port_taken(port)) port++;
    } else if (port != s->port && port_taken(port)) return VNET_ADDR_IN_USE;
    s->port = port;
    return 0;
}

int vnet_bind(int sock, uint16_t port) {
    pthread_mutex_lock(&g_lock);
    Socket *s = open_socket(sock);
    int result = s ? bind_locked(s, port) : VNET_BAD_SOCKET;
    pthread_mutex_unlock(&g_lock);
    return result;
}

int vnet_local_port(int sock) {
    pthread_mutex_lock(&g_lock);
    Socket *s = open_socket(sock);
    int result = s ? s->port : VNET_BAD_SOCKET;
    pthread_mutex_unlock(&g_lock);
    return result;
}

int vnet_close(int sock) {
    pthread_mutex_lock(&g_lock);
    Socket *s = open_socket(sock);
    if (s) {
        free(s->queue);
        s->queue = NULL;
        s->open = false;
        pthread_cond_broadcast(&g_activity);  // (its readers return VNET_BAD_SOCKET)
    }
    pthread_mutex_unlock(&g_lock);
    return s ? 0 : VNET_BAD_SOCKET;
}

int vnet_sendto(int sock, const void *data, size_t size, VnetAddr to) {
    if (size > VNET_MAX_DATAGRAM) return VNET_TOO_BIG;
    pthread_mutex_lock(&g_lock);
    Socket *s = open_socket(sock);
    if (!s || !atomic_load(&g_running)) {
        pthread_mutex_unlock(&g_lock);
        return VNET_BAD_SOCKET;
    }
    if (!s->port) bind_locked(s, 0);  // sending from an unbound UDP socket binds it
    VnetAddr from = {g_ip, s->port};
    bool broadcast = to.ip == vnet_broadcast_ip() || to.ip == INADDR_BROADCAST;
    if (broadcast) to.ip = vnet_broadcast_ip();
    trace("sent", from, to, size);
    if (to.ip == g_ip) deliver(from, to.port, data, size);
    for (int i = 0; i < MAX_PEERS; i++)
        if (g_peers[i].node && (broadcast || g_peers[i].ip == to.ip))
            send_message(MSG_DATA, &g_peers[i].route, from, to, data, size);
    pthread_mutex_unlock(&g_lock);
    return (int)size;
}

int vnet_recvfrom(int sock, void *data, size_t size, VnetAddr *from, bool peek, int timeout_ms) {
    struct timespec deadline = deadline_after(timeout_ms > 0 ? timeout_ms : 0);
    int result = VNET_BAD_SOCKET;
    pthread_mutex_lock(&g_lock);
    Socket *s = open_socket(sock);
    uint32_t generation = s ? s->generation : 0;
    while (s && s->open && s->generation == generation) {
        if (s->count) {
            const Datagram *d = &s->queue[s->head];
            result = (int)(d->size < size ? d->size : size);
            memcpy(data, d->data, (size_t)result);
            if (from) *from = d->from;
            if (!peek) s->head = (s->head + 1) % QUEUE_LENGTH, s->count--;
            break;
        }
        if (timeout_ms == 0 || !wait_activity(timeout_ms < 0 ? NULL : &deadline)) {
            result = VNET_WOULD_BLOCK;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

int vnet_poll(const int *socks, bool *ready, int count, int timeout_ms) {
    struct timespec deadline = deadline_after(timeout_ms > 0 ? timeout_ms : 0);
    int n;
    pthread_mutex_lock(&g_lock);
    for (;;) {
        n = 0;
        for (int i = 0; i < count; i++) {
            const Socket *s = open_socket(socks[i]);
            ready[i] = !s || s->count > 0;  // (a closed one must not keep its poller waiting)
            n += ready[i];
        }
        if (n || timeout_ms == 0 || !wait_activity(timeout_ms < 0 ? NULL : &deadline)) break;
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}
