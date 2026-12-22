#ifndef LAB3_IPC_H
#define LAB3_IPC_H

#include <semaphore.h>
#include <stddef.h>

enum { BLOCK_SIZE = 4096, IPC_NAME_SIZE = 24 };
enum { CHILD1_READY, CHILD2_READY, PARENT_READY, SEM_COUNT };

struct shared_block {
    size_t size;
    unsigned char data[BLOCK_SIZE];
};

struct ipc {
    struct shared_block *block;
    sem_t *sems[SEM_COUNT];
    char name[IPC_NAME_SIZE];
    int owns_shm;
    unsigned int owned_sems;
};

int ipc_create(struct ipc *ipc);
int ipc_open(struct ipc *ipc, const char *name);
int ipc_destroy(struct ipc *ipc);

#endif
