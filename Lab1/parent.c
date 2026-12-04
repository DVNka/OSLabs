#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>

void print_error(const char *msg){
    const char *err = strerror(errno);
    write(STDERR_FILENO, msg, strlen(msg));
    write(STDERR_FILENO, ": ", 2);
    write(STDERR_FILENO, err, strlen(err));
    write(STDERR_FILENO, "\n", 1);
}

int write_all(int fd, const char *buf, size_t len){
    size_t done = 0;
    while (done < len){
        ssize_t n = write(fd, buf + done, len - done);
        if (n == -1){
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

int read_line(char **line, size_t *len){
    size_t cap = 64;
    size_t size = 0;
    char *buf = (char *)malloc(cap * sizeof(char));
    if (buf == NULL){
        return -1;
    }
    char c;
    ssize_t n;
    while ((n = read(STDIN_FILENO, &c, 1)) > 0){
        if (size == cap){
            cap *= 2;
            char *tmp = (char *)realloc(buf, cap * sizeof(char));
            if (tmp == NULL){
                free(buf);
                return -1;
            }
            buf = tmp;
        }
        buf[size] = c;
        size++;
        if (c == '\n'){
            break;
        }
    }
    if (n == -1){
        free(buf);
        return -1;
    }
    if (n == 0 && size == 0){
        free(buf);
        return 0;
    }
    *line = buf;
    *len = size;
    return 1;
}

pid_t spawn(const char *path, int in_fd, int out_fd, int *fds, int count){
    pid_t pid = fork();
    if (pid == -1){
        return -1;
    }
    if (pid == 0){
        if (dup2(in_fd, STDIN_FILENO) == -1){
            print_error("dup2 stdin");
            exit(1);
        }
        if (dup2(out_fd, STDOUT_FILENO) == -1){
            print_error("dup2 stdout");
            exit(1);
        }
        for (int i = 0; i < count; i++){
            close(fds[i]);
        }
        execl(path, path, (char *)NULL);
        print_error("execl");
        exit(1);
    }
    return pid;
}

int main(void){
    int pipe1[2];
    int pipe12[2];
    int pipe2[2];
    if (pipe(pipe1) == -1 || pipe(pipe12) == -1 || pipe(pipe2) == -1){
        print_error("pipe");
        return 1;
    }
    int all[6] = {pipe1[0], pipe1[1], pipe12[0], pipe12[1], pipe2[0], pipe2[1]};

    pid_t child1 = spawn("./child1", pipe1[0], pipe12[1], all, 6);
    if (child1 == -1){
        print_error("fork child1");
        return 1;
    }
    pid_t child2 = spawn("./child2", pipe12[0], pipe2[1], all, 6);
    if (child2 == -1){
        print_error("fork child2");
        return 1;
    }

    close(pipe1[0]);
    close(pipe12[0]);
    close(pipe12[1]);
    close(pipe2[1]);

    char *line;
    size_t len;
    int r;
    char buf[4096];
    while ((r = read_line(&line, &len)) == 1){
        size_t off = 0;
        while (off < len){
            size_t chunk = len - off;
            if (chunk > sizeof(buf)){
                chunk = sizeof(buf);
            }
            if (write_all(pipe1[1], line + off, chunk) == -1){
                print_error("write pipe1");
                free(line);
                return 1;
            }
            size_t got = 0;
            while (got < chunk){
                ssize_t n = read(pipe2[0], buf, chunk - got);
                if (n == -1){
                    print_error("read pipe2");
                    free(line);
                    return 1;
                }
                if (n == 0){
                    write_all(STDERR_FILENO, "pipe2: unexpected EOF\n", 22);
                    free(line);
                    return 1;
                }
                if (write_all(STDOUT_FILENO, buf, (size_t)n) == -1){
                    print_error("write stdout");
                    free(line);
                    return 1;
                }
                got += (size_t)n;
            }
            off += chunk;
        }
        free(line);
    }
    if (r == -1){
        print_error("read_line");
        return 1;
    }
    close(pipe1[1]);
    close(pipe2[0]);

    int status;
    if (waitpid(child1, &status, 0) == -1){
        print_error("waitpid child1");
        return 1;
    }
    if (waitpid(child2, &status, 0) == -1){
        print_error("waitpid child2");
        return 1;
    }
    return 0;
}