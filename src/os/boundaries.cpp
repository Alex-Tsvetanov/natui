#include "natui/os/boundaries.hpp"

#include <algorithm>
#include <cctype>
#include <system_error>

#include "natui/core/utf8.hpp"

namespace natui::os
{
    namespace file_system
    {
        std::optional<std::filesystem::path> resolve_bundle_path(const std::filesystem::path& bundle_root,
                                                                 std::string_view relative_path)
        {
            if (relative_path.empty() || !core::is_valid_utf8(relative_path) || core::contains_nul(relative_path))
            {
                return std::nullopt;
            }
            // Reject control characters, leading slashes, Windows drive prefixes ("C:...") or UNC paths.
            for (const char ch : relative_path)
            {
                if (static_cast<unsigned char>(ch) < 0x20U || ch == '\\')
                {
                    return std::nullopt;
                }
            }
            if (relative_path.front() == '/' ||
                (relative_path.size() >= 2 && std::isalpha(static_cast<unsigned char>(relative_path[0])) != 0 &&
                 relative_path[1] == ':'))
            {
                return std::nullopt;
            }

            std::error_code ec;
            const std::filesystem::path canon_root = std::filesystem::weakly_canonical(bundle_root, ec);
            if (ec || canon_root.empty())
            {
                return std::nullopt;
            }

            const std::filesystem::path rel_p(relative_path);
            if (rel_p.is_absolute())
            {
                return std::nullopt;
            }
            for (const auto& part : rel_p)
            {
                if (part == "..")
                {
                    return std::nullopt;
                }
            }

            std::filesystem::path candidate = std::filesystem::weakly_canonical(canon_root / rel_p, ec);
            if (ec)
            {
                return std::nullopt;
            }

            // Component-wise prefix check ensures /bundle/root2 does not match /bundle/root.
            auto rit = canon_root.begin();
            auto cit = candidate.begin();
            for (; rit != canon_root.end(); ++rit, ++cit)
            {
                if (cit == candidate.end() || *rit != *cit)
                {
                    return std::nullopt;
                }
            }
            return candidate;
        }
    } // namespace file_system

    namespace browser
    {
        namespace
        {
            [[nodiscard]] bool starts_with_ci(std::string_view s, std::string_view prefix) noexcept
            {
                if (s.size() < prefix.size())
                {
                    return false;
                }
                for (std::size_t i = 0; i < prefix.size(); ++i)
                {
                    if (std::tolower(static_cast<unsigned char>(s[i])) !=
                        std::tolower(static_cast<unsigned char>(prefix[i])))
                    {
                        return false;
                    }
                }
                return true;
            }
        } // namespace

        bool validate_http_url(std::string_view url)
        {
            if (url.empty() || !core::is_valid_utf8(url) || core::contains_nul(url))
            {
                return false;
            }
            for (const char c : url)
            {
                const auto u = static_cast<unsigned char>(c);
                if (u <= 0x20U || u == 0x7FU)
                {
                    return false;
                }
            }

            std::size_t scheme_len = 0;
            if (starts_with_ci(url, "https://"))
            {
                scheme_len = 8;
            }
            else if (starts_with_ci(url, "http://"))
            {
                scheme_len = 7;
            }
            else
            {
                return false;
            }

            const std::string_view rest = url.substr(scheme_len);
            if (rest.empty() || rest.front() == '/' || rest.front() == '?' || rest.front() == '#')
            {
                return false;
            }
            const std::size_t slash = rest.find('/');
            const std::string_view authority = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
            return !authority.empty() && !authority.contains('@');
        }
    } // namespace browser

    namespace secure_storage
    {
        bool validate_key(std::string_view key) noexcept
        {
            if (key.empty() || key.size() > k_max_key_bytes || !core::is_valid_utf8(key) || core::contains_nul(key))
            {
                return false;
            }
            return std::ranges::all_of(key, [](char c) {
                const auto u = static_cast<unsigned char>(c);
                return u >= 0x20U && u != 0x7FU;
            });
        }

        bool validate_value(std::string_view value) noexcept
        {
            return core::is_valid_utf8(value) && !core::contains_nul(value);
        }
    } // namespace secure_storage

    namespace hybrid_webview
    {
        bool is_allowed_bridge_request(bool is_main_frame, std::string_view request_origin,
                                       std::string_view allowed_origin) noexcept
        {
            if (!is_main_frame || request_origin.empty() || allowed_origin.empty())
            {
                return false;
            }
            return request_origin == allowed_origin;
        }
    } // namespace hybrid_webview
} // namespace natui::os
