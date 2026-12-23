#include "net.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>

struct sockaddr_in loopback_address(void){
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(5050),
        .sin_addr = { .s_addr = htonl(INADDR_LOOPBACK) }
    };
    return address;
}

int set_nonblocking(int fd){
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1){
        return -1;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int configure_connection(int fd){
    int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == -1){
        return -1;
    }
    return set_nonblocking(fd);
}

bool try_again(void){
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

bool valid_name(const char *name){
    size_t length = strlen(name);
    if (length == 0 || length > LOGIN_LIMIT){
        return false;
    }
    for (size_t i = 0; i < length; ++i){
        char ch = name[i];
        if ((ch < 'a' || ch > 'z') && (ch < 'A' || ch > 'Z') &&
            (ch < '0' || ch > '9') && ch != '_'){
            return false;
        }
    }
    return true;
}

ssize_t receive_bytes(int fd, struct input_buffer *input){
    ssize_t count = recv(fd, input->data + input->length, sizeof(input->data) - input->length, 0);
    if (count > 0){
        input->length += (size_t)count;
    }
    return count;
}

int take_line(struct input_buffer *input, char line[LINE_CAPACITY]){
    char *end = memchr(input->data, '\n', input->length);
    if (end == NULL){
        return input->length < LINE_CAPACITY ? 0 : -1;
    }
    size_t length = (size_t)(end - input->data);
    if (length >= LINE_CAPACITY || memchr(input->data, '\0', length) != NULL){
        return -1;
    }
    memcpy(line, input->data, length);
    line[length] = '\0';
    input->length -= length + 1;
    memmove(input->data, end + 1, input->length);
    return 1;
}

bool queue_line(struct output_buffer *output, const char *line){
    size_t length = strlen(line);
    if (length + 1 > sizeof(output->data) - output->length){
        return false;
    }
    memcpy(output->data + output->length, line, length);
    output->length += length;
    output->data[output->length++] = '\n';
    return true;
}

int flush_output(int fd, struct output_buffer *output){
    if (output->length == 0){
        return 0;
    }
    ssize_t count = send(fd, output->data, output->length, 0);
    if (count == -1){
        return try_again() ? 0 : -1;
    }
    if (count == 0){
        errno = EIO;
        return -1;
    }
    output->length -= (size_t)count;
    memmove(output->data, output->data + count, output->length);
    return 0;
}
