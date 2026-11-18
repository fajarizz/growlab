#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "lab/runtime.hpp"
#include "lab/scanner.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
ID3D11Device* device{};
ID3D11DeviceContext* device_context{};
IDXGISwapChain* swap_chain{};
ID3D11RenderTargetView* render_target{};
UINT resize_width{}, resize_height{};
float dpi_scale = 1.0f;
ImFont* title_font{};
ImFont* mono_font{};
HWND main_window{};
const ImVec4 ink{0.09f, 0.15f, 0.17f, 1.0f};
const ImVec4 muted{0.30f, 0.38f, 0.40f, 1.0f};
const ImVec4 teal{0.00f, 0.35f, 0.36f, 1.0f};
const ImVec4 amber{0.46f, 0.27f, 0.03f, 1.0f};
const ImVec4 red{0.67f, 0.12f, 0.14f, 1.0f};

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::filesystem::path path_from_utf8(const char* text) {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (count <= 0) throw std::runtime_error("The file path is not valid UTF-8.");
    std::wstring wide(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide.data(), count);
    wide.resize(static_cast<std::size_t>(count - 1));
    return wide;
}

template<std::size_t N> void copy_text(std::array<char, N>& target, const std::string& text) {
    const auto length = std::min(text.size(), N - 1);
    std::memcpy(target.data(), text.data(), length);
    target[length] = '\0';
}

std::optional<std::filesystem::path> choose_file(bool dll) {
    std::array<wchar_t, 32768> file{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = main_window;
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.lpstrFilter = dll ? L"Dynamic libraries (*.dll)\0*.dll\0All files\0*.*\0" : L"Executables (*.exe)\0*.exe\0All files\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::optional<std::filesystem::path>(file.data()) : std::nullopt;
}

enum class JobKind { processes, runtime, inspect, scan, compare };
struct JobResult {
    JobKind kind{};
    std::string message;
    bool failed{};
    std::uint32_t pid{};
    std::vector<lab::ProcessInfo> processes;
    lab::RuntimeResult runtime;
    std::shared_ptr<lab::PeImage> image;
    std::optional<lab::ImageFingerprint> fingerprint;
    std::vector<lab::ScanMatch> matches;
    std::optional<lab::SectionDiff> diff;
    std::optional<lab::SignatureComparison> comparison;
    std::string current_source, previous_source, pattern_source, section_source;
    std::optional<lab::ImageFingerprint> previous_fingerprint, current_fingerprint;
};

struct AppState {
    std::vector<lab::ProcessInfo> processes;
    std::uint32_t selected_pid{};
    std::uint32_t channel_pid{};
    lab::RuntimeResult runtime;
    bool channel_checked{};
    std::array<char, 4096> dll_path{}, current_path{}, before_path{};
    std::array<char, 128> alias{};
    std::array<char, 4096> pattern{};
    std::array<char, 32> section{};
    std::shared_ptr<lab::PeImage> image;
    std::optional<lab::ImageFingerprint> fingerprint;
    std::vector<lab::ScanMatch> matches;
    std::optional<lab::SectionDiff> diff;
    std::optional<lab::SignatureComparison> comparison;
    std::string identity_source, scan_source, scan_pattern, scan_section;
    std::string comparison_current_source, comparison_previous_source, comparison_pattern, comparison_section;
    std::optional<lab::ImageFingerprint> comparison_previous_fingerprint, comparison_current_fingerprint;
    std::future<JobResult> work;
    std::string busy_label, notice = "Choose a process to inspect its injected name worker.";
    bool notice_error{}, scan_completed{}, select_scanner{}, smoke_test{}, initial_tab{true};

    [[nodiscard]] bool busy() const { return work.valid(); }

    void invalidate_comparison() {
        diff.reset(); comparison.reset();
        comparison_previous_fingerprint.reset(); comparison_current_fingerprint.reset();
        comparison_current_source.clear(); comparison_previous_source.clear();
        comparison_pattern.clear(); comparison_section.clear();
    }

    void invalidate_scan() {
        matches.clear(); scan_completed = false;
        scan_source.clear(); scan_pattern.clear(); scan_section.clear();
        invalidate_comparison();
    }

    void invalidate_current() {
        image.reset(); fingerprint.reset(); identity_source.clear();
        invalidate_scan();
    }

    void invalidate_channel() {
        channel_checked = false; channel_pid = 0; runtime = {};
    }

    template<class Work> void start(JobKind kind, const char* label, Work operation) {
        if (busy()) return;
        if (kind == JobKind::runtime) invalidate_channel();
        else if (kind == JobKind::inspect || kind == JobKind::scan) invalidate_current();
        else if (kind == JobKind::compare) invalidate_comparison();
        busy_label = label;
        work = std::async(std::launch::async, [kind, operation = std::move(operation)]() mutable {
            try {
                auto result = operation();
                result.kind = kind;
                return result;
            } catch (const std::exception& error) {
                JobResult result;
                result.kind = kind;
                result.failed = true;
                result.message = error.what();
                return result;
            }
        });
    }

    void poll() {
        if (!busy() || work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto result = work.get();
        notice_error = result.failed;
        if (result.failed) {
            if (result.kind == JobKind::runtime) invalidate_channel();
            else if (result.kind == JobKind::inspect || result.kind == JobKind::scan) invalidate_current();
            else if (result.kind == JobKind::compare) invalidate_comparison();
            notice = result.message;
            return;
        }
        notice = result.message;
        switch (result.kind) {
        case JobKind::processes:
            processes = std::move(result.processes);
            if (std::none_of(processes.begin(), processes.end(), [this](const auto& p) { return p.pid == selected_pid; })) {
                selected_pid = 0;
                invalidate_channel();
            }
            break;
        case JobKind::runtime:
            if (selected_pid == result.pid) {
                runtime = std::move(result.runtime);
                channel_pid = result.pid;
                channel_checked = true;
                notice_error = !runtime.ok;
                notice = runtime.message;
            }
            break;
        case JobKind::inspect:
            image = std::move(result.image);
            fingerprint = std::move(result.fingerprint);
            identity_source = std::move(result.current_source);
            break;
        case JobKind::scan:
            image = std::move(result.image);
            fingerprint = std::move(result.fingerprint);
            identity_source = result.current_source;
            matches = std::move(result.matches);
            scan_source = std::move(result.current_source);
            scan_pattern = std::move(result.pattern_source);
            scan_section = std::move(result.section_source);
            scan_completed = true;
            break;
        case JobKind::compare:
            diff = std::move(result.diff);
            comparison = std::move(result.comparison);
            comparison_previous_source = std::move(result.previous_source);
            comparison_current_source = std::move(result.current_source);
            comparison_pattern = std::move(result.pattern_source);
            comparison_section = std::move(result.section_source);
            comparison_previous_fingerprint = std::move(result.previous_fingerprint);
            comparison_current_fingerprint = std::move(result.current_fingerprint);
            break;
        }
    }

    void refresh() {
        start(JobKind::processes, "Refreshing processes", [] {
            JobResult result;
            result.processes = lab::enumerate_targets();
            result.message = result.processes.empty() ? "No Growtopia or fixture process is running. Start one, then refresh." : "Process list refreshed. Select the process you want to test.";
            return result;
        });
    }
};

void section_heading(const char* label) {
    ImGui::Spacing();
    ImGui::Spacing();
    ImGui::SeparatorText(label);
    ImGui::Spacing();
}

void data_text(const std::string& text) {
    ImGui::PushFont(mono_font);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopFont();
}

bool path_input(const char* label, std::array<char, 4096>& value, bool dll = false) {
    ImGui::TextUnformatted(label);
    const std::string id = "##" + std::string(label);
    ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - 96.0f * dpi_scale));
    bool changed = ImGui::InputText(id.c_str(), value.data(), value.size());
    ImGui::SameLine();
    const std::string button = "Browse##" + std::string(label);
    if (ImGui::Button(button.c_str(), ImVec2(84 * dpi_scale, 0))) {
        if (const auto selected = choose_file(dll)) {
            const auto selected_text = utf8(selected->wstring());
            changed = selected_text != value.data() || changed;
            copy_text(value, selected_text);
        }
    }
    return changed;
}

void runtime_operation(AppState& state, const char* label, int operation) {
    const auto pid = state.selected_pid;
    const std::string name = state.alias.data();
    const std::string dll = state.dll_path.data();
    state.start(JobKind::runtime, label, [pid, name, dll, operation] {
        JobResult result;
        result.pid = pid;
        if (operation == 0) {
            result.runtime = lab::inject_library(pid, path_from_utf8(dll.c_str()));
            if (result.runtime.ok) result.runtime = lab::request_status(pid);
        } else if (operation == 1) result.runtime = lab::request_status(pid);
        else if (operation == 2) result.runtime = lab::set_display_name(pid, name);
        else result.runtime = lab::reset_display_name(pid);
        return result;
    });
}

void draw_name_panel(AppState& state) {
    section_heading("Target process");
    std::string selected = "Select a running process";
    for (const auto& process : state.processes)
        if (process.pid == state.selected_pid) selected = utf8(process.name) + "  /  PID " + std::to_string(process.pid);
    ImGui::BeginDisabled(state.busy());
    ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - 148 * dpi_scale));
    if (ImGui::BeginCombo("##process", selected.c_str())) {
        for (const auto& process : state.processes) {
            const auto label = utf8(process.name) + "  /  PID " + std::to_string(process.pid);
            if (ImGui::Selectable(label.c_str(), process.pid == state.selected_pid)) {
                state.selected_pid = process.pid;
                state.invalidate_channel();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh processes", ImVec2(136 * dpi_scale, 0))) state.refresh();
    ImGui::EndDisabled();
    for (const auto& process : state.processes) if (process.pid == state.selected_pid) {
        ImGui::PushStyleColor(ImGuiCol_Text, muted);
        ImGui::TextWrapped("%s", utf8(process.path).c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();
    path_input("Name worker DLL", state.dll_path, true);
    ImGui::BeginDisabled(state.busy() || state.selected_pid == 0);
    if (ImGui::Button("Inject DLL", ImVec2(120 * dpi_scale, 0))) runtime_operation(state, "Injecting name worker", 0);
    ImGui::SameLine();
    if (ImGui::Button("Read worker status")) runtime_operation(state, "Reading name worker", 1);
    ImGui::EndDisabled();

    section_heading("Local display name");
    const bool supported = state.channel_checked && state.channel_pid == state.selected_pid && state.runtime.ok && state.runtime.supported;
    ImGui::TextColored(supported ? teal : amber, "%s", supported ? "Verified test binding connected" : "Growtopia name binding unverified");
    ImGui::TextWrapped("The fixture supports changing and restoring its displayed name. Growtopia writes stay disabled until its name location and update method are verified.");
    if (supported) {
        ImGui::Spacing();
        ImGui::TextUnformatted("Current name"); ImGui::SameLine(150 * dpi_scale); data_text(state.runtime.current_name);
        ImGui::TextUnformatted("Original name"); ImGui::SameLine(150 * dpi_scale); data_text(state.runtime.original_name);
    }
    ImGui::Spacing();
    ImGui::TextUnformatted("New display name");
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 440 * dpi_scale));
    ImGui::InputTextWithHint("##alias", "Enter a local alias", state.alias.data(), state.alias.size());
    ImGui::TextColored(muted, "1-32 printable ASCII characters");
    ImGui::BeginDisabled(state.busy() || !supported || !lab::detail::valid_alias(state.alias.data()));
    if (ImGui::Button("Apply name", ImVec2(120 * dpi_scale, 0))) runtime_operation(state, "Applying display name", 2);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(state.busy() || !supported);
    if (ImGui::Button("Restore original")) runtime_operation(state, "Restoring display name", 3);
    ImGui::EndDisabled();
    section_heading("Start a controlled test");
    ImGui::TextWrapped("Run GrowtopiaLabFixture.exe beside this app. Refresh processes, select the fixture, inject GrowtopiaName.dll, then apply and restore a name. The fixture's window title shows the change.");
}

void draw_matches(const std::vector<lab::ScanMatch>& matches) {
    if (!ImGui::BeginTable("matches", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY, ImVec2(0, 150 * dpi_scale))) return;
    ImGui::TableSetupColumn("Section"); ImGui::TableSetupColumn("RVA"); ImGui::TableSetupColumn("File offset"); ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(matches.size()));
    while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const auto& match = matches[static_cast<std::size_t>(i)];
        ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(match.section.c_str());
        ImGui::TableNextColumn(); ImGui::Text("0x%08X", match.rva);
        ImGui::TableNextColumn(); ImGui::Text("0x%08llX", static_cast<unsigned long long>(match.file_offset));
    }
    ImGui::EndTable();
}

bool section_has_no_file_bytes(const lab::PeImage& image, const std::string& section) {
    if (!section.empty()) {
        const auto* selected = image.section(section);
        return selected && selected->raw_size == 0;
    }
    bool found_executable = false;
    for (const auto& candidate : image.sections()) if (candidate.executable()) {
        found_executable = true;
        if (candidate.raw_size != 0) return false;
    }
    return found_executable;
}

constexpr const char* no_file_bytes_message =
    "Selected section has no bytes in this file; use a loaded-code analysis snapshot.";

void draw_fingerprint(const char* label, const std::string& path, const lab::ImageFingerprint& fingerprint) {
    ImGui::TextWrapped("%s: %s", label, path.c_str());
    ImGui::PushFont(mono_font);
    ImGui::TextWrapped("SHA-256: %s", fingerprint.sha256.c_str());
    ImGui::PopFont();
    ImGui::TextColored(muted, "Machine 0x%04X    Image %u bytes    File %llu bytes    Timestamp 0x%08X", fingerprint.machine, fingerprint.image_size, static_cast<unsigned long long>(fingerprint.file_size), fingerprint.timestamp);
}

void draw_scanner_panel(AppState& state) {
    section_heading("Executable identity");
    if (path_input("Current executable", state.current_path)) {
        state.invalidate_current();
        state.notice = "Current executable changed. Inspect or scan the new input.";
        state.notice_error = false;
    }
    ImGui::BeginDisabled(state.busy() || !state.current_path[0]);
    if (ImGui::Button("Inspect executable")) {
        const std::string source = state.current_path.data(), section = state.section.data();
        state.start(JobKind::inspect, "Reading executable identity", [source, section] {
            JobResult result;
            result.current_source = source;
            result.image = std::make_shared<lab::PeImage>(lab::PeImage::load(path_from_utf8(source.c_str())));
            result.fingerprint = lab::fingerprint(*result.image);
            result.message = section_has_no_file_bytes(*result.image, section) ? no_file_bytes_message : "Executable parsed. The SHA-256 identifies this exact file.";
            return result;
        });
    }
    ImGui::EndDisabled();
    if (state.fingerprint) {
        ImGui::Spacing();
        draw_fingerprint("Identity file", state.identity_source, *state.fingerprint);
        if (state.image && section_has_no_file_bytes(*state.image, state.section.data())) {
            ImGui::PushStyleColor(ImGuiCol_Text, amber);
            ImGui::TextWrapped("%s", no_file_bytes_message);
            ImGui::PopStyleColor();
        }
    }
    section_heading("Signature scan");
    ImGui::TextUnformatted("Byte pattern");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##pattern", "Example: 48 8B 05 ?? ?? ?? ??  (a candidate, not a known name signature)", state.pattern.data(), state.pattern.size())) {
        state.invalidate_scan();
        state.notice = "Pattern changed. Run the signature search or comparison again.";
        state.notice_error = false;
    }
    ImGui::TextUnformatted("Section");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(112 * dpi_scale);
    if (ImGui::InputText("##section", state.section.data(), state.section.size())) {
        state.invalidate_scan();
        state.notice = "Section changed. Run the signature search or comparison again.";
        state.notice_error = false;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(state.busy() || !state.current_path[0] || !state.pattern[0]);
    if (ImGui::Button("Find signature")) {
        const std::string source = state.current_path.data();
        const std::string pattern = state.pattern.data(), section = state.section.data();
        state.start(JobKind::scan, "Scanning executable bytes", [source, pattern, section] {
            JobResult result;
            result.current_source = source;
            result.pattern_source = pattern;
            result.section_source = section;
            result.image = std::make_shared<lab::PeImage>(lab::PeImage::load(path_from_utf8(source.c_str())));
            if (section_has_no_file_bytes(*result.image, section)) throw std::runtime_error(no_file_bytes_message);
            result.fingerprint = lab::fingerprint(*result.image);
            result.matches = lab::scan(*result.image, lab::Pattern::parse(pattern), section);
            result.message = "Signature search finished. Matches are candidates; no process memory was changed.";
            return result;
        });
    }
    ImGui::EndDisabled();
    if (state.scan_completed) {
        ImGui::Spacing();
        ImGui::TextWrapped("Scanned file: %s", state.scan_source.c_str());
        ImGui::TextWrapped("Pattern: %s", state.scan_pattern.c_str());
        ImGui::TextWrapped("Section: %s", state.scan_section.empty() ? "all executable sections" : state.scan_section.c_str());
        const auto count = state.matches.size();
        ImGui::TextColored(count == 1 ? teal : amber, "%llu %s", static_cast<unsigned long long>(count), count == 1 ? "candidate - requires validation" : "matches - no unique binding");
        if (count) draw_matches(state.matches);
    }
    section_heading("Compare versions");
    if (path_input("Previous executable", state.before_path)) {
        state.invalidate_comparison();
        state.notice = "Previous executable changed. Run the comparison again.";
        state.notice_error = false;
    }
    ImGui::BeginDisabled(state.busy() || !state.before_path[0] || !state.current_path[0]);
    if (ImGui::Button("Compare and rescan")) {
        const std::string before = state.before_path.data(), after = state.current_path.data();
        const std::string pattern = state.pattern.data(), section = state.section.data();
        state.start(JobKind::compare, "Comparing versions", [before, after, pattern, section] {
            JobResult result;
            if (section.empty()) throw std::runtime_error("Choose a named section, such as .text, for version comparison.");
            result.previous_source = before;
            result.current_source = after;
            result.pattern_source = pattern;
            result.section_source = section;
            const auto old_image = lab::PeImage::load(path_from_utf8(before.c_str())), new_image = lab::PeImage::load(path_from_utf8(after.c_str()));
            if (section_has_no_file_bytes(old_image, section) || section_has_no_file_bytes(new_image, section)) throw std::runtime_error(no_file_bytes_message);
            result.previous_fingerprint = lab::fingerprint(old_image);
            result.current_fingerprint = lab::fingerprint(new_image);
            result.diff = lab::compare_sections(old_image, new_image, section);
            if (!pattern.empty()) result.comparison = lab::rescan_signature(old_image, new_image, lab::Pattern::parse(pattern), section);
            result.message = "Version comparison finished. Relocated signatures still need semantic and runtime validation.";
            return result;
        });
    }
    ImGui::EndDisabled();
    if (state.diff) {
        if (state.comparison_previous_fingerprint) draw_fingerprint("Previous file", state.comparison_previous_source, *state.comparison_previous_fingerprint);
        ImGui::Spacing();
        if (state.comparison_current_fingerprint) draw_fingerprint("Current file", state.comparison_current_source, *state.comparison_current_fingerprint);
        ImGui::Spacing();
        ImGui::TextWrapped("Comparison section: %s", state.comparison_section.empty() ? "all executable sections" : state.comparison_section.c_str());
        ImGui::TextWrapped("Comparison pattern: %s", state.comparison_pattern.empty() ? "none (section comparison only)" : state.comparison_pattern.c_str());
        const auto& diff = *state.diff;
        if (!diff.before_present || !diff.after_present) ImGui::TextColored(amber, "Selected section is absent from one or both executables.");
        else {
            const auto unchanged = std::count_if(diff.windows.begin(), diff.windows.end(), [](const auto& w) { return w.identical; });
            ImGui::Text("%llu unchanged / %llu aligned 64-byte windows", static_cast<unsigned long long>(unchanged), static_cast<unsigned long long>(diff.windows.size()));
            ImGui::TextColored(muted, "Previous: %llu bytes    Current: %llu bytes", static_cast<unsigned long long>(diff.before_size), static_cast<unsigned long long>(diff.after_size));
        }
    }
    if (state.comparison) {
        const auto& comparison = *state.comparison;
        const char* label = "Missing signature";
        switch (comparison.status) {
        case lab::RescanStatus::missing: label = "Missing signature"; break;
        case lab::RescanStatus::ambiguous: label = "Ambiguous signature"; break;
        case lab::RescanStatus::unchanged: label = "Unique candidate at unchanged RVA"; break;
        case lab::RescanStatus::relocated: label = "Unique candidate relocated"; break;
        }
        ImGui::TextColored(comparison.after.size() == 1 && comparison.before.size() == 1 ? teal : amber, "%s", label);
        if (comparison.rva_delta) ImGui::Text("RVA delta: %+lld bytes", static_cast<long long>(*comparison.rva_delta));
    }
    ImGui::Spacing();
    ImGui::TextColored(muted, "RVA = address relative to the loaded module. Byte similarity does not prove code equivalence.");
}

void draw_app(AppState& state) {
    state.poll();
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("Growtopia Lab", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PushFont(title_font);
    ImGui::TextUnformatted("Growtopia Lab");
    ImGui::PopFont();
    ImGui::TextColored(muted, "Local display names and version evidence");
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::BeginTabBar("workspace", ImGuiTabBarFlags_NoCloseWithMiddleMouseButton)) {
        if (ImGui::BeginTabItem("Display name", nullptr, state.initial_tab && !state.select_scanner ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (ImGui::BeginChild("name-body", ImVec2(0, -72 * dpi_scale), ImGuiChildFlags_None)) {
                ImGui::BeginDisabled(state.busy());
                draw_name_panel(state);
                ImGui::EndDisabled();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Version scanner", nullptr, state.initial_tab && state.select_scanner ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (ImGui::BeginChild("scan-body", ImVec2(0, -72 * dpi_scale), ImGuiChildFlags_None)) {
                ImGui::BeginDisabled(state.busy());
                draw_scanner_panel(state);
                ImGui::EndDisabled();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        state.initial_tab = false;
    }
    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Text, state.busy() ? teal : state.notice_error ? red : muted);
    ImGui::TextWrapped("%s", state.busy() ? state.busy_label.c_str() : state.notice.c_str());
    ImGui::PopStyleColor();
    ImGui::End();
}

void create_render_target() {
    ID3D11Texture2D* buffer{};
    if (SUCCEEDED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&buffer)))) {
        device->CreateRenderTargetView(buffer, nullptr, &render_target);
        buffer->Release();
    }
}
void destroy_render_target() { if (render_target) { render_target->Release(); render_target = nullptr; } }
bool create_device(HWND window) {
    DXGI_SWAP_CHAIN_DESC description{};
    description.BufferCount = 2;
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.OutputWindow = window;
    description.SampleDesc.Count = 1;
    description.Windowed = TRUE;
    description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL chosen{};
    auto result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &description, &swap_chain, &device, &chosen, &device_context);
    if (FAILED(result)) result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &description, &swap_chain, &device, &chosen, &device_context);
    if (FAILED(result)) return false;
    create_render_target();
    return render_target != nullptr;
}
void destroy_device() {
    destroy_render_target();
    if (swap_chain) swap_chain->Release();
    if (device_context) device_context->Release();
    if (device) device->Release();
}

void configure_style() {
    ImGui::StyleColorsLight();
    auto& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(24, 20);
    style.FramePadding = ImVec2(10, 7);
    style.ItemSpacing = ImVec2(12, 9);
    style.ItemInnerSpacing = ImVec2(8, 6);
    style.WindowRounding = 0;
    style.FrameRounding = 4;
    style.TabRounding = 4;
    style.ScrollbarRounding = 4;
    style.Colors[ImGuiCol_Text] = ink;
    style.Colors[ImGuiCol_TextDisabled] = muted;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.95f, 0.97f, 0.97f, 1);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.95f, 0.97f, 0.97f, 1);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(1, 1, 1, 1);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.87f, 0.94f, 0.94f, 1);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.81f, 0.91f, 0.91f, 1);
    style.Colors[ImGuiCol_Border] = ImVec4(0.65f, 0.74f, 0.75f, 1);
    style.FrameBorderSize = 1;
    style.Colors[ImGuiCol_Button] = ImVec4(0.79f, 0.89f, 0.89f, 1);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.64f, 0.81f, 0.82f, 1);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.48f, 0.72f, 0.73f, 1);
    style.Colors[ImGuiCol_Header] = ImVec4(0.79f, 0.89f, 0.89f, 1);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.64f, 0.81f, 0.82f, 1);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.48f, 0.72f, 0.73f, 1);
    style.Colors[ImGuiCol_Tab] = ImVec4(0.86f, 0.92f, 0.92f, 1);
    style.Colors[ImGuiCol_TabSelected] = ImVec4(0.70f, 0.85f, 0.85f, 1);
    style.Colors[ImGuiCol_TabHovered] = ImVec4(0.64f, 0.81f, 0.82f, 1);
    style.Colors[ImGuiCol_CheckMark] = teal;
    style.Colors[ImGuiCol_NavCursor] = teal;
    style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.45f, 0.75f, 0.75f, 0.6f);
    style.ScaleAllSizes(dpi_scale);
    style.FontSizeBase = 17;
    style.FontScaleDpi = dpi_scale;
}
} // namespace

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI lab_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) return 1;
    switch (message) {
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) { resize_width = LOWORD(lparam); resize_height = HIWORD(lparam); }
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = POINT{static_cast<LONG>(880 * dpi_scale), static_cast<LONG>(620 * dpi_scale)};
        return 0;
    case WM_SYSCOMMAND:
        if ((wparam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command_line, int show_command) {
    ImGui_ImplWin32_EnableDpiAwareness();
    dpi_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    WNDCLASSEXW window_class{sizeof(WNDCLASSEXW), CS_CLASSDC, lab_window_proc, 0, 0, instance, nullptr, LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, L"GrowtopiaLabWindow", nullptr};
    RegisterClassExW(&window_class);
    main_window = CreateWindowW(window_class.lpszClassName, L"Growtopia Lab", WS_OVERLAPPEDWINDOW, 100, 80, static_cast<int>(1080 * dpi_scale), static_cast<int>(850 * dpi_scale), nullptr, nullptr, instance, nullptr);
    if (!main_window || !create_device(main_window)) {
        destroy_device();
        MessageBoxW(nullptr, L"Growtopia Lab could not initialize Direct3D 11.", L"Startup failed", MB_OK | MB_ICONERROR);
        return 1;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    std::array<wchar_t, MAX_PATH> windows_directory{};
    GetWindowsDirectoryW(windows_directory.data(), static_cast<UINT>(windows_directory.size()));
    const auto font_directory = std::filesystem::path(windows_directory.data()) / L"Fonts";
    const auto load_font = [&io, &font_directory](const wchar_t* file, float size) -> ImFont* {
        const auto path = font_directory / file;
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return nullptr;
        return io.Fonts->AddFontFromFileTTF(utf8(path.wstring()).c_str(), size);
    };
    auto* body = load_font(L"segoeui.ttf", 17);
    if (!body) body = io.Fonts->AddFontDefault();
    io.FontDefault = body;
    title_font = load_font(L"seguisb.ttf", 27);
    mono_font = load_font(L"consola.ttf", 15);
    if (!title_font) title_font = body;
    if (!mono_font) mono_font = body;
    configure_style();
    ImGui_ImplWin32_Init(main_window);
    ImGui_ImplDX11_Init(device, device_context);
    AppState state;
    state.select_scanner = command_line && wcsstr(command_line, L"--scanner");
    state.smoke_test = command_line && wcsstr(command_line, L"--smoke-test");
    std::array<wchar_t, 32768> executable{};
    GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    copy_text(state.dll_path, utf8((std::filesystem::path(executable.data()).parent_path() / L"GrowtopiaName.dll").wstring()));
    std::array<wchar_t, 32768> local_appdata{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local_appdata.data(), static_cast<DWORD>(local_appdata.size()));
    copy_text(state.current_path, utf8((std::filesystem::path(local_appdata.data()) / L"Growtopia" / L"Growtopia.exe").wstring()));
    copy_text(state.section, ".text");
    state.refresh();
    ShowWindow(main_window, show_command);
    UpdateWindow(main_window);
    const auto started = std::chrono::steady_clock::now();
    bool done = false;
    while (!done) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message); DispatchMessageW(&message);
            if (message.message == WM_QUIT) done = true;
        }
        if (state.smoke_test && std::chrono::steady_clock::now() - started > std::chrono::seconds(8)) done = true;
        if (done) break;
        if (IsIconic(main_window)) { Sleep(50); continue; }
        if (resize_width && resize_height) {
            destroy_render_target();
            swap_chain->ResizeBuffers(0, resize_width, resize_height, DXGI_FORMAT_UNKNOWN, 0);
            resize_width = resize_height = 0;
            create_render_target();
        }
        ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
        draw_app(state);
        ImGui::Render();
        const float background[]{0.95f, 0.97f, 0.97f, 1};
        device_context->OMSetRenderTargets(1, &render_target, nullptr);
        device_context->ClearRenderTargetView(render_target, background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        swap_chain->Present(1, 0);
    }
    ImGui_ImplDX11_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext();
    destroy_device(); DestroyWindow(main_window); UnregisterClassW(window_class.lpszClassName, instance);
    return 0;
}
