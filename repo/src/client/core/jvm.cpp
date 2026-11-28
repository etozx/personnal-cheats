#include "client/core/jvm.h"

#include "shared/log.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace vp::mc {
namespace {

typedef jint(JNICALL* GetCreatedJavaVMsFn)(JavaVM**, jsize, jsize*);

int paramCount(const char* signature) {
    if (!signature || signature[0] != '(') {
        return 0;
    }
    int count = 0;
    for (const char* c = signature + 1; *c && *c != ')'; ++c) {
        if (*c == '[') {
            continue;
        }
        if (*c == 'L') {
            while (*c && *c != ';') {
                ++c;
            }
            ++count;
            continue;
        }
        ++count;
    }
    return count;
}

char returnKind(const char* signature) {
    if (!signature) {
        return 'V';
    }
    const char* close = std::strchr(signature, ')');
    if (!close || !close[1]) {
        return 'V';
    }
    switch (close[1]) {
    case 'V': return 'V';
    case 'Z': return 'Z';
    case 'B':
    case 'C':
    case 'S':
    case 'I':
    case 'J': return 'I';
    case 'F': return 'F';
    case 'D': return 'D';
    case 'L': return std::strncmp(close + 1, "Ljava/lang/String;", 18) == 0 ? 'S' : 'O';
    case '[': return 'O';
    default: return '?';
    }
}

// Maps a java.lang.Class name ("int", "java.lang.String", "[I") to a type kind.
char kindForClassName(const std::string& name) {
    if (name == "void") return 'V';
    if (name == "boolean") return 'Z';
    if (name == "int" || name == "long" || name == "short" || name == "byte" || name == "char") return 'I';
    if (name == "float") return 'F';
    if (name == "double") return 'D';
    if (name == "java.lang.String") return 'S';
    return 'O';
}

// Builds a JVM descriptor from a java.lang.Class name.
std::string descriptorForClassName(const std::string& name) {
    if (name == "void") return "V";
    if (name == "boolean") return "Z";
    if (name == "byte") return "B";
    if (name == "char") return "C";
    if (name == "short") return "S";
    if (name == "int") return "I";
    if (name == "long") return "J";
    if (name == "float") return "F";
    if (name == "double") return "D";
    if (!name.empty() && name[0] == '[') {
        std::string array = name;
        std::replace(array.begin(), array.end(), '.', '/');
        return array;
    }
    std::string object = name;
    std::replace(object.begin(), object.end(), '.', '/');
    return "L" + object + ";";
}

bool kindMatches(char expected, char kind) {
    if (expected == 'O') {
        return kind == 'O' || kind == 'S';
    }
    return kind == expected;
}

bool nameMatches(const MethodSpec& spec, const char* name) {
    for (const char* candidate : spec.names) {
        if (candidate && std::strcmp(candidate, name) == 0) {
            return true;
        }
    }
    return false;
}

bool nameMatches(const FieldSpec& spec, const char* name) {
    for (const char* candidate : spec.names) {
        if (candidate && std::strcmp(candidate, name) == 0) {
            return true;
        }
    }
    return false;
}

unsigned long long cacheKey(jclass cls, const void* spec) {
    const auto a = reinterpret_cast<unsigned long long>(cls);
    const auto b = reinterpret_cast<unsigned long long>(spec);
    return (a * 1099511628211ull) ^ (b * 1469598103934665603ull);
}

} // namespace

JavaVm& java() {
    static JavaVm instance;
    return instance;
}

bool JavaVm::attach(const char* threadName) {
    if (vm_) {
        return true;
    }

    const HMODULE jvmModule = GetModuleHandleW(L"jvm.dll");
    if (!jvmModule) {
        vp::logf("[jvm] jvm.dll is not loaded in this process");
        return false;
    }

    const auto getCreatedJavaVMs =
        reinterpret_cast<GetCreatedJavaVMsFn>(GetProcAddress(jvmModule, "JNI_GetCreatedJavaVMs"));
    if (!getCreatedJavaVMs) {
        vp::logf("[jvm] JNI_GetCreatedJavaVMs missing");
        return false;
    }

    jsize count = 0;
    if (getCreatedJavaVMs(&vm_, 1, &count) != JNI_OK || !vm_ || count == 0) {
        vp::logf("[jvm] no JavaVM found");
        vm_ = nullptr;
        return false;
    }

    JavaVMAttachArgs args{};
    args.version = JNI_VERSION_1_8;
    args.name = const_cast<char*>(threadName ? threadName : "Vesper");
    args.group = nullptr;

    if (vm_->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&env_), &args) != JNI_OK || !env_) {
        vp::logf("[jvm] AttachCurrentThread failed");
        vm_ = nullptr;
        return false;
    }
    attached_ = true;

    if (vm_->GetEnv(reinterpret_cast<void**>(&jvmti_), JVMTI_VERSION_1_2) != JNI_OK || !jvmti_) {
        vp::logf("[jvm] JVMTI environment unavailable, falling back to polling only");
        jvmti_ = nullptr;
    } else {
        jvmtiCapabilities potential{};
        jvmti_->GetPotentialCapabilities(&potential);

        jvmtiCapabilities capabilities{};
        capabilities.can_generate_breakpoint_events = potential.can_generate_breakpoint_events;
        capabilities.can_force_early_return = potential.can_force_early_return;
        const jvmtiError error = jvmti_->AddCapabilities(&capabilities);
        vp::logf("[jvm] jvmti ready (breakpoints %s, early return %s, add=%d)",
                 capabilities.can_generate_breakpoint_events ? "yes" : "no",
                 capabilities.can_force_early_return ? "yes" : "no", static_cast<int>(error));

        if (!capabilities.can_generate_breakpoint_events) {
            vp::logf("[jvm] tick breakpoint capability denied; actions will be queued to the render thread");
        }
    }

    vp::logf("[jvm] attached to JVM at %p (env %p)", static_cast<void*>(vm_), static_cast<void*>(env_));
    return true;
}

void JavaVm::detach() {
    if (attached_ && vm_) {
        vm_->DetachCurrentThread();
    }
    attached_ = false;
    env_ = nullptr;
    jvmti_ = nullptr;
    vm_ = nullptr;
}

JNIEnv* JavaVm::threadEnv(bool attachIfNeeded) {
    if (!vm_) {
        return nullptr;
    }
    JNIEnv* thread = nullptr;
    if (vm_->GetEnv(reinterpret_cast<void**>(&thread), JNI_VERSION_1_8) == JNI_OK && thread) {
        return thread;
    }
    if (!attachIfNeeded) {
        return nullptr;
    }
    JavaVMAttachArgs args{};
    args.version = JNI_VERSION_1_8;
    args.name = const_cast<char*>("VesperWorker");
    args.group = nullptr;
    if (vm_->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&thread), &args) != JNI_OK) {
        return nullptr;
    }
    return thread;
}

void JavaVm::check(const char* where) {
    JNIEnv* env = threadEnv(false);
    if (!env || !env->ExceptionCheck()) {
        return;
    }
    env->ExceptionDescribe();
    env->ExceptionClear();
    vp::logf("[jvm] exception cleared at %s", where);
}

std::string JavaVm::toString(jstring value) {
    if (!value) {
        return {};
    }
    JNIEnv* e = java().threadEnv(false);
    if (!e) {
        return {};
    }
    const char* utf = e->GetStringUTFChars(value, nullptr);
    std::string out = utf ? utf : "";
    if (utf) {
        e->ReleaseStringUTFChars(value, utf);
    }
    return out;
}

jclass JavaVm::globalClass(const char* binaryName) {
    JNIEnv* env_ = threadEnv(true);
    if (!env_) {
        return nullptr;
    }
    jclass local = env_->FindClass(binaryName);
    if (!local) {
        check(binaryName);
        return nullptr;
    }
    jclass global = static_cast<jclass>(env_->NewGlobalRef(local));
    env_->DeleteLocalRef(local);
    return global;
}

jclass JavaVm::findClass(const ClassSpec& spec) {
    if (!jvmti_) {
        return nullptr;
    }
    auto cached = classCache_.find(&spec);
    if (cached != classCache_.end()) {
        return cached->second;
    }

    jclass resolved = resolveClassSlow(spec);
    // Misses are not cached: classes such as the integrated server's chunk
    // manager only load once a world is opened, so callers may retry later.
    if (resolved) {
        classCache_[&spec] = resolved;
    }
    vp::logf("[jvm] class %s -> %s", spec.names[0], resolved ? "resolved" : "MISSING");
    return resolved;
}

jclass JavaVm::resolveClassSlow(const ClassSpec& spec) {
    jint count = 0;
    jclass* classes = nullptr;
    if (jvmti_->GetLoadedClasses(&count, &classes) != JVMTI_ERROR_NONE || !classes) {
        return nullptr;
    }

    JNIEnv* env = threadEnv(true);
    if (!env) {
        jvmti_->Deallocate(reinterpret_cast<unsigned char*>(classes));
        return nullptr;
    }

    jclass found = nullptr;
    for (jint i = 0; i < count && !found; ++i) {
        char* signature = nullptr;
        char* generic = nullptr;
        if (jvmti_->GetClassSignature(classes[i], &signature, &generic) != JVMTI_ERROR_NONE || !signature) {
            continue;
        }
        for (const char* candidate : spec.names) {
            if (!candidate) {
                continue;
            }
            const std::string expected = std::string("L") + candidate + ";";
            if (expected == signature) {
                found = static_cast<jclass>(env->NewGlobalRef(classes[i]));
                break;
            }
        }
        jvmti_->Deallocate(reinterpret_cast<unsigned char*>(signature));
    }

    jvmti_->Deallocate(reinterpret_cast<unsigned char*>(classes));
    return found;
}

jmethodID JavaVm::method(jclass cls, const MethodSpec& spec) {
    if (!jvmti_ || !cls) {
        return nullptr;
    }
    const unsigned long long key = cacheKey(cls, &spec);
    auto cached = methodCache_.find(key);
    if (cached != methodCache_.end()) {
        return cached->second;
    }
    const jmethodID resolved = resolveMethodSlow(cls, spec);
    methodCache_[key] = resolved;
    return resolved;
}

jmethodID JavaVm::resolveMethodSlow(jclass cls, const MethodSpec& spec) {
    if (!jvmti_ || !cls) {
        return nullptr;
    }

    // JVMTI hands back callable jmethodIDs together with their names and
    // descriptors, and it is safe from any thread. The previous reflection path
    // needed a JNIEnv, called GetMethodID from the render thread with the
    // injector thread's env, and produced NoSuchMethodError for methods that do
    // exist (MinecraftClient.getInstance).
    jclass current = cls;
    for (int depth = 0; current && depth < 8; ++depth) {
        jint count = 0;
        jmethodID* methods = nullptr;
        if (jvmti_->GetClassMethods(current, &count, &methods) == JVMTI_ERROR_NONE && methods) {
            jmethodID found = nullptr;
            for (jint i = 0; i < count && !found; ++i) {
                char* name = nullptr;
                char* signature = nullptr;
                char* generic = nullptr;
                if (jvmti_->GetMethodName(methods[i], &name, &signature, &generic) != JVMTI_ERROR_NONE) {
                    continue;
                }
                const bool match = name && nameMatches(spec, name) &&
                                   (spec.params < 0 || paramCount(signature) == spec.params) &&
                                   kindMatches(spec.ret, returnKind(signature));
                if (name) jvmti_->Deallocate(reinterpret_cast<unsigned char*>(name));
                if (signature) jvmti_->Deallocate(reinterpret_cast<unsigned char*>(signature));
                if (generic) jvmti_->Deallocate(reinterpret_cast<unsigned char*>(generic));
                if (match) {
                    found = methods[i];
                }
            }
            jvmti_->Deallocate(reinterpret_cast<unsigned char*>(methods));
            if (found) {
                return found;
            }
        }

        JNIEnv* env = threadEnv(false);
        if (!env) {
            break;
        }
        current = static_cast<jclass>(env->GetSuperclass(current));
        check("getSuperclass");
    }
    return nullptr;
}

jfieldID JavaVm::field(jclass cls, const FieldSpec& spec) {
    if (!jvmti_ || !cls) {
        return nullptr;
    }
    const unsigned long long key = cacheKey(cls, &spec);
    auto cached = fieldCache_.find(key);
    if (cached != fieldCache_.end()) {
        return cached->second;
    }
    const jfieldID resolved = resolveFieldSlow(cls, spec);
    fieldCache_[key] = resolved;
    return resolved;
}

jfieldID JavaVm::resolveFieldSlow(jclass cls, const FieldSpec& spec) {
    // Fields go through plain JNI on the *calling* thread's env: the vendored
    // jvmti.h declares GetFieldName with a class argument that JDK 21 does not
    // take, so calling it would corrupt the argument list.
    JNIEnv* env = threadEnv(true);
    if (!env) {
        return nullptr;
    }
    VP_JNI_PUSH(env, 256);

    jclass classClass = env->FindClass("java/lang/Class");
    jmethodID getSuperclass = env->GetMethodID(classClass, "getSuperclass", "()Ljava/lang/Class;");
    jmethodID getDeclaredFields = env->GetMethodID(classClass, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
    jclass fieldClass = env->FindClass("java/lang/reflect/Field");
    jmethodID fieldGetName = env->GetMethodID(fieldClass, "getName", "()Ljava/lang/String;");
    jmethodID fieldGetType = env->GetMethodID(fieldClass, "getType", "()Ljava/lang/Class;");
    jmethodID classGetName = env->GetMethodID(classClass, "getName", "()Ljava/lang/String;");
    check("field reflection setup");

    jfieldID found = nullptr;
    jclass current = cls;
    while (current && !found) {
        auto array = static_cast<jobjectArray>(env->CallObjectMethod(current, getDeclaredFields));
        check("getDeclaredFields");
        if (array) {
            const jsize count = env->GetArrayLength(array);
            for (jsize i = 0; i < count && !found; ++i) {
                jobject field = env->GetObjectArrayElement(array, i);
                if (!field) {
                    continue;
                }
                auto* nameString = static_cast<jstring>(env->CallObjectMethod(field, fieldGetName));
                const std::string name = toString(nameString);
                if (nameString) env->DeleteLocalRef(nameString);

                if (nameMatches(spec, name.c_str())) {
                    jobject type = env->CallObjectMethod(field, fieldGetType);
                    auto* typeName = static_cast<jstring>(env->CallObjectMethod(type, classGetName));
                    const std::string descriptor = descriptorForClassName(toString(typeName));
                    if (typeName) env->DeleteLocalRef(typeName);
                    if (type) env->DeleteLocalRef(type);

                    found = spec.isStatic ? env->GetStaticFieldID(current, name.c_str(), descriptor.c_str())
                                          : env->GetFieldID(current, name.c_str(), descriptor.c_str());
                    check("GetFieldID");
                }
                env->DeleteLocalRef(field);
            }
            env->DeleteLocalRef(array);
        }
        current = static_cast<jclass>(env->CallObjectMethod(current, getSuperclass));
        check("getSuperclass");
    }

    VP_JNI_POP(env, nullptr);
    return found;
}

bool JavaVm::isInstance(jobject object, jclass cls) {
    JNIEnv* env = threadEnv(false);
    if (!env || !object || !cls) {
        return false;
    }
    return env->IsInstanceOf(object, cls) == JNI_TRUE;
}

void JavaVm::logResolved(const char* name, bool ok) {
    vp::logf("[jvm] %-28s %s", name, ok ? "ok" : "MISSING");
}

bool readVec3(jobject vec, double& x, double& y, double& z) {
    JavaVm& j = java();
    JNIEnv* env = j.env();
    if (!env || !vec) {
        return false;
    }
    jclass cls = j.findClass(kVec3d);
    jfieldID fx = j.field(cls, kVec3dX);
    jfieldID fy = j.field(cls, kVec3dY);
    jfieldID fz = j.field(cls, kVec3dZ);
    if (!fx || !fy || !fz) {
        return false;
    }
    x = env->GetDoubleField(vec, fx);
    y = env->GetDoubleField(vec, fy);
    z = env->GetDoubleField(vec, fz);
    return true;
}

std::string textToString(jobject text) {
    JavaVm& j = java();
    JNIEnv* env = j.env();
    if (!env || !text) {
        return {};
    }
    jclass cls = j.findClass(kStringVisitable);
    jmethodID method = j.method(cls, kGetString);
    if (!method) {
        return {};
    }
    auto* value = static_cast<jstring>(env->CallObjectMethod(text, method));
    j.check("Text.getString");
    if (!value) {
        return {};
    }
    std::string out = JavaVm::toString(value);
    env->DeleteLocalRef(value);
    return out;
}

} // namespace vp::mc

