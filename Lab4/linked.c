#include "commands.h"
#include "contracts.h"

#include <stddef.h>

int main(void){
    struct implementation impl = {
        .derivative = cos_derivative,
        .area = area
    };
    return run_commands(&impl, NULL);
}
