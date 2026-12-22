#ifndef LAB3_WORKER_H
#define LAB3_WORKER_H

#include <semaphore.h>

int run_worker(int argc, char **argv, int input, int output, unsigned char (*transform)(unsigned char));
void print_error(const char *message);
int wait_semaphore(sem_t *sem);

#endif
