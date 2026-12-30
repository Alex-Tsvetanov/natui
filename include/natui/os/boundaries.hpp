#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

namespace natui::os
{
    namespace file_system
    {
        /// Resolves `relative_path` inside canonical `bundle_root`.
        /// Rejects invalid UTF-8, NUL bytes, empty paths, absolute paths, Windows drive letters,
        /// `..` traversal components, and symlinks pointing outside `bundle_root`.
        [[nodiscard]] std::optional<std::filesystem::path> resolve_bundle_path(
            const std::filesystem::path& bundle_root, std::string_view relative_path);
    } // namespace file_system

    namespace browser
    {
        /// Allows strictly UTF-8, whitespace-free, control-char-free `http://` or `https://` URLs with a non-empty host.
        [[nodiscard]] bool validate_http_url(std::string_view url);
    } // namespace browser

    namespace secure_storage
    {
        inline constexpr std::size_t k_max_key_bytes = 256;

        [[nodiscard]] bool validate_key(std::string_view key) noexcept;
        [[nodiscard]] bool validate_value(std::string_view value) noexcept;
    } // namespace secure_storage

    namespace hybrid_webview
    {
        /// Enforces HybridWebView JS-to-C++ bridge security: main frame only AND exact origin match.
        [[nodiscard]] bool is_allowed_bridge_request(bool is_main_frame, std::string_view request_origin,
                                                     std::string_view allowed_origin) noexcept;
    } // namespace hybrid_webview
} // namespace natui::os
