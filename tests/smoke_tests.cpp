#include <gtest/gtest.h>

#include "natui/core/version.hpp"

TEST(natui_smoke, version_is_non_empty)
{
    EXPECT_EQ(natui::core::version_string(), "0.1.0");
}
