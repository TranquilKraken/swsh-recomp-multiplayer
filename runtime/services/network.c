// Network services of a console without internet (issue #1, from the second patch there): nifm (a LAN when multiplayer
// is on, never the internet) and ssl. Before, sm handed the game a logging stub for them, which answers without the
// objects the game asks for (CreateGeneralService, CreateRequest...): the game used a null session and closed when
// opening local wireless, Mystery Gift or internet co-op. Now the Mystery Gift / internet screens open and keep their
// spinner (the game polls RecvFrom with no timeout and no cancel there: nothing to download without Nintendo's servers).
// Command shapes as in switchbrew (nn::nifm IGeneralService / IRequest). Sockets: bsd.c. Local wireless: ldn.c.
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../ipc.h"
#include "../vnet.h"

// An event the game can wait on, signalled already: nothing will ever happen, so a wait on it ends at once.
static uint32_t signalled_event(void) {
    uint32_t w, r;
    KEvent *ev = kernel_create_event_pair(&w, &r);
    pthread_mutex_lock(&g_klock);
    kernel_signal(ev);
    pthread_mutex_unlock(&g_klock);
    return r;
}

// ------------------------------------------------------------------ nifm:u
// The game asks for a network with a request, then reads its state. Two kinds are told apart by the request's
// "connection confirmation": LAN mode prohibits it (nn::nifm::SetLocalNetworkMode(true)), as it needs no internet. With
// multiplayer on those are accepted, onto the virtual network (runtime/vnet.h); internet requests always fail.
enum { REQUEST_FREE = 1, REQUEST_ACCEPTED = 3 };
enum { CONFIRMATION_PROHIBITED = 1 };
#define RESULT_NO_INTERNET MAKE_RESULT(110, 300)

typedef struct { bool lan, accepted; KEvent *changed; } NifmRequest;

static void nifm_request_update(NifmRequest *r, bool accepted) {
    r->accepted = accepted;
    if (!r->changed) return;
    pthread_mutex_lock(&g_klock);
    kernel_signal(r->changed);  // (the sdk keeps the last state it read until this event)
    pthread_mutex_unlock(&g_klock);
}

static uint32_t nifm_request_event(NifmRequest *r) {
    uint32_t writable, readable;
    r->changed = kernel_create_event_pair(&writable, &readable);
    nifm_request_update(r, r->accepted);
    return readable;
}

static void nifm_request(Service *s, IpcReq *req, IpcResp *resp) {
    NifmRequest *r = s->state;
    switch (req->cmd) {
    case 0: OUT(uint32_t, 0) = r->accepted ? REQUEST_ACCEPTED : REQUEST_FREE; resp_size(resp, 4); break;  // GetRequestState
    case 1: {  // GetResult; LARECOMP_NIFM_ERROR=<result> for experiments
        const char *e = getenv("LARECOMP_NIFM_ERROR");
        if (!r->accepted) resp->result = e && *e ? (uint32_t)strtoul(e, NULL, 0) : RESULT_NO_INTERNET;
        break;
    }
    case 2:  // GetSystemEventReadableHandles: the state changed, and one nothing here uses
        resp->copy_handles[resp->ncopy++] = nifm_request_event(r);
        resp->copy_handles[resp->ncopy++] = signalled_event();
        break;
    case 3: nifm_request_update(r, false); break;  // Cancel
    case 4:  // Submit: decided at once
        nifm_request_update(r, r->lan && vnet_local_ip());
        LOG("[nifm] %s network request %s\n", r->lan ? "LAN" : "internet", r->accepted ? "accepted" : "refused");
        break;
    case 11: r->lan = IN(uint8_t, 0) == CONFIRMATION_PROHIBITED; break;  // SetConnectionConfirmationOption
    default: LOG("[nifm] IRequest cmd %u (ok)\n", req->cmd);
    }
}

static void nifm_request_close(Service *s) { free(s->state); }

static void put_ip(uint8_t *out, uint32_t ip) {  // network byte order
    out[0] = ip >> 24, out[1] = ip >> 16 & 255, out[2] = ip >> 8 & 255, out[3] = ip & 255;
}

// {IpSetting: automatic, address, mask, gateway} {DnsSetting: automatic, first, second}, packed. No gateway and no DNS:
// there is nothing beyond the players.
static void nifm_ip_config(IpcResp *resp) {
    memset(resp->data, 0, 0x16);
    put_ip(resp->data + 1, vnet_local_ip());
    put_ip(resp->data + 5, vnet_local_ip() ? VNET_NETMASK : 0);
    resp_size(resp, 0x16);
}

static void nifm_general(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1: memset(resp->data, 0, 4); resp_size(resp, 4); break;                               // GetClientId
    case 4: {  // CreateRequest
        Service *request = service_new("IRequest", nifm_request, calloc(1, sizeof(NifmRequest)));
        request->on_close = nifm_request_close;
        ipc_return_object(resp, request);
        break;
    }
    case 12: put_ip(resp->data, vnet_local_ip()); resp_size(resp, 4); break;                   // GetCurrentIpAddress
    case 15: nifm_ip_config(resp); break;                                                      // GetCurrentIpConfigInfo
    case 18: memset(resp->data, 0, 4); resp_size(resp, 4); break;                              // GetInternetConnectionStatus
    default: LOG("[nifm] IGeneralService cmd %u (ok)\n", req->cmd);
    }
}

SERVICE("nifm:u", nifm_u) {
    (void)s;
    if (req->cmd == 5) ipc_return_object(resp, service_new("IGeneralService", nifm_general, NULL));  // CreateGeneralService
    else LOG("[nifm] nifm:u cmd %u (ok)\n", req->cmd);
}

// ------------------------------------------------------------------ ssl (no TLS)
static void ssl_context(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    LOG("[ssl] ISslContext cmd %u (ok, no TLS)\n", req->cmd);
    memset(resp->data, 0, 0x10);
    resp_size(resp, 0x10);
}

SERVICE("ssl", ssl) {
    (void)s;
    if (req->cmd == 0) ipc_return_object(resp, service_new("ISslContext", ssl_context, NULL));  // CreateContext
    else LOG("[ssl] cmd %u (ok)\n", req->cmd);
}
