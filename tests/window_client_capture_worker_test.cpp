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
bool returned{};
std::chrono::steady_clock::time_point returned_at;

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
        returned = GetWindowRect(hwnd, &r) &&
            SetWindowPos(hwnd, nullptr, r.left + 19, r.top + 11, 0, 0, flags) &&
            SetWindowPos(hwnd, nullptr, r.left, r.top, 0, 0, flags) &&
            GetWindowRect(hwnd, &after) && EqualRect(&r, &after);
        returned_at = std::chrono::steady_clock::now();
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
    send(status, WM_KEYDOWN, 'A');
    RECT before{}, after{};
    const auto border = MulDiv(4, static_cast<int>(preview.dpi), 96);
    check(IsWindowVisible(frame) && GetWindowRect(frame, &before) &&
        before.left == preview.client.left - border && before.top == preview.client.top - border &&
        before.right == preview.client.right + border && before.bottom == preview.client.bottom + border,
        "A did not move the selection frame to the four client edges.");
    send(status, WM_KEYDOWN, 'A', LPARAM{1} << 30);
    check(GetWindowRect(frame, &after) && EqualRect(&before, &after), "A repeated while held.");
    send(shield, WM_LBUTTONDOWN, MK_LBUTTON);
    send(status, WM_KEYDOWN, 'A');
    check(IsWindowVisible(tint) && GetWindowRect(tint, &after) &&
        after.left == preview.client.left && after.top == preview.client.top &&
        after.right == preview.client.right && after.bottom == preview.client.bottom,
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
        check(output_count(directory.path) == 1, "Expected one cropped PNG.");
        const auto image = clipss2::codec::png::decode_rgba8_png(std::filesystem::directory_iterator{directory.path}->path());
        check(image.width == preview.client.width() && image.height == preview.client.height(),
            "Cropped PNG dimensions differ.");
        check_pixel(image, 0, image.height / 2, edge_colors[0]);
        check_pixel(image, image.width / 2, 0, edge_colors[1]);
        check_pixel(image, image.width - 1, image.height / 2, edge_colors[2]);
        check_pixel(image, image.width / 2, image.height - 1, edge_colors[3]);

        request.destination = clipss2::capture::CaptureDestination::both;
        const auto sequence = GetClipboardSequenceNumber();
        {
            const auto name = L"Local\\clipss2-client-area-fixture-" + std::to_wstring(GetCurrentProcessId());
            winrt::handle signal{CreateEventW(nullptr, TRUE, FALSE, name.c_str())};
            check(bool(signal), "Cannot create fixture readiness event.");
            armed = signal.get();
            check(SetTimer(fixture.hwnd, move_timer, 10, nullptr) != 0, "Cannot arm the move timer.");
            check(SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", L"move-return"), "Cannot arm worker test.");
            result = launch_capture_worker_at(argv[1], request);
            SetEnvironmentVariableW(L"_CLIPSS2_AUDIT_CLIENT_AREA", nullptr);
            KillTimer(fixture.hwnd, move_timer);
            armed = nullptr;
            check(returned && query_window_client_area(candidate) == preview, "Synthetic move and return did not complete.");
            check(result.status == CaptureWorkerClientStatus::capture_failure, "Worker accepted a move and return.");
            check(std::chrono::steady_clock::now() - returned_at < std::chrono::milliseconds{1750},
                "Worker reached the audit timeout instead of rejecting the event.");
            check(output_count(directory.path) == 1 && GetClipboardSequenceNumber() == sequence,
                "Move and return updated an output.");
        }
        {
            Fixture system(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
            request.hwnd_value = reinterpret_cast<std::uintptr_t>(system.hwnd);
            result = launch_capture_worker_at(product, request);
            check(result.status == CaptureWorkerClientStatus::capture_failure, "Worker accepted unsupported awareness.");
            check(output_count(directory.path) == 1 && GetClipboardSequenceNumber() == sequence,
                "Unsupported target updated an output.");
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
