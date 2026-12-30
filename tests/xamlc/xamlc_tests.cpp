#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "CounterPage.xaml.hpp"
#include "emitter.hpp"
#include "natui/core/binding.hpp"
#include "natui/layout/layout_engine.hpp"
#include "parser.hpp"

namespace natui::tests
{
    namespace
    {
        class counter_vm final : public core::observable_object
        {
        public:
            [[nodiscard]] int count() const noexcept
            {
                return count_;
            }
            void set_count(int c)
            {
                if (count_ != c)
                {
                    count_ = c;
                    notify_property_changed("Count");
                }
            }

            [[nodiscard]] const std::string& greeting() const noexcept
            {
                return greeting_;
            }
            void set_greeting(std::string g)
            {
                if (greeting_ != g)
                {
                    greeting_ = std::move(g);
                    notify_property_changed("Greeting");
                }
            }

        private:
            int count_{0};
            std::string greeting_{"Hello"};
        };
    } // namespace

    TEST(XamlcTests, InitializesTreeStylesLayoutEventsTemplatesAndCompiledBindings)
    {
        ui::ui_context ctx;
        CounterPage page;
        int clicks = 0;
        auto vm = std::make_shared<counter_vm>();

        page.on_inc_button_clicked = [&]() {
            ++clicks;
            vm->set_count(clicks);
        };

        page.initialize_component(&ctx);
        page.bind_view_model(vm);

        ASSERT_NE(page.root, nullptr);
        ASSERT_NE(page.heading_label, nullptr);
        ASSERT_NE(page.inc_button, nullptr);
        ASSERT_NE(page.name_entry, nullptr);
        ASSERT_NE(page.count_label, nullptr);

        // Resources & Styles applied
        EXPECT_EQ(page.heading_label->text(), "Counter");
        EXPECT_DOUBLE_EQ(page.heading_label->get<double>(core::prop_id::font_size), 24.0);
        // Implicit style applied to count_label (FontSize=16)
        EXPECT_DOUBLE_EQ(page.count_label->get<double>(core::prop_id::font_size), 16.0);
        // Explicit StaticResource style applied to inc_button (Accent = #512BD4, CornerRadius = 12)
        EXPECT_EQ(page.inc_button->get<gfx::color>(core::prop_id::background_color),
                  *gfx::color::try_parse("#512BD4"));
        EXPECT_EQ(page.inc_button->get<gfx::corner_radius>(core::prop_id::corner_radius),
                  gfx::corner_radius{12.0});

        // Initial compiled bindings populated
        EXPECT_EQ(page.name_entry->text(), "Hello");
        EXPECT_EQ(page.count_label->text(), "Clicks: 0");

        // Button event -> VM update -> compiled OneWay StringFormat binding refresh
        page.inc_button->send_clicked();
        EXPECT_EQ(clicks, 1);
        EXPECT_EQ(page.count_label->text(), "Clicks: 1");

        // TwoWay native edit -> VM update
        page.name_entry->send_text_changed_from_native("Ada");
        EXPECT_EQ(vm->greeting(), "Ada");

        // DataTemplate instantiation
        auto row = page.create_template_RowTemplate(&ctx);
        ASSERT_NE(row, nullptr);
        EXPECT_EQ(row->text(), "Row Item");

        // Layout geometry
        layout::layout_subtree(*page.root, {0.0, 0.0, 400.0, 300.0});
        EXPECT_GT(page.inc_button->frame().x, page.heading_label->frame().x);
        EXPECT_DOUBLE_EQ(page.inc_button->frame().width, 120.0);
    }

    TEST(XamlcWave3Tests, ParsesClipGeometryGroupPathFigureControlTemplateAndTableView)
    {
        // 1. Image.Clip with GeometryGroup -> EllipseGeometry
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <Image Source="bot.png">
    <Image.Clip>
      <GeometryGroup FillRule="EvenOdd">
        <EllipseGeometry Center="50,50" RadiusX="40" RadiusY="30" />
      </GeometryGroup>
    </Image.Clip>
  </Image>
</ContentPage>)",
                                                      "natui::tests", "ClipPage");
            ASSERT_TRUE(res.ok()) << res.error;
            ASSERT_EQ(res.doc->root.children.size(), 1U);
            const auto& img = res.doc->root.children[0];
            bool found_clip = false;
            for (const auto& pa : img.props)
            {
                if (pa.id == core::prop_id::clip)
                {
                    found_clip = true;
                    const auto* pv = std::get_if<core::prop_value>(&pa.value);
                    ASSERT_NE(pv, nullptr);
                    const auto* gref = std::get_if<core::geometry_ref>(pv);
                    ASSERT_NE(gref, nullptr);
                    ASSERT_TRUE(gref->ptr != nullptr);
                    EXPECT_EQ(gref->ptr->kind, core::geometry_kind::group);
                    EXPECT_EQ(gref->ptr->rule, core::fill_rule::even_odd);
                    ASSERT_EQ(gref->ptr->children.size(), 1U);
                    EXPECT_EQ(gref->ptr->children[0].ptr->kind, core::geometry_kind::ellipse);
                    EXPECT_DOUBLE_EQ(gref->ptr->children[0].ptr->radius_x, 40.0);
                }
            }
            EXPECT_TRUE(found_clip);
            const auto cpp = xamlc::emit_cpp(*res.doc, "ClipPage.xaml.hpp");
            ASSERT_TRUE(cpp.ok()) << cpp.error;
            EXPECT_NE(cpp.cpp.find("geometry_kind::group"), std::string::npos);
        }

        // 2. Path with PathGeometry -> PathGeometry.Figures -> PathFigure -> LineSegment
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <Path Stroke="Black">
    <Path.Data>
      <PathGeometry>
        <PathGeometry.Figures>
          <PathFigure StartPoint="0,0">
            <LineSegment Point="50,50" />
          </PathFigure>
        </PathGeometry.Figures>
      </PathGeometry>
    </Path.Data>
  </Path>
</ContentPage>)",
                                                      "natui::tests", "PathFigPage");
            ASSERT_TRUE(res.ok()) << res.error;
            ASSERT_EQ(res.doc->root.children.size(), 1U);
            const auto& path = res.doc->root.children[0];
            EXPECT_EQ(path.kind, core::control_kind::path_shape);
            bool found_data = false;
            for (const auto& pa : path.props)
            {
                if (pa.id == core::prop_id::path_data)
                {
                    found_data = true;
                    const auto* pv = std::get_if<core::prop_value>(&pa.value);
                    ASSERT_NE(pv, nullptr);
                    const auto* s = std::get_if<std::string>(pv);
                    ASSERT_NE(s, nullptr);
                    EXPECT_NE(s->find("M"), std::string::npos);
                    EXPECT_NE(s->find("L"), std::string::npos);
                }
            }
            EXPECT_TRUE(found_data);
            const auto cpp = xamlc::emit_cpp(*res.doc, "PathFigPage.xaml.hpp");
            ASSERT_TRUE(cpp.ok()) << cpp.error;
            EXPECT_NE(cpp.cpp.find("prop_id::path_data"), std::string::npos);
        }

        // 3. Inline ContentView.ControlTemplate splices content into ContentPresenter
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <ContentView>
    <ContentView.ControlTemplate>
      <ControlTemplate>
        <VerticalStackLayout Spacing="4">
          <Label Text="Header" />
          <ContentPresenter />
        </VerticalStackLayout>
      </ControlTemplate>
    </ContentView.ControlTemplate>
    <Button Text="Inner" />
  </ContentView>
</ContentPage>)",
                                                      "natui::tests", "CtrlTplPage");
            ASSERT_TRUE(res.ok()) << res.error;
            ASSERT_EQ(res.doc->root.children.size(), 1U);
            const auto& cv = res.doc->root.children[0];
            ASSERT_EQ(cv.children.size(), 1U);
            const auto& vsl = cv.children[0];
            EXPECT_EQ(vsl.kind, core::control_kind::vertical_stack_layout);
            ASSERT_EQ(vsl.children.size(), 2U);
            EXPECT_EQ(vsl.children[0].kind, core::control_kind::label);
            EXPECT_EQ(vsl.children[1].kind, core::control_kind::button);
        }

        // 4. TableView flattens TableRoot -> TableSection -> TextCell
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <TableView>
    <TableRoot>
      <TableSection Title="S">
        <TextCell Text="A" Detail="B" />
      </TableSection>
    </TableRoot>
  </TableView>
</ContentPage>)",
                                                      "natui::tests", "TablePage");
            ASSERT_TRUE(res.ok()) << res.error;
            ASSERT_EQ(res.doc->root.children.size(), 1U);
            const auto& tv = res.doc->root.children[0];
            EXPECT_EQ(tv.kind, core::control_kind::table_view);
            ASSERT_EQ(tv.children.size(), 1U);
            const auto& sec = tv.children[0];
            EXPECT_EQ(sec.kind, core::control_kind::table_section);
            ASSERT_EQ(sec.children.size(), 1U);
            EXPECT_EQ(sec.children[0].kind, core::control_kind::text_cell);
        }
    }

    TEST(XamlcWave4Tests, ParsesCollectionViewGridItemsLayoutTemplatesEmptyViewAndCarouselView)
    {
        // 1. CollectionView with GridItemsLayout, ItemsSource, SelectedItems, ItemTemplate, EmptyView
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage SafeAreaEdges="Container">
  <CollectionView SelectionMode="Multiple" HorizontalScrollBarVisibility="Never">
    <CollectionView.ItemsLayout>
      <GridItemsLayout Orientation="Vertical" Span="2" />
    </CollectionView.ItemsLayout>
    <CollectionView.ItemsSource>
      <x:Array Type="{x:Type x:String}">
        <x:String>One</x:String>
        <x:String>Two</x:String>
      </x:Array>
    </CollectionView.ItemsSource>
    <CollectionView.SelectedItems>
      <x:String>Two</x:String>
    </CollectionView.SelectedItems>
    <CollectionView.ItemTemplate>
      <DataTemplate>
        <Label Text="{Binding .}" FontSize="Large" />
      </DataTemplate>
    </CollectionView.ItemTemplate>
    <CollectionView.EmptyView>
      <StackLayout>
        <Label Text="None" />
      </StackLayout>
    </CollectionView.EmptyView>
  </CollectionView>
</ContentPage>)",
                                                      "natui::tests", "ColViewPage");
            ASSERT_TRUE(res.ok()) << res.error;
            const auto cpp = xamlc::emit_cpp(*res.doc, "ColViewPage.xaml.hpp");
            ASSERT_TRUE(cpp.ok()) << cpp.error;
            EXPECT_NE(cpp.cpp.find("items_layout_kind::vertical_grid"), std::string::npos);
            EXPECT_NE(cpp.cpp.find("item_template"), std::string::npos);
            EXPECT_NE(cpp.cpp.find("empty_view_factory"), std::string::npos);
            EXPECT_NE(cpp.cpp.find("rebuild_collection_items"), std::string::npos);
        }

        // 2. CarouselView with Position and bare {Binding}
        {
            const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <CarouselView Position="1">
    <CarouselView.ItemsSource>
      <x:Array Type="{x:Type x:String}">
        <x:String>S0</x:String>
        <x:String>S1</x:String>
      </x:Array>
    </CarouselView.ItemsSource>
    <CarouselView.ItemTemplate>
      <DataTemplate>
        <Label Text="{Binding}" />
      </DataTemplate>
    </CarouselView.ItemTemplate>
  </CarouselView>
</ContentPage>)",
                                                      "natui::tests", "CarouselTestPage");
            ASSERT_TRUE(res.ok()) << res.error;
            const auto cpp = xamlc::emit_cpp(*res.doc, "CarouselTestPage.xaml.hpp");
            ASSERT_TRUE(cpp.ok()) << cpp.error;
            EXPECT_NE(cpp.cpp.find("control_kind::carousel_view"), std::string::npos);
            EXPECT_NE(cpp.cpp.find("item.field_or_text(\"\")"), std::string::npos);
            EXPECT_NE(cpp.cpp.find("rebuild_collection_items"), std::string::npos);
        }
    }

    TEST(XamlcTests, CompilesResourcesDynamicResourceAppThemeGradientsAndFormattedSpans)
    {
        const auto res = xamlc::parse_xaml_string(R"(
<ContentPage BackgroundColor="{AppThemeBinding Light=#FFFFFF, Dark=#111111}">
  <ContentPage.Resources>
    <ResourceDictionary>
      <Color x:Key="Brand">#512BD4</Color>
      <Style TargetType="Label">
        <Setter Property="TextColor" Value="{DynamicResource Brand}" />
      </Style>
    </ResourceDictionary>
  </ContentPage.Resources>
  <Grid RowDefinitions="Auto,*" ColumnDefinitions="*,2*">
    <Border Grid.Row="0" Grid.ColumnSpan="2" CornerRadius="8">
      <Border.Background>
        <LinearGradientBrush StartPoint="0,0" EndPoint="1,1">
          <GradientStop Color="#512BD4" Offset="0" />
          <GradientStop Color="#2563EB" Offset="1" />
        </LinearGradientBrush>
      </Border.Background>
      <Label>
        <Label.FormattedText>
          <FormattedString>
            <Span Text="Hello " FontAttributes="Bold" />
            <Span Text="Natui" TextDecorations="Underline" />
          </FormattedString>
        </Label.FormattedText>
      </Label>
    </Border>
  </Grid>
</ContentPage>)",
                                                  "natui::tests", "RichSyntaxPage");
        ASSERT_TRUE(res.ok()) << res.error;
        const auto cpp = xamlc::emit_cpp(*res.doc, "RichSyntaxPage.xaml.hpp");
        ASSERT_TRUE(cpp.ok()) << cpp.error;
        EXPECT_NE(cpp.cpp.find("add_dynamic_resource_setter"), std::string::npos);
        EXPECT_NE(cpp.cpp.find("linear_gradient_paint"), std::string::npos);
        EXPECT_NE(cpp.cpp.find("formatted_text_spans"), std::string::npos);
        EXPECT_NE(cpp.cpp.find("grid_length::star"), std::string::npos);
    }

    TEST(XamlcTests, PreservesCornerRadiusOrderTopLeftTopRightBottomLeftBottomRight)
    {
        const auto res = xamlc::parse_xaml_string(R"(
<ContentPage>
  <Border CornerRadius="20,0,0,12">
    <Border.StrokeShape>
      <RoundRectangle CornerRadius="20,0,0,12" />
    </Border.StrokeShape>
  </Border>
</ContentPage>)",
                                                  "natui::tests", "CornerRadiusOrderPage");
        ASSERT_TRUE(res.ok()) << res.error;
        const auto cpp = xamlc::emit_cpp(*res.doc, "CornerRadiusOrderPage.xaml.hpp");
        ASSERT_TRUE(cpp.ok()) << cpp.error;
        EXPECT_NE(cpp.cpp.find("natui::gfx::corner_radius{20.0, 0.0, 0.0, 12.0}"), std::string::npos);
        EXPECT_EQ(cpp.cpp.find("natui::gfx::corner_radius{20.0, 0.0, 12.0, 0.0}"), std::string::npos);
    }
} // namespace natui::tests
