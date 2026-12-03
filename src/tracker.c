#include "tracker.h"
#include "bencode.h"
#include "bitty.h"
#include "buffer.h"
#include "byte.h"
#include "log.h"
#include "network.h"
#include "peer.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

tracker_path* parse_tracker_url(const uint8_t* url, size_t url_len, error_t* err) {
    size_t offset = 0;

    tracker_path* tp = malloc(sizeof(tracker_path));
    if (!tp) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        log_msg(ll_error, "memory allocation failed for malloc in parse_tracker_url");
        return NULL;
    }
    const uint8_t* protocol = url;
    if (memmem(protocol, url_len, "http://", 7) == protocol) {
        tp->prtcl = TRACKER_HTTP;
        tp->announce.data = url;
        tp->announce.length = url_len;
        offset += 7;

    } else if (memmem(protocol, url_len, "udp://", 6) == protocol) {
        tp->prtcl = TRACKER_UDP;
        tp->announce.data = url;
        tp->announce.length = url_len;
        offset += 6;

    } else {
        err->any_err = 1;
        err->ecode = ERR_INVALID_URL;
        log_msg(ll_error, "invalid tracker url");
        free(tp);
        return NULL;
    }

    tp->host.data = url + offset;

    uint8_t* col = memmem(url + offset, url_len - offset, ":", 1);
    uint8_t* slash = memmem(url + offset, url_len - offset, "/", 1);

    if (!col || !slash || col > slash) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_URL;
        log_msg(ll_error, "invalid tracker url");
        free(tp);
        return NULL;
    }

    tp->host.length = col - (url + offset);
    offset += tp->host.length + 1;

    tp->port = strtol((const char*)(url + offset), NULL, 10);
    offset = (slash - url);
    tp->path.data = url + offset;
    tp->path.length = url_len - offset;

    return tp;
}

int tracker_create_tracker_info(torrent_metadata* tm, uint8_t* peer_id, tracker_info** out, int custome_url, const char* tracker_utl, error_t* err) {
    tracker_info* ti = malloc(sizeof(tracker_info));
    if (!ti) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        log_msg(ll_error, "memory allocation failed for malloc in tcti");
        return -1;
    }

    memcpy(ti->info_hash, tm->info_hash, 20);
    memcpy(ti->peer_id, peer_id, 20);
    ti->left = tm->info.length;
    ti->tm = tm;
    *out = ti;

    if (custome_url) {
        ti->track_path = parse_tracker_url((const uint8_t*)tracker_utl, strlen(tracker_utl), err);
    } else {
        ti->track_path = parse_tracker_url(tm->announce.data, tm->announce.length, err);
    }
    if (!ti->track_path) {
        goto cleanup;
    }

    // default torrent port
    ti->port = 6881;

    ti->downloaded = 0;
    ti->uploaded = 0;


    ti->left = tm->info.length;

    *out = ti;
    return 0;

cleanup:
    err->any_err = 1;
    err->ecode = ERR_OUT_OF_MEMORY;
    log_msg(ll_error, "memory allocation failed");
    free(ti);
    return -1;
}

int tracker_create_http_url(tracker_info* info, byte_buffer** out, error_t* err) {
    byte_buffer* buf = byte_buffer_init(URL_LEN_MAX, URL_LEN_MAX);
    if (!buf) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        log_msg(ll_error, "memory allocation failed for buffer_create in "
                          "tracker_create_http_url");
        return -1;
    }
    char* encoded_info_hash = calloc(1, 20);
    if (encoded_info_hash == NULL)
        return -1;

    char* encoded_peer_id = calloc(1, 20);
    if (encoded_peer_id == NULL)
        return -1;

    char port_str[6];
    char bdownload[20];
    char bleft[20];
    char upload[20];
    snprintf(port_str, sizeof(port_str), "%d", info->port); // 6881 usual torrent port
    snprintf(bdownload, sizeof(bdownload), "%zu", info->downloaded);
    snprintf(bleft, sizeof(bleft), "%zu", info->left);
    snprintf(upload, sizeof(upload), "%zu", info->uploaded);

    encoded_info_hash = raw_byte_to_percent_encoding(info->info_hash, 20);
    encoded_peer_id = raw_byte_to_percent_encoding(info->peer_id, 20);

    byte_buffer_append(buf, (const char*)info->track_path->path.data, info->track_path->path.length);
    byte_buffer_append(buf, "?info_hash=", 11);

    byte_buffer_append(buf, encoded_info_hash, strlen(encoded_info_hash));
    byte_buffer_append(buf, "&peer_id=", 9);
    byte_buffer_append(buf, encoded_peer_id, strlen(encoded_peer_id));
    byte_buffer_append(buf, "&port=", 6);
    byte_buffer_append(buf, port_str, strlen(port_str));
    byte_buffer_append(buf, "&downloaded=", 12);
    byte_buffer_append(buf, bdownload, strlen(bdownload));
    byte_buffer_append(buf, "&uploaded=", 10);
    byte_buffer_append(buf, upload, strlen(upload));
    byte_buffer_append(buf, "&left=", 6);
    byte_buffer_append(buf, bleft, strlen(bleft));
    byte_buffer_append(buf, "&compact=1", 10);
    byte_buffer_append(buf, "&event=started", 14);

    free(encoded_info_hash);
    free(encoded_peer_id);
    *out = buf;
    return 0;
}

int tracker_get_peers(net_event_loop* l, byte_buffer* bb, tracker_info* ti, net_connection** out, error_t* err) {
    int fd = -1;
    char port_str[6];
    char host[256];

    if (bb == NULL || ti == NULL) {
        return -1;
    }
    size_t host_len = ti->track_path->host.length;
    if (host_len >= sizeof(host))
        host_len = sizeof(host) - 1;

    memcpy(host, ti->track_path->host.data, host_len);

    host[host_len] = '\0';

    snprintf(port_str, sizeof(port_str), "%hu", ti->track_path->port);

    io_state istate = net_connect(host, port_str, 1, &fd, err);
    if (istate == NET_IO_ERROR) {
        log_msg(ll_error, "error in connecting to tracker");
        return -1;
    }
    log_msg(ll_info, "tracker connection state: %d fd=%d", istate, fd);

    net_connection* nc = net_connection_init(fd);
    if (!nc) {
        close(fd);
        return -1;
    }

    nc->connecting = (istate == NET_IO_AGAIN);
    nc->ti = ti;
    nc->on_read = tracker_on_read;
    nc->on_write = tracker_on_write;

    log_msg(ll_info, "connecting: %d, fd: %d", nc->connecting, nc->conn_fd);

    byte_buffer_append(&nc->write_buf, "GET ", 4);
    byte_buffer_append(&nc->write_buf, (const char*)bb->data, bb->offset);
    byte_buffer_append(&nc->write_buf, " HTTP/1.1", 9);
    byte_buffer_append(&nc->write_buf, "\r\n", 2);
    byte_buffer_append(&nc->write_buf, "Host: ", 6);
    byte_buffer_append(&nc->write_buf, (const char*)ti->track_path->host.data, ti->track_path->host.length);
    byte_buffer_append(&nc->write_buf, ":", 1);
    byte_buffer_append(&nc->write_buf, port_str, strlen(port_str));
    byte_buffer_append(&nc->write_buf, "\r\n", 2);
    byte_buffer_append(&nc->write_buf, "Connection:", 11);
    byte_buffer_append(&nc->write_buf, " close", 6);
    byte_buffer_append(&nc->write_buf, "\r\n", 2);
    byte_buffer_append(&nc->write_buf, "User-Agent: Bitty/0.0.1", 23);
    byte_buffer_append(&nc->write_buf, "\r\n\r\n", 4);

    // nc->write_buf.offset = 0;
    nc->write_buf.len = nc->write_buf.offset;
    nc->write_buf.offset = 0;
    /*
     * change mod to EPOLLOUT and give this to event loop to do the job
     */
    log_msg(ll_info, "%.*s", nc->write_buf.len, nc->write_buf.data);
    net_event_add(l, nc, Ep_Writeable, err);

    *out = nc;
    return 0;
}

int tracker_on_read(net_event_loop* l, net_connection* n, error_t* err) {
    // this function get list of peers from tracker and should parse them but for now we simply return 0;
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

    // in here our request is recived and should parsed  after that we dont need this nc again
    byte_dict* d_out;

    int parse_res = bitty_parse_response(n->read_buf, &d_out, &n->err);
    // int parse_res = tracker_parse_tracker_response(n->read_buf, &n->err);
    if (parse_res == -1) {
        log_msg(ll_info, "-1");
        return -2;
    }
    tracker_info* ti = n->ti;
    torrent_metadata* tm = ti ? ti->tm : NULL;
    uint8_t* our_pid = ti ? ti->peer_id : NULL;
    peer_info* pi;
    int p_res = peers_make_peers(l, &d_out, &pi, tm, our_pid, err);
    if (p_res == -1) {
        log_msg(ll_info, "-1");
        return -2;
    }

    return -1; // so the event loop destroys it
}

int tracker_parse_tracker_response(byte_buffer bb, byte_buffer** out, error_t* err) {
    size_t local_offset = 0;

    // first of all we find first line of the response , then seprate the {{Http version(sp)Status
    // Code(sp)Reason(CRLF)}}
    // log_msg(ll_info, "%.*s", bb.len, bb.data);

    log_msg(ll_info, "%.*s", bb.len, bb.data);
    uint8_t* e_resline = memmem(bb.data + local_offset, bb.len - local_offset, "\r\n", 2);
    if (!e_resline) {
        log_msg(ll_error, "Invalid respone from tracker");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }

    if (memcmp(bb.data + local_offset, "HTTP/1.1", 8) != 0) {
        log_msg(ll_error, "Invalid Http version");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }
    local_offset += (8 + 1); // +1 for space that e_resline points to

    char* sp2;
    long stat_code = strtol((const char*)bb.data + local_offset, &sp2, 10);
    if (sp2 == (char*)bb.data + local_offset) {
        log_msg(ll_error, "Invalid Http Status code");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }
    if (stat_code != 200) {
        log_msg(ll_error, "Tracekr Not OK");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }
    local_offset += (3 + 1); // +1 is for space

    // start of headers
    uint8_t* s_headers = e_resline + 2;
    char *con_hdr, *con_hdr_ptr;

    while (s_headers < bb.data + bb.len) {
        uint8_t* e_hdr = memmem(s_headers, bb.len - (s_headers - bb.data), "\r\n", 2);
        if (!e_hdr) {
            log_msg(ll_error, "Invalid respone from tracker");
            err->any_err = 1;
            err->ecode = ERR_INVALID_TRACKER_RESPONSE;
            return -1;
        }
        if (e_hdr == s_headers) {
            // end of headers
            break;
        }
        if (memcmp(s_headers, "Content-Length:", 15) == 0) {
            con_hdr = (char*)s_headers;
        }
        s_headers = e_hdr + 2;
    }

    if (!con_hdr) {
        log_msg(ll_error, "Tracker response has no headers in it");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }
    con_hdr_ptr = con_hdr;
    con_hdr_ptr += 15; // move pointer to after "Content-Length:"

    size_t recived_con = strtol(con_hdr_ptr, NULL, 10);
    if (recived_con == bb.len - (bb.data - s_headers)) {
        log_msg(ll_info, "Recived whole trackers response");
    }

    log_msg(ll_info, "Trackers Response : %ld", stat_code);

    uint8_t* s_body = memmem(bb.data + local_offset, bb.len - local_offset, "\r\n\r\n", 4);
    if (!s_body) {
        log_msg(ll_error, "Invalid respone from tracker");
        err->any_err = 1;
        err->ecode = ERR_INVALID_TRACKER_RESPONSE;
        return -1;
    }
    local_offset = (s_body - bb.data) + 4; // +4 for \r\n\r\n

    byte_buffer* buf_out = byte_buffer_init(2048, 2048);
    buf_out->data = s_body + 4;
    buf_out->len = recived_con;

    log_msg(ll_info, "content-length:%ld", recived_con);

    *out = buf_out;
    return 0;
}

int tracker_on_write(net_event_loop* l, net_connection* nc, error_t* err) {
    io_state is = net_write(nc);
    if (is == NET_IO_ERROR) {
        return -1;
    } else if (is == NET_IO_AGAIN) {
        return 1;
    } else if (is == NET_IO_COMPLETE) {
        return 0;
    }
    (void)l;
    (void)err;
    return -1;
}
