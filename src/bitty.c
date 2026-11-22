#include "bencode.h"
#include "peer.h"
#include "buffer.h"
#include "byte.h"
#include "log.h"
#include "network.h"
#include "tracker.h"

#define EVENT_MAX 2048

int bitty_parse_file(const char* path, torrent_metadata** metadata, tracker_info** ti, byte_buffer** bout, int custom_tracker, const char* tracker_url, error_t* error) {
    uint8_t peer_id[PEERID_LEN];
    int tracker_res;
    int bencode_res = bencode_parse_metadata(path, metadata, error);
    if (bencode_res != 0) {
        error->any_err = 1;
        error->ecode = ERR_BENCODE_INVALID;
        log_msg(ll_error, "Failed to parse bencoded file");
        return -1;
    }
    int pid_res = generate_peer_id(peer_id);
    if (pid_res != 0) {
        error->any_err = 1;
        error->ecode = ERR_PEERID_GENERATION;
        log_msg(ll_error, "Failed to generate peer id");
        return -1;
    }

    if (custom_tracker) {
        tracker_res = tracker_create_tracker_info(*metadata, peer_id, ti, 1, tracker_url, error);
    } else {
        tracker_res = tracker_create_tracker_info(*metadata, peer_id, ti, 0, NULL, error);
    }
    if (tracker_res != 0) {
        error->any_err = 1;
        error->ecode = ERR_INVALID_TORRENT_FILE;
        log_msg(ll_error, "Failed to create tracker info");
        return -1;
    }

    int url_res = tracker_create_http_url(*ti, bout, error);
    if (url_res != 0) {
        error->any_err = 1;
        error->ecode = ERR_INVALID_URL;
        log_msg(ll_error, "Failed to create tracker url");
        return -1;
    }

    return 0;
}

// this function initiates the Bitty client and starts the main event loop
int bitty_run(net_event_loop* loop, const char* path, torrent_metadata** metadata, tracker_info** ti, byte_buffer** bout, int custom_tracker, const char* tracker_url, error_t* error) {
    // Initialize the Bitty client
    if (bitty_parse_file(path, metadata, ti, bout, custom_tracker, tracker_url, error) != 0) {
        log_msg(ll_error, "Failed to initialize Bitty client");
        return -1;
    }

    // Start the main event loop
    loop = net_event_init(EVENT_MAX, error);
    if (loop == NULL) {
        error->any_err = 1;
        error->ecode = ERR_EVENTLOOP_FAILED;
        log_msg(ll_error, "Failed to init the event loop");
        return -1;
    }

    return 0;
}

// int bitty_tracker_get_peers(net_event_loop* loop, byte_buffer* buffer,tracker_info* ti, net_connection* nc, error_t* err){
//
//     int res1 = tracker_get_peers(loop, buffer, ti, &nc, err);
//     if (res1 == -1)
//         return -1;
//
//     return 0;
// }

int bitty_parse_response(byte_buffer bb,byte_dict** out, error_t* err) {
    byte_buffer* bout;
    byte_dict* d = calloc(1, sizeof(byte_dict));

    int tr_res = tracker_parse_tracker_response(bb, &bout, err);
    if(tr_res == -1){
        return -1;
    }
    log_msg(ll_info, "%.*s", bout->len, bout->data);

    int ben_parse = bencode_parse_dict(bout, &d, err);
    if(ben_parse == -1){
        return -1;
    }
    *out = d;

    return ben_parse;
    // going for parsed in peers section
}
