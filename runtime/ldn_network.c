// The local wireless networks of runtime/ldn_network.h.
//
// Messages travel as datagrams on one reserved port of the virtual network:
//   SCAN     anyone -> all       who is hosting?
//   FOUND    host -> asker       my network (LdnNetworkInfo)
//   JOIN     guest -> host       let me in (JoinRequest); repeated until answered
//   REFUSED  host -> guest       no
//   MEMBERS  host -> members     the network as it is now: after every change, and once a second
//   LEAVE    guest -> host       I'm gone
//   CLOSED   host -> members     the network is gone, or you are out of it (a disconnect reason)
//   STILL_IN guest -> host       am I still in? (when MEMBERS stopped coming); CLOSED is the answer if not
// Any datagram can be lost, so none is relied on alone. MEMBERS comes every second: someone on the list who isn't in the
// network answers LEAVE. STILL_IN does the same for a guest whose CLOSED was lost. A JOIN names its attempt, so that a
// player who left and came back isn't taken for one who never left.
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ldn_network.h"
#include "rt.h"
#include "vnet.h"

#define LDN_PORT 1  // (no game binds a port this low)
#define MAX_FOUND 16
#define SCAN_MS 200            // the time hosts get to answer
#define JOIN_RETRY_MS 250
#define JOIN_TRIES 8
#define SYNC_INTERVAL_NS 1000000000ull
#define HOST_QUIET_NS 2500000000ull    // ask whether we are still in
#define HOST_SILENT_NS 10000000000ull
#define NETWORK_TYPE_LDN 2

// ------------------------------------------------------------------ messages
enum { MSG_SCAN = 1, MSG_FOUND, MSG_JOIN, MSG_REFUSED, MSG_MEMBERS, MSG_LEAVE, MSG_CLOSED, MSG_STILL_IN };

typedef struct __attribute__((packed)) {
    uint8_t magic[4];
    uint8_t type, reason;
    uint16_t payload_size;
    uint8_t session[16];
} Message;

typedef struct __attribute__((packed)) {
    uint64_t passphrase;  // a hash: a different game or activity has another
    uint32_t attempt;     // random, the same in every repeat of one JOIN
    char user_name[0x21];
    int16_t communication_version;
} JoinRequest;

static const uint8_t k_magic[4] = {'L', 'D', 'N', '1'};

// ------------------------------------------------------------------ state (under g_lock)
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_answered = PTHREAD_COND_INITIALIZER;  // a join was decided
static LdnState g_state;
static void (*g_changed)(void);
static LdnNetworkInfo g_net;    // hosting, joining or in it
static uint64_t g_passphrase;
static uint32_t g_attempts[LDN_MAX_NODES];  // hosting: the JOIN each member came in with
static uint8_t g_updates[LDN_MAX_NODES];
static LdnDisconnectReason g_reason;
static uint32_t g_host_ip;
static uint64_t g_host_heard;
static enum { JOIN_IDLE, JOIN_WAITING, JOIN_REFUSED } g_join;
static LdnNetworkInfo g_found[MAX_FOUND];
static int g_found_count;

static pthread_t g_thread;
static bool g_thread_running;   // (only the game's own calls start and stop it)
static atomic_bool g_stop;
static int g_sock = -1;

// ------------------------------------------------------------------ helpers
static void notify(void) { if (g_changed) g_changed(); }

static void set_state(LdnState state) {
    if (g_state == state) return;
    g_state = state;
    notify();
}

static bool in_network(void) { return g_state == LDN_ACCESS_POINT_CREATED || g_state == LDN_STATION_CONNECTED; }

static uint64_t passphrase_hash(const LdnSecurityConfig *c) {  // FNV-1a
    uint64_t h = 0xcbf29ce484222325ull;
    size_t n = c->passphrase_size < sizeof c->passphrase ? c->passphrase_size : sizeof c->passphrase;
    for (size_t i = 0; i < n; i++) h = (h ^ c->passphrase[i]) * 0x100000001b3ull;
    return h;
}

static void mac_for_ip(uint32_t ip, uint8_t mac[6]) {
    const uint8_t m[6] = {2, 0, ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255};  // (2: a made-up address)
    memcpy(mac, m, 6);
}

static LdnNode make_node(int id, uint32_t ip, const char *user_name, int16_t version) {
    LdnNode n = {.ip = ip, .id = (int8_t)id, .connected = 1, .communication_version = version};
    mac_for_ip(ip, n.mac);
    memcpy(n.user_name, user_name, sizeof n.user_name - 1);
    return n;
}

static int find_node(const LdnNetworkInfo *net, uint32_t ip) {
    for (int i = 0; i < LDN_MAX_NODES; i++)
        if (net->nodes[i].connected && net->nodes[i].ip == ip) return i;
    return -1;
}

// What another PC sent goes to the game as it is, so its lengths are made safe first.
static void make_safe(LdnNetworkInfo *n) {
    if (n->ssid.size >= sizeof n->ssid.text) n->ssid.size = sizeof n->ssid.text - 1;
    n->ssid.text[sizeof n->ssid.text - 1] = 0;
    if (n->node_count_max > LDN_MAX_NODES) n->node_count_max = LDN_MAX_NODES;
    if (n->advertise_size > LDN_MAX_ADVERTISE) n->advertise_size = LDN_MAX_ADVERTISE;
    n->node_count = 0;
    for (int i = 0; i < LDN_MAX_NODES; i++) {
        LdnNode *node = &n->nodes[i];
        node->id = (int8_t)i;
        node->connected = node->connected != 0;
        node->user_name[sizeof node->user_name - 1] = 0;
        n->node_count += node->connected;
    }
}

static void send_message(uint32_t to, int type, int reason, const uint8_t session[16], const void *payload, size_t size) {
    uint8_t packet[sizeof(Message) + sizeof(LdnNetworkInfo)];
    Message m = {.type = (uint8_t)type, .reason = (uint8_t)reason, .payload_size = (uint16_t)size};
    memcpy(m.magic, k_magic, sizeof k_magic);
    if (session) memcpy(m.session, session, sizeof m.session);
    memcpy(packet, &m, sizeof m);
    if (size) memcpy(packet + sizeof m, payload, size);
    vnet_sendto(g_sock, packet, sizeof m + size, (VnetAddr){to, LDN_PORT});
}

// ------------------------------------------------------------------ hosting
static void send_members(void) {
    for (int i = 1; i < LDN_MAX_NODES; i++)
        if (g_net.nodes[i].connected) send_message(g_net.nodes[i].ip, MSG_MEMBERS, 0, g_net.id.session, &g_net, sizeof g_net);
}

static void host_drop_node(int id, int reason) {
    uint32_t ip = g_net.nodes[id].ip;
    LOG("[ldn] player %d left the network\n", id);
    g_net.nodes[id] = (LdnNode){.id = (int8_t)id};
    g_net.node_count--;
    g_updates[id] |= LDN_NODE_LEFT;
    if (reason) send_message(ip, MSG_CLOSED, reason, g_net.id.session, NULL, 0);
    send_members();
    notify();
}

static void host_close(void) {
    for (int i = 1; i < LDN_MAX_NODES; i++)
        if (g_net.nodes[i].connected) send_message(g_net.nodes[i].ip, MSG_CLOSED, LDN_HOST_CLOSED, g_net.id.session, NULL, 0);
    memset(&g_net, 0, sizeof g_net);
}

static int free_node(void) {
    for (int i = 1; i < g_net.node_count_max; i++)
        if (!g_net.nodes[i].connected) return i;
    return -1;
}

static void host_handle_join(uint32_t from, const JoinRequest *req) {
    int id = find_node(&g_net, from);
    if (id > 0 && g_attempts[id] != req->attempt) {  // they left and came back, and the LEAVE was lost
        host_drop_node(id, 0);
        id = -1;
    }
    if (id < 0) {  // (else they are in already and our answer was lost)
        id = free_node();
        if (id < 0 || g_net.accept_policy == 1 || req->passphrase != g_passphrase) {
            LOG("[ldn] a player was refused (%s)\n", id < 0 ? "the network is full" : g_net.accept_policy == 1 ?
                "the game takes no more players" : "another game or activity");
            send_message(from, MSG_REFUSED, 0, g_net.id.session, NULL, 0);
            return;
        }
        g_net.nodes[id] = make_node(id, from, req->user_name, req->communication_version);
        g_net.node_count++;
        g_attempts[id] = req->attempt;
        g_updates[id] |= LDN_NODE_JOINED;
        LOG("[ldn] player %d joined the network\n", id);
        notify();
    }
    send_members();
}

// ------------------------------------------------------------------ guest
static void guest_out(LdnDisconnectReason why) {
    LOG("[ldn] out of the network (reason %d)\n", why);
    g_reason = why;
    memset(&g_net, 0, sizeof g_net);
    set_state(LDN_STATION);
}

static void note_node_changes(const LdnNetworkInfo *now) {
    for (int i = 0; i < LDN_MAX_NODES; i++) {
        const LdnNode *a = &g_net.nodes[i], *b = &now->nodes[i];
        bool replaced = a->connected && b->connected && a->ip != b->ip;
        if (a->connected && (!b->connected || replaced)) g_updates[i] |= LDN_NODE_LEFT;
        if (b->connected && (!a->connected || replaced)) g_updates[i] |= LDN_NODE_JOINED;
    }
}

static void guest_handle_members(uint32_t from, const LdnNetworkInfo *now) {
    bool ours = from == g_host_ip && !memcmp(now->id.session, g_net.id.session, 16);
    bool listed = find_node(now, vnet_local_ip()) >= 0;
    if (ours && g_state == LDN_STATION_CONNECTED) {
        g_host_heard = plat_now_ns();
        if (!listed) { guest_out(LDN_REMOVED); return; }
        if (!memcmp(&g_net, now, sizeof g_net)) return;
        note_node_changes(now);
        g_net = *now;
        notify();
    } else if (ours && g_state == LDN_STATION && g_join == JOIN_WAITING && listed) {
        g_host_heard = plat_now_ns();
        g_net = *now;
        g_join = JOIN_IDLE;
        LOG("[ldn] joined a network (%d of %d players)\n", now->node_count, now->node_count_max);
        set_state(LDN_STATION_CONNECTED);
        pthread_cond_broadcast(&g_answered);
    } else if (listed) send_message(from, MSG_LEAVE, 0, now->id.session, NULL, 0);
}

static void remember_found(const LdnNetworkInfo *n) {
    int i = 0;
    while (i < g_found_count && memcmp(g_found[i].id.session, n->id.session, 16)) i++;
    if (i == MAX_FOUND) return;
    g_found[i] = *n;
    if (i == g_found_count) g_found_count++;
}

// ------------------------------------------------------------------ the thread
static void handle_message(uint32_t from, const uint8_t *packet, size_t size) {
    Message m;
    if (size < sizeof m) return;
    memcpy(&m, packet, sizeof m);
    const uint8_t *payload = packet + sizeof m;
    if (memcmp(m.magic, k_magic, sizeof k_magic) || m.payload_size != size - sizeof m) return;

    LdnNetworkInfo info;
    bool has_info = m.payload_size == sizeof info;
    if (has_info) {
        memcpy(&info, payload, sizeof info);
        make_safe(&info);
    }
    bool this_session = !memcmp(m.session, g_net.id.session, 16);
    bool hosting = g_state == LDN_ACCESS_POINT_CREATED;
    switch (m.type) {
    case MSG_SCAN:
        if (hosting) send_message(from, MSG_FOUND, 0, g_net.id.session, &g_net, sizeof g_net);
        break;
    case MSG_FOUND: if (has_info) remember_found(&info); break;
    case MSG_JOIN:
        if (m.payload_size != sizeof(JoinRequest)) break;
        if (hosting && this_session) {
            JoinRequest req;
            memcpy(&req, payload, sizeof req);
            host_handle_join(from, &req);
        } else send_message(from, MSG_REFUSED, 0, m.session, NULL, 0);
        break;
    case MSG_REFUSED:
        if (g_join == JOIN_WAITING && this_session && from == g_host_ip) {
            g_join = JOIN_REFUSED;
            pthread_cond_broadcast(&g_answered);
        }
        break;
    case MSG_MEMBERS: if (has_info) guest_handle_members(from, &info); break;
    case MSG_LEAVE: {
        int id = hosting && this_session ? find_node(&g_net, from) : -1;
        if (id > 0) host_drop_node(id, 0);
        break;
    }
    case MSG_STILL_IN:
        if (!hosting || !this_session) send_message(from, MSG_CLOSED, LDN_HOST_CLOSED, m.session, NULL, 0);
        else if (find_node(&g_net, from) < 0) send_message(from, MSG_CLOSED, LDN_REMOVED, m.session, NULL, 0);
        break;
    case MSG_CLOSED:
        if (g_state == LDN_STATION_CONNECTED && this_session && from == g_host_ip)
            guest_out(m.reason == LDN_REMOVED ? LDN_REMOVED : LDN_HOST_CLOSED);
        break;
    }
}

static void once_a_second(uint64_t now) {
    if (g_state == LDN_ACCESS_POINT_CREATED) {
        for (int i = 1; i < LDN_MAX_NODES; i++)
            if (g_net.nodes[i].connected && !vnet_has_player(g_net.nodes[i].ip)) host_drop_node(i, 0);
        send_members();
    } else if (g_state == LDN_STATION_CONNECTED) {
        uint64_t quiet = now - g_host_heard;
        if (quiet > HOST_SILENT_NS) guest_out(LDN_SIGNAL_LOST);
        else if (quiet > HOST_QUIET_NS) send_message(g_host_ip, MSG_STILL_IN, 0, g_net.id.session, NULL, 0);
    }
}

static void *ldn_thread(void *unused) {
    (void)unused;
    uint64_t next = 0;
    while (!atomic_load(&g_stop)) {
        uint8_t packet[VNET_MAX_DATAGRAM];
        VnetAddr from;
        int n = vnet_recvfrom(g_sock, packet, sizeof packet, &from, false, 100);
        if (n < 0 && n != VNET_WOULD_BLOCK) break;  // (the virtual network was stopped)
        pthread_mutex_lock(&g_lock);
        if (n > 0 && from.ip != vnet_local_ip()) handle_message(from.ip, packet, (size_t)n);
        uint64_t now = plat_now_ns();  // (after the message: g_host_heard must not be later than this)
        if (now >= next) {
            next = now + SYNC_INTERVAL_NS;
            once_a_second(now);
        }
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

static bool start_thread(void) {
    if (g_thread_running) return true;
    if (!vnet_local_ip() || (g_sock = vnet_socket()) < 0) return false;
    atomic_store(&g_stop, false);
    if (vnet_bind(g_sock, LDN_PORT) == 0 && !pthread_create(&g_thread, NULL, ldn_thread, NULL)) return g_thread_running = true;
    vnet_close(g_sock);
    return false;
}

// ------------------------------------------------------------------ start, stop, open, close
static void leave_or_close(void) {  // (g_lock held)
    if (g_state == LDN_ACCESS_POINT_CREATED) host_close();
    else if (g_state == LDN_STATION_CONNECTED) send_message(g_host_ip, MSG_LEAVE, 0, g_net.id.session, NULL, 0);
    memset(&g_net, 0, sizeof g_net);
    memset(g_updates, 0, sizeof g_updates);
}

void ldn_initialize(void (*changed)(void)) {
    pthread_mutex_lock(&g_lock);
    g_changed = changed;
    g_reason = LDN_STILL_IN;
    set_state(LDN_INITIALIZED);
    pthread_mutex_unlock(&g_lock);
}

void ldn_finalize(void) {
    pthread_mutex_lock(&g_lock);
    leave_or_close();
    set_state(LDN_NONE);
    g_changed = NULL;
    pthread_mutex_unlock(&g_lock);
}

void ldn_shutdown(void) {
    ldn_finalize();
    if (!g_thread_running) return;
    atomic_store(&g_stop, true);
    pthread_join(g_thread, NULL);
    vnet_close(g_sock);
    g_sock = -1;
    g_thread_running = false;
}

LdnState ldn_state(void) {
    pthread_mutex_lock(&g_lock);
    LdnState s = g_state;
    pthread_mutex_unlock(&g_lock);
    return s;
}

LdnResult ldn_open(LdnState state) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = g_state == LDN_INITIALIZED ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) set_state(state);
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnResult ldn_close(void) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = g_state == LDN_NONE ? LDN_BAD_STATE : LDN_OK;
    if (r == LDN_OK) {
        leave_or_close();
        set_state(LDN_INITIALIZED);
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}

// ------------------------------------------------------------------ the host's calls
static void random_bytes(void *out, size_t size) {
    for (size_t i = 0; i < size; i++) ((uint8_t *)out)[i] = (uint8_t)arc4random();
}

LdnResult ldn_create(const LdnNetworkConfig *net, const LdnSecurityConfig *security, const LdnUserConfig *user) {
    if (net->node_count_max < 1 || net->node_count_max > LDN_MAX_NODES) return LDN_BAD_ARGUMENT;
    if (!start_thread()) return LDN_NO_NETWORK;
    pthread_mutex_lock(&g_lock);
    if (g_state != LDN_ACCESS_POINT) {
        pthread_mutex_unlock(&g_lock);
        return LDN_BAD_STATE;
    }
    LdnNetworkInfo n = {.id.intent = net->intent, .link_level = 3, .network_type = NETWORK_TYPE_LDN,
                        .channel = net->channel ? net->channel : 6,  // (0: the console picks one)
                        .security_mode = security->mode, .accept_policy = g_net.accept_policy,
                        .node_count_max = net->node_count_max, .node_count = 1, .advertise_size = g_net.advertise_size};
    memcpy(n.advertise, g_net.advertise, sizeof n.advertise);  // (set before the network exists)
    random_bytes(n.id.session, sizeof n.id.session);
    random_bytes(n.security_parameter, sizeof n.security_parameter);
    n.ssid.size = 32;
    for (int i = 0; i < 32; i++) n.ssid.text[i] = "0123456789abcdef"[n.id.session[i / 2] >> (i % 2 ? 0 : 4) & 15];
    for (int i = 0; i < LDN_MAX_NODES; i++) n.nodes[i].id = (int8_t)i;
    n.nodes[0] = make_node(0, vnet_local_ip(), user->user_name, net->communication_version);
    memcpy(n.bssid, n.nodes[0].mac, sizeof n.bssid);
    g_net = n;
    g_passphrase = passphrase_hash(security);
    memset(g_updates, 0, sizeof g_updates);
    set_state(LDN_ACCESS_POINT_CREATED);
    pthread_mutex_unlock(&g_lock);
    return LDN_OK;
}

LdnResult ldn_destroy(void) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = g_state == LDN_ACCESS_POINT_CREATED ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) {
        host_close();
        set_state(LDN_ACCESS_POINT);
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}

static bool can_host(void) { return g_state == LDN_ACCESS_POINT || g_state == LDN_ACCESS_POINT_CREATED; }

LdnResult ldn_set_advertise(const void *data, size_t size) {
    if (size > LDN_MAX_ADVERTISE) return LDN_BAD_ARGUMENT;
    pthread_mutex_lock(&g_lock);
    LdnResult r = can_host() ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) {
        memset(g_net.advertise, 0, sizeof g_net.advertise);
        if (size) memcpy(g_net.advertise, data, size);
        g_net.advertise_size = (uint16_t)size;
        if (g_state == LDN_ACCESS_POINT_CREATED) send_members();
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnResult ldn_set_accept_policy(uint8_t policy) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = can_host() ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) g_net.accept_policy = policy;
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnResult ldn_remove_node(uint32_t ip) {
    pthread_mutex_lock(&g_lock);
    int id = g_state == LDN_ACCESS_POINT_CREATED ? find_node(&g_net, ip) : -1;
    if (id > 0) host_drop_node(id, LDN_REMOVED);
    pthread_mutex_unlock(&g_lock);
    return id > 0 ? LDN_OK : LDN_NOT_FOUND;
}

// ------------------------------------------------------------------ the guest's calls
static void sleep_ms(int ms) {
    struct timespec t = {ms / 1000, ms % 1000 * 1000000L};
    nanosleep(&t, NULL);
}

static bool matches(const LdnNetworkInfo *n, const LdnScanFilter *f) {
    if (f->flags & LDN_MATCH_GAME && n->id.intent.local_communication_id != f->id.intent.local_communication_id) return false;
    if (f->flags & LDN_MATCH_SCENE && n->id.intent.scene_id != f->id.intent.scene_id) return false;
    if (f->flags & LDN_MATCH_SESSION && memcmp(n->id.session, f->id.session, 16)) return false;
    if (f->flags & LDN_MATCH_TYPE && !(n->network_type & f->network_type)) return false;
    if (f->flags & LDN_MATCH_SSID && (n->ssid.size != f->ssid.size || memcmp(n->ssid.text, f->ssid.text, n->ssid.size))) return false;
    return true;
}

int ldn_scan(const LdnScanFilter *filter, LdnNetworkInfo *out, int max) {
    if (ldn_state() == LDN_NONE || !start_thread()) return 0;
    pthread_mutex_lock(&g_lock);
    g_found_count = 0;
    send_message(vnet_broadcast_ip(), MSG_SCAN, 0, NULL, NULL, 0);
    pthread_mutex_unlock(&g_lock);
    sleep_ms(SCAN_MS);
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_found_count && n < max; i++)
        if (matches(&g_found[i], filter)) out[n++] = g_found[i];
    pthread_mutex_unlock(&g_lock);
    return n;
}

static void wait_for_answer(int ms) {  // (g_lock held)
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += ms * 1000000L;
    if (t.tv_nsec >= 1000000000L) t.tv_sec++, t.tv_nsec -= 1000000000L;
    while (g_join == JOIN_WAITING && pthread_cond_timedwait(&g_answered, &g_lock, &t) == 0) {}
}

LdnResult ldn_connect(const LdnNetworkInfo *network, const LdnSecurityConfig *security, const LdnUserConfig *user,
                      int16_t communication_version) {
    if (!start_thread()) return LDN_NO_NETWORK;
    JoinRequest req = {.passphrase = passphrase_hash(security), .attempt = arc4random(), .communication_version = communication_version};
    memcpy(req.user_name, user->user_name, sizeof req.user_name - 1);
    pthread_mutex_lock(&g_lock);
    if (g_state != LDN_STATION || g_join == JOIN_WAITING) {
        pthread_mutex_unlock(&g_lock);
        return LDN_BAD_STATE;
    }
    g_net = *network;
    g_host_ip = network->nodes[0].ip;
    g_reason = LDN_STILL_IN;
    memset(g_updates, 0, sizeof g_updates);
    g_join = JOIN_WAITING;
    for (int i = 0; i < JOIN_TRIES && g_join == JOIN_WAITING && g_state == LDN_STATION; i++) {
        send_message(g_host_ip, MSG_JOIN, 0, network->id.session, &req, sizeof req);
        wait_for_answer(JOIN_RETRY_MS);
    }
    LdnResult r = g_state == LDN_STATION_CONNECTED ? LDN_OK : g_join == JOIN_REFUSED ? LDN_REFUSED : LDN_TIMEOUT;
    g_join = JOIN_IDLE;
    if (r != LDN_OK) memset(&g_net, 0, sizeof g_net);
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnResult ldn_disconnect(void) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = g_state == LDN_STATION_CONNECTED ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) {
        leave_or_close();
        g_reason = LDN_LEFT;
        set_state(LDN_STATION);
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnDisconnectReason ldn_disconnect_reason(void) {
    pthread_mutex_lock(&g_lock);
    LdnDisconnectReason r = g_reason;
    pthread_mutex_unlock(&g_lock);
    return r;
}

LdnResult ldn_get_network(LdnNetworkInfo *out, uint8_t *updates) {
    pthread_mutex_lock(&g_lock);
    LdnResult r = in_network() ? LDN_OK : LDN_BAD_STATE;
    if (r == LDN_OK) {
        *out = g_net;
        if (updates) {
            memcpy(updates, g_updates, sizeof g_updates);
            memset(g_updates, 0, sizeof g_updates);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}
