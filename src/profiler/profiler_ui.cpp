#include "profiler/profiler_ui.h"

#include "profiler/profiler.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <string>

namespace vp::profiler::ui {
namespace {

void formatBytes(std::uint64_t bytes, char* out, std::size_t size) {
    if (bytes < 1024ull) {
        std::snprintf(out, size, "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024ull) {
        std::snprintf(out, size, "%.1f KiB", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ull * 1024ull * 1024ull) {
        std::snprintf(out, size, "%.1f MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        std::snprintf(out, size, "%.2f GiB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
}

void drawOverview(const Snapshot& snapshot) {
    const FrameStats& frame = snapshot.frame;
    ImGui::Text("FPS %.1f    interval avg %.2f ms    p95 %.2f ms    max %.2f ms",
                frame.fps, frame.avgIntervalMs, frame.p95IntervalMs, frame.maxIntervalMs);
    ImGui::Text("Overlay work avg %.2f ms    CPU avg %.2f ms    frames %llu",
                frame.avgWorkMs, frame.avgCpuMs,
                static_cast<unsigned long long>(frame.frames));
    ImGui::Text("Last interval %.2f ms    last work %.2f ms    last CPU %.2f ms",
                frame.lastIntervalMs, frame.lastWorkMs, frame.lastCpuMs);

    ImGui::Spacing();
    if (snapshot.frameCount <= 0) {
        ImGui::TextDisabled("No frame samples captured yet.");
        return;
    }

    float graph[kMaxFrameSamples]{};
    float maxMs = 1.0f;
    for (int i = 0; i < snapshot.frameCount; ++i) {
        graph[i] = snapshot.frames[i].intervalMs;
        maxMs = std::max(maxMs, graph[i]);
    }
    maxMs *= 1.2f;

    ImGui::PlotLines("##frameInterval", graph, snapshot.frameCount, 0, "frame interval (ms)",
                     0.0f, maxMs, ImVec2(-1.0f, 150.0f));
    ImGui::TextDisabled("Graph follows the last %d frame boundaries.", snapshot.frameCount);
}

void drawThreads(const Snapshot& snapshot) {
    if (snapshot.threadCount <= 0) {
        ImGui::TextDisabled("No instrumented threads yet.");
        return;
    }

    constexpr ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##profilerThreads", 12, flags, ImVec2(0.0f, 320.0f))) {
        return;
    }

    ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 62.0f);
    ImGui::TableSetupColumn("Frames", ImGuiTableColumnFlags_WidthFixed, 62.0f);
    ImGui::TableSetupColumn("Ticks", ImGuiTableColumnFlags_WidthFixed, 56.0f);
    ImGui::TableSetupColumn("Tasks", ImGuiTableColumnFlags_WidthFixed, 56.0f);
    ImGui::TableSetupColumn("Busy ms", ImGuiTableColumnFlags_WidthFixed, 78.0f);
    ImGui::TableSetupColumn("Idle ms", ImGuiTableColumnFlags_WidthFixed, 78.0f);
    ImGui::TableSetupColumn("Queue", ImGuiTableColumnFlags_WidthFixed, 58.0f);
    ImGui::TableSetupColumn("JNI d/max", ImGuiTableColumnFlags_WidthFixed, 74.0f);
    ImGui::TableSetupColumn("Push", ImGuiTableColumnFlags_WidthFixed, 58.0f);
    ImGui::TableSetupColumn("Pop", ImGuiTableColumnFlags_WidthFixed, 58.0f);
    ImGui::TableSetupColumn("Err", ImGuiTableColumnFlags_WidthFixed, 48.0f);
    ImGui::TableHeadersRow();

    for (int i = 0; i < snapshot.threadCount; ++i) {
        const ThreadSnapshot& thread = snapshot.threads[i];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(thread.name);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(threadKindName(thread.kind));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.frames));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.ticks));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.tasks));
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", thread.busyMs);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", thread.idleMs);
        ImGui::TableNextColumn();
        ImGui::Text("%d", thread.queueDepth);
        ImGui::TableNextColumn();
        ImGui::Text("%d/%d", thread.jniDepth, thread.jniMaxDepth);
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.jniPushes));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.jniPops));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(thread.jniErrors));
    }

    ImGui::EndTable();
}

void drawJni(const Snapshot& snapshot) {
    ImGui::TextWrapped(
        "Each instrumented PushLocalFrame/PopLocalFrame pair is counted per thread. "
        "A leak is reported when a thread ends a frame with local frames still open; "
        "an underflow is a Pop with no matching Push on that thread.");
    ImGui::Spacing();

    if (snapshot.eventCount <= 0) {
        ImGui::TextDisabled("No JNI frame anomalies recorded.");
        return;
    }

    constexpr ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##profilerJniEvents", 6, flags, ImVec2(0.0f, 300.0f))) {
        return;
    }

    ImGui::TableSetupColumn("Seq", ImGuiTableColumnFlags_WidthFixed, 58.0f);
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 76.0f);
    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 118.0f);
    ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthFixed, 120.0f);
    ImGui::TableSetupColumn("Depth", ImGuiTableColumnFlags_WidthFixed, 52.0f);
    ImGui::TableSetupColumn("Site", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();

    for (int i = snapshot.eventCount - 1; i >= 0; --i) {
        const EventSnapshot& event = snapshot.events[i];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(event.sequence));
        ImGui::TableNextColumn();
        ImGui::Text("%.1f ms", event.timeMs);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(eventKindName(event.kind));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(event.thread);
        ImGui::TableNextColumn();
        ImGui::Text("%d", event.depth);
        ImGui::TableNextColumn();
        ImGui::Text("%s:%d", event.file ? event.file : "?", event.line);
    }

    ImGui::EndTable();
}

void drawAllocations(const Snapshot& snapshot) {
    char total[32]{};
    char allocated[32]{};
    char live[32]{};
    formatBytes(snapshot.totalAllocatedBytes, allocated, sizeof(allocated));
    formatBytes(snapshot.liveBytes, live, sizeof(live));
    std::snprintf(total, sizeof(total), "%llu", static_cast<unsigned long long>(snapshot.totalAllocations));

    ImGui::Text("Allocations %s    allocated %s    live %llu (%s)",
                total, allocated,
                static_cast<unsigned long long>(snapshot.liveAllocations), live);
    if (snapshot.droppedAllocSites > 0) {
        ImGui::TextDisabled("Call-site table full; %llu later sites were not recorded.",
                            static_cast<unsigned long long>(snapshot.droppedAllocSites));
    }
    ImGui::TextDisabled("Sites are return addresses in this module; resolve them with addr2line or a PDB.");
    ImGui::Spacing();

    if (snapshot.allocSiteCount <= 0) {
        ImGui::TextDisabled("No allocations recorded yet.");
        return;
    }

    constexpr ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##profilerAllocSites", 6, flags, ImVec2(0.0f, 300.0f))) {
        return;
    }

    ImGui::TableSetupColumn("Call site", ImGuiTableColumnFlags_WidthFixed, 140.0f);
    ImGui::TableSetupColumn("Allocs", ImGuiTableColumnFlags_WidthFixed, 68.0f);
    ImGui::TableSetupColumn("Allocated", ImGuiTableColumnFlags_WidthFixed, 92.0f);
    ImGui::TableSetupColumn("Live", ImGuiTableColumnFlags_WidthFixed, 62.0f);
    ImGui::TableSetupColumn("Live bytes", ImGuiTableColumnFlags_WidthFixed, 92.0f);
    ImGui::TableSetupColumn("Largest", ImGuiTableColumnFlags_WidthFixed, 78.0f);
    ImGui::TableHeadersRow();

    for (int i = 0; i < snapshot.allocSiteCount; ++i) {
        const AllocSiteSnapshot& site = snapshot.allocSites[i];
        char allocatedText[32]{};
        char liveText[32]{};
        char largestText[32]{};
        formatBytes(site.allocatedBytes, allocatedText, sizeof(allocatedText));
        formatBytes(site.liveBytes, liveText, sizeof(liveText));
        formatBytes(site.largest, largestText, sizeof(largestText));

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("0x%llX", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(site.site)));
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(site.allocations));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(allocatedText);
        ImGui::TableNextColumn();
        ImGui::Text("%llu", static_cast<unsigned long long>(site.liveAllocations));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(liveText);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(largestText);
    }

    ImGui::EndTable();
}

} // namespace

void drawPanel(bool* open) {
    if (open == nullptr || !*open) {
        return;
    }

    const Snapshot data = snapshot();
    static char status[512]{};

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(820.0f, 600.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(std::max(24.0f, io.DisplaySize.x - 844.0f), 48.0f),
                            ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("Vesper Profiler##vp-profiler", open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button(data.capturing ? "Pause" : "Resume")) {
        setCapturing(!data.capturing);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset")) {
        reset();
        status[0] = '\0';
    }
    ImGui::SameLine();
    bool trackAllocations = data.allocationTracking;
    if (ImGui::Checkbox("Track allocations", &trackAllocations)) {
        setAllocationTracking(trackAllocations);
    }
    ImGui::SameLine();
    if (ImGui::Button("Export report")) {
        std::filesystem::path directory = ".";
        if (const char* local = std::getenv("LOCALAPPDATA")) {
            directory = std::filesystem::path(local) / "Vesper";
        }
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        const std::string file = (directory / "profiler-report.txt").string();
        if (exportReport(file.c_str())) {
            std::snprintf(status, sizeof(status), "Saved %s", file.c_str());
        } else {
            std::snprintf(status, sizeof(status), "Could not write %s", file.c_str());
        }
    }

    if (status[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", status);
    }

    ImGui::SameLine();
    ImGui::TextDisabled("F9 closes");
    ImGui::Separator();

    if (ImGui::BeginTabBar("##profilerTabs")) {
        if (ImGui::BeginTabItem("Overview")) {
            drawOverview(data);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Threads")) {
            drawThreads(data);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("JNI frames")) {
            drawJni(data);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Allocations")) {
            drawAllocations(data);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

} // namespace vp::profiler::ui
