#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <winsock2.h>
#    include <ws2tcpip.h>
#    include <windows.h>
#    include <bcrypt.h>
#else
#    include <arpa/inet.h>
#    include <cerrno>
#    include <netinet/in.h>
#    include <poll.h>
#    include <sys/socket.h>
#    include <unistd.h>
#    ifdef __linux__
#        include <sys/random.h>
#    else
#        include <cstdlib>
#    endif
#endif

namespace natui::devflow::detail
{
#ifdef _WIN32
    using native_socket_t = SOCKET;
    inline constexpr native_socket_t k_invalid_socket = INVALID_SOCKET;
    inline constexpr short k_poll_in = POLLRDNORM;
    inline constexpr short k_poll_out = POLLWRNORM;

    inline void ensure_sockets_initialized() noexcept
    {
        struct wsa_init
        {
            wsa_init() noexcept
            {
                WSADATA data{};
                (void)WSAStartup(MAKEWORD(2, 2), &data);
            }
            wsa_init(const wsa_init&) = delete;
            wsa_init& operator=(const wsa_init&) = delete;
            wsa_init(wsa_init&&) = delete;
            wsa_init& operator=(wsa_init&&) = delete;
            ~wsa_init()
            {
                (void)WSACleanup();
            }
        };
        static const wsa_init instance;
        (void)instance;
    }

    inline void close_native_socket(native_socket_t s) noexcept
    {
        if (s != k_invalid_socket)
        {
            (void)closesocket(s);
        }
    }

    inline int poll_single(native_socket_t s, short events, int timeout_ms) noexcept
    {
        WSAPOLLFD pfd{};
        pfd.fd = s;
        pfd.events = events;
        return WSAPoll(&pfd, 1, timeout_ms);
    }

    inline bool fill_random_bytes(std::span<std::uint8_t> out) noexcept
    {
        if (out.empty())
        {
            return true;
        }
        return BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()),
                               BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
    }
#else
    using native_socket_t = int;
    inline constexpr native_socket_t k_invalid_socket = -1;
    inline constexpr short k_poll_in = POLLIN;
    inline constexpr short k_poll_out = POLLOUT;

    inline void ensure_sockets_initialized() noexcept {}

    inline void close_native_socket(native_socket_t s) noexcept
    {
        if (s != k_invalid_socket)
        {
            (void)::close(s);
        }
    }

    inline int poll_single(native_socket_t s, short events, int timeout_ms) noexcept
    {
        pollfd pfd{};
        pfd.fd = s;
        pfd.events = events;
        while (true)
        {
            const int rc = ::poll(&pfd, 1, timeout_ms);
            if (rc < 0 && errno == EINTR)
            {
                continue;
            }
            return rc;
        }
    }

    inline bool fill_random_bytes(std::span<std::uint8_t> out) noexcept
    {
#    ifdef __linux__
        std::size_t off = 0;
        while (off < out.size())
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const ssize_t got = ::getrandom(out.data() + off, out.size() - off, 0);
            if (got < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                return false;
            }
            off += static_cast<std::size_t>(got);
        }
        return true;
#    else
        ::arc4random_buf(out.data(), out.size());
        return true;
#    endif
    }
#endif

    class socket_fd
    {
    public:
        socket_fd() noexcept = default;
        explicit socket_fd(native_socket_t s) noexcept : fd_(s) {}
        ~socket_fd()
        {
            reset();
        }

        socket_fd(const socket_fd&) = delete;
        socket_fd& operator=(const socket_fd&) = delete;

        socket_fd(socket_fd&& other) noexcept : fd_(other.release()) {}
        socket_fd& operator=(socket_fd&& other) noexcept
        {
            if (this != &other)
            {
                reset(other.release());
            }
            return *this;
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return fd_ != k_invalid_socket;
        }
        [[nodiscard]] native_socket_t get() const noexcept
        {
            return fd_;
        }

        native_socket_t release() noexcept
        {
            const native_socket_t tmp = fd_;
            fd_ = k_invalid_socket;
            return tmp;
        }

        void reset(native_socket_t s = k_invalid_socket) noexcept
        {
            if (fd_ != k_invalid_socket)
            {
                close_native_socket(fd_);
            }
            fd_ = s;
        }

    private:
        native_socket_t fd_{k_invalid_socket};
    };

    inline void disable_sigpipe(native_socket_t s) noexcept
    {
#ifdef SO_NOSIGPIPE
        const int one = 1;
        (void)::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
        (void)s;
#endif
    }

    inline bool send_all(native_socket_t s, std::string_view data, int timeout_ms) noexcept
    {
        std::size_t sent_total = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (sent_total < data.size())
        {
            const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            const int wait_ms = static_cast<int>(rem.count());
            if (wait_ms <= 0 || poll_single(s, k_poll_out, wait_ms) <= 0)
            {
                return false;
            }
            const std::size_t left = data.size() - sent_total;
#ifdef _WIN32
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const int n = ::send(s, data.data() + sent_total, static_cast<int>(left), 0);
#elifdef MSG_NOSIGNAL
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const ssize_t n = ::send(s, data.data() + sent_total, left, MSG_NOSIGNAL);
#else
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const ssize_t n = ::send(s, data.data() + sent_total, left, 0);
#endif
            if (n <= 0)
            {
                return false;
            }
            sent_total += static_cast<std::size_t>(n);
        }
        return true;
    }

    inline void wake_loopback(std::uint16_t port) noexcept
    {
        if (port == 0)
        {
            return;
        }
        const socket_fd wake(::socket(AF_INET, SOCK_STREAM, 0));
        if (!wake.valid())
        {
            return;
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const int rc = ::connect(wake.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
        (void)rc;
    }
} // namespace natui::devflow::detail
