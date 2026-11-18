#include "lab/scanner.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace lab {
namespace {

bool fits(std::size_t offset, std::size_t length, std::size_t size) noexcept {
    return offset <= size && length <= size - offset;
}

template <typename T>
T read_le(std::span<const std::uint8_t> bytes, std::size_t offset) {
    if (!fits(offset, sizeof(T), bytes.size())) throw std::runtime_error("truncated PE field");
    T value{};
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        value |= static_cast<T>(static_cast<T>(bytes[offset + i]) << (i * 8));
    }
    return value;
}

std::optional<std::uint64_t> add(std::uint64_t lhs, std::uint64_t rhs) noexcept {
    if (rhs > std::numeric_limits<std::uint64_t>::max() - lhs) return std::nullopt;
    return lhs + rhs;
}

int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void check_status(NTSTATUS status, const char* operation) {
    if (status < 0) throw std::runtime_error(operation);
}

struct AlgorithmHandle {
    BCRYPT_ALG_HANDLE value{};
    ~AlgorithmHandle() { if (value) BCryptCloseAlgorithmProvider(value, 0); }
};

struct HashHandle {
    BCRYPT_HASH_HANDLE value{};
    ~HashHandle() { if (value) BCryptDestroyHash(value); }
};

} // namespace

Pattern Pattern::parse(std::string_view text) {
    Pattern result;
    std::istringstream input{std::string(text)};
    std::string token;
    while (input >> token) {
        if (token == "?" || token == "??") {
            result.bytes.emplace_back(std::nullopt);
        } else {
            if (token.size() != 2 || hex_digit(token[0]) < 0 || hex_digit(token[1]) < 0) {
                throw std::runtime_error("pattern requires hex byte pairs or ?? wildcards");
            }
            result.bytes.emplace_back(static_cast<std::uint8_t>((hex_digit(token[0]) << 4) | hex_digit(token[1])));
        }
    }
    if (result.bytes.empty()) throw std::runtime_error("empty signature pattern");
    if (std::none_of(result.bytes.begin(), result.bytes.end(), [](const auto& byte) { return byte.has_value(); })) {
        throw std::runtime_error("signature requires at least one fixed byte; refine it");
    }
    return result;
}

bool PeSection::executable() const noexcept { return (characteristics & 0x20000000U) != 0; }

PeImage PeImage::load(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) throw std::runtime_error("unable to open PE file");
    const auto end = stream.tellg();
    if (end < 0 || static_cast<std::uint64_t>(end) > std::numeric_limits<std::size_t>::max() ||
        static_cast<std::uint64_t>(end) > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
        throw std::runtime_error("PE file size is unsupported");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end));
    stream.seekg(0);
    if (!bytes.empty() && !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("unable to read complete PE file");
    }
    return parse(std::move(bytes));
}

PeImage PeImage::parse(std::vector<std::uint8_t> bytes) {
    const std::span<const std::uint8_t> data(bytes);
    if (data.size() < 64 || read_le<std::uint16_t>(data, 0) != 0x5a4d) throw std::runtime_error("missing DOS header");
    const auto nt = static_cast<std::size_t>(read_le<std::uint32_t>(data, 0x3c));
    if (nt < 64 || !fits(nt, 24, data.size()) || read_le<std::uint32_t>(data, nt) != 0x00004550) {
        throw std::runtime_error("invalid PE signature or header offset");
    }
    const auto section_count = read_le<std::uint16_t>(data, nt + 6);
    const auto optional_size = read_le<std::uint16_t>(data, nt + 20);
    const auto optional = nt + 24;
    if (section_count == 0 || section_count > 96 || optional_size < 112 || !fits(optional, optional_size, data.size())) {
        throw std::runtime_error("invalid PE32+ optional header or section count");
    }
    if (read_le<std::uint16_t>(data, optional) != 0x20b) throw std::runtime_error("only PE32+ images are supported");
    const auto section_table = optional + optional_size;
    if (!fits(section_table, static_cast<std::size_t>(section_count) * 40, data.size())) {
        throw std::runtime_error("truncated PE section table");
    }
    const auto directory_count = read_le<std::uint32_t>(data, optional + 108);
    if (directory_count > (optional_size - 112U) / 8U) throw std::runtime_error("truncated PE data directories");

    PeImage image;
    image.machine_ = read_le<std::uint16_t>(data, nt + 4);
    image.timestamp_ = read_le<std::uint32_t>(data, nt + 8);
    image.image_base_ = read_le<std::uint64_t>(data, optional + 24);
    image.image_size_ = read_le<std::uint32_t>(data, optional + 56);
    image.headers_size_ = read_le<std::uint32_t>(data, optional + 60);
    if (!image.image_size_ || image.headers_size_ > data.size() || image.headers_size_ > image.image_size_ ||
        image.headers_size_ < section_table + static_cast<std::size_t>(section_count) * 40 ||
        !add(image.image_base_, image.image_size_)) {
        throw std::runtime_error("invalid PE image or headers extent");
    }
    image.sections_.reserve(section_count);
    for (std::size_t i = 0; i < section_count; ++i) {
        const auto offset = section_table + i * 40;
        PeSection section;
        for (std::size_t j = 0; j < 8 && data[offset + j] != 0; ++j) section.name.push_back(static_cast<char>(data[offset + j]));
        section.virtual_size = read_le<std::uint32_t>(data, offset + 8);
        section.rva = read_le<std::uint32_t>(data, offset + 12);
        section.raw_size = read_le<std::uint32_t>(data, offset + 16);
        section.file_offset = read_le<std::uint32_t>(data, offset + 20);
        section.characteristics = read_le<std::uint32_t>(data, offset + 36);
        const auto extent = std::max(section.virtual_size, section.raw_size);
        if (section.rva < image.headers_size_ || section.rva > image.image_size_ || extent > image.image_size_ - section.rva) {
            throw std::runtime_error("PE section exceeds image bounds");
        }
        if (section.raw_size && (section.file_offset < image.headers_size_ || !fits(section.file_offset, section.raw_size, data.size()))) {
            throw std::runtime_error("PE section exceeds file bounds");
        }
        for (const auto& previous : image.sections_) {
            const auto previous_extent = std::max(previous.virtual_size, previous.raw_size);
            if (extent && previous_extent && section.rva < static_cast<std::uint64_t>(previous.rva) + previous_extent &&
                previous.rva < static_cast<std::uint64_t>(section.rva) + extent) throw std::runtime_error("overlapping PE virtual sections");
            if (section.raw_size && previous.raw_size && section.file_offset < static_cast<std::uint64_t>(previous.file_offset) + previous.raw_size &&
                previous.file_offset < static_cast<std::uint64_t>(section.file_offset) + section.raw_size) throw std::runtime_error("overlapping PE file sections");
        }
        image.sections_.push_back(std::move(section));
    }
    image.bytes_ = std::move(bytes);
    return image;
}

std::span<const std::uint8_t> PeImage::bytes() const noexcept { return bytes_; }
const std::vector<PeSection>& PeImage::sections() const noexcept { return sections_; }
const PeSection* PeImage::section(std::string_view name) const noexcept {
    const auto found = std::find_if(sections_.begin(), sections_.end(), [&](const auto& value) { return value.name == name; });
    return found == sections_.end() ? nullptr : &*found;
}
std::span<const std::uint8_t> PeImage::section_bytes(const PeSection& section) const {
    if (!fits(section.file_offset, section.raw_size, bytes_.size())) throw std::runtime_error("invalid section byte range");
    return bytes().subspan(section.file_offset, section.raw_size);
}
std::uint16_t PeImage::machine() const noexcept { return machine_; }
std::uint32_t PeImage::timestamp() const noexcept { return timestamp_; }
std::uint64_t PeImage::image_base() const noexcept { return image_base_; }
std::uint32_t PeImage::image_size() const noexcept { return image_size_; }

std::optional<std::size_t> PeImage::rva_to_file_offset(std::uint32_t rva, std::size_t length) const noexcept {
    if (!length) return std::nullopt;
    if (rva < headers_size_ && length <= headers_size_ - rva) return rva;
    for (const auto& section : sections_) {
        if (rva >= section.rva && rva - section.rva < section.raw_size && length <= section.raw_size - (rva - section.rva)) {
            return static_cast<std::size_t>(section.file_offset) + (rva - section.rva);
        }
    }
    return std::nullopt;
}

std::vector<ScanMatch> scan(const PeImage& image, const Pattern& pattern, std::string_view section_name) {
    if (pattern.bytes.empty()) throw std::runtime_error("empty signature pattern");
    std::vector<ScanMatch> result;
    std::optional<std::size_t> anchor;
    for (std::size_t i = 0; i < pattern.bytes.size(); ++i) if (pattern.bytes[i]) anchor = i;
    if (!anchor) throw std::runtime_error("signature requires at least one fixed byte; refine it");
    for (const auto& section : image.sections()) {
        if (section_name.empty() ? !section.executable() : section.name != section_name) continue;
        const auto bytes = image.section_bytes(section);
        if (bytes.size() < pattern.bytes.size()) continue;
        const auto last = bytes.size() - pattern.bytes.size();
        std::size_t cursor = 0;
        while (cursor <= last) {
            if (anchor) {
                const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(cursor + *anchor);
                const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(last + *anchor + 1);
                const auto candidate = std::find(begin, end, *pattern.bytes[*anchor]);
                if (candidate == end) break;
                cursor = static_cast<std::size_t>(candidate - bytes.begin()) - *anchor;
            }
            bool matches = true;
            for (std::size_t i = 0; i < pattern.bytes.size(); ++i) {
                if (pattern.bytes[i] && *pattern.bytes[i] != bytes[cursor + i]) { matches = false; break; }
            }
            if (matches) {
                if (result.size() >= scan_match_limit) throw std::runtime_error("signature too broad; refine it (more than 100000 matches)");
                result.push_back({static_cast<std::uint32_t>(section.rva + cursor), section.file_offset + cursor, section.name});
            }
            ++cursor;
        }
    }
    return result;
}

ImageFingerprint fingerprint(const PeImage& image) {
    AlgorithmHandle algorithm;
    check_status(BCryptOpenAlgorithmProvider(&algorithm.value, BCRYPT_SHA256_ALGORITHM, nullptr, 0), "unable to open SHA-256 provider");
    DWORD object_size{}, returned{};
    check_status(BCryptGetProperty(algorithm.value, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &returned, 0), "unable to query SHA-256 object size");
    std::vector<std::uint8_t> object(object_size);
    HashHandle hash;
    check_status(BCryptCreateHash(algorithm.value, &hash.value, object.data(), object_size, nullptr, 0, 0), "unable to create SHA-256 hash");
    std::size_t cursor = 0;
    while (cursor < image.bytes().size()) {
        const auto length = static_cast<ULONG>(std::min<std::size_t>(image.bytes().size() - cursor, std::numeric_limits<ULONG>::max()));
        check_status(BCryptHashData(hash.value, const_cast<PUCHAR>(image.bytes().data() + cursor), length, 0), "unable to hash PE bytes");
        cursor += length;
    }
    std::array<std::uint8_t, 32> digest{};
    check_status(BCryptFinishHash(hash.value, digest.data(), static_cast<ULONG>(digest.size()), 0), "unable to finish PE SHA-256");
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (const auto value : digest) output << std::setw(2) << static_cast<unsigned>(value);
    return {output.str(), image.machine(), image.timestamp(), image.image_size(), image.bytes().size()};
}

std::optional<std::uint64_t> resolve_rip_relative(std::span<const std::uint8_t> instruction,
    std::uint64_t instruction_address, std::size_t displacement_offset, std::size_t instruction_length) noexcept {
    if (!instruction_length || instruction_length > instruction.size() || !fits(displacement_offset, 4, instruction_length)) return std::nullopt;
    const auto next = add(instruction_address, instruction_length);
    if (!next) return std::nullopt;
    std::uint32_t raw{};
    for (std::size_t i = 0; i < 4; ++i) raw |= static_cast<std::uint32_t>(instruction[displacement_offset + i]) << (i * 8);
    const auto displacement = std::bit_cast<std::int32_t>(raw);
    if (displacement >= 0) return add(*next, static_cast<std::uint64_t>(displacement));
    const auto magnitude = static_cast<std::uint64_t>(-static_cast<std::int64_t>(displacement));
    if (magnitude > *next) return std::nullopt;
    return *next - magnitude;
}

std::optional<std::uint64_t> resolve_pointer_chain(const MemoryReader& reader, std::uint64_t root,
    std::span<const std::uint64_t> offsets, std::uint64_t final_offset) noexcept {
    if (!reader || !root) return std::nullopt;
    std::uint64_t cursor = root;
    try {
        for (const auto offset : offsets) {
            const auto address = add(cursor, offset);
            if (!address || !add(*address, 7)) return std::nullopt;
            std::array<std::uint8_t, 8> bytes{};
            if (!reader(*address, bytes)) return std::nullopt;
            cursor = 0;
            for (std::size_t i = 0; i < bytes.size(); ++i) cursor |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
            if (!cursor) return std::nullopt;
        }
        return add(cursor, final_offset);
    } catch (...) {
        return std::nullopt;
    }
}

SectionDiff compare_sections(const PeImage& before, const PeImage& after, std::string_view section_name, std::size_t window_size) {
    if (!window_size) throw std::runtime_error("diff window size must be positive");
    const auto* left = before.section(section_name);
    const auto* right = after.section(section_name);
    const auto left_bytes = left ? before.section_bytes(*left) : std::span<const std::uint8_t>{};
    const auto right_bytes = right ? after.section_bytes(*right) : std::span<const std::uint8_t>{};
    SectionDiff result{std::string(section_name), left != nullptr, right != nullptr, left_bytes.size(), right_bytes.size(), 0, {}};
    const auto length = std::max(left_bytes.size(), right_bytes.size());
    for (std::size_t offset = 0; offset < length;) {
        const auto left_size = offset < left_bytes.size() ? std::min(window_size, left_bytes.size() - offset) : 0;
        const auto right_size = offset < right_bytes.size() ? std::min(window_size, right_bytes.size() - offset) : 0;
        std::size_t equal = 0;
        for (std::size_t i = 0; i < std::min(left_size, right_size); ++i) if (left_bytes[offset + i] == right_bytes[offset + i]) ++equal;
        result.windows.push_back({left && offset < left_bytes.size() ? static_cast<std::uint32_t>(left->rva + offset) : 0,
            right && offset < right_bytes.size() ? static_cast<std::uint32_t>(right->rva + offset) : 0,
            offset, left_size, right_size, equal, left_size == right_size && equal == left_size});
        result.equal_bytes += equal;
        const auto step = std::min(window_size, length - offset);
        offset += step;
    }
    return result;
}

SignatureComparison rescan_signature(const PeImage& before, const PeImage& after, const Pattern& pattern, std::string_view section_name) {
    SignatureComparison result{scan(before, pattern, section_name), scan(after, pattern, section_name), RescanStatus::missing, std::nullopt};
    if (result.before.empty() || result.after.empty()) return result;
    if (result.before.size() != 1 || result.after.size() != 1) { result.status = RescanStatus::ambiguous; return result; }
    result.rva_delta = static_cast<std::int64_t>(result.after[0].rva) - result.before[0].rva;
    result.status = *result.rva_delta == 0 ? RescanStatus::unchanged : RescanStatus::relocated;
    return result;
}

} // namespace lab
