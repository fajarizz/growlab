#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace lab {

struct ProcessInfo {
    std::uint32_t pid{};
    std::wstring name;
    std::wstring path;
    bool x64{};
};

struct RuntimeResult {
    bool ok{};
    bool supported{};
    std::string message;
    std::string original_name;
    std::string current_name;
};

/** Lists accessible Growtopia and laboratory fixture processes. */
std::vector<ProcessInfo> enumerate_targets();

/** Loads the selected x64 DLL into an explicitly selected supported process. */
RuntimeResult inject_library(std::uint32_t pid, const std::filesystem::path& dll_path);

/** Reads the injected worker's verified target and current name status. */
RuntimeResult request_status(std::uint32_t pid);

/** Changes a verified target's local display name to 1..32 printable ASCII bytes. */
RuntimeResult set_display_name(std::uint32_t pid, const std::string& name);

/** Restores the name captured by the verified target when the worker started. */
RuntimeResult reset_display_name(std::uint32_t pid);

namespace detail {
inline constexpr std::uint32_t protocol_magic = 0x504C5447;
inline constexpr std::uint32_t protocol_version = 2;
inline constexpr std::uint8_t response_ack = 0xa7;
inline constexpr std::uint64_t fixture_magic = 0x315458464C544747ULL;
inline constexpr std::uint32_t fixture_abi = 1;
inline constexpr std::size_t name_capacity = 64;
inline constexpr std::size_t alias_limit = 32;

enum class Command : std::uint32_t { status = 1, set_name = 2, reset_name = 3 };

struct PipeRequest {
    std::uint32_t magic{protocol_magic};
    std::uint32_t version{protocol_version};
    std::uint32_t size{sizeof(PipeRequest)};
    Command command{Command::status};
    char name[name_capacity]{};
};

struct PipeResponse {
    std::uint32_t magic{protocol_magic};
    std::uint32_t version{protocol_version};
    std::uint32_t size{sizeof(PipeResponse)};
    std::uint32_t ok{};
    std::uint32_t supported{};
    char original_name[name_capacity]{};
    char current_name[name_capacity]{};
    char message[256]{};
};

/** The controlled host exports this ABI; no Growtopia layout is assumed. */
struct FixtureState {
    std::uint64_t magic{fixture_magic};
    std::uint32_t abi{fixture_abi};
    std::uint32_t size{sizeof(FixtureState)};
    std::uint32_t owner_pid{};
    std::uint32_t generation{};
    SRWLOCK lock = SRWLOCK_INIT;
    char original_name[name_capacity] = "FixturePlayer";
    char current_name[name_capacity] = "FixturePlayer";
};

using FixtureAccessor = FixtureState* (*)();

inline std::wstring pipe_name(std::uint32_t pid) {
    return L"\\\\.\\pipe\\GrowtopiaLab-v2-" + std::to_wstring(pid);
}

inline bool valid_alias(const std::string& name) {
    if (name.empty() || name.size() > alias_limit) return false;
    for (const unsigned char value : name) {
        if (value < 32 || value > 126) return false;
    }
    return true;
}
} // namespace detail
} // namespace lab
