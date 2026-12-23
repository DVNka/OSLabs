#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <netinet/in.h>
#include <stddef.h>
#include <sys/types.h>

enum {
    LINE_CAPACITY = 512,
    LOGIN_LIMIT = 24,
    MESSAGE_LIMIT = 400,
    OUTPUT_CAPACITY = 8192
};

struct input_buffer {
    char data[2 * LINE_CAPACITY];
    size_t length;
};

struct output_buffer {
    char data[OUTPUT_CAPACITY];
    size_t length;
};

struct sockaddr_in loopback_address(void);
int set_nonblocking(int fd);
int configure_connection(int fd);
bool try_again(void);
bool valid_name(const char *name);
ssize_t receive_bytes(int fd, struct input_buffer *input);
int take_line(struct input_buffer *input, char line[LINE_CAPACITY]);
bool queue_line(struct output_buffer *output, const char *line);
int flush_output(int fd, struct output_buffer *output);

#endif
