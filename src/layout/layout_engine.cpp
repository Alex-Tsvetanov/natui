#include "natui/layout/layout_engine.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "natui/gfx/path.hpp"
#include "natui/ui/collection_view.hpp"

namespace natui::layout
{
    namespace
    {
        constexpr double k_inf = std::numeric_limits<double>::infinity();

        [[nodiscard]] double snap_pixel_ceil(double val, double px_scale) noexcept
        {
            if (px_scale > 0.0 && std::isfinite(val) && val > 0.0)
            {
                return std::ceil(val * px_scale - 1e-3) / px_scale;
            }
            return val;
        }

        constexpr bool is_layout_container(core::control_kind k) noexcept
        {
            switch (k)
            {
                case core::control_kind::window:
                case core::control_kind::content_page:
                case core::control_kind::navigation_page:
                case core::control_kind::vertical_stack_layout:
                case core::control_kind::horizontal_stack_layout:
                case core::control_kind::grid:
                case core::control_kind::border:
                case core::control_kind::scroll_view:
                case core::control_kind::flex_layout:
                case core::control_kind::absolute_layout:
                case core::control_kind::stack_layout:
                case core::control_kind::frame:
                case core::control_kind::content_view:
                case core::control_kind::refresh_view:
                case core::control_kind::swipe_view:
                case core::control_kind::table_view:
                case core::control_kind::table_section:
                case core::control_kind::view_cell:
                case core::control_kind::collection_view:
                case core::control_kind::carousel_view:
                    return true;
                default:
                    return false;
            }
        }

        double sanitize_constraint(double v) noexcept
        {
            if (std::isnan(v) || v < 0.0)
            {
                return 0.0;
            }
            return v;
        }

        double resolve_length(double constraint, double explicit_req, double min_req) noexcept
        {
            double val = constraint;
            if (std::isfinite(explicit_req) && explicit_req >= 0.0)
            {
                val = explicit_req;
            }
            if (std::isfinite(min_req) && min_req >= 0.0)
            {
                val = std::max(val, min_req);
            }
            return std::isfinite(constraint) ? std::min(val, constraint) : val;
        }

        gfx::rect align_child(gfx::rect slot, const ui::node& ch)
        {
            const auto h_opt = ch.horizontal_options();
            const auto v_opt = ch.vertical_options();
            const gfx::size desired = ch.desired_size();
            const double w_req = ch.get<double>(core::prop_id::width_request);
            const double h_req = ch.get<double>(core::prop_id::height_request);
            const double max_w = ch.get<double>(core::prop_id::maximum_width_request);
            const double max_h = ch.get<double>(core::prop_id::maximum_height_request);
            const bool has_explicit_w = std::isfinite(w_req) && w_req >= 0.0;
            const bool has_max_w = std::isfinite(max_w) && max_w >= 0.0;
            const bool has_explicit_h = std::isfinite(h_req) && h_req >= 0.0;
            const bool has_max_h = std::isfinite(max_h) && max_h >= 0.0;
            const auto margin = ch.margin();

            double consumed_w = desired.width;
            auto h_align = h_opt.alignment;
            if (h_align == core::layout_alignment::fill && !has_explicit_w)
            {
                consumed_w = has_max_w ? std::min(slot.width, max_w + margin.horizontal()) : slot.width;
            }
            if (h_align == core::layout_alignment::fill && (has_explicit_w || has_max_w))
            {
                h_align = core::layout_alignment::center;
            }
            double x = slot.x;
            if (h_align == core::layout_alignment::center)
            {
                x = slot.x + (slot.width - consumed_w) * 0.5;
            }
            else if (h_align == core::layout_alignment::end)
            {
                x = slot.x + (slot.width - consumed_w);
            }
            const double w = std::max(0.0, consumed_w);

            double consumed_h = desired.height;
            auto v_align = v_opt.alignment;
            if (v_align == core::layout_alignment::fill && !has_explicit_h)
            {
                consumed_h = has_max_h ? std::min(slot.height, max_h + margin.vertical()) : slot.height;
            }
            if (v_align == core::layout_alignment::fill && (has_explicit_h || has_max_h))
            {
                v_align = core::layout_alignment::center;
            }
            double y = slot.y;
            if (v_align == core::layout_alignment::center)
            {
                y = slot.y + (slot.height - consumed_h) * 0.5;
            }
            else if (v_align == core::layout_alignment::end)
            {
                y = slot.y + (slot.height - consumed_h);
            }
            const double h = std::max(0.0, consumed_h);

            return {x, y, w, h};
        }

        gfx::thickness effective_padding(const ui::node& node)
        {
            gfx::thickness pad = node.is_prop_set(core::prop_id::padding)
                                     ? node.padding()
                                     : (node.kind() == core::control_kind::frame ? gfx::thickness{20.0}
                                                                                  : node.padding());
            if (node.kind() == core::control_kind::frame &&
                node.get<gfx::color>(core::prop_id::border_color).a > 0.0F)
            {
                pad.left += 1.0;
                pad.top += 1.0;
                pad.right += 1.0;
                pad.bottom += 1.0;
            }
            if (node.kind() == core::control_kind::border)
            {
                const double st = std::max(0.0, node.get<double>(core::prop_id::stroke_thickness));
                pad.left += st;
                pad.top += st;
                pad.right += st;
                pad.bottom += st;
            }
            if (node.kind() == core::control_kind::grid && node.get<bool>(core::prop_id::is_title_bar) &&
                node.context() != nullptr)
            {
                const gfx::thickness tbm = node.context()->title_bar_content_margin;
                pad.left += tbm.left;
                pad.top += tbm.top;
                pad.right += tbm.right;
                pad.bottom += tbm.bottom;
            }
            if (node.kind() == core::control_kind::table_section &&
                !node.get<std::string>(core::prop_id::title).empty())
            {
                pad.top += (node.peer() != nullptr) ? node.peer()->section_header_height() : 40.0;
            }
            if (node.kind() == core::control_kind::view_cell && node.peer() != nullptr)
            {
                const gfx::thickness extra = node.peer()->view_cell_padding();
                pad.left += extra.left;
                pad.top += extra.top;
                pad.right += extra.right;
                pad.bottom += extra.bottom;
            }
            return pad;
        }

        gfx::rect inset_rect(gfx::rect r, gfx::thickness t) noexcept
        {
            return {r.x + t.left, r.y + t.top, std::max(0.0, r.width - t.horizontal()),
                    std::max(0.0, r.height - t.vertical())};
        }

        template <class DefAtFn>
        void accumulate_span_star_mins(const core::grid_length_list& defs, const std::vector<double>& track_caps,
                                       std::vector<double>& star_mins, std::size_t start, std::size_t span,
                                       std::size_t count, double spacing, double child_need, double cap_dim,
                                       const DefAtFn& def_at)
        {
            const std::size_t end = std::min(count, start + span);
            if (end <= start)
            {
                return;
            }
            double needed = std::isfinite(cap_dim) ? std::min(cap_dim, child_need) : child_need;
            std::size_t star_cnt = 0;
            double existing_star_min = 0.0;
            for (std::size_t i = start; i < end; ++i)
            {
                if (def_at(defs, i).unit == core::grid_unit_type::star)
                {
                    ++star_cnt;
                    existing_star_min += star_mins[i];
                }
                else
                {
                    needed -= track_caps[i];
                }
            }
            needed -= static_cast<double>(end - start - 1) * spacing;
            if (star_cnt > 0 && existing_star_min < needed)
            {
                const double add = (needed - existing_star_min) / static_cast<double>(star_cnt);
                for (std::size_t i = start; i < end; ++i)
                {
                    if (def_at(defs, i).unit == core::grid_unit_type::star)
                    {
                        star_mins[i] += add;
                        if (std::isfinite(cap_dim) && star_mins[i] > track_caps[i])
                        {
                            star_mins[i] = track_caps[i];
                        }
                    }
                }
            }
        }

        template <class DefAtFn>
        void resolve_arranged_stars(const core::grid_length_list& defs, std::vector<double>& track_sizes,
                                    const std::vector<double>& star_mins, double fixed_dim, double content_dim,
                                    double star_sum, bool limit_stars, const DefAtFn& def_at)
        {
            if (star_sum <= 0.0)
            {
                return;
            }
            const std::size_t count = track_sizes.size();
            const double target_star = std::max(0.0, content_dim - fixed_dim) / star_sum;
            double cur_total = fixed_dim;
            for (std::size_t i = 0; i < count; ++i)
            {
                if (def_at(defs, i).unit == core::grid_unit_type::star)
                {
                    track_sizes[i] = star_mins[i];
                    cur_total += track_sizes[i];
                }
            }
            if (limit_stars || content_dim < cur_total - 1e-6)
            {
                cur_total = fixed_dim;
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto d = def_at(defs, i);
                    if (d.unit == core::grid_unit_type::star)
                    {
                        track_sizes[i] = std::min(track_sizes[i], target_star * d.value);
                        cur_total += track_sizes[i];
                    }
                }
            }
            const double available = content_dim - cur_total;
            if (available <= 1e-6)
            {
                return;
            }
            double max_star_unit = 0.0;
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto d = def_at(defs, i);
                if (d.unit == core::grid_unit_type::star && d.value > 0.0)
                {
                    max_star_unit = std::max(max_star_unit, track_sizes[i] / d.value);
                }
            }
            if (max_star_unit <= target_star + 1e-9)
            {
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto d = def_at(defs, i);
                    if (d.unit == core::grid_unit_type::star)
                    {
                        track_sizes[i] = target_star * d.value;
                    }
                }
                return;
            }
            double total_diff = 0.0;
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto d = def_at(defs, i);
                if (d.unit == core::grid_unit_type::star)
                {
                    const double full_target = target_star * d.value;
                    if (track_sizes[i] < full_target)
                    {
                        total_diff += full_target - track_sizes[i];
                    }
                }
            }
            if (total_diff <= 0.0)
            {
                return;
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto d = def_at(defs, i);
                if (d.unit == core::grid_unit_type::star)
                {
                    const double full_target = target_star * d.value;
                    if (track_sizes[i] < full_target)
                    {
                        track_sizes[i] += available * ((full_target - track_sizes[i]) / total_diff);
                    }
                }
            }
        }

        gfx::size measure_grid(ui::node& grid, double avail_w, double avail_h)
        {
            grid.set_last_measure_constrained(std::isfinite(avail_w), std::isfinite(avail_h));
            const auto& row_defs = grid.get<core::grid_length_list>(core::prop_id::row_definitions);
            const auto& col_defs = grid.get<core::grid_length_list>(core::prop_id::column_definitions);
            const double row_sp = std::max(0.0, grid.get<double>(core::prop_id::row_spacing));
            const double col_sp = std::max(0.0, grid.get<double>(core::prop_id::column_spacing));

            std::size_t rows = std::max<std::size_t>(1, row_defs.size());
            std::size_t cols = std::max<std::size_t>(1, col_defs.size());
            for (const auto& c : grid.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, c->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, c->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, c->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, c->get<std::int32_t>(core::prop_id::grid_column_span)));
                rows = std::max(rows, r + rs);
                cols = std::max(cols, col + cs);
            }

            auto def_at = [](const core::grid_length_list& defs, std::size_t i) -> core::grid_length {
                return i < defs.size() ? defs[i] : core::grid_length::star(1.0);
            };
            auto span_has_star = [&](const core::grid_length_list& defs, std::size_t start, std::size_t span,
                                     std::size_t limit) -> bool {
                for (std::size_t i = start; i < std::min(limit, start + span); ++i)
                {
                    if (def_at(defs, i).unit == core::grid_unit_type::star)
                    {
                        return true;
                    }
                }
                return false;
            };

            std::vector<double> col_w(cols, 0.0);
            std::vector<double> row_h(rows, 0.0);

            // Seed Absolute columns/rows
            double fixed_w = static_cast<double>(cols > 0 ? cols - 1 : 0) * col_sp;
            double star_w_sum = 0.0;
            for (std::size_t c = 0; c < cols; ++c)
            {
                const auto d = def_at(col_defs, c);
                if (d.unit == core::grid_unit_type::absolute)
                {
                    col_w[c] = d.value;
                    fixed_w += d.value;
                }
                else if (d.unit == core::grid_unit_type::star)
                {
                    star_w_sum += d.value;
                }
            }

            double fixed_h = static_cast<double>(rows > 0 ? rows - 1 : 0) * row_sp;
            double star_h_sum = 0.0;
            for (std::size_t r = 0; r < rows; ++r)
            {
                const auto d = def_at(row_defs, r);
                if (d.unit == core::grid_unit_type::absolute)
                {
                    row_h[r] = d.value;
                    fixed_h += d.value;
                }
                else if (d.unit == core::grid_unit_type::star)
                {
                    star_h_sum += d.value;
                }
            }

            // Pass 1: Measure Auto and single-span cells to size Auto rows/cols
            for (const auto& ch : grid.children())
            {
                if (!ch || !ch->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                const auto cd = def_at(col_defs, col);
                const auto rd = def_at(row_defs, r);
                const double cw = (cs == 1 && cd.unit == core::grid_unit_type::absolute)
                                      ? cd.value
                                      : (cd.unit == core::grid_unit_type::auto_size ? k_inf : avail_w);
                const double rh = (rs == 1 && rd.unit == core::grid_unit_type::absolute)
                                      ? rd.value
                                      : (rd.unit == core::grid_unit_type::auto_size ? k_inf : avail_h);
                const gfx::size sz = measure(*ch, cw, rh);
                if (cs == 1 && cd.unit == core::grid_unit_type::auto_size)
                {
                    col_w[col] = std::max(col_w[col], sz.width);
                }
                if (rs == 1 && rd.unit == core::grid_unit_type::auto_size &&
                    !(std::isfinite(avail_w) && span_has_star(col_defs, col, cs, cols)))
                {
                    row_h[r] = std::max(row_h[r], sz.height);
                }
            }

            for (std::size_t c = 0; c < cols; ++c)
            {
                if (def_at(col_defs, c).unit == core::grid_unit_type::auto_size)
                {
                    fixed_w += col_w[c];
                }
            }

            // Star column distribution (safe against star_sum == 0.0 and 0* weights!)
            if (std::isfinite(avail_w) && star_w_sum > 0.0)
            {
                const double rem_w = std::max(0.0, avail_w - fixed_w);
                for (std::size_t c = 0; c < cols; ++c)
                {
                    const auto d = def_at(col_defs, c);
                    if (d.unit == core::grid_unit_type::star)
                    {
                        col_w[c] = rem_w * (d.value / star_w_sum);
                    }
                }
            }

            // Pass 1b: Re-measure Auto-row cells spanning Star columns at the resolved column width
            if (std::isfinite(avail_w))
            {
                for (const auto& ch : grid.children())
                {
                    if (!ch || !ch->is_visible())
                    {
                        continue;
                    }
                    const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                    const auto col =
                        static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                    const auto rs =
                        static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                    const auto cs =
                        static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                    if (rs == 1 && def_at(row_defs, r).unit == core::grid_unit_type::auto_size &&
                        span_has_star(col_defs, col, cs, cols))
                    {
                        double span_w = static_cast<double>(cs - 1) * col_sp;
                        for (std::size_t c = col; c < std::min(cols, col + cs); ++c)
                        {
                            span_w += col_w[c];
                        }
                        const gfx::size sz = measure(*ch, span_w, k_inf);
                        row_h[r] = std::max(row_h[r], sz.height);
                    }
                }
            }

            for (std::size_t r = 0; r < rows; ++r)
            {
                if (def_at(row_defs, r).unit == core::grid_unit_type::auto_size)
                {
                    fixed_h += row_h[r];
                }
            }

            if (std::isfinite(avail_h) && star_h_sum > 0.0)
            {
                const double rem_h = std::max(0.0, avail_h - fixed_h);
                for (std::size_t r = 0; r < rows; ++r)
                {
                    const auto d = def_at(row_defs, r);
                    if (d.unit == core::grid_unit_type::star)
                    {
                        row_h[r] = rem_h * (d.value / star_h_sum);
                    }
                }
            }

            // Pass 2: Measure star-sized children and compute intrinsic minimum star sizes (without inflation when finite)
            std::vector<double> star_min_w(cols, 0.0);
            std::vector<double> star_min_h(rows, 0.0);
            for (const auto& ch : grid.children())
            {
                if (!ch || !ch->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                double span_w = std::isfinite(avail_w) ? 0.0 : k_inf;
                if (std::isfinite(avail_w))
                {
                    for (std::size_t c = col; c < std::min(cols, col + cs); ++c)
                    {
                        span_w += col_w[c];
                    }
                    span_w += static_cast<double>(cs - 1) * col_sp;
                }
                double span_h = std::isfinite(avail_h) ? 0.0 : k_inf;
                if (std::isfinite(avail_h))
                {
                    for (std::size_t rr = r; rr < std::min(rows, r + rs); ++rr)
                    {
                        span_h += row_h[rr];
                    }
                    span_h += static_cast<double>(rs - 1) * row_sp;
                }
                const gfx::size sz = measure(*ch, span_w, span_h);
                accumulate_span_star_mins(col_defs, col_w, star_min_w, col, cs, cols, col_sp, sz.width, avail_w,
                                          def_at);
                accumulate_span_star_mins(row_defs, row_h, star_min_h, r, rs, rows, row_sp, sz.height, avail_h,
                                          def_at);
            }

            double total_w = static_cast<double>(cols > 0 ? cols - 1 : 0) * col_sp;
            for (std::size_t c = 0; c < cols; ++c)
            {
                total_w += (def_at(col_defs, c).unit == core::grid_unit_type::star) ? star_min_w[c] : col_w[c];
            }
            double total_h = static_cast<double>(rows > 0 ? rows - 1 : 0) * row_sp;
            for (std::size_t rr = 0; rr < rows; ++rr)
            {
                total_h += (def_at(row_defs, rr).unit == core::grid_unit_type::star) ? star_min_h[rr] : row_h[rr];
            }
            return {total_w, total_h};
        }

        void arrange_grid(ui::node& grid, gfx::rect content_box)
        {
            const auto& row_defs = grid.get<core::grid_length_list>(core::prop_id::row_definitions);
            const auto& col_defs = grid.get<core::grid_length_list>(core::prop_id::column_definitions);
            const double row_sp = std::max(0.0, grid.get<double>(core::prop_id::row_spacing));
            const double col_sp = std::max(0.0, grid.get<double>(core::prop_id::column_spacing));

            std::size_t rows = std::max<std::size_t>(1, row_defs.size());
            std::size_t cols = std::max<std::size_t>(1, col_defs.size());
            for (const auto& c : grid.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, c->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, c->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, c->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, c->get<std::int32_t>(core::prop_id::grid_column_span)));
                rows = std::max(rows, r + rs);
                cols = std::max(cols, col + cs);
            }

            auto def_at = [&](const core::grid_length_list& defs, std::size_t i) -> core::grid_length {
                return i < defs.size() ? defs[i] : core::grid_length::star(1.0);
            };

            std::vector<double> col_w(cols, 0.0);
            std::vector<double> row_h(rows, 0.0);
            double fixed_w = static_cast<double>(cols > 0 ? cols - 1 : 0) * col_sp;
            double fixed_h = static_cast<double>(rows > 0 ? rows - 1 : 0) * row_sp;
            double star_w_sum = 0.0;
            double star_h_sum = 0.0;

            for (std::size_t c = 0; c < cols; ++c)
            {
                const auto d = def_at(col_defs, c);
                if (d.unit == core::grid_unit_type::absolute) { col_w[c] = d.value; fixed_w += d.value; }
                else if (d.unit == core::grid_unit_type::star) { star_w_sum += d.value; }
            }
            for (std::size_t r = 0; r < rows; ++r)
            {
                const auto d = def_at(row_defs, r);
                if (d.unit == core::grid_unit_type::absolute) { row_h[r] = d.value; fixed_h += d.value; }
                else if (d.unit == core::grid_unit_type::star) { star_h_sum += d.value; }
            }

            for (const auto& ch : grid.children())
            {
                if (!ch || !ch->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                if (cs == 1 && def_at(col_defs, col).unit == core::grid_unit_type::auto_size)
                {
                    col_w[col] = std::max(col_w[col], ch->desired_size().width);
                }
                if (rs == 1 && def_at(row_defs, r).unit == core::grid_unit_type::auto_size)
                {
                    row_h[r] = std::max(row_h[r], ch->desired_size().height);
                }
            }
            for (std::size_t c = 0; c < cols; ++c)
            {
                if (def_at(col_defs, c).unit == core::grid_unit_type::auto_size)
                {
                    fixed_w += col_w[c];
                }
            }
            for (std::size_t r = 0; r < rows; ++r)
            {
                if (def_at(row_defs, r).unit == core::grid_unit_type::auto_size)
                {
                    fixed_h += row_h[r];
                }
            }
            std::vector<double> star_min_w(cols, 0.0);
            std::vector<double> star_min_h(rows, 0.0);
            for (const auto& ch : grid.children())
            {
                if (!ch || !ch->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                accumulate_span_star_mins(col_defs, col_w, star_min_w, col, cs, cols, col_sp, ch->desired_size().width,
                                          k_inf, def_at);
                accumulate_span_star_mins(row_defs, row_h, star_min_h, r, rs, rows, row_sp,
                                          ch->desired_size().height, k_inf, def_at);
            }
            resolve_arranged_stars(col_defs, col_w, star_min_w, fixed_w, content_box.width, star_w_sum,
                                   grid.last_measure_constrained_w(), def_at);
            resolve_arranged_stars(row_defs, row_h, star_min_h, fixed_h, content_box.height, star_h_sum,
                                   grid.last_measure_constrained_h(), def_at);

            std::vector<double> col_x(cols, content_box.x);
            for (std::size_t c = 1; c < cols; ++c)
            {
                col_x[c] = col_x[c - 1] + col_w[c - 1] + col_sp;
            }
            std::vector<double> row_y(rows, content_box.y);
            for (std::size_t r = 1; r < rows; ++r)
            {
                row_y[r] = row_y[r - 1] + row_h[r - 1] + row_sp;
            }

            for (const auto& ch : grid.children())
            {
                if (!ch || !ch->is_visible())
                {
                    continue;
                }
                const auto r = static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_row)));
                const auto col =
                    static_cast<std::size_t>(std::max(0, ch->get<std::int32_t>(core::prop_id::grid_column)));
                const auto rs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_row_span)));
                const auto cs =
                    static_cast<std::size_t>(std::max(1, ch->get<std::int32_t>(core::prop_id::grid_column_span)));
                double w = 0.0;
                for (std::size_t c = col; c < std::min(cols, col + cs); ++c)
                {
                    w += col_w[c];
                }
                w += static_cast<double>(std::min(cols, col + cs) - col - 1) * col_sp;
                double h = 0.0;
                for (std::size_t rr = r; rr < std::min(rows, r + rs); ++rr)
                {
                    h += row_h[rr];
                }
                h += static_cast<double>(std::min(rows, r + rs) - r - 1) * row_sp;

                const gfx::rect slot{col < cols ? col_x[col] : content_box.x, r < rows ? row_y[r] : content_box.y,
                                     std::max(0.0, w), std::max(0.0, h)};
                const gfx::rect child_rect = align_child(slot, *ch);
                arrange(*ch, child_rect);
            }
        }

        [[nodiscard]] double stack_spacing(const ui::node& stack)
        {
            if (stack.kind() == core::control_kind::table_view && !stack.is_prop_set(core::prop_id::spacing))
            {
                return (stack.peer() != nullptr) ? stack.peer()->table_section_spacing() : 18.0;
            }
            return std::max(0.0, stack.get<double>(core::prop_id::spacing));
        }

        gfx::size measure_stack(ui::node& stack, double avail_w, double avail_h, bool horizontal)
        {
            const double spacing = stack_spacing(stack);
            double main_total = 0.0;
            double cross_max = 0.0;
            std::size_t vis_count = 0;
            for (const auto& c : stack.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const gfx::size csz = horizontal ? measure(*c, k_inf, avail_h) : measure(*c, avail_w, k_inf);
                main_total += horizontal ? csz.width : csz.height;
                cross_max = std::max(cross_max, horizontal ? csz.height : csz.width);
                ++vis_count;
            }
            if (vis_count > 1)
            {
                main_total += spacing * static_cast<double>(vis_count - 1);
            }
            return horizontal ? gfx::size{main_total, cross_max} : gfx::size{cross_max, main_total};
        }

        void arrange_stack(ui::node& stack, gfx::rect content_box, bool horizontal, bool allow_expand)
        {
            const double spacing = stack_spacing(stack);
            double total_desired = 0.0;
            std::size_t vis_count = 0;
            std::size_t expand_count = 0;
            for (const auto& c : stack.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                total_desired += horizontal ? c->desired_size().width : c->desired_size().height;
                const bool exp = horizontal ? c->horizontal_options().expands : c->vertical_options().expands;
                if (allow_expand && exp)
                {
                    ++expand_count;
                }
                ++vis_count;
            }
            if (vis_count > 1)
            {
                total_desired += spacing * static_cast<double>(vis_count - 1);
            }
            const double main_avail = horizontal ? content_box.width : content_box.height;
            const double extra_per_expand =
                (expand_count > 0 && main_avail > total_desired)
                    ? (main_avail - total_desired) / static_cast<double>(expand_count)
                    : 0.0;

            double cursor = horizontal ? content_box.x : content_box.y;
            for (const auto& c : stack.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const bool exp = horizontal ? c->horizontal_options().expands : c->vertical_options().expands;
                const double base_main = horizontal ? c->desired_size().width : c->desired_size().height;
                const double span = base_main + (allow_expand && exp ? extra_per_expand : 0.0);
                const gfx::rect slot = horizontal ? gfx::rect{cursor, content_box.y, span, content_box.height}
                                                  : gfx::rect{content_box.x, cursor, content_box.width, span};
                arrange(*c, align_child(slot, *c));
                cursor += span + spacing;
            }
        }

        gfx::size measure_collection_view(ui::node& cv, double avail_w, double avail_h)
        {
            const auto spec = cv.get<core::items_layout_spec>(core::prop_id::items_layout);
            const auto span = static_cast<std::size_t>(std::max<std::int32_t>(1, spec.span));
            const double h_sp = std::max(0.0, spec.horizontal_spacing);
            const double v_sp = std::max(0.0, spec.vertical_spacing);
            const auto sizing = cv.get<core::item_sizing_strategy>(core::prop_id::item_sizing_strategy_prop);
            const bool is_horiz = (spec.kind == core::items_layout_kind::horizontal_list ||
                                   spec.kind == core::items_layout_kind::horizontal_grid);
            const bool is_grid = (spec.kind == core::items_layout_kind::vertical_grid ||
                                  spec.kind == core::items_layout_kind::horizontal_grid);

            std::vector<ui::node*> vis;
            vis.reserve(cv.children().size());
            for (const auto& c : cv.children())
            {
                if (c && c->is_visible())
                {
                    vis.push_back(c.get());
                }
            }
            if (vis.empty())
            {
                return {0.0, 0.0};
            }
            if (vis[0]->get<core::collection_child_role>(core::prop_id::child_role) ==
                core::collection_child_role::empty_view)
            {
                const gfx::size esz = measure(*vis[0], avail_w, avail_h);
                return {std::isfinite(avail_w) ? std::max(0.0, avail_w) : esz.width,
                        std::isfinite(avail_h) ? std::max(0.0, avail_h) : esz.height};
            }

            if (!is_horiz)
            {
                const bool is_grouped = cv.get<bool>(core::prop_id::is_grouped);
                const double px_scale =
                    (cv.context() != nullptr) ? cv.context()->collection_item_pixel_scale : 0.0;
                const double col_px_scale =
                    (cv.context() != nullptr && cv.context()->collection_grid_col_pixel_scale > 0.0)
                        ? cv.context()->collection_grid_col_pixel_scale
                        : px_scale;
                bool added_ungrouped_top_inset = false;
                const std::size_t cols = is_grid ? span : 1U;
                double col_w =
                    (cols > 1U && std::isfinite(avail_w))
                        ? std::max(0.0, (avail_w - static_cast<double>(cols - 1U) * h_sp) / static_cast<double>(cols))
                        : avail_w;
                if (cols > 1U && std::isfinite(avail_w) && col_px_scale > 0.0)
                {
                    col_w = std::floor(col_w * col_px_scale) / col_px_scale;
                }
                const bool footer_as_grid_item =
                    is_grid && cv.context() != nullptr && cv.context()->collection_grid_group_footer_as_item;
                const auto is_run_role = [footer_as_grid_item](core::collection_child_role r) noexcept {
                    return r == core::collection_child_role::item ||
                           (footer_as_grid_item && r == core::collection_child_role::group_footer);
                };
                double total_h = 0.0;
                double max_w = 0.0;
                double first_item_h = -1.0;
                double first_grid_item_h = -1.0;
                bool saw_header = false;
                std::size_t i = 0;
                while (i < vis.size())
                {
                    const auto role = vis[i]->get<core::collection_child_role>(core::prop_id::child_role);
                    if (!is_run_role(role))
                    {
                        if (role == core::collection_child_role::header)
                        {
                            saw_header = true;
                        }
                        const gfx::thickness ghi =
                            (role == core::collection_child_role::group_header && cv.context() != nullptr)
                                ? cv.context()->collection_group_header_inset
                                : gfx::thickness{};
                        const double hdr_avail_w =
                            std::isfinite(avail_w) ? std::max(0.0, avail_w - ghi.left - ghi.right) : avail_w;
                        const gfx::size csz = measure(*vis[i], hdr_avail_w, k_inf);
                        double snapped_hdr_h =
                            (role == core::collection_child_role::header && cv.context() != nullptr &&
                             cv.context()->collection_header_height_ceil)
                                ? std::ceil(csz.height)
                                : snap_pixel_ceil(csz.height, px_scale);
                        if (role == core::collection_child_role::header && cv.context() != nullptr &&
                            cv.context()->collection_default_header_min_height > 0.0 &&
                            vis[i]->kind() == core::control_kind::label &&
                            !vis[i]->is_prop_set(core::prop_id::font_size) &&
                            !vis[i]->is_prop_set(core::prop_id::font_attributes))
                        {
                            snapped_hdr_h = std::max(snapped_hdr_h, cv.context()->collection_default_header_min_height);
                        }
                        double hdr_total_h = snapped_hdr_h + ghi.top + ghi.bottom;
                        if (role == core::collection_child_role::group_header && cv.context() != nullptr &&
                            cv.context()->collection_group_header_min_height > 0.0)
                        {
                            hdr_total_h = std::max(hdr_total_h, cv.context()->collection_group_header_min_height);
                        }
                        total_h += hdr_total_h;
                        max_w = std::max(max_w, csz.width + ghi.left + ghi.right);
                        ++i;
                        continue;
                    }
                    if (!is_grouped && !is_grid && !saw_header && !added_ungrouped_top_inset &&
                        cv.context() != nullptr && cv.context()->collection_ungrouped_items_top_inset > 0.0)
                    {
                        total_h += cv.context()->collection_ungrouped_items_top_inset;
                        added_ungrouped_top_inset = true;
                    }
                    std::size_t run_end = i;
                    while (run_end < vis.size() &&
                           is_run_role(vis[run_end]->get<core::collection_child_role>(core::prop_id::child_role)))
                    {
                        ++run_end;
                    }
                    const std::size_t item_count = run_end - i;
                    const std::size_t num_rows = (item_count + cols - 1U) / cols;
                    for (std::size_t row = 0; row < num_rows; ++row)
                    {
                        double row_h = 0.0;
                        double row_w = 0.0;
                        for (std::size_t col = 0; col < cols; ++col)
                        {
                            const std::size_t idx = i + row * cols + col;
                            if (idx >= run_end)
                            {
                                break;
                            }
                            const gfx::size isz = measure(*vis[idx], col_w, k_inf);
                            const auto cell_role = vis[idx]->get<core::collection_child_role>(core::prop_id::child_role);
                            if (cell_role == core::collection_child_role::item)
                            {
                                if (first_grid_item_h < 0.0)
                                {
                                    first_grid_item_h = isz.height;
                                }
                                row_h = std::max(row_h, isz.height);
                            }
                            else
                            {
                                row_h = std::max(row_h, first_grid_item_h > 0.0 ? first_grid_item_h : isz.height);
                            }
                            row_w += isz.width + (col > 0U ? h_sp : 0.0);
                        }
                        row_h = snap_pixel_ceil(row_h, px_scale);
                        if (sizing == core::item_sizing_strategy::measure_first_item)
                        {
                            if (first_item_h < 0.0)
                            {
                                first_item_h = row_h;
                            }
                            else
                            {
                                row_h = first_item_h;
                            }
                        }
                        total_h += row_h + (row + 1U < num_rows ? v_sp : 0.0);
                        max_w = std::max(max_w, std::isfinite(avail_w) ? avail_w : row_w);
                    }
                    i = run_end;
                }
                return {max_w, total_h};
            }

            const std::size_t rows = is_grid ? span : 1U;
            const double row_h =
                (rows > 1U && std::isfinite(avail_h))
                    ? std::max(0.0, (avail_h - static_cast<double>(rows - 1U) * v_sp) / static_cast<double>(rows))
                    : avail_h;
            double total_w = 0.0;
            double max_h = 0.0;
            std::size_t i = 0;
            while (i < vis.size())
            {
                const auto role = vis[i]->get<core::collection_child_role>(core::prop_id::child_role);
                if (role != core::collection_child_role::item)
                {
                    const gfx::size csz = measure(*vis[i], k_inf, avail_h);
                    total_w += csz.width;
                    max_h = std::max(max_h, csz.height);
                    ++i;
                    continue;
                }
                std::size_t run_end = i;
                while (run_end < vis.size() &&
                       vis[run_end]->get<core::collection_child_role>(core::prop_id::child_role) ==
                           core::collection_child_role::item)
                {
                    ++run_end;
                }
                const std::size_t item_count = run_end - i;
                const std::size_t num_cols = (item_count + rows - 1U) / rows;
                const bool uniform_first_w =
                    is_grid && cv.context() != nullptr && cv.context()->collection_horizontal_grid_uniform_first_width;
                if (uniform_first_w && i < run_end)
                {
                    const gfx::size first_sz = measure(*vis[i], k_inf, row_h);
                    const double first_w = std::max(1.0, first_sz.width);
                    const double min_row_h =
                        (cv.context() != nullptr) ? cv.context()->collection_horizontal_grid_min_row_height : 0.0;
                    double uniform_row_h = std::max(first_sz.height, min_row_h);
                    for (std::size_t idx = i; idx < run_end; ++idx)
                    {
                        const gfx::size isz = measure(*vis[idx], first_w, min_row_h > 0.0 ? uniform_row_h : row_h);
                        if (min_row_h <= 0.0)
                        {
                            uniform_row_h = std::max(uniform_row_h, isz.height);
                        }
                    }
                    const double run_h =
                        static_cast<double>(rows) * uniform_row_h + static_cast<double>(rows - 1U) * v_sp;
                    total_w += static_cast<double>(num_cols) * first_w +
                               static_cast<double>(num_cols > 0U ? num_cols - 1U : 0U) * h_sp;
                    max_h = std::max(max_h, std::isfinite(avail_h) ? avail_h : run_h);
                }
                else
                {
                    for (std::size_t col = 0; col < num_cols; ++col)
                    {
                        double col_w = 0.0;
                        double col_h = 0.0;
                        for (std::size_t row = 0; row < rows; ++row)
                        {
                            const std::size_t idx = i + col * rows + row;
                            if (idx >= run_end)
                            {
                                break;
                            }
                            const gfx::size isz = measure(*vis[idx], k_inf, row_h);
                            col_w = std::max(col_w, isz.width);
                            col_h += isz.height + (row > 0U ? v_sp : 0.0);
                        }
                        total_w += col_w + (col + 1U < num_cols ? h_sp : 0.0);
                        max_h = std::max(max_h, std::isfinite(avail_h) ? avail_h : col_h);
                    }
                }
                i = run_end;
            }
            return {total_w, max_h};
        }

        void arrange_collection_view(ui::node& cv, gfx::rect content_box)
        {
            const auto spec = cv.get<core::items_layout_spec>(core::prop_id::items_layout);
            const auto span = static_cast<std::size_t>(std::max<std::int32_t>(1, spec.span));
            const double h_sp = std::max(0.0, spec.horizontal_spacing);
            const double v_sp = std::max(0.0, spec.vertical_spacing);
            const auto sizing = cv.get<core::item_sizing_strategy>(core::prop_id::item_sizing_strategy_prop);
            const bool is_horiz = (spec.kind == core::items_layout_kind::horizontal_list ||
                                   spec.kind == core::items_layout_kind::horizontal_grid);
            const bool is_grid = (spec.kind == core::items_layout_kind::vertical_grid ||
                                  spec.kind == core::items_layout_kind::horizontal_grid);

            std::vector<ui::node*> vis;
            vis.reserve(cv.children().size());
            for (const auto& c : cv.children())
            {
                if (c && c->is_visible())
                {
                    vis.push_back(c.get());
                }
            }
            if (vis.empty())
            {
                return;
            }
            if (vis[0]->get<core::collection_child_role>(core::prop_id::child_role) ==
                core::collection_child_role::empty_view)
            {
                arrange(*vis[0], align_child(content_box, *vis[0]));
                return;
            }

            if (!is_horiz)
            {
                const bool is_grouped = cv.get<bool>(core::prop_id::is_grouped);
                const double px_scale =
                    (cv.context() != nullptr) ? cv.context()->collection_item_pixel_scale : 0.0;
                const double col_px_scale =
                    (cv.context() != nullptr && cv.context()->collection_grid_col_pixel_scale > 0.0)
                        ? cv.context()->collection_grid_col_pixel_scale
                        : px_scale;
                bool added_ungrouped_top_inset = false;
                const std::size_t cols = is_grid ? span : 1U;
                double col_w =
                    cols > 1U ? std::max(0.0,
                                         (content_box.width - static_cast<double>(cols - 1U) * h_sp) /
                                             static_cast<double>(cols))
                              : content_box.width;
                if (cols > 1U && col_px_scale > 0.0)
                {
                    col_w = std::floor(col_w * col_px_scale) / col_px_scale;
                }
                const bool footer_as_grid_item =
                    is_grid && cv.context() != nullptr && cv.context()->collection_grid_group_footer_as_item;
                const auto is_run_role = [footer_as_grid_item](core::collection_child_role r) noexcept {
                    return r == core::collection_child_role::item ||
                           (footer_as_grid_item && r == core::collection_child_role::group_footer);
                };
                double cur_y = content_box.y;
                double first_item_h = -1.0;
                double first_grid_item_h = -1.0;
                bool saw_header = false;
                std::size_t i = 0;
                while (i < vis.size())
                {
                    const auto role = vis[i]->get<core::collection_child_role>(core::prop_id::child_role);
                    if (!is_run_role(role))
                    {
                        if (role == core::collection_child_role::header)
                        {
                            saw_header = true;
                        }
                        const gfx::thickness ghi =
                            (role == core::collection_child_role::group_header && cv.context() != nullptr)
                                ? cv.context()->collection_group_header_inset
                                : gfx::thickness{};
                        const double raw_h = vis[i]->desired_size().height;
                        double h = (role == core::collection_child_role::header && cv.context() != nullptr &&
                                    cv.context()->collection_header_height_ceil)
                                       ? std::ceil(raw_h)
                                       : snap_pixel_ceil(raw_h, px_scale);
                        if (role == core::collection_child_role::header && cv.context() != nullptr &&
                            cv.context()->collection_default_header_min_height > 0.0 &&
                            vis[i]->kind() == core::control_kind::label &&
                            !vis[i]->is_prop_set(core::prop_id::font_size) &&
                            !vis[i]->is_prop_set(core::prop_id::font_attributes))
                        {
                            h = std::max(h, cv.context()->collection_default_header_min_height);
                        }
                        double hdr_step = h + ghi.top + ghi.bottom;
                        if (role == core::collection_child_role::group_header && cv.context() != nullptr &&
                            cv.context()->collection_group_header_min_height > 0.0)
                        {
                            hdr_step = std::max(hdr_step, cv.context()->collection_group_header_min_height);
                        }
                        double slot_y = cur_y + ghi.top;
                        if (role == core::collection_child_role::footer && i + 1U == vis.size() &&
                            cv.context() != nullptr && cv.context()->collection_pin_footer_to_bottom &&
                            std::isfinite(content_box.height))
                        {
                            slot_y = std::max(cur_y, content_box.y + content_box.height - h);
                        }
                        const gfx::rect slot{content_box.x + ghi.left, slot_y,
                                             std::max(0.0, content_box.width - ghi.left - ghi.right), h};
                        arrange(*vis[i], align_child(slot, *vis[i]));
                        cur_y = slot_y - ghi.top + hdr_step;
                        ++i;
                        continue;
                    }
                    if (!is_grouped && !is_grid && !saw_header && !added_ungrouped_top_inset &&
                        cv.context() != nullptr && cv.context()->collection_ungrouped_items_top_inset > 0.0)
                    {
                        cur_y += cv.context()->collection_ungrouped_items_top_inset;
                        added_ungrouped_top_inset = true;
                    }
                    std::size_t run_end = i;
                    while (run_end < vis.size() &&
                           is_run_role(vis[run_end]->get<core::collection_child_role>(core::prop_id::child_role)))
                    {
                        ++run_end;
                    }
                    const std::size_t item_count = run_end - i;
                    const std::size_t num_rows = (item_count + cols - 1U) / cols;
                    for (std::size_t row = 0; row < num_rows; ++row)
                    {
                        double row_h = 0.0;
                        for (std::size_t col = 0; col < cols; ++col)
                        {
                            const std::size_t idx = i + row * cols + col;
                            if (idx >= run_end)
                            {
                                break;
                            }
                            const double ih = vis[idx]->desired_size().height;
                            const auto cell_role = vis[idx]->get<core::collection_child_role>(core::prop_id::child_role);
                            if (cell_role == core::collection_child_role::item)
                            {
                                if (first_grid_item_h < 0.0)
                                {
                                    first_grid_item_h = ih;
                                }
                                row_h = std::max(row_h, ih);
                            }
                            else
                            {
                                row_h = std::max(row_h, first_grid_item_h > 0.0 ? first_grid_item_h : ih);
                            }
                        }
                        row_h = snap_pixel_ceil(row_h, px_scale);
                        if (sizing == core::item_sizing_strategy::measure_first_item)
                        {
                            if (first_item_h < 0.0)
                            {
                                first_item_h = row_h;
                            }
                            else
                            {
                                row_h = first_item_h;
                            }
                        }
                        const bool has_item_tpl =
                            (cv.collection() != nullptr && static_cast<bool>(cv.collection()->item_template));
                        const bool check_flexible_row =
                            !has_item_tpl && is_grid && cols > 1U && cv.context() != nullptr &&
                            cv.context()->collection_grid_untemplated_flexible_row_width &&
                            cv.parent() != nullptr &&
                            (cv.parent()->kind() == core::control_kind::vertical_stack_layout ||
                             cv.parent()->kind() == core::control_kind::stack_layout);
                        bool flexible_row = check_flexible_row;
                        double row_col_w = 0.0;
                        if (check_flexible_row)
                        {
                            for (std::size_t col = 0; col < cols; ++col)
                            {
                                const std::size_t idx = i + row * cols + col;
                                if (idx >= run_end)
                                {
                                    break;
                                }
                                if (vis[idx]->kind() != core::control_kind::label || !vis[idx]->children().empty())
                                {
                                    flexible_row = false;
                                    break;
                                }
                                row_col_w =
                                    std::max(row_col_w, snap_pixel_ceil(vis[idx]->desired_size().width, px_scale));
                            }
                        }
                        const double eff_col_w =
                            (flexible_row && row_col_w > 0.0) ? std::min(col_w, row_col_w) : col_w;
                        for (std::size_t col = 0; col < cols; ++col)
                        {
                            const std::size_t idx = i + row * cols + col;
                            if (idx >= run_end)
                            {
                                break;
                            }
                            const double cx = content_box.x + static_cast<double>(col) * (eff_col_w + h_sp);
                            const bool keep_item_h =
                                is_grid && cv.context() != nullptr &&
                                cv.context()->collection_grid_items_keep_desired_height;
                            const double item_h =
                                keep_item_h ? std::min(row_h, vis[idx]->desired_size().height) : row_h;
                            arrange(*vis[idx], align_child({cx, cur_y, eff_col_w, item_h}, *vis[idx]));
                        }
                        cur_y += row_h + (row + 1U < num_rows ? v_sp : 0.0);
                    }
                    i = run_end;
                }
                return;
            }

            const std::size_t rows = is_grid ? span : 1U;
            const double row_h =
                rows > 1U ? std::max(0.0,
                                     (content_box.height - static_cast<double>(rows - 1U) * v_sp) /
                                         static_cast<double>(rows))
                          : content_box.height;
            double cur_x = content_box.x;
            std::size_t i = 0;
            while (i < vis.size())
            {
                const auto role = vis[i]->get<core::collection_child_role>(core::prop_id::child_role);
                if (role != core::collection_child_role::item)
                {
                    const double w = vis[i]->desired_size().width;
                    arrange(*vis[i], align_child({cur_x, content_box.y, w, content_box.height}, *vis[i]));
                    cur_x += w;
                    ++i;
                    continue;
                }
                std::size_t run_end = i;
                while (run_end < vis.size() &&
                       vis[run_end]->get<core::collection_child_role>(core::prop_id::child_role) ==
                           core::collection_child_role::item)
                {
                    ++run_end;
                }
                const std::size_t item_count = run_end - i;
                const std::size_t num_cols = (item_count + rows - 1U) / rows;
                const bool uniform_first_w =
                    is_grid && cv.context() != nullptr && cv.context()->collection_horizontal_grid_uniform_first_width;
                const double first_w = (uniform_first_w && i < run_end)
                                           ? std::max(1.0, vis[i]->desired_size().width)
                                           : 0.0;
                for (std::size_t col = 0; col < num_cols; ++col)
                {
                    double col_w = first_w;
                    if (!uniform_first_w)
                    {
                        for (std::size_t row = 0; row < rows; ++row)
                        {
                            const std::size_t idx = i + col * rows + row;
                            if (idx >= run_end)
                            {
                                break;
                            }
                            col_w = std::max(col_w, vis[idx]->desired_size().width);
                        }
                    }
                    for (std::size_t row = 0; row < rows; ++row)
                    {
                        const std::size_t idx = i + col * rows + row;
                        if (idx >= run_end)
                        {
                            break;
                        }
                        const double ry = content_box.y + static_cast<double>(row) * (row_h + v_sp);
                        const double ih = std::isfinite(row_h) ? row_h : vis[idx]->desired_size().height;
                        arrange(*vis[idx], align_child({cur_x, ry, col_w, ih}, *vis[idx]));
                    }
                    cur_x += col_w + (col + 1U < num_cols ? h_sp : 0.0);
                }
                i = run_end;
            }
        }

        gfx::size measure_carousel_view(ui::node& cv, double avail_w, double avail_h)
        {
            double max_w = 0.0;
            double max_h = 0.0;
            bool any = false;
            for (const auto& c : cv.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                any = true;
                const gfx::size csz = measure(*c, avail_w, avail_h);
                max_w = std::max(max_w, csz.width);
                max_h = std::max(max_h, csz.height);
            }
            if (!any)
            {
                return {std::isfinite(avail_w) ? std::max(0.0, avail_w) : 0.0,
                        std::isfinite(avail_h) ? std::max(0.0, avail_h) : 0.0};
            }
            return {std::isfinite(avail_w) ? std::max(0.0, avail_w) : max_w,
                    std::isfinite(avail_h) ? std::max(0.0, avail_h) : max_h};
        }

        void arrange_carousel_view(ui::node& cv, gfx::rect content_box)
        {
            std::vector<ui::node*> vis;
            vis.reserve(cv.children().size());
            for (const auto& c : cv.children())
            {
                if (c && c->is_visible())
                {
                    vis.push_back(c.get());
                }
            }
            if (vis.empty())
            {
                return;
            }
            if (vis[0]->get<core::collection_child_role>(core::prop_id::child_role) ==
                core::collection_child_role::empty_view)
            {
                arrange(*vis[0], align_child(content_box, *vis[0]));
                return;
            }
            const auto max_pos = static_cast<std::int32_t>(vis.size()) - 1;
            const std::int32_t pos = std::clamp<std::int32_t>(cv.get<std::int32_t>(core::prop_id::position), 0, max_pos);
            for (std::size_t i = 0; i < vis.size(); ++i)
            {
                const double offset_x = static_cast<double>(static_cast<std::ptrdiff_t>(i) - pos) * content_box.width;
                arrange(*vis[i],
                        align_child({content_box.x + offset_x, content_box.y, content_box.width, content_box.height},
                                    *vis[i]));
            }
        }

        struct flex_item_info
        {
            ui::node* node{};
            std::size_t orig_index{0};
            std::int32_t order{0};
            double basis_px{0.0};
            double grow{0.0};
            double shrink{1.0};
            gfx::size natural{};
        };

        std::vector<flex_item_info> collect_flex_items(ui::node& flex, double avail_w, double avail_h, bool is_row)
        {
            std::vector<flex_item_info> items;
            const double main_cap = is_row ? avail_w : avail_h;
            std::size_t idx = 0;
            for (const auto& c : flex.children())
            {
                if (!c || !c->is_visible())
                {
                    ++idx;
                    continue;
                }
                flex_item_info info;
                info.node = c.get();
                info.orig_index = idx++;
                info.order = c->get<std::int32_t>(core::prop_id::flex_order);
                info.grow = std::max(0.0, c->get<double>(core::prop_id::flex_grow));
                info.shrink = std::max(0.0, c->get<double>(core::prop_id::flex_shrink));
                const auto basis = c->get<core::flex_basis>(core::prop_id::flex_basis_prop);
                info.natural = is_row ? measure(*c, k_inf, avail_h) : measure(*c, avail_w, k_inf);
                if (!basis.is_auto)
                {
                    if (basis.is_relative)
                    {
                        info.basis_px = std::isfinite(main_cap) ? (basis.value * main_cap)
                                                                : (is_row ? info.natural.width : info.natural.height);
                    }
                    else
                    {
                        info.basis_px = basis.value;
                    }
                }
                else
                {
                    info.basis_px = is_row ? info.natural.width : info.natural.height;
                }
                items.push_back(info);
            }
            std::ranges::stable_sort(items, [](const flex_item_info& a, const flex_item_info& b) {
                if (a.order != b.order)
                {
                    return a.order < b.order;
                }
                return a.orig_index < b.orig_index;
            });
            return items;
        }

        gfx::size measure_flex(ui::node& flex, double avail_w, double avail_h)
        {
            const auto dir = flex.get<core::flex_direction>(core::prop_id::flex_direction_prop);
            const bool is_row = (dir == core::flex_direction::row || dir == core::flex_direction::row_reverse);
            auto items = collect_flex_items(flex, avail_w, avail_h, is_row);
            double total_main = 0.0;
            double max_cross = 0.0;
            for (const auto& item : items)
            {
                total_main += item.basis_px;
                max_cross = std::max(max_cross, is_row ? item.natural.height : item.natural.width);
            }
            if (is_row)
            {
                const double w = std::isfinite(avail_w) ? avail_w : total_main;
                return {w, max_cross};
            }
            const double h = std::isfinite(avail_h) ? avail_h : total_main;
            return {max_cross, h};
        }

        void arrange_flex(ui::node& flex, gfx::rect content_box)
        {
            const auto dir = flex.get<core::flex_direction>(core::prop_id::flex_direction_prop);
            const bool is_row = (dir == core::flex_direction::row || dir == core::flex_direction::row_reverse);
            const bool is_reverse =
                (dir == core::flex_direction::row_reverse || dir == core::flex_direction::column_reverse);

            auto items = collect_flex_items(flex, content_box.width, content_box.height, is_row);
            const double main_avail = is_row ? content_box.width : content_box.height;
            double sum_basis = 0.0;
            double sum_grow = 0.0;
            double sum_shrink = 0.0;
            for (const auto& item : items)
            {
                sum_basis += item.basis_px;
                sum_grow += item.grow;
                sum_shrink += item.shrink;
            }
            const double free_space = main_avail - sum_basis;
            std::vector<double> final_main(items.size(), 0.0);
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                double m = items[i].basis_px;
                if (free_space > 0.0 && sum_grow > 0.0)
                {
                    m += free_space * (items[i].grow / sum_grow);
                }
                else if (free_space < 0.0 && sum_shrink > 0.0)
                {
                    m = std::max(0.0, m + free_space * (items[i].shrink / sum_shrink));
                }
                final_main[i] = std::max(0.0, m);
                // Re-measure with final main allocation when explicit basis/grow changed it
                if (is_row)
                {
                    (void)measure(*items[i].node, final_main[i], content_box.height);
                }
                else
                {
                    (void)measure(*items[i].node, content_box.width, final_main[i]);
                }
            }

            if (is_reverse)
            {
                double cursor = is_row ? (content_box.x + content_box.width) : (content_box.y + content_box.height);
                for (std::size_t i = 0; i < items.size(); ++i)
                {
                    cursor -= final_main[i];
                    const gfx::rect slot = is_row ? gfx::rect{cursor, content_box.y, final_main[i], content_box.height}
                                                  : gfx::rect{content_box.x, cursor, content_box.width, final_main[i]};
                    arrange(*items[i].node, slot);
                }
            }
            else
            {
                double cursor = is_row ? content_box.x : content_box.y;
                for (std::size_t i = 0; i < items.size(); ++i)
                {
                    const gfx::rect slot = is_row ? gfx::rect{cursor, content_box.y, final_main[i], content_box.height}
                                                  : gfx::rect{content_box.x, cursor, content_box.width, final_main[i]};
                    arrange(*items[i].node, slot);
                    cursor += final_main[i];
                }
            }
        }

        gfx::size measure_absolute(ui::node& abs, double avail_w, double avail_h)
        {
            double max_w = 0.0;
            double max_h = 0.0;
            for (const auto& c : abs.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const auto b = c->get<gfx::rect>(core::prop_id::absolute_bounds);
                const std::uint8_t flags = c->get<core::absolute_layout_flags>(core::prop_id::absolute_flags).bits;
                const bool w_prop = (flags & 4U) != 0U;
                const bool h_prop = (flags & 8U) != 0U;
                const double w_cap = (b.width >= 0.0) ? ((w_prop && std::isfinite(avail_w)) ? b.width * avail_w : b.width)
                                                      : avail_w;
                const double h_cap = (b.height >= 0.0) ? ((h_prop && std::isfinite(avail_h)) ? b.height * avail_h : b.height)
                                                       : avail_h;
                const gfx::size csz = measure(*c, w_cap, h_cap);
                const double w = (b.width >= 0.0 && !w_prop) ? b.width : csz.width;
                const double h = (b.height >= 0.0 && !h_prop) ? b.height : csz.height;
                const double x = ((flags & 1U) == 0U) ? b.x : 0.0;
                const double y = ((flags & 2U) == 0U) ? b.y : 0.0;
                max_w = std::max(max_w, x + w);
                max_h = std::max(max_h, y + h);
            }
            return {std::isfinite(avail_w) ? avail_w : max_w, std::isfinite(avail_h) ? avail_h : max_h};
        }

        void arrange_absolute(ui::node& abs, gfx::rect content_box)
        {
            for (const auto& c : abs.children())
            {
                if (!c || !c->is_visible())
                {
                    continue;
                }
                const auto b = c->get<gfx::rect>(core::prop_id::absolute_bounds);
                const std::uint8_t flags = c->get<core::absolute_layout_flags>(core::prop_id::absolute_flags).bits;
                const bool x_prop = (flags & 1U) != 0U;
                const bool y_prop = (flags & 2U) != 0U;
                const bool w_prop = (flags & 4U) != 0U;
                const bool h_prop = (flags & 8U) != 0U;

                const double w_cap = (b.width >= 0.0) ? (w_prop ? b.width * content_box.width : b.width)
                                                      : content_box.width;
                const double h_cap = (b.height >= 0.0) ? (h_prop ? b.height * content_box.height : b.height)
                                                       : content_box.height;
                const gfx::size csz = measure(*c, w_cap, h_cap);

                const double final_w = (b.width >= 0.0) ? w_cap : csz.width;
                const double final_h = (b.height >= 0.0) ? h_cap : csz.height;
                const double x = x_prop ? (content_box.width - final_w) * b.x : b.x;
                const double y = y_prop ? (content_box.height - final_h) * b.y : b.y;
                arrange(*c, {content_box.x + x, content_box.y + y, std::max(0.0, final_w), std::max(0.0, final_h)});
            }
        }
    } // namespace

    gfx::size measure(ui::node& root, double width_constraint, double height_constraint)
    {
        if (!root.is_visible())
        {
            root.set_desired_size({0.0, 0.0});
            root.mark_measure_valid();
            return {0.0, 0.0};
        }

        width_constraint = sanitize_constraint(width_constraint);
        height_constraint = sanitize_constraint(height_constraint);

        const gfx::thickness margin = root.margin();
        const gfx::thickness pad = effective_padding(root);
        const double w_req = root.get<double>(core::prop_id::width_request);
        const double h_req = root.get<double>(core::prop_id::height_request);
        const double min_w = root.get<double>(core::prop_id::minimum_width_request);
        const double min_h = root.get<double>(core::prop_id::minimum_height_request);
        const double max_w = root.get<double>(core::prop_id::maximum_width_request);
        const double max_h = root.get<double>(core::prop_id::maximum_height_request);

        const double inner_w_cap =
            std::isfinite(width_constraint) ? std::max(0.0, width_constraint - margin.horizontal()) : k_inf;
        const double inner_h_cap =
            std::isfinite(height_constraint) ? std::max(0.0, height_constraint - margin.vertical()) : k_inf;

        double target_w = (w_req >= 0.0) ? std::min(w_req, inner_w_cap) : inner_w_cap;
        double target_h = (h_req >= 0.0) ? std::min(h_req, inner_h_cap) : inner_h_cap;
        if (std::isfinite(max_w) && max_w >= 0.0)
        {
            target_w = std::min(target_w, max_w);
        }
        if (std::isfinite(max_h) && max_h >= 0.0)
        {
            target_h = std::min(target_h, max_h);
        }
        const double content_w_cap = std::isfinite(target_w) ? std::max(0.0, target_w - pad.horizontal()) : k_inf;
        const double content_h_cap = std::isfinite(target_h) ? std::max(0.0, target_h - pad.vertical()) : k_inf;

        gfx::size content_sz{0.0, 0.0};
        switch (root.kind())
        {
            case core::control_kind::vertical_stack_layout:
                content_sz = measure_stack(root, content_w_cap, content_h_cap, false);
                break;
            case core::control_kind::horizontal_stack_layout:
                content_sz = measure_stack(root, content_w_cap, content_h_cap, true);
                break;
            case core::control_kind::stack_layout:
            {
                const auto orient = root.get<core::layout_orientation>(core::prop_id::orientation);
                content_sz = measure_stack(root, content_w_cap, content_h_cap,
                                           orient == core::layout_orientation::horizontal);
                break;
            }
            case core::control_kind::grid:
                content_sz = measure_grid(root, content_w_cap, content_h_cap);
                break;
            case core::control_kind::flex_layout:
                content_sz = measure_flex(root, content_w_cap, content_h_cap);
                break;
            case core::control_kind::absolute_layout:
                content_sz = measure_absolute(root, content_w_cap, content_h_cap);
                break;
            case core::control_kind::scroll_view:
            {
                const auto orient = root.get<core::layout_orientation>(core::prop_id::orientation);
                const double cw = (orient == core::layout_orientation::horizontal ||
                                   orient == core::layout_orientation::both)
                                      ? k_inf
                                      : content_w_cap;
                const double ch_cap = (orient == core::layout_orientation::vertical ||
                                       orient == core::layout_orientation::both)
                                          ? k_inf
                                          : content_h_cap;
                for (const auto& c : root.children())
                {
                    if (!c || !c->is_visible())
                    {
                        continue;
                    }
                    const gfx::size csz = measure(*c, cw, ch_cap);
                    content_sz.width = std::max(content_sz.width, csz.width);
                    content_sz.height = std::max(content_sz.height, csz.height);
                }
                break;
            }
            case core::control_kind::window:
            case core::control_kind::content_page:
            case core::control_kind::navigation_page:
            case core::control_kind::border:
            case core::control_kind::frame:
            case core::control_kind::content_view:
            case core::control_kind::refresh_view:
            case core::control_kind::swipe_view:
            {
                const bool ignore_margin =
                    (root.kind() == core::control_kind::swipe_view && root.peer() != nullptr &&
                     root.peer()->swipe_view_ignores_content_margin());
                for (const auto& c : root.children())
                {
                    if (!c || !c->is_visible())
                    {
                        continue;
                    }
                    const gfx::size csz = measure(*c, content_w_cap, content_h_cap);
                    const double mw = ignore_margin ? std::max(0.0, csz.width - c->margin().horizontal()) : csz.width;
                    const double mh = ignore_margin ? std::max(0.0, csz.height - c->margin().vertical()) : csz.height;
                    content_sz.width = std::max(content_sz.width, mw);
                    content_sz.height = std::max(content_sz.height, mh);
                }
                if (root.kind() == core::control_kind::swipe_view && root.peer() != nullptr)
                {
                    content_sz.height = std::max(content_sz.height, root.peer()->swipe_view_min_height());
                }
                break;
            }
            case core::control_kind::table_view:
                content_sz = measure_stack(root, content_w_cap, k_inf, false);
                break;
            case core::control_kind::table_section:
                content_sz = measure_stack(root, content_w_cap, content_h_cap, false);
                break;
            case core::control_kind::collection_view:
                content_sz = measure_collection_view(root, content_w_cap, content_h_cap);
                break;
            case core::control_kind::carousel_view:
                content_sz = measure_carousel_view(root, content_w_cap, content_h_cap);
                break;
            case core::control_kind::view_cell:
            {
                for (const auto& c : root.children())
                {
                    if (!c || !c->is_visible())
                    {
                        continue;
                    }
                    const gfx::size csz = measure(*c, content_w_cap, content_h_cap);
                    content_sz.width = std::max(content_sz.width, csz.width);
                    content_sz.height = std::max(content_sz.height, csz.height);
                }
                if (content_sz.height == 0.0)
                {
                    content_sz.height = 36.0;
                }
                break;
            }
            case core::control_kind::ellipse:
            case core::control_kind::rectangle:
                content_sz = {0.0, 0.0};
                break;
            case core::control_kind::line:
            {
                const double st = std::max(0.0, root.get<double>(core::prop_id::stroke_thickness));
                const double x1 = root.get<double>(core::prop_id::x1);
                const double y1 = root.get<double>(core::prop_id::y1);
                const double x2 = root.get<double>(core::prop_id::x2);
                const double y2 = root.get<double>(core::prop_id::y2);
                content_sz = {std::max({0.0, x1, x2}) + st, std::max({0.0, y1, y2}) + st};
                break;
            }
            case core::control_kind::polygon:
            case core::control_kind::polyline:
            {
                const double st = std::max(0.0, root.get<double>(core::prop_id::stroke_thickness));
                const auto& pts = root.get<core::point_list>(core::prop_id::points);
                double mx = 0.0;
                double my = 0.0;
                for (const auto& pt : pts)
                {
                    mx = std::max(mx, pt.x);
                    my = std::max(my, pt.y);
                }
                content_sz = {pts.empty() ? 0.0 : (mx + st), pts.empty() ? 0.0 : (my + st)};
                break;
            }
            case core::control_kind::path_shape:
            {
                const double st = std::max(0.0, root.get<double>(core::prop_id::stroke_thickness));
                if (const auto p = gfx::path::try_parse_svg(root.get<std::string>(core::prop_id::path_data)))
                {
                    const gfx::rect b = p->bounds();
                    content_sz = {std::max(0.0, b.x + b.width) + st,
                                  std::max(0.0, b.y + b.height) + st};
                }
                break;
            }
            case core::control_kind::box_view:
                content_sz = {40.0, 40.0};
                break;
            case core::control_kind::content_presenter:
                content_sz = {0.0, 0.0};
                break;
            case core::control_kind::radio_button:
            {
                if (!root.children().empty())
                {
                    for (const auto& c : root.children())
                    {
                        if (!c || !c->is_visible())
                        {
                            continue;
                        }
                        const gfx::size csz = measure(*c, content_w_cap, content_h_cap);
                        content_sz.width = std::max(content_sz.width, csz.width);
                        content_sz.height = std::max(content_sz.height, csz.height);
                    }
                    break;
                }
                if (auto* p = root.peer())
                {
                    content_sz = p->measure(target_w, target_h);
                }
                else
                {
                    const auto& ctxt = root.get<std::string>(core::prop_id::content_text);
                    content_sz = {std::max(100.0, static_cast<double>(ctxt.size()) * 7.5 + 32.0), 26.0};
                }
                break;
            }
            case core::control_kind::label:
            case core::control_kind::button:
            case core::control_kind::entry:
            case core::control_kind::slider:
            case core::control_kind::switch_control:
            case core::control_kind::check_box:
            case core::control_kind::stepper:
            case core::control_kind::progress_bar:
            case core::control_kind::activity_indicator:
            case core::control_kind::editor:
            case core::control_kind::search_bar:
            case core::control_kind::picker:
            case core::control_kind::date_picker:
            case core::control_kind::time_picker:
            case core::control_kind::image:
            case core::control_kind::image_button:
            case core::control_kind::count_:
            default:
            {
                if (auto* p = root.peer())
                {
                    content_sz = p->measure(target_w, target_h);
                }
                else
                {
                    // Pure headless leaf fallback
                    const std::string& txt = root.text();
                    const double fs = std::max(1.0, root.get<double>(core::prop_id::font_size));
                    const double char_w = fs * 0.55;
                    double natural_w = static_cast<double>(txt.size()) * char_w;
                    double natural_h = fs * 1.4;
                    switch (root.kind())
                    {
                        case core::control_kind::button:
                            natural_w += 24.0;
                            natural_h = std::max(natural_h + 16.0, 40.0);
                            break;
                        case core::control_kind::entry:
                        case core::control_kind::editor:
                            natural_w = std::max(natural_w + 16.0, 120.0);
                            natural_h = std::max(natural_h + 14.0, 38.0);
                            break;
                        case core::control_kind::search_bar:
                            natural_w = std::max(natural_w + 48.0, 140.0);
                            natural_h = 38.0;
                            break;
                        case core::control_kind::slider:
                            natural_w = 160.0;
                            natural_h = 28.0;
                            break;
                        case core::control_kind::switch_control:
                            natural_w = 51.0;
                            natural_h = 31.0;
                            break;
                        case core::control_kind::check_box:
                            natural_w = 22.0;
                            natural_h = 22.0;
                            break;
                        case core::control_kind::stepper:
                            natural_w = 94.0;
                            natural_h = 32.0;
                            break;
                        case core::control_kind::progress_bar:
                            natural_w = 160.0;
                            natural_h = 4.0;
                            break;
                        case core::control_kind::activity_indicator:
                            natural_w = 20.0;
                            natural_h = 20.0;
                            break;
                        case core::control_kind::picker:
                        case core::control_kind::date_picker:
                        case core::control_kind::time_picker:
                            natural_w = 120.0;
                            natural_h = 34.0;
                            break;
                        case core::control_kind::image:
                        case core::control_kind::image_button:
                            natural_w = 40.0;
                            natural_h = 40.0;
                            break;
                        case core::control_kind::indicator_view:
                        {
                            const auto cnt = root.get<std::int32_t>(core::prop_id::count_prop);
                            const auto max_vis = root.get<std::int32_t>(core::prop_id::maximum_visible);
                            const bool hide_s = root.get<bool>(core::prop_id::hide_single);
                            const auto vis = (cnt <= 0 || (hide_s && cnt == 1)) ? 0 : std::min(cnt, max_vis);
                            const double sz = std::max(1.0, root.get<double>(core::prop_id::indicator_size));
                            natural_w = (vis == 0) ? 0.0 : static_cast<double>(vis) * (sz + 6.0);
                            natural_h = (vis == 0) ? 0.0 : (sz + 8.0);
                            break;
                        }
                        case core::control_kind::web_view:
                        case core::control_kind::hybrid_web_view:
                            natural_w = 300.0;
                            natural_h = 200.0;
                            break;
                        case core::control_kind::text_cell:
                            natural_w = 200.0;
                            natural_h = root.get<std::string>(core::prop_id::detail).empty() ? 44.0 : 54.0;
                            break;
                        case core::control_kind::entry_cell:
                        case core::control_kind::switch_cell:
                            natural_w = 200.0;
                            natural_h = 44.0;
                            break;
                        default:
                            break;
                    }
                    content_sz = {natural_w, natural_h};
                }
                break;
            }
        }

        const bool native_button_pad_included =
            (root.peer() != nullptr &&
             (root.kind() == core::control_kind::button || root.kind() == core::control_kind::image_button));
        double desired_w = native_button_pad_included ? content_sz.width : (content_sz.width + pad.horizontal());
        double desired_h = native_button_pad_included ? content_sz.height : (content_sz.height + pad.vertical());
        if (w_req >= 0.0)
        {
            desired_w = w_req;
        }
        if (h_req >= 0.0)
        {
            desired_h = h_req;
        }
        if (min_w >= 0.0)
        {
            desired_w = std::max(desired_w, min_w);
        }
        if (min_h >= 0.0)
        {
            desired_h = std::max(desired_h, min_h);
        }
        if (root.kind() == core::control_kind::activity_indicator && root.context() != nullptr &&
            root.context()->activity_indicator_min_size > 0.0)
        {
            const double ai_min = root.context()->activity_indicator_min_size;
            desired_w = std::max(desired_w, ai_min);
            desired_h = std::max(desired_h, ai_min);
        }
        if (root.kind() == core::control_kind::check_box && root.context() != nullptr &&
            root.context()->check_box_min_width > 0.0)
        {
            desired_w = std::max(desired_w, root.context()->check_box_min_width);
        }
        if (std::isfinite(max_w) && max_w >= 0.0)
        {
            desired_w = std::min(desired_w, max_w);
        }
        if (std::isfinite(max_h) && max_h >= 0.0)
        {
            desired_h = std::min(desired_h, max_h);
        }
        const bool is_auto_sized_shape =
            (root.kind() == core::control_kind::line || root.kind() == core::control_kind::polygon ||
             root.kind() == core::control_kind::polyline || root.kind() == core::control_kind::path_shape) &&
            (w_req < 0.0 || h_req < 0.0);
        const bool leaf_unclamped =
            !is_layout_container(root.kind()) || root.kind() == core::control_kind::border ||
            root.kind() == core::control_kind::grid;
        double total_w =
            (leaf_unclamped && std::isfinite(w_req) && w_req >= 0.0)
                ? (desired_w + margin.horizontal())
                : resolve_length(width_constraint, desired_w + margin.horizontal(), 0.0);
        double total_h =
            (leaf_unclamped && std::isfinite(h_req) && h_req >= 0.0)
                ? (desired_h + margin.vertical())
                : resolve_length(height_constraint, desired_h + margin.vertical(), 0.0);
        if (!is_auto_sized_shape && root.context() != nullptr && root.context()->measure_pixel_scale > 0.0)
        {
            const double px_scale = root.context()->measure_pixel_scale;
            if (total_w > margin.horizontal())
            {
                total_w = snap_pixel_ceil(total_w - margin.horizontal(), px_scale) + margin.horizontal();
            }
            if (total_h > margin.vertical())
            {
                total_h = snap_pixel_ceil(total_h - margin.vertical(), px_scale) + margin.vertical();
            }
        }
        const gfx::size total{total_w, total_h};
        root.set_desired_size(total);
        root.mark_measure_valid();
        return total;
    }

    void arrange(ui::node& root, gfx::rect bounds)
    {
        if (!root.is_visible())
        {
            root.set_frame({bounds.x, bounds.y, 0.0, 0.0});
            return;
        }
        const gfx::rect margined = inset_rect(bounds, root.margin());
        root.set_frame(margined);
        gfx::rect content_frame = margined;
        if (auto* p = root.peer())
        {
            gfx::rect peer_rect = margined;
            if (const auto* parent = root.parent())
            {
                peer_rect.x -= parent->frame().x;
                peer_rect.y -= parent->frame().y;
            }
            p->arrange(peer_rect);
            if (is_layout_container(root.kind()) && root.kind() != core::control_kind::scroll_view &&
                root.context() != nullptr && root.context()->measure_pixel_scale > 0.0)
            {
                const double s = root.context()->measure_pixel_scale;
                const double px_l = std::ceil(peer_rect.x * s - 1e-3);
                const double px_t = std::ceil(peer_rect.y * s - 1e-3);
                const double px_r = std::ceil((peer_rect.x + peer_rect.width) * s - 1e-3);
                const double px_b = std::ceil((peer_rect.y + peer_rect.height) * s - 1e-3);
                content_frame = {margined.x, margined.y, std::max(0.0, px_r - px_l) / s,
                                 std::max(0.0, px_b - px_t) / s};
                root.set_frame(content_frame);
            }
        }

        const gfx::rect content_box = inset_rect(content_frame, effective_padding(root));
        switch (root.kind())
        {
            case core::control_kind::vertical_stack_layout:
                arrange_stack(root, content_box, false, false);
                break;
            case core::control_kind::horizontal_stack_layout:
                arrange_stack(root, content_box, true, false);
                break;
            case core::control_kind::stack_layout:
            {
                const auto orient = root.get<core::layout_orientation>(core::prop_id::orientation);
                arrange_stack(root, content_box, orient == core::layout_orientation::horizontal, true);
                break;
            }
            case core::control_kind::grid:
                arrange_grid(root, content_box);
                break;
            case core::control_kind::flex_layout:
                arrange_flex(root, content_box);
                break;
            case core::control_kind::absolute_layout:
                arrange_absolute(root, content_box);
                break;
            case core::control_kind::scroll_view:
            {
                const auto orient = root.get<core::layout_orientation>(core::prop_id::orientation);
                const bool scroll_h =
                    (orient == core::layout_orientation::horizontal || orient == core::layout_orientation::both);
                const bool scroll_v =
                    (orient == core::layout_orientation::vertical || orient == core::layout_orientation::both);
                for (const auto& c : root.children())
                {
                    if (!c || !c->is_visible())
                    {
                        continue;
                    }
                    const gfx::rect scroll_slot{
                        content_box.x, content_box.y,
                        scroll_h ? std::max(content_box.width, c->desired_size().width) : content_box.width,
                        scroll_v ? std::max(content_box.height, c->desired_size().height) : content_box.height};
                    arrange(*c, align_child(scroll_slot, *c));
                }
                break;
            }
            case core::control_kind::window:
            case core::control_kind::content_page:
            case core::control_kind::navigation_page:
            case core::control_kind::border:
            case core::control_kind::frame:
            case core::control_kind::content_view:
            case core::control_kind::refresh_view:
            case core::control_kind::swipe_view:
            case core::control_kind::radio_button:
            case core::control_kind::view_cell:
            {
                const bool ignore_margin =
                    (root.kind() == core::control_kind::swipe_view && root.peer() != nullptr &&
                     root.peer()->swipe_view_ignores_content_margin());
                for (const auto& c : root.children())
                {
                    if (!c || !c->is_visible())
                    {
                        continue;
                    }
                    if (ignore_margin)
                    {
                        const gfx::thickness cm = c->margin();
                        arrange(*c, {content_box.x - cm.left, content_box.y - cm.top,
                                     content_box.width + cm.horizontal(), content_box.height + cm.vertical()});
                    }
                    else
                    {
                        arrange(*c, align_child(content_box, *c));
                    }
                }
                break;
            }
            case core::control_kind::table_view:
            case core::control_kind::table_section:
                arrange_stack(root, content_box, false, false);
                break;
            case core::control_kind::collection_view:
                arrange_collection_view(root, content_box);
                break;
            case core::control_kind::carousel_view:
                arrange_carousel_view(root, content_box);
                break;
            default:
                break;
        }
    }

    void layout_subtree(ui::node& root, gfx::rect viewport)
    {
        (void)measure(root, viewport.width, viewport.height);
        arrange(root, viewport);
    }
} // namespace natui::layout
