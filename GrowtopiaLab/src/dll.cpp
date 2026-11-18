#include "lab/runtime.hpp"

#include <sddl.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace {
class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }
    bool valid() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE value_;
};

template <std::size_t N> void copy_text(char (&destination)[N], const std::string& text) {
    std::memset(destination, 0, N);
    std::memcpy(destination, text.data(), (std::min)(N - 1, text.size()));
}

bool transfer(HANDLE pipe, bool write, void* buffer, DWORD size) {
    auto* cursor = static_cast<unsigned char*>(buffer);
    const auto deadline = GetTickCount64() + 3000;
    DWORD complete = 0;
    while (complete < size) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event.valid()) return false;
        OVERLAPPED operation{}; operation.hEvent = event.get();
        DWORD transferred{};
        const BOOL immediate = write ? WriteFile(pipe, cursor + complete, size - complete, &transferred, &operation) :
            ReadFile(pipe, cursor + complete, size - complete, &transferred, &operation);
        if (!immediate) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            const auto now = GetTickCount64();
            if (now >= deadline || WaitForSingleObject(event.get(), static_cast<DWORD>(deadline - now)) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &operation);
                GetOverlappedResult(pipe, &operation, &transferred, TRUE);
                return false;
            }
            if (!GetOverlappedResult(pipe, &operation, &transferred, FALSE)) return false;
        }
        if (!transferred) return false;
        complete += transferred;
    }
    return true;
}

PSECURITY_DESCRIPTOR make_security_descriptor() {
    HANDLE raw_token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw_token)) return nullptr;
    Handle token(raw_token);
    DWORD size{};
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    if (!size) return nullptr;
    std::vector<unsigned char> storage(size);
    if (!GetTokenInformation(token.get(), TokenUser, storage.data(), size, &size)) return nullptr;
    LPWSTR raw_sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(storage.data())->User.Sid, &raw_sid)) return nullptr;
    const std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(raw_sid) + L")";
    LocalFree(raw_sid);
    PSECURITY_DESCRIPTOR descriptor{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return nullptr;
    return descriptor;
}

lab::detail::FixtureState* find_fixture() {
    wchar_t host_path[32768]{};
    const auto length = GetModuleFileNameW(nullptr, host_path, static_cast<DWORD>(std::size(host_path)));
    if (!length || length >= std::size(host_path)) return nullptr;
    const wchar_t* name = wcsrchr(host_path, L'\\');
    name = name ? name + 1 : host_path;
    if (_wcsicmp(name, L"GrowtopiaLabFixture.exe") != 0) return nullptr;
    const auto accessor = reinterpret_cast<lab::detail::FixtureAccessor>(GetProcAddress(GetModuleHandleW(nullptr), "GetLabFixtureState"));
    if (!accessor) return nullptr;
    auto* state = accessor();
    MEMORY_BASIC_INFORMATION region{};
    if (!state || VirtualQuery(state, &region, sizeof(region)) != sizeof(region) || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        reinterpret_cast<std::uintptr_t>(state) < reinterpret_cast<std::uintptr_t>(region.BaseAddress) ||
        reinterpret_cast<std::uintptr_t>(state) - reinterpret_cast<std::uintptr_t>(region.BaseAddress) > region.RegionSize ||
        sizeof(*state) > region.RegionSize - (reinterpret_cast<std::uintptr_t>(state) - reinterpret_cast<std::uintptr_t>(region.BaseAddress))) return nullptr;
    if (state->magic != lab::detail::fixture_magic || state->abi != lab::detail::fixture_abi || state->size != sizeof(*state) ||
        state->owner_pid != GetCurrentProcessId() || !std::memchr(state->current_name, 0, sizeof(state->current_name)) ||
        !std::memchr(state->original_name, 0, sizeof(state->original_name))) return nullptr;
    return state;
}

lab::detail::PipeResponse handle_request(const lab::detail::PipeRequest& request, lab::detail::FixtureState* fixture,
                                       const std::string& original) {
    lab::detail::PipeResponse response{};
    if (request.magic != lab::detail::protocol_magic || request.version != lab::detail::protocol_version ||
        request.size != sizeof(request) || !std::memchr(request.name, 0, sizeof(request.name))) {
        copy_text(response.message, "Invalid worker protocol request."); return response;
    }
    const bool known_command = request.command == lab::detail::Command::status || request.command == lab::detail::Command::set_name ||
        request.command == lab::detail::Command::reset_name;
    if (!known_command) { copy_text(response.message, "Unknown worker command."); return response; }
    response.supported = fixture != nullptr;
    if (!fixture) {
        response.ok = request.command == lab::detail::Command::status;
        copy_text(response.message, "Growtopia name profile is unverified. Memory writes are disabled; use the controlled fixture for this test phase.");
        return response;
    }
    const std::string desired = request.command == lab::detail::Command::reset_name ? original : request.name;
    if (request.command == lab::detail::Command::set_name && !lab::detail::valid_alias(desired)) {
        copy_text(response.message, "Use 1..32 printable ASCII characters."); return response;
    }
    AcquireSRWLockExclusive(&fixture->lock);
    if (request.command != lab::detail::Command::status) {
        copy_text(fixture->current_name, desired);
        ++fixture->generation;
    }
    copy_text(response.original_name, original);
    copy_text(response.current_name, fixture->current_name);
    ReleaseSRWLockExclusive(&fixture->lock);
    response.ok = 1;
    copy_text(response.message, request.command == lab::detail::Command::status ? "Controlled fixture profile verified." :
        request.command == lab::detail::Command::reset_name ? "Original local name restored." : "Local display name changed.");
    return response;
}

DWORD WINAPI worker(void*) {
    auto* fixture = find_fixture();
    std::string original;
    if (fixture) {
        AcquireSRWLockShared(&fixture->lock);
        original = fixture->current_name;
        ReleaseSRWLockShared(&fixture->lock);
    }
    const auto descriptor = make_security_descriptor();
    if (!descriptor) return 1;
    const auto name = lab::detail::pipe_name(GetCurrentProcessId());
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    Handle pipe(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
        sizeof(lab::detail::PipeResponse), sizeof(lab::detail::PipeRequest), 0, &security));
    if (!pipe.valid()) { LocalFree(descriptor); return 1; }
    for (;;) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event.valid()) break;
        OVERLAPPED connection{}; connection.hEvent = event.get();
        const BOOL connected = ConnectNamedPipe(pipe.get(), &connection);
        if (!connected) {
            const auto error = GetLastError();
            if (error == ERROR_IO_PENDING) {
                DWORD ignored{};
                if (WaitForSingleObject(event.get(), INFINITE) != WAIT_OBJECT_0 ||
                    !GetOverlappedResult(pipe.get(), &connection, &ignored, FALSE)) break;
            } else if (error != ERROR_PIPE_CONNECTED) break;
        }
        lab::detail::PipeRequest request{};
        if (transfer(pipe.get(), false, &request, sizeof(request))) {
            auto response = handle_request(request, fixture, original);
            if (transfer(pipe.get(), true, &response, sizeof(response))) {
                // Keep the connection until the client consumes the response; disconnect discards unread bytes.
                std::uint8_t acknowledgement{};
                transfer(pipe.get(), false, &acknowledgement, sizeof(acknowledgement));
            }
        }
        DisconnectNamedPipe(pipe.get());
    }
    LocalFree(descriptor);
    return 0;
}
} // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        // The new thread begins after loader initialization; no pipe or target work runs under the loader lock.
        const HANDLE thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
