#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lab {

/** A byte pattern. A disengaged byte matches any value; at least one fixed byte is required. */
struct Pattern {
    std::vector<std::optional<std::uint8_t>> bytes;
    [[nodiscard]] static Pattern parse(std::string_view text);
};

struct PeSection {
    std::string name;
    std::uint32_t rva{};
    std::uint32_t virtual_size{};
    std::uint32_t file_offset{};
    std::uint32_t raw_size{};
    std::uint32_t characteristics{};
    [[nodiscard]] bool executable() const noexcept;
};

/** Validated PE32+ file bytes. Addresses are RVAs, never runtime pointers. */
class PeImage {
public:
    [[nodiscard]] static PeImage load(const std::filesystem::path& path);
    [[nodiscard]] static PeImage parse(std::vector<std::uint8_t> bytes);
    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept;
    [[nodiscard]] const std::vector<PeSection>& sections() const noexcept;
    [[nodiscard]] const PeSection* section(std::string_view name) const noexcept;
    [[nodiscard]] std::span<const std::uint8_t> section_bytes(const PeSection& section) const;
    [[nodiscard]] std::uint16_t machine() const noexcept;
    [[nodiscard]] std::uint32_t timestamp() const noexcept;
    [[nodiscard]] std::uint64_t image_base() const noexcept;
    [[nodiscard]] std::uint32_t image_size() const noexcept;
    [[nodiscard]] std::optional<std::size_t> rva_to_file_offset(std::uint32_t rva, std::size_t length = 1) const noexcept;

private:
    std::vector<std::uint8_t> bytes_;
    std::vector<PeSection> sections_;
    std::uint16_t machine_{};
    std::uint32_t timestamp_{};
    std::uint64_t image_base_{};
    std::uint32_t image_size_{};
    std::uint32_t headers_size_{};
};

struct ScanMatch {
    std::uint32_t rva{};
    std::size_t file_offset{};
    std::string section;
};

inline constexpr std::size_t scan_match_limit = 100000;

/**
 * Empty section_name scans executable sections only; a name selects that exact section.
 * Results are complete when returned. More than scan_match_limit matches throws a
 * runtime_error requesting a narrower signature; results are never silently truncated.
 */
[[nodiscard]] std::vector<ScanMatch> scan(const PeImage& image, const Pattern& pattern,
                                        std::string_view section_name = ".text");

struct ImageFingerprint {
    std::string sha256;
    std::uint16_t machine{};
    std::uint32_t timestamp{};
    std::uint32_t image_size{};
    std::uint64_t file_size{};
};

/** SHA-256 binds a profile to the complete original file, including overlays. */
[[nodiscard]] ImageFingerprint fingerprint(const PeImage& image);

/** Resolve a signed little-endian rel32 in one bounded instruction buffer. */
[[nodiscard]] std::optional<std::uint64_t> resolve_rip_relative(
    std::span<const std::uint8_t> instruction, std::uint64_t instruction_address,
    std::size_t displacement_offset, std::size_t instruction_length) noexcept;

using MemoryReader = std::function<bool(std::uint64_t, std::span<std::uint8_t>)>;

/** Each step reads a pointer64 at cursor + offset; final_offset adds without dereferencing. */
[[nodiscard]] std::optional<std::uint64_t> resolve_pointer_chain(
    const MemoryReader& reader, std::uint64_t root, std::span<const std::uint64_t> offsets,
    std::uint64_t final_offset = 0) noexcept;

struct DiffWindow {
    std::uint32_t before_rva{};
    std::uint32_t after_rva{};
    std::size_t offset{};
    std::size_t before_size{};
    std::size_t after_size{};
    std::size_t equal_bytes{};
    bool identical{};
};

struct SectionDiff {
    std::string section;
    bool before_present{};
    bool after_present{};
    std::size_t before_size{};
    std::size_t after_size{};
    std::size_t equal_bytes{};
    std::vector<DiffWindow> windows;
};

/** Aligned byte-window comparison is diagnostic; it does not establish semantic equivalence. */
[[nodiscard]] SectionDiff compare_sections(const PeImage& before, const PeImage& after,
                                          std::string_view section_name = ".text",
                                          std::size_t window_size = 64);

enum class RescanStatus { missing, ambiguous, unchanged, relocated };

struct SignatureComparison {
    std::vector<ScanMatch> before;
    std::vector<ScanMatch> after;
    RescanStatus status{RescanStatus::missing};
    std::optional<std::int64_t> rva_delta;
};

/** Unique matches are candidates requiring semantic/runtime validation before use. */
[[nodiscard]] SignatureComparison rescan_signature(const PeImage& before, const PeImage& after,
                                                  const Pattern& pattern,
                                                  std::string_view section_name = ".text");

} // namespace lab
