#include "ipc.h"
#include "worker.h"

#include <ctype.h>

unsigned char replace_whitespace(unsigned char byte){
    if (byte != '\n' && isspace(byte)){
        return '_';
    }
    return byte;
}

int main(int argc, char **argv){
    return run_worker(argc, argv, CHILD2_READY, PARENT_READY, replace_whitespace);
}
