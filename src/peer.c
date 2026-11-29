#include "peer.h"
#include "bencode.h"
#include "log.h"
#include "network.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int peer_on_read(net_event_loop* l, net_connection* n, error_t* err) {
    peer_state* pi = n->peer;
    switch (pi->ps) {
        case PEER_HANDSHAKING: {
            int ps_res = peer_parse_handshake(l, n, err);
            if (ps_res == -1) {
                log_msg(ll_info, "handshake error");
                return -1;
            } else if (ps_res == 1) {
                log_msg(ll_info, "parser need more");
                return 1;
            }
            pi->ps = PEER_ACTIVE;
            return 0;
        }
        case PEER_ACTIVE: {
            // TODO : HANDLE PEER WIRE PROTOCOL
        }
            // shouldnt occure
        case PEER_CONNECTED:
        case PEER_CONNECTING:
        case PEER_ERROR:
        case PEER_DISCONNECTED:
            return -1;
    }
    return 0;
}

int peer_on_write(net_event_loop* l, net_connection* n, error_t* err) {
    peer_state* pi = n->peer;
    switch (pi->ps) {
        case PEER_CONNECTED: {
            int hs_res = peer_make_handshake(l, n, err);
            if (hs_res == -1) {
                log_msg(ll_error, "error in handshaking with peer");
                return -1;
            } else if (hs_res == 1) {
                return 1;
            }
            pi->ps = PEER_HANDSHAKING;
            net_event_mod(l, n, Ep_Readable, err);
            return 0;
        }
        case PEER_ACTIVE: {
        }

        case PEER_CONNECTING:
        case PEER_HANDSHAKING:
        case PEER_ERROR:
        case PEER_DISCONNECTED:
            return -1;
    }
    return 0;
}

int peers_make_peers(net_event_loop* l, byte_dict** dict, peer_info** out, error_t* err) {
    // extract peers list from dict
    byte_dict* dict_peers;

    int d_res = find_dict_val(*dict, "peers", &dict_peers, err);
    if (d_res != 0) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
    }
    if (dict_peers->val.s.length % 6) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
    }
    size_t peers_count = dict_peers->val.s.length / 6;
    log_msg(ll_info, "tracker returned %d peers", peers_count);

    peer_info* head = NULL;
    peer_info* tail = NULL;

    uint8_t* j = (uint8_t*)dict_peers->val.s.data;

    for (size_t k = 0; k < peers_count; k++) {
        peer_state* node = calloc(1, sizeof(peer_state));
        if (!node) {
            goto cleanup;
        }
        node->ps = PEER_CONNECTING;
        node->pi.p_addr.sin_family = AF_INET;

        memcpy(&node->pi.p_addr.sin_addr.s_addr, j, 4);

        uint16_t port = ((uint16_t)j[4] << 8) | j[5];
        node->pi.p_addr.sin_port = htons(port);

        int conn_res = peer_connect(node->pi.p_addr.sin_addr.s_addr, node->pi.p_addr.sin_port, &node->peer_fd, err);
        if (conn_res == -1 && errno == EINPROGRESS) {
            log_msg(ll_info, "peer %d connecting", k);
            node->ps = PEER_CONNECTING;
        } else if (conn_res == 0) {
            // connected
            log_msg(ll_info, "peer %d connected", k);
            node->ps = PEER_CONNECTED;
        } else {
            free(node);
            continue;
        }

        node->net = net_connection_init(node->peer_fd);
        if (!node->net) {
            goto cleanup;
        }
        node->net->peer = node;
        node->net->on_read = peer_on_read;
        node->net->on_write = peer_on_write;
        net_event_add(l, node->net, Ep_Writeable, err);

        if (!head) {
            head = &node->pi;
        } else {
            tail->next = &node->pi;
        }
        tail = &node->pi;

        j += 6;
    }
    *out = head;

    return 0;
cleanup:
    while (head) {
        peer_info* next = head->next;
        free(head);
        head = next;
    }
    return -1;
}

int peer_make_handshake(net_event_loop* l, net_connection* n, error_t* err) {
    int local_offset = 0;
    char* hs_buffer = calloc(1, 69);
    if (!hs_buffer) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        return -1;
    }
}
