#ifndef BITTY_NET_H
#define BITTY_NET_H

#include "buffer.h"
#include "log.h"
#include <sys/epoll.h>

#define Ep_Readable (1 << 0)
#define Ep_Writeable (1 << 1)
#define CONN_BUFF_LEN 4096

typedef struct net_event_loop net_event_loop;
typedef struct net_connection_t net_connection;

typedef int (*on_read_callback)(net_event_loop* loop, net_connection* nc, error_t* err);

typedef enum { NET_IO_DATA, NET_IO_AGAIN, NET_IO_CLOSED, NET_IO_COMPLETE, NET_IO_ERROR } io_state;

struct net_event_loop {
    int epoll_fd;
    int is_running;
    struct epoll_event* evs;
    size_t events_cap;
}; 

struct net_connection_t {
    int conn_fd;
    byte_buffer read_buf; // connection owns this buffers
    byte_buffer write_buf;

    on_read_callback on_read;
    on_read_callback on_write;

    int connecting;

    error_t err;
    void* peer;
    void* ti;
    void* peer_state;
};

int peer_connect(uint32_t ip, uint16_t port, int* out_fd, error_t* err);
io_state net_connect(const char* ip, const char* port, int no_ip, int* out_fd, error_t* err);
io_state net_read(net_connection* nc, int* can_read);
io_state net_write(net_connection* nc);

net_event_loop* net_event_init(size_t max_events, error_t* err);
int net_event_add(net_event_loop* l, net_connection* nc, uint32_t flags, error_t* err);
int net_event_mod(net_event_loop* l, net_connection* nc, uint32_t flags, error_t* err);
int net_event_del(net_event_loop* l, int fd, error_t* err);

net_connection* net_connection_init(int fd);
void net_connection_destroy(net_connection* nc);
int net_event_loop_process(net_event_loop* l, error_t* err);

#endif
