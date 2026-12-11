#pragma once

#include "platform/windows/frame_geometry.h"

#include <algorithm>
#include <span>
#include <vector>

namespace clipss2::platform::windows
{
enum class ClientAreaDpiMode { other, per_monitor, per_monitor_v2, system_aware, unaware, unaware_gdi_scaled };
enum class ClientAreaStatus { available, unsupported_dpi, unsupported_window, outside_displays, unavailable };

[[nodiscard]] inline bool needs_matching_monitor_dpi(ClientAreaDpiMode mode) noexcept
{
    return mode == ClientAreaDpiMode::system_aware || mode == ClientAreaDpiMode::unaware ||
        mode == ClientAreaDpiMode::unaware_gdi_scaled;
}

[[nodiscard]] inline bool qualified_window_dpi(ClientAreaDpiMode mode, unsigned dpi) noexcept
{
    switch (mode)
    {
    case ClientAreaDpiMode::per_monitor:
    case ClientAreaDpiMode::per_monitor_v2: return dpi == 96 || dpi == 192;
    case ClientAreaDpiMode::system_aware: return dpi == 192;
    case ClientAreaDpiMode::unaware:
    case ClientAreaDpiMode::unaware_gdi_scaled: return dpi == 96;
    default: return false;
    }
}

[[nodiscard]] inline bool contains_pixels(const PixelRectangle& outer, const PixelRectangle& inner) noexcept
{
    return outer.left <= inner.left && inner.right <= outer.right &&
        outer.top <= inner.top && inner.bottom <= outer.bottom;
}

[[nodiscard]] inline bool positive_pixels(const PixelRectangle& rect) noexcept
{
    return rect.width() > 0 && rect.height() > 0;
}

[[nodiscard]] inline bool matches_doubled_client_size(const PixelRectangle& logical,
    const PixelRectangle& physical) noexcept
{
    return positive_pixels(logical) && logical.width() * 2 == physical.width() &&
        logical.height() * 2 == physical.height();
}

[[nodiscard]] inline bool covered_by_displays(const PixelRectangle& client,
    std::span<const PixelRectangle> displays)
{
    if (!positive_pixels(client)) return false;
    std::vector<std::int32_t> cuts{client.top, client.bottom};
    std::vector<PixelRectangle> pieces;
    for (const auto& display : displays)
    {
        const PixelRectangle intersection{std::max(client.left, display.left),
            std::max(client.top, display.top), std::min(client.right, display.right),
            std::min(client.bottom, display.bottom)};
        if (!positive_pixels(intersection)) continue;
        pieces.push_back(intersection);
        cuts.push_back(intersection.top);
        cuts.push_back(intersection.bottom);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::sort(pieces.begin(), pieces.end(), [](const auto& a, const auto& b) { return a.left < b.left; });
    for (std::size_t i = 1; i < cuts.size(); ++i)
    {
        auto right = client.left;
        for (const auto& piece : pieces)
        {
            if (piece.top > cuts[i - 1] || piece.bottom < cuts[i]) continue;
            if (piece.left > right) break;
            right = std::max(right, piece.right);
        }
        if (right < client.right) return false;
    }
    return true;
}

[[nodiscard]] inline ClientAreaStatus qualify_client_area(ClientAreaDpiMode mode, unsigned dpi,
    bool rtl, bool ordinary_frame, bool maximized, const PixelRectangle& client,
    const PixelRectangle& visible_window, std::span<const PixelRectangle> displays,
    unsigned monitor_dpi = 0)
{
    if (!qualified_window_dpi(mode, dpi)) return ClientAreaStatus::unsupported_dpi;
    if (!positive_pixels(client)) return ClientAreaStatus::unavailable;
    if (!covered_by_displays(client, displays)) return ClientAreaStatus::outside_displays;
    if (mode != ClientAreaDpiMode::per_monitor_v2 && rtl)
        return ClientAreaStatus::unsupported_window;
    if (mode != ClientAreaDpiMode::per_monitor_v2 || rtl)
    {
        if (!ordinary_frame || maximized ||
            std::none_of(displays.begin(), displays.end(), [&](const auto& display) {
                return contains_pixels(display, visible_window);
            }))
            return ClientAreaStatus::unsupported_window;
    }
    if (needs_matching_monitor_dpi(mode))
    {
        if (client.top <= visible_window.top) return ClientAreaStatus::unsupported_window;
        if (monitor_dpi != dpi && !(mode == ClientAreaDpiMode::unaware && monitor_dpi == 192))
            return ClientAreaStatus::unsupported_dpi;
    }
    return ClientAreaStatus::available;
}

[[nodiscard]] inline PixelRectangle client_frame_crop(const PixelRectangle& window,
    const PixelRectangle& dwm, const PixelRectangle& client, std::int32_t iw, std::int32_t ih,
    std::int32_t cw, std::int32_t ch, std::uint32_t tw, std::uint32_t th)
{
    (void)window_frame_crop(cw, ch, tw, th);
    if (!positive_pixels(window) || !positive_pixels(dwm) || !positive_pixels(client) ||
        !contains_pixels(window, dwm) || !contains_pixels(dwm, client) ||
        dwm.width() != cw || dwm.height() != ch || iw != cw || ih != ch)
        throw DiagnosticError("Client capture boundaries do not match the WGC frame.");

    // Each difference is nonnegative and at most ContentSize after containment.
    // Widen before subtracting, including on displays with negative origins.
    return {static_cast<std::int32_t>(std::int64_t{client.left} - dwm.left),
        static_cast<std::int32_t>(std::int64_t{client.top} - dwm.top),
        static_cast<std::int32_t>(std::int64_t{client.right} - dwm.left),
        static_cast<std::int32_t>(std::int64_t{client.bottom} - dwm.top)};
}
}
