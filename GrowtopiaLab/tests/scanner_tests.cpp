#include "lab/scanner.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

template <typename F> void require_throws(F&& action, const char* message) {
    try { action(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error(message);
}

void put(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint64_t value, std::size_t width) {
    for (std::size_t i = 0; i < width; ++i) bytes.at(offset + i) = static_cast<std::uint8_t>(value >> (8 * i));
}

std::vector<std::uint8_t> fixture(std::size_t signature_offset = 16, std::uint32_t text_rva = 0x1000) {
    std::vector<std::uint8_t> bytes(0x600);
    put(bytes, 0, 0x5a4d, 2);
    put(bytes, 0x3c, 0x80, 4);
    put(bytes, 0x80, 0x4550, 4);
    put(bytes, 0x84, 0x8664, 2);
    put(bytes, 0x86, 2, 2);
    put(bytes, 0x88, 0x12345678, 4);
    put(bytes, 0x94, 0xf0, 2);
    put(bytes, 0x98, 0x20b, 2);
    put(bytes, 0xb0, 0x140000000ULL, 8);
    put(bytes, 0xd0, 0x5000, 4);
    put(bytes, 0xd4, 0x200, 4);
    put(bytes, 0x104, 16, 4);
    const std::size_t text = 0x188;
    const std::string text_name = ".text";
    std::copy(text_name.begin(), text_name.end(), bytes.begin() + text);
    put(bytes, text + 8, 0x200, 4);
    put(bytes, text + 12, text_rva, 4);
    put(bytes, text + 16, 0x200, 4);
    put(bytes, text + 20, 0x200, 4);
    put(bytes, text + 36, 0x60000020, 4);
    const std::size_t data = text + 40;
    const std::string data_name = ".data";
    std::copy(data_name.begin(), data_name.end(), bytes.begin() + data);
    put(bytes, data + 8, 0x200, 4);
    put(bytes, data + 12, 0x4000, 4);
    put(bytes, data + 16, 0x200, 4);
    put(bytes, data + 20, 0x400, 4);
    put(bytes, data + 36, 0xc0000040, 4);
    std::fill(bytes.begin() + 0x200, bytes.begin() + 0x400, std::uint8_t{0x90});
    const std::array<std::uint8_t, 7> signature{0x48, 0x8b, 0x05, 0x12, 0x34, 0x56, 0x78};
    std::copy(signature.begin(), signature.end(), bytes.begin() + 0x200 + signature_offset);
    std::copy(signature.begin(), signature.end(), bytes.begin() + 0x400 + 8);
    return bytes;
}

void test_pe_and_scans() {
    const auto image = lab::PeImage::parse(fixture());
    require(image.machine() == 0x8664 && image.timestamp() == 0x12345678, "PE identity mismatch");
    require(image.image_base() == 0x140000000ULL && image.image_size() == 0x5000, "PE layout mismatch");
    require(image.sections().size() == 2, "section count mismatch");
    const auto pattern = lab::Pattern::parse("48 8b 05 ?? ? ?? ??");
    const auto matches = lab::scan(image, pattern);
    require(matches.size() == 1 && matches[0].rva == 0x1010 && matches[0].file_offset == 0x210, "masked match incorrect");
    require(lab::scan(image, pattern, "").size() == 1, "executable filter scanned data");
    require(lab::scan(image, pattern, ".data").size() == 1, "explicit data scan failed");
    require(lab::scan(image, lab::Pattern::parse("DE AD BE EF")).empty(), "missing signature matched");
    require_throws([] { (void)lab::Pattern::parse("?? ??"); }, "all-wildcard signature accepted");
    require_throws([&] { (void)lab::scan(image, lab::Pattern{{std::nullopt, std::nullopt}}); }, "manually constructed all-wildcard signature accepted");
    require(image.rva_to_file_offset(0x1010, 7) == 0x210, "RVA mapping incorrect");
    require(!image.rva_to_file_offset(0x11ff, 2), "RVA mapping crossed section boundary");
    require(!image.rva_to_file_offset(0x3000), "unbacked RVA was mapped");
    auto bytes = fixture();
    std::copy_n(bytes.begin() + 0x210, 7, bytes.begin() + 0x240);
    require(lab::scan(lab::PeImage::parse(std::move(bytes)), pattern).size() == 2, "ambiguous matches were hidden");
    require_throws([] { (void)lab::Pattern::parse(""); }, "empty pattern accepted");
    require_throws([] { (void)lab::Pattern::parse("4G 0F"); }, "invalid hex accepted");
    require_throws([] { (void)lab::Pattern::parse("AABB"); }, "unseparated pattern accepted");
}

void test_scan_match_budget() {
    auto bytes = fixture();
    constexpr std::size_t raw_size = 0x20000;
    bytes.resize(0x200 + raw_size, 0);
    put(bytes, 0x86, 1, 2);
    put(bytes, 0xd0, 0x22000, 4);
    put(bytes, 0x188 + 8, raw_size, 4);
    put(bytes, 0x188 + 16, raw_size, 4);
    std::fill(bytes.begin() + 0x200, bytes.end(), std::uint8_t{0x90});
    std::fill_n(bytes.begin() + 0x200, lab::scan_match_limit, std::uint8_t{0});
    const auto exact = lab::PeImage::parse(bytes);
    const auto matches = lab::scan(exact, lab::Pattern::parse("00"));
    require(matches.size() == lab::scan_match_limit, "match budget boundary lost complete results");
    require(matches.front().rva == 0x1000 && matches.back().rva == 0x1000 + lab::scan_match_limit - 1,
        "match budget boundary reported incorrect locations");
    bytes[0x200 + lab::scan_match_limit] = 0;
    const auto broad = lab::PeImage::parse(std::move(bytes));
    try {
        (void)lab::scan(broad, lab::Pattern::parse("00"));
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()).find("signature too broad; refine it") != std::string::npos,
            "match budget failure did not explain how to recover");
        return;
    }
    throw std::runtime_error("scan exceeded its match budget without failing");
}

void test_pe_rejection() {
    require_throws([] { (void)lab::PeImage::parse({0x4d, 0x5a}); }, "truncated DOS header accepted");
    auto bytes = fixture();
    put(bytes, 0x3c, 0xfffffffc, 4);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "invalid NT offset accepted");
    bytes = fixture();
    put(bytes, 0x98, 0x10b, 2);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "PE32 accepted as PE32+");
    bytes = fixture();
    put(bytes, 0x188 + 20, 0x5ff, 4);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "truncated section accepted");
    bytes = fixture();
    put(bytes, 0x188 + 12, 0xfffffff0, 4);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "overflowing virtual section accepted");
    bytes = fixture();
    put(bytes, 0x188 + 40 + 20, 0x300, 4);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "overlapping raw sections accepted");
    bytes = fixture();
    put(bytes, 0x104, 17, 4);
    require_throws([&] { (void)lab::PeImage::parse(bytes); }, "out-of-header data directory accepted");
}

void test_rip_resolution() {
    const std::array<std::uint8_t, 7> negative{0x48, 0x8b, 0x05, 0xf9, 0xff, 0xff, 0xff};
    require(lab::resolve_rip_relative(negative, 0x1000, 3, 7) == 0x1000, "signed RIP displacement incorrect");
    const std::array<std::uint8_t, 7> positive{0x48, 0x8b, 0x05, 0x10, 0x00, 0x00, 0x00};
    require(lab::resolve_rip_relative(positive, 0x1000, 3, 7) == 0x1017, "positive RIP displacement incorrect");
    require(!lab::resolve_rip_relative(negative, 0, 3, 6), "truncated displacement accepted");
    require(!lab::resolve_rip_relative(negative, 0xffffffffffffffffULL, 3, 7), "RIP address overflow accepted");
    const std::array<std::uint8_t, 7> underflow{0x48, 0x8b, 0x05, 0x00, 0xff, 0xff, 0xff};
    require(!lab::resolve_rip_relative(underflow, 0, 3, 7), "RIP address underflow accepted");
}

void test_pointer_chains() {
    const lab::MemoryReader reader = [](std::uint64_t address, std::span<std::uint8_t> bytes) {
        std::uint64_t value = address == 0x1010 ? 0x2000 : address == 0x2020 ? 0x3000 : 0;
        if (!value || bytes.size() != 8) return false;
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(value >> (i * 8));
        return true;
    };
    const std::array<std::uint64_t, 2> offsets{0x10, 0x20};
    require(lab::resolve_pointer_chain(reader, 0x1000, offsets, 8) == 0x3008, "pointer chain resolution incorrect");
    require(!lab::resolve_pointer_chain(reader, 0, offsets), "null root accepted");
    require(!lab::resolve_pointer_chain(reader, 0xfffffffffffffff8ULL, offsets), "pointer addition overflow accepted");
    require(!lab::resolve_pointer_chain(reader, 0x4000, offsets), "invalid pointer read accepted");
    const lab::MemoryReader null_reader = [](std::uint64_t, std::span<std::uint8_t> bytes) { std::fill(bytes.begin(), bytes.end(), std::uint8_t{0}); return true; };
    require(!lab::resolve_pointer_chain(null_reader, 0x1000, offsets), "null pointer read accepted");
    const lab::MemoryReader throwing_reader = [](std::uint64_t, std::span<std::uint8_t>) -> bool { throw std::runtime_error("read failed"); };
    require(!lab::resolve_pointer_chain(throwing_reader, 0x1000, offsets), "reader exception escaped");
    require(!lab::resolve_pointer_chain(reader, 0xffffffffffffffffULL, {}, 1), "final offset overflow accepted");
    const std::array<std::uint64_t, 1> zero_offset{0};
    require(!lab::resolve_pointer_chain(reader, 0xfffffffffffffffcULL, zero_offset), "pointer read extent overflow accepted");
}

void test_version_rescan_and_diff() {
    const auto before = lab::PeImage::parse(fixture(16));
    const auto after = lab::PeImage::parse(fixture(80, 0x2000));
    const auto pattern = lab::Pattern::parse("48 8B 05 ?? ?? ?? ??");
    const auto moved = lab::rescan_signature(before, after, pattern);
    require(moved.status == lab::RescanStatus::relocated && moved.rva_delta == 0x1040, "moved signature not recovered");
    const auto same = lab::rescan_signature(before, before, pattern);
    require(same.status == lab::RescanStatus::unchanged && same.rva_delta == 0, "unchanged signature not recognized");
    auto duplicated = fixture();
    std::copy_n(duplicated.begin() + 0x210, 7, duplicated.begin() + 0x240);
    require(lab::rescan_signature(before, lab::PeImage::parse(duplicated), pattern).status == lab::RescanStatus::ambiguous, "ambiguous rescan accepted");
    require(lab::rescan_signature(before, after, lab::Pattern::parse("FE ED FA CE")).status == lab::RescanStatus::missing, "missing rescan accepted");
    const auto diff = lab::compare_sections(before, after, ".text", 64);
    require(diff.windows.size() == 8 && diff.equal_bytes == 498, "binary diff byte accounting incorrect");
    require(!diff.windows[0].identical && !diff.windows[1].identical && diff.windows[2].identical, "diff windows incorrect");
    require(diff.windows[0].before_rva == 0x1000 && diff.windows[0].after_rva == 0x2000, "diff RVA metadata incorrect");
    require_throws([&] { (void)lab::compare_sections(before, after, ".text", 0); }, "zero diff window accepted");
    const auto first = lab::fingerprint(before);
    const auto second = lab::fingerprint(after);
    require(first.sha256.size() == 64 && first.sha256 != second.sha256, "SHA-256 fingerprint mismatch");
    require(first.sha256 == lab::fingerprint(before).sha256, "SHA-256 is not deterministic");
    require(first.file_size == 0x600 && first.image_size == 0x5000, "fingerprint metadata incorrect");
}

} // namespace

int main() {
    try {
        test_pe_and_scans();
        test_scan_match_budget();
        test_pe_rejection();
        test_rip_resolution();
        test_pointer_chains();
        test_version_rescan_and_diff();
        std::cout << "scanner tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "scanner tests failed: " << error.what() << '\n';
        return 1;
    }
}
