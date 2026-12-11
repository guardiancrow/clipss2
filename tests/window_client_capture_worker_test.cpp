#include "codec/png/png_codec.h"
#include "platform/windows/capture_worker_client.h"
#include "platform/windows/window_client_area.h"

#include <dwmapi.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>

using namespace clipss2::platform::windows;

namespace
{
constexpr wchar_t fixture_class[] = L"clipss2.ClientAreaFixture";
constexpr UINT_PTR move_timer = 1;
constexpr std::array edge_colors{RGB(232, 21, 34), RGB(33, 222, 43), RGB(23, 41, 236), RGB(235, 171, 19)};
HANDLE armed{};
enum class FixtureChange { move, resize, move_return, dpi, destroy };
FixtureChange fixture_change{};
POINT next_monitor{};
bool changed{};
std::chrono::steady_clock::time_point changed_at;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void paint_edge(HDC dc, RECT r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

LRESULT CALLBACK fixture_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_PAINT)
    {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(hwnd, &paint);
        RECT r{};
        GetClientRect(hwnd, &r);
        paint_edge(dc, r, RGB(17, 77, 135));
        paint_edge(dc, {0, 24, 1, r.bottom - 24}, edge_colors[0]);
        paint_edge(dc, {24, 0, r.right - 24, 1}, edge_colors[1]);
        paint_edge(dc, {r.right - 1, 24, r.right, r.bottom - 24}, edge_colors[2]);
        paint_edge(dc, {24, r.bottom - 1, r.right - 24, r.bottom}, edge_colors[3]);
        EndPaint(hwnd, &paint);
        return 0;
    }
    if (msg == WM_TIMER && wparam == move_timer && armed &&
        WaitForSingleObject(armed, 0) == WAIT_OBJECT_0)
    {
        KillTimer(hwnd, move_timer);
        RECT r{}, after{};
        constexpr UINT flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
        if (GetWindowRect(hwnd, &r))
        {
            const UINT dpi = GetDpiForWindow(hwnd);
            switch (fixture_change)
            {
            case FixtureChange::move:
                changed = SetWindowPos(hwnd, nullptr, r.left + 19, r.top + 11, 0, 0, flags) != FALSE;
                break;
            case FixtureChange::resize:
                changed = SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left + 19, r.bottom - r.top + 11,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
                break;
            case FixtureChange::move_return:
                changed = SetWindowPos(hwnd, nullptr, r.left + 19, r.top + 11, 0, 0, flags) &&
                    SetWindowPos(hwnd, nullptr, r.left, r.top, 0, 0, flags) &&
                    GetWindowRect(hwnd, &after) && EqualRect(&r, &after);
                break;
            case FixtureChange::dpi:
                changed = SetWindowPos(hwnd, nullptr, next_monitor.x, next_monitor.y, 0, 0, flags) &&
                    GetDpiForWindow(hwnd) != dpi;
                break;
            case FixtureChange::destroy:
                changed = DestroyWindow(hwnd) != FALSE;
                break;
            }
        }
        changed_at = std::chrono::steady_clock::now();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

struct Fixture
{
    HWND hwnd{};
    explicit Fixture(DPI_AWARENESS_CONTEXT awareness)
    {
        const auto prior = SetThreadDpiAwarenessContext(awareness);
        check(prior != nullptr, "Cannot set fixture DPI context.");
        hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, fixture_class,
            L"Synthetic client area", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
            401, 301, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        SetThreadDpiAwarenessContext(prior);
        check(hwnd != nullptr, "Cannot create fixture window.");
        check(SetWindowPos(hwnd, HWND_TOPMOST, 80, 100, 401, 301, SWP_NOACTIVATE), "Cannot place fixture.");
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        winrt::check_hresult(DwmFlush());
    }
    ~Fixture() { if (hwnd) DestroyWindow(hwnd); }
};

struct TestDirectory
{
    std::filesystem::path path;
    TestDirectory()
    {
        const auto parent = std::filesystem::temp_directory_path();
        wchar_t name[MAX_PATH]{};
        check(GetTempFileNameW(parent.c_str(), L"caw", 0, name) != 0, "Cannot reserve synthetic output path.");
        check(DeleteFileW(name) != FALSE, "Cannot create synthetic output directory.");
        path = name;
        check(std::filesystem::create_directory(path), "Cannot create synthetic output directory.");
    }
    ~TestDirectory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

void check_pixel(const clipss2::image::CpuImage& image, unsigned x, unsigned y, COLORREF color)
{
    const auto offset = (static_cast<std::size_t>(y) * image.width + x) * 4;
    check(image.pixels[offset] == std::byte{GetRValue(color)} &&
        image.pixels[offset + 1] == std::byte{GetGValue(color)} &&
        image.pixels[offset + 2] == std::byte{GetBValue(color)} &&
        image.pixels[offset + 3] == std::byte{255}, "Cropped PNG edge or alpha differs.");
}

std::size_t output_count(const std::filesystem::path& directory)
{
    return static_cast<std::size_t>(std::distance(std::filesystem::directory_iterator{directory},
        std::filesystem::directory_iterator{}));
}

void check_client_png(const std::filesystem::path& directory, const WindowClientArea& geometry)
{
    check(output_count(directory) == 1, "Expected one cropped PNG.");
    const auto image = clipss2::codec::png::decode_rgba8_png(std::filesystem::directory_iterator{directory}->path());
    check(image.width == geometry.client.width() && image.height == geometry.client.height(), "Cropped PNG dimensions differ.");
    check_pixel(image, 0, image.height / 2, edge_colors[0]);
    check_pixel(image, image.width / 2, 0, edge_colors[1]);
    check_pixel(image, image.width - 1, image.height / 2, edge_colors[2]);
    check_pixel(image, image.width / 2, image.height - 1, edge_colors[3]);
}

struct DisplayPosition { POINT point; UINT dpi; };

std::optional<DisplayPosition> different_dpi_position(const WindowClientArea& current)
{
    for (const auto& display : current.displays)
    {
        const POINT point{display.left + 100, display.top + 110};
        if (MonitorFromPoint(point, MONITOR_DEFAULTTONULL) == reinterpret_cast<HMONITOR>(current.monitor)) continue;
        const HWND tool = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
            point.x, point.y, 48, 48, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(tool != nullptr, "Cannot measure the secondary display DPI.");
        const auto dpi = GetDpiForWindow(tool);
        DestroyWindow(tool);
        if (dpi && dpi != current.dpi) return DisplayPosition{point, dpi};
    }
    return {};
}

void check_worker_change(const std::filesystem::path& audit_worker, CaptureWorkerRequest request,
    FixtureChange change, const char* name, std::optional<POINT> position = {})
{
    Fixture fixture(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    request.hwnd_value = reinterpret_cast<std::uintptr_t>(fixture.hwnd);
    const WindowCandidate candidate{request.hwnd_value, L"", request.expected_class, request.expected_process_id};
    const auto preview = query_window_client_area(candidate);
    const auto& directory = request.file_output->directory;
    const auto files = output_count(directory);
    const auto sequence = GetClipboardSequenceNumber();
    const auto event_name = L"Local\\clipss2-client-area-fixture-" + std::to_wstring(GetCurrentProcessId());
    winrt::handle signal{CreateEventW(nullptr, TRUE, FALSE, event_name.c_str())};
    check(bool(signal), "Cannot create fixture readiness event.");
    armed = signal.get();
    changed = false;
    fixture_change = change;
    if (position) next_monitor = *position;
    check(SetTimer(fixture.hwnd, move_timer, 10, nullptr) != 0, "Cannot arm the change timer.");
    const auto mode = change == FixtureChange::move_return ? L"hold-delayed" : L"hold-frame";
    check(SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", mode), "Cannot arm the worker test.");
    const auto result = launch_capture_worker_at(audit_worker, request);
    SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", nullptr);
    armed = nullptr;
    if (IsWindow(fixture.hwnd)) KillTimer(fixture.hwnd, move_timer);
    else fixture.hwnd = nullptr;
    check(changed, "Synthetic state change did not complete.");
    if (change == FixtureChange::move_return)
        check(query_window_client_area(candidate) == preview, "Synthetic move did not return to its original state.");
    const bool stopped_by_deadline = change == FixtureChange::destroy &&
        result.status == CaptureWorkerClientStatus::timeout && result.forced_termination;
    if (result.status != CaptureWorkerClientStatus::capture_failure && !stopped_by_deadline)
        throw std::runtime_error(std::string{"Unexpected Worker result after "} + name + ": " +
            capture_worker_client_status_name(result.status) + " / " + result.diagnostic);
    if (!stopped_by_deadline)
        check(std::chrono::steady_clock::now() - changed_at < std::chrono::milliseconds{1750},
            "Worker reached the audit timeout instead of rejecting the event.");
    check(output_count(directory) == files && GetClipboardSequenceNumber() == sequence,
        "Synthetic state change updated an output.");
    std::cout << "Worker rejected " << name << " without updating file or Clipboard"
        << (stopped_by_deadline ? " (existing Worker deadline)\n" : "\n");
}

void test_titlebar_selection(const std::filesystem::path& executable, HWND target,
    const WindowClientArea& preview, const std::filesystem::path& directory)
{
    struct CursorRestore
    {
        POINT point;
        ~CursorRestore() { SetCursorPos(point.x, point.y); }
    } cursor{};
    check(GetCursorPos(&cursor.point), "Cannot get the cursor position.");
    const POINT title{preview.client.left + 60, (preview.client.top + preview.dwm.top) / 2};
    (void)SetForegroundWindow(target);
    check(SetCursorPos(title.x, title.y), "Cannot point at the synthetic title bar.");

    const auto log = directory / L"selector.txt";
    SECURITY_ATTRIBUTES inheritance{sizeof(inheritance), nullptr, TRUE};
    winrt::file_handle out{CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inheritance,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
    winrt::file_handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ, &inheritance,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    check(out && input, "Cannot isolate selector diagnostics.");
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input.get();
    startup.hStdOutput = out.get();
    startup.hStdError = out.get();
    PROCESS_INFORMATION child{};
    auto command = quote_windows_command_line_argument(executable.native()) + L" --window-select";
    check(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child), "Cannot start the selector fixture.");
    struct ChildProcess
    {
        winrt::handle handle;
        ~ChildProcess()
        {
            if (WaitForSingleObject(handle.get(), 0) == WAIT_TIMEOUT)
            {
                TerminateProcess(handle.get(), 1);
                WaitForSingleObject(handle.get(), 1000);
            }
        }
    } process{winrt::handle{child.hProcess}};
    winrt::handle thread{child.hThread};
    out.close();

    const auto suffix = L"." + std::to_wstring(child.dwProcessId);
    const auto status_class = L"clipss2.WindowSelector.Status" + suffix;
    const auto frame_class = L"clipss2.WindowSelector.Highlight" + suffix;
    const auto tint_class = L"clipss2.WindowSelector.Tint" + suffix;
    const auto shield_class = L"clipss2.WindowSelector.Shield" + suffix;
    HWND status{}, frame{}, tint{}, shield{};
    for (int attempt = 0; attempt < 100 && !shield; ++attempt)
    {
        status = FindWindowW(status_class.c_str(), nullptr);
        frame = FindWindowW(frame_class.c_str(), nullptr);
        tint = FindWindowW(tint_class.c_str(), nullptr);
        if (status && frame && tint && IsWindowVisible(status))
        {
            HWND next{};
            while ((next = FindWindowExW(nullptr, next, shield_class.c_str(), nullptr)) != nullptr)
            {
                RECT bounds{};
                if (GetWindowRect(next, &bounds) && PtInRect(&bounds, title)) { shield = next; break; }
            }
        }
        if (!shield) Sleep(30);
    }
    check(shield != nullptr, "Selector did not expose a shield for the synthetic title bar.");
    const auto send = [](HWND window, UINT message, WPARAM word = 0, LPARAM parameter = 0) {
        DWORD_PTR reply{};
        check(SendMessageTimeoutW(window, message, word, parameter, SMTO_ABORTIFHUNG, 1000, &reply),
              "Selector message failed.");
    };
    send(shield, WM_MOUSEMOVE);
    constexpr UINT move_flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
    check(SetWindowPos(target, nullptr, preview.window.left + 25, preview.window.top + 21, 0, 0, move_flags),
        "Cannot move the selected fixture while the selector is open.");
    winrt::check_hresult(DwmFlush());
    const WindowCandidate candidate{reinterpret_cast<std::uintptr_t>(target), L"", fixture_class, GetCurrentProcessId()};
    const auto moved = query_window_client_area(candidate);
    check(moved.status == ClientAreaStatus::available && moved.client != preview.client, "Fixture geometry did not change.");
    RECT before{}, after{};
    const auto border = MulDiv(4, static_cast<int>(moved.dpi), 96);
    const RECT entire{moved.dwm.left - border, moved.dwm.top - border, moved.dwm.right + border, moved.dwm.bottom + border};
    bool updated{};
    for (int attempt = 0; attempt < 60 && !updated; ++attempt)
    {
        updated = GetWindowRect(frame, &after) && EqualRect(&after, &entire);
        if (!updated) Sleep(25);
    }
    check(updated, "Entire-window frame did not follow the selected window without new input.");
    const POINT moved_title{moved.client.left + 60, (moved.client.top + moved.dwm.top) / 2};
    check(SetCursorPos(moved_title.x, moved_title.y), "Cannot point at the moved title bar.");
    send(shield, WM_MOUSEMOVE);
    send(status, WM_KEYDOWN, 'A');
    check(IsWindowVisible(frame) && GetWindowRect(frame, &before) &&
        before.left == moved.client.left && before.top == moved.client.top &&
        before.right == moved.client.right && before.bottom == moved.client.bottom,
        "A did not move the selection frame to the four client edges.");
    send(status, WM_KEYDOWN, 'A', LPARAM{1} << 30);
    check(GetWindowRect(frame, &after) && EqualRect(&before, &after), "A repeated while held.");
    send(shield, WM_LBUTTONDOWN, MK_LBUTTON);
    send(status, WM_KEYDOWN, 'A');
    check(IsWindowVisible(tint) && GetWindowRect(tint, &after) &&
        after.left == moved.client.left && after.top == moved.client.top &&
        after.right == moved.client.right && after.bottom == moved.client.bottom,
        "The title-bar press did not retain the client area tint.");
    send(shield, WM_LBUTTONUP);
    check(WaitForSingleObject(process.handle.get(), 4000) == WAIT_OBJECT_0, "Selector did not confirm on title-bar release.");
    std::ifstream stream(log, std::ios::binary);
    const std::string diagnostics{std::istreambuf_iterator<char>{stream}, {}};
    std::ostringstream hwnd;
    hwnd << "Selected HWND: 0x" << std::hex << reinterpret_cast<std::uintptr_t>(target);
    check(diagnostics.contains("Window selection: confirmed") && diagnostics.contains(hwnd.str()) &&
        diagnostics.contains("Capture area: client-area-only"), "Title-bar click did not freeze the client area.");
    std::cout << "A, key repeat, pressed tint and client-area title-bar confirmation passed\n";
}
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        const bool selector = argc == 3 && std::wstring_view{argv[2]} == L"--selector";
        check(argc == 3, "Expected the audit Worker and the product Worker or the selector flag.");
        check(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE,
            "Cannot enable test PerMonitorV2.");
        winrt::init_apartment();
        if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) return 77;
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpfnWndProc = fixture_proc;
        wc.lpszClassName = fixture_class;
        check(RegisterClassW(&wc) != 0, "Cannot register synthetic fixture.");
        const TestDirectory directory;
        Fixture fixture(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const WindowCandidate candidate{reinterpret_cast<std::uintptr_t>(fixture.hwnd), L"", fixture_class, GetCurrentProcessId()};
        const auto preview = query_window_client_area(candidate);
        if (preview.status == ClientAreaStatus::unsupported_dpi) return 77;
        check(preview.status == ClientAreaStatus::available, "Synthetic client area unexpectedly unavailable.");
        if (selector)
        {
            test_titlebar_selection(argv[1], fixture.hwnd, preview, directory.path);
            return 0;
        }
        const std::filesystem::path product = argv[2];

        // Fail after the first hook is installed, then verify another guard can
        // be constructed and destroyed on this same thread.
        check(SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", L"fail-hook"), "Cannot arm hook failure.");
        bool rejected{};
        try { WindowClientAreaGuard guard(candidate); }
        catch (const DiagnosticError&) { rejected = true; }
        SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", nullptr);
        check(rejected, "WinEvent registration failure was not rejected.");
        { WindowClientAreaGuard guard(candidate); guard.verify(); }

        CaptureWorkerRequest request;
        request.hwnd_value = candidate.hwnd_value;
        request.expected_process_id = candidate.process_id;
        request.expected_class = candidate.class_name;
        request.file_format = clipss2::image::ImageFileFormat::png;
        request.capture_area = WindowCaptureArea::client_area_only;
        request.file_output = FileOutputOptions{directory.path, FilenamePolicy::sequence, false};
        auto result = launch_capture_worker_at(product, request);
        check(result.status == CaptureWorkerClientStatus::success, "Stable client capture failed.");
        check_client_png(directory.path, preview);

        request.destination = clipss2::capture::CaptureDestination::both;
        const auto sequence = GetClipboardSequenceNumber();
        check_worker_change(argv[1], request, FixtureChange::move, "move");
        check_worker_change(argv[1], request, FixtureChange::resize, "resize");
        check_worker_change(argv[1], request, FixtureChange::move_return, "move and return with delayed dispatch");
        check_worker_change(argv[1], request, FixtureChange::destroy, "destruction");
        const auto other_display = different_dpi_position(preview);
        if (other_display)
            check_worker_change(argv[1], request, FixtureChange::dpi, "monitor transition with a measured DPI change", other_display->point);
        else std::cout << "NOT RUN: transition to a display with a different DPI\n";
        {
            Fixture system(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
            request.hwnd_value = reinterpret_cast<std::uintptr_t>(system.hwnd);
            if (preview.dpi == 192 && GetDpiForWindow(system.hwnd) == 192)
            {
                const TestDirectory same_dpi;
                auto matched = request;
                matched.destination = clipss2::capture::CaptureDestination::file;
                matched.file_output = FileOutputOptions{same_dpi.path, FilenamePolicy::sequence, false};
                result = launch_capture_worker_at(product, matched);
                check(result.status == CaptureWorkerClientStatus::success, "Worker rejected matching System-aware DPI.");
                const auto geometry = query_window_client_area({request.hwnd_value, L"", fixture_class, GetCurrentProcessId()});
                check_client_png(same_dpi.path, geometry);
                std::cout << "PASS System-aware matching 192 DPI dimensions and four edge pixels\n";
            }
            else std::cout << "NOT RUN: System-aware matching 192 DPI\n";
            if (other_display && GetDpiForWindow(system.hwnd) == preview.dpi)
            {
                check(SetWindowPos(system.hwnd, nullptr, other_display->point.x, other_display->point.y, 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE), "Cannot move System-aware fixture to the other display.");
                result = launch_capture_worker_at(product, request);
                check(result.status == CaptureWorkerClientStatus::capture_failure, "Worker accepted System-aware mismatched DPI.");
                check(output_count(directory.path) == 1 && GetClipboardSequenceNumber() == sequence,
                    "System-aware mismatched DPI updated an output.");
                std::cout << "PASS System-aware mismatched DPI rejected without output\n";
            }
            else std::cout << "NOT RUN: System-aware mismatched DPI\n";
        }
        for (const auto awareness : {DPI_AWARENESS_CONTEXT_UNAWARE, DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED})
        {
            Fixture unaware(awareness);
            check(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(unaware.hwnd), awareness),
                "Fixture did not acquire the requested awareness context.");
            request.hwnd_value = reinterpret_cast<std::uintptr_t>(unaware.hwnd);
            const auto verify = [&](UINT monitor_dpi) {
                const auto geometry = query_window_client_area({request.hwnd_value, L"", fixture_class, GetCurrentProcessId()});
                const bool supported = monitor_dpi == 96 ||
                    (monitor_dpi == 192 && awareness == DPI_AWARENESS_CONTEXT_UNAWARE);
                if (supported)
                {
                    check(geometry.status == ClientAreaStatus::available, "Preview rejected a qualified unaware window.");
                    const TestDirectory same_dpi;
                    auto matched = request;
                    matched.destination = clipss2::capture::CaptureDestination::file;
                    matched.file_output = FileOutputOptions{same_dpi.path, FilenamePolicy::sequence, false};
                    const auto capture = launch_capture_worker_at(product, matched);
                    check(capture.status == CaptureWorkerClientStatus::success, "Worker rejected a qualified unaware window.");
                    check_client_png(same_dpi.path, geometry);
                }
                else
                {
                    check(geometry.status == ClientAreaStatus::unsupported_dpi, "Preview accepted a scaled unaware window.");
                    const auto capture = launch_capture_worker_at(product, request);
                    check(capture.status == CaptureWorkerClientStatus::capture_failure &&
                        output_count(directory.path) == 1 && GetClipboardSequenceNumber() == sequence,
                        "Scaled unaware window updated an output.");
                }
                std::cout << "PASS " << (awareness == DPI_AWARENESS_CONTEXT_UNAWARE ? "DPI-unaware" : "GDI-scaled")
                    << " at monitor DPI " << monitor_dpi << (supported ? " four edges\n" : " rejected without output\n");
            };
            verify(preview.dpi);
            if (other_display)
            {
                check(SetWindowPos(unaware.hwnd, nullptr, other_display->point.x, other_display->point.y, 401, 301,
                    SWP_NOZORDER | SWP_NOACTIVATE), "Cannot move unaware fixture to the other display.");
                RedrawWindow(unaware.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                winrt::check_hresult(DwmFlush());
                verify(other_display->dpi);
            }
        }
        request.hwnd_value = candidate.hwnd_value;
        const int outside = GetSystemMetrics(SM_XVIRTUALSCREEN) - 35;
        constexpr UINT move_flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
        check(SetWindowPos(fixture.hwnd, nullptr, outside, preview.window.top, 0, 0, move_flags),
            "Cannot place the fixture partially outside the displays.");
        check(query_window_client_area(candidate).status == ClientAreaStatus::outside_displays,
            "Partially outside client area passed preview.");
        result = launch_capture_worker_at(product, request);
        check(result.status == CaptureWorkerClientStatus::capture_failure &&
            output_count(directory.path) == 1 && GetClipboardSequenceNumber() == sequence,
            "Partially outside target updated an output.");
        check(SetWindowPos(fixture.hwnd, nullptr, preview.window.left, preview.window.top, 0, 0, move_flags),
            "Cannot restore the synthetic window.");
        request.capture_area = WindowCaptureArea::entire_window;
        request.destination = clipss2::capture::CaptureDestination::file;
        result = launch_capture_worker_at(product, request);
        check(result.status == CaptureWorkerClientStatus::success && output_count(directory.path) == 2,
            "Entire-window capture regressed.");
        std::cout << "Cross-process client area Worker checks passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
