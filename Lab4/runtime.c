#include "commands.h"

#include <dlfcn.h>
#include <stddef.h>

int close_implementation(struct implementation *impl){
    void *handle = impl->handle;
    *impl = (struct implementation){0};
    if (handle != NULL && dlclose(handle) != 0){
        report_error("dlclose", dlerror());
        return -1;
    }
    return 0;
}

contract_function find_function(void *handle, const char *name){
    dlerror();
    void *address = dlsym(handle, name);
    const char *error = dlerror();
    if (error != NULL || address == NULL){
        report_error(name, error != NULL ? error : "null function address");
        return NULL;
    }
    return (contract_function)address;
}

int open_implementation(int number, struct implementation *impl){
    const char *path = number == 1 ? "./libimplementation1.dylib" : "./libimplementation2.dylib";
    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
    if (handle == NULL){
        report_error(path, dlerror());
        return 1;
    }

    *impl = (struct implementation){.handle = handle, .number = number};
    impl->derivative = find_function(handle, "cos_derivative");
    if (impl->derivative != NULL){
        impl->area = find_function(handle, "area");
    }
    if (impl->derivative == NULL || impl->area == NULL){
        return close_implementation(impl) == 0 ? 1 : -1;
    }
    return 0;
}

int switch_implementation(struct implementation *current){
    struct implementation next;
    int number = current->number == 1 ? 2 : 1;
    int status = open_implementation(number, &next);
    if (status != 0){
        return status < 0 ? -1 : 0;
    }
    if (close_implementation(current) == -1){
        close_implementation(&next);
        return -1;
    }
    *current = next;
    return 0;
}

int main(void){
    struct implementation current;
    if (open_implementation(1, &current) != 0){
        return 1;
    }

    int status = run_commands(&current, switch_implementation);
    if (close_implementation(&current) == -1){
        return 1;
    }
    return status;
}
