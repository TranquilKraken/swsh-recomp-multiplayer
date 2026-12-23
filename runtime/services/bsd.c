// bsd:u, the game's sockets, on the virtual network (runtime/vnet.h).
//
// Only UDP exists here: it is all the game's LAN and local modes use. Everything else is refused with "the network is
// down", as is every new socket while multiplayer is off, so nothing the game does can reach the real internet.
//
// Command numbers and shapes: switchbrew "Sockets services", checked against the sdk's own client (nn::socket::detail:
// each call's place in the IClient interface). A reply starts with the result and the error number, 0 for none. Error
// numbers are Linux's; option names, message flags and address structures are FreeBSD's.
#include <stdatomic.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"
#include "../vnet.h"

enum {  // Linux errno values
    ERR_BAD_SOCKET = 9, ERR_WOULD_BLOCK = 11, ERR_INVALID = 22, ERR_TOO_MANY = 24, ERR_TOO_BIG = 90,
    ERR_UNSUPPORTED = 95, ERR_ADDR_IN_USE = 98, ERR_ADDR_UNAVAILABLE = 99, ERR_NET_DOWN = 100, ERR_NOT_CONNECTED = 107,
};
enum { FAMILY_INET = 2, TYPE_DATAGRAM = 2, TYPE_MASK = 0xFF };
enum { MSG_PEEK_ = 0x2, MSG_DONTWAIT_ = 0x80 };  // (the host's headers have their own names for these)
enum { FCNTL_GET_FLAGS = 3, FCNTL_SET_FLAGS = 4, FLAG_NONBLOCK = 0x800 };
enum { LEVEL_SOCKET = 0xFFFF, OPT_SEND_BUFFER = 0x1001, OPT_RECEIVE_BUFFER = 0x1002, OPT_RECEIVE_TIMEOUT = 0x1006,
       OPT_ERROR = 0x1007, OPT_TYPE = 0x1008 };
enum { POLL_IN = 0x1, POLL_OUT = 0x4, POLL_INVALID = 0x20, POLL_READ_NORMAL = 0x40, POLL_WRITABLE = POLL_OUT };

typedef struct { uint8_t size, family, port[2], ip[4], zero[8]; } SockAddrIn;  // port and ip in network byte order
typedef struct { int32_t fd; int16_t events, revents; } PollFd;
typedef struct { int64_t sec, usec; } TimeVal;

// A game descriptor is the vnet socket id plus one: 0 would read as "no socket" to careless code.
#define FD_TO_SOCK(fd) ((fd) - 1)
typedef struct { atomic_bool nonblocking; atomic_int receive_timeout_ms; } SocketOptions;  // timeout 0: none
static SocketOptions g_options[VNET_MAX_SOCKETS];

RT_ON_RESET(bsd_reset) {
    for (int i = 0; i < VNET_MAX_SOCKETS; i++) vnet_close(i);
}

// ------------------------------------------------------------------ replies
static void reply(IpcResp *resp, int32_t result, int32_t error) {
    OUT(int32_t, 0) = error ? -1 : result;
    OUT(int32_t, 4) = error;
    resp_size(resp, 8);
}

static int error_from_vnet(int result) {
    switch (result) {
    case VNET_WOULD_BLOCK: return ERR_WOULD_BLOCK;
    case VNET_ADDR_IN_USE: return ERR_ADDR_IN_USE;
    case VNET_TOO_MANY: return ERR_TOO_MANY;
    case VNET_TOO_BIG: return ERR_TOO_BIG;
    default: return ERR_BAD_SOCKET;
    }
}

static void reply_vnet(IpcResp *resp, int result) {
    if (result < 0) reply(resp, -1, error_from_vnet(result));
    else reply(resp, result, 0);
}

// ------------------------------------------------------------------ addresses
static bool read_address(const IpcBuf *b, VnetAddr *out) {
    SockAddrIn a;
    if (!b || b->size < sizeof a) return false;
    memcpy(&a, (const void *)(uintptr_t)b->addr, sizeof a);
    if (a.family != FAMILY_INET) return false;
    out->ip = (uint32_t)a.ip[0] << 24 | (uint32_t)a.ip[1] << 16 | (uint32_t)a.ip[2] << 8 | a.ip[3];
    out->port = (uint16_t)(a.port[0] << 8 | a.port[1]);
    return true;
}

// Returns the size of a whole address: the game is told that even when its buffer was smaller.
static uint32_t write_address(const IpcBuf *b, VnetAddr v) {
    SockAddrIn a = {sizeof a, FAMILY_INET, {v.port >> 8, v.port & 255},
                    {v.ip >> 24, v.ip >> 16 & 255, v.ip >> 8 & 255, v.ip & 255}, {0}};
    if (b && b->size) memcpy((void *)(uintptr_t)b->addr, &a, b->size < sizeof a ? b->size : sizeof a);
    return sizeof a;
}

// ------------------------------------------------------------------ waiting
// Long waits are cut into slices, so that a waiting game thread notices the game being shut down (g_rt_unwind).
#define WAIT_SLICE_MS 100

static int next_slice(int remaining_ms) {
    return remaining_ms < 0 || remaining_ms > WAIT_SLICE_MS ? WAIT_SLICE_MS : remaining_ms;
}

static int receive(int sock, void *data, size_t size, VnetAddr *from, bool peek, int timeout_ms) {
    for (;;) {
        int slice = next_slice(timeout_ms);
        int n = vnet_recvfrom(sock, data, size, from, peek, slice);
        if (n != VNET_WOULD_BLOCK || g_rt_unwind) return n;
        if (timeout_ms >= 0 && (timeout_ms -= slice) <= 0) return n;
    }
}

// ------------------------------------------------------------------ commands
static void cmd_socket(IpcReq *req, IpcResp *resp) {
    int family = IN(int32_t, 0), type = IN(int32_t, 4) & TYPE_MASK;
    if (!vnet_local_ip() || family != FAMILY_INET || type != TYPE_DATAGRAM) {
        LOG("[bsd] socket (family %d, type %d) refused: %s\n", family, type,
            vnet_local_ip() ? "only UDP is supported" : "multiplayer is off");
        reply(resp, -1, ERR_NET_DOWN);
        return;
    }
    int sock = vnet_socket();
    if (sock < 0) { reply_vnet(resp, sock); return; }
    atomic_store(&g_options[sock].nonblocking, false);
    atomic_store(&g_options[sock].receive_timeout_ms, 0);
    reply(resp, sock + 1, 0);
}

static void cmd_receive_from(IpcReq *req, IpcResp *resp) {
    int sock = FD_TO_SOCK(IN(int32_t, 0)), flags = IN(int32_t, 4);
    // Offline there are no sockets to receive on, but the Mystery Gift screens poll one anyway without a way out: one
    // zero byte is what lets them carry on (issue #1).
    if (!vnet_local_ip()) {
        reply(resp, 1, 0);
        return;
    }
    IpcBuf *data = out_buf(req, 0);
    if (sock < 0 || sock >= VNET_MAX_SOCKETS || !data) { reply(resp, -1, ERR_BAD_SOCKET); return; }
    int timeout_ms = atomic_load(&g_options[sock].receive_timeout_ms);
    if (!timeout_ms) timeout_ms = -1;
    if (flags & MSG_DONTWAIT_ || atomic_load(&g_options[sock].nonblocking)) timeout_ms = 0;
    VnetAddr from = {0};
    int n = receive(sock, (void *)(uintptr_t)data->addr, data->size, &from, flags & MSG_PEEK_, timeout_ms);
    reply_vnet(resp, n);
    OUT(uint32_t, 8) = n >= 0 ? write_address(out_buf(req, 1), from) : 0;
    resp_size(resp, 12);
}

static void cmd_send_to(IpcReq *req, IpcResp *resp) {
    VnetAddr to;
    IpcBuf *data = in_buf(req, 0);
    if (!data || !read_address(in_buf(req, 1), &to)) { reply(resp, -1, ERR_INVALID); return; }
    reply_vnet(resp, vnet_sendto(FD_TO_SOCK(IN(int32_t, 0)), (const void *)(uintptr_t)data->addr, data->size, to));
}

static void cmd_bind(IpcReq *req, IpcResp *resp) {
    VnetAddr a;
    if (!read_address(in_buf(req, 0), &a)) { reply(resp, -1, ERR_INVALID); return; }
    // vnet binds every socket to all addresses. The game may ask for that, or for one that is really ours.
    if (a.ip && a.ip != vnet_local_ip() && a.ip != vnet_broadcast_ip() && a.ip != 0xFFFFFFFFu) {
        reply(resp, -1, ERR_ADDR_UNAVAILABLE);
        return;
    }
    int result = vnet_bind(FD_TO_SOCK(IN(int32_t, 0)), a.port);
    LOG("[bsd] socket %d bound to port %u (%d)\n", IN(int32_t, 0), a.port, result);
    reply_vnet(resp, result);
}

static void cmd_get_sock_name(IpcReq *req, IpcResp *resp) {
    int port = vnet_local_port(FD_TO_SOCK(IN(int32_t, 0)));
    reply_vnet(resp, port < 0 ? port : 0);
    VnetAddr a = {vnet_local_ip(), (uint16_t)port};
    OUT(uint32_t, 8) = port >= 0 ? write_address(out_buf(req, 0), a) : 0;
    resp_size(resp, 12);
}

static void cmd_poll(IpcReq *req, IpcResp *resp) {
    int count = IN(int32_t, 0), timeout_ms = IN(int32_t, 4);
    IpcBuf *in = in_buf(req, 0), *out = out_buf(req, 0);
    if (count < 0 || count > VNET_MAX_SOCKETS ||
        (count && (!in || !out || in->size < count * sizeof(PollFd) || out->size < count * sizeof(PollFd)))) {
        reply(resp, -1, ERR_INVALID);
        return;
    }
    PollFd fds[VNET_MAX_SOCKETS];
    if (count) memcpy(fds, (const void *)(uintptr_t)in->addr, count * sizeof *fds);

    // Writing never blocks here and a bad descriptor is reported at once: with either, there is nothing to wait for.
    int socks[VNET_MAX_SOCKETS], owner[VNET_MAX_SOCKETS], reading = 0, answered = 0;
    for (int i = 0; i < count; i++) {
        fds[i].revents = 0;
        if (fds[i].fd < 0) continue;  // (poll's way to skip an entry)
        if (vnet_local_port(FD_TO_SOCK(fds[i].fd)) < 0) fds[i].revents = POLL_INVALID;
        else fds[i].revents = fds[i].events & POLL_WRITABLE;
        answered += fds[i].revents != 0;
        if (fds[i].revents != POLL_INVALID && fds[i].events & (POLL_IN | POLL_READ_NORMAL))
            socks[reading] = FD_TO_SOCK(fds[i].fd), owner[reading++] = i;
    }
    if (answered) timeout_ms = 0;
    bool ready[VNET_MAX_SOCKETS];
    for (;;) {
        int slice = next_slice(timeout_ms);
        if (vnet_poll(socks, ready, reading, slice) || g_rt_unwind) break;
        if (timeout_ms >= 0 && (timeout_ms -= slice) <= 0) break;
    }
    for (int k = 0; k < reading; k++) {
        PollFd *p = &fds[owner[k]];
        if (!ready[k]) continue;
        answered += p->revents == 0;
        p->revents |= p->events & (POLL_IN | POLL_READ_NORMAL);
    }
    if (count) memcpy((void *)(uintptr_t)out->addr, fds, count * sizeof *fds);
    reply(resp, answered, 0);
}

static void cmd_fcntl(IpcReq *req, IpcResp *resp) {
    int sock = FD_TO_SOCK(IN(int32_t, 0)), cmd = IN(int32_t, 4), arg = IN(int32_t, 8);
    if (vnet_local_port(sock) < 0) { reply(resp, -1, ERR_BAD_SOCKET); return; }
    if (cmd == FCNTL_GET_FLAGS) {
        reply(resp, atomic_load(&g_options[sock].nonblocking) ? FLAG_NONBLOCK : 0, 0);
    } else if (cmd == FCNTL_SET_FLAGS) {
        atomic_store(&g_options[sock].nonblocking, (arg & FLAG_NONBLOCK) != 0);
        reply(resp, 0, 0);
    } else reply(resp, -1, ERR_INVALID);
}

// The options games set (broadcast, address reuse, buffer sizes) describe what vnet does anyway: only the receive
// timeout changes something.
static void cmd_set_option(IpcReq *req, IpcResp *resp) {
    int sock = FD_TO_SOCK(IN(int32_t, 0)), level = IN(int32_t, 4), option = IN(int32_t, 8);
    if (vnet_local_port(sock) < 0) { reply(resp, -1, ERR_BAD_SOCKET); return; }
    IpcBuf *value = in_buf(req, 0);
    if (level == LEVEL_SOCKET && option == OPT_RECEIVE_TIMEOUT && value && value->size >= sizeof(TimeVal)) {
        TimeVal t;
        memcpy(&t, (const void *)(uintptr_t)value->addr, sizeof t);
        int64_t ms = t.sec > 86400 ? 86400000 : t.sec * 1000 + (t.usec + 999) / 1000;
        atomic_store(&g_options[sock].receive_timeout_ms, ms > 0 ? (int)ms : 0);
    } else LOG("[bsd] socket %d option %x/%x accepted\n", sock + 1, level, option);
    reply(resp, 0, 0);
}

static void cmd_get_option(IpcReq *req, IpcResp *resp) {
    int sock = FD_TO_SOCK(IN(int32_t, 0)), level = IN(int32_t, 4), option = IN(int32_t, 8);
    if (vnet_local_port(sock) < 0) { reply(resp, -1, ERR_BAD_SOCKET); return; }
    int32_t value = 0;
    if (level == LEVEL_SOCKET && option == OPT_TYPE) value = TYPE_DATAGRAM;
    else if (level == LEVEL_SOCKET && (option == OPT_SEND_BUFFER || option == OPT_RECEIVE_BUFFER)) value = 0x10000;
    else if (level != LEVEL_SOCKET || option != OPT_ERROR) LOG("[bsd] option %x/%x read as 0\n", level, option);
    IpcBuf *out = out_buf(req, 0);
    size_t size = out && out->size < sizeof value ? out->size : sizeof value;
    if (out && size) memcpy((void *)(uintptr_t)out->addr, &value, size);
    reply(resp, 0, 0);
    OUT(uint32_t, 8) = (uint32_t)size;
    resp_size(resp, 12);
}

SERVICE("bsd:u", bsd_u) {
    (void)s;
    switch (req->cmd) {
    case 0: OUT(uint32_t, 0) = 0; resp_size(resp, 4); break;  // RegisterClient
    case 1: break;                                            // StartMonitoring
    case 2: case 3: cmd_socket(req, resp); break;             // Socket / SocketExempt
    case 6: cmd_poll(req, resp); break;
    case 9: cmd_receive_from(req, resp); break;
    case 11: cmd_send_to(req, resp); break;
    case 13: cmd_bind(req, resp); break;
    case 16: cmd_get_sock_name(req, resp); break;
    case 17: cmd_get_option(req, resp); break;
    case 20: cmd_fcntl(req, resp); break;
    case 21: cmd_set_option(req, resp); break;
    case 22: reply(resp, -1, ERR_NOT_CONNECTED); break;       // Shutdown: a UDP socket has no connection
    case 23: reply(resp, 0, 0); break;                        // ShutdownAllSockets
    case 26: reply_vnet(resp, vnet_close(FD_TO_SOCK(IN(int32_t, 0)))); break;
    default:
        LOG("[bsd] bsd:u cmd %u not supported\n", req->cmd);
        reply(resp, -1, ERR_UNSUPPORTED);
    }
}
