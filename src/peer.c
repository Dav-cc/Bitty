#include "peer.h"
#include "bencode.h"
#include "log.h"
#include "network.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int peer_on_read(net_event_loop* l, net_connection* n, error_t* err) {

    int can_read = 0;
    io_state is = net_read(n, &can_read);
    if (is == NET_IO_ERROR) {
        // connection died
        return -2;
    }
    if (is == NET_IO_AGAIN) {
        if (n->read_buf.offset > 0) {
            return 1;
        }
    }

    peer_state* pi = n->peer;
    switch (pi->ps) {
        case PEER_HANDSHAKING: {
            int ps_res = peer_parse_handshake(l, n, err);
            if (ps_res == -1) {
                log_msg(ll_info, "handshake error");
                return -1;
            } else if (ps_res == 1) {
                log_msg(ll_info, "parser need more");
                // return 1;
                return 0;
            }
            log_msg(ll_info, "peer %d is active", n->conn_fd);
            pi->ps = PEER_ACTIVE;
            return 0;
        }
        case PEER_ACTIVE: {
            int res = peer_manage_messages(l, n, err);
            if (res == 1) {
                return 1;
            } else if (res == -1) {
                return -1;
            }
            return 0;
        }
            // shouldnt occure
        case PEER_CONNECTED:
        case PEER_CONNECTING:

            // error or ddisconnecting from peer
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
            return 0;
        }
        case PEER_ACTIVE: {
            return 0;
        }

        case PEER_CONNECTING:
        case PEER_HANDSHAKING:
            return 0;

        case PEER_ERROR:
        case PEER_DISCONNECTED:
            return -1;
    }
    return 0;
}

int peers_make_peers(net_event_loop* l, byte_dict** dict, peer_info** out, torrent_metadata* tm, uint8_t* our_pid, error_t* err) {
    // extract peers list from dict
    byte_dict* dict_peers;
    int connecting = 0;

    int d_res = find_dict_val(*dict, "peers", &dict_peers, err);
    if (d_res != 0) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
        return -1;
    }
    if (dict_peers->val.s.length % 6) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
        return -1;
    }
    size_t peers_count = dict_peers->val.s.length / 6;
    log_msg(ll_info, "tracker returned %d peers", peers_count);

    peer_info* head = NULL;
    peer_info* tail = NULL;

    uint8_t* j = (uint8_t*)dict_peers->val.s.data;

    uint32_t piece_count = 0;
    if (tm && tm->info.piece_length > 0) {
        piece_count = (uint32_t)((tm->info.length + tm->info.piece_length - 1) / tm->info.piece_length);
    }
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

        node->wire = calloc(1, sizeof(peer_wire_info));
        if (!node->wire) {
            free(node);
            goto cleanup;
        }

        if (tm) {
            memcpy(node->wire->info_hash, tm->info_hash, INFO_HASH_LEN);
            node->wire->piece_length = (uint32_t)tm->info.piece_length;
            node->wire->total_length = tm->info.length;
            node->wire->piece_count = piece_count;

            if (piece_count > 0) {
                node->wire->piece_hashes = calloc(piece_count, PIECE_HASH_LEN);
                if (node->wire->piece_hashes && tm->info.peices.length >= piece_count * PIECE_HASH_LEN) {
                    memcpy(node->wire->piece_hashes, tm->info.peices.data, piece_count * PIECE_HASH_LEN);
                }
            }
        }
        if (our_pid) {
            memcpy(node->wire->peer_id, our_pid, PEER_ID_LEN);
        }
        node->wire->remote_peer_id_set = 0;
        node->wire->handshake_sent = 0;
        node->wire->handshake_recived = 0;
        node->wire->peer_chocked = 1; /* start chocked by default */
        node->wire->w_intrested = 0;
        node->wire->they_intrested = 0;
        node->wire->am_chocking = 1;
        node->wire->pieces_downloaded = 0;

        size_t pcc = (node->wire->total_length / node->wire->piece_length);
        size_t bfield = (pcc + 7) / 8;

        node->wire->bitfield = calloc(1, (bfield));

        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &node->pi.p_addr.sin_addr, ip, sizeof ip);

        int conn_res = peer_connect(node->pi.p_addr.sin_addr.s_addr, node->pi.p_addr.sin_port, &node->peer_fd, err);

        if (conn_res == -1 && errno == EINPROGRESS) {
            log_msg(ll_info, "peer %d connecting", k);
            connecting = 1;
            node->ps = PEER_CONNECTING;
        } else if (conn_res == 0) {
            // connected
            log_msg(ll_info, "peer %d connected", k);
            node->ps = PEER_CONNECTED;
        } else {
            net_event_del(l, node->peer_fd, err);
            free(node->wire);
            free(node);
            j += 6;
            continue;
        }

        node->net = net_connection_init(node->peer_fd);
        if (!node->net) {
            goto cleanup;
        }
        node->net->peer = node;
        node->net->peer_state = node;
        node->net->on_read = peer_on_read;
        node->net->on_write = peer_on_write;

        if (!head) {
            head = &node->pi;
        } else {
            tail->next = &node->pi;
        }
        tail = &node->pi;

        j += 6;

        net_event_add(l, node->net, Ep_Writeable, err);
        if (connecting) {
            node->net->connecting = 1;
        }
    }
    *out = head;

    return 0;
cleanup:
    while (head) {
        peer_info* next = head->next;

        peer_state* node = (peer_state*)((char*)head - offsetof(peer_state, pi));

        if (node->wire) {
            free(node->wire->piece_hashes);
            free(node->wire);
        }

        if (node->net) {
            net_connection_destroy(node->net);
        } else if (node->peer_fd >= 0) {
            close(node->peer_fd);
        }

        free(node);

        head = next;
    }
    return -1;
}

int peer_make_handshake(net_event_loop* l, net_connection* n, error_t* err) {
    (void)l;
    peer_state* pi = n->peer;
    if (!pi) {
        err->any_err = 1;
        err->ecode = ERR_IO;
        log_msg(ll_error, "no peer state on connection");
        return -1;
    }

    uint8_t ht[68] = {0};
    const char* protocol = "BitTorrent protocol";
    size_t local_of = 0;

    ht[local_of++] = 19; /* strlen("BitTorrent protocol") */
    memcpy(ht + local_of, protocol, 19);
    local_of += 19;

    /* 8 reserved bytes (already zero) */
    local_of += 8;

    memcpy(ht + local_of, pi->wire->info_hash, INFO_HASH_LEN);
    local_of += INFO_HASH_LEN;
    memcpy(ht + local_of, pi->wire->peer_id, PEER_ID_LEN);
    local_of += PEER_ID_LEN;

    assert(local_of == 68);

    memcpy((void*)n->write_buf.data, ht, 68);

    n->write_buf.len = 68;
    n->write_buf.offset = 0;

    io_state is = net_write(n);

    if (is == NET_IO_COMPLETE) {
        log_msg(ll_info, "handshake sent");
        pi->wire->handshake_sent = 1;
        return 0;
    }

    if (is == NET_IO_AGAIN)
        return 1;

    err->any_err = 1;
    err->ecode = ERR_IO;
    return -1;
}

int peer_parse_handshake(net_event_loop* l, net_connection* n, error_t* err) {
    (void)l;

    peer_state* ps = n->peer_state;
    peer_wire_info* pw = ps->wire;

    const uint8_t* data = n->read_buf.data;
    size_t len = n->read_buf.len;

    if (len < 68) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_PEER_RESPONSE;
        return -1;
    }
    size_t local_off = 0;
    if (data[local_off] != 19) {
        log_msg(ll_info, "invalid length in peer hadnshake response");
        err->any_err = 1;
        err->ecode = ERR_INVALID_PEER_RESPONSE;
        return -1;
    }
    local_off += 1;
    if (memcmp(data + local_off, "BitTorrent protocol", 19) != 0) {
        log_msg(ll_info, "invalid PROTOCOL in peer hadnshake response");
        err->any_err = 1;
        err->ecode = ERR_INVALID_PEER_RESPONSE;
        return -1;
    }
    local_off += 19;
    local_off += 8; // 8 bytes reserve
    if (memcmp(data + local_off, pw->info_hash, 20) != 0) {
        log_msg(ll_info, "invalid info hash in peer response");
        err->any_err = 1;
        err->ecode = ERR_INVALID_PEER_RESPONSE;
        return -1;
    }
    local_off += 20;

    memmove(pw->remote_peer_id, data + local_off, 20);
    pw->remote_peer_id_set = 1;

    log_msg(ll_info, "remote peer id set");

    local_off += 20;
    n->read_buf.offset = local_off;

    return 0;
}

int peer_manage_messages(net_event_loop* l, net_connection* n, error_t* err) {
    (void)l, (void)err;
    while (1) {

        peer_state* pi = n->peer;
        peer_wire_info* pwi = pi->wire;
        peer_msg pm;
        int res = peer_parse_message(n, &pm);

        if (res != 0)
            return res;

        switch (pm.id) {
            case MS_BITFIELD: {
                memcpy(pwi->bitfield, (uint8_t*)pm.payload, pm.len);

            } break;
            case MS_CHOKE: {
                log_msg(ll_info, "Msg from peer %d was choke", n->conn_fd);
            } break;
            case MS_HAVE: {
                log_msg(ll_info, "Msg from peer %d was have", n->conn_fd);
            } break;
            case MS_UNCHOKE: {
                log_msg(ll_info, "Msg from peer %d was unchoked", n->conn_fd);
            } break;
            case MS_INTERESTED: {
                log_msg(ll_info, "Msg from peer %d was intrested", n->conn_fd);
            } break;
            case MS_NOT_INTERESTED: {
                log_msg(ll_info, "Msg from peer %d was not intrested", n->conn_fd);
            } break;
            case MS_PIECE: {
                log_msg(ll_info, "Msg from peer %d was piece", n->conn_fd);
            } break;
            case MS_REQUEST: {
                log_msg(ll_info, "Msg from peer %d was request", n->conn_fd);
            } break;
            case MS_CANCEL: {
                log_msg(ll_info, "Msg from peer %d was cancel", n->conn_fd);
            } break;
            case MS_KEEP_ALIVE: {
                log_msg(ll_info, "Msg from peer %d was keep alive", n->conn_fd);
            } break;

            default:
                return -1;
        }
    }
    return 0;
}

int peer_parse_message(net_connection* n, peer_msg* pm) {
    size_t available = n->read_buf.len - n->read_buf.offset;
    if (available < 4)
        return 1;

    uint32_t msg_len = 0;
    memcpy(&msg_len, n->read_buf.data + n->read_buf.offset, 4);
    msg_len = ntohl(msg_len);

    if (msg_len == 0) {
        pm->id = MS_KEEP_ALIVE;
        pm->len = 0;
        pm->payload = NULL;
        n->read_buf.offset += 4;
        return 0;
    }
    uint32_t total_size = msg_len + 4;

    if (available < total_size)
        return 1;

    pm->id = n->read_buf.data[n->read_buf.offset + 4];
    pm->len = msg_len - 1;

    pm->payload = pm->len ? n->read_buf.data + n->read_buf.offset + 5 : NULL;

    n->read_buf.offset += total_size;

    return 0;
}
