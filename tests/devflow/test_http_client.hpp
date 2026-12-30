#pragma once

#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#if defined(_WIN32)
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <winsock2.h>
#    include <ws2tcpip.h>
#else
#    include <arpa/inet.h>
#    include <netinet/in.h>
#    include <sys/socket.h>
#    include <unistd.h>
#endif

namespace natui::tests
{
    struct http_reply
    {
        int status_code{0};
        std::string raw;
        std::string body;
    };

    inline http_reply send_raw_http(std::uint16_t port, std::string_view raw_request)
    {
#if defined(_WIN32)
        WSADATA wsa{};
        (void)WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd == INVALID_SOCKET)
        {
            return {};
        }
#else
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
        {
            return {};
        }
#endif
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);

        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
        {
#if defined(_WIN32)
            closesocket(fd);
#else
            ::close(fd);
#endif
            return {};
        }

        std::size_t off = 0;
        while (off < raw_request.size())
        {
#if defined(_WIN32)
            const int n = ::send(fd, raw_request.data() + off, static_cast<int>(raw_request.size() - off), 0);
#else
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const ssize_t n = ::send(fd, raw_request.data() + off, raw_request.size() - off, 0);
#endif
            if (n <= 0)
            {
                break;
            }
            off += static_cast<std::size_t>(n);
        }

        http_reply reply;
        std::array<char, 4096> buf{};
        while (true)
        {
#if defined(_WIN32)
            const int n = ::recv(fd, buf.data(), static_cast<int>(buf.size()), 0);
#else
            const ssize_t n = ::recv(fd, buf.data(), buf.size(), 0);
#endif
            if (n <= 0)
            {
                break;
            }
            reply.raw.append(buf.data(), static_cast<std::size_t>(n));
        }

#if defined(_WIN32)
        closesocket(fd);
#else
        ::close(fd);
#endif

        const std::size_t sp = reply.raw.find(' ');
        if (sp != std::string::npos && sp + 4 <= reply.raw.size())
        {
            reply.status_code = std::stoi(reply.raw.substr(sp + 1, 3));
        }
        const std::size_t sep = reply.raw.find("\r\n\r\n");
        if (sep != std::string::npos)
        {
            reply.body = reply.raw.substr(sep + 4);
        }
        return reply;
    }

    inline http_reply authed_get(std::uint16_t port, std::string_view path, std::string_view token)
    {
        const std::string req = std::format(
            "GET {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAuthorization: Bearer {}\r\nConnection: close\r\n\r\n",
            path, port, token);
        return send_raw_http(port, req);
    }

    inline http_reply authed_post(std::uint16_t port, std::string_view path, std::string_view token,
                                  std::string_view json_body)
    {
        const std::string req = std::format(
            "POST {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAuthorization: Bearer {}\r\n"
            "Content-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
            path, port, token, json_body.size(), json_body);
        return send_raw_http(port, req);
    }
} // namespace natui::tests
