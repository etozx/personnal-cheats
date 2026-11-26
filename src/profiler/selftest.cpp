#include "profiler/profiler.h"

#include <windows.h>

#include <cstdio>

namespace {

jint JNICALL fakePushLocalFrame(JNIEnv*, jint) {
    return JNI_OK;
}

jobject JNICALL fakePopLocalFrame(JNIEnv*, jobject) {
    return nullptr;
}

DWORD WINAPI workerMain(LPVOID) {
    vp::profiler::registerWorkerThread("selftest-worker");
    for (int i = 0; i < 5; ++i) {
        vp::profiler::WorkerScope task;
        vp::profiler::setWorkerQueueDepth(5 - i);
        Sleep(2);
    }
    return 0;
}

int findEvent(const vp::profiler::Snapshot& snapshot, vp::profiler::EventKind kind) {
    int count = 0;
    for (int i = 0; i < snapshot.eventCount; ++i) {
        if (snapshot.events[i].kind == kind) {
            ++count;
        }
    }
    return count;
}

} // namespace

int main() {
    vp::profiler::initialize();

    for (int i = 0; i < 120; ++i) {
        vp::profiler::FrameScope frame;
        int* block = new int[256];
        block[0] = i;
        volatile int sink = block[0];
        (void)sink;
        delete[] block;
        Sleep(static_cast<DWORD>(i % 3));
    }

    HANDLE worker = CreateThread(nullptr, 0, &workerMain, nullptr, 0, nullptr);
    if (worker != nullptr) {
        WaitForSingleObject(worker, 5000);
        CloseHandle(worker);
    }

    JNINativeInterface_ table{};
    table.PushLocalFrame = &fakePushLocalFrame;
    table.PopLocalFrame = &fakePopLocalFrame;
    JNIEnv_ fakeEnv{};
    fakeEnv.functions = &table;
    JNIEnv* env = &fakeEnv;

    {
        vp::profiler::FrameScope frame;
        VP_JNI_PUSH(env, 8);
        VP_JNI_POP(env, nullptr);
        VP_JNI_PUSH(env, 8);  // intentionally left open for this frame
    }

    VP_JNI_POP(env, nullptr);   // clean up the leaked frame
    VP_JNI_POP(env, nullptr);   // underflow: no matching push

    const vp::profiler::Snapshot snapshot = vp::profiler::snapshot();

    bool workerOk = false;
    for (int i = 0; i < snapshot.threadCount; ++i) {
        if (snapshot.threads[i].kind == vp::profiler::ThreadKind::Worker &&
            snapshot.threads[i].tasks >= 5) {
            workerOk = true;
        }
    }

    const int leaks = findEvent(snapshot, vp::profiler::EventKind::JniLeak);
    const int underflows = findEvent(snapshot, vp::profiler::EventKind::JniUnderflow);
    const bool framesOk = snapshot.frame.frames >= 120;
    const bool allocationsOk = snapshot.totalAllocations > 0;
    const bool jniOk = leaks > 0 && underflows > 0;

    std::printf("frames=%llu fps=%.1f avg=%.2fms p95=%.2fms threads=%d\n",
                static_cast<unsigned long long>(snapshot.frame.frames), snapshot.frame.fps,
                snapshot.frame.avgIntervalMs, snapshot.frame.p95IntervalMs, snapshot.threadCount);
    std::printf("allocations=%llu bytes=%llu sites=%d live=%llu\n",
                static_cast<unsigned long long>(snapshot.totalAllocations),
                static_cast<unsigned long long>(snapshot.totalAllocatedBytes),
                snapshot.allocSiteCount,
                static_cast<unsigned long long>(snapshot.liveAllocations));
    std::printf("jni leaks=%d underflows=%d worker=%s\n",
                leaks, underflows, workerOk ? "yes" : "no");
    std::printf("checks: frames=%s allocations=%s jni=%s worker=%s\n",
                framesOk ? "pass" : "FAIL", allocationsOk ? "pass" : "FAIL",
                jniOk ? "pass" : "FAIL", workerOk ? "pass" : "FAIL");

    vp::profiler::shutdown();
    return (framesOk && allocationsOk && jniOk && workerOk) ? 0 : 1;
}
