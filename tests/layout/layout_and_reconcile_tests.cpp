#include <gtest/gtest.h>

#include "natui/layout/layout_engine.hpp"
#include "natui/ui/blueprint.hpp"

namespace
{
    class counter_vm final : public natui::core::observable_object
    {
    public:
        [[nodiscard]] int count() const noexcept
        {
            return count_;
        }
        void increment()
        {
            ++count_;
            notify_property_changed("Count");
        }

    private:
        int count_ = 0;
    };
} // namespace

TEST(layout_and_reconcile_tests, vstack_and_grid_measure_and_arrange)
{
    using namespace natui;
    ui::ui_context ctx;

    auto root = ui::grid()
                    .row_defs({core::grid_length::auto_len(), core::grid_length::star(1.0)})
                    .col_defs({core::grid_length::absolute(100.0), core::grid_length::star(2.0)})
                    .children({
                        ui::label("Title").grid_row(0).grid_column(0),
                        ui::button("Action").grid_row(1).grid_column(1),
                    })
                    .materialize(&ctx);

    layout::layout_subtree(*root, {0.0, 0.0, 400.0, 300.0});
    EXPECT_DOUBLE_EQ(root->frame().width, 400.0);
    EXPECT_DOUBLE_EQ(root->frame().height, 300.0);
    EXPECT_DOUBLE_EQ(root->child_at(1)->frame().x, 100.0);
    EXPECT_DOUBLE_EQ(root->child_at(1)->frame().width, 300.0);
}

TEST(layout_and_reconcile_tests, reconciler_updates_dirty_props_preserving_node)
{
    using namespace natui;
    ui::ui_context ctx;

    auto bp1 = ui::vstack(8.0).children({
        ui::label("Count: 0").with_key("lbl"),
        ui::button("Inc").with_key("btn"),
    });
    auto root = bp1.materialize(&ctx);
    const ui::node* orig_btn = root->child_at(1);

    auto bp2 = ui::vstack(8.0).children({
        ui::label("Count: 1").with_key("lbl"),
        ui::button("Inc").with_key("btn"),
    });
    root = ui::reconcile(std::move(root), bp2, &ctx);
    EXPECT_EQ(root->child_at(1), orig_btn);
    EXPECT_EQ(root->child_at(0)->text(), "Count: 1");
}

TEST(layout_and_reconcile_tests, app_resources_implicit_style_and_bindings_work)
{
    using namespace natui;
    ui::ui_context ctx;
    auto st = std::make_shared<core::style>("Button");
    st->add_setter(core::prop_id::text_color, gfx::colors::white);
    ctx.app_resources->add_style(st);

    auto page = ui::content_page("Main").child(ui::button("Tap")).materialize(&ctx);
    auto* btn = page->child_at(0);
    EXPECT_EQ(btn->get<gfx::color>(core::prop_id::text_color), gfx::colors::white);

    auto vm = std::make_shared<counter_vm>();
    auto b = std::make_shared<core::binding_entry>();
    b->target_prop = core::prop_id::text;
    b->source_property_name = "Count";
    b->string_format = "Hits: {0}";
    b->source_vm = vm;
    b->read_from_source = [w = std::weak_ptr<counter_vm>(vm)]() -> core::prop_value {
        if (auto locked = w.lock()) return static_cast<std::int32_t>(locked->count());
        return {};
    };
    btn->add_binding(b);
    // Manual value "Tap" has higher specificity than Binding until cleared!
    EXPECT_EQ(btn->text(), "Tap");
    btn->clear_prop(core::prop_id::text, core::setter_specificity::manual());
    EXPECT_EQ(btn->text(), "Hits: 0");
    vm->increment();
    EXPECT_EQ(btn->text(), "Hits: 1");
}

TEST(layout_and_reconcile_tests, absolute_flex_stack_frame_border_and_scroll_layout)
{
    using namespace natui;
    ui::ui_context ctx;

    // 1. AbsoluteLayout with proportional PositionProportional & fixed bounds
    auto abs = ui::node::create(core::control_kind::absolute_layout, &ctx);
    {
        auto ch = ui::node::create(core::control_kind::box_view, &ctx);
        ch->set_prop(core::prop_id::absolute_bounds, gfx::rect{0.5, 0.5, 40.0, 20.0});
        ch->set_prop(core::prop_id::absolute_flags, core::absolute_layout_flags::position_proportional());
        abs->add_child(std::move(ch));
    }
    layout::layout_subtree(*abs, {0.0, 0.0, 200.0, 100.0});
    EXPECT_DOUBLE_EQ(abs->child_at(0)->frame().x, 80.0);
    EXPECT_DOUBLE_EQ(abs->child_at(0)->frame().y, 40.0);
    EXPECT_DOUBLE_EQ(abs->child_at(0)->frame().width, 40.0);
    EXPECT_DOUBLE_EQ(abs->child_at(0)->frame().height, 20.0);

    // 2. FlexLayout column with Basis, Grow, Order
    auto flex = ui::node::create(core::control_kind::flex_layout, &ctx);
    flex->set_prop(core::prop_id::flex_direction_prop, core::flex_direction::column);
    {
        auto c0 = ui::node::create(core::control_kind::box_view, &ctx);
        c0->set_prop(core::prop_id::flex_basis_prop, core::flex_basis::absolute(50.0));
        flex->add_child(std::move(c0));

        auto c1 = ui::node::create(core::control_kind::box_view, &ctx);
        c1->set_prop(core::prop_id::flex_grow, 1.0);
        flex->add_child(std::move(c1));

        auto c2 = ui::node::create(core::control_kind::box_view, &ctx);
        c2->set_prop(core::prop_id::flex_basis_prop, core::flex_basis::absolute(30.0));
        c2->set_prop(core::prop_id::flex_order, static_cast<std::int32_t>(-1));
        flex->add_child(std::move(c2));
    }
    layout::layout_subtree(*flex, {0.0, 0.0, 300.0, 200.0});
    EXPECT_DOUBLE_EQ(flex->child_at(2)->frame().y, 0.0);
    EXPECT_DOUBLE_EQ(flex->child_at(2)->frame().height, 30.0);
    EXPECT_DOUBLE_EQ(flex->child_at(0)->frame().y, 30.0);
    EXPECT_DOUBLE_EQ(flex->child_at(0)->frame().height, 50.0);
    EXPECT_DOUBLE_EQ(flex->child_at(1)->frame().y, 80.0);
    EXPECT_DOUBLE_EQ(flex->child_at(1)->frame().height, 120.0);

    // 3. Border StrokeThickness inset + Frame default Padding(20) + BoxView explicit WidthRequest centering
    auto border = ui::node::create(core::control_kind::border, &ctx);
    border->set_prop(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::red}});
    border->set_prop(core::prop_id::stroke_thickness, 5.0);
    {
        auto frm = ui::node::create(core::control_kind::frame, &ctx);
        auto bv = ui::node::create(core::control_kind::box_view, &ctx);
        bv->set_prop(core::prop_id::width_request, 40.0);
        bv->set_prop(core::prop_id::height_request, 40.0);
        frm->add_child(std::move(bv));
        border->add_child(std::move(frm));
    }
    layout::layout_subtree(*border, {0.0, 0.0, 200.0, 150.0});
    const auto* frm_p = border->child_at(0);
    const auto* bv_p = frm_p->child_at(0);
    EXPECT_DOUBLE_EQ(frm_p->frame().x, 5.0);
    EXPECT_DOUBLE_EQ(frm_p->frame().width, 190.0);
    // Frame default padding = 20 -> inner slot x=25, width=150; BoxView WidthRequest=40 centers at 25 + 55 = 80
    EXPECT_DOUBLE_EQ(bv_p->frame().x, 80.0);
    EXPECT_DOUBLE_EQ(bv_p->frame().width, 40.0);

    // Frame with BorderColor adds 1pt border inset on all four sides (total 21pt)
    auto frm_bordered = ui::node::create(core::control_kind::frame, &ctx);
    frm_bordered->set_prop(core::prop_id::border_color, gfx::colors::purple);
    {
        auto bv2 = ui::node::create(core::control_kind::box_view, &ctx);
        frm_bordered->add_child(std::move(bv2));
    }
    layout::layout_subtree(*frm_bordered, {0.0, 0.0, 200.0, 100.0});
    EXPECT_DOUBLE_EQ(frm_bordered->child_at(0)->frame().x, 21.0);
    EXPECT_DOUBLE_EQ(frm_bordered->child_at(0)->frame().y, 21.0);
    EXPECT_DOUBLE_EQ(frm_bordered->child_at(0)->frame().width, 158.0);
    EXPECT_DOUBLE_EQ(frm_bordered->child_at(0)->frame().height, 58.0);

    // 4. Border HorizontalOptions=Start wrapping an empty-def Grid should shrink-wrap to child width
    auto vstack = ui::node::create(core::control_kind::vertical_stack_layout, &ctx);
    auto b_start = ui::node::create(core::control_kind::border, &ctx);
    b_start->set_prop(core::prop_id::horizontal_options, core::layout_options::start());
    b_start->set_prop(core::prop_id::stroke, gfx::paint{gfx::solid_paint{gfx::colors::red}});
    b_start->set_prop(core::prop_id::stroke_thickness, 5.0);
    auto inner_grid = ui::node::create(core::control_kind::grid, &ctx);
    auto lbl = ui::node::create(core::control_kind::label, &ctx);
    lbl->set_prop(core::prop_id::text, std::string("Hi"));
    inner_grid->add_child(std::move(lbl));
    b_start->add_child(std::move(inner_grid));
    vstack->add_child(std::move(b_start));
    layout::layout_subtree(*vstack, {0.0, 0.0, 500.0, 300.0});
    EXPECT_LT(vstack->child_at(0)->frame().width, 100.0);
    EXPECT_DOUBLE_EQ(vstack->child_at(0)->frame().x, 0.0);

    // 5. Wave 2 containers (RefreshView / SwipeView) and value controls headless fallback
    auto sv = ui::node::create(core::control_kind::swipe_view, &ctx);
    auto rv = ui::node::create(core::control_kind::refresh_view, &ctx);
    auto sld = ui::node::create(core::control_kind::slider, &ctx);
    rv->add_child(std::move(sld));
    sv->add_child(std::move(rv));
    layout::layout_subtree(*sv, {0.0, 0.0, 320.0, 100.0});
    EXPECT_DOUBLE_EQ(sv->child_at(0)->frame().width, 320.0);
    EXPECT_DOUBLE_EQ(sv->child_at(0)->child_at(0)->frame().width, 320.0);
    EXPECT_GT(sv->child_at(0)->child_at(0)->frame().height, 0.0);

    // 6. Heterogeneous star Grid inside VerticalStackLayout preserves child heights [22, 30, 40],
    //    and with explicit HeightRequest=150 expands uniformly to [50, 50, 50].
    auto stack_grid = ui::node::create(core::control_kind::vertical_stack_layout, &ctx);
    auto star_grid = ui::node::create(core::control_kind::grid, &ctx);
    star_grid->set_prop(core::prop_id::row_definitions,
                        core::grid_length_list{core::grid_length::star(1.0), core::grid_length::star(1.0),
                                               core::grid_length::star(1.0)});
    const double row_heights[] = {22.0, 30.0, 40.0};
    for (int i = 0; i < 3; ++i)
    {
        auto bx = ui::node::create(core::control_kind::box_view, &ctx);
        bx->set_prop(core::prop_id::grid_row, i);
        bx->set_prop(core::prop_id::height_request, row_heights[i]);
        star_grid->add_child(std::move(bx));
    }
    stack_grid->add_child(std::move(star_grid));
    layout::layout_subtree(*stack_grid, {0.0, 0.0, 300.0, 400.0});
    const auto* g = stack_grid->child_at(0);
    EXPECT_DOUBLE_EQ(g->frame().height, 92.0);
    EXPECT_DOUBLE_EQ(g->child_at(0)->frame().y, 0.0);
    EXPECT_DOUBLE_EQ(g->child_at(0)->frame().height, 22.0);
    EXPECT_DOUBLE_EQ(g->child_at(1)->frame().y, 22.0);
    EXPECT_DOUBLE_EQ(g->child_at(1)->frame().height, 30.0);
    EXPECT_DOUBLE_EQ(g->child_at(2)->frame().y, 52.0);
    EXPECT_DOUBLE_EQ(g->child_at(2)->frame().height, 40.0);

    stack_grid->child_at(0)->set_prop(core::prop_id::height_request, 150.0);
    layout::layout_subtree(*stack_grid, {0.0, 0.0, 300.0, 400.0});
    EXPECT_DOUBLE_EQ(g->frame().height, 150.0);
    // Rows are now 50pt each; each child (with explicit HeightRequest 22, 30, 40) centers in its 50pt row.
    EXPECT_DOUBLE_EQ(g->child_at(0)->frame().y, 14.0);
    EXPECT_DOUBLE_EQ(g->child_at(1)->frame().y, 60.0);
    EXPECT_DOUBLE_EQ(g->child_at(2)->frame().y, 105.0);
}

TEST(layout_and_reconcile_tests, wave3_shapes_and_table_view_layout)
{
    using namespace natui;
    ui::ui_context ctx;

    // 1. Line, Polyline (with stroke_thickness), and Ellipse (explicit size)
    auto line = ui::node::create(core::control_kind::line, &ctx);
    line->set_prop(core::prop_id::x1, 0.0);
    line->set_prop(core::prop_id::y1, 0.0);
    line->set_prop(core::prop_id::x2, 40.0);
    line->set_prop(core::prop_id::y2, 20.0);
    line->set_prop(core::prop_id::stroke_thickness, 4.0);
    layout::layout_subtree(*line, {0.0, 0.0, 200.0, 200.0});
    EXPECT_GE(line->desired_size().width, 40.0);
    EXPECT_GE(line->desired_size().height, 20.0);

    auto poly = ui::node::create(core::control_kind::polyline, &ctx);
    poly->set_prop(core::prop_id::points, core::point_list{{0.0, 0.0}, {100.0, 50.0}, {20.0, 80.0}});
    poly->set_prop(core::prop_id::stroke_thickness, 10.0);
    layout::layout_subtree(*poly, {0.0, 0.0, 300.0, 300.0});
    EXPECT_DOUBLE_EQ(poly->desired_size().width, 110.0);
    EXPECT_DOUBLE_EQ(poly->desired_size().height, 90.0);

    auto ell_host = ui::node::create(core::control_kind::grid, &ctx);
    auto ell = ui::node::create(core::control_kind::ellipse, &ctx);
    ell->set_prop(core::prop_id::width_request, 64.0);
    ell->set_prop(core::prop_id::height_request, 32.0);
    ell->set_prop(core::prop_id::horizontal_options, core::layout_options::start());
    ell->set_prop(core::prop_id::vertical_options, core::layout_options::start());
    const auto& ell_node = ell_host->add_child(std::move(ell));
    layout::layout_subtree(*ell_host, {0.0, 0.0, 200.0, 200.0});
    EXPECT_DOUBLE_EQ(ell_node.frame().width, 64.0);
    EXPECT_DOUBLE_EQ(ell_node.frame().height, 32.0);

    // 2. TableView -> two TableSections (40pt titled header inset, 18pt inter-section gap, ViewCell wraps content)
    auto tv = ui::node::create(core::control_kind::table_view, &ctx);
    auto sec1 = ui::node::create(core::control_kind::table_section, &ctx);
    sec1->set_prop(core::prop_id::title, std::string("One"));
    auto vc1 = ui::node::create(core::control_kind::view_cell, &ctx);
    auto child_box = ui::node::create(core::control_kind::box_view, &ctx);
    child_box->set_prop(core::prop_id::height_request, 24.0);
    vc1->add_child(std::move(child_box));
    sec1->add_child(std::move(vc1));

    auto sec2 = ui::node::create(core::control_kind::table_section, &ctx);
    sec2->set_prop(core::prop_id::title, std::string("Two"));
    auto vc2 = ui::node::create(core::control_kind::view_cell, &ctx);
    auto child_box2 = ui::node::create(core::control_kind::box_view, &ctx);
    child_box2->set_prop(core::prop_id::height_request, 20.0);
    vc2->add_child(std::move(child_box2));
    sec2->add_child(std::move(vc2));

    const auto& s1 = tv->add_child(std::move(sec1));
    const auto& s2 = tv->add_child(std::move(sec2));
    layout::layout_subtree(*tv, {0.0, 0.0, 320.0, 400.0});

    EXPECT_DOUBLE_EQ(s1.frame().y, 0.0);
    EXPECT_DOUBLE_EQ(s1.child_at(0)->frame().y, 40.0);
    EXPECT_DOUBLE_EQ(s1.child_at(0)->frame().height, 24.0);
    EXPECT_DOUBLE_EQ(s1.frame().height, 64.0);
    EXPECT_DOUBLE_EQ(s2.frame().y, 64.0 + 18.0);
    EXPECT_DOUBLE_EQ(s2.child_at(0)->frame().y, 64.0 + 18.0 + 40.0);
}

TEST(layout_and_reconcile_tests, wave4_collection_view_and_carousel_view_layout)
{
    using namespace natui;
    ui::ui_context ctx;

    // 1. CollectionView with Header, Footer, VerticalGrid(2), SelectionMode=Multiple & SelectedItems
    auto cv = ui::node::create(core::control_kind::collection_view, &ctx);
    cv->set_prop(core::prop_id::header_text, std::string("Header"));
    cv->set_prop(core::prop_id::footer_text, std::string("Footer"));
    cv->set_prop(core::prop_id::items_layout,
                 core::items_layout_spec{.kind = core::items_layout_kind::vertical_grid, .span = 2});
    cv->set_prop(core::prop_id::selection_mode_prop, core::selection_mode::multiple);
    cv->set_prop(core::prop_id::items_source, core::string_list{"A", "B", "C", "D"});
    cv->set_prop(core::prop_id::selected_items, core::string_list{"B", "NotInSource"});
    cv->rebuild_collection_items();

    // Header + 4 items + Footer = 6 children
    ASSERT_EQ(cv->child_count(), 6U);
    EXPECT_EQ(cv->child_at(0)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::header);
    EXPECT_FALSE(cv->child_at(1)->get<bool>(core::prop_id::is_selected));
    EXPECT_TRUE(cv->child_at(2)->get<bool>(core::prop_id::is_selected));
    EXPECT_FALSE(cv->child_at(3)->get<bool>(core::prop_id::is_selected));
    EXPECT_FALSE(cv->child_at(4)->get<bool>(core::prop_id::is_selected));
    EXPECT_EQ(cv->child_at(5)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::footer);

    layout::layout_subtree(*cv, {0.0, 0.0, 200.0, 400.0});
    EXPECT_DOUBLE_EQ(cv->child_at(1)->frame().x, 0.0);
    EXPECT_DOUBLE_EQ(cv->child_at(1)->frame().width, 100.0);
    EXPECT_DOUBLE_EQ(cv->child_at(2)->frame().x, 100.0);
    EXPECT_DOUBLE_EQ(cv->child_at(2)->frame().width, 100.0);
    EXPECT_DOUBLE_EQ(cv->child_at(3)->frame().x, 0.0);
    EXPECT_GT(cv->child_at(3)->frame().y, cv->child_at(1)->frame().y);
    EXPECT_GT(cv->child_at(5)->frame().y, cv->child_at(3)->frame().y);

    // 2. Grouped CollectionView without group_header_template renders members only; with templates renders headers/footers
    auto grouped = ui::node::create(core::control_kind::collection_view, &ctx);
    grouped->set_prop(core::prop_id::is_grouped, true);
    auto& gst = grouped->ensure_collection();
    gst.has_structured_items = true;
    gst.items = {ui::collection_item_data{
        .text = "Team",
        .fields = {{"Name", "Team"}},
        .children = {ui::collection_item_data{.text = "M1", .fields = {{"Name", "M1"}}, .children = {}},
                     ui::collection_item_data{.text = "M2", .fields = {{"Name", "M2"}}, .children = {}}}}};
    grouped->rebuild_collection_items();
    ASSERT_EQ(grouped->child_count(), 2U);
    EXPECT_EQ(grouped->child_at(0)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::item);

    gst.group_header_template = [](ui::ui_context* c, const ui::collection_item_data& g) {
        auto lbl = ui::node::create(core::control_kind::label, c);
        lbl->set_prop(core::prop_id::text, g.field_or_text("Name"));
        return lbl;
    };
    gst.group_footer_template = [](ui::ui_context* c, const ui::collection_item_data& g) {
        auto lbl = ui::node::create(core::control_kind::label, c);
        lbl->set_prop(core::prop_id::text, g.format_field("Count", "Count: {0}"));
        return lbl;
    };
    grouped->rebuild_collection_items();
    ASSERT_EQ(grouped->child_count(), 4U);
    EXPECT_EQ(grouped->child_at(0)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::group_header);
    EXPECT_EQ(grouped->child_at(3)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::group_footer);
    EXPECT_EQ(grouped->child_at(3)->text(), "Count: 2");

    // 3. EmptyView string centers empty label and uses 17pt font size
    auto empty_cv = ui::node::create(core::control_kind::collection_view, &ctx);
    empty_cv->set_prop(core::prop_id::empty_view_text, std::string("Nothing"));
    empty_cv->rebuild_collection_items();
    ASSERT_EQ(empty_cv->child_count(), 1U);
    EXPECT_EQ(empty_cv->child_at(0)->get<core::collection_child_role>(core::prop_id::child_role),
              core::collection_child_role::empty_view);
    EXPECT_DOUBLE_EQ(empty_cv->child_at(0)->get<double>(core::prop_id::font_size), 17.0);
    layout::layout_subtree(*empty_cv, {0.0, 0.0, 200.0, 100.0});
    EXPECT_DOUBLE_EQ(empty_cv->child_at(0)->frame().x, 0.0);
    EXPECT_DOUBLE_EQ(empty_cv->child_at(0)->frame().y, 0.0);
    EXPECT_DOUBLE_EQ(empty_cv->child_at(0)->frame().width, 200.0);
    EXPECT_DOUBLE_EQ(empty_cv->child_at(0)->frame().height, 100.0);
    EXPECT_EQ(empty_cv->child_at(0)->get<core::text_alignment>(core::prop_id::horizontal_text_alignment),
              core::text_alignment::center);
    EXPECT_EQ(empty_cv->child_at(0)->get<core::text_alignment>(core::prop_id::vertical_text_alignment),
              core::text_alignment::center);

    // 4. CarouselView Position=1 places slide 0 at -300, slide 1 at 0, slide 2 at +300
    auto car = ui::node::create(core::control_kind::carousel_view, &ctx);
    car->set_prop(core::prop_id::items_source, core::string_list{"S0", "S1", "S2"});
    car->set_prop(core::prop_id::position, std::int32_t{1});
    car->rebuild_collection_items();
    ASSERT_EQ(car->child_count(), 3U);
    layout::layout_subtree(*car, {0.0, 0.0, 300.0, 150.0});
    EXPECT_DOUBLE_EQ(car->child_at(0)->frame().x, -300.0);
    EXPECT_DOUBLE_EQ(car->child_at(1)->frame().x, 0.0);
    EXPECT_DOUBLE_EQ(car->child_at(2)->frame().x, 300.0);
}

TEST(layout_and_reconcile_tests, grid_spans_weighted_stars_auto_and_spacing)
{
    using namespace natui;
    ui::ui_context ctx;

    auto bp = ui::grid()
                  .padding(gfx::thickness{10.0})
                  .row_spacing(10.0)
                  .col_spacing(20.0)
                  .row_defs({core::grid_length::absolute(40.0), core::grid_length::star(1.0)})
                  .col_defs({core::grid_length::star(1.0), core::grid_length::star(2.0)})
                  .children({
                      ui::label("A").grid_row(0).grid_column(0).automation_id("a"),
                      ui::label("B").grid_row(0).grid_column(1).automation_id("b"),
                      ui::label("Span").grid_row(1).grid_column(0).set(core::prop_id::grid_column_span, 2).automation_id("sp"),
                  });
    auto root = bp.materialize(&ctx);
    layout::layout_subtree(*root, {0.0, 0.0, 340.0, 200.0});
    // Content width = 340 - 20 (padding) = 320; minus 20 col spacing = 300 -> 1* = 100, 2* = 200.
    const auto* const a = root->find_by_automation_id("a");
    const auto* const b = root->find_by_automation_id("b");
    const auto* const sp = root->find_by_automation_id("sp");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_NE(sp, nullptr);
    EXPECT_DOUBLE_EQ(a->frame().x, 10.0);
    EXPECT_DOUBLE_EQ(a->frame().width, 100.0);
    EXPECT_DOUBLE_EQ(b->frame().x, 130.0);
    EXPECT_DOUBLE_EQ(b->frame().width, 200.0);
    EXPECT_DOUBLE_EQ(sp->frame().y, 60.0);
    EXPECT_DOUBLE_EQ(sp->frame().width, 320.0);
    EXPECT_DOUBLE_EQ(sp->frame().height, 130.0);
}

TEST(layout_and_reconcile_tests, stack_flex_alignment_min_max_constraints_and_invisible_collapse)
{
    using namespace natui;
    ui::ui_context ctx;

    auto bp = ui::vstack(10.0).children({
        ui::label("Centered")
            .horizontal(core::layout_options::center())
            .width(80.0)
            .height(20.0)
            .automation_id("cen"),
        ui::label("Hidden")
            .set(core::prop_id::is_visible, false)
            .width(100.0)
            .height(50.0)
            .automation_id("hid"),
        ui::label("Clamped")
            .set(core::prop_id::minimum_width_request, 60.0)
            .set(core::prop_id::maximum_width_request, 90.0)
            .width(200.0)
            .height(20.0)
            .automation_id("clp"),
    });
    auto root = bp.materialize(&ctx);
    layout::layout_subtree(*root, {0.0, 0.0, 300.0, 300.0});
    EXPECT_DOUBLE_EQ(root->find_by_automation_id("cen")->frame().x, 110.0);
    EXPECT_DOUBLE_EQ(root->find_by_automation_id("hid")->frame().height, 0.0);
    EXPECT_DOUBLE_EQ(root->find_by_automation_id("clp")->frame().width, 90.0);

    auto flex = ui::node::create(core::control_kind::flex_layout, &ctx);
    flex->set_prop(core::prop_id::flex_direction_prop, core::flex_direction::row);
    auto f1 = ui::node::create(core::control_kind::box_view, &ctx);
    f1->set_prop(core::prop_id::flex_grow, 1.0);
    f1->set_prop(core::prop_id::flex_order, std::int32_t{2});
    auto f2 = ui::node::create(core::control_kind::box_view, &ctx);
    f2->set_prop(core::prop_id::flex_grow, 3.0);
    f2->set_prop(core::prop_id::flex_order, std::int32_t{1});
    const auto& n1 = flex->add_child(std::move(f1));
    const auto& n2 = flex->add_child(std::move(f2));
    layout::layout_subtree(*flex, {0.0, 0.0, 400.0, 60.0});
    EXPECT_LT(n2.frame().x, n1.frame().x);
    EXPECT_DOUBLE_EQ(n2.frame().width, 280.0);
    EXPECT_DOUBLE_EQ(n1.frame().width, 120.0);
}

TEST(layout_and_reconcile_tests, collection_view_empty_to_populated_grouping_and_selection)
{
    using namespace natui;
    ui::ui_context ctx;

    auto cv = ui::node::create(core::control_kind::collection_view, &ctx);
    cv->set_prop(core::prop_id::header_text, std::string("H"));
    cv->set_prop(core::prop_id::footer_text, std::string("F"));
    cv->set_prop(core::prop_id::empty_view_text, std::string("No Items"));
    cv->set_prop(core::prop_id::selection_mode_prop, core::selection_mode::single);
    cv->rebuild_collection_items();
    // Header + EmptyView + Footer OR EmptyView depending on policy -> verify EmptyView present when empty.
    bool saw_empty = false;
    for (const auto& ch : cv->children())
    {
        if (ch->get<core::collection_child_role>(core::prop_id::child_role) == core::collection_child_role::empty_view)
        {
            saw_empty = true;
        }
    }
    EXPECT_TRUE(saw_empty);

    cv->set_prop(core::prop_id::items_source, core::string_list{"First", "Second"});
    cv->set_prop(core::prop_id::selected_item, std::string("Second"));
    cv->rebuild_collection_items();
    ASSERT_EQ(cv->child_count(), 4U);
    EXPECT_FALSE(cv->child_at(1)->get<bool>(core::prop_id::is_selected));
    EXPECT_TRUE(cv->child_at(2)->get<bool>(core::prop_id::is_selected));
}
