#include "profiler/profiler.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <new>

#if defined(_MSC_VER)
#include <intrin.h>
#define VP_RETURN_ADDRESS() _ReturnAddress()
#else
#define VP_RETURN_ADDRESS() __builtin_return_address(0)
#endif

namespace vp::profiler {
namespace {

using Clock = std::chrono::steady_clock;

inline void cpuRelax() noexcept {
#if defined(_MSC_VER)
    YieldProcessor();
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
    __builtin_ia32_pause();
#endif
}

// A spin lock keeps the hot path allocation-free. Critical sections are all
// short fixed-size copies or counter updates.
struct SpinLock {
    std::atomic_flag flag = ATOMIC_FLAG_INIT;

    void lock() noexcept {
        while (flag.test_and_set(std::memory_order_acquire)) {
            cpuRelax();
        }
    }

    void unlock() noexcept {
        flag.clear(std::memory_order_release);
    }
};

SpinLock g_lock;
std::atomic<bool> g_capturing{true};
std::atomic<bool> g_allocTracking{true};
std::atomic<std::uint32_t> g_allocGeneration{1};
std::atomic<std::uint64_t> g_lastFrameBeginNs{0};

const Clock::time_point& startTime() {
    static const Clock::time_point start = Clock::now();
    return start;
}

double nowMs() {
    return std::chrono::duration<double, std::milli>(Clock::now() - startTime()).count();
}

std::uint64_t nowNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - startTime()).count());
}

std::uint64_t threadCpu100ns() {
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exitTime, &kernel, &user)) {
        return 0;
    }

    ULARGE_INTEGER k{};
    ULARGE_INTEGER u{};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    return k.QuadPart + u.QuadPart;
}

const char* eventKindNameImpl(EventKind kind) noexcept {
    switch (kind) {
    case EventKind::JniLeak: return "jni-leak";
    case EventKind::JniUnderflow: return "jni-underflow";
    case EventKind::JniPushFailed: return "jni-push-failed";
    case EventKind::Runtime: return "runtime";
    }
    return "runtime";
}

const char* threadKindNameImpl(ThreadKind kind) noexcept {
    switch (kind) {
    case ThreadKind::Main: return "main";
    case ThreadKind::Worker: return "worker";
    case ThreadKind::Unknown: return "unknown";
    }
    return "unknown";
}

struct ThreadInfo {
    char name[32]{};
    ThreadKind kind = ThreadKind::Unknown;
    unsigned long threadId = 0;
    std::uint64_t frames = 0;
    std::uint64_t ticks = 0;
    std::uint64_t tasks = 0;
    double busyMs = 0.0;
    double lastActiveMs = 0.0;
    int queueDepth = 0;
    int jniDepth = 0;
    int jniMaxDepth = 0;
    std::uint64_t jniPushes = 0;
    std::uint64_t jniPops = 0;
    std::uint64_t jniErrors = 0;
    const char* lastPushFile = nullptr;
    int lastPushLine = 0;
    int leakReportedDepth = -1;
};

ThreadInfo g_threads[kMaxThreads];
int g_threadCount = 0;
thread_local int tlsThreadIndex = -1;

ThreadInfo* ensureThread(const char* defaultName, ThreadKind kind) {
    if (tlsThreadIndex >= 0) {
        return &g_threads[tlsThreadIndex];
    }
    if (tlsThreadIndex == -2) {
        return nullptr;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    if (g_threadCount >= kMaxThreads) {
        lock.unlock();
        tlsThreadIndex = -2;
        return nullptr;
    }

    const int index = g_threadCount++;
    ThreadInfo& thread = g_threads[index];
    std::snprintf(thread.name, sizeof(thread.name), "%s", defaultName ? defaultName : "thread");
    thread.kind = kind;
    thread.threadId = static_cast<unsigned long>(GetCurrentThreadId());
    thread.lastActiveMs = nowMs();
    tlsThreadIndex = index;
    lock.unlock();
    return &thread;
}

EventSnapshot g_events[kMaxEvents];
int g_eventWrite = 0;
int g_eventCount = 0;
std::uint64_t g_eventSequence = 0;

void recordEventLocked(EventKind kind, const char* file, int line, const char* thread, int depth) {
    EventSnapshot& event = g_events[g_eventWrite];
    event.kind = kind;
    event.sequence = ++g_eventSequence;
    event.timeMs = nowMs();
    event.file = file ? file : "profiler";
    event.line = line;
    event.depth = depth;
    std::snprintf(event.thread, sizeof(event.thread), "%s", thread ? thread : "?");
    g_eventWrite = (g_eventWrite + 1) % kMaxEvents;
    if (g_eventCount < kMaxEvents) {
        ++g_eventCount;
    }
}

void checkJniBalancesLocked() {
    for (int i = 0; i < g_threadCount; ++i) {
        ThreadInfo& thread = g_threads[i];
        if (thread.jniDepth > 0) {
            if (thread.leakReportedDepth != thread.jniDepth) {
                recordEventLocked(EventKind::JniLeak,
                                  thread.lastPushFile ? thread.lastPushFile : "profiler",
                                  thread.lastPushLine, thread.name, thread.jniDepth);
                thread.leakReportedDepth = thread.jniDepth;
            }
        } else {
            thread.leakReportedDepth = -1;
        }
    }
}

FrameSample g_frameSamples[kMaxFrameSamples];
int g_frameWrite = 0;
int g_frameSampleCount = 0;
std::uint64_t g_totalFrames = 0;

thread_local int tlsFrameDepth = 0;
thread_local Clock::time_point tlsFrameStart{};
thread_local std::uint64_t tlsFrameCpuStart = 0;
thread_local float tlsFrameIntervalMs = 0.0f;

thread_local int tlsTickDepth = 0;
thread_local Clock::time_point tlsTickStart{};

thread_local int tlsTaskDepth = 0;
thread_local Clock::time_point tlsTaskStart{};

} // namespace

static_assert((kMaxAllocSites & (kMaxAllocSites - 1)) == 0, "allocation table must be a power of two");

constexpr std::uint32_t kAllocMagic = 0x56505246u;  // "VPRF"

struct AllocHeader {
    void* raw;
    std::size_t size;
    void* site;
    std::uint32_t generation;
    std::uint32_t magic;
};

static_assert(sizeof(AllocHeader) % alignof(std::max_align_t) == 0,
              "allocation header must preserve the default new alignment");

struct AllocEntry {
    void* site;
    std::uint64_t allocations;
    std::uint64_t allocatedBytes;
    std::uint64_t liveAllocations;
    std::uint64_t liveBytes;
    std::uint32_t largest;
};

AllocEntry g_allocSites[kMaxAllocSites];
std::uint64_t g_totalAllocations = 0;
std::uint64_t g_totalAllocatedBytes = 0;
std::uint64_t g_liveAllocations = 0;
std::uint64_t g_liveBytes = 0;
std::uint64_t g_droppedAllocSites = 0;

AllocEntry* allocEntry(void* site, bool create) {
    const std::size_t mask = kMaxAllocSites - 1;
    std::size_t index = (reinterpret_cast<std::uintptr_t>(site) >> 4) & mask;
    for (int probe = 0; probe < kMaxAllocSites; ++probe) {
        AllocEntry& entry = g_allocSites[index];
        if (entry.site == site) {
            return &entry;
        }
        if (entry.site == nullptr) {
            if (!create) {
                return nullptr;
            }
            entry.site = site;
            return &entry;
        }
        index = (index + 1) & mask;
    }

    if (create) {
        ++g_droppedAllocSites;
    }
    return nullptr;
}

bool recordAllocation(void* site, std::size_t size, std::uint32_t generation) {
    if (site == nullptr) {
        return false;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    if (generation != g_allocGeneration.load(std::memory_order_relaxed)) {
        lock.unlock();
        return false;
    }

    AllocEntry* entry = allocEntry(site, true);
    if (!entry) {
        lock.unlock();
        return false;
    }

    const std::uint64_t bytes = static_cast<std::uint64_t>(size);
    ++entry->allocations;
    entry->allocatedBytes += bytes;
    ++entry->liveAllocations;
    entry->liveBytes += bytes;
    if (bytes > entry->largest) {
        entry->largest = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(bytes, std::numeric_limits<std::uint32_t>::max()));
    }

    ++g_totalAllocations;
    g_totalAllocatedBytes += bytes;
    ++g_liveAllocations;
    g_liveBytes += bytes;
    lock.unlock();
    return true;
}

void recordFree(void* site, std::size_t size, std::uint32_t generation) {
    if (site == nullptr) {
        return;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    if (generation != g_allocGeneration.load(std::memory_order_relaxed)) {
        lock.unlock();
        return;
    }

    AllocEntry* entry = allocEntry(site, false);
    if (!entry) {
        lock.unlock();
        return;
    }

    const std::uint64_t bytes = static_cast<std::uint64_t>(size);
    if (entry->liveAllocations > 0) {
        --entry->liveAllocations;
    }
    entry->liveBytes = entry->liveBytes >= bytes ? entry->liveBytes - bytes : 0;
    if (g_liveAllocations > 0) {
        --g_liveAllocations;
    }
    g_liveBytes = g_liveBytes >= bytes ? g_liveBytes - bytes : 0;
    lock.unlock();
}

void* allocateTracked(std::size_t size, void* site) {
    if (size == 0) {
        size = 1;
    }

    const std::size_t maxSize = std::numeric_limits<std::size_t>::max();
    if (size > maxSize - sizeof(AllocHeader)) {
        throw std::bad_alloc();
    }

    void* raw = HeapAlloc(GetProcessHeap(), 0, sizeof(AllocHeader) + size);
    if (!raw) {
        throw std::bad_alloc();
    }

    const std::uint32_t generation = g_allocGeneration.load(std::memory_order_relaxed);
    void* recordedSite = nullptr;
    if (site != nullptr && g_allocTracking.load(std::memory_order_relaxed)) {
        if (recordAllocation(site, size, generation)) {
            recordedSite = site;
        }
    }

    auto* header = static_cast<AllocHeader*>(raw);
    header->raw = raw;
    header->size = size;
    header->site = recordedSite;
    header->generation = generation;
    header->magic = kAllocMagic;
    return static_cast<void*>(static_cast<std::uint8_t*>(raw) + sizeof(AllocHeader));
}

void freeTracked(void* pointer) {
    if (pointer == nullptr) {
        return;
    }

    auto* header = static_cast<AllocHeader*>(pointer) - 1;
    if (header->magic != kAllocMagic) {
        return;
    }

    if (header->site != nullptr) {
        recordFree(header->site, header->size, header->generation);
    }
    if (header->raw != nullptr) {
        HeapFree(GetProcessHeap(), 0, header->raw);
    }
}

void initialize() {
    static std::atomic<bool> initialized{false};
    if (initialized.exchange(true, std::memory_order_relaxed)) {
        return;
    }
    startTime();
}

void shutdown() {
    g_capturing.store(false, std::memory_order_relaxed);
}

void beginFrame() {
    initialize();
    if (tlsFrameDepth++ > 0) {
        return;
    }

    tlsFrameStart = Clock::now();
    tlsFrameCpuStart = threadCpu100ns();

    const std::uint64_t now = nowNs();
    const std::uint64_t last = g_lastFrameBeginNs.exchange(now, std::memory_order_relaxed);
    tlsFrameIntervalMs =
        (last != 0 && now > last) ? static_cast<float>(static_cast<double>(now - last) / 1.0e6) : 0.0f;

    ensureThread("render", ThreadKind::Main);
}

void endFrame() {
    if (tlsFrameDepth <= 0) {
        tlsFrameDepth = 0;
        return;
    }
    if (--tlsFrameDepth > 0) {
        return;
    }

    const bool capture = g_capturing.load(std::memory_order_relaxed);
    double workMs = 0.0;
    double cpuMs = 0.0;
    if (capture) {
        const auto end = Clock::now();
        workMs = std::chrono::duration<double, std::milli>(end - tlsFrameStart).count();
        const std::uint64_t cpuEnd = threadCpu100ns();
        cpuMs = (tlsFrameCpuStart != 0 && cpuEnd >= tlsFrameCpuStart)
                    ? static_cast<double>(cpuEnd - tlsFrameCpuStart) / 10000.0
                    : 0.0;
    }

    ThreadInfo* thread = ensureThread("render", ThreadKind::Main);

    SpinLock& lock = g_lock;
    lock.lock();
    checkJniBalancesLocked();
    if (!capture) {
        lock.unlock();
        return;
    }

    FrameSample& sample = g_frameSamples[g_frameWrite];
    sample.intervalMs = tlsFrameIntervalMs;
    sample.workMs = static_cast<float>(workMs);
    sample.cpuMs = static_cast<float>(cpuMs);
    g_frameWrite = (g_frameWrite + 1) % kMaxFrameSamples;
    if (g_frameSampleCount < kMaxFrameSamples) {
        ++g_frameSampleCount;
    }
    ++g_totalFrames;

    if (thread) {
        ++thread->frames;
        thread->busyMs += workMs;
        thread->lastActiveMs = nowMs();
    }
    lock.unlock();
}

void beginTick() {
    initialize();
    if (tlsTickDepth++ > 0) {
        return;
    }

    tlsTickStart = Clock::now();
    ensureThread("tick", ThreadKind::Main);
}

void endTick() {
    if (tlsTickDepth <= 0) {
        tlsTickDepth = 0;
        return;
    }
    if (--tlsTickDepth > 0) {
        return;
    }
    if (!g_capturing.load(std::memory_order_relaxed)) {
        return;
    }

    const double workMs = std::chrono::duration<double, std::milli>(Clock::now() - tlsTickStart).count();
    ThreadInfo* thread = ensureThread("tick", ThreadKind::Main);
    if (!thread) {
        return;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    ++thread->ticks;
    thread->busyMs += workMs;
    thread->lastActiveMs = nowMs();
    lock.unlock();
}

void registerWorkerThread(const char* name) {
    initialize();
    ThreadInfo* thread = ensureThread(name ? name : "worker", ThreadKind::Worker);
    if (!thread) {
        return;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    if (name != nullptr && *name != '\0') {
        std::snprintf(thread->name, sizeof(thread->name), "%s", name);
    }
    thread->kind = ThreadKind::Worker;
    thread->lastActiveMs = nowMs();
    lock.unlock();
}

void setWorkerQueueDepth(int depth) {
    initialize();
    ThreadInfo* thread = ensureThread("worker", ThreadKind::Worker);
    if (!thread) {
        return;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    thread->queueDepth = depth;
    thread->lastActiveMs = nowMs();
    lock.unlock();
}

void beginWorkerTask() {
    initialize();
    ensureThread("worker", ThreadKind::Worker);
    if (tlsTaskDepth++ > 0) {
        return;
    }
    tlsTaskStart = Clock::now();
}

void endWorkerTask() {
    if (tlsTaskDepth <= 0) {
        tlsTaskDepth = 0;
        return;
    }
    if (--tlsTaskDepth > 0) {
        return;
    }
    if (!g_capturing.load(std::memory_order_relaxed)) {
        return;
    }

    const double workMs = std::chrono::duration<double, std::milli>(Clock::now() - tlsTaskStart).count();
    ThreadInfo* thread = ensureThread("worker", ThreadKind::Worker);
    if (!thread) {
        return;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    ++thread->tasks;
    thread->busyMs += workMs;
    thread->lastActiveMs = nowMs();
    lock.unlock();
}

void setCapturing(bool enabled) {
    g_capturing.store(enabled, std::memory_order_relaxed);
}

bool capturing() {
    return g_capturing.load(std::memory_order_relaxed);
}

void setAllocationTracking(bool enabled) {
    g_allocTracking.store(enabled, std::memory_order_relaxed);
}

bool allocationTracking() {
    return g_allocTracking.load(std::memory_order_relaxed);
}

void reset() {
    SpinLock& lock = g_lock;
    lock.lock();

    g_allocGeneration.fetch_add(1, std::memory_order_relaxed);
    std::memset(g_allocSites, 0, sizeof(g_allocSites));
    g_totalAllocations = 0;
    g_totalAllocatedBytes = 0;
    g_liveAllocations = 0;
    g_liveBytes = 0;
    g_droppedAllocSites = 0;

    g_frameWrite = 0;
    g_frameSampleCount = 0;
    g_totalFrames = 0;
    g_eventWrite = 0;
    g_eventCount = 0;
    g_eventSequence = 0;
    g_lastFrameBeginNs.store(0, std::memory_order_relaxed);

    for (int i = 0; i < g_threadCount; ++i) {
        ThreadInfo& thread = g_threads[i];
        thread.frames = 0;
        thread.ticks = 0;
        thread.tasks = 0;
        thread.busyMs = 0.0;
        thread.queueDepth = 0;
        thread.jniPushes = 0;
        thread.jniPops = 0;
        thread.jniErrors = 0;
        thread.jniMaxDepth = thread.jniDepth;
        thread.leakReportedDepth = -1;
    }

    lock.unlock();
}

Snapshot snapshot() {
    Snapshot out{};

    FrameSample localFrames[kMaxFrameSamples];
    ThreadInfo localThreads[kMaxThreads];
    EventSnapshot localEvents[kMaxEvents];
    AllocSiteSnapshot localSites[kMaxAllocSites];
    int frameCount = 0;
    int threadCount = 0;
    int eventCount = 0;
    int siteCount = 0;
    std::uint64_t totalFrames = 0;
    std::uint64_t totalAllocations = 0;
    std::uint64_t totalAllocatedBytes = 0;
    std::uint64_t liveAllocations = 0;
    std::uint64_t liveBytes = 0;
    std::uint64_t droppedAllocSites = 0;

    SpinLock& lock = g_lock;
    lock.lock();

    frameCount = g_frameSampleCount;
    const int frameStart = (g_frameWrite - frameCount + kMaxFrameSamples) % kMaxFrameSamples;
    for (int i = 0; i < frameCount; ++i) {
        localFrames[i] = g_frameSamples[(frameStart + i) % kMaxFrameSamples];
    }
    totalFrames = g_totalFrames;

    threadCount = g_threadCount;
    for (int i = 0; i < threadCount; ++i) {
        localThreads[i] = g_threads[i];
    }

    eventCount = g_eventCount;
    const int eventStart = (g_eventWrite - eventCount + kMaxEvents) % kMaxEvents;
    for (int i = 0; i < eventCount; ++i) {
        localEvents[i] = g_events[(eventStart + i) % kMaxEvents];
    }

    for (int i = 0; i < kMaxAllocSites; ++i) {
        const AllocEntry& entry = g_allocSites[i];
        if (entry.site == nullptr) {
            continue;
        }
        AllocSiteSnapshot& site = localSites[siteCount++];
        site.site = entry.site;
        site.allocations = entry.allocations;
        site.allocatedBytes = entry.allocatedBytes;
        site.liveAllocations = entry.liveAllocations;
        site.liveBytes = entry.liveBytes;
        site.largest = entry.largest;
    }

    totalAllocations = g_totalAllocations;
    totalAllocatedBytes = g_totalAllocatedBytes;
    liveAllocations = g_liveAllocations;
    liveBytes = g_liveBytes;
    droppedAllocSites = g_droppedAllocSites;
    out.capturing = g_capturing.load(std::memory_order_relaxed);
    out.allocationTracking = g_allocTracking.load(std::memory_order_relaxed);

    lock.unlock();

    out.frameCount = frameCount;
    for (int i = 0; i < frameCount; ++i) {
        out.frames[i] = localFrames[i];
    }

    std::array<float, kMaxFrameSamples> intervals{};
    std::array<float, kMaxFrameSamples> works{};
    std::array<float, kMaxFrameSamples> cpus{};
    int valid = 0;
    for (int i = 0; i < frameCount; ++i) {
        if (localFrames[i].intervalMs <= 0.0f) {
            continue;
        }
        intervals[valid] = localFrames[i].intervalMs;
        works[valid] = localFrames[i].workMs;
        cpus[valid] = localFrames[i].cpuMs;
        ++valid;
    }

    out.frame.frames = totalFrames;
    if (frameCount > 0) {
        const FrameSample& last = localFrames[frameCount - 1];
        out.frame.lastIntervalMs = last.intervalMs;
        out.frame.lastWorkMs = last.workMs;
        out.frame.lastCpuMs = last.cpuMs;
    }

    if (valid > 0) {
        float sumInterval = 0.0f;
        float sumWork = 0.0f;
        float sumCpu = 0.0f;
        for (int i = 0; i < valid; ++i) {
            sumInterval += intervals[i];
            sumWork += works[i];
            sumCpu += cpus[i];
        }

        out.frame.avgIntervalMs = sumInterval / static_cast<float>(valid);
        out.frame.avgWorkMs = sumWork / static_cast<float>(valid);
        out.frame.avgCpuMs = sumCpu / static_cast<float>(valid);

        std::sort(intervals.begin(), intervals.begin() + valid);
        const int p95Index = std::min(valid - 1, (valid * 95) / 100);
        out.frame.p95IntervalMs = intervals[p95Index];
        out.frame.maxIntervalMs = intervals[valid - 1];
        out.frame.fps =
            out.frame.avgIntervalMs > 0.0f ? 1000.0 / static_cast<double>(out.frame.avgIntervalMs) : 0.0;
    }

    out.threadCount = threadCount;
    const double now = nowMs();
    for (int i = 0; i < threadCount; ++i) {
        const ThreadInfo& source = localThreads[i];
        ThreadSnapshot& target = out.threads[i];
        std::snprintf(target.name, sizeof(target.name), "%s", source.name);
        target.kind = source.kind;
        target.threadId = source.threadId;
        target.frames = source.frames;
        target.ticks = source.ticks;
        target.tasks = source.tasks;
        target.busyMs = source.busyMs;
        target.idleMs = std::max(0.0, now - source.lastActiveMs);
        target.queueDepth = source.queueDepth;
        target.jniDepth = source.jniDepth;
        target.jniMaxDepth = source.jniMaxDepth;
        target.jniPushes = source.jniPushes;
        target.jniPops = source.jniPops;
        target.jniErrors = source.jniErrors;
    }

    out.eventCount = eventCount;
    for (int i = 0; i < eventCount; ++i) {
        out.events[i] = localEvents[i];
    }

    std::sort(localSites, localSites + siteCount,
              [](const AllocSiteSnapshot& a, const AllocSiteSnapshot& b) {
                  return a.allocatedBytes > b.allocatedBytes;
              });

    out.allocSiteCount = std::min(siteCount, kMaxAllocSitesReported);
    for (int i = 0; i < out.allocSiteCount; ++i) {
        out.allocSites[i] = localSites[i];
    }

    out.totalAllocations = totalAllocations;
    out.totalAllocatedBytes = totalAllocatedBytes;
    out.liveAllocations = liveAllocations;
    out.liveBytes = liveBytes;
    out.droppedAllocSites = droppedAllocSites;
    return out;
}

const char* eventKindName(EventKind kind) noexcept {
    return eventKindNameImpl(kind);
}

const char* threadKindName(ThreadKind kind) noexcept {
    return threadKindNameImpl(kind);
}

bool exportReport(const char* path) {
    if (path == nullptr || *path == '\0') {
        return false;
    }

    const Snapshot report = snapshot();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }

    out << "Vesper native/JNI profiler report\n";
    out << "capturing=" << (report.capturing ? 1 : 0)
        << " allocationTracking=" << (report.allocationTracking ? 1 : 0) << '\n';
    out << std::fixed << std::setprecision(2);
    out << "frames=" << static_cast<unsigned long long>(report.frame.frames)
        << " fps=" << report.frame.fps
        << " intervalAvgMs=" << report.frame.avgIntervalMs
        << " intervalP95Ms=" << report.frame.p95IntervalMs
        << " intervalMaxMs=" << report.frame.maxIntervalMs
        << " workAvgMs=" << report.frame.avgWorkMs
        << " cpuAvgMs=" << report.frame.avgCpuMs << '\n';

    out << "\nthreads:\n";
    for (int i = 0; i < report.threadCount; ++i) {
        const ThreadSnapshot& thread = report.threads[i];
        out << "  " << thread.name << " kind=" << threadKindName(thread.kind)
            << " tid=" << thread.threadId
            << " frames=" << static_cast<unsigned long long>(thread.frames)
            << " ticks=" << static_cast<unsigned long long>(thread.ticks)
            << " tasks=" << static_cast<unsigned long long>(thread.tasks)
            << " busyMs=" << thread.busyMs
            << " idleMs=" << thread.idleMs
            << " queue=" << thread.queueDepth
            << " jniDepth=" << thread.jniDepth << '/' << thread.jniMaxDepth
            << " push=" << static_cast<unsigned long long>(thread.jniPushes)
            << " pop=" << static_cast<unsigned long long>(thread.jniPops)
            << " errors=" << static_cast<unsigned long long>(thread.jniErrors) << '\n';
    }

    out << "\njni events:\n";
    for (int i = 0; i < report.eventCount; ++i) {
        const EventSnapshot& event = report.events[i];
        out << "  #" << static_cast<unsigned long long>(event.sequence)
            << " t=" << event.timeMs
            << "ms " << eventKindName(event.kind)
            << " thread=" << event.thread
            << " depth=" << event.depth
            << " " << (event.file ? event.file : "?") << ':' << event.line << '\n';
    }

    out << "\nallocation sites:\n";
    out << "  total=" << static_cast<unsigned long long>(report.totalAllocations)
        << " bytes=" << static_cast<unsigned long long>(report.totalAllocatedBytes)
        << " live=" << static_cast<unsigned long long>(report.liveAllocations)
        << " liveBytes=" << static_cast<unsigned long long>(report.liveBytes)
        << " droppedSites=" << static_cast<unsigned long long>(report.droppedAllocSites) << '\n';
    for (int i = 0; i < report.allocSiteCount; ++i) {
        const AllocSiteSnapshot& site = report.allocSites[i];
        out << "  0x" << std::hex << reinterpret_cast<std::uintptr_t>(site.site) << std::dec
            << " allocs=" << static_cast<unsigned long long>(site.allocations)
            << " bytes=" << static_cast<unsigned long long>(site.allocatedBytes)
            << " live=" << static_cast<unsigned long long>(site.liveAllocations)
            << " liveBytes=" << static_cast<unsigned long long>(site.liveBytes)
            << " largest=" << site.largest << '\n';
    }

    return out.good();
}

jint jniPushLocalFrame(JNIEnv* env, jint capacity, const char* file, int line) {
    if (env == nullptr) {
        ThreadInfo* thread = ensureThread("jni", ThreadKind::Unknown);
        if (thread) {
            SpinLock& lock = g_lock;
            lock.lock();
            ++thread->jniErrors;
            recordEventLocked(EventKind::JniPushFailed, file, line, thread->name, thread->jniDepth);
            lock.unlock();
        }
        return JNI_ERR;
    }

    const jint result = env->PushLocalFrame(capacity);
    ThreadInfo* thread = ensureThread("jni", ThreadKind::Unknown);
    if (!thread) {
        return result;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    ++thread->jniPushes;
    if (result == JNI_OK) {
        ++thread->jniDepth;
        if (thread->jniDepth > thread->jniMaxDepth) {
            thread->jniMaxDepth = thread->jniDepth;
        }
        thread->lastPushFile = file;
        thread->lastPushLine = line;
        thread->lastActiveMs = nowMs();
    } else {
        ++thread->jniErrors;
        recordEventLocked(EventKind::JniPushFailed, file, line, thread->name, thread->jniDepth);
    }
    lock.unlock();
    return result;
}

jobject jniPopLocalFrame(JNIEnv* env, jobject result, const char* file, int line) {
    if (env == nullptr) {
        return nullptr;
    }

    jobject popped = env->PopLocalFrame(result);
    ThreadInfo* thread = ensureThread("jni", ThreadKind::Unknown);
    if (!thread) {
        return popped;
    }

    SpinLock& lock = g_lock;
    lock.lock();
    ++thread->jniPops;
    if (thread->jniDepth > 0) {
        --thread->jniDepth;
        if (thread->jniDepth == 0) {
            thread->leakReportedDepth = -1;
        }
    } else {
        ++thread->jniErrors;
        recordEventLocked(EventKind::JniUnderflow, file, line, thread->name, 0);
    }
    thread->lastActiveMs = nowMs();
    lock.unlock();
    return popped;
}

} // namespace vp::profiler

// ---------------------------------------------------------------- allocation hooks
// These affect C++ allocations made inside this DLL only. The profiler's own
// tables are static and allocation-free, so recording a new/delete cannot recurse.

void* operator new(std::size_t size) {
    return vp::profiler::allocateTracked(size, VP_RETURN_ADDRESS());
}

void* operator new[](std::size_t size) {
    return vp::profiler::allocateTracked(size, VP_RETURN_ADDRESS());
}

void operator delete(void* pointer) noexcept {
    vp::profiler::freeTracked(pointer);
}

void operator delete[](void* pointer) noexcept {
    vp::profiler::freeTracked(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept {
    vp::profiler::freeTracked(pointer);
}

void operator delete[](void* pointer, std::size_t) noexcept {
    vp::profiler::freeTracked(pointer);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return ::operator new(size);
    } catch (...) {
        return nullptr;
    }
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return ::operator new[](size);
    } catch (...) {
        return nullptr;
    }
}

void operator delete(void* pointer, const std::nothrow_t&) noexcept {
    ::operator delete(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t&) noexcept {
    ::operator delete[](pointer);
}
