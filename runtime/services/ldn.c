// ldn:u, local wireless as the game sees it: each command is one call of runtime/ldn_network.h.
//
// Command numbers and argument layouts: switchbrew "LDN services", checked against the sdk's own client (nn::ldn: each
// call's place in the interface). The game's sdk starts it with command 402, InitializeWithVersion. With multiplayer
// off it starts and opens, but no network can be made or found.
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"
#include "../ldn_network.h"
#include "../vnet.h"

typedef struct { LdnSecurityConfig security; LdnUserConfig user; uint32_t pad; LdnNetworkConfig network; } CreateArgs;
typedef struct { LdnSecurityConfig security; LdnUserConfig user; int32_t communication_version; uint32_t option; } ConnectArgs;
typedef struct { int16_t channel; uint8_t pad[6]; LdnScanFilter filter; } ScanArgs;
typedef struct { uint8_t security_parameter[16], session[16]; } SecurityParameter;
typedef struct { uint8_t state, reserved[7]; } NodeUpdate;
_Static_assert(sizeof(CreateArgs) == 0x98 && sizeof(ConnectArgs) == 0x7C && sizeof(ScanArgs) == 0x68, "argument layout");

static KEvent *g_state_event;  // (one user of the service at a time, as on a console)

RT_ON_RESET(ldn_reset) {
    ldn_shutdown();
    g_state_event = NULL;
}

static void signal_state_event(void) {
    if (!g_state_event) return;
    pthread_mutex_lock(&g_klock);
    kernel_signal(g_state_event);
    pthread_mutex_unlock(&g_klock);
}

static uint32_t to_result(LdnResult r) {
    switch (r) {
    case LDN_OK: return RES_OK;
    case LDN_BAD_STATE: return MAKE_RESULT(203, 32);
    case LDN_BAD_ARGUMENT: return MAKE_RESULT(203, 96);
    case LDN_NO_NETWORK: return MAKE_RESULT(203, 16);
    case LDN_NOT_FOUND: return MAKE_RESULT(203, 48);
    case LDN_TIMEOUT: return MAKE_RESULT(203, 66);
    default: return MAKE_RESULT(203, 67);  // refused
    }
}

static void cmd_get_network_info(IpcReq *req, IpcResp *resp, bool with_updates) {
    LdnNetworkInfo info;
    uint8_t changes[LDN_MAX_NODES];
    resp->result = to_result(ldn_get_network(&info, with_updates ? changes : NULL));
    IpcBuf *out = out_buf(req, 0);
    if (resp->result || !out || out->size < sizeof info) return;
    memcpy((void *)(uintptr_t)out->addr, &info, sizeof info);
    IpcBuf *updates = with_updates ? out_buf(req, 1) : NULL;
    if (!updates) return;
    NodeUpdate list[LDN_MAX_NODES] = {0};
    for (int i = 0; i < LDN_MAX_NODES; i++) list[i].state = changes[i];
    memcpy((void *)(uintptr_t)updates->addr, list, updates->size < sizeof list ? updates->size : sizeof list);
}

static void cmd_get_ipv4_address(IpcResp *resp) {
    LdnNetworkInfo info;
    resp->result = to_result(ldn_get_network(&info, NULL));
    OUT(uint32_t, 0) = vnet_local_ip();
    OUT(uint32_t, 4) = VNET_NETMASK;
    resp_size(resp, 8);
}

static void cmd_get_security_parameter(IpcResp *resp) {
    LdnNetworkInfo info = {0};
    resp->result = to_result(ldn_get_network(&info, NULL));
    SecurityParameter p;
    memcpy(p.security_parameter, info.security_parameter, 16);
    memcpy(p.session, info.id.session, 16);
    memcpy(resp->data, &p, sizeof p);
    resp_size(resp, sizeof p);
}

static void cmd_get_network_config(IpcResp *resp) {
    LdnNetworkInfo info = {0};
    resp->result = to_result(ldn_get_network(&info, NULL));
    LdnNetworkConfig c = {.intent = info.id.intent, .channel = info.channel, .node_count_max = info.node_count_max,
                          .communication_version = info.nodes[0].communication_version};
    memcpy(resp->data, &c, sizeof c);
    resp_size(resp, sizeof c);
}

static void cmd_scan(IpcReq *req, IpcResp *resp) {
    ScanArgs args;
    memcpy(&args, req->data, sizeof args);
    IpcBuf *out = out_buf(req, 0);
    int max = out ? (int)(out->size / sizeof(LdnNetworkInfo)) : 0;
    OUT(int16_t, 0) = (int16_t)(max ? ldn_scan(&args.filter, (LdnNetworkInfo *)(uintptr_t)out->addr, max) : 0);
    resp_size(resp, 4);
}

static void cmd_create_network(IpcReq *req, IpcResp *resp) {
    CreateArgs args;
    memcpy(&args, req->data, sizeof args);
    LdnResult r = ldn_create(&args.network, &args.security, &args.user);
    LOG("[ldn] host a network for %d (scene %#x): %d\n", args.network.node_count_max, args.network.intent.scene_id, r);
    resp->result = to_result(r);
}

static void cmd_connect(IpcReq *req, IpcResp *resp) {
    ConnectArgs args;
    LdnNetworkInfo info;
    IpcBuf *in = in_buf(req, 0);
    if (!in || in->size < sizeof info) { resp->result = to_result(LDN_BAD_ARGUMENT); return; }
    memcpy(&args, req->data, sizeof args);
    memcpy(&info, (const void *)(uintptr_t)in->addr, sizeof info);
    LdnResult r = ldn_connect(&info, &args.security, &args.user, (int16_t)args.communication_version);
    LOG("[ldn] join a network: %d\n", r);
    resp->result = to_result(r);
}

static void cmd_set_advertise_data(IpcReq *req, IpcResp *resp) {
    IpcBuf *in = in_buf(req, 0);
    resp->result = to_result(ldn_set_advertise(in ? (const void *)(uintptr_t)in->addr : NULL, in ? in->size : 0));
}

static void ldn_user(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 0: OUT(uint32_t, 0) = ldn_state(); resp_size(resp, 4); break;                   // GetState
    case 1: cmd_get_network_info(req, resp, false); break;                               // GetNetworkInfo
    case 2: cmd_get_ipv4_address(resp); break;                                           // GetIpv4Address
    case 3: OUT(int16_t, 0) = ldn_disconnect_reason(); resp_size(resp, 4); break;        // GetDisconnectReason
    case 4: cmd_get_security_parameter(resp); break;                                     // GetSecurityParameter
    case 5: cmd_get_network_config(resp); break;                                         // GetNetworkConfig
    case 100: {                                                                          // AttachStateChangeEvent
        uint32_t writable, readable;
        g_state_event = kernel_create_event_pair(&writable, &readable);
        resp->copy_handles[resp->ncopy++] = readable;
        break;
    }
    case 101: cmd_get_network_info(req, resp, true); break;                              // GetNetworkInfoLatestUpdate
    case 102: case 103: cmd_scan(req, resp); break;                                      // Scan / ScanPrivate
    case 200: resp->result = to_result(ldn_open(LDN_ACCESS_POINT)); break;               // OpenAccessPoint
    case 201: case 301: resp->result = to_result(ldn_close()); break;                    // CloseAccessPoint / CloseStation
    case 202: cmd_create_network(req, resp); break;                                      // CreateNetwork
    case 204: resp->result = to_result(ldn_destroy()); break;                            // DestroyNetwork
    case 205: resp->result = to_result(ldn_remove_node(IN(uint32_t, 0))); break;         // Reject
    case 206: cmd_set_advertise_data(req, resp); break;                                  // SetAdvertiseData
    case 207: resp->result = to_result(ldn_set_accept_policy(IN(uint8_t, 0))); break;    // SetStationAcceptPolicy
    case 300: resp->result = to_result(ldn_open(LDN_STATION)); break;                    // OpenStation
    case 302: cmd_connect(req, resp); break;                                             // Connect
    case 304: resp->result = to_result(ldn_disconnect()); break;                         // Disconnect
    case 400: case 402: ldn_initialize(signal_state_event); break;                       // Initialize / InitializeWithVersion
    case 401: ldn_finalize(); break;                                                     // Finalize
    case 203: case 303:                                                                  // CreateNetworkPrivate / ConnectPrivate
        LOG("[ldn] cmd %u isn't supported\n", req->cmd);
        resp->result = to_result(LDN_NO_NETWORK);
        break;
    default: LOG("[ldn] IUserLocalCommunicationService cmd %u (ok)\n", req->cmd);
    }
}

static void ldn_user_close(Service *s) {
    (void)s;
    ldn_finalize();
}

SERVICE("ldn:u", ldn_u) {
    (void)s;
    if (req->cmd == 0) {  // CreateUserLocalCommunicationService
        Service *user = service_new("IUserLocalCommunicationService", ldn_user, NULL);
        user->on_close = ldn_user_close;
        ipc_return_object(resp, user);
    } else LOG("[ldn] ldn:u cmd %u (ok)\n", req->cmd);
}
