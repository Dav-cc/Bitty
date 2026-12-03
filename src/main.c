#include "bitty.h"
#include "log.h"
#include "network.h"
#include "peer.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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
    if (!tracker_torrent_file) {
        log_msg(ll_error, "Missing torrent file");
        log_msg(ll_error, "Usage: %s [--tracker <tracker_url>] <torrent_file>", argv[0]);
        return -1;
    }

    // int bf_parse = bitty_parse_file(tracker_torrent_file, &tm, &ti, &bout, custom_tracker, tracker_url, &err);
    // if (bf_parse != 0) {
    //     log_msg(ll_error, "Error parsing torrent file: %d", err.ecode);
    //     return -1;
    // }

    int bt_run = bitty_run(l, tracker_torrent_file, &tm, &ti, &bout, custom_tracker, tracker_url, &err);
    if (bt_run != 0) {
        log_msg(ll_error, "Error running Bitty: %d", err.ecode);
        return -1;
    }

    int res1 = tracker_get_peers(l, bout, ti, &nc, &err);
    if (res1 == -1)
        return -1;

    while (l->is_running) {
        int a = net_event_loop_process(l, &err);
        if (a == -1) {
            return -1;
        }
    }
    log_msg(ll_info, "Event Loop stoped");

    return 0;
}
