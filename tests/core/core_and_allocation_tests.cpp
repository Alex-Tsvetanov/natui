#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "natui/core/binding.hpp"
#include "natui/core/command.hpp"
#include "natui/core/dispatcher.hpp"
#include "natui/core/format_string.hpp"
#include "natui/core/frame_clock.hpp"
#include "natui/core/handle_table.hpp"
#include "natui/core/observable_collection.hpp"
#include "natui/core/resource_dictionary.hpp"
#include "natui/core/schema.hpp"
#include "natui/core/signal.hpp"
#include "natui/core/sparse_property_store.hpp"
#include "natui/core/style.hpp"
#include "natui/core/task.hpp"
#include "natui/core/utf8.hpp"
#include "natui/ui/blueprint.hpp"
#include "natui/ui/node.hpp"

#if defined(__has_feature)
#    if __has_feature(memory_sanitizer)
#        define NATUI_HAS_MSAN_RUNTIME 1
#    else
#        define NATUI_HAS_MSAN_RUNTIME 0
#    endif
#else
#    define NATUI_HAS_MSAN_RUNTIME 0
#endif

#if !NATUI_HAS_MSAN_RUNTIME
namespace
{
    thread_local bool g_count_allocs = false;
    thread_local std::size_t g_alloc_count = 0;

    struct alloc_scope
    {
        alloc_scope() noexcept
        {
            g_alloc_count = 0;
            g_count_allocs = true;
        }
        ~alloc_scope() noexcept
        {
            g_count_allocs = false;
        }
        [[nodiscard]] std::size_t count() const noexcept
        {
            return g_alloc_count;
        }
    };
} // namespace

void* operator new(std::size_t sz)
{
    if (g_count_allocs)
    {
        ++g_alloc_count;
    }
    if (void* p = std::malloc(sz))
    {
        return p;
    }
    throw std::bad_alloc{};
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}
#endif

TEST(allocation_budget, unstyled_button_performs_at_most_one_heap_allocation)
{
    std::unique_ptr<natui::ui::node> btn;
#if !NATUI_HAS_MSAN_RUNTIME
    std::size_t proxy_overhead = 0;
#    if defined(_ITERATOR_DEBUG_LEVEL) && (_ITERATOR_DEBUG_LEVEL > 0)
    // MSVC Debug STL allocates one _Container_proxy per empty std::vector member (props_, children_).
    {
        const alloc_scope proxy_scope;
        const std::vector<int> v1;
        const std::vector<int> v2;
        (void)v1;
        (void)v2;
        proxy_overhead = proxy_scope.count();
    }
#    endif
    std::size_t allocs = 0;
    {
        const alloc_scope scope;
        btn = natui::ui::node::create(natui::core::control_kind::button);
        allocs = scope.count();
    }
    EXPECT_LE(allocs, 1U + proxy_overhead);
#else
    // MSan links libclang_rt.msan_cxx with non-weak operator new/delete; still assert structural zero-overhead budget.
    btn = natui::ui::node::create(natui::core::control_kind::button);
#endif
    EXPECT_EQ(btn->allocated_property_slots(), 0U);
    EXPECT_FALSE(btn->has_extras());
    EXPECT_LE(sizeof(natui::ui::node), 256U);
}

TEST(handle_table_tests, generation_invalidates_after_remove)
{
    natui::core::handle_table<int> tbl;
    int x = 10;
    const auto h1 = tbl.insert(&x);
    EXPECT_EQ(tbl.resolve(h1), &x);
    tbl.remove(h1);
    EXPECT_EQ(tbl.resolve(h1), nullptr);

    int y = 20;
    const auto h2 = tbl.insert(&y);
    EXPECT_EQ(h2.slot(), h1.slot());
    EXPECT_NE(h2.generation(), h1.generation());
    EXPECT_EQ(tbl.resolve(h1), nullptr);
    EXPECT_EQ(tbl.resolve(h2), &y);
}

TEST(signal_tests, destroying_peer_subscriber_mid_emit_does_not_uaf)
{
    natui::core::signal<> sig;
    struct peer
    {
        int x = 123;
        natui::core::scoped_connection conn;
    };
    auto b = std::make_unique<peer>();
    int b_calls = 0;
    auto a_conn = sig.connect_scoped([&b] { b.reset(); });
    b->conn = sig.connect_scoped([&b, &b_calls] {
        if (b && b->x == 123)
        {
            ++b_calls;
        }
    });

    (void)a_conn;
    sig.emit();
    EXPECT_EQ(b_calls, 0);
}

namespace
{
    natui::core::task<int> async_add(int a, int b)
    {
        co_return a + b;
    }

    natui::core::task<int> async_outer()
    {
        const int v = co_await async_add(20, 22);
        co_return v * 2;
    }

    natui::core::task<int> async_throw()
    {
        throw std::runtime_error("boom");
        co_return 0;
    }
} // namespace

TEST(task_tests, coroutine_await_and_exception_propagation)
{
    EXPECT_EQ(async_outer().sync_wait(), 84);
    EXPECT_THROW((void)async_throw().sync_wait(), std::runtime_error);
}

TEST(dispatcher_tests, manual_timer_self_destruct_in_tick_is_safe)
{
    auto t = std::make_unique<natui::core::manual_timer>();
    t->set_interval(std::chrono::milliseconds{10});
    t->set_repeating(false);
    int fired = 0;
    auto conn = t->tick.connect_scoped([&t, &fired] {
        ++fired;
        t.reset();
    });
    t->start();
    t->advance(std::chrono::milliseconds{20});
    EXPECT_EQ(fired, 1);
    EXPECT_EQ(t, nullptr);
}

TEST(observable_collection_tests, rejects_wraparound_and_move_underflow)
{
    natui::core::observable_collection<int> c;
    c.add(10);
    c.add(20);
    c.add(30);
    c.add(40);

    constexpr auto k_max = std::numeric_limits<std::size_t>::max();
    EXPECT_THROW(c.remove_at(k_max, 2), std::out_of_range);
    EXPECT_THROW(c.set(k_max, 99), std::out_of_range);

    c.move(0, 1, 3); // Previously underflowed to insert(begin() - 1)
    EXPECT_EQ(c[0], 40);
    EXPECT_EQ(c[1], 10);
    EXPECT_EQ(c[2], 20);
    EXPECT_EQ(c[3], 30);
}

TEST(property_store_tests, precedence_readonly_and_delayed_setters)
{
    using namespace natui::core;
    sparse_property_store store;

    EXPECT_FALSE(store.is_set(prop_id::text));
    EXPECT_THROW(store.set(prop_id::can_go_back, true), std::logic_error);
    EXPECT_TRUE(store.set_readonly(prop_id::can_go_back, true));
    EXPECT_TRUE(store.get_as<bool>(prop_id::can_go_back));

    EXPECT_LT(setter_specificity::default_value(), setter_specificity::from_handler());
    EXPECT_LT(setter_specificity::from_handler(), setter_specificity::style(1));
    EXPECT_LT(setter_specificity::style(1), setter_specificity::style(100));
    EXPECT_LT(setter_specificity::style(100), setter_specificity::dynamic_resource());
    EXPECT_LT(setter_specificity::dynamic_resource(), setter_specificity::binding());
    EXPECT_LT(setter_specificity::binding(), setter_specificity::manual());
    EXPECT_LT(setter_specificity::manual(), setter_specificity::trigger());
    EXPECT_LT(setter_specificity::trigger(), setter_specificity::visual_state());

    store.set(prop_id::text, std::string("style"), setter_specificity::style(1));
    store.set(prop_id::text, std::string("manual"), setter_specificity::manual());
    EXPECT_EQ(store.get_as<std::string>(prop_id::text), "manual");
    store.clear(prop_id::text, setter_specificity::manual());
    EXPECT_EQ(store.get_as<std::string>(prop_id::text), "style");

    // DelayedSetters: re-entrant set(B) inside callback must NOT be overwritten by outer set(A)
    auto cb = [](void* ctx, prop_id pid, const prop_value&, const prop_value& nv) {
        auto* s = static_cast<sparse_property_store*>(ctx);
        if (pid == prop_id::text && std::get<std::string>(nv) == "A")
        {
            s->set(prop_id::text, std::string("B"), setter_specificity::manual());
        }
    };
    store.set(prop_id::text, std::string("A"), setter_specificity::manual(), &store, cb);
    EXPECT_EQ(store.get_as<std::string>(prop_id::text), "B");
}

TEST(resource_dictionary_tests, multi_outer_teardown_and_cycle_prevention)
{
    auto child = std::make_shared<natui::core::resource_dictionary>();
    child->set("Accent", natui::gfx::colors::red);

    auto o1 = std::make_shared<natui::core::resource_dictionary>();
    auto o2 = std::make_shared<natui::core::resource_dictionary>();
    auto o3 = std::make_shared<natui::core::resource_dictionary>();
    EXPECT_TRUE(o1->add_merged_dictionary(child));
    EXPECT_TRUE(o2->add_merged_dictionary(child));
    EXPECT_TRUE(o3->add_merged_dictionary(child));
    EXPECT_FALSE(o1->add_merged_dictionary(child)); // duplicate rejected
    EXPECT_FALSE(child->add_merged_dictionary(o1)); // cycle rejected

    natui::core::prop_value out;
    EXPECT_TRUE(o2->try_get("Accent", out));
    // Destroy o1 and o3, and remove from o2, proving safe multi-outer merged_into_ teardown without iterator invalidation.
    o1.reset();
    o3.reset();
    o2->remove_merged_dictionary(*child);
    EXPECT_FALSE(o2->try_get("Accent", out));

    // Also verify ~resource_dictionary() on a raw outer + child while child is attached to multiple outers:
    {
        auto raw_o1 = std::make_shared<natui::core::resource_dictionary>();
        auto raw_o2 = std::make_shared<natui::core::resource_dictionary>();
        auto raw_o3 = std::make_shared<natui::core::resource_dictionary>();
        raw_o1->add_merged_dictionary(child);
        raw_o2->add_merged_dictionary(child);
        raw_o3->add_merged_dictionary(child);
        raw_o2.reset();
        EXPECT_TRUE(raw_o1->try_get("Accent", out));
        EXPECT_TRUE(raw_o3->try_get("Accent", out));
    }
}

TEST(format_and_utf8_tests, dotnet_format_and_strict_utf8)
{
    using natui::core::format_arg;
    const format_arg args[] = {12.345};
    EXPECT_EQ(natui::core::try_format_dotnet("{0:F2}", args), "12.35");
    EXPECT_EQ(natui::core::try_format_dotnet("{0:C}", args), "$12.35");
    EXPECT_EQ(natui::core::try_format_dotnet("{{ok:{0:000}}}", std::array<format_arg, 1>{std::int64_t{7}}),
              "{ok:007}");
    // Index overflow must fail cleanly, not wrap to 0
    EXPECT_EQ(natui::core::try_format_dotnet("{18446744073709551616}", args), std::nullopt);

    EXPECT_TRUE(natui::core::is_valid_utf8("hello \xF0\x9F\x9A\x80"));
    EXPECT_FALSE(natui::core::is_valid_utf8("\xFF"));
    EXPECT_FALSE(natui::core::is_valid_utf8("\xC0\xAF")); // overlong
    EXPECT_FALSE(natui::core::is_valid_utf8("\xED\xA0\x80")); // surrogate
}

TEST(node_tree_tests, cascading_is_enabled_suppresses_clicks_and_restores)
{
    natui::ui::ui_context ctx;
    auto stack = natui::ui::node::create(natui::core::control_kind::vertical_stack_layout, &ctx);
    auto btn_owner = natui::ui::node::create(natui::core::control_kind::button, &ctx);
    auto& btn = stack->add_child(std::move(btn_owner));

    int clicks = 0;
    auto conn = btn.on_clicked().connect_scoped([&] { ++clicks; });

    EXPECT_TRUE(btn.is_effectively_enabled());
    btn.send_clicked();
    EXPECT_EQ(clicks, 1);

    stack->set_prop(natui::core::prop_id::is_enabled, false);
    EXPECT_FALSE(btn.is_effectively_enabled());
    EXPECT_TRUE(btn.dirty_mask().test(natui::core::prop_id::is_enabled));
    btn.send_clicked();
    EXPECT_EQ(clicks, 1);

    stack->set_prop(natui::core::prop_id::is_enabled, true);
    EXPECT_TRUE(btn.is_effectively_enabled());
    btn.send_clicked();
    EXPECT_EQ(clicks, 2);
}

TEST(geometry_and_points_tests, parses_point_lists_and_compares_geometry_refs_by_value)
{
    using namespace natui::core;

    const auto space_pts = try_parse_point_list("10 20 30 40 50 60");
    ASSERT_TRUE(space_pts.has_value());
    ASSERT_EQ(space_pts->size(), 3U);
    EXPECT_DOUBLE_EQ((*space_pts)[0].x, 10.0);
    EXPECT_DOUBLE_EQ((*space_pts)[0].y, 20.0);
    EXPECT_DOUBLE_EQ((*space_pts)[2].x, 50.0);
    EXPECT_DOUBLE_EQ((*space_pts)[2].y, 60.0);

    const auto comma_pts = try_parse_point_list("1.5,2.5, 3.5,4.5");
    ASSERT_TRUE(comma_pts.has_value());
    ASSERT_EQ(comma_pts->size(), 2U);
    EXPECT_DOUBLE_EQ((*comma_pts)[1].x, 3.5);
    EXPECT_DOUBLE_EQ((*comma_pts)[1].y, 4.5);

    const auto empty_pts = try_parse_point_list("");
    ASSERT_TRUE(empty_pts.has_value());
    EXPECT_TRUE(empty_pts->empty());
    const auto ws_pts = try_parse_point_list("   ");
    ASSERT_TRUE(ws_pts.has_value());
    EXPECT_TRUE(ws_pts->empty());
    EXPECT_FALSE(try_parse_point_list("10 20 30").has_value());
    EXPECT_FALSE(try_parse_point_list("10 abc").has_value());

    geometry_spec e1;
    e1.kind = geometry_kind::ellipse;
    e1.center = {10.0, 20.0};
    e1.radius_x = 5.0;
    e1.radius_y = 6.0;

    geometry_spec e2 = e1;
    geometry_spec e3 = e1;
    e3.radius_y = 7.0;

    const geometry_ref r1{std::make_shared<const geometry_spec>(e1)};
    const geometry_ref r2{std::make_shared<const geometry_spec>(e2)};
    const geometry_ref r3{std::make_shared<const geometry_spec>(e3)};
    const geometry_ref r_null{};

    EXPECT_EQ(r1, r2);
    EXPECT_NE(r1, r3);
    EXPECT_NE(r1, r_null);
    EXPECT_EQ(r_null, geometry_ref{});

    geometry_spec g1;
    g1.kind = geometry_kind::group;
    g1.rule = fill_rule::even_odd;
    g1.children = {r1, r3};

    geometry_spec g2;
    g2.kind = geometry_kind::group;
    g2.rule = fill_rule::even_odd;
    g2.children = {r2, r3};

    geometry_spec g3 = g2;
    g3.children[1] = r2;

    const geometry_ref rg1{std::make_shared<const geometry_spec>(std::move(g1))};
    const geometry_ref rg2{std::make_shared<const geometry_spec>(std::move(g2))};
    const geometry_ref rg3{std::make_shared<const geometry_spec>(std::move(g3))};
    EXPECT_EQ(rg1, rg2);
    EXPECT_NE(rg1, rg3);
}

TEST(wave4_collection_tests, parses_items_layout_enums_and_formats_item_fields)
{
    using namespace natui::core;

    const auto vl = try_parse_items_layout("VerticalList");
    ASSERT_TRUE(vl.has_value());
    EXPECT_EQ(vl->kind, items_layout_kind::vertical_list);
    EXPECT_EQ(vl->span, 1);

    const auto hl = try_parse_items_layout("HorizontalList");
    ASSERT_TRUE(hl.has_value());
    EXPECT_EQ(hl->kind, items_layout_kind::horizontal_list);

    const auto vg = try_parse_items_layout("VerticalGrid, 3");
    ASSERT_TRUE(vg.has_value());
    EXPECT_EQ(vg->kind, items_layout_kind::vertical_grid);
    EXPECT_EQ(vg->span, 3);

    const auto hg = try_parse_items_layout("HorizontalGrid, 2");
    ASSERT_TRUE(hg.has_value());
    EXPECT_EQ(hg->kind, items_layout_kind::horizontal_grid);
    EXPECT_EQ(hg->span, 2);

    EXPECT_FALSE(try_parse_items_layout("VerticalGrid, 0").has_value());
    EXPECT_FALSE(try_parse_items_layout("Bogus").has_value());

    EXPECT_EQ(try_parse_selection_mode("None"), selection_mode::none);
    EXPECT_EQ(try_parse_selection_mode("Single"), selection_mode::single);
    EXPECT_EQ(try_parse_selection_mode("Multiple"), selection_mode::multiple);
    EXPECT_FALSE(try_parse_selection_mode("Other").has_value());

    EXPECT_EQ(try_parse_item_sizing_strategy("MeasureAllItems"), item_sizing_strategy::measure_all_items);
    EXPECT_EQ(try_parse_item_sizing_strategy("MeasureFirstItem"), item_sizing_strategy::measure_first_item);
    EXPECT_FALSE(try_parse_item_sizing_strategy("Other").has_value());

    EXPECT_EQ(try_parse_items_updating_scroll_mode("KeepItemsInView"), items_updating_scroll_mode::keep_items_in_view);
    EXPECT_EQ(try_parse_items_updating_scroll_mode("KeepScrollOffset"), items_updating_scroll_mode::keep_scroll_offset);
    EXPECT_EQ(try_parse_items_updating_scroll_mode("KeepLastItemInView"),
              items_updating_scroll_mode::keep_last_item_in_view);
    EXPECT_FALSE(try_parse_items_updating_scroll_mode("Other").has_value());

    EXPECT_EQ(try_parse_collection_child_role("Item"), collection_child_role::item);
    EXPECT_EQ(try_parse_collection_child_role("Header"), collection_child_role::header);
    EXPECT_EQ(try_parse_collection_child_role("Footer"), collection_child_role::footer);
    EXPECT_EQ(try_parse_collection_child_role("GroupHeader"), collection_child_role::group_header);
    EXPECT_EQ(try_parse_collection_child_role("GroupFooter"), collection_child_role::group_footer);
    EXPECT_EQ(try_parse_collection_child_role("EmptyView"), collection_child_role::empty_view);
    EXPECT_FALSE(try_parse_collection_child_role("Other").has_value());

    natui::ui::collection_item_data datum;
    datum.text = "FallbackText";
    datum.fields = {{"Name", "Avengers"}};
    datum.children.resize(12);
    EXPECT_EQ(datum.field_or_text(""), "FallbackText");
    EXPECT_EQ(datum.field_or_text("."), "FallbackText");
    EXPECT_EQ(datum.field_or_text("Name"), "Avengers");
    EXPECT_EQ(datum.field_or_text("Count"), "12");
    EXPECT_EQ(datum.field_or_text("Missing"), "");
    EXPECT_EQ(datum.format_field("Count", "Total members: {0}"), "Total members: 12");
}

TEST(binding_and_style_tests, binding_modes_string_format_fallback_and_weak_vm_safety)
{
    using namespace natui;

    class demo_vm final : public core::observable_object
    {
    public:
        [[nodiscard]] int count() const noexcept
        {
            return count_;
        }
        void set_count(int v)
        {
            count_ = v;
            notify_property_changed("Count");
        }
        [[nodiscard]] const std::string& name() const noexcept
        {
            return name_;
        }
        void set_name(std::string v)
        {
            name_ = std::move(v);
            notify_property_changed("Name");
        }

    private:
        int count_{3};
        std::string name_{"Ada"};
    };

    ui::ui_context ctx;
    auto vm = std::make_shared<demo_vm>();

    auto lbl = ui::node::create(core::control_kind::label, &ctx);
    auto b_fmt = std::make_shared<core::binding_entry>();
    b_fmt->target_prop = core::prop_id::text;
    b_fmt->mode = core::binding_mode::one_way;
    b_fmt->source_property_name = "Count";
    b_fmt->string_format = "Count: {0}";
    b_fmt->fallback_value = std::string("Gone");
    b_fmt->source_vm = vm;
    b_fmt->read_from_source = [w = std::weak_ptr<demo_vm>(vm)]() -> core::prop_value {
        if (auto locked = w.lock())
        {
            return static_cast<std::int32_t>(locked->count());
        }
        return {};
    };
    lbl->add_binding(b_fmt);
    EXPECT_EQ(lbl->text(), "Count: 3");
    vm->set_count(7);
    EXPECT_EQ(lbl->text(), "Count: 7");

    auto ent = ui::node::create(core::control_kind::entry, &ctx);
    auto b_two = std::make_shared<core::binding_entry>();
    b_two->target_prop = core::prop_id::text;
    b_two->mode = core::binding_mode::two_way;
    b_two->source_property_name = "Name";
    b_two->source_vm = vm;
    b_two->read_from_source = [w = std::weak_ptr<demo_vm>(vm)]() -> core::prop_value {
        if (auto locked = w.lock())
        {
            return locked->name();
        }
        return {};
    };
    b_two->write_to_source = [w = std::weak_ptr<demo_vm>(vm)](const core::prop_value& v) {
        if (auto locked = w.lock())
        {
            if (const auto* s = std::get_if<std::string>(&v))
            {
                locked->set_name(*s);
            }
        }
    };
    ent->add_binding(b_two);
    EXPECT_EQ(ent->text(), "Ada");
    ent->send_text_changed_from_native("Grace");
    EXPECT_EQ(vm->name(), "Grace");

    auto one_time_lbl = ui::node::create(core::control_kind::label, &ctx);
    auto b_once = std::make_shared<core::binding_entry>();
    b_once->target_prop = core::prop_id::text;
    b_once->mode = core::binding_mode::one_time;
    b_once->source_property_name = "Count";
    b_once->string_format = "Init: {0}";
    b_once->source_vm = vm;
    b_once->read_from_source = [w = std::weak_ptr<demo_vm>(vm)]() -> core::prop_value {
        if (auto locked = w.lock())
        {
            return static_cast<std::int32_t>(locked->count());
        }
        return {};
    };
    one_time_lbl->add_binding(b_once);
    EXPECT_EQ(one_time_lbl->text(), "Init: 7");
    vm->set_count(99);
    EXPECT_EQ(one_time_lbl->text(), "Init: 7");

    // Destroying ViewModel must not UAF when nodes remain alive.
    vm.reset();
    ent->send_text_changed_from_native("SafeAfterVmDrop");
    EXPECT_EQ(ent->text(), "SafeAfterVmDrop");
}

TEST(binding_and_style_tests, style_based_on_inheritance_specificity_and_clear_fallback)
{
    using namespace natui;
    ui::ui_context ctx;

    auto base = std::make_shared<core::style>("Button");
    base->add_setter(core::prop_id::font_size, 18.0);
    base->add_setter(core::prop_id::text_color, gfx::colors::white);

    auto derived = std::make_shared<core::style>("Button");
    derived->set_based_on(base);
    derived->add_setter(core::prop_id::background_color, gfx::colors::blue);

    auto btn = ui::node::create(core::control_kind::button, &ctx);
    btn->set_prop(core::prop_id::style, core::style_handle{derived});
    EXPECT_DOUBLE_EQ(btn->get<double>(core::prop_id::font_size), 18.0);
    EXPECT_EQ(btn->get<gfx::color>(core::prop_id::text_color), gfx::colors::white);
    EXPECT_EQ(btn->get<gfx::color>(core::prop_id::background_color), gfx::colors::blue);

    btn->set_prop(core::prop_id::font_size, 24.0, core::setter_specificity::manual());
    EXPECT_DOUBLE_EQ(btn->get<double>(core::prop_id::font_size), 24.0);
    btn->clear_prop(core::prop_id::font_size, core::setter_specificity::manual());
    EXPECT_DOUBLE_EQ(btn->get<double>(core::prop_id::font_size), 18.0);
}

TEST(command_and_reconciler_tests, command_can_execute_toggles_enabled_and_suppresses_clicks)
{
    using namespace natui;
    ui::ui_context ctx;

    bool allow = false;
    int executions = 0;
    auto cmd = std::make_shared<core::relay_command>([&]() { ++executions; }, [&]() { return allow; });

    auto btn = ui::node::create(core::control_kind::button, &ctx);
    btn->set_prop(core::prop_id::command, core::command_ptr{cmd});
    EXPECT_FALSE(btn->is_effectively_enabled());
    btn->send_clicked();
    EXPECT_EQ(executions, 0);

    allow = true;
    cmd->notify_can_execute_changed();
    EXPECT_TRUE(btn->is_effectively_enabled());
    btn->send_clicked();
    EXPECT_EQ(executions, 1);

    allow = false;
    cmd->notify_can_execute_changed();
    EXPECT_FALSE(btn->is_effectively_enabled());
    btn->send_clicked();
    EXPECT_EQ(executions, 1);
}

TEST(command_and_reconciler_tests, reconciler_keyed_reorder_preserves_handles_and_find_by_name)
{
    using namespace natui;
    ui::ui_context ctx;

    auto bp1 = ui::vstack(4.0).children({
        ui::label("A").with_key("k_a"),
        ui::label("B").with_key("k_b"),
        ui::label("C").with_key("k_c"),
    });
    auto root = bp1.materialize(&ctx);
    ASSERT_EQ(root->child_count(), 3U);
    ui::node* const node_a = root->child_at(0);
    ui::node* const node_c = root->child_at(2);
    const core::node_handle handle_a = node_a->handle();
    const core::node_handle handle_c = node_c->handle();
    node_a->set_name("lbl_a");

    // Reorder C before A, update C text, drop B, insert D.
    auto bp2 = ui::vstack(4.0).children({
        ui::label("C-updated").with_key("k_c"),
        ui::label("D").with_key("k_d"),
        ui::label("A").with_key("k_a"),
    });
    root = ui::reconcile(std::move(root), bp2, &ctx);
    ASSERT_EQ(root->child_count(), 3U);
    EXPECT_EQ(root->child_at(0), node_c);
    EXPECT_EQ(root->child_at(0)->handle(), handle_c);
    EXPECT_EQ(root->child_at(0)->text(), "C-updated");
    EXPECT_EQ(root->child_at(1)->text(), "D");
    EXPECT_EQ(root->child_at(2), node_a);
    EXPECT_EQ(root->child_at(2)->handle(), handle_a);
    EXPECT_EQ(root->find_by_name("lbl_a"), node_a);

    auto host = ui::node::create(core::control_kind::content_view, &ctx);
    root->set_templated_parent(host->handle());
    EXPECT_EQ(root->find_templated_parent(), host.get());
}
