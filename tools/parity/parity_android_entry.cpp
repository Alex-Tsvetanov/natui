#include <jni.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_set>

#include "natui/hosting/app.hpp"
#include "parity_codebehind.hpp"
#include "parity_registry.hpp"

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void* reserved);

namespace
{
    [[nodiscard]] std::unordered_set<std::string> split_csv(std::string_view s)
    {
        std::unordered_set<std::string> out;
        std::size_t pos = 0;
        while (pos <= s.size())
        {
            const std::size_t comma = s.find(',', pos);
            const std::string_view item =
                (comma == std::string_view::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
            if (!item.empty())
            {
                out.emplace(item);
            }
            if (comma == std::string_view::npos)
            {
                break;
            }
            pos = comma + 1;
        }
        return out;
    }

    [[nodiscard]] std::string jstring_to_std(JNIEnv* env, jstring s)
    {
        if (env == nullptr || s == nullptr)
        {
            return {};
        }
        const char* const p = env->GetStringUTFChars(s, nullptr);
        std::string out = (p != nullptr) ? std::string(p) : std::string{};
        if (p != nullptr)
        {
            env->ReleaseStringUTFChars(s, p);
        }
        return out;
    }
} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_dev_natui_testhost_NatuiInstrumentation_nativeRunParity(
    JNIEnv* env, jclass cls, jstring jout_dir, jstring jasset_root, jstring jpages_csv, jstring /*jfilter*/)
{
    (void)cls;
    const std::string out_dir = jstring_to_std(env, jout_dir);
    const std::string asset_root = jstring_to_std(env, jasset_root);
    const std::string pages_csv = jstring_to_std(env, jpages_csv);
    const auto filter_set = split_csv(pages_csv);

    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    int captured = 0;
    int failed = 0;
    constexpr double kWidthDp = 1080.0 / 2.75;
    constexpr double kHeightDp = 2340.0 / 2.75;
    constexpr double kTopInsetDp = 136.0 / 2.75;
    constexpr double kBottomInsetDp = 66.0 / 2.75;
    constexpr double kScale = 2.75;

    for (const auto& entry : natui::parity::all_pages())
    {
        if (!filter_set.empty() && !filter_set.contains(std::string(entry.key)))
        {
            continue;
        }
        for (const bool dark_theme : {false, true})
        {
            natui::hosting::app application;
            application.context().dark_theme = dark_theme;
            application.context().asset_root = asset_root;
            natui::parity::load_app_colors(*application.context().app_resources);

            auto root = entry.create(application.context());
            if (!root)
            {
                ++failed;
                continue;
            }
            natui::parity::apply_reference_codebehind(entry.key, *root);
            application.mount_root(std::move(root), {kWidthDp, kHeightDp});

            const std::string suffix = dark_theme ? "_dark.png" : "_light.png";
            const std::filesystem::path png_path =
                std::filesystem::path(out_dir) / (std::string(entry.key) + suffix);
            if (application.capture_png({kWidthDp, kHeightDp}, kTopInsetDp, kScale, png_path.string(), 1.0,
                                        kBottomInsetDp))
            {
                ++captured;
            }
            else
            {
                ++failed;
            }
        }
    }

    std::string report = "natui android parity captured=" + std::to_string(captured) +
                         " failed=" + std::to_string(failed) + "\n";
    if (failed == 0 && captured > 0)
    {
        report += "OK (1 test)\n";
    }
    return env->NewStringUTF(report.c_str());
}
