#include "peer.h"
#include "bencode.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

int peers_make_peers(byte_dict** dict, peer_info** out, error_t* err) {
    // extract peers list from dict
    byte_dict* dict_peers;

    int d_res = find_dict_val(*dict, "peers", &dict_peers, err);
    if (d_res != 0) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
    }
    if (dict_peers->val.s.length % 6) {
        err->any_err = 1;
        err->ecode = ERR_INVALID_IP_ADDRESS;
    }
    size_t peers_count = dict_peers->val.s.length / 6;

    peer_info* head = NULL;
    peer_info* tail = NULL;

    log_msg(ll_info, "peers count:%d", peers_count);

    uint8_t* j = (uint8_t*)dict_peers->val.s.data;

    for (size_t k = 0; k < peers_count; k++) {
        peer_info* node = calloc(1, sizeof(peer_info));
        if (!node) {
            while (head) {
                peer_info* next = head->next;
                free(head);
                head = next;
            }
            return -1;
        }
        node->p_addr.sin_family = AF_INET;

        memcpy(&node->p_addr.sin_addr.s_addr, j, 4);

        uint16_t port = ((uint16_t)j[4] << 8) | j[5];
        node->p_addr.sin_port = htons(port);

        if (!head) {
            head = node;
        } else {
            tail->next = node;
        }
        tail = node;

        j += 6;

    }
    *out = head;
    return 0;
}
