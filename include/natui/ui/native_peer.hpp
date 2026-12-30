#pragma once

#include <cstdint>
#include <memory>

#include "natui/core/handle_table.hpp"
#include "natui/core/schema.hpp"
#include "natui/gfx/geometry.hpp"

namespace natui::ui
{
    class node;

    /// Pure platform-agnostic interface implemented by each OS backend (Apple UIKit, Android, Windows, Linux GTK4, Headless).
    /// Zero OS headers or backend #ifdefs in natui_ui!
    class native_peer
    {
    public:
        native_peer() = default;
        virtual ~native_peer() = default;
        native_peer(const native_peer&) = delete;
        native_peer& operator=(const native_peer&) = delete;
        native_peer(native_peer&&) = delete;
        native_peer& operator=(native_peer&&) = delete;

        virtual void mount(node& owner, core::node_handle handle) = 0;
        virtual void unmount() noexcept = 0;

        /// Flushes only changed property bits (O(1) bitset test in backend).
        virtual void flush_properties(node& owner, const core::prop_dirty_mask& dirty_mask) = 0;

        /// Measures leaf control natural size under constraints.
        [[nodiscard]] virtual gfx::size measure(double width_constraint, double height_constraint) = 0;

        /// Positions native widget in parent coordinates and attaches/orders native child peers if container.
        virtual void arrange(gfx::rect bounds) = 0;

        virtual void insert_child_peer(std::size_t index, native_peer& child) = 0;
        virtual void remove_child_peer(native_peer& child) = 0;
        virtual void set_window_content_peer(native_peer* content)
        {
            (void)content;
        }
        virtual void request_relayout() {}
        [[nodiscard]] virtual double section_header_height() const noexcept
        {
            return 40.0;
        }
        [[nodiscard]] virtual double table_section_spacing() const noexcept
        {
            return 18.0;
        }
        [[nodiscard]] virtual gfx::thickness view_cell_padding() const noexcept
        {
            return {};
        }
        [[nodiscard]] virtual bool swipe_view_ignores_content_margin() const noexcept
        {
            return false;
        }
        [[nodiscard]] virtual double swipe_view_min_height() const noexcept
        {
            return 0.0;
        }
        /// Returns underlying OS widget pointer (UIView*, GtkWidget*, etc.) for direct inspection in platform tests.
        [[nodiscard]] virtual void* native_widget_handle() const noexcept
        {
            return nullptr;
        }
    };

    /// Factory provided by the active platform backend at host startup.
    class native_peer_factory
    {
    public:
        native_peer_factory() = default;
        virtual ~native_peer_factory() = default;
        native_peer_factory(const native_peer_factory&) = delete;
        native_peer_factory& operator=(const native_peer_factory&) = delete;
        native_peer_factory(native_peer_factory&&) = delete;
        native_peer_factory& operator=(native_peer_factory&&) = delete;
        [[nodiscard]] virtual std::unique_ptr<native_peer> create_peer(core::control_kind kind) = 0;
    };
} // namespace natui::ui
