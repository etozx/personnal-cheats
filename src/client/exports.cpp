#include <jni.h>
#include <windows.h>

static JavaVM* g_vesperVm = nullptr;

extern "C" __declspec(dllexport) jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vesperVm = vm;
    return JNI_VERSION_1_8;
}
extern "C" __declspec(dllexport) void JNICALL JNI_OnUnload(JavaVM*, void*) {
    g_vesperVm = nullptr;
}
extern "C" __declspec(dllexport) jint JNICALL Agent_OnAttach(JavaVM* vm, char*, void*) {
    return JNI_OnLoad(vm, nullptr);
}
extern "C" __declspec(dllexport) void JNICALL Agent_OnUnload(JavaVM*) {}
