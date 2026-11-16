#include "tracker.h"
#include "bencode.h"
#include "buffer.h"
#include "byte.h"
#include "log.h"
#include "network.h"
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

int tracker_create_tracker_info(torrent_metadata* tm, uint8_t* peer_id, tracker_info** out,int custome_url, const char* tracker_utl, error_t* err) {
    tracker_info* ti = malloc(sizeof(tracker_info));
    if (!ti) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        log_msg(ll_error, "memory allocation failed for malloc in tcti");
        return -1;
    }

    if(custome_url) {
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

    ti->encoded_info_hash = raw_byte_to_percent_encoding(tm->info_hash, 20);
    if (ti->encoded_info_hash == NULL) {
        goto cleanup;
    }

    ti->encoded_peer_id = raw_byte_to_percent_encoding(peer_id, 20);
    if (ti->encoded_peer_id == NULL) {
        goto cleanup;
    }

    ti->left = tm->info.length;

    *out = ti;
    return 0;

cleanup:
    err->any_err = 1;
    err->ecode = ERR_OUT_OF_MEMORY;
    log_msg(ll_error, "memory allocation failed");
    free(ti->encoded_info_hash);
    free(ti->encoded_peer_id);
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
    char port_str[6];
    char bdownload[20];
    char bleft[20];
    char upload[20];
    snprintf(port_str, sizeof(port_str), "%d", info->port); // 6881 usual torrent port
    snprintf(bdownload, sizeof(bdownload), "%zu", info->downloaded);
    snprintf(bleft, sizeof(bleft), "%zu", info->left);
    snprintf(upload, sizeof(upload), "%zu", info->uploaded);

    byte_buffer_append(buf, (const char*)info->track_path->path.data, info->track_path->path.length);
    byte_buffer_append(buf, "?info_hash=", 11);
    byte_buffer_append(buf, info->encoded_info_hash, strlen(info->encoded_info_hash));
    byte_buffer_append(buf, "&peer_id=", 9);
    byte_buffer_append(buf, info->encoded_peer_id, strlen(info->encoded_peer_id));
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

    log_msg(ll_info, "url created");
    log_msg(ll_info, "%.*s", buf->offset, buf->data);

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
    log_msg(ll_info, "net_connect state: %d", istate);

    net_connection* nc = net_connection_init(fd);
    if (!nc) {
        close(fd);
        return -1;
    }

    nc->connecting = (istate == NET_IO_AGAIN);
    nc->protocol_ctx = ti;
    nc->on_read = tracker_on_read;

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

    log_msg(ll_info, "--%.*s--", nc->write_buf.offset, nc->write_buf.data);

    // nc->write_buf.offset = 0;
    nc->write_buf.len = nc->write_buf.offset;
    nc->write_buf.offset = 0;
    /*
     * change mod to EPOLLOUT and give this to event loop to do the job
     */
    net_event_add(l, nc, Ep_Writeable, err);

    *out = nc;
    return 0;
}

int tracker_on_read(net_connection* nc) {
    // this function get list of peers from tracker and should parse them but for now we simply return 0;
    io_state is = net_read(nc);
    if (is == NET_IO_ERROR || is == NET_IO_CLOSED) {
        // connection died
        return -1;
    }
    if (is == NET_IO_AGAIN) {
        return 0; // wait for more data
    }

    log_msg(ll_info, "%.*s", nc->read_buf.offset, nc->read_buf.data);
    return 0;
}
