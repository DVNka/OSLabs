#include "ipc.h"
#include "worker.h"

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int write_all(int fd, const unsigned char *buf, size_t len){
    size_t done = 0;
    while (done < len){
        ssize_t n = write(fd, buf + done, len - done);
        if (n == -1 && errno == EINTR){
            continue;
        }
        if (n <= 0){
            if (n == 0){
                errno = EIO;
            }
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

int read_line(unsigned char **line, size_t *len){
    size_t cap = 64;
    size_t size = 0;
    unsigned char *buf = malloc(cap);
    if (buf == NULL){
        return -1;
    }

    for (;;){
        unsigned char byte;
        ssize_t n = read(STDIN_FILENO, &byte, 1);
        if (n == -1 && errno == EINTR){
            continue;
        }
        if (n == -1){
            free(buf);
            return -1;
        }
        if (n == 0){
            break;
        }
        if (size == cap){
            if (cap > SIZE_MAX / 2){
                free(buf);
                errno = EOVERFLOW;
                return -1;
            }
            unsigned char *larger = realloc(buf, cap * 2);
            if (larger == NULL){
                free(buf);
                return -1;
            }
            buf = larger;
            cap *= 2;
        }
        buf[size++] = byte;
        if (byte == '\n'){
            break;
        }
    }

    if (size == 0){
        free(buf);
        return 0;
    }
    *line = buf;
    *len = size;
    return 1;
}

pid_t spawn(const char *path, const char *name){
    pid_t pid = fork();
    if (pid == 0){
        execl(path, path, name, (char *)NULL);
        print_error(path);
        _exit(127);
    }
    return pid;
}

int reap_child(pid_t *child, int options, int allow_exit){
    if (*child <= 0){
        return 0;
    }

    int status;
    pid_t pid;
    do {
        pid = waitpid(*child, &status, options);
    } while (pid == -1 && errno == EINTR);
    if (pid == -1){
        if (errno == ECHILD){
            *child = 0;
        }
        return -1;
    }
    if (pid == 0){
        return 0;
    }

    *child = 0;
    if (!allow_exit || !WIFEXITED(status) || WEXITSTATUS(status) != 0){
        errno = ECHILD;
        return -1;
    }
    return 0;
}

int wait_parent(struct ipc *ipc, pid_t children[2], int finishing){
    const struct timespec delay = {0, 1000000};
    for (;;){
        if (sem_trywait(ipc->sems[PARENT_READY]) == 0){
            return 0;
        }
        if (errno != EAGAIN && errno != EINTR){
            return -1;
        }
        for (size_t i = 0; i < 2; i++){
            if (reap_child(&children[i], WNOHANG, finishing) == -1){
                return -1;
            }
        }
        if (children[0] == 0 && children[1] == 0){
            return sem_trywait(ipc->sems[PARENT_READY]);
        }
        if (nanosleep(&delay, NULL) == -1 && errno != EINTR){
            return -1;
        }
    }
}

int send_block(struct ipc *ipc, pid_t children[2], const unsigned char *data, size_t len){
    ipc->block->size = len;
    if (len != 0){
        memcpy(ipc->block->data, data, len);
    }
    if (sem_post(ipc->sems[CHILD1_READY]) == -1 ||
        wait_parent(ipc, children, len == 0) == -1){
        print_error("parent: exchange");
        return -1;
    }
    if (write_all(STDOUT_FILENO, ipc->block->data, len) == -1){
        print_error("parent: write");
        return -1;
    }
    return 0;
}

int process_input(struct ipc *ipc, pid_t children[2]){
    unsigned char *line;
    size_t len;
    int result;

    while ((result = read_line(&line, &len)) == 1){
        size_t offset = 0;
        while (offset < len){
            size_t chunk = len - offset;
            if (chunk > BLOCK_SIZE){
                chunk = BLOCK_SIZE;
            }
            if (send_block(ipc, children, line + offset, chunk) == -1){
                free(line);
                return -1;
            }
            offset += chunk;
        }
        free(line);
    }
    if (result == -1){
        print_error("parent: read_line");
        return -1;
    }
    return send_block(ipc, children, NULL, 0);
}

int main(void){
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR){
        print_error("parent: signal");
        return 1;
    }

    struct ipc ipc;
    if (ipc_create(&ipc) == -1){
        print_error("parent: ipc_create");
        return 1;
    }

    const char *paths[] = {"./child1", "./child2"};
    pid_t children[2] = {0, 0};
    int result = 1;
    for (size_t i = 0; i < 2; i++){
        children[i] = spawn(paths[i], ipc.name);
        if (children[i] == -1){
            print_error("parent: fork");
            goto cleanup;
        }
    }
    for (size_t i = 0; i < 2; i++){
        if (wait_parent(&ipc, children, 0) == -1){
            print_error("parent: child startup");
            goto cleanup;
        }
    }
    if (process_input(&ipc, children) == 0){
        result = 0;
    }

cleanup:
    if (result != 0){
        for (size_t i = 0; i < 2; i++){
            if (children[i] > 0 && kill(children[i], SIGKILL) == -1 && errno != ESRCH){
                print_error("parent: kill");
            }
        }
    }
    for (size_t i = 0; i < 2; i++){
        if (reap_child(&children[i], 0, 1) == -1 && result == 0){
            print_error("parent: waitpid");
            result = 1;
        }
    }
    if (ipc_destroy(&ipc) == -1){
        print_error("parent: ipc_destroy");
        result = 1;
    }
    return result;
}
