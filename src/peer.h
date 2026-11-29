#ifndef BITTY_PEERS_H
#define BITTY_PEERS_H

#include "bencode.h"
#include "log.h"
#include "network.h"
#include <netinet/in.h>
#include <stdint.h>
#include <stdlib.h>


// evry peer has three id's (peer id , port and ip) we use (ip and port) for tracking peers
typedef struct peer_info_t peer_info;
struct peer_info_t {
    struct sockaddr_in p_addr;
    struct peer_info_t* next;
};

typedef enum {
    PEER_CONNECTING,
    PEER_CONNECTED,
    PEER_HANDSHAKING,
    PEER_DISCONNECTED,
    PEER_ACTIVE,
    PEER_ERROR,
} peer_status;

typedef struct {
    peer_status ps;
    peer_info pi;

    int peer_fd;

    net_connection* net;

    // uint8_t peer_id[20];

    int handshake_sent;
    int handshake_recived;

    int peer_chocked;
    int w_intrested;

    byte_buffer bitfield;

    torrent_metadata tm;
}peer_state;

int peers_make_peers(net_event_loop* l, byte_dict** dict, peer_info** out, error_t* err);
int peer_send_hadshak(peer_state* ps);
int peer_on_read(net_event_loop* l, net_connection* n, error_t* err);
int peer_make_handshake(net_event_loop*l, net_connection* n, error_t *err);
int peer_parse_handshake(net_event_loop*l, net_connection* n, error_t *err);

#endif // BITTY_PEERS_H
