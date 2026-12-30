#if defined(NDEBUG) && !defined(NATUI_ALLOW_DEVFLOW_IN_NDEBUG)
#    error "natui_devflow is strictly Debug-only and forbidden in Release builds"
#endif

#include "natui/devflow/agent.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <format>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "natui/core/charconv_sv.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/utf8.hpp"

#include "json.hpp"
#include "socket_compat.hpp"

namespace natui::devflow
{
    struct agent::impl
    {
        detail::socket_fd listen_fd;
    };

    namespace
    {
        [[nodiscard]] std::string bytes_to_hex(std::span<const std::uint8_t> bytes)
        {
            static constexpr std::string_view k_hex = "0123456789abcdef";
            std::string out;
            out.reserve(bytes.size() * 2U);
            for (const std::uint8_t b : bytes)
            {
                out.push_back(k_hex[(b >> 4U) & 0x0FU]);
                out.push_back(k_hex[b & 0x0FU]);
            }
            return out;
        }

        [[nodiscard]] bool constant_time_equals(std::string_view a, std::string_view b) noexcept
        {
            const std::size_t max_len = std::max(a.size(), b.size());
            volatile std::uint8_t diff = (a.size() == b.size()) ? 0U : 1U;
            for (std::size_t i = 0; i < max_len; ++i)
            {
                const std::uint8_t ca = (i < a.size()) ? static_cast<std::uint8_t>(a[i]) : 0U;
                const std::uint8_t cb = (i < b.size()) ? static_cast<std::uint8_t>(b[i]) : 0U;
                diff = static_cast<std::uint8_t>(diff | static_cast<std::uint8_t>(ca ^ cb));
            }
            return diff == 0U;
        }

        [[nodiscard]] bool iequals_ascii(std::string_view a, std::string_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < a.size(); ++i)
            {
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] std::string_view trim_ascii(std::string_view s) noexcept
        {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            {
                s.remove_prefix(1);
            }
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            {
                s.remove_suffix(1);
            }
            return s;
        }

        [[nodiscard]] bool is_allowed_host(std::string_view host, std::uint16_t bound_port)
        {
            const std::string_view h = trim_ascii(host);
            if (iequals_ascii(h, "127.0.0.1") || iequals_ascii(h, "localhost"))
            {
                return true;
            }
            const std::size_t colon = h.rfind(':');
            if (colon == std::string_view::npos)
            {
                return false;
            }
            const std::string_view name = h.substr(0, colon);
            const std::string_view port_sv = h.substr(colon + 1);
            if (!iequals_ascii(name, "127.0.0.1") && !iequals_ascii(name, "localhost"))
            {
                return false;
            }
            std::uint16_t parsed_port = 0;
            return core::parse_exact_sv(port_sv, parsed_port) && parsed_port == bound_port;
        }

        [[nodiscard]] bool is_json_content_type(std::string_view ct)
        {
            const std::size_t semi = ct.find(';');
            const std::string_view media = trim_ascii(semi == std::string_view::npos ? ct : ct.substr(0, semi));
            return iequals_ascii(media, "application/json");
        }

        void serialize_node_json(const ui::node& n, std::string& out)
        {
            out.push_back('{');
            out.append("\"handle\":");
            out.append(std::to_string(n.handle().raw));
            out.append(R"(,"kind":)");
            detail::append_json_escaped(out, core::describe(n.kind()).xaml_name);
            out.append(",\"name\":");
            detail::append_json_escaped(out, n.name());
            out.append(",\"automation_id\":");
            detail::append_json_escaped(out, n.automation_id());
            out.append(",\"text\":");
            detail::append_json_escaped(out, n.text());
            const gfx::rect fr = n.frame();
            out.append(std::format(R"(,"frame":{{"x":{},"y":{},"w":{},"h":{}}})", fr.x, fr.y, fr.width,
                                   fr.height));
            out.append(",\"children\":[");
            for (std::size_t i = 0; i < n.children().size(); ++i)
            {
                if (i > 0)
                {
                    out.push_back(',');
                }
                if (n.children()[i])
                {
                    serialize_node_json(*n.children()[i], out);
                }
                else
                {
                    out.append("null");
                }
            }
            out.append("]}");
        }

        [[nodiscard]] ui::node* resolve_target(const agent_hooks& hooks, std::string_view id_or_handle,
                                               bool is_handle)
        {
            if (is_handle)
            {
                std::uint64_t raw = 0;
                if (!core::parse_exact_sv(id_or_handle, raw) || hooks.context == nullptr)
                {
                    return nullptr;
                }
                return hooks.context->resolve(core::node_handle{raw});
            }
            if (!hooks.get_root)
            {
                return nullptr;
            }
            ui::node* root = hooks.get_root();
            if (root == nullptr)
            {
                return nullptr;
            }
            if (ui::node* by_name = root->find_by_name(id_or_handle))
            {
                return by_name;
            }
            return root->find_by_automation_id(id_or_handle);
        }

        template <class Fn>
        auto run_on_ui(const agent_hooks& hooks, int timeout_ms, Fn&& fn)
            -> std::optional<decltype(fn())>
        {
            using result_t = decltype(fn());
            // DevFlow requests run on the accept thread; always marshal through dispatcher when present.
            if (hooks.dispatcher == nullptr)
            {
                return fn();
            }
            auto prom = std::make_shared<std::promise<result_t>>();
            auto fut = prom->get_future();
            hooks.dispatcher->post([prom, func = std::forward<Fn>(fn)]() mutable {
                try
                {
                    if constexpr (std::is_void_v<result_t>)
                    {
                        func();
                        prom->set_value();
                    }
                    else
                    {
                        prom->set_value(func());
                    }
                }
                catch (...)
                {
                    prom->set_exception(std::current_exception());
                }
            });
            if (fut.wait_for(std::chrono::milliseconds(timeout_ms)) != std::future_status::ready)
            {
                return std::nullopt;
            }
            if constexpr (!std::is_void_v<result_t>)
            {
                return fut.get();
            }
            else
            {
                fut.get();
                return std::nullopt;
            }
        }

        [[nodiscard]] std::string make_http_response(int status, std::string_view reason, std::string_view json_body)
        {
            return std::format(
                "HTTP/1.1 {} {}\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: {}\r\n"
                "Connection: close\r\n"
                "Cache-Control: no-store\r\n"
                "\r\n{}",
                status, reason, json_body.size(), json_body);
        }

        struct parsed_http_request
        {
            std::string method;
            std::string path;
            std::string body;
            bool has_origin{false};
            std::optional<std::string> host;
            std::optional<std::string> authorization;
            std::optional<std::string> content_type;
            std::optional<std::size_t> content_length;
        };

        enum class read_status : std::uint8_t
        {
            ok,
            timeout,
            header_too_large,
            body_too_large,
            bad_request
        };

        [[nodiscard]] read_status read_http_request(detail::native_socket_t client, const agent_options& opts,
                                                    parsed_http_request& out)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(opts.io_timeout_ms);
            std::string buf;
            buf.reserve(1024);
            std::size_t header_end = std::string::npos;

            std::array<char, 2048> chunk{};
            while (header_end == std::string::npos)
            {
                const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now());
                const int wait_ms = static_cast<int>(rem.count());
                if (wait_ms <= 0)
                {
                    return read_status::timeout;
                }
                const int prc = detail::poll_single(client, detail::k_poll_in, wait_ms);
                if (prc == 0)
                {
                    return read_status::timeout;
                }
                if (prc < 0)
                {
                    return read_status::bad_request;
                }
#ifdef _WIN32
                const int n = ::recv(client, chunk.data(), static_cast<int>(chunk.size()), 0);
#else
                const ssize_t n = ::recv(client, chunk.data(), chunk.size(), 0);
#endif
                if (n <= 0)
                {
                    return read_status::bad_request;
                }
                buf.append(chunk.data(), static_cast<std::size_t>(n));
                const std::size_t found = buf.find("\r\n\r\n");
                if (found != std::string::npos)
                {
                    header_end = found + 4U;
                    if (found > opts.max_header_bytes)
                    {
                        return read_status::header_too_large;
                    }
                    break;
                }
                if (buf.size() > opts.max_header_bytes + 4U)
                {
                    return read_status::header_too_large;
                }
            }

            const std::string_view header_block(buf.data(), header_end - 4U);
            const std::size_t first_crlf = header_block.find("\r\n");
            const std::string_view req_line =
                (first_crlf == std::string_view::npos) ? header_block : header_block.substr(0, first_crlf);
            const std::size_t sp1 = req_line.find(' ');
            const std::size_t sp2 = (sp1 == std::string_view::npos) ? std::string_view::npos : req_line.find(' ', sp1 + 1U);
            if (sp1 == std::string_view::npos || sp2 == std::string_view::npos)
            {
                return read_status::bad_request;
            }
            out.method.assign(req_line.substr(0, sp1));
            out.path.assign(req_line.substr(sp1 + 1U, sp2 - sp1 - 1U));
            const std::string_view version = req_line.substr(sp2 + 1U);
            if (version != "HTTP/1.1" && version != "HTTP/1.0")
            {
                return read_status::bad_request;
            }

            if (first_crlf != std::string_view::npos)
            {
                std::size_t line_pos = first_crlf + 2U;
                while (line_pos < header_block.size())
                {
                    const std::size_t next_crlf = header_block.find("\r\n", line_pos);
                    const std::string_view line = (next_crlf == std::string_view::npos)
                                                      ? header_block.substr(line_pos)
                                                      : header_block.substr(line_pos, next_crlf - line_pos);
                    line_pos = (next_crlf == std::string_view::npos) ? header_block.size() : (next_crlf + 2U);

                    const std::size_t colon = line.find(':');
                    if (colon == std::string_view::npos)
                    {
                        return read_status::bad_request;
                    }
                    const std::string_view name = trim_ascii(line.substr(0, colon));
                    const std::string_view val = trim_ascii(line.substr(colon + 1U));

                    if (iequals_ascii(name, "Origin"))
                    {
                        out.has_origin = true;
                    }
                    else if (iequals_ascii(name, "Host"))
                    {
                        if (out.host.has_value())
                        {
                            return read_status::bad_request;
                        }
                        out.host = std::string(val);
                    }
                    else if (iequals_ascii(name, "Authorization"))
                    {
                        out.authorization = std::string(val);
                    }
                    else if (iequals_ascii(name, "Content-Type"))
                    {
                        out.content_type = std::string(val);
                    }
                    else if (iequals_ascii(name, "Content-Length"))
                    {
                        if (out.content_length.has_value())
                        {
                            // Reject duplicate Content-Length headers to prevent HTTP request smuggling.
                            return read_status::bad_request;
                        }
                        std::size_t len = 0;
                        if (!core::parse_exact_sv(val, len))
                        {
                            return read_status::bad_request;
                        }
                        if (len > opts.max_body_bytes)
                        {
                            return read_status::body_too_large;
                        }
                        out.content_length = len;
                    }
                    else if (iequals_ascii(name, "Transfer-Encoding"))
                    {
                        // Disallow chunked smuggling ambiguity on DevFlow loopback agent.
                        return read_status::bad_request;
                    }
                }
            }

            const std::size_t content_len = out.content_length.value_or(0U);
            if (content_len > 0U)
            {
                const std::size_t already = buf.size() - header_end;
                if (already > content_len && already > opts.max_body_bytes)
                {
                    return read_status::body_too_large;
                }
                out.body.assign(buf.substr(header_end, std::min(already, content_len)));
                while (out.body.size() < content_len)
                {
                    const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                        deadline - std::chrono::steady_clock::now());
                    const int wait_ms = static_cast<int>(rem.count());
                    if (wait_ms <= 0 || detail::poll_single(client, detail::k_poll_in, wait_ms) <= 0)
                    {
                        return read_status::timeout;
                    }
                    const std::size_t to_read = std::min(chunk.size(), content_len - out.body.size());
#ifdef _WIN32
                    const int n = ::recv(client, chunk.data(), static_cast<int>(to_read), 0);
#else
                    const ssize_t n = ::recv(client, chunk.data(), to_read, 0);
#endif
                    if (n <= 0)
                    {
                        return read_status::bad_request;
                    }
                    out.body.append(chunk.data(), static_cast<std::size_t>(n));
                }
            }
            return read_status::ok;
        }
    } // namespace

    agent::agent(agent_hooks hooks, agent_options opts)
        : hooks_(std::move(hooks)), opts_(opts), impl_(std::make_unique<impl>())
    {
    }

    agent::~agent()
    {
        stop();
    }

    bool agent::start()
    {
        if (running_.load(std::memory_order_acquire))
        {
            return true;
        }

        detail::ensure_sockets_initialized();

        std::array<std::uint8_t, 32> raw_tok{};
        if (!detail::fill_random_bytes(raw_tok))
        {
            return false;
        }
        token_ = bytes_to_hex(raw_tok);

        detail::socket_fd sock(::socket(AF_INET, SOCK_STREAM, 0));
        if (!sock.valid())
        {
            return false;
        }
        detail::disable_sigpipe(sock.get());

        const int reuse = 1;
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        (void)::setsockopt(sock.get(), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(opts_.port);

        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        if (::bind(sock.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
        {
            return false;
        }

        sockaddr_in bound{};
        socklen_t bound_len = sizeof(bound);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        if (::getsockname(sock.get(), reinterpret_cast<sockaddr*>(&bound), &bound_len) != 0)
        {
            return false;
        }

        if (::listen(sock.get(), 16) != 0)
        {
            return false;
        }

        impl_->listen_fd = std::move(sock);
        bound_port_.store(ntohs(bound.sin_port), std::memory_order_release);
        stop_requested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        accept_thread_ = std::thread([this]() { run_accept_loop(); });
        return true;
    }

    void agent::stop()
    {
        if (!running_.load(std::memory_order_acquire) && !accept_thread_.joinable())
        {
            return;
        }
        stop_requested_.store(true, std::memory_order_release);
        detail::wake_loopback(bound_port_.load(std::memory_order_acquire));
        if (accept_thread_.joinable())
        {
            accept_thread_.join();
        }
        impl_->listen_fd.reset();
        bound_port_.store(0, std::memory_order_release);
        running_.store(false, std::memory_order_release);
    }

    void agent::run_accept_loop()
    {
        while (!stop_requested_.load(std::memory_order_acquire))
        {
            const int prc = detail::poll_single(impl_->listen_fd.get(), detail::k_poll_in, 100);
            if (prc <= 0)
            {
                continue;
            }
            if (stop_requested_.load(std::memory_order_acquire))
            {
                break;
            }

            sockaddr_in peer{};
            socklen_t peer_len = sizeof(peer);
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
            const detail::socket_fd client(::accept(impl_->listen_fd.get(), reinterpret_cast<sockaddr*>(&peer), &peer_len));
            if (!client.valid())
            {
                continue;
            }
            if (stop_requested_.load(std::memory_order_acquire))
            {
                break;
            }
            detail::disable_sigpipe(client.get());

            parsed_http_request req;
            const read_status rs = read_http_request(client.get(), opts_, req);
            std::string resp;
            switch (rs)
            {
                case read_status::timeout:
                    resp = make_http_response(408, "Request Timeout", R"({"error":"timeout"})");
                    break;
                case read_status::header_too_large:
                    resp = make_http_response(431, "Request Header Fields Too Large", R"({"error":"header_too_large"})");
                    break;
                case read_status::body_too_large:
                    resp = make_http_response(413, "Payload Too Large", R"({"error":"payload_too_large"})");
                    break;
                case read_status::bad_request:
                    resp = make_http_response(400, "Bad Request", R"({"error":"bad_request"})");
                    break;
                case read_status::ok:
                {
                    if (req.has_origin)
                    {
                        resp = make_http_response(403, "Forbidden", R"({"error":"origin_forbidden"})");
                        break;
                    }
                    if (!req.host.has_value() || !is_allowed_host(*req.host, port()))
                    {
                        resp = make_http_response(403, "Forbidden", R"({"error":"host_forbidden"})");
                        break;
                    }
                    constexpr std::string_view k_bearer = "Bearer ";
                    if (!req.authorization.has_value() ||
                        req.authorization->size() <= k_bearer.size() ||
                        !std::string_view{*req.authorization}.starts_with(k_bearer) ||
                        !constant_time_equals(std::string_view{*req.authorization}.substr(k_bearer.size()), token_))
                    {
                        resp = make_http_response(401, "Unauthorized", R"({"error":"unauthorized"})");
                        break;
                    }

                    if (req.method == "POST")
                    {
                        if (!req.content_type.has_value() || !is_json_content_type(*req.content_type))
                        {
                            resp = make_http_response(415, "Unsupported Media Type", R"({"error":"unsupported_media_type"})");
                            break;
                        }
                    }

                    if (req.path == "/ready")
                    {
                        if (req.method != "GET")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        resp = make_http_response(200, "OK", R"({"ready":true})");
                    }
                    else if (req.path == "/tree")
                    {
                        if (req.method != "GET")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        const auto body = run_on_ui(hooks_, opts_.io_timeout_ms, [this]() -> std::string {
                            const ui::node* root = hooks_.get_root ? hooks_.get_root() : nullptr;
                            if (root == nullptr)
                            {
                                return R"({"root":null})";
                            }
                            std::string json = R"({"root":)";
                            serialize_node_json(*root, json);
                            json.push_back('}');
                            return json;
                        });
                        resp = body ? make_http_response(200, "OK", *body)
                                    : make_http_response(503, "Service Unavailable", R"({"error":"ui_timeout"})");
                    }
                    else if (req.path == "/tap")
                    {
                        if (req.method != "POST")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        std::vector<std::pair<std::string, std::string>> fields;
                        if (!detail::parse_json_flat_object(req.body, fields))
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"invalid_json"})");
                            break;
                        }
                        const auto id_val = detail::find_json_field(fields, "id");
                        const auto h_val = detail::find_json_field(fields, "handle");
                        const bool use_handle = (!id_val || id_val->empty()) && h_val && !h_val->empty();
                        std::string target =
                            use_handle ? std::string(*h_val) : (id_val ? std::string(*id_val) : std::string{});
                        if (target.empty())
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"missing_target"})");
                            break;
                        }
                        const auto hit = run_on_ui(
                            hooks_, opts_.io_timeout_ms,
                            [this, tgt = std::move(target), use_handle]() -> bool {
                                ui::node* n = resolve_target(hooks_, tgt, use_handle);
                                if (n == nullptr)
                                {
                                    return false;
                                }
                                n->send_clicked();
                                return true;
                            });
                        if (!hit.has_value())
                        {
                            resp = make_http_response(503, "Service Unavailable", R"({"error":"ui_timeout"})");
                        }
                        else if (!*hit)
                        {
                            resp = make_http_response(404, "Not Found", R"({"error":"target_not_found"})");
                        }
                        else
                        {
                            resp = make_http_response(200, "OK", R"({"tapped":true})");
                        }
                    }
                    else if (req.path == "/set-text")
                    {
                        if (req.method != "POST")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        std::vector<std::pair<std::string, std::string>> fields;
                        if (!detail::parse_json_flat_object(req.body, fields))
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"invalid_json"})");
                            break;
                        }
                        const auto id_val = detail::find_json_field(fields, "id");
                        const auto h_val = detail::find_json_field(fields, "handle");
                        const auto txt_val = detail::find_json_field(fields, "text");
                        const bool use_handle = (!id_val || id_val->empty()) && h_val && !h_val->empty();
                        std::string target =
                            use_handle ? std::string(*h_val) : (id_val ? std::string(*id_val) : std::string{});
                        if (target.empty() || !txt_val.has_value() || !core::is_valid_utf8(*txt_val) ||
                            core::contains_nul(*txt_val))
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"invalid_payload"})");
                            break;
                        }
                        std::string txt_owned(*txt_val);
                        const auto hit = run_on_ui(
                            hooks_, opts_.io_timeout_ms,
                            [this, tgt = std::move(target), use_handle, txt = std::move(txt_owned)]() mutable -> bool {
                                ui::node* n = resolve_target(hooks_, tgt, use_handle);
                                if (n == nullptr)
                                {
                                    return false;
                                }
                                n->send_text_changed_from_native(std::move(txt));
                                return true;
                            });
                        if (!hit.has_value())
                        {
                            resp = make_http_response(503, "Service Unavailable", R"({"error":"ui_timeout"})");
                        }
                        else if (!*hit)
                        {
                            resp = make_http_response(404, "Not Found", R"({"error":"target_not_found"})");
                        }
                        else
                        {
                            resp = make_http_response(200, "OK", R"({"updated":true})");
                        }
                    }
                    else if (req.path == "/set-page")
                    {
                        if (req.method != "POST")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        std::vector<std::pair<std::string, std::string>> fields;
                        if (!detail::parse_json_flat_object(req.body, fields))
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"invalid_json"})");
                            break;
                        }
                        const auto page = detail::find_json_field(fields, "page");
                        if (!page || page->empty() || !core::is_valid_utf8(*page))
                        {
                            resp = make_http_response(400, "Bad Request", R"({"error":"missing_page"})");
                            break;
                        }
                        std::string page_owned(*page);
                        const auto switched =
                            run_on_ui(hooks_, opts_.io_timeout_ms, [this, p = std::move(page_owned)]() -> bool {
                                return hooks_.set_page ? hooks_.set_page(p) : false;
                            });
                        if (!switched.has_value())
                        {
                            resp = make_http_response(503, "Service Unavailable", R"({"error":"ui_timeout"})");
                        }
                        else if (!*switched)
                        {
                            resp = make_http_response(404, "Not Found", R"({"error":"page_not_found"})");
                        }
                        else
                        {
                            resp = make_http_response(200, "OK", R"({"page_set":true})");
                        }
                    }
                    else if (req.path == "/shutdown")
                    {
                        if (req.method != "POST")
                        {
                            resp = make_http_response(405, "Method Not Allowed", R"({"error":"method_not_allowed"})");
                            break;
                        }
                        // Never call std::exit() on the accept thread; post clean shutdown onto the UI dispatcher.
                        if (hooks_.on_shutdown)
                        {
                            if (hooks_.dispatcher != nullptr)
                            {
                                hooks_.dispatcher->post([cb = hooks_.on_shutdown]() { cb(); });
                            }
                            else
                            {
                                hooks_.on_shutdown();
                            }
                        }
                        resp = make_http_response(200, "OK", R"({"shutting_down":true})");
                    }
                    else
                    {
                        resp = make_http_response(404, "Not Found", R"({"error":"not_found"})");
                    }
                    break;
                }
            }

            (void)detail::send_all(client.get(), resp, opts_.io_timeout_ms);
        }
    }
} // namespace natui::devflow
