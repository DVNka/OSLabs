#include "commands.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int write_all(int fd, const char *text, size_t length){
    while (length > 0){
        ssize_t count = write(fd, text, length);
        if (count == -1 && errno == EINTR){
            continue;
        }
        if (count <= 0){
            if (count == 0){
                errno = EIO;
            }
            return -1;
        }
        text += count;
        length -= (size_t)count;
    }
    return 0;
}

void report_error(const char *operation, const char *description){
    write_all(STDERR_FILENO, operation, strlen(operation));
    if (description != NULL){
        write_all(STDERR_FILENO, ": ", 2);
        write_all(STDERR_FILENO, description, strlen(description));
    }
    write_all(STDERR_FILENO, "\n", 1);
}

int read_command(char *line, size_t capacity){
    size_t length = 0;
    int invalid = 0;

    for (;;){
        char byte;
        ssize_t count = read(STDIN_FILENO, &byte, 1);
        if (count == -1 && errno == EINTR){
            continue;
        }
        if (count == -1){
            return -1;
        }
        if (count == 0 && length == 0 && !invalid){
            return 0;
        }
        if (count == 0 || byte == '\n'){
            line[length] = '\0';
            return invalid ? 2 : 1;
        }
        if (byte == '\0' || length == capacity - 1){
            invalid = 1;
        } else {
            line[length++] = byte;
        }
    }
}

char *skip_space(char *text){
    while (isspace((unsigned char)*text)){
        text++;
    }
    return text;
}

int read_number(char **text, float *number){
    char *start = skip_space(*text);
    char *end;
    errno = 0;
    float value = strtof(start, &end);
    if (end == start || (*end != '\0' && !isspace((unsigned char)*end)) ||
        !isfinite(value) || (value == 0.0f && errno == ERANGE)){
        return -1;
    }
    *number = value;
    *text = end;
    return 0;
}

int print_number(float value){
    if (value == 0.0f){
        return write_all(STDOUT_FILENO, "0\n", 2);
    }

    char output[24];
    size_t length = 0;
    double magnitude = value;
    if (magnitude < 0.0){
        output[length++] = '-';
        magnitude = -magnitude;
    }

    int exponent = 0;
    while (magnitude >= 10.0){
        magnitude /= 10.0;
        exponent++;
    }
    while (magnitude < 1.0){
        magnitude *= 10.0;
        exponent--;
    }

    unsigned long rounded = (unsigned long)(magnitude * 100000000.0 + 0.5);
    if (rounded == 1000000000UL){
        rounded /= 10;
        exponent++;
    }

    char digits[9];
    for (int i = 8; i >= 0; i--){
        digits[i] = (char)('0' + rounded % 10);
        rounded /= 10;
    }
    int last_digit = 8;
    while (last_digit > 0 && digits[last_digit] == '0'){
        last_digit--;
    }

    int scientific = exponent < -4 || exponent > 8;
    int decimal_exponent = scientific ? 0 : exponent;
    int first_place = decimal_exponent > 0 ? decimal_exponent : 0;
    int last_place = decimal_exponent < last_digit ? decimal_exponent - last_digit : 0;
    for (int place = first_place; place >= last_place; place--){
        if (place == -1){
            output[length++] = '.';
        }
        int digit = decimal_exponent - place;
        output[length++] = digit < 0 ? '0' : digits[digit];
    }

    if (scientific){
        output[length++] = 'e';
        output[length++] = exponent < 0 ? '-' : '+';
        int power = exponent < 0 ? -exponent : exponent;
        output[length++] = (char)('0' + power / 10);
        output[length++] = (char)('0' + power % 10);
    }
    output[length++] = '\n';
    return write_all(STDOUT_FILENO, output, length);
}

int run_commands(struct implementation *impl, int (*switch_implementation)(struct implementation *)){
    char line[256];
    for (;;){
        int status = read_command(line, sizeof(line));
        if (status == -1){
            report_error("read", strerror(errno));
            return 1;
        }
        if (status == 0){
            return 0;
        }
        if (status == 2){
            report_error("invalid input line", NULL);
            continue;
        }

        char *text = skip_space(line);
        if (*text == '\0'){
            continue;
        }
        char command = *text++;
        if (*text != '\0' && !isspace((unsigned char)*text)){
            report_error("invalid command", NULL);
            continue;
        }
        if (command == '0' && *skip_space(text) == '\0' && switch_implementation != NULL){
            if (switch_implementation(impl) == -1){
                return 1;
            }
            continue;
        }
        if (command != '1' && command != '2'){
            report_error("invalid command", NULL);
            continue;
        }

        float a;
        float b;
        if (read_number(&text, &a) == -1 || read_number(&text, &b) == -1 || *skip_space(text) != '\0'){
            report_error("expected two finite numbers", NULL);
            continue;
        }
        if (command == '1' && b == 0.0f){
            report_error("dx must be nonzero", NULL);
            continue;
        }
        if (command == '2' && (a < 0.0f || b < 0.0f)){
            report_error("side lengths must be nonnegative", NULL);
            continue;
        }

        float value = command == '1' ? impl->derivative(a, b) : impl->area(a, b);
        if (!isfinite(value)){
            report_error("result is outside the float range", NULL);
            continue;
        }
        if (print_number(value) == -1){
            report_error("write", strerror(errno));
            return 1;
        }
    }
}
