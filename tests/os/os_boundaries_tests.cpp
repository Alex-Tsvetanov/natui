#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "natui/os/boundaries.hpp"

namespace natui::tests
{
    TEST(OsBoundariesTests, RejectsPathTraversalSymlinkEscapeAndBadUrls)
    {
        const auto tmp = std::filesystem::temp_directory_path() / "natui_os_boundary_test";
        std::filesystem::remove_all(tmp);
        std::filesystem::create_directories(tmp / "sub");
        {
            std::ofstream f(tmp / "sub" / "hello.txt");
            f << "ok";
        }

        // Valid relative path
        const auto ok = os::file_system::resolve_bundle_path(tmp, "sub/hello.txt");
        ASSERT_TRUE(ok.has_value());

        // Reject traversal, absolute, drive prefix, NUL, invalid UTF-8
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "../etc/passwd").has_value());
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "sub/../../etc/passwd").has_value());
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "/etc/passwd").has_value());
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "C:\\Windows\\win.ini").has_value());
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, std::string_view("a\0b", 3)).has_value());
        EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "\xFF\xFE").has_value());

#if !defined(_WIN32)
        // Reject symlink escaping bundle_root
        const auto outside = std::filesystem::temp_directory_path() / "natui_outside_secret.txt";
        {
            std::ofstream f(outside);
            f << "secret";
        }
        std::error_code ec;
        std::filesystem::create_symlink(outside, tmp / "escape_link", ec);
        if (!ec)
        {
            EXPECT_FALSE(os::file_system::resolve_bundle_path(tmp, "escape_link").has_value());
        }
        std::filesystem::remove(outside);
#endif
        std::filesystem::remove_all(tmp);

        // Browser URL allowlist
        EXPECT_TRUE(os::browser::validate_http_url("https://example.org/docs?a=1"));
        EXPECT_TRUE(os::browser::validate_http_url("HTTP://127.0.0.1:8080/ready"));
        EXPECT_FALSE(os::browser::validate_http_url("javascript:alert(1)"));
        EXPECT_FALSE(os::browser::validate_http_url("file:///etc/passwd"));
        EXPECT_FALSE(os::browser::validate_http_url("data:text/html,hi"));
        EXPECT_FALSE(os::browser::validate_http_url("https://user@evil.example/"));
        EXPECT_FALSE(os::browser::validate_http_url("https://example.org/\nHeader: x"));

        // SecureStorage UTF-8 key validation
        EXPECT_TRUE(os::secure_storage::validate_key("auth_token"));
        EXPECT_FALSE(os::secure_storage::validate_key(""));
        EXPECT_FALSE(os::secure_storage::validate_key("\xFF\xFE"));
        EXPECT_FALSE(os::secure_storage::validate_key("bad\nkey"));
        EXPECT_FALSE(os::secure_storage::validate_value("bad\xFF"));

        // HybridWebView origin + main-frame enforcement
        EXPECT_TRUE(os::hybrid_webview::is_allowed_bridge_request(true, "https://app.local", "https://app.local"));
        EXPECT_FALSE(os::hybrid_webview::is_allowed_bridge_request(false, "https://app.local", "https://app.local"));
        EXPECT_FALSE(os::hybrid_webview::is_allowed_bridge_request(true, "https://evil.com", "https://app.local"));
    }
} // namespace natui::tests
