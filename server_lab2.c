#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define DEFAULT_PORT 5000
#define BACKLOG 16

volatile sig_atomic_t was_sighup = 0;
volatile sig_atomic_t was_stop = 0;

static void signal_handler(int signal_number)
{
    if (signal_number == SIGHUP)
        was_sighup = 1;
    else
        was_stop = 1;
}

static int parse_port(const char *text)
{
    char *end;
    long value = strtol(text, &end, 10);

    if (*text == '\0' || *end != '\0' || value < 1 || value > 65535)
        return -1;
    return (int)value;
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags == -1)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int create_server(int port)
{
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return -1;
    }

    int yes = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == -1) {
        perror("setsockopt");
        close(server_fd);
        return -1;
    }

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("bind");
        close(server_fd);
        return -1;
    }

    if (listen(server_fd, BACKLOG) == -1) {
        perror("listen");
        close(server_fd);
        return -1;
    }

    if (set_nonblocking(server_fd) == -1) {
        perror("fcntl");
        close(server_fd);
        return -1;
    }

    return server_fd;
}

int main(int argc, char *argv[])
{
    int port = DEFAULT_PORT;

    if (argc > 1) {
        port = parse_port(argv[1]);
        if (port == -1) {
            fprintf(stderr, "Использование: %s [порт]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);

    sigset_t blocked_mask;
    sigset_t original_mask;
    sigemptyset(&blocked_mask);
    sigaddset(&blocked_mask, SIGHUP);
    sigaddset(&blocked_mask, SIGINT);
    sigaddset(&blocked_mask, SIGTERM);

    if (sigprocmask(SIG_BLOCK, &blocked_mask, &original_mask) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    if (sigaction(SIGHUP, &action, NULL) == -1 ||
        sigaction(SIGINT, &action, NULL) == -1 ||
        sigaction(SIGTERM, &action, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    int server_fd = create_server(port);
    if (server_fd == -1)
        return EXIT_FAILURE;

    printf("Сервер запущен: порт %d, PID %d\n", port, (int)getpid());
    printf("Сигнал: kill -HUP %d, остановка: Ctrl+C\n", (int)getpid());

    int client_fd = -1;
    int status = EXIT_SUCCESS;

    while (!was_stop) {
        if (was_sighup) {
            printf("Получен сигнал SIGHUP\n");
            was_sighup = 0;
        }

        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(server_fd, &read_fds);
        int max_fd = server_fd;
        if (client_fd != -1) {
            FD_SET(client_fd, &read_fds);
            if (client_fd > max_fd)
                max_fd = client_fd;
        }

        int ready = pselect(max_fd + 1, &read_fds, NULL, NULL, NULL, &original_mask);
        if (ready == -1) {
            if (errno == EINTR)
                continue;
            perror("pselect");
            status = EXIT_FAILURE;
            break;
        }

        if (FD_ISSET(server_fd, &read_fds)) {
            int new_fd = accept(server_fd, NULL, NULL);
            if (new_fd == -1) {
                if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK &&
                    errno != ECONNABORTED) {
                    perror("accept");
                    status = EXIT_FAILURE;
                    break;
                }
            } else {
                printf("Новое подключение (дескриптор %d)\n", new_fd);
                if (client_fd != -1) {
                    close(new_fd);
                    printf("Соединение %d закрыто: активное соединение уже есть\n", new_fd);
                } else if (set_nonblocking(new_fd) == -1) {
                    perror("fcntl");
                    close(new_fd);
                    printf("Соединение %d закрыто: не удалось перевести в неблокирующий режим\n",
                           new_fd);
                } else {
                    client_fd = new_fd;
                    printf("Соединение %d оставлено открытым\n", new_fd);
                }
            }
        }

        if (client_fd != -1 && FD_ISSET(client_fd, &read_fds)) {
            char buffer[4096];
            ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);
            if (received > 0) {
                printf("Получено байтов: %zd\n", received);
            } else if (received == 0) {
                printf("Клиент закрыл соединение %d\n", client_fd);
                close(client_fd);
                client_fd = -1;
            } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                perror("recv");
                close(client_fd);
                client_fd = -1;
            }
        }
    }

    if (was_stop)
        printf("Получен сигнал завершения\n");

    if (client_fd != -1)
        close(client_fd);
    close(server_fd);

    if (sigprocmask(SIG_SETMASK, &original_mask, NULL) == -1)
        perror("sigprocmask");

    printf("Сервер остановлен\n");
    return status;
}
