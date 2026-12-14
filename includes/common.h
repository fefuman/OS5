#ifndef COMMON_H
#define COMMON_H

#include <cstddef>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>

    typedef SOCKET Socket;
#else
    typedef int Socket;
    #define INVALID_SOCKET -1
    #define SOCKET_ERROR -1
#endif

const int SERVER_PORT = 9000;
const int BACKLOG = 20;
const int BUFFER_SIZE = 64 * 1024;
const int MAX_REQUEST_SIZE = 4096;

int network_init();
void network_cleanup();
void close_socket(Socket socket);

Socket create_server_socket(int port);
Socket connect_to_server(const char* host, int port);

int send_all(Socket socket, const void* data, size_t size);
int receive_line(Socket socket, char* buffer, size_t size);

#endif
