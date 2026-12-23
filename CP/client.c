#include "net.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int show_messages(int server, struct input_buffer *input, bool *logged_in){
    ssize_t count = receive_bytes(server, input);
    if (count < 0){
        if (try_again()){
            return 1;
        }
        perror("recv");
        return -1;
    }
    if (count == 0){
        if (input->length != 0){
            fputs("Server closed the connection in the middle of a line\n", stderr);
            return -1;
        }
        return 0;
    }

    for (;;){
        char line[LINE_CAPACITY];
        int result = take_line(input, line);
        if (result == 0){
            return 1;
        }
        if (result == -1){
            fputs("Invalid line from server\n", stderr);
            return -1;
        }
        if (strcmp(line, "OK LOGIN") == 0){
            *logged_in = true;
        }
        if (puts(line) == EOF || fflush(stdout) == EOF){
            perror("stdout");
            return -1;
        }
    }
}

int read_commands(struct input_buffer *input, struct output_buffer *output){
    ssize_t count = read(STDIN_FILENO, input->data + input->length, sizeof(input->data) - input->length);
    if (count < 0){
        if (try_again()){
            return 1;
        }
        perror("read stdin");
        return -1;
    }
    if (count == 0){
        if (input->length != 0){
            fputs("Expected a newline after the last command\n", stderr);
            return -1;
        }
        return 0;
    }

    input->length += (size_t)count;
    for (;;){
        char line[LINE_CAPACITY];
        int result = take_line(input, line);
        if (result == 0){
            return 1;
        }
        if (result == -1){
            fputs("Invalid input line\n", stderr);
            return -1;
        }
        char *arguments = strchr(line, ' ');
        if (arguments != NULL){
            *arguments++ = '\0';
        }

        const char *verb = NULL;
        if (strcmp(line, "/msg") == 0){
            verb = "MSG";
        } else if (strcmp(line, "/group") == 0){
            verb = "GROUP";
        } else if (strcmp(line, "/gmsg") == 0){
            verb = "GMSG";
        }
        if (verb == NULL || arguments == NULL){
            fputs("Commands: /msg login text | /group name login [login ...] | /gmsg name text\n", stderr);
            continue;
        }

        char command[LINE_CAPACITY];
        snprintf(command, sizeof(command), "%s %s", verb, arguments);
        if (!queue_line(output, command)){
            fputs("Outgoing queue is full\n", stderr);
            return -1;
        }
    }
}

int run_client(int server, const char *login){
    struct input_buffer socket_input = {0};
    struct input_buffer terminal_input = {0};
    struct output_buffer output = {0};

    char command[LINE_CAPACITY];
    snprintf(command, sizeof(command), "LOGIN %s", login);
    if (!queue_line(&output, command)){
        return 1;
    }

    bool input_open = true;
    bool write_open = true;
    bool logged_in = false;
    for (;;){
        if (!input_open && write_open && output.length == 0){
            if (shutdown(server, SHUT_WR) == -1){
                perror("shutdown");
                return 1;
            }
            write_open = false;
        }

        short socket_events = POLLIN;
        if (output.length != 0){
            socket_events |= POLLOUT;
        }
        bool can_read_input = input_open && output.length <= OUTPUT_CAPACITY - sizeof(terminal_input.data);
        struct pollfd watched[] = {
            { .fd = server, .events = socket_events },
            { .fd = can_read_input ? STDIN_FILENO : -1, .events = POLLIN }
        };
        if (poll(watched, 2, -1) == -1){
            if (errno == EINTR){
                continue;
            }
            perror("poll");
            return 1;
        }

        short socket_ready = watched[0].revents;
        if (socket_ready & (POLLIN | POLLHUP)){
            int result = show_messages(server, &socket_input, &logged_in);
            if (result <= 0){
                return result == 0 && logged_in ? 0 : 1;
            }
        }
        if (socket_ready & (POLLERR | POLLNVAL)){
            fputs("Server socket failed\n", stderr);
            return 1;
        }
        if ((socket_ready & POLLOUT) && flush_output(server, &output) == -1){
            perror("send");
            return 1;
        }

        short terminal_ready = watched[1].revents;
        if (terminal_ready & (POLLERR | POLLNVAL)){
            fputs("Standard input failed\n", stderr);
            return 1;
        }
        if (terminal_ready & (POLLIN | POLLHUP)){
            int result = read_commands(&terminal_input, &output);
            if (result == -1){
                return 1;
            }
            input_open = result > 0;
        }
    }
}

int connect_to_server(int server){
    struct sockaddr_in address = loopback_address();
    if (connect(server, (const struct sockaddr *)&address, sizeof(address)) == -1){
        perror("connect");
        return -1;
    }
    if (configure_connection(server) == -1){
        perror("configure server socket");
        return -1;
    }
    return 0;
}

int main(int argc, char *argv[]){
    if (argc != 2 || !valid_name(argv[1])){
        fputs("Usage: client LOGIN (1 to 24 letters, digits or underscores)\n", stderr);
        return 1;
    }

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server == -1){
        perror("socket");
        return 1;
    }
    int status = connect_to_server(server) == 0 ? run_client(server, argv[1]) : 1;
    close(server);
    return status;
}
