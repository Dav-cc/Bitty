#include "network.h"
#include "buffer.h"
#include "log.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

io_state net_connect(const char* ip, const char* port, error_t* err) {
    struct sockaddr_in bitty_addr;
    socklen_t b_len = sizeof(bitty_addr);
    int sockfd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (sockfd < 0) {
        err->any_err = 1;
        err->ecode = ERR_SOCKET_CREATION;
        return -1;
    }
    bitty_addr.sin_family = AF_INET;
    bitty_addr.sin_port = htons(strtol(port, NULL, 10));
    if (inet_pton(AF_INET, ip, &bitty_addr.sin_addr) != 1) {
        close(sockfd);
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
        return -1;
    }
    int connfd = connect(sockfd, (struct sockaddr*)&bitty_addr, b_len);
    if (connfd == -1) {
        close(sockfd);
        err->any_err = 1;
        err->ecode = ERR_CONNECTION_FAILED;
        return -1;
    }
    return sockfd;
}

io_state net_read(net_connection* nc) {
    ssize_t recived = 0;
    while (nc->read_buf.offset < nc->read_buf.len) {
        recived =
            read(nc->conn_fd, (char*)nc->read_buf.data + nc->read_buf.offset, nc->read_buf.len - nc->read_buf.offset);

        if (recived == 0)
            return NET_IO_CLOSED;

        if (recived == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return NET_IO_AGAIN;
            } else if (errno == EINTR) {
                continue;
            } else {
                nc->err.any_err = 1;
                nc->err.ecode = ERR_IO;
                return NET_IO_ERROR;
            }
        }
        nc->read_buf.offset += recived;
    }
    return NET_IO_DATA;
}

io_state net_write(net_connection* nc) {
    ssize_t writed = 0;
    while ((size_t)writed >= nc->write_buf.len) {
        writed = read(nc->conn_fd, (char*)nc->write_buf.data + nc->write_buf.offset,
                      nc->write_buf.len - nc->write_buf.offset);
        if (writed == 0)
            return NET_IO_CLOSED;
        if (writed == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return NET_IO_AGAIN;
            } else if (errno == EINTR) {
                continue;
            } else {
                nc->err.any_err = 1;
                nc->err.ecode = ERR_IO;
                return NET_IO_ERROR;
            }
        }
        nc->write_buf.offset += writed;
    }
    return NET_IO_DATA;
}

net_event_loop* net_event_init(size_t max_events, error_t* err) {
    net_event_loop* l = calloc(1, sizeof(net_event_loop));
    if (!l) {
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        return NULL;
    }
    l->evs = calloc(max_events, sizeof(struct epoll_event));
    if (!l->evs) {
        free(l);
        err->any_err = 1;
        err->ecode = ERR_OUT_OF_MEMORY;
        return NULL;
    }
    l->events_cap = max_events;

    l->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (l->epoll_fd == -1) {
        free(l->evs);
        free(l);
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return NULL;
    }

    log_msg(ll_info, "Event Loop Created");
    return l;
}

int net_event_add(net_event_loop* l, int fd, uint32_t flags, error_t* err) {
    struct epoll_event ee = {0};

    if (flags & Ep_Readable)
        ee.events |= EPOLLIN;
    if (flags & Ep_Writeable)
        ee.events |= EPOLLOUT;

    if (epoll_ctl(l->epoll_fd, EPOLL_CTL_ADD, fd, &ee) == -1) {
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return -1;
    }
    return 1;
}

int net_event_mod(net_event_loop* l, int fd, uint32_t flags, error_t* err) {
    struct epoll_event ee = {0};

    if (flags & Ep_Readable)
        ee.events = EPOLLIN;
    if (flags & Ep_Writeable)
        ee.events = EPOLLOUT;

    if (epoll_ctl(l->epoll_fd, EPOLL_CTL_MOD, fd, &ee) == -1) {
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return -1;
    }
    return 1;
}

int net_event_del(net_event_loop* l, int fd, error_t* err) {
    if (epoll_ctl(l->epoll_fd, EPOLL_CTL_DEL, fd, NULL) == -1) {
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return -1;
    }
    return 1;
}

void eventloop_destroy(net_event_loop* el) {
    if (!el)
        return;
    free(el->evs);
    if (el->epoll_fd >= 0)
        close(el->epoll_fd);
    free(el);
}

int net_event_loop_process(net_event_loop* l) {
    int nvnts = 0;
    nvnts = epoll_wait(l->epoll_fd, l->evs, l->events_cap, -1);
    if (nvnts == -1) {
        return -1;
    }
    for (int i = 0; i < nvnts; i++) {
        struct epoll_event* ee = &l->evs[i];
        net_connection* n = ee->data.ptr;
        uint32_t flag = ee->events;

        if ((flag & EPOLLERR) || (flag & EPOLLHUP)) {
            log_msg(ll_error, "Error in event loop");
            continue;
        }
        if (flag & EPOLLIN) {
            net_read(n);
        }
        if (flag & EPOLLOUT) {
            net_write(n);
        }
    }
    return 0;
}

net_connection* net_connection_init(int fd) {
    net_connection* nc = calloc(1, sizeof(net_connection));
    if (!nc)
        return NULL;
    if (buffer_init(&nc->read_buf, CONN_BUFF_LEN) == -1) {
        return NULL;
    }
    if (buffer_init(&nc->write_buf, CONN_BUFF_LEN) == -1) {
        byte_buffer_destroy(&nc->read_buf);
        return NULL;
    }
    nc->conn_fd = fd;
    return nc;
}

void net_connection_destroy(net_connection* nc) {
    byte_buffer_destroy(&nc->read_buf);
    byte_buffer_destroy(&nc->write_buf);
    close(nc->conn_fd);
    free(nc);
}
