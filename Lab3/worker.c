#include "ipc.h"
#include "worker.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

void print_error(const char *message){
    const char *description = strerror(errno);
    write(STDERR_FILENO, message, strlen(message));
    write(STDERR_FILENO, ": ", 2);
    write(STDERR_FILENO, description, strlen(description));
    write(STDERR_FILENO, "\n", 1);
}

int wait_semaphore(sem_t *sem){
    int result;
    do {
        result = sem_wait(sem);
    } while (result == -1 && errno == EINTR);
    return result;
}

int run_worker(int argc, char **argv, int input, int output, unsigned char (*transform)(unsigned char)){
    if (argc != 2){
        errno = EINVAL;
        print_error("worker: expected shared memory name");
        return 1;
    }

    struct ipc ipc;
    if (ipc_open(&ipc, argv[1]) == -1){
        print_error("worker: ipc_open");
        return 1;
    }

    int result = 0;
    if (sem_post(ipc.sems[PARENT_READY]) == -1){
        print_error("worker: ready");
        result = 1;
    }
    while (result == 0){
        if (wait_semaphore(ipc.sems[input]) == -1){
            print_error("worker: sem_wait");
            result = 1;
            break;
        }
        size_t size = ipc.block->size;
        if (size > BLOCK_SIZE){
            errno = EINVAL;
            print_error("worker: invalid block size");
            result = 1;
            break;
        }
        for (size_t i = 0; i < size; i++){
            ipc.block->data[i] = transform(ipc.block->data[i]);
        }
        if (sem_post(ipc.sems[output]) == -1){
            print_error("worker: sem_post");
            result = 1;
            break;
        }
        if (size == 0){
            break;
        }
    }

    if (ipc_destroy(&ipc) == -1){
        print_error("worker: ipc_destroy");
        result = 1;
    }
    return result;
}
