#include "ipc.h"
#include "worker.h"

#include <ctype.h>

unsigned char lower_byte(unsigned char byte){
    return (unsigned char)tolower(byte);
}

int main(int argc, char **argv){
    return run_worker(argc, argv, CHILD1_READY, CHILD2_READY, lower_byte);
}
