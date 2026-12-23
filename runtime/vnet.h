// A small virtual network between copies of the game (runtime/vnet.c).
//
// Every player gets a virtual IPv4 address (10.13.x.y). What the game sends from its own UDP sockets travels inside
// one real UDP socket per PC, so it works the same on a LAN, over a VPN such as Tailscale, over a forwarded port, and
// between two copies on one PC (which could not both bind the game's port on real sockets).
//
// Addresses and ports are in host byte order throughout this interface.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VNET_DEFAULT_PORT 27770
#define VNET_PORT_TRIES 8  // a second copy on the same PC takes the next free port
#define VNET_NETMASK 0xFFFF0000u
#define VNET_MAX_DATAGRAM 1500
#define VNET_MAX_SOCKETS 32

typedef struct {
    const char *room;   // only copies with the same room name see each other ("" is a room too); capitals and spaces
                        // around it don't matter
    const char *peers;  // "host[:port], host[:port]": friends outside the LAN; one of them is enough to meet the rest
    uint16_t port;      // 0: VNET_DEFAULT_PORT
    bool lan_discovery; // look for players on this PC and this LAN by broadcast
} VnetConfig;

typedef struct { uint32_t ip; uint16_t port; } VnetAddr;

// Results below zero; the socket service turns them into the errno values the game expects.
enum { VNET_WOULD_BLOCK = -1, VNET_BAD_SOCKET = -2, VNET_ADDR_IN_USE = -3, VNET_TOO_MANY = -4, VNET_TOO_BIG = -5 };

bool vnet_start(const VnetConfig *cfg);
void vnet_stop(void);
uint32_t vnet_local_ip(void);  // 0 while stopped
uint32_t vnet_broadcast_ip(void);
int vnet_peer_count(void);
bool vnet_has_player(uint32_t ip);  // someone else, connected now

// ---- for the settings screen; these work while stopped too
bool vnet_peers_valid(const char *peers);  // whether VnetConfig.peers is written correctly (not whether anyone is there)
// This PC's own addresses as text, for the player to give to a friend; "" when there is none. Nothing is sent.
typedef struct { char tailscale[16], local[16]; } VnetHostAddresses;
VnetHostAddresses vnet_host_addresses(void);

int vnet_socket(void);                             // a socket id >= 0
int vnet_bind(int sock, uint16_t port);            // port 0 picks a free one
int vnet_local_port(int sock);                     // 0 while unbound
int vnet_close(int sock);
// Sends to one player or to the broadcast address. Like real UDP, an unreachable address is not an error.
int vnet_sendto(int sock, const void *data, size_t size, VnetAddr to);
// timeout_ms: 0 returns at once, -1 waits until data comes or the socket closes. peek leaves the datagram queued.
// A datagram longer than size is cut, as with real UDP.
int vnet_recvfrom(int sock, void *data, size_t size, VnetAddr *from, bool peek, int timeout_ms);
// Waits until one of the sockets has data (or is gone). ready[i] is set for each; returns how many.
int vnet_poll(const int *socks, bool *ready, int count, int timeout_ms);
