#ifndef BITTY_BUFFER_H
#define BITTY_BUFFER_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    const uint8_t* data;
    size_t cap;
    size_t len;
    size_t offset;
} byte_buffer;

int buffer_init(byte_buffer* buffer_addr, size_t cap);
byte_buffer* byte_buffer_init(size_t cap, size_t data_len);
byte_buffer* byte_buffer_read_file(const char* filepath);
void byte_buffer_destroy(byte_buffer* bb);
void byte_buffer_append(byte_buffer* bb, const char* data, size_t len);

#endif // BITTY_BUFFER_H
