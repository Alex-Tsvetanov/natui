#include <benchmark/benchmark.h>

#include "natui/layout/layout_engine.hpp"
#include "natui/ui/blueprint.hpp"

static void BM_CreateUnstyledButtonNode(benchmark::State& state)
{
    for (auto _ : state)
    {
        auto btn = natui::ui::node::create(natui::core::control_kind::button);
        benchmark::DoNotOptimize(btn.get());
    }
}
BENCHMARK(BM_CreateUnstyledButtonNode);

static void BM_MaterializeAndLayoutGrid(benchmark::State& state)
{
    for (auto _ : state)
    {
        natui::ui::ui_context ctx;
        auto root = natui::ui::grid()
                        .row_defs({natui::core::grid_length::auto_len(), natui::core::grid_length::star(1.0)})
                        .col_defs({natui::core::grid_length::absolute(100.0), natui::core::grid_length::star(1.0)})
                        .children({
                            natui::ui::label("Hello").grid_row(0).grid_column(0),
                            natui::ui::button("World").grid_row(1).grid_column(1),
                        })
                        .materialize(&ctx);
        natui::layout::layout_subtree(*root, {0.0, 0.0, 400.0, 300.0});
        benchmark::DoNotOptimize(root.get());
    }
}
BENCHMARK(BM_MaterializeAndLayoutGrid);

BENCHMARK_MAIN();
