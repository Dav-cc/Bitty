#include "bitty.h"
#include "byte.h"
#include "log.h"
#include "network.h"
#include "tracker.h"
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "bencode.h"

const char* tracker_url = NULL;
const char* tracker_torrent_file = NULL;

int main(int argc, char** argv) {
    int custom_tracker = 0;
    torrent_metadata* tm = calloc(1, sizeof(torrent_metadata));
    tracker_info* ti = NULL;
    byte_buffer* bout = NULL;
    error_t err;
    net_event_loop* l = net_event_init(2000, &err);
    net_connection* nc = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--tracker") == 0) {
            if (i + 1 >= argc) {
                log_msg(ll_error, "Missing tracker address\n");
                return -1;
            }

            tracker_url = argv[++i];
            custom_tracker = 1;
        } else {
            tracker_torrent_file = argv[i];
        }
    }
    if(!tracker_torrent_file) {
        log_msg(ll_error, "Missing torrent file");
        log_msg(ll_error, "Usage: %s [--tracker <tracker_url>] <torrent_file>", argv[0]);
        return -1;
    }

    int bf_parse = bitty_parse_file(tracker_torrent_file, &tm, &ti, &bout, custom_tracker,tracker_url, &err);
    if (bf_parse != 0) {
        log_msg(ll_error, "Error parsing torrent file: %d", err.ecode);
        return -1;
    }

    int bt_run = bitty_run(l, tracker_torrent_file, &tm, &ti, &bout,custom_tracker, tracker_url, &err);
    if (bt_run != 0) {
        log_msg(ll_error, "Error running Bitty: %d", err.ecode);
        return -1;
    }

    // net_connection* nc = NULL;
    //
    // tracker_info* ti;
    // uint8_t peer_id[20];
    // byte_buffer* bb = NULL;
    //
    //
    // torrent_metadata* tm = calloc(1, sizeof(torrent_metadata));
    // if (!tm) {
    //     return -1;
    // }
    //
    // error_t* err = calloc(1, sizeof(error_t));
    // if (!err) {
    //     return -1;
    // }
    //
    // int res = bencode_parse_metadata("test/debian-13.7.0-amd64-DVD-1.iso.torrent", &tm, err);
    // if (res != 0)
    //     return -1;
    //
    // int pid_res = generate_peer_id(peer_id);
    // if (pid_res < 0)
    //     return -1;
    //
    // int tracker_res = tracker_create_tracker_info(tm, peer_id, &ti, err);
    // if (tracker_res != 0)
    //     return -1;
    //
    // int hres = tracker_create_http_url(ti, &bb, err);
    // if (hres != 0)
    //     return -1;
    //
    //
    // net_event_loop* l = net_event_init(2000, err);

    int res1 = tracker_get_peers(l, bout, ti, &nc, &err);
    if (res1 == -1)
        return -1;


    while (1) {
        int a = net_event_loop_process(l, &err);
        if (a == -1) {
            return -1;
        }
    }

    return 0;
}
