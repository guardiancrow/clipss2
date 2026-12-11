#pragma once

#include "platform/windows/window_candidates.h"
#include "platform/windows/window_client_geometry.h"

#include <Windows.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace clipss2::platform::windows
{
struct WindowClientArea
{
    ClientAreaStatus status{ClientAreaStatus::unavailable};
    PixelRectangle window, dwm, client;
    std::vector<PixelRectangle> displays;
    std::uintptr_t monitor{};
    DWORD thread{};
    LONG_PTR style{}, ex_style{};
    ClientAreaDpiMode dpi_mode{};
    UINT dpi{}, monitor_dpi{};
    bool maximized{};
    bool operator==(const WindowClientArea&) const = default;
};

[[nodiscard]] WindowClientArea query_window_client_area(const WindowCandidate& candidate);
[[nodiscard]] const char* client_area_reason(ClientAreaStatus status) noexcept;

// Lives on the capture thread for one Window client-area request. The selector
// uses the same geometry query without installing an event hook.
class WindowClientAreaGuard final
{
public:
    explicit WindowClientAreaGuard(const WindowCandidate& candidate);
    ~WindowClientAreaGuard();
    WindowClientAreaGuard(const WindowClientAreaGuard&) = delete;
    WindowClientAreaGuard& operator=(const WindowClientAreaGuard&) = delete;

    void wait(HANDLE frame_ready, std::chrono::milliseconds timeout) const;
    void verify() const;
    [[nodiscard]] PixelRectangle crop(std::int64_t frame_time, std::int32_t iw, std::int32_t ih,
        std::int32_t cw, std::int32_t ch, std::uint32_t tw, std::uint32_t th);
    void verify_before_output() const;

private:
    static void CALLBACK notify(HWINEVENTHOOK, DWORD event, HWND, LONG object, LONG child, DWORD, DWORD);
    void cleanup() noexcept;
    void dispatch_notifications() const;

    static thread_local WindowClientAreaGuard* active_;
    const WindowCandidate& candidate_;
    WindowClientArea initial_;
    std::array<HWINEVENTHOOK, 3> hooks_{};
    std::int64_t earliest_frame_{};
    std::int64_t frame_time_{};
    bool changed_{};
};
}
