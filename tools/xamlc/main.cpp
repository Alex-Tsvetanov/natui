#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

#include "emitter.hpp"
#include "parser.hpp"

namespace
{
    [[nodiscard]] bool write_text_file(const std::filesystem::path& path, std::string_view content)
    {
        if (path.has_parent_path())
        {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        return out.good();
    }
} // namespace

int main(int argc, char** argv)
{
    try
    {
        std::string input_path;
        std::string out_hpp_path;
        std::string out_cpp_path;
        std::string ns_override;
        std::string class_override;

        for (int i = 1; i < argc; ++i)
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            const std::string_view arg = argv[i];
            auto next_val = [&](std::string& dst) -> bool {
                if (i + 1 >= argc)
                {
                    return false;
                }
                // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
                dst = argv[++i];
                return true;
            };

            if (arg == "--input")
            {
                if (!next_val(input_path))
                {
                    std::cerr << "natui-xamlc: --input requires a value\n";
                    return 2;
                }
            }
            else if (arg == "--out-hpp")
            {
                if (!next_val(out_hpp_path))
                {
                    std::cerr << "natui-xamlc: --out-hpp requires a value\n";
                    return 2;
                }
            }
            else if (arg == "--out-cpp")
            {
                if (!next_val(out_cpp_path))
                {
                    std::cerr << "natui-xamlc: --out-cpp requires a value\n";
                    return 2;
                }
            }
            else if (arg == "--namespace")
            {
                if (!next_val(ns_override))
                {
                    std::cerr << "natui-xamlc: --namespace requires a value\n";
                    return 2;
                }
            }
            else if (arg == "--class")
            {
                if (!next_val(class_override))
                {
                    std::cerr << "natui-xamlc: --class requires a value\n";
                    return 2;
                }
            }
            else
            {
                std::cerr << "natui-xamlc: unknown argument: " << arg << '\n';
                return 2;
            }
        }

        if (input_path.empty() || out_hpp_path.empty() || out_cpp_path.empty())
        {
            std::cerr << "usage: natui-xamlc --input <file.xaml> --out-hpp <out.hpp> --out-cpp <out.cpp> "
                         "[--namespace <ns>] [--class <cls>]\n";
            return 2;
        }

        const natui::xamlc::xaml_parse_result parsed =
            natui::xamlc::parse_xaml_file(input_path, ns_override, class_override);
        if (!parsed.error.empty() || !parsed.doc.has_value())
        {
            std::cerr << "natui-xamlc error: " << parsed.error << '\n';
            return 1;
        }

        const std::string header_name = std::filesystem::path(out_hpp_path).filename().string();
        const natui::xamlc::emitted_cpp emitted = natui::xamlc::emit_cpp(*parsed.doc, header_name);
        if (!emitted.ok())
        {
            std::cerr << "natui-xamlc emit error: " << emitted.error << '\n';
            return 1;
        }

        if (!write_text_file(out_hpp_path, emitted.hpp) || !write_text_file(out_cpp_path, emitted.cpp))
        {
            std::cerr << "natui-xamlc: failed to write generated output files\n";
            return 1;
        }

        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "natui-xamlc fatal error: " << ex.what() << '\n';
        return 1;
    }
    catch (...)
    {
        std::cerr << "natui-xamlc fatal error\n";
        return 1;
    }
}
