// Local wireless ("LDN") networks between copies of the game, carried by the virtual network (runtime/vnet.h).
//
// One player hosts: they own the list of members and hand every change to all of them. The others scan for hosts and
// join one. runtime/services/ldn.c answers the game's commands with this; runtime/ldn_network.c is the implementation.
//
// The structures are the console's own (switchbrew "LDN services"): the game reads and writes them as they are here.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LDN_MAX_NODES 8
#define LDN_MAX_ADVERTISE 0x180

typedef struct {
    uint64_t local_communication_id;  // which game
    uint8_t reserved0[2];
    uint16_t scene_id;                // which activity in it
    uint8_t reserved1[4];
} LdnIntentId;

typedef struct { LdnIntentId intent; uint8_t session[16]; } LdnNetworkId;

typedef struct { uint8_t size; char text[0x21]; } LdnSsid;

typedef struct {
    uint32_t ip;  // host byte order
    uint8_t mac[6];
    int8_t id;
    uint8_t connected;
    char user_name[0x21];
    uint8_t reserved0;
    int16_t communication_version;
    uint8_t reserved1[0x10];
} LdnNode;

typedef struct {
    LdnNetworkId id;
    uint8_t bssid[6];
    LdnSsid ssid;
    int16_t channel;
    int8_t link_level;
    uint8_t network_type;
    uint8_t reserved0[4];
    uint8_t security_parameter[16];
    uint16_t security_mode;
    uint8_t accept_policy;
    uint8_t reserved1[3];
    uint8_t node_count_max, node_count;
    LdnNode nodes[LDN_MAX_NODES];  // by node id; the host is 0
    uint8_t reserved2[2];
    uint16_t advertise_size;
    uint8_t advertise[LDN_MAX_ADVERTISE];
    uint8_t reserved3[0x8C];
    uint64_t authentication_id;
} LdnNetworkInfo;

typedef struct {
    LdnIntentId intent;
    int16_t channel;
    uint8_t node_count_max;
    uint8_t reserved0;
    int16_t communication_version;
    uint8_t reserved1[10];
} LdnNetworkConfig;

typedef struct { uint16_t mode, passphrase_size; uint8_t passphrase[0x40]; } LdnSecurityConfig;
typedef struct { char user_name[0x21]; uint8_t reserved[0xF]; } LdnUserConfig;

enum { LDN_MATCH_GAME = 1, LDN_MATCH_SESSION = 2, LDN_MATCH_TYPE = 4, LDN_MATCH_SSID = 0x10, LDN_MATCH_SCENE = 0x20 };
typedef struct {
    LdnNetworkId id;
    uint32_t network_type;
    uint8_t bssid[6];
    LdnSsid ssid;
    uint8_t reserved[0x10];
    uint32_t flags;  // LDN_MATCH_*
} LdnScanFilter;

_Static_assert(sizeof(LdnNode) == 0x40, "console layout");
_Static_assert(sizeof(LdnNetworkInfo) == 0x480, "console layout");
_Static_assert(offsetof(LdnNetworkInfo, nodes) == 0x68 && offsetof(LdnNetworkInfo, advertise) == 0x26C, "console layout");
_Static_assert(sizeof(LdnNetworkConfig) == 0x20 && sizeof(LdnSecurityConfig) == 0x44, "console layout");
_Static_assert(sizeof(LdnUserConfig) == 0x30 && sizeof(LdnScanFilter) == 0x60, "console layout");

typedef enum {
    LDN_NONE, LDN_INITIALIZED, LDN_ACCESS_POINT, LDN_ACCESS_POINT_CREATED, LDN_STATION, LDN_STATION_CONNECTED
} LdnState;
typedef enum { LDN_OK, LDN_BAD_STATE, LDN_BAD_ARGUMENT, LDN_NO_NETWORK, LDN_NOT_FOUND, LDN_TIMEOUT, LDN_REFUSED } LdnResult;
typedef enum {  // why a member is no longer in the network
    LDN_STILL_IN = 0, LDN_LEFT = 1, LDN_HOST_CLOSED = 3, LDN_REMOVED = 5, LDN_SIGNAL_LOST = 6
} LdnDisconnectReason;
enum { LDN_NODE_JOINED = 1, LDN_NODE_LEFT = 2 };  // bits: a node that did both since the last look has both

// changed is called whenever the state or the network's members change, from any thread.
void ldn_initialize(void (*changed)(void));
void ldn_finalize(void);  // leaves or closes the network
void ldn_shutdown(void);  // the game is being torn down: ends the background thread too

LdnState ldn_state(void);
LdnResult ldn_open(LdnState access_point_or_station);
LdnResult ldn_close(void);  // back to LDN_INITIALIZED

LdnResult ldn_create(const LdnNetworkConfig *net, const LdnSecurityConfig *security, const LdnUserConfig *user);
LdnResult ldn_destroy(void);
LdnResult ldn_set_advertise(const void *data, size_t size);
LdnResult ldn_set_accept_policy(uint8_t policy);
LdnResult ldn_remove_node(uint32_t ip);

int ldn_scan(const LdnScanFilter *filter, LdnNetworkInfo *out, int max);
LdnResult ldn_connect(const LdnNetworkInfo *network, const LdnSecurityConfig *security, const LdnUserConfig *user,
                      int16_t communication_version);
LdnResult ldn_disconnect(void);
LdnDisconnectReason ldn_disconnect_reason(void);

// The network we host or are in. updates (NULL or LDN_MAX_NODES bytes): LDN_NODE_* per node since the last such call.
LdnResult ldn_get_network(LdnNetworkInfo *out, uint8_t *updates);
