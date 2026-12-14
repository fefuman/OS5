#include <iostream>
#include <string>
#include <thread>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <csignal>
#include <filesystem>
#include "common.h"

#ifdef _WIN32
    #include <windows.h>
#else
    #include <unistd.h>
    #include <cerrno>
    #include <sys/select.h>
    #include <arpa/inet.h>
    #include <netinet/in.h>
#endif

using namespace std;

const char* DATA_DIR = "data";
volatile sig_atomic_t working = 1;
filesystem::path data_root;

void signal_handler(int) {
    working = 0;
}

string url_encode(const string& value) {
    const char* hex = "0123456789ABCDEF";
    string result;

    for (size_t i = 0; i < value.size(); i++) {
        unsigned char ch = value[i];
        if (
            (ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~'
        ) {
            result += ch;
        }
        else {
            result += '%';
            result += hex[ch >> 4];
            result += hex[ch & 15];
        }
    }

    return result;
}

string html_escape(const string& value) {
    string result;

    for (char ch : value) {
        switch (ch) {
            case '&': 
                result += "&amp;"; 
                break;
            case '<': 
                result += "&lt;"; 
                break;
            case '>': 
                result += "&gt;";
                break;
            case '"': 
                result += "&quot;"; 
                break;
            case '\'': 
                result += "&#39;"; 
                break;
            default: 
                result += ch;
        }
    }

    return result;
}

bool get_safe_file(const string& request_path, string& file_path) {
    if (request_path.compare(0, 6, "/data/") != 0)
        return false;

    string relative_path = request_path.substr(6);

    if (relative_path.empty())
        return false;

    error_code error;
    filesystem::path resolved = filesystem::canonical(data_root / filesystem::path(relative_path), error);

    if (error)
        return false;

    filesystem::path relative = resolved.lexically_relative(data_root);

    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
        return false;
    if (!filesystem::is_regular_file(resolved, error) || error)
        return false;

    file_path = resolved.string();
    return true;
}

void send_error(Socket client, int code, const char* message) {
    string response = "ERR " + to_string(code) + " " + message + "\n";
    send_all(client, response.data(), response.size());
}

void handle_custom_client(Socket client, const string& request) {
    if (request.compare(0, 4, "GET ") != 0) {
        send_error(client, 400, "Bad request");
        return;
    }

    string path = request.substr(4);
    string file_path;

    if (!get_safe_file(path, file_path)) {
        send_error(client, 404, "File not found");
        return;
    }

    FILE* file = fopen(file_path.c_str(), "rb");

    if (file == nullptr) {
        send_error(client, 404, "File not found");
        return;
    }

#ifdef _WIN32
    _fseeki64(file, 0, SEEK_END);
    long long file_size = _ftelli64(file);
    _fseeki64(file, 0, SEEK_SET);
#else
    fseeko(file, 0, SEEK_END);
    off_t file_size = ftello(file);
    fseeko(file, 0, SEEK_SET);
#endif

    if (file_size < 0) {
        fclose(file);
        send_error(client, 500, "File error");
        return;
    }

    string response = "OK " + to_string((unsigned long long)file_size) + "\n";

    if (send_all(client, response.data(), response.size()) != 0) {
        fclose(file);
        return;
    }

    char buffer[BUFFER_SIZE];
    unsigned long long remaining = file_size;

    while (remaining > 0) {
        size_t chunk = remaining < BUFFER_SIZE ? (size_t)remaining : BUFFER_SIZE;
        size_t bytes_read = fread(buffer, 1, chunk, file);

        if (bytes_read == 0)
            break;
        if (send_all(client, buffer, bytes_read) != 0)
            break;

        remaining -= bytes_read;
    }

    fclose(file);
}

void send_http_response(Socket client, int status, const char* status_text, const string& content) {
    string header =
        "HTTP/1.1 " + to_string(status) + " " + status_text + "\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Content-Length: " + to_string(content.size()) + "\r\n"
        "Connection: close\r\n"
        "\r\n";

    send_all(client, header.data(), header.size());
    send_all(client, content.data(), content.size());
}

string make_index_page() {
    string html =
        "<!DOCTYPE html>"
        "<html lang=\"ru\">"
        "<head>"
        "<meta charset=\"UTF-8\">"
        "<title>File server</title>"
        "</head>"
        "<body>"
        "<h1>Available files</h1>"
        "<ul>";

    error_code error;
    filesystem::directory_iterator directory(DATA_DIR, error);
    if (error)
        return "<html><body><h1>Cannot open data directory</h1></body></html>";

    for (const auto& entry : directory) {
        if (!entry.is_regular_file(error) || error) {
            error.clear();
            continue;
        }

        string name = entry.path().filename().string();
        html += "<li><a href=\"myprot://127.0.0.1:";
        html += to_string(SERVER_PORT);
        html += "/data/";
        html += url_encode(name);
        html += "\">";
        html += html_escape(name);
        html += "</a></li>";
    }

    html += "</ul></body></html>";
    return html;
}

void handle_http_client(Socket client, const string& request) {
    size_t first_space = request.find(' ');
    size_t second_space = request.find(' ', first_space + 1);

    if (first_space == string::npos || second_space == string::npos) {
        send_http_response(client, 400, "Bad Request", "Bad request");
        return;
    }

    string method = request.substr(0, first_space);
    string path = request.substr(first_space + 1, second_space - first_space - 1);

    if (method != "GET" || (path != "/" && path != "/index.html")) {
        send_http_response(client, 404, "Not Found", "Page not found");
        return;
    }

    char header[MAX_REQUEST_SIZE];

    while (true) {
        if (receive_line(client, header, sizeof(header)) != 0)
            return;
        if (header[0] == '\0')
            break;
    }

    string page = make_index_page();
    send_http_response(client, 200, "OK", page);
}

void handle_client(Socket client) {
    char request[MAX_REQUEST_SIZE];

    if (receive_line(client, request, sizeof(request)) != 0) {
        close_socket(client);
        return;
    }

    string line = request;
    std::cout << "Request: [" << line << "]\n";

    if (line.find(" HTTP/") != string::npos)
        handle_http_client(client, line);
    else 
        handle_custom_client(client, line);

    close_socket(client);
}

int main() {
    signal(SIGINT, signal_handler);

    if (network_init() != 0) {
        cerr << "Cannot initialize network\n";
        return 1;
    }

    error_code error;
    filesystem::create_directories(DATA_DIR, error);

    if (error) {
        cerr << "Cannot create data directory\n";
        network_cleanup();
        return 1;
    }

    data_root = filesystem::canonical(DATA_DIR, error);

    if (error) {
        cerr << "Cannot open data directory\n";
        network_cleanup();
        return 1;
    }

    Socket server = create_server_socket(SERVER_PORT);

    if (server == INVALID_SOCKET) {
        cerr << "Cannot create server socket\n";
        network_cleanup();
        return 1;
    }

    std::cout << "Server started on port " << SERVER_PORT << "\n";
    std::cout << "Data directory: " << data_root.string() << "\n";

    while (working) {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(server, &read_set);
        struct timeval timeout{};
        timeout.tv_sec = 1;

#ifdef _WIN32
        int ready = select(0, &read_set, nullptr, nullptr, &timeout);
#else
        int ready = select(server + 1, &read_set, nullptr, nullptr, &timeout);
#endif

        if (ready == SOCKET_ERROR) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEINTR)
                continue;
#else
            if (errno == EINTR)
                continue;
#endif
            break;
        }

        if (ready == 0) 
            continue;
        struct sockaddr_in client_addr{};
#ifdef _WIN32
        int client_len = sizeof(client_addr);
#else
        socklen_t client_len = sizeof(client_addr);
#endif
        Socket client = accept(server, (struct sockaddr*)&client_addr, &client_len);

        if (client == INVALID_SOCKET) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAEINTR || !working)
                continue;
#else
            if (errno == EINTR || !working)
                continue;
#endif
            continue;
        }

        char ip[INET_ADDRSTRLEN];
#ifdef _WIN32
        InetNtopA(AF_INET, &client_addr.sin_addr, ip, sizeof(ip));
#else
        inet_ntop(AF_INET, &client_addr.sin_addr, ip, sizeof(ip));
#endif
        std::cout << "Client connected: " << ip << ":" << ntohs(client_addr.sin_port) << "\n";
        thread(handle_client, client).detach();
    }

    close_socket(server);
    network_cleanup();

    std::cout << "\nServer stopped\n";
    return 0;
}
