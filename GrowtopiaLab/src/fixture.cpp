#include "lab/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

lab::detail::FixtureState state;
std::atomic<HWND> fixture_window{};
std::atomic<HANDLE> quit_event{};

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    [[nodiscard]] bool valid() const noexcept { return value_ && value_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] HANDLE get() const noexcept { return value_; }
private:
    HANDLE value_;
};

struct OwnedChild {
    HANDLE process{};
    HANDLE thread{};
    HANDLE job{};
    ~OwnedChild() {
        // Only this newly created suspended child is ever assigned to this job.
        if (job) {
            TerminateJobObject(job, 0);
            CloseHandle(job);
        } else if (process) {
            TerminateProcess(process, 1);
        }
        if (process) { WaitForSingleObject(process, 3000); CloseHandle(process); }
        if (thread) CloseHandle(thread);
    }
};

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::wstring own_path() {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) throw std::runtime_error("cannot resolve fixture executable path");
    path.resize(length);
    return path;
}

std::wstring widen_ascii(const char* value, std::size_t capacity) {
    std::wstring result;
    for (std::size_t i = 0; i < capacity && value[i]; ++i) {
        result.push_back(static_cast<wchar_t>(static_cast<unsigned char>(value[i])));
    }
    return result;
}

BOOL WINAPI console_handler(DWORD signal) {
    if (signal == CTRL_C_EVENT || signal == CTRL_BREAK_EVENT || signal == CTRL_CLOSE_EVENT) {
        const auto event = quit_event.load();
        const auto window = fixture_window.load();
        if (event) SetEvent(event);
        if (window) PostMessageW(window, WM_CLOSE, 0, 0);
        return TRUE;
    }
    return FALSE;
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        SetTimer(window, 1, 100, nullptr);
        return 0;
    case WM_TIMER:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        std::wstring original, current;
        std::uint32_t generation{};
        AcquireSRWLockShared(&state.lock);
        original = widen_ascii(state.original_name, std::size(state.original_name));
        current = widen_ascii(state.current_name, std::size(state.current_name));
        generation = state.generation;
        ReleaseSRWLockShared(&state.lock);

        PAINTSTRUCT paint{};
        const auto device = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);
        const auto background = CreateSolidBrush(RGB(242, 244, 246));
        FillRect(device, &area, background);
        DeleteObject(background);
        SetBkMode(device, TRANSPARENT);
        SetTextColor(device, RGB(28, 40, 53));
        const auto font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        const auto previous_font = SelectObject(device, font);
        auto draw_line = [&](int y, const std::wstring& text) {
            TextOutW(device, 24, y, text.c_str(), static_cast<int>(text.size()));
        };
        draw_line(24, L"GROWTOPIA LAB / CONTROLLED TEST HOST");
        draw_line(62, L"Original name: " + original);
        draw_line(96, L"Current alias: " + current);
        draw_line(138, L"PID: " + std::to_wstring(GetCurrentProcessId()) + L"    Changes: " + std::to_wstring(generation));
        draw_line(180, L"Select this fixture in GrowtopiaLab, load the DLL, then set an alias.");
        draw_line(212, L"Close this window or press Ctrl+C in the console to exit.");
        SelectObject(device, previous_font);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(window, 1);
        fixture_window = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

int run_window() {
    Handle quit(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    require(quit.valid(), "cannot create fixture shutdown event");
    quit_event = quit.get();
    SetConsoleCtrlHandler(console_handler, TRUE);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = window_procedure;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = L"GrowtopiaLabFixtureWindow";
    require(RegisterClassExW(&window_class) != 0, "cannot register fixture window");
    const auto window = CreateWindowExW(0, window_class.lpszClassName, L"Growtopia Lab — controlled fixture",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 650, 320, nullptr, nullptr, instance, nullptr);
    fixture_window = window;
    require(window != nullptr, "cannot create fixture window");
    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);
    std::cout << "controlled fixture ready, pid " << GetCurrentProcessId() << '\n';

    int exit_code = 0;
    bool running = true;
    const auto event = quit.get();
    while (running) {
        const auto wait = MsgWaitForMultipleObjects(1, &event, FALSE, INFINITE, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0) {
            if (const auto current_window = fixture_window.load()) DestroyWindow(current_window);
            break;
        }
        require(wait == WAIT_OBJECT_0 + 1, "fixture message wait failed");
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { exit_code = static_cast<int>(message.wParam); running = false; break; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    SetConsoleCtrlHandler(console_handler, FALSE);
    quit_event = nullptr;
    UnregisterClassW(window_class.lpszClassName, instance);
    return exit_code;
}

int run_child(const wchar_t* parent_argument, const wchar_t* ready_name) {
    wchar_t* end{};
    const auto parent_number = wcstoul(parent_argument, &end, 10);
    require(end && !*end && parent_number != 0 && parent_number != GetCurrentProcessId(), "invalid fixture parent pid");
    Handle parent(OpenProcess(SYNCHRONIZE, FALSE, parent_number));
    require(parent.valid(), "cannot open fixture parent");
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, ready_name));
    require(ready.valid() && SetEvent(ready.get()), "cannot signal fixture readiness");
    require(WaitForSingleObject(parent.get(), INFINITE) == WAIT_OBJECT_0, "fixture parent wait failed");
    return 0;
}

int run_self_test(const std::filesystem::path& dll_path) {
    const auto executable = own_path();
    const auto ready_name = L"Local\\GrowtopiaLabFixtureReady-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64());
    Handle ready(CreateEventW(nullptr, TRUE, FALSE, ready_name.c_str()));
    require(ready.valid() && GetLastError() != ERROR_ALREADY_EXISTS, "cannot create unique fixture readiness event");

    OwnedChild child;
    child.job = CreateJobObjectW(nullptr, nullptr);
    require(child.job != nullptr, "cannot create owned fixture job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(SetInformationJobObject(child.job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE,
        "cannot configure owned fixture job");
    std::wstring command = L"\"" + executable + L"\" --child " + std::to_wstring(GetCurrentProcessId()) + L" \"" + ready_name + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE,
        "cannot start owned fixture child");
    child.process = process.hProcess;
    child.thread = process.hThread;
    if (!AssignProcessToJobObject(child.job, child.process)) {
        TerminateProcess(child.process, 1);
        throw std::runtime_error("cannot assign owned fixture child to its cleanup job");
    }
    require(ResumeThread(child.thread) != static_cast<DWORD>(-1), "cannot resume owned fixture child");
    require(WaitForSingleObject(ready.get(), 5000) == WAIT_OBJECT_0, "owned fixture child did not become ready");
    require(WaitForSingleObject(child.process, 0) == WAIT_TIMEOUT, "owned fixture child exited before injection");

    auto result = lab::inject_library(process.dwProcessId, dll_path);
    require(result.ok && result.supported, "fixture DLL injection failed: " + result.message);
    const auto original = result.original_name;
    require(original == "FixturePlayer" && result.current_name == original, "fixture initial name mismatch");
    result = lab::request_status(process.dwProcessId);
    require(result.ok && result.supported && result.current_name == original, "fixture status round trip failed");
    result = lab::set_display_name(process.dwProcessId, "RescanTester");
    require(result.ok && result.supported && result.current_name == "RescanTester" && result.original_name == original,
        "fixture name change failed: " + result.message);
    result = lab::request_status(process.dwProcessId);
    require(result.ok && result.current_name == "RescanTester", "fixture name change was not retained");

    for (const auto& invalid : std::array<std::string, 4>{"", std::string(33, 'x'), "line\nbreak", std::string(1, '\x7f')}) {
        result = lab::set_display_name(process.dwProcessId, invalid);
        require(!result.ok, "invalid fixture alias was accepted");
        result = lab::request_status(process.dwProcessId);
        require(result.ok && result.current_name == "RescanTester", "invalid alias state check failed: " + result.message);
    }
    result = lab::reset_display_name(process.dwProcessId);
    require(result.ok && result.supported && result.current_name == original, "fixture reset failed: " + result.message);
    result = lab::request_status(process.dwProcessId);
    require(result.ok && result.current_name == original && result.original_name == original, "fixture restored name was not retained");
    result = lab::inject_library(process.dwProcessId, dll_path);
    require(result.ok && result.supported && result.current_name == original, "duplicate injection did not reuse the verified worker");
    for (int round = 0; round < 40; ++round) {
        result = lab::request_status(process.dwProcessId);
        require(result.ok && result.current_name == original, "rapid pipe reconnect failed: " + result.message);
    }
    std::cout << "fixture DLL round-trip tests passed: inject, status, set, reject invalid aliases, reset, repeat load\n";
    return 0;
}

} // namespace

/** Returns the controlled test ABI; it is not a layout claim about Growtopia. */
extern "C" __declspec(dllexport) lab::detail::FixtureState* GetLabFixtureState() {
    return &state;
}

int wmain(int argc, wchar_t** argv) {
    state.owner_pid = GetCurrentProcessId();
    try {
        if (argc == 3 && std::wstring_view(argv[1]) == L"--self-test") return run_self_test(argv[2]);
        if (argc == 4 && std::wstring_view(argv[1]) == L"--child") return run_child(argv[2], argv[3]);
        if (argc != 1) {
            std::cerr << "usage: GrowtopiaLabFixture.exe [--self-test <dll>]\n";
            return 2;
        }
        return run_window();
    } catch (const std::exception& error) {
        std::cerr << "fixture failed: " << error.what() << '\n';
        return 1;
    }
}
