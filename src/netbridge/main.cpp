// aiditor-netbridge PORT SOCKET COMMAND...
//
// Runs inside the sandbox of a plugin with a network right. HTTP clients cannot
// use a proxy on a Unix socket, so this passes connections to 127.0.0.1:PORT on to
// the socket of the proxy. It decides nothing: the proxy outside checks the hosts.
// It ends with the command and returns its exit code. No Qt, so that the sandbox
// needs nothing but the system libraries.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {

int listenOn(int port)
{
    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const int on = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<in_port_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof address) != 0 ||
        listen(listener, SOMAXCONN) != 0)
        return -1;
    return listener;
}

int connectTo(const sockaddr_un &address)
{
    const int proxy = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(proxy, reinterpret_cast<const sockaddr *>(&address), sizeof address) == 0)
        return proxy;
    std::perror("aiditor-netbridge: proxy");
    close(proxy);
    return -1;
}

// Copies until one side ends, and passes the end on.
void copy(int from, int to)
{
    char buffer[64 * 1024];
    ssize_t size;
    while ((size = recv(from, buffer, sizeof buffer, 0)) > 0) {
        for (ssize_t done = 0; done < size;) {
            const ssize_t sent = send(to, buffer + done, size - done, MSG_NOSIGNAL);
            if (sent < 0) {
                shutdown(from, SHUT_RDWR);
                shutdown(to, SHUT_RDWR);
                return;
            }
            done += sent;
        }
    }
    shutdown(to, SHUT_WR);
}

void serve(int client, const sockaddr_un &address)
{
    const int proxy = connectTo(address);
    if (proxy >= 0) {
        std::thread answers(copy, proxy, client);
        copy(client, proxy);
        answers.join();
        close(proxy);
    }
    close(client);
}

} // namespace

int main(int argc, char *argv[])
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (argc < 4 || std::strlen(argv[2]) >= sizeof address.sun_path) {
        std::fputs("usage: aiditor-netbridge PORT SOCKET COMMAND...\n", stderr);
        return 2;
    }
    std::strcpy(address.sun_path, argv[2]);

    // Before the command starts, so that its first connection works.
    const int listener = listenOn(std::atoi(argv[1]));
    if (listener < 0) {
        std::perror("aiditor-netbridge: listen");
        return 1;
    }

    const pid_t command = fork();
    if (command < 0) {
        std::perror("aiditor-netbridge: fork");
        return 1;
    }
    if (command == 0) {
        execvp(argv[3], argv + 3);
        std::perror(argv[3]);
        _exit(127);
    }
    // They belong to the command. If it closes one, the host must notice.
    close(STDIN_FILENO);
    close(STDOUT_FILENO);

    std::thread([listener, address] {
        while (true) {
            const int client = accept(listener, nullptr, nullptr);
            if (client >= 0)
                std::thread(serve, client, address).detach();
        }
    }).detach();

    int status = 0;
    while (waitpid(command, &status, 0) < 0 && errno == EINTR) {
    }
    _exit(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
}
