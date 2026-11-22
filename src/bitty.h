#ifndef BITTY_H
#define BITTY_H

#include "bencode.h"
#include "buffer.h"
#include "byte.h"
#include "network.h"
#include "tracker.h"

int bitty_run(net_event_loop* loop, const char* path, torrent_metadata** metadata, tracker_info** ti, byte_buffer** bout, int custom_tracker, const char* tracker_url, error_t* error);

int bitty_parse_file(const char* path, torrent_metadata** metadata, tracker_info** ti, byte_buffer** bout, int custom_tracker, const char* tracker_url, error_t* error);

int bitty_parse_response(byte_buffer bb, byte_dict** out, error_t* err);
#endif
