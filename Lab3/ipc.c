#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { IPC_SUFFIX = sizeof("/os3_") - 1 + 8 };

static void make_ipc_name(char name[IPC_NAME_SIZE]){
    const char prefix[] = "/os3_";
    const char digits[] = "0123456789abcdef";
    uint32_t pid = (uint32_t)getpid();
    size_t pos = 0;
    for (; pos < sizeof(prefix) - 1; pos++){
        name[pos] = prefix[pos];
    }
    for (int shift = 28; shift >= 0; shift -= 4){
        name[pos++] = digits[(pid >> shift) & 15];
    }
    name[pos++] = 'm';
    name[pos] = '\0';
}

int ipc_destroy(struct ipc *ipc){
    int error = 0;
    for (int i = 0; i < SEM_COUNT; i++){
        if (ipc->sems[i] != SEM_FAILED && sem_close(ipc->sems[i]) == -1){
            error = errno;
        }
        if ((ipc->owned_sems & (1u << i)) != 0){
            ipc->name[IPC_SUFFIX] = (char)('0' + i);
            if (sem_unlink(ipc->name) == -1){
                error = errno;
            }
        }
        ipc->sems[i] = SEM_FAILED;
    }
    ipc->name[IPC_SUFFIX] = 'm';
    if (ipc->block != MAP_FAILED && munmap(ipc->block, sizeof(*ipc->block)) == -1){
        error = errno;
    }
    if (ipc->owns_shm && shm_unlink(ipc->name) == -1){
        error = errno;
    }
    ipc->block = MAP_FAILED;
    ipc->owns_shm = 0;
    ipc->owned_sems = 0;
    if (error != 0){
        errno = error;
        return -1;
    }
    return 0;
}

static void init_ipc(struct ipc *ipc){
    ipc->block = MAP_FAILED;
    ipc->owns_shm = 0;
    ipc->owned_sems = 0;
    for (int i = 0; i < SEM_COUNT; i++){
        ipc->sems[i] = SEM_FAILED;
    }
}

static int map_block(struct ipc *ipc, int fd){
    ipc->block = mmap(NULL, sizeof(*ipc->block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (ipc->block == MAP_FAILED){
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return close(fd);
}

int ipc_create(struct ipc *ipc){
    init_ipc(ipc);
    make_ipc_name(ipc->name);

    int fd = shm_open(ipc->name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd == -1){
        return -1;
    }
    ipc->owns_shm = 1;

    if (ftruncate(fd, (off_t)sizeof(*ipc->block)) == -1){
        int error = errno;
        close(fd);
        errno = error;
        goto fail;
    }
    if (map_block(ipc, fd) == -1){
        goto fail;
    }

    for (int i = 0; i < SEM_COUNT; i++){
        ipc->name[IPC_SUFFIX] = (char)('0' + i);
        ipc->sems[i] = sem_open(ipc->name, O_CREAT | O_EXCL, 0600, 0);
        if (ipc->sems[i] == SEM_FAILED){
            goto fail;
        }
        ipc->owned_sems |= 1u << i;
    }
    ipc->name[IPC_SUFFIX] = 'm';
    return 0;

fail:{
    int error = errno;
    ipc_destroy(ipc);
    errno = error;
    return -1;
}
}

int ipc_open(struct ipc *ipc, const char *name){
    init_ipc(ipc);
    if (strlen(name) != IPC_SUFFIX + 1 || name[IPC_SUFFIX] != 'm'){
        errno = EINVAL;
        return -1;
    }
    strcpy(ipc->name, name);

    int fd = shm_open(ipc->name, O_RDWR, 0);
    if (fd == -1){
        return -1;
    }
    if (map_block(ipc, fd) == -1){
        goto fail;
    }
    for (int i = 0; i < SEM_COUNT; i++){
        ipc->name[IPC_SUFFIX] = (char)('0' + i);
        ipc->sems[i] = sem_open(ipc->name, 0);
        if (ipc->sems[i] == SEM_FAILED){
            goto fail;
        }
    }
    ipc->name[IPC_SUFFIX] = 'm';
    return 0;

fail:{
    int error = errno;
    ipc_destroy(ipc);
    errno = error;
    return -1;
}
}
