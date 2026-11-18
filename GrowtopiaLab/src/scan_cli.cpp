#include "lab/scanner.hpp"
#include <iostream>
#include <iomanip>
#include <sstream>

namespace {
std::string ascii(std::wstring_view value) {
    std::string result;
    for (const wchar_t character : value) {
        if (character > 127) throw std::runtime_error("Patterns and PE section names must use ASCII.");
        result.push_back(static_cast<char>(character));
    }
    return result;
}
std::string quoted(std::string_view value) {
    std::ostringstream out; out << '"';
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(c) << std::dec;
        else out << c;
    }
    out << '"'; return out.str();
}
void identity(const lab::PeImage& image) {
    const auto fp = lab::fingerprint(image);
    std::cout << "{\"sha256\":" << quoted(fp.sha256) << ",\"machine\":" << fp.machine
        << ",\"timestamp\":" << fp.timestamp << ",\"image_base\":" << image.image_base()
        << ",\"image_size\":" << fp.image_size << ",\"file_size\":" << fp.file_size << '}';
}
void matches(const std::vector<lab::ScanMatch>& values) {
    std::cout << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) std::cout << ',';
        std::cout << "{\"rva\":" << values[i].rva << ",\"file_offset\":" << values[i].file_offset
            << ",\"section\":" << quoted(values[i].section) << '}';
    }
    std::cout << ']';
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc < 3) {
            std::cerr << "lab-scan inspect <exe>\nlab-scan scan <exe> <hex-pattern> [section]\n"
                "lab-scan compare <before-exe> <after-exe> <hex-pattern> [section]\n";
            return 2;
        }
        const std::wstring command = argv[1];
        const auto before = lab::PeImage::load(argv[2]);
        if (command == L"inspect") {
            std::cout << "{\"identity\":"; identity(before); std::cout << ",\"sections\":[";
            for (std::size_t i = 0; i < before.sections().size(); ++i) {
                const auto& section = before.sections()[i];
                if (i) std::cout << ',';
                std::cout << "{\"name\":" << quoted(section.name) << ",\"rva\":" << section.rva
                    << ",\"raw_size\":" << section.raw_size << ",\"virtual_size\":" << section.virtual_size
                    << ",\"file_offset\":" << section.file_offset << ",\"executable\":" << (section.executable() ? "true" : "false") << '}';
            }
            std::cout << "]}\n"; return 0;
        }
        if (command == L"scan" && argc >= 4) {
            const std::wstring raw_pattern = argv[3];
            const auto pattern = ascii(raw_pattern);
            const std::wstring raw_section = argc >= 5 ? argv[4] : L".text";
            const auto section = ascii(raw_section);
            const auto found = lab::scan(before, lab::Pattern::parse(pattern), section);
            std::cout << "{\"identity\":"; identity(before);
            std::cout << ",\"pattern\":" << quoted(pattern) << ",\"matches\":"; matches(found);
            std::cout << ",\"candidate_status\":" << quoted(found.empty() ? "missing" : found.size() == 1 ? "unique-unverified" : "ambiguous") << "}\n";
            return 0;
        }
        if (command == L"resolve" && argc >= 7) {
            const auto pattern = ascii(argv[3]);
            const auto parse_number = [](const wchar_t* text) {
                std::size_t consumed{};
                const std::wstring value(text);
                const auto number = std::stoull(value, &consumed, 0);
                if (consumed != value.size() || number > 4096) throw std::runtime_error("Instruction offsets and lengths must be 0..4096.");
                return static_cast<std::size_t>(number);
            };
            const auto instruction_offset = parse_number(argv[4]);
            const auto displacement_offset = parse_number(argv[5]);
            const auto instruction_length = parse_number(argv[6]);
            const auto section = ascii(argc >= 8 ? argv[7] : L".text");
            const auto found = lab::scan(before, lab::Pattern::parse(pattern), section);
            if (found.size() != 1) throw std::runtime_error("Relative-address resolution requires exactly one signature match.");
            const auto rva = static_cast<std::uint64_t>(found.front().rva) + instruction_offset;
            if (rva >= before.image_size() || !instruction_length) throw std::runtime_error("Instruction is outside the image.");
            const auto offset = before.rva_to_file_offset(static_cast<std::uint32_t>(rva), instruction_length);
            if (!offset) throw std::runtime_error("Instruction bytes are not present in the selected file.");
            const auto target = lab::resolve_rip_relative(before.bytes().subspan(*offset, instruction_length),
                before.image_base() + rva, displacement_offset, instruction_length);
            if (!target || *target < before.image_base() || *target - before.image_base() >= before.image_size())
                throw std::runtime_error("Relative target is invalid or outside this module.");
            std::cout << "{\"match_rva\":" << found.front().rva << ",\"instruction_rva\":" << rva
                << ",\"target_rva\":" << *target - before.image_base() << ",\"target_address\":" << *target
                << ",\"semantic_validation_required\":true}\n";
            return 0;
        }
        if (command == L"compare" && argc >= 5) {
            const auto after = lab::PeImage::load(argv[3]);
            const std::wstring raw_pattern = argv[4];
            const auto pattern = ascii(raw_pattern);
            const std::wstring raw_section = argc >= 6 ? argv[5] : L".text";
            const auto section = ascii(raw_section);
            const auto migrated = lab::rescan_signature(before, after, lab::Pattern::parse(pattern), section);
            const auto diff = lab::compare_sections(before, after, section);
            const char* states[]{"missing", "ambiguous", "unchanged", "relocated"};
            std::cout << "{\"before\":"; identity(before); std::cout << ",\"after\":"; identity(after);
            std::cout << ",\"status\":" << quoted(states[static_cast<unsigned>(migrated.status)]) << ",\"before_matches\":";
            matches(migrated.before); std::cout << ",\"after_matches\":"; matches(migrated.after);
            std::cout << ",\"equal_aligned_bytes\":" << diff.equal_bytes << ",\"before_section_bytes\":" << diff.before_size
                << ",\"after_section_bytes\":" << diff.after_size << ",\"semantic_validation_required\":true}\n";
            return 0;
        }
        throw std::runtime_error("Unknown command or missing arguments.");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
