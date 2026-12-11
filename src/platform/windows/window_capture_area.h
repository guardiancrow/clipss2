#pragma once

#include <stdexcept>
#include <string_view>

namespace clipss2::platform::windows
{
enum class WindowCaptureArea { entire_window, client_area_only };

[[nodiscard]] inline const char* window_capture_area_token(WindowCaptureArea area)
{
    switch (area)
    {
    case WindowCaptureArea::entire_window: return "entire-window";
    case WindowCaptureArea::client_area_only: return "client-area-only";
    }
    throw std::invalid_argument("Invalid window capture area.");
}

[[nodiscard]] inline WindowCaptureArea parse_window_capture_area(std::string_view token)
{
    if (token == "entire-window") return WindowCaptureArea::entire_window;
    if (token == "client-area-only") return WindowCaptureArea::client_area_only;
    throw std::invalid_argument("Invalid window capture area token.");
}

inline bool toggle_window_capture_area(WindowCaptureArea& area, bool gesture_active,
    bool repeated, bool modified) noexcept
{
    if (gesture_active || repeated || modified) return false;
    area = area == WindowCaptureArea::entire_window ?
        WindowCaptureArea::client_area_only : WindowCaptureArea::entire_window;
    return true;
}
}
