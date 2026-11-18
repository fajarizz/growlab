#include "lab/runtime.hpp"

#include <tlhelp32.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>

namespace lab {
namespace {
class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (valid()) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool valid() const { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

RuntimeResult failure(std::string message) { return {false, false, std::move(message), {}, {}}; }

std::string system_error(const char* operation, DWORD code = GetLastError()) {
    char* text = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
        reinterpret_cast<LPSTR>(&text), 0, nullptr);
    std::string result = std::string(operation) + " (" + std::to_string(code) + ")";
    if (text) {
        result += ": "; result += text; LocalFree(text);
        while (!result.empty() && (result.back() == '\r' || result.back() == '\n')) result.pop_back();
    }
    return result;
}

bool allowed_name(const std::wstring& name) {
    return _wcsicmp(name.c_str(), L"Growtopia.exe") == 0 ||
        _wcsicmp(name.c_str(), L"GrowtopiaLabFixture.exe") == 0;
}

std::wstring process_path(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &length)) return {};
    path.resize(length); return path;
}

bool is_x64(HANDLE process) {
    using Probe = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    const auto probe = reinterpret_cast<Probe>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
    USHORT process_machine{}, native_machine{};
    return probe && probe(process, &process_machine, &native_machine) &&
        process_machine == IMAGE_FILE_MACHINE_UNKNOWN && native_machine == IMAGE_FILE_MACHINE_AMD64;
}

std::optional<std::string> validate_dll(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return "Cannot read the selected DLL.";
    input.seekg(0, std::ios::end);
    const auto size = input.tellg();
    if (size < static_cast<std::streamoff>(sizeof(IMAGE_DOS_HEADER))) return "DLL has a truncated DOS header.";
    input.seekg(0);
    IMAGE_DOS_HEADER dos{};
    input.read(reinterpret_cast<char*>(&dos), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<std::uint64_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > static_cast<std::uint64_t>(size))
        return "Selected file has an invalid PE header.";
    input.seekg(dos.e_lfanew);
    IMAGE_NT_HEADERS64 nt{};
    input.read(reinterpret_cast<char*>(&nt), sizeof(nt));
    if (!input || nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL))
        return "Select a valid Windows x64 DLL.";
    return std::nullopt;
}

std::uintptr_t remote_module(DWORD pid, const std::wstring& module_name, bool match_full_path = false) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid));
    if (!snapshot.valid()) return 0;
    MODULEENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Module32FirstW(snapshot.get(), &entry)) return 0;
    do {
        const wchar_t* candidate = match_full_path ? entry.szExePath : entry.szModule;
        if (_wcsicmp(candidate, module_name.c_str()) == 0) return reinterpret_cast<std::uintptr_t>(entry.modBaseAddr);
    } while (Module32NextW(snapshot.get(), &entry));
    return 0;
}

bool transfer(HANDLE pipe, bool write, void* buffer, DWORD size, DWORD timeout = 3000) {
    auto* cursor = static_cast<unsigned char*>(buffer);
    const auto deadline = GetTickCount64() + timeout;
    DWORD complete = 0;
    while (complete < size) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event.valid()) return false;
        OVERLAPPED operation{}; operation.hEvent = event.get();
        DWORD transferred = 0;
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
        if (transferred == 0) return false;
        complete += transferred;
    }
    return true;
}

RuntimeResult request(std::uint32_t pid, detail::Command command, const std::string& alias = {}) {
    if (!pid) return failure("Select a process first.");
    const auto name = detail::pipe_name(pid);
    if (!WaitNamedPipeW(name.c_str(), 250)) return failure("The injected worker is not available for this process.");
    Handle pipe(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
    if (!pipe.valid()) return failure(system_error("Cannot open the worker pipe"));
    ULONG server_pid{};
    if (!GetNamedPipeServerProcessId(pipe.get(), &server_pid) || server_pid != pid)
        return failure("Worker pipe belongs to a different process; request refused.");
    detail::PipeRequest outgoing{}; outgoing.command = command;
    if (alias.size() >= sizeof(outgoing.name)) return failure("Name is too long.");
    std::memcpy(outgoing.name, alias.data(), alias.size());
    detail::PipeResponse incoming{};
    if (!transfer(pipe.get(), true, &outgoing, sizeof(outgoing)) || !transfer(pipe.get(), false, &incoming, sizeof(incoming)))
        return failure("Worker request failed or timed out.");
    if (incoming.magic != detail::protocol_magic || incoming.version != detail::protocol_version || incoming.size != sizeof(incoming) ||
        !std::memchr(incoming.message, 0, sizeof(incoming.message)) || !std::memchr(incoming.original_name, 0, sizeof(incoming.original_name)) ||
        !std::memchr(incoming.current_name, 0, sizeof(incoming.current_name)))
        return failure("Worker sent an invalid or incompatible response.");
    auto acknowledgement = detail::response_ack;
    if (!transfer(pipe.get(), true, &acknowledgement, sizeof(acknowledgement)))
        return failure("Worker response acknowledgement failed.");
    return {incoming.ok != 0, incoming.supported != 0, incoming.message, incoming.original_name, incoming.current_name};
}
} // namespace

std::vector<ProcessInfo> enumerate_targets() {
    std::vector<ProcessInfo> result;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.valid()) return result;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.get(), &entry)) return result;
    do {
        if (!allowed_name(entry.szExeFile)) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        if (!process.valid()) continue;
        const auto path = process_path(process.get());
        if (!path.empty()) result.push_back({entry.th32ProcessID, entry.szExeFile, path, is_x64(process.get())});
    } while (Process32NextW(snapshot.get(), &entry));
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.pid < b.pid; });
    return result;
}

RuntimeResult inject_library(std::uint32_t pid, const std::filesystem::path& dll_path) {
    if (!pid || pid == GetCurrentProcessId()) return failure("Select a different running target process.");
    std::filesystem::path absolute;
    try {
        absolute = std::filesystem::canonical(dll_path);
        if (!std::filesystem::is_regular_file(absolute) || _wcsicmp(absolute.extension().c_str(), L".dll") != 0)
            return failure("Select an existing DLL file.");
    } catch (const std::exception& error) { return failure(std::string("Cannot resolve DLL path: ") + error.what()); }
    if (auto error = validate_dll(absolute)) return failure(*error);
    Handle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
        PROCESS_VM_READ, FALSE, pid));
    if (!process.valid()) return failure(system_error("Cannot open the selected process"));
    const auto target_path = process_path(process.get());
    if (target_path.empty() || !allowed_name(std::filesystem::path(target_path).filename().wstring()))
        return failure("Only Growtopia.exe and GrowtopiaLabFixture.exe are admitted targets.");
    if (!is_x64(process.get()) || !is_x64(GetCurrentProcess())) return failure("Both the loader and selected target must be native x64 processes.");
    if (remote_module(pid, absolute.wstring(), true)) {
        auto status = request_status(pid);
        if (status.ok) status.message = "DLL already loaded. " + status.message;
        return status;
    }
    const auto load_library = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HMODULE owner{};
    if (!load_library || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(load_library), &owner)) return failure(system_error("Cannot resolve LoadLibraryW"));
    std::wstring owner_path(32768, L'\0');
    const auto owner_length = GetModuleFileNameW(owner, owner_path.data(), static_cast<DWORD>(owner_path.size()));
    if (!owner_length || owner_length == owner_path.size()) return failure("Cannot identify the system loader module.");
    owner_path.resize(owner_length);
    const auto remote_owner = remote_module(pid, std::filesystem::path(owner_path).filename().wstring());
    if (!remote_owner) return failure("The target's system loader module could not be resolved.");
    const auto loader_rva = reinterpret_cast<std::uintptr_t>(load_library) - reinterpret_cast<std::uintptr_t>(owner);
    const auto path_string = absolute.wstring();
    const auto path_bytes = (path_string.size() + 1) * sizeof(wchar_t);
    struct RemoteBuffer {
        HANDLE process; void* pointer;
        ~RemoteBuffer() { if (pointer) VirtualFreeEx(process, pointer, 0, MEM_RELEASE); }
    } remote{process.get(), VirtualAllocEx(process.get(), nullptr, path_bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)};
    if (!remote.pointer) return failure(system_error("Cannot allocate the DLL path"));
    SIZE_T written{};
    if (!WriteProcessMemory(process.get(), remote.pointer, path_string.c_str(), path_bytes, &written) || written != path_bytes)
        return failure(system_error("Cannot write the DLL path"));
    Handle thread(CreateRemoteThread(process.get(), nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(remote_owner + loader_rva), remote.pointer, 0, nullptr));
    if (!thread.valid()) return failure(system_error("Cannot start the target's DLL loader"));
    const auto waited = WaitForSingleObject(thread.get(), 15000);
    if (waited != WAIT_OBJECT_0) {
        // The target may still be reading this path, so retain it until the target exits.
        remote.pointer = nullptr;
        return failure("DLL loading did not finish within 15 seconds; its small path buffer remains allocated in the target until exit.");
    }
    if (!remote_module(pid, absolute.wstring(), true)) return failure("The target loader finished but the selected DLL is not loaded.");
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto result = request_status(pid);
        if (result.ok) { result.message = "DLL loaded. " + result.message; return result; }
        Sleep(50);
    }
    return failure("DLL is loaded, but its worker did not become available. Restart the target before trying again.");
}

RuntimeResult request_status(std::uint32_t pid) { return request(pid, detail::Command::status); }
RuntimeResult set_display_name(std::uint32_t pid, const std::string& name) {
    if (!detail::valid_alias(name)) return failure("Use 1..32 printable ASCII characters for the local display name.");
    return request(pid, detail::Command::set_name, name);
}
RuntimeResult reset_display_name(std::uint32_t pid) { return request(pid, detail::Command::reset_name); }
} // namespace lab
