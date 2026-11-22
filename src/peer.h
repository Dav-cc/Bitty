#ifndef BITTY_PEERS_H
#define BITTY_PEERS_H

#include "bencode.h"
#include "network.h"
#include "log.h"
#include <stdint.h>
#include <netinet/in.h>
#include <stdlib.h>

// evry peer has three id's (peer id , port and ip) we use (ip and port) for tracking peers
typedef struct peer_info_t peer_info;
struct peer_info_t{
    struct sockaddr_in p_addr;
    struct peer_info_t* next;
};

typedef struct{
    peer_info pi;
    net_connection* net;
    uint8_t peer_id[20];

    int handshake_sent;
    int handshake_recived;

    int peer_chocked;
    int w_intrested;
    byte_buffer bitfield;
}peer_state;



int peers_make_peers(byte_dict** dict, peer_info** out, error_t* err);
#endif // BITTY_PEERS_H
