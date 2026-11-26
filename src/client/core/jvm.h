#pragma once

#include <jni.h>
#include <jvmti.h>

#include "profiler/profiler.h"

#include <string>
#include <unordered_map>

#include "client/core/mappings.h"

namespace vp::mc {

// Owns the JavaVM/JVMTI handles, resolves classes and members for the mappings
// table, and provides the JNIEnv for whichever thread asks (each thread must be
// attached separately).
class JavaVm {
public:
    bool attach(const char* threadName);
    void detach();

    bool ready() const { return vm_ != nullptr && jvmti_ != nullptr; }
    JavaVM* vm() const { return vm_; }
    jvmtiEnv* jvmti() const { return jvmti_; }
    // The calling thread's env; every thread needs its own. Callers on the
    // render thread used to receive the injector thread's env, which is illegal.
    JNIEnv* env() const { return const_cast<JavaVm*>(this)->threadEnv(false); }

    // Returns the env for the calling thread, attaching it as a daemon when needed.
    JNIEnv* threadEnv(bool attachIfNeeded);

    jclass findClass(const ClassSpec& spec);
    jmethodID method(jclass cls, const MethodSpec& spec);
    jfieldID field(jclass cls, const FieldSpec& spec);
    bool isInstance(jobject object, jclass cls);

    // Clears and logs a pending Java exception.
    void check(const char* where);

    static std::string toString(jstring value);

    // Converts a (possibly null) java.lang.Class to a global ref, or nullptr.
    jclass globalClass(const char* binaryName);

    void logResolved(const char* name, bool ok);

private:
    jclass resolveClassSlow(const ClassSpec& spec);
    jmethodID resolveMethodSlow(jclass cls, const MethodSpec& spec);
    jfieldID resolveFieldSlow(jclass cls, const FieldSpec& spec);

    JavaVM* vm_ = nullptr;
    jvmtiEnv* jvmti_ = nullptr;
    JNIEnv* env_ = nullptr;
    bool attached_ = false;

    std::unordered_map<const ClassSpec*, jclass> classCache_;
    std::unordered_map<unsigned long long, jmethodID> methodCache_;
    std::unordered_map<unsigned long long, jfieldID> fieldCache_;
};

JavaVm& java();

// smallFont helpers shared by the feature code.
bool readVec3(jobject vec, double& x, double& y, double& z);
std::string textToString(jobject text);

} // namespace vp::mc

