#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define PORT 8080

static volatile sig_atomic_t was_sighup = 0;

static void sighup_handler(int signo)
{
    (void)signo;
    was_sighup = 1;
}

int main(void)
{
    int server_fd, client_fd = -1;
    struct sockaddr_in address;
    struct sigaction action;
    sigset_t blocked_mask, original_mask;
    int opt = 1;

    /* Сначала блокируем SIGHUP: до входа в pselect() сигнал не может
       прийти «мимо» основного цикла. */
    sigemptyset(&blocked_mask);
    sigaddset(&blocked_mask, SIGHUP);
    if (sigprocmask(SIG_BLOCK, &blocked_mask, &original_mask) == -1) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    memset(&action, 0, sizeof(action));
    action.sa_handler = sighup_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    if (sigaction(SIGHUP, &action, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return EXIT_FAILURE;
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1) {
        perror("setsockopt");
        close(server_fd);
        return EXIT_FAILURE;
    }

    /* Неблокирующий серверный сокет: если клиент отвалился между
       pselect() и accept(), accept() не повиснет. */
    if (fcntl(server_fd, F_SETFL, fcntl(server_fd, F_GETFL) | O_NONBLOCK) == -1) {
        perror("fcntl");
        close(server_fd);
        return EXIT_FAILURE;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("bind");
        close(server_fd);
        return EXIT_FAILURE;
    }

    if (listen(server_fd, 16) == -1) {
        perror("listen");
        close(server_fd);
        return EXIT_FAILURE;
    }

    printf("Server listening on port %d, PID %d\n", PORT, (int)getpid());
    fflush(stdout);

    for (;;) {
        fd_set read_fds;
        int max_fd = server_fd;
        int ready;

        FD_ZERO(&read_fds);
        FD_SET(server_fd, &read_fds);
        if (client_fd != -1) {
            FD_SET(client_fd, &read_fds);
            if (client_fd > max_fd)
                max_fd = client_fd;
        }

        /* Атомарно: разблокировать SIGHUP только на время ожидания. */
        ready = pselect(max_fd + 1, &read_fds, NULL, NULL, NULL, &original_mask);

        if (ready == -1) {
            if (errno == EINTR) {
                if (was_sighup) {
                    was_sighup = 0;
                    printf("Received SIGHUP\n");
                    fflush(stdout);
                }
                continue;   /* наборы дескрипторов после EINTR не определены */
            }
            perror("pselect");
            break;
        }

        if (FD_ISSET(server_fd, &read_fds)) {
            int new_fd = accept(server_fd, NULL, NULL);
            if (new_fd == -1) {
                if (errno != EAGAIN && errno != EWOULDBLOCK &&
                    errno != ECONNABORTED && errno != EINTR)
                    perror("accept");
            } else {
                printf("New connection\n");
                fflush(stdout);
                if (client_fd == -1) {
                    client_fd = new_fd;
                } else {
                    close(new_fd);
                    printf("Connection closed (already have a client)\n");
                    fflush(stdout);
                }
            }
        }

        if (client_fd != -1 && FD_ISSET(client_fd, &read_fds)) {
            char buffer[1024];
            ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);
            if (received > 0) {
                printf("Received %zd bytes\n", received);
                fflush(stdout);
            } else {
                if (received == 0)
                    printf("Client disconnected\n");
                else
                    perror("recv");
                fflush(stdout);
                close(client_fd);
                client_fd = -1;
            }
        }
    }

    if (client_fd != -1)
        close(client_fd);
    close(server_fd);
    sigprocmask(SIG_SETMASK, &original_mask, NULL);
    return EXIT_SUCCESS;
}
