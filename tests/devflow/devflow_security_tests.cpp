#include <gtest/gtest.h>

#include <chrono>
#include <format>
#include <string>

#if !defined(_WIN32)
#    include <arpa/inet.h>
#    include <netinet/in.h>
#    include <sys/socket.h>
#    include <unistd.h>
#endif

#include "natui/core/dispatcher.hpp"
#include "natui/devflow/agent.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/node.hpp"
#include "test_http_client.hpp"

namespace natui::tests
{
    TEST(DevFlowSecurityTests, RejectsUnauthorizedOriginHostSmugglingAndInvalidUtf8)
    {
        core::manual_dispatcher disp;
        ui::ui_context ctx;
        ctx.disp = &disp;
        const auto bp = ui::content_page("Sec").children({ui::entry().automation_id("e1")});
        auto root = bp.materialize(&ctx);

        devflow::agent agent(
            devflow::agent_hooks{
                .context = &ctx,
                .dispatcher = &disp,
                .get_root = [&root]() { return root.get(); },
                .set_page = [](std::string_view) { return false; },
                .on_shutdown = []() {},
            },
            devflow::agent_options{.port = 0, .io_timeout_ms = 250, .max_header_bytes = 2048, .max_body_bytes = 512});
        ASSERT_TRUE(agent.start());
        const auto port = agent.port();
        const auto tok = agent.token();

        // 1. Missing or wrong token -> 401
        const auto no_tok = send_raw_http(
            port, std::format("GET /ready HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nConnection: close\r\n\r\n", port));
        EXPECT_EQ(no_tok.status_code, 401);

        const auto wrong_tok = authed_get(port, "/ready", std::string(64, '0'));
        EXPECT_EQ(wrong_tok.status_code, 401);

        // 2. Origin header present -> 403 Forbidden (browser CSRF/DNS-rebinding defense)
        const auto with_origin = send_raw_http(
            port, std::format("GET /ready HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nOrigin: http://evil.example\r\n"
                              "Authorization: Bearer {}\r\nConnection: close\r\n\r\n",
                              port, tok));
        EXPECT_EQ(with_origin.status_code, 403);

        // 3. Invalid Host -> 403 Forbidden
        const auto bad_host = send_raw_http(
            port, std::format("GET /ready HTTP/1.1\r\nHost: attacker.com\r\n"
                              "Authorization: Bearer {}\r\nConnection: close\r\n\r\n",
                              tok));
        EXPECT_EQ(bad_host.status_code, 403);

        // 4. POST without application/json -> 415 Unsupported Media Type
        const auto bad_ct = send_raw_http(
            port, std::format("POST /tap HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAuthorization: Bearer {}\r\n"
                              "Content-Type: text/plain\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{{}}",
                              port, tok));
        EXPECT_EQ(bad_ct.status_code, 415);

        // 5. Duplicate Content-Length -> 400 Bad Request
        const auto dup_cl = send_raw_http(
            port, std::format("POST /tap HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAuthorization: Bearer {}\r\n"
                              "Content-Type: application/json\r\nContent-Length: 2\r\nContent-Length: 2\r\n"
                              "Connection: close\r\n\r\n{{}}",
                              port, tok));
        EXPECT_EQ(dup_cl.status_code, 400);

        // 6. Oversized headers -> 431
        const std::string big_hdr(3000, 'a');
        const auto hdr_too_big = send_raw_http(
            port, std::format("GET /ready HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nX-Pad: {}\r\n\r\n", port, big_hdr));
        EXPECT_EQ(hdr_too_big.status_code, 431);

        // 7. Oversized body -> 413
        const std::string big_body(1024, 'x');
        const auto body_too_big = send_raw_http(
            port, std::format("POST /tap HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAuthorization: Bearer {}\r\n"
                              "Content-Type: application/json\r\nContent-Length: {}\r\n\r\n",
                              port, tok, big_body.size()));
        EXPECT_EQ(body_too_big.status_code, 413);

        // 8. Invalid UTF-8 in /set-text -> 400 Bad Request
        const std::string bad_utf8_json = "{\"id\":\"e1\",\"text\":\"\xFF\xFE\"}";
        const auto bad_utf8 = authed_post(port, "/set-text", tok, bad_utf8_json);
        EXPECT_EQ(bad_utf8.status_code, 400);

#if !defined(_WIN32)
        // 9. Slowloris partial header client times out within io_timeout_ms (250ms) and does not wedge server
        const int slow_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        ASSERT_GE(slow_fd, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        ASSERT_EQ(::connect(slow_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);
        constexpr std::string_view k_partial = "GET /ready HTTP/1.1\r\n";
        (void)::send(slow_fd, k_partial.data(), k_partial.size(), 0);
        std::array<char, 512> resp_buf{};
        const auto t0 = std::chrono::steady_clock::now();
        const ssize_t n = ::recv(slow_fd, resp_buf.data(), resp_buf.size(), 0);
        const auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
        ::close(slow_fd);
        ASSERT_GT(n, 0);
        EXPECT_LT(dt.count(), 1500);
        const std::string_view slow_reply(resp_buf.data(), static_cast<std::size_t>(n));
        EXPECT_NE(slow_reply.find("408"), std::string_view::npos);
#endif

        // Server remains healthy afterwards
        EXPECT_EQ(authed_get(port, "/ready", tok).status_code, 200);
        agent.stop();
    }
} // namespace natui::tests
