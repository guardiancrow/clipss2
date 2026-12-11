#include "platform/windows/window_client_area.h"
#include "audit/audit_policy.h"

#include <dwmapi.h>
#include <limits>
#include <tuple>
#if CLIPSS2_AUDIT_FEATURES
#include <iostream>
#include <winrt/base.h>
#endif

namespace clipss2::platform::windows
{
namespace
{
PixelRectangle pixels(const RECT& r) noexcept { return {r.left, r.top, r.right, r.bottom}; }

BOOL CALLBACK collect_display(HMONITOR monitor, HDC, LPRECT, LPARAM state) noexcept
{
    auto& displays = *reinterpret_cast<std::vector<PixelRectangle>*>(state);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info) || !positive_pixels(pixels(info.rcMonitor))) return FALSE;
    try { displays.push_back(pixels(info.rcMonitor)); }
    catch (...) { return FALSE; }
    return TRUE;
}

bool read_style(HWND hwnd, int index, LONG_PTR& value) noexcept
{
    SetLastError(ERROR_SUCCESS);
    value = GetWindowLongPtrW(hwnd, index);
    return value != 0 || GetLastError() == ERROR_SUCCESS;
}

UINT measure_monitor_dpi(HMONITOR monitor, const PixelRectangle& dwm) noexcept
{
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return 0;
    const auto display = pixels(info.rcMonitor);
    if (!contains_pixels(display, dwm)) return 0;
    // GetDpiForWindow on a non-per-monitor target returns its own DPI. A
    // hidden PMv2 window on the same display observes the effective monitor DPI.
    const HWND observer = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
        static_cast<int>(display.left + display.width() / 2), static_cast<int>(display.top + display.height() / 2),
        1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!observer) return 0;
    const UINT dpi = MonitorFromWindow(observer, MONITOR_DEFAULTTONULL) == monitor &&
        AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(observer), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ?
        GetDpiForWindow(observer) : 0;
    return DestroyWindow(observer) ? dpi : 0;
}

bool matches_native_client_size(HWND hwnd, DPI_AWARENESS_CONTEXT target, const PixelRectangle& physical) noexcept
{
    // Validate the independently observed 2x size without deriving crop coordinates from it.
    const auto previous = SetThreadDpiAwarenessContext(target);
    if (!previous) return false;
    RECT logical{};
    const bool measured = GetClientRect(hwnd, &logical) != FALSE;
    const auto restored = SetThreadDpiAwarenessContext(previous);
    return restored && measured && matches_doubled_client_size(pixels(logical), physical);
}

std::int64_t qpc_time()
{
    constexpr std::int64_t units = 10'000'000; // Windows.Foundation.TimeSpan
    LARGE_INTEGER counter{}, frequency{};
    if (!QueryPerformanceCounter(&counter) || !QueryPerformanceFrequency(&frequency) ||
        counter.QuadPart < 0 || frequency.QuadPart <= 0 ||
        frequency.QuadPart > std::numeric_limits<std::int64_t>::max() / units ||
        counter.QuadPart / frequency.QuadPart >= std::numeric_limits<std::int64_t>::max() / units)
        throw DiagnosticError("Client capture QPC unavailable.");
    return (counter.QuadPart / frequency.QuadPart) * units +
        ((counter.QuadPart % frequency.QuadPart) * units) / frequency.QuadPart;
}
}

WindowClientArea query_window_client_area(const WindowCandidate& candidate)
{
    WindowClientArea result;
    const HWND hwnd = reinterpret_cast<HWND>(candidate.hwnd_value);
    if (!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ||
        !is_window_candidate_current(candidate) || !IsWindowVisible(hwnd) || IsIconic(hwnd) ||
        GetAncestor(hwnd, GA_ROOT) != hwnd)
        return result;

    const auto context = GetWindowDpiAwarenessContext(hwnd);
    if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        result.dpi_mode = ClientAreaDpiMode::per_monitor_v2;
    else if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE))
        result.dpi_mode = ClientAreaDpiMode::per_monitor;
    else if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_SYSTEM_AWARE))
        result.dpi_mode = ClientAreaDpiMode::system_aware;
    else if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED))
        result.dpi_mode = ClientAreaDpiMode::unaware_gdi_scaled;
    else if (AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_UNAWARE))
        result.dpi_mode = ClientAreaDpiMode::unaware;
    result.dpi = GetDpiForWindow(hwnd);
    if (!qualified_window_dpi(result.dpi_mode, result.dpi) ||
        (result.dpi_mode == ClientAreaDpiMode::system_aware && result.dpi != GetDpiForSystem()))
    {
        result.status = ClientAreaStatus::unsupported_dpi;
        return result;
    }

    RECT outer{}, dwm{}, local{};
    DWORD cloaked{};
    DWORD pid{};
    result.thread = GetWindowThreadProcessId(hwnd, &pid);
    const auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
    if (result.thread == 0 || pid != candidate.process_id ||
        !read_style(hwnd, GWL_STYLE, result.style) || !read_style(hwnd, GWL_EXSTYLE, result.ex_style) ||
        !GetWindowRect(hwnd, &outer) || !GetClientRect(hwnd, &local) ||
        FAILED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || cloaked ||
        FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &dwm, sizeof(dwm))))
        return result;

    POINT mapped[2]{{local.left, local.top}, {local.right, local.bottom}};
    POINT first = mapped[0], last = mapped[1];
    SetLastError(ERROR_SUCCESS);
    if ((MapWindowPoints(hwnd, nullptr, mapped, 2) == 0 && GetLastError() != ERROR_SUCCESS) ||
        !ClientToScreen(hwnd, &first) || !ClientToScreen(hwnd, &last) ||
        !EnumDisplayMonitors(nullptr, nullptr, collect_display, reinterpret_cast<LPARAM>(&result.displays)))
        return result;

    result.client = {mapped[0].x, mapped[0].y, mapped[1].x, mapped[1].y};
    const PixelRectangle converted{std::min(first.x, last.x), std::min(first.y, last.y),
        std::max(first.x, last.x), std::max(first.y, last.y)};
    result.window = pixels(outer);
    result.dwm = pixels(dwm);
    if (!positive_pixels(result.client) || !positive_pixels(result.dwm) ||
        result.client != converted || result.client.width() != pixels(local).width() ||
        result.client.height() != pixels(local).height() ||
        !contains_pixels(result.window, result.dwm) || !contains_pixels(result.dwm, result.client) ||
        !is_window_candidate_current(candidate))
        return result;

    std::sort(result.displays.begin(), result.displays.end(), [](const auto& first, const auto& second) {
        return std::tie(first.left, first.top, first.right, first.bottom) <
            std::tie(second.left, second.top, second.right, second.bottom);
    });
    result.monitor = reinterpret_cast<std::uintptr_t>(monitor);
    result.maximized = IsZoomed(hwnd) != FALSE;
    if (needs_matching_monitor_dpi(result.dpi_mode))
        result.monitor_dpi = measure_monitor_dpi(monitor, result.dwm);
    constexpr LONG_PTR framed = WS_CAPTION | WS_THICKFRAME;
    result.status = qualify_client_area(result.dpi_mode, result.dpi, (result.ex_style & WS_EX_LAYOUTRTL) != 0,
        (result.style & framed) == framed, result.maximized, result.client, result.dwm, result.displays, result.monitor_dpi);
    if (result.status == ClientAreaStatus::available && !monitor)
        result.status = ClientAreaStatus::unavailable;
    if (result.status == ClientAreaStatus::available && result.dpi_mode == ClientAreaDpiMode::unaware &&
        result.monitor_dpi != result.dpi && !matches_native_client_size(hwnd, context, result.client))
        result.status = ClientAreaStatus::unavailable;
    return result;
}

const char* client_area_reason(ClientAreaStatus status) noexcept
{
    switch (status)
    {
    case ClientAreaStatus::available: return "available";
    case ClientAreaStatus::unsupported_dpi: return "unsupported DPI awareness or scaling";
    case ClientAreaStatus::unsupported_window: return "unsupported frame, RTL or monitor combination";
    case ClientAreaStatus::outside_displays: return "client area outside the displays";
    case ClientAreaStatus::unavailable: return "window geometry unavailable or inconsistent";
    }
    return "window geometry unavailable";
}

thread_local WindowClientAreaGuard* WindowClientAreaGuard::active_{};

WindowClientAreaGuard::WindowClientAreaGuard(const WindowCandidate& candidate) : candidate_(candidate)
{
    const HWND hwnd = reinterpret_cast<HWND>(candidate_.hwnd_value);
    DWORD pid{};
    const auto thread = GetWindowThreadProcessId(hwnd, &pid);
    if (active_ || !thread || pid != candidate_.process_id)
        throw DiagnosticError("Client capture event target unavailable.");
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE); // Create the receiving queue before registration.
    active_ = this;
    try
    {
        hooks_[0] = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_LOCATIONCHANGE,
            nullptr, notify, pid, thread, WINEVENT_OUTOFCONTEXT);
#if CLIPSS2_AUDIT_FEATURES
        wchar_t audit_mode[16]{};
        if (candidate_.class_name == L"clipss2.ClientAreaFixture" &&
            clipss2::audit::environment_variable(L"_CLIPSS2_AUDIT_CLIENT_AREA", audit_mode, 16) == 9 &&
            std::wstring_view{audit_mode, 9} == L"fail-hook")
            throw DiagnosticError("Client capture WinEvent registration failed.");
#endif
        hooks_[1] = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND,
            nullptr, notify, pid, thread, WINEVENT_OUTOFCONTEXT);
        hooks_[2] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND,
            nullptr, notify, pid, thread, WINEVENT_OUTOFCONTEXT);
        if (std::any_of(hooks_.begin(), hooks_.end(), [](const auto hook) { return hook == nullptr; }))
            throw DiagnosticError("Client capture WinEvent registration failed.");
        initial_ = query_window_client_area(candidate_);
        if (initial_.status != ClientAreaStatus::available)
            throw DiagnosticError(std::string{"Client capture unavailable: "} + client_area_reason(initial_.status));
        if (initial_.thread != thread) throw DiagnosticError("Client capture target thread changed.");
        earliest_frame_ = qpc_time();
        verify();
    }
    catch (...)
    {
        cleanup();
        throw;
    }
}

WindowClientAreaGuard::~WindowClientAreaGuard() { cleanup(); }

void WindowClientAreaGuard::cleanup() noexcept
{
    active_ = nullptr;
    for (const auto hook : hooks_)
        if (hook) UnhookWinEvent(hook);
}

void CALLBACK WindowClientAreaGuard::notify(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG object, LONG child, DWORD, DWORD)
{
    if (!active_ || reinterpret_cast<std::uintptr_t>(hwnd) != active_->candidate_.hwnd_value ||
        object != OBJID_WINDOW || child != CHILDID_SELF ||
        std::find(active_->hooks_.begin(), active_->hooks_.end(), hook) == active_->hooks_.end()) return;
    switch (event)
    {
    case EVENT_OBJECT_DESTROY:
    case EVENT_OBJECT_SHOW:
    case EVENT_OBJECT_HIDE:
    case EVENT_OBJECT_STATECHANGE:
    case EVENT_OBJECT_LOCATIONCHANGE:
    case EVENT_SYSTEM_MOVESIZESTART:
    case EVENT_SYSTEM_MOVESIZEEND:
    case EVENT_SYSTEM_MINIMIZESTART:
    case EVENT_SYSTEM_MINIMIZEEND:
        active_->changed_ = true;
        break;
    }
}

void WindowClientAreaGuard::dispatch_notifications() const
{
    MSG message{};
    for (int count = 0; count < 256; ++count)
    {
        if (changed_) throw DiagnosticError("Client capture window changed during capture.");
        if (!PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            // WinEvent delivery can occur inside PeekMessage even without a posted message.
            if (changed_) throw DiagnosticError("Client capture window changed during capture.");
            return;
        }
        if (message.message == WM_QUIT || message.message == WM_DISPLAYCHANGE)
            throw DiagnosticError("Client capture interrupted by Windows.");
        DispatchMessageW(&message);
    }
    throw DiagnosticError("Client capture message budget exceeded.");
}

void WindowClientAreaGuard::wait(HANDLE frame_ready, std::chrono::milliseconds timeout) const
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;)
    {
        dispatch_notifications();
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) break;
        const DWORD result = MsgWaitForMultipleObjectsEx(1, &frame_ready,
            static_cast<DWORD>(remaining.count()), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0) return;
        if (result == WAIT_OBJECT_0 + 1) continue;
        if (result == WAIT_TIMEOUT) break;
        throw DiagnosticError("Client capture frame wait failed.");
    }
    throw DiagnosticError("Timed out waiting for the first capture frame.");
}

void WindowClientAreaGuard::verify() const
{
    dispatch_notifications();
    if (query_window_client_area(candidate_) != initial_)
        throw DiagnosticError("Client capture window geometry, DPI or state changed.");
    dispatch_notifications();
}

PixelRectangle WindowClientAreaGuard::crop(std::int64_t frame_time, std::int32_t iw, std::int32_t ih,
    std::int32_t cw, std::int32_t ch, std::uint32_t tw, std::uint32_t th)
{
#if CLIPSS2_AUDIT_FEATURES
    wchar_t audit_mode[16]{};
    const auto length = clipss2::audit::environment_variable(L"_CLIPSS2_AUDIT_CLIENT_AREA", audit_mode, 16);
    const std::wstring_view mode{audit_mode, length < 16 ? length : 0};
    if (candidate_.class_name == L"clipss2.ClientAreaFixture" &&
        (mode == L"hold-frame" || mode == L"hold-delayed"))
    {
        // The external fixture changes its state while this WGC frame is held.
        const auto name = L"Local\\clipss2-client-area-fixture-" + std::to_wstring(candidate_.process_id);
        winrt::handle armed{OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str())};
        winrt::handle unused_frame{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        if (!armed || !unused_frame || !SetEvent(armed.get()))
            throw DiagnosticError("Client capture audit handshake failed.");
        const auto hold = mode == L"hold-delayed" ? std::chrono::milliseconds{120} : std::chrono::milliseconds{};
        if (hold.count()) Sleep(static_cast<DWORD>(hold.count()));
        wait(unused_frame.get(), std::chrono::seconds{2} - hold);
    }
#endif
    verify();
    if (frame_time <= earliest_frame_)
        throw DiagnosticError("Client capture frame precedes the geometry observation.");
    frame_time_ = frame_time;
    const auto crop = client_frame_crop(initial_.window, initial_.dwm, initial_.client, iw, ih, cw, ch, tw, th);
#if CLIPSS2_AUDIT_FEATURES
    wchar_t trace[2]{};
    if (candidate_.class_name == L"clipss2.ClientAreaFixture" &&
        clipss2::audit::environment_variable(L"_CLIPSS2_AUDIT_CLIENT_GEOMETRY", trace, 2) == 1 && trace[0] == L'1')
    {
        const auto print = [](const char* name, const PixelRectangle& rect) {
            std::cout << name << "=[" << rect.left << ',' << rect.top << ',' << rect.right << ',' << rect.bottom << ')';
        };
        std::cout << "Client geometry audit: worker_pm_v2=" << !!AreDpiAwarenessContextsEqual(
            GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
            << " dpi=" << initial_.dpi << " item=" << iw << 'x' << ih
            << " content=" << cw << 'x' << ch << " texture=" << tw << 'x' << th;
        print(" window", initial_.window);
        print(" dwm", initial_.dwm);
        print(" physical_client", initial_.client);
        print(" gpu_crop", crop);
        std::cout << '\n';
    }
#endif
    return crop;
}

void WindowClientAreaGuard::verify_before_output() const
{
    verify();
    if (frame_time_ <= earliest_frame_ || frame_time_ > qpc_time())
        throw DiagnosticError("Client capture frame timestamp is inconsistent.");
}
}
