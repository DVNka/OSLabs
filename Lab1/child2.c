#include <stdlib.h>
#include <unistd.h>
#include <ctype.h>
#include <string.h>
#include <errno.h>

void print_error(const char *msg){
    const char *err = strerror(errno);
    write(STDERR_FILENO, msg, strlen(msg));
    write(STDERR_FILENO, ": ", 2);
    write(STDERR_FILENO, err, strlen(err));
    write(STDERR_FILENO, "\n", 1);
}

int write_all(int fd, const char *buf, size_t len){
    size_t done = 0;
    while (done < len){
        ssize_t n = write(fd, buf + done, len - done);
        if (n == -1){
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

int main(void){
    char buf[4096];
    ssize_t n;
    while ((n = read(STDIN_FILENO, buf, sizeof(buf))) > 0){
        for (ssize_t i = 0; i < n; i++){
            if (isspace((unsigned char)buf[i]) && buf[i] != '\n'){
                buf[i] = '_';
            }
        }
        if (write_all(STDOUT_FILENO, buf, (size_t)n) == -1){
            print_error("child2: write");
            return 1;
        }
    }
    if (n == -1){
        print_error("child2: read");
        return 1;
    }
    return 0;
}