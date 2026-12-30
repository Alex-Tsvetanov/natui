#include <gtest/gtest.h>

#include <string>

#include "emitter.hpp"
#include "markup.hpp"
#include "parser.hpp"

namespace natui::tests
{
    TEST(XamlcSecurityTests, RejectsDeepXmlAndDeepMarkupNesting)
    {
        std::string deep_xml = "<ContentPage><VerticalStackLayout>";
        for (int i = 0; i < 130; ++i)
        {
            deep_xml.append("<VerticalStackLayout>");
        }
        deep_xml.append("<Label Text=\"leaf\"/>");
        for (int i = 0; i < 130; ++i)
        {
            deep_xml.append("</VerticalStackLayout>");
        }
        deep_xml.append("</VerticalStackLayout></ContentPage>");

        const auto parsed = xamlc::parse_xaml_string(deep_xml, "natui::tests", "DeepPage");
        EXPECT_FALSE(parsed.ok());

        std::string deep_markup = "{Binding Path";
        for (int i = 0; i < 34; ++i)
        {
            deep_markup = "{Binding Path, FallbackValue=" + deep_markup + "}";
        }
        const auto mp = xamlc::parse_markup_value(deep_markup);
        EXPECT_FALSE(mp.ok());
    }

    TEST(XamlcSecurityTests, RejectsIdentifierInjectionKeywordsNaNAndUnknownSymbols)
    {
        // Injection attempt in x:Name
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Button x:Name="btn; system(\"id\"); //" Text="X"/></ContentPage>)",
                         "natui::tests", "BadPage")
                         .ok());

        // C++ keyword in x:Name
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Button x:Name="return" Text="X"/></ContentPage>)",
                         "natui::tests", "BadKwPage")
                         .ok());

        // C++ keyword in event handler
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Button Clicked="class" Text="X"/></ContentPage>)",
                         "natui::tests", "BadEvtPage")
                         .ok());

        // Unbalanced x:TypeArguments
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Label x:TypeArguments="Foo(Bar" Text="X"/></ContentPage>)",
                         "natui::tests", "BadArgsPage")
                         .ok());

        // NaN / Inf / non-finite numeric property
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Label FontSize="NaN" Text="X"/></ContentPage>)",
                         "natui::tests", "NanPage")
                         .ok());
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Label FontSize="inf" Text="X"/></ContentPage>)",
                         "natui::tests", "InfPage")
                         .ok());

        // Unknown control / property rejected at compile time
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><EvilWidget Foo="Bar"/></ContentPage>)",
                         "natui::tests", "UnknownCtlPage")
                         .ok());
        EXPECT_FALSE(xamlc::parse_xaml_string(
                         R"(<ContentPage><Label BogusProp="123"/></ContentPage>)",
                         "natui::tests", "UnknownPropPage")
                         .ok());
    }

    TEST(XamlcSecurityTests, EscapesStringLiteralPayloadsSafely)
    {
        const auto parsed = xamlc::parse_xaml_string(
            R"(<ContentPage><Label x:Name="lbl" Text="a&quot;); system(&quot;pwn&quot;); //&#10;??!"/></ContentPage>)",
            "natui::tests", "EscPage");
        ASSERT_TRUE(parsed.ok()) << parsed.error;
        const auto emitted = xamlc::emit_cpp(*parsed.doc, "EscPage.xaml.hpp");
        ASSERT_TRUE(emitted.ok()) << emitted.error;
        // Must contain escaped quotes and trigraph protection, never raw unescaped ');
        EXPECT_EQ(emitted.cpp.find("(\"a\");"), std::string::npos);
        EXPECT_NE(emitted.cpp.find(R"(\"); system(\"pwn\"); //\n)"), std::string::npos);
        EXPECT_NE(emitted.cpp.find(R"(\??)"), std::string::npos);
    }
} // namespace natui::tests
