#include "net.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum {
    MAX_CLIENTS = 16,
    MAX_GROUPS = 16
};

struct session {
    int fd;
    bool closing;
    char login[LOGIN_LIMIT + 1];
    struct input_buffer input;
    struct output_buffer output;
};

struct group {
    char name[LOGIN_LIMIT + 1];
    char members[MAX_CLIENTS][LOGIN_LIMIT + 1];
    size_t member_count;
};

struct server_state {
    struct session sessions[MAX_CLIENTS];
    struct group groups[MAX_GROUPS];
};

int start_listening(int listener){
    int enabled = 1;
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled)) == -1){
        perror("setsockopt SO_REUSEADDR");
        return -1;
    }
    if (set_nonblocking(listener) == -1){
        perror("fcntl listener");
        return -1;
    }

    struct sockaddr_in address = loopback_address();
    if (bind(listener, (const struct sockaddr *)&address, sizeof(address)) == -1){
        perror("bind");
        return -1;
    }
    if (listen(listener, MAX_CLIENTS) == -1){
        perror("listen");
        return -1;
    }
    return 0;
}

int accept_client(int listener, struct session sessions[MAX_CLIENTS]){
    int fd = accept(listener, NULL, NULL);
    if (fd == -1){
        if (try_again() || errno == ECONNABORTED){
            return 0;
        }
        perror("accept");
        return -1;
    }

    for (size_t i = 0; i < MAX_CLIENTS; ++i){
        if (sessions[i].fd == -1){
            if (configure_connection(fd) == -1){
                perror("configure client socket");
                close(fd);
                return 0;
            }
            sessions[i] = (struct session){ .fd = fd };
            return 0;
        }
    }

    close(fd);
    return 0;
}

struct session *find_login(struct session sessions[MAX_CLIENTS], const char *login){
    for (size_t i = 0; i < MAX_CLIENTS; ++i){
        struct session *candidate = &sessions[i];
        if (candidate->fd != -1 && !candidate->closing && strcmp(candidate->login, login) == 0){
            return candidate;
        }
    }
    return NULL;
}

bool register_login(struct session sessions[MAX_CLIENTS], struct session *client, const char *line){
    if (strncmp(line, "LOGIN ", 6) != 0 || !valid_name(line + 6)){
        client->closing = true;
        return queue_line(&client->output, "ERR invalid login");
    }
    const char *login = line + 6;
    if (find_login(sessions, login) != NULL){
        client->closing = true;
        return queue_line(&client->output, "ERR login already in use");
    }

    memcpy(client->login, login, strlen(login) + 1);
    return queue_line(&client->output, "OK LOGIN");
}

bool send_private_message(struct session sessions[MAX_CLIENTS], struct session *client, char *arguments){
    char *message = strchr(arguments, ' ');
    if (message == NULL){
        return queue_line(&client->output, "ERR expected MSG recipient text");
    }
    *message++ = '\0';
    size_t message_length = strlen(message);
    if (!valid_name(arguments) || message_length == 0 || message_length > MESSAGE_LIMIT){
        return queue_line(&client->output, "ERR invalid recipient or text");
    }

    struct session *recipient = find_login(sessions, arguments);
    if (recipient == NULL){
        return queue_line(&client->output, "ERR unknown recipient");
    }

    char line[LINE_CAPACITY];
    snprintf(line, sizeof(line), "MSG %s %s", client->login, message);
    if (!queue_line(&recipient->output, line)){
        return queue_line(&client->output, "ERR recipient queue is full");
    }
    return queue_line(&client->output, "OK MSG");
}

struct group *find_group(struct group groups[MAX_GROUPS], const char *name){
    for (size_t i = 0; i < MAX_GROUPS; ++i){
        if (strcmp(groups[i].name, name) == 0){
            return &groups[i];
        }
    }
    return NULL;
}

bool group_has_member(const struct group *group, const char *login){
    for (size_t i = 0; i < group->member_count; ++i){
        if (strcmp(group->members[i], login) == 0){
            return true;
        }
    }
    return false;
}

bool create_group(struct server_state *state, struct session *client, char *arguments){
    char *remaining = NULL;
    const char *name = strtok_r(arguments, " ", &remaining);
    if (name == NULL || !valid_name(name)){
        return queue_line(&client->output, "ERR invalid group name");
    }
    if (find_group(state->groups, name) != NULL){
        return queue_line(&client->output, "ERR group already exists");
    }

    struct group candidate = { .member_count = 1 };
    memcpy(candidate.name, name, strlen(name) + 1);
    memcpy(candidate.members[0], client->login, strlen(client->login) + 1);
    const char *login = strtok_r(NULL, " ", &remaining);
    while (login != NULL){
        if (!valid_name(login) || find_login(state->sessions, login) == NULL){
            return queue_line(&client->output, "ERR unknown group member");
        }
        if (group_has_member(&candidate, login)){
            return queue_line(&client->output, "ERR duplicate group member");
        }
        if (candidate.member_count == MAX_CLIENTS){
            return queue_line(&client->output, "ERR too many group members");
        }
        memcpy(candidate.members[candidate.member_count++], login, strlen(login) + 1);
        login = strtok_r(NULL, " ", &remaining);
    }
    if (candidate.member_count == 1){
        return queue_line(&client->output, "ERR expected at least one group member");
    }

    struct group *slot = find_group(state->groups, "");
    if (slot == NULL){
        return queue_line(&client->output, "ERR group limit reached");
    }
    char response[LINE_CAPACITY];
    snprintf(response, sizeof(response), "OK GROUP %s", name);
    if (!queue_line(&client->output, response)){
        return false;
    }
    *slot = candidate;
    return true;
}

bool send_group_message(struct server_state *state, struct session *client, char *arguments){
    char *message = strchr(arguments, ' ');
    if (message == NULL){
        return queue_line(&client->output, "ERR expected GMSG group text");
    }
    *message++ = '\0';
    size_t message_length = strlen(message);
    if (!valid_name(arguments) || message_length == 0 || message_length > MESSAGE_LIMIT){
        return queue_line(&client->output, "ERR invalid group or text");
    }

    const struct group *group = find_group(state->groups, arguments);
    if (group == NULL){
        return queue_line(&client->output, "ERR unknown group");
    }
    if (!group_has_member(group, client->login)){
        return queue_line(&client->output, "ERR not a group member");
    }

    char line[LINE_CAPACITY];
    snprintf(line, sizeof(line), "GMSG %s %s %s", group->name, client->login, message);
    size_t needed = strlen(line) + 1;
    struct session *recipients[MAX_CLIENTS];
    size_t recipient_count = 0;
    for (size_t i = 0; i < group->member_count; ++i){
        struct session *recipient = find_login(state->sessions, group->members[i]);
        if (recipient == NULL || recipient == client){
            continue;
        }
        if (needed > sizeof(recipient->output.data) - recipient->output.length){
            return queue_line(&client->output, "ERR group recipient queue is full");
        }
        recipients[recipient_count++] = recipient;
    }
    if (!queue_line(&client->output, "OK GMSG")){
        return false;
    }
    for (size_t i = 0; i < recipient_count; ++i){
        queue_line(&recipients[i]->output, line);
    }
    return true;
}

bool handle_command(struct server_state *state, struct session *client, char *line){
    if (client->login[0] == '\0'){
        return register_login(state->sessions, client, line);
    }
    if (strncmp(line, "MSG ", 4) == 0){
        return send_private_message(state->sessions, client, line + 4);
    }
    if (strncmp(line, "GROUP ", 6) == 0){
        return create_group(state, client, line + 6);
    }
    if (strncmp(line, "GMSG ", 5) == 0){
        return send_group_message(state, client, line + 5);
    }
    return queue_line(&client->output, "ERR unknown command");
}

bool receive_commands(struct server_state *state, struct session *client){
    ssize_t count = receive_bytes(client->fd, &client->input);
    if (count < 0){
        return try_again();
    }
    if (count == 0){
        client->closing = true;
        if (client->input.length != 0){
            return queue_line(&client->output, "ERR incomplete line");
        }
        return true;
    }

    while (!client->closing){
        char line[LINE_CAPACITY];
        int result = take_line(&client->input, line);
        if (result == 0){
            break;
        }
        if (result == -1){
            client->closing = true;
            return queue_line(&client->output, "ERR invalid line");
        }
        if (!handle_command(state, client, line)){
            return false;
        }
    }
    return true;
}

bool service_client(struct server_state *state, struct session *client, short events){
    if (events & (POLLERR | POLLNVAL)){
        return false;
    }
    if (!client->closing && (events & (POLLIN | POLLHUP)) && !receive_commands(state, client)){
        return false;
    }
    if ((events & POLLOUT) || (client->closing && (events & POLLHUP))){
        size_t pending = client->output.length;
        if (flush_output(client->fd, &client->output) == -1){
            return false;
        }
        if ((events & POLLHUP) && client->output.length == pending){
            return false;
        }
    }
    return !client->closing || client->output.length != 0;
}

int serve_clients(int listener, struct server_state *state){
    struct pollfd watched[MAX_CLIENTS + 1];
    watched[0] = (struct pollfd){ .fd = listener, .events = POLLIN };

    for (;;){
        for (size_t i = 0; i < MAX_CLIENTS; ++i){
            struct session *client = &state->sessions[i];
            short events = client->closing ? 0 : POLLIN;
            if (client->output.length != 0){
                events |= POLLOUT;
            }
            watched[i + 1] = (struct pollfd){ .fd = client->fd, .events = events };
        }

        if (poll(watched, MAX_CLIENTS + 1, -1) == -1){
            if (errno == EINTR){
                continue;
            }
            perror("poll");
            return 1;
        }

        for (size_t i = 0; i < MAX_CLIENTS; ++i){
            short events = watched[i + 1].revents;
            struct session *client = &state->sessions[i];
            if (events != 0 && !service_client(state, client, events)){
                close(client->fd);
                client->fd = -1;
            }
        }
        if (watched[0].revents & (POLLERR | POLLHUP | POLLNVAL)){
            fputs("Listening socket failed\n", stderr);
            return 1;
        }
        if ((watched[0].revents & POLLIN) && accept_client(listener, state->sessions) == -1){
            return 1;
        }
    }
}

int main(void){
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == -1){
        perror("socket");
        return 1;
    }
    if (start_listening(listener) == -1){
        close(listener);
        return 1;
    }

    struct server_state state = {0};
    for (size_t i = 0; i < MAX_CLIENTS; ++i){
        state.sessions[i].fd = -1;
    }
    int status = serve_clients(listener, &state);
    for (size_t i = 0; i < MAX_CLIENTS; ++i){
        if (state.sessions[i].fd != -1){
            close(state.sessions[i].fd);
        }
    }
    close(listener);
    return status;
}
