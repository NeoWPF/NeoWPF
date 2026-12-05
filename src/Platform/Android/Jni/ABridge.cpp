#include <NeoWPF/Platform/Android/ABridge.h>

#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Platform/Android/AHost.h>
#include <NeoWPF/Platform/Android/AEnvironment.h>

#include <Cudev/Convert/UtfConvert.h>
#include <android/log.h>

#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <exception>
#include <string>
#include <utility>

namespace NeoWPF::Platform::Android {
namespace {

constexpr const char* kNativeBridgeClass =
    "com/asterin/neowpf/android/NativeBridge";

class JavaStringChars final {
public:
    JavaStringChars(JNIEnv* environment, jstring value) noexcept
        : m_environment(environment),
          m_value(value),
          m_chars(value ? environment->GetStringChars(value, nullptr) : nullptr)
    {
    }

    ~JavaStringChars()
    {
        if (m_chars) {
            m_environment->ReleaseStringChars(m_value, m_chars);
        }
    }

    JavaStringChars(const JavaStringChars&) = delete;
    JavaStringChars& operator=(const JavaStringChars&) = delete;

    const jchar* Get() const noexcept
    {
        return m_chars;
    }

private:
    JNIEnv* m_environment;
    jstring m_value;
    const jchar* m_chars;
};

bool JavaStringToUtf8(
    JNIEnv* environment, jstring value, std::string& output) noexcept
{
    if (!environment || !value) {
        return false;
    }

    JavaStringChars chars(environment, value);
    if (!chars.Get()) {
        AClearPendingException(environment, "GetStringChars");
        return false;
    }

    try {
        const jsize length = environment->GetStringLength(value);
        std::u16string utf16;
        utf16.reserve(static_cast<std::size_t>(length));
        for (jsize index = 0; index < length; ++index) {
            utf16.push_back(static_cast<char16_t>(chars.Get()[index]));
        }

        auto converted = Cudev::Convert::ToUtf8(utf16);
        if (converted.failed()) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android JNI string conversion failed: %s",
                converted.message().c_str());
            return false;
        }
        output = std::move(converted).value();
        return true;
    } catch (const std::exception& exception) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android JNI string conversion failed: %s", exception.what());
    } catch (...) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android JNI string conversion failed");
    }
    return false;
}

void AndroidLogOutput(const char* message) noexcept
{
    __android_log_write(ANDROID_LOG_INFO, "NeoWPF", message ? message : "");
}

class HostCallback final {
public:
    explicit HostCallback(jlong handle) noexcept
        : m_host(FindAHost(handle)),
          m_entered(m_host && m_host->Lifecycle().BeginCallback())
    {
    }

    ~HostCallback()
    {
        if (m_entered) {
            m_host->Lifecycle().EndCallback();
        }
    }

    HostCallback(const HostCallback&) = delete;
    HostCallback& operator=(const HostCallback&) = delete;

    AHost* Get() const noexcept
    {
        return m_entered ? m_host.get() : nullptr;
    }

private:
    std::shared_ptr<AHost> m_host;
    bool m_entered;
};

jlong NativeCreate(
    JNIEnv* environment,
    jclass bridgeClass,
    jobject activity,
    jstring dataDirectory,
    jstring dataUri,
    jint densityDpi) noexcept
{
    NeoWPF::Diagnostics::SetOutputHandler(&AndroidLogOutput);

    std::string dataDirectoryUtf8;
    if (!JavaStringToUtf8(environment, dataDirectory, dataDirectoryUtf8)) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android host creation received an invalid data directory");
        return 0;
    }

    std::optional<std::string> uri;
    if (dataUri) {
        std::string uriUtf8;
        if (!JavaStringToUtf8(environment, dataUri, uriUtf8)) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android host creation received an invalid launch URI");
            return 0;
        }
        uri = std::move(uriUtf8);
    }

    return CreateAHost(
        environment,
        bridgeClass,
        activity,
        std::filesystem::path(dataDirectoryUtf8),
        NeoWPF::Success<std::optional<std::string>>{std::move(uri)},
        densityDpi);
}

jboolean NativeSurfaceChanged(
    JNIEnv* environment,
    jclass,
    jlong handle,
    jlong surfaceLeaseId,
    jobject surface,
    jint width,
    jint height) noexcept
{
    HostCallback callback(handle);
    if (auto* const host = callback.Get()) {
        return host->SurfaceChanged(
                   environment, surfaceLeaseId, surface, width, height)
            ? JNI_TRUE
            : JNI_FALSE;
    } else {
        NeoWPF::Diagnostics::LogWarn(
            "Rejected Android surface callback for stale host %lld",
            static_cast<long long>(handle));
    }
    return JNI_FALSE;
}

jboolean NativeSurfaceDestroyed(
    JNIEnv*, jclass, jlong handle, jlong surfaceLeaseId) noexcept
{
    HostCallback callback(handle);
    if (auto* const host = callback.Get()) {
        return host->SurfaceDestroyed(surfaceLeaseId) ? JNI_TRUE : JNI_FALSE;
    } else {
        NeoWPF::Diagnostics::LogWarn(
            "Rejected Android surface-destroy callback for stale host %lld",
            static_cast<long long>(handle));
    }
    return JNI_FALSE;
}

jboolean NativeSurfaceLeaseReleased(
    JNIEnv*, jclass, jlong hostId, jlong surfaceLeaseId) noexcept
{
    HostCallback callback(hostId);
    if (auto* const host = callback.Get()) {
        return host->SurfaceLeaseReleased(surfaceLeaseId)
            ? JNI_TRUE
            : JNI_FALSE;
    }

    NeoWPF::Diagnostics::LogWarn(
        "Rejected Android surface-release acknowledgement for stale host %lld",
        static_cast<long long>(hostId));
    return JNI_FALSE;
}

void NativeDensityChanged(JNIEnv*, jclass, jlong handle, jint densityDpi) noexcept
{
    HostCallback callback(handle);
    if (auto* const host = callback.Get()) {
        host->DensityChanged(densityDpi);
    } else {
        NeoWPF::Diagnostics::LogWarn(
            "Rejected Android density callback for stale host %lld",
            static_cast<long long>(handle));
    }
}

void NativeDestroy(
    JNIEnv* environment, jclass, jlong handle) noexcept
{
    if (handle == 0) {
        return;
    }

    if (!DestroyAHost(handle, environment)) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android host destruction failed or received a stale host handle");
    }
}

const JNINativeMethod kNativeMethods[] = {
    {
        const_cast<char*>("nativeCreate"),
        const_cast<char*>(
            "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;I)J"),
        reinterpret_cast<void*>(&NativeCreate),
    },
    {
        const_cast<char*>("nativeSurfaceChanged"),
        const_cast<char*>("(JJLandroid/view/Surface;II)Z"),
        reinterpret_cast<void*>(&NativeSurfaceChanged),
    },
    {
        const_cast<char*>("nativeSurfaceDestroyed"),
        const_cast<char*>("(JJ)Z"),
        reinterpret_cast<void*>(&NativeSurfaceDestroyed),
    },
    {
        const_cast<char*>("nativeSurfaceLeaseReleased"),
        const_cast<char*>("(JJ)Z"),
        reinterpret_cast<void*>(&NativeSurfaceLeaseReleased),
    },
    {
        const_cast<char*>("nativeDensityChanged"),
        const_cast<char*>("(JI)V"),
        reinterpret_cast<void*>(&NativeDensityChanged),
    },
    {
        const_cast<char*>("nativeDestroy"),
        const_cast<char*>("(J)V"),
        reinterpret_cast<void*>(&NativeDestroy),
    },
};

}

jint RegisterBridge(JNIEnv* environment) noexcept
{
    if (!environment) {
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF", "JNI_OnLoad did not receive a JNIEnv");
        return JNI_ERR;
    }

    jclass bridgeClass = environment->FindClass(kNativeBridgeClass);
    if (!bridgeClass || environment->ExceptionCheck()) {
        environment->ExceptionDescribe();
        environment->ExceptionClear();
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF", "Could not find NativeBridge class");
        return JNI_ERR;
    }

    const jmethodID finishActivityMethod = environment->GetStaticMethodID(
        bridgeClass, "finishActivity", "(Landroid/app/Activity;)V");
    if (!finishActivityMethod || environment->ExceptionCheck()) {
        environment->ExceptionDescribe();
        environment->ExceptionClear();
        environment->DeleteLocalRef(bridgeClass);
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF", "Could not resolve NativeBridge.finishActivity");
        return JNI_ERR;
    }

    const jmethodID releaseSurfaceLeaseMethod = environment->GetStaticMethodID(
        bridgeClass, "releaseSurfaceLease", "(JJ)V");
    if (!releaseSurfaceLeaseMethod || environment->ExceptionCheck()) {
        environment->ExceptionDescribe();
        environment->ExceptionClear();
        environment->DeleteLocalRef(bridgeClass);
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF",
            "Could not resolve NativeBridge.releaseSurfaceLease");
        return JNI_ERR;
    }

    const jint registrationResult = environment->RegisterNatives(
        bridgeClass,
        const_cast<JNINativeMethod*>(kNativeMethods),
        static_cast<jint>(std::size(kNativeMethods)));
    if (registrationResult != JNI_OK || environment->ExceptionCheck()) {
        environment->ExceptionDescribe();
        environment->ExceptionClear();
        environment->DeleteLocalRef(bridgeClass);
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF", "Could not register NativeBridge methods");
        return JNI_ERR;
    }

    if (!AStartJniCommandQueue(
            environment, bridgeClass, releaseSurfaceLeaseMethod)) {
        environment->DeleteLocalRef(bridgeClass);
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF",
            "Could not start the Android JNI command channel");
        return JNI_ERR;
    }

    ASetFinishActivityMethod(finishActivityMethod);
    environment->DeleteLocalRef(bridgeClass);
    return JNI_VERSION_1_6;
}

}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* javaVm, void*)
{
    using namespace NeoWPF::Platform::Android;
    ASetJavaVm(javaVm);

    JNIEnv* environment = nullptr;
    if (!javaVm ||
        javaVm->GetEnv(
            reinterpret_cast<void**>(&environment), JNI_VERSION_1_6) != JNI_OK) {
        __android_log_write(
            ANDROID_LOG_ERROR, "NeoWPF", "Could not obtain JNIEnv in JNI_OnLoad");
        ASetJavaVm(nullptr);
        return JNI_ERR;
    }

    const jint result = RegisterBridge(environment);
    if (result == JNI_ERR) {
        ASetJavaVm(nullptr);
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL JNI_OnUnload(JavaVM* javaVm, void*)
{
    using namespace NeoWPF::Platform::Android;
    JNIEnv* environment = nullptr;
    if (javaVm &&
        javaVm->GetEnv(
            reinterpret_cast<void**>(&environment), JNI_VERSION_1_6) != JNI_OK) {
        environment = nullptr;
    }

    AStopJniCommandQueue(environment);
    ASetFinishActivityMethod(nullptr);
    ASetJavaVm(nullptr);
}

namespace NeoWPF::Platform::Android {

void* AGetModuleSymbol() noexcept
{
    return reinterpret_cast<void*>(&JNI_OnLoad);
}

}
