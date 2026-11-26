#pragma once

#include <jni.h>

#include <cstddef>
#include <cstdint>

namespace vp::profiler {

inline constexpr int kMaxFrameSamples = 240;
inline constexpr int kMaxThreads = 32;
inline constexpr int kMaxEvents = 128;
inline constexpr int kMaxAllocSites = 512;
inline constexpr int kMaxAllocSitesReported = 64;

enum class ThreadKind : std::uint8_t { Main, Worker, Unknown };

enum class EventKind : std::uint8_t {
    JniLeak,
    JniUnderflow,
    JniPushFailed,
    Runtime,
};

struct FrameSample {
    float intervalMs = 0.0f;  // time between consecutive frame boundaries
    float workMs = 0.0f;      // time spent inside the profiled frame scope
    float cpuMs = 0.0f;       // render-thread CPU time for the frame scope
};

struct FrameStats {
    double fps = 0.0;
    float lastIntervalMs = 0.0f;
    float lastWorkMs = 0.0f;
    float lastCpuMs = 0.0f;
    float avgIntervalMs = 0.0f;
    float p95IntervalMs = 0.0f;
    float maxIntervalMs = 0.0f;
    float avgWorkMs = 0.0f;
    float avgCpuMs = 0.0f;
    std::uint64_t frames = 0;
};

struct ThreadSnapshot {
    char name[32]{};
    ThreadKind kind = ThreadKind::Unknown;
    unsigned long threadId = 0;
    std::uint64_t frames = 0;
    std::uint64_t ticks = 0;
    std::uint64_t tasks = 0;
    double busyMs = 0.0;
    double idleMs = 0.0;
    int queueDepth = 0;
    int jniDepth = 0;
    int jniMaxDepth = 0;
    std::uint64_t jniPushes = 0;
    std::uint64_t jniPops = 0;
    std::uint64_t jniErrors = 0;
};

struct EventSnapshot {
    EventKind kind = EventKind::Runtime;
    std::uint64_t sequence = 0;
    double timeMs = 0.0;
    const char* file = nullptr;  // points at the __FILE__ literal from the JNI macro
    int line = 0;
    char thread[32]{};
    int depth = 0;
};

struct AllocSiteSnapshot {
    void* site = nullptr;
    std::uint64_t allocations = 0;
    std::uint64_t allocatedBytes = 0;
    std::uint64_t liveAllocations = 0;
    std::uint64_t liveBytes = 0;
    std::uint32_t largest = 0;
};

struct Snapshot {
    FrameStats frame;
    FrameSample frames[kMaxFrameSamples]{};
    int frameCount = 0;

    ThreadSnapshot threads[kMaxThreads]{};
    int threadCount = 0;

    EventSnapshot events[kMaxEvents]{};
    int eventCount = 0;

    AllocSiteSnapshot allocSites[kMaxAllocSitesReported]{};
    int allocSiteCount = 0;
    std::uint64_t totalAllocations = 0;
    std::uint64_t totalAllocatedBytes = 0;
    std::uint64_t liveAllocations = 0;
    std::uint64_t liveBytes = 0;
    std::uint64_t droppedAllocSites = 0;

    bool capturing = false;
    bool allocationTracking = false;
};

void initialize();
void shutdown();

// Frame boundary instrumentation. FrameScope calls beginFrame/endFrame on the
// calling thread, so early returns are measured as well.
void beginFrame();
void endFrame();

// Tick callback instrumentation.
void beginTick();
void endTick();

// Worker instrumentation. Register once at the start of a worker thread, then
// wrap each task with WorkerScope. Queue depth is whatever the worker owns.
void registerWorkerThread(const char* name);
void setWorkerQueueDepth(int depth);
void beginWorkerTask();
void endWorkerTask();

void setCapturing(bool enabled);
bool capturing();
void setAllocationTracking(bool enabled);
bool allocationTracking();

void reset();
Snapshot snapshot();
bool exportReport(const char* path);

const char* eventKindName(EventKind kind) noexcept;
const char* threadKindName(ThreadKind kind) noexcept;

// JNI local-frame instrumentation. Use the macros below so the leak detector
// gets the source site. The wrappers preserve JNI return values exactly.
jint jniPushLocalFrame(JNIEnv* env, jint capacity, const char* file, int line);
jobject jniPopLocalFrame(JNIEnv* env, jobject result, const char* file, int line);

#define VP_JNI_PUSH(env, capacity) \
    ::vp::profiler::jniPushLocalFrame((env), (capacity), __FILE__, __LINE__)
#define VP_JNI_POP(env, result) \
    ::vp::profiler::jniPopLocalFrame((env), (result), __FILE__, __LINE__)

class FrameScope {
public:
    FrameScope() { beginFrame(); }
    ~FrameScope() { endFrame(); }
    FrameScope(const FrameScope&) = delete;
    FrameScope& operator=(const FrameScope&) = delete;
};

class TickScope {
public:
    TickScope() { beginTick(); }
    ~TickScope() { endTick(); }
    TickScope(const TickScope&) = delete;
    TickScope& operator=(const TickScope&) = delete;
};

class WorkerScope {
public:
    explicit WorkerScope(const char* name = nullptr) {
        if (name != nullptr && *name != '\0') {
            registerWorkerThread(name);
        }
        beginWorkerTask();
    }
    ~WorkerScope() { endWorkerTask(); }
    WorkerScope(const WorkerScope&) = delete;
    WorkerScope& operator=(const WorkerScope&) = delete;
};

} // namespace vp::profiler
