#ifndef COMMANDS_H
#define COMMANDS_H

typedef float (*contract_function)(float, float);

struct implementation {
    contract_function derivative;
    contract_function area;
    void *handle;
    int number;
};

int run_commands(struct implementation *impl, int (*switch_implementation)(struct implementation *));
void report_error(const char *operation, const char *description);

#endif
