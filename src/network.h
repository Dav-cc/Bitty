#ifndef BITTY_NET_H
#define BITTY_NET_H

#include "log.h"
#include "buffer.h"

#include <sys/epoll.h>

#define Ep_Readable  (0 << 0)
#define Ep_Writeable (0 << 1)

#define CONN_BUFF_LEN 4096

typedef enum{
    NET_IO_DATA,
    NET_IO_AGAIN,
    NET_IO_CLOSED,
    NET_IO_COMPLETE,
    NET_IO_ERROR
} io_state;

typedef struct {
    int epoll_fd;
    struct epoll_event *evs;
    size_t events_cap;
} net_event_loop;


typedef struct {
    int conn_fd;
    byte_buffer read_buf;  // connection owns this buffers 
    byte_buffer write_buf;

    // Will be expanded
    error_t err;
} net_connection;



io_state net_connect(const char* ip, const char* port, error_t *err);
io_state net_read(net_connection* nc);
io_state net_write(net_connection* nc);

net_event_loop* net_event_init(size_t max_events, error_t* err);
int net_event_add(net_event_loop* l, int fd, uint32_t flags, error_t* err);
int net_event_mod(net_event_loop* l, int fd, uint32_t flags, error_t* err);
int net_event_del(net_event_loop* l, int fd, error_t* err);

net_connection* net_connection_init(int fd);
void net_connection_destroy(net_connection* nc);

#endif
