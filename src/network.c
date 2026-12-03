#include "network.h"
#include "buffer.h"
#include "log.h"
#include "peer.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

int peer_connect(uint32_t ip, uint16_t port, int* out_fd, error_t* err) {
    log_msg(ll_info, "peer_connect--ip = %zu, port = %zu", ip, port);
    struct sockaddr_in bitty_addr = {0};
    int fd = -1;
    int res_val = -3;

    bitty_addr.sin_family = AF_INET;

    bitty_addr.sin_addr.s_addr = ip;
    bitty_addr.sin_port = port;

    fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);

    if (fd == -1) {
        err->any_err = 1;
        err->ecode = ERR_SOCKET_CREATION;
        return -1;
    }

    int ret = connect(fd, (struct sockaddr*)&bitty_addr, sizeof(bitty_addr));

    if (ret == 0)
        res_val = 0;
    else if (ret == -1 && errno == EINPROGRESS) {
        res_val = -1;

    } else {
        close(fd);
        err->any_err = 1;
        err->ecode = ERR_CONNECTION_FAILED;
        return NET_IO_ERROR;
    }

    if (fd == -1) {
        err->any_err = 1;
        err->ecode = ERR_CONNECTION_FAILED;
        return NET_IO_ERROR;
    }

    *out_fd = fd;

    return res_val;
}

io_state net_connect(const char* ip, const char* port, int no_ip, int* out_fd, error_t* err) {
    struct sockaddr_in bitty_addr = {0};
    struct addrinfo hints = {0};
    struct addrinfo* res = NULL;
    io_state connect_state = NET_IO_DATA;

    int fd = -1;

    *out_fd = -1;

    if (no_ip) {
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        int ret = getaddrinfo(ip, port, &hints, &res);

        if (ret != 0) {
            err->any_err = 1;
            err->ecode = ERR_INVALID_IP_ADDRESS;
            return NET_IO_ERROR;
        }

        for (struct addrinfo* p = res; p != NULL; p = p->ai_next) {
            fd = socket(p->ai_family, p->ai_socktype | SOCK_NONBLOCK, p->ai_protocol);

            if (fd == -1)
                continue;

            int ret = connect(fd, p->ai_addr, p->ai_addrlen);
            log_msg(ll_info, "connect result: %d, errno: %d\n", ret, errno);

            if (ret == 0) {
                connect_state = NET_IO_DATA;
                break;
            }

            if (ret == -1 && errno == EINPROGRESS) {
                connect_state = NET_IO_AGAIN;
                break;
            }

            close(fd);
            fd = -1;
        }

        freeaddrinfo(res);

    } else {
        bitty_addr.sin_family = AF_INET;

        char* endptr;
        long port_num = strtol(port, &endptr, 10);

        if (*port == '\0' || *endptr != '\0' || port_num < 1 || port_num > 65535) {
            err->any_err = 1;
            err->ecode = ERR_INVALID_IP_ADDRESS;
            return NET_IO_ERROR;
        }

        bitty_addr.sin_port = htons((uint16_t)port_num);

        if (inet_pton(AF_INET, ip, &bitty_addr.sin_addr) != 1) {
            err->any_err = 1;
            err->ecode = ERR_INVALID_IP_ADDRESS;
            return NET_IO_ERROR;
        }

        fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);

        if (fd == -1) {
            err->any_err = 1;
            err->ecode = ERR_SOCKET_CREATION;
            return NET_IO_ERROR;
        }

        int ret = connect(fd, (struct sockaddr*)&bitty_addr, sizeof(bitty_addr));

        if (ret == 0) {
            connect_state = NET_IO_DATA;
        } else if (ret == -1 && errno == EINPROGRESS) {
            connect_state = NET_IO_AGAIN;
        } else {
            close(fd);
            err->any_err = 1;
            err->ecode = ERR_CONNECTION_FAILED;
            return NET_IO_ERROR;
        }
    }

    if (fd == -1) {
        err->any_err = 1;
        err->ecode = ERR_CONNECTION_FAILED;
        return NET_IO_ERROR;
    }

    *out_fd = fd;

    return connect_state;
}

io_state net_read(net_connection* nc, int* can_read) {
    ssize_t recived = 0;
    while (nc->read_buf.offset < nc->read_buf.cap) {
        recived = read(nc->conn_fd, (char*)nc->read_buf.data + nc->read_buf.offset, nc->read_buf.cap - nc->read_buf.offset);
        log_msg(ll_info, "read() returned: %zd", recived);
        // tracker_parse_tracker_response(&nc->read_buf, &nc->err);
        if (recived > 0)
            *can_read = 1;

        if (recived == 0)
            return NET_IO_CLOSED;

        if (recived == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return *can_read ? NET_IO_DATA : NET_IO_AGAIN;

            } else if (errno == EINTR) {
                continue;
            } else {
                nc->err.any_err = 1;
                nc->err.ecode = ERR_IO;
                return NET_IO_ERROR;
            }
        }
        nc->read_buf.offset += recived;
        nc->read_buf.len = nc->read_buf.offset;
    }
    if (recived > 0)
        *can_read = 1;
    return NET_IO_DATA;
}

io_state net_write(net_connection* nc) {
    ssize_t writed = 0;
    while (nc->write_buf.offset < nc->write_buf.len) {
        writed = write(nc->conn_fd, (char*)nc->write_buf.data + nc->write_buf.offset, nc->write_buf.len - nc->write_buf.offset);
        log_msg(ll_info, "send returned: %zd", writed);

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
    return NET_IO_COMPLETE;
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

    l->is_running = 1;

    l->epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (l->epoll_fd == -1) {
        free(l->evs);
        free(l);
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return NULL;
    }

    return l;
}

int net_event_add(net_event_loop* l, net_connection* nc, uint32_t flags, error_t* err) {
    struct epoll_event ee = {0};
    ee.data.ptr = nc;

    if (flags & Ep_Readable)
        ee.events |= EPOLLIN;
    if (flags & Ep_Writeable)
        ee.events |= EPOLLOUT;

    if (epoll_ctl(l->epoll_fd, EPOLL_CTL_ADD, nc->conn_fd, &ee) == -1) {
        err->any_err = 1;
        err->ecode = ERR_EPOLL;
        return -1;
    }
    log_msg(ll_info, "socket registered: fd=%d", nc->conn_fd);
    return 1;
}

int net_event_mod(net_event_loop* l, net_connection* nc, uint32_t flags, error_t* err) {
    struct epoll_event ee = {0};
    ee.data.ptr = nc;

    if (flags & Ep_Readable)
        ee.events |= EPOLLIN;
    if (flags & Ep_Writeable)
        ee.events |= EPOLLOUT;

    if (epoll_ctl(l->epoll_fd, EPOLL_CTL_MOD, nc->conn_fd, &ee) == -1) {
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

int net_event_loop_process(net_event_loop* l, error_t* err) {
    int nvnts = 0;
    nvnts = epoll_wait(l->epoll_fd, l->evs, l->events_cap, -1);
    if (nvnts == -1) {
        if (errno == EINTR) {
            return 0;
        }
        log_msg(ll_error, "epoll_wait failed: %s", strerror(errno));
        return -1;
    }

    for (int i = 0; i < nvnts; i++) {
        struct epoll_event* ee = &l->evs[i];
        net_connection* n = ee->data.ptr;
        uint32_t flag = ee->events;

        if (flag & (EPOLLERR | EPOLLHUP)) {
            net_event_del(l, n->conn_fd, err);
            net_connection_destroy(n);
            continue;
        }

        else if (flag & EPOLLOUT) {
            if (n->connecting) {
                int so_error = 0;
                socklen_t len = sizeof(so_error);
                if (getsockopt(n->conn_fd, SOL_SOCKET, SO_ERROR, &so_error, &len) < 0) {
                    log_msg(ll_info, "SO_ERROR: %d (%s)", so_error, strerror(so_error));
                    log_msg(ll_error, "get sockopt failed:%s", strerror(errno));
                    net_event_del(l, n->conn_fd, err);
                    net_connection_destroy(n);
                    continue;
                }
                if (so_error != 0) {
                    log_msg(ll_error, "peer connection failed:%s", strerror(so_error));
                    net_event_del(l, n->conn_fd, err);
                    net_connection_destroy(n);
                    continue;
                }
                n->connecting = 0;
                if (n->peer) {
                    ((peer_state*)n->peer)->ps = PEER_CONNECTED;
                }
            }

            if (n->on_write) {
                log_msg(ll_info, "EPOLLOUT: fd=%d connecting=%d peer=%p", n->conn_fd, n->connecting, n->peer);

                int w_state = n->on_write(l, n, err);
                if (w_state == 0) {
                    net_event_mod(l, n, Ep_Readable, err);
                } else if (w_state == 1) {
                    continue;
                } else {
                    net_event_del(l, n->conn_fd, err);
                    net_connection_destroy(n);
                    continue;
                }
            }
        }

        else if (flag & EPOLLIN) {
            if (n->on_read) {
                int result = n->on_read(l, n, err);
                if (result == -1) {
                    log_msg(ll_error, "socket closed or there is no data to sent:%s", strerror(errno));
                    net_event_del(l, n->conn_fd, err);
                    net_connection_destroy(n);
                    continue;
                } else if (result == 1) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

net_connection* net_connection_init(int fd) {
    net_connection* nc = calloc(1, sizeof(net_connection));
    if (!nc)
        return NULL;
    if (buffer_init(&nc->read_buf, CONN_BUFF_LEN) == -1) {
        free(nc);
        return NULL;
    }
    if (buffer_init(&nc->write_buf, CONN_BUFF_LEN) == -1) {
        byte_buffer_destroy(&nc->read_buf);
        free(nc);
        return NULL;
    }
    nc->conn_fd = fd;
    return nc;
}

void net_connection_destroy(net_connection* nc) {
    close(nc->conn_fd);
    free(nc);
}
