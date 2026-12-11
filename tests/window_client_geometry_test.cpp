#include "platform/windows/window_client_geometry.h"
#include "platform/windows/window_capture_area.h"
#include "platform/windows/readback_wait.h"

#include <array>
#include <iostream>
#include <limits>
#include <source_location>

using namespace clipss2::platform::windows;

namespace
{
void check(bool value, std::source_location where = std::source_location::current())
{
    if (!value) throw std::runtime_error("client geometry check at line " + std::to_string(where.line()));
}

template<class Action> void rejects(Action action)
{
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Invalid client crop accepted.");
}
}

int main()
{
    try
    {
        constexpr std::array displays{PixelRectangle{-40, -20, 0, 40}, PixelRectangle{0, -20, 60, 40}};
        constexpr std::array gap{PixelRectangle{-40, -20, -1, 40}, PixelRectangle{0, -20, 60, 40}};
        constexpr std::array step{PixelRectangle{-40, -20, 0, 40}, PixelRectangle{0, 0, 60, 40}};
        const PixelRectangle window{-36, -16, 37, 36}, dwm{-30, -16, 31, 35};
        const PixelRectangle client{-28, -7, 29, 34};
        check(covered_by_displays(client, displays));
        check(covered_by_displays({-20, -15, -19, -14}, displays));
        check(!covered_by_displays(client, gap) && !covered_by_displays(client, step));
        check(!covered_by_displays({-41, 0, 1, 1}, displays));
        check(!covered_by_displays({0, 0, 0, 1}, displays));

        using Mode = ClientAreaDpiMode;
        using Status = ClientAreaStatus;
        check(qualify_client_area(Mode::per_monitor_v2, 192, false, true, true, client, dwm, displays) == Status::available);
        check(qualify_client_area(Mode::per_monitor_v2, 96, false, false, false, client, dwm, displays) == Status::available);
        check(qualify_client_area(Mode::per_monitor_v2, 144, false, true, false, client, dwm, displays) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::per_monitor_v2, 120, false, true, false, client, dwm, displays) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::per_monitor, 168, false, true, false, client, dwm, displays) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::other, 96, false, true, false, client, dwm, displays) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::per_monitor_v2, 192, false, true, false, client, dwm, gap) == Status::outside_displays);
        const PixelRectangle single{-5, -5, -1, 7}, single_window{-8, -8, 0, 8};
        for (const auto mode : {Mode::per_monitor_v2, Mode::per_monitor})
        {
            const bool rtl = mode == Mode::per_monitor_v2;
            check(qualify_client_area(mode, 96, rtl, true, false, single, single_window, displays) == Status::available);
            check(qualify_client_area(mode, 96, rtl, true, true, single, single_window, displays) == Status::unsupported_window);
            check(qualify_client_area(mode, 96, rtl, false, false, single, single_window, displays) == Status::unsupported_window);
            check(qualify_client_area(mode, 96, rtl, true, false, single, dwm, displays) == Status::unsupported_window);
        }
        check(qualify_client_area(Mode::per_monitor, 192, true, true, false, single, single_window, displays) == Status::unsupported_window);
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, single, single_window, displays, 192) == Status::available);
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, single, single_window, displays, 96) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, single, single_window, displays) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::system_aware, 96, false, true, false, single, single_window, displays, 96) == Status::unsupported_dpi);
        check(qualify_client_area(Mode::system_aware, 192, true, true, false, single, single_window, displays, 192) == Status::unsupported_window);
        check(qualify_client_area(Mode::system_aware, 192, false, true, true, single, single_window, displays, 192) == Status::unsupported_window);
        check(qualify_client_area(Mode::system_aware, 192, false, false, false, single, single_window, displays, 192) == Status::unsupported_window);
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, client, dwm, displays, 192) == Status::unsupported_window);
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, client, dwm, gap, 192) == Status::outside_displays);
        for (const auto mode : {Mode::unaware, Mode::unaware_gdi_scaled})
        {
            check(qualify_client_area(mode, 96, false, true, false, single, single_window, displays, 96) == Status::available);
            check(qualify_client_area(mode, 96, false, true, false, single, single_window, displays, 192) ==
                (mode == Mode::unaware ? Status::available : Status::unsupported_dpi));
            check(qualify_client_area(mode, 96, false, true, false, single, single_window, displays, 120) == Status::unsupported_dpi);
            check(qualify_client_area(mode, 96, false, true, false, single, single_window, displays) == Status::unsupported_dpi);
            check(qualify_client_area(mode, 96, true, true, false, single, single_window, displays, 96) == Status::unsupported_window);
            check(qualify_client_area(mode, 96, false, true, true, single, single_window, displays, 96) == Status::unsupported_window);
            check(qualify_client_area(mode, 96, false, false, false, single, single_window, displays, 96) == Status::unsupported_window);
        }
        check(qualify_client_area(Mode::system_aware, 192, false, true, false, single_window, single_window,
            displays, 192) == Status::unsupported_window);
        check(matches_doubled_client_size({0, 0, 185, 113}, {-120, 40, 250, 266}));
        check(!matches_doubled_client_size({0, 0, 185, 113}, {-120, 40, 251, 266}));
        check(!matches_doubled_client_size({0, 0, 185, 113}, {-120, 40, 250, 265}));
        check(client_frame_crop(window, dwm, client, 61, 51, 61, 51, 70, 60) == PixelRectangle{2, 9, 59, 50});
        check(client_frame_crop(window, dwm, {-30, -16, -29, -15}, 61, 51, 61, 51, 61, 51) == PixelRectangle{0, 0, 1, 1});
        check(client_frame_crop(window, dwm, {30, 34, 31, 35}, 61, 51, 61, 51, 70, 60) == PixelRectangle{60, 50, 61, 51});
        rejects([&] { (void)client_frame_crop(window, dwm, client, 60, 51, 61, 51, 70, 60); });
        rejects([&] { (void)client_frame_crop(window, dwm, client, 61, 51, 61, 51, 60, 51); });
        rejects([&] { (void)client_frame_crop(window, dwm, {-31, -16, -29, -15}, 61, 51, 61, 51, 61, 51); });
        rejects([&] { (void)client_frame_crop(window, dwm, {30, 34, 32, 35}, 61, 51, 61, 51, 70, 60); });
        const auto min = std::numeric_limits<std::int32_t>::min();
        const auto max = std::numeric_limits<std::int32_t>::max();
        const PixelRectangle extreme{min, min, max, max};
        rejects([&] { (void)client_frame_crop(extreme, extreme, client, 61, 51, 61, 51, 61, 51); });
        const PixelRectangle low{min, min, min + 20, min + 30};
        check(client_frame_crop(low, low, {min + 19, min + 29, min + 20, min + 30},
            20, 30, 20, 30, 20, 30) == PixelRectangle{19, 29, 20, 30});

        auto area = WindowCaptureArea::entire_window;
        check(!toggle_window_capture_area(area, true, false, false));
        check(!toggle_window_capture_area(area, false, true, false));
        check(!toggle_window_capture_area(area, false, false, true));
        check(area == WindowCaptureArea::entire_window);
        check(toggle_window_capture_area(area, false, false, false) && area == WindowCaptureArea::client_area_only);
        check(toggle_window_capture_area(area, false, false, false) && area == WindowCaptureArea::entire_window);
        check(std::string_view(readback_timeout_diagnostic(false)).find("CopyResource completion") != std::string_view::npos);
        check(std::string_view(readback_timeout_diagnostic(true)).find("CopySubresourceRegion completion") != std::string_view::npos);
        std::cout << "Client window geometry, area key policy and readback diagnostics passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
