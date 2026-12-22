#ifndef BITTY_PEERS_H
#define BITTY_PEERS_H

#include "bencode.h"
#include "log.h"
#include "network.h"
#include <netinet/in.h>
#include <stdint.h>
#include <stdlib.h>

#define PEER_ID_LEN 20
#define INFO_HASH_LEN 20
#define PIECE_HASH_LEN 20 /* SHA-1 */

// evry peer has three id's (peer id , port and ip) we use (ip and port) for tracking peers
typedef struct peer_info_t peer_info;

/*
 * Everything a single peer needs for the peer wire protocol
 * and for downloading pieces from that peer.
 */
typedef struct peer_wire_info {
    // handshake
    uint8_t info_hash[INFO_HASH_LEN];    // our torrent info hash
    uint8_t peer_id[PEER_ID_LEN];        // our peer id sent to them
    uint8_t remote_peer_id[PEER_ID_LEN]; // their peer id (from their handshake)
    int remote_peer_id_set;              // 1 once we parsed their handshake
    int handshake_sent;
    int handshake_recived;

    // peer state
    int peer_chocked;   // they are chocking us (we cannot request)
    int w_intrested;    // we are interested in them
    int they_intrested; // they are interested in us
    int am_chocking;    // we are chocking them

    // piece info
    uint32_t piece_length; // size of each piece (except maybe last)
    uint64_t total_length; // total file size
    uint32_t piece_count;  // how many pieces total
    uint8_t* piece_hashes; // array of SHA-1 hashes

    // byte_buffer bitfield; // 1 bit per piece
    uint8_t* bitfield;

    // download
    uint32_t pieces_downloaded;
    uint32_t* requested_pieces; // pieces we have requested but not yet received
    size_t requested_count;
} peer_wire_info;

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
    peer_wire_info* wire;

    int peer_fd;

    net_connection* net;
} peer_state;

typedef enum {
    MS_CHOKE = 0,
    MS_UNCHOKE,
    MS_INTERESTED,
    MS_NOT_INTERESTED,
    MS_HAVE,
    MS_BITFIELD,
    MS_REQUEST,
    MS_PIECE,
    MS_CANCEL,
    MS_KEEP_ALIVE,
} peer_msg_id;

typedef struct {
    peer_msg_id id;
    uint32_t len;
    const uint8_t* payload;
} peer_msg;

int peers_make_peers(net_event_loop* l, byte_dict** dict, peer_info** out, torrent_metadata* tm, uint8_t* our_pid, error_t* err);
int peer_send_hadshak(peer_state* ps);
int peer_on_read(net_event_loop* l, net_connection* n, error_t* err);
int peer_make_handshake(net_event_loop* l, net_connection* n, error_t* err);
int peer_parse_handshake(net_event_loop* l, net_connection* n, error_t* err);
int peer_manage_messages(net_event_loop* l, net_connection* n, error_t* err);
int peer_parse_message(net_connection* n, peer_msg* pm);

#endif // BITTY_PEERS_H
