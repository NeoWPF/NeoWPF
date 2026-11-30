#include <NeoWPF/Platform/Android/AEnvironment.h>

#include <NeoWPF/Diagnostics/Logger.h>

#include <atomic>

namespace NeoWPF::Platform::Android {
namespace {

std::atomic<JavaVM*> s_javaVm{nullptr};
std::atomic<jmethodID> s_finishActivityMethod{nullptr};

}

AEnvironment::AEnvironment(JavaVM* javaVm) noexcept
    : m_javaVm(javaVm)
{
    if (!m_javaVm) {
        return;
    }

    const jint getEnvironmentResult =
        m_javaVm->GetEnv(reinterpret_cast<void**>(&m_environment), JNI_VERSION_1_6);
    if (getEnvironmentResult == JNI_OK) {
        return;
    }
    if (getEnvironmentResult != JNI_EDETACHED) {
        m_environment = nullptr;
        return;
    }

    if (m_javaVm->AttachCurrentThread(&m_environment, nullptr) == JNI_OK) {
        m_attachedByThisScope = true;
    } else {
        m_environment = nullptr;
    }
}

AEnvironment::~AEnvironment()
{
    if (m_attachedByThisScope && m_javaVm) {
        m_javaVm->DetachCurrentThread();
    }
}

JNIEnv* AEnvironment::Get() const noexcept
{
    return m_environment;
}

void ASetJavaVm(JavaVM* javaVm) noexcept
{
    s_javaVm.store(javaVm, std::memory_order_release);
}

JavaVM* AGetJavaVm() noexcept
{
    return s_javaVm.load(std::memory_order_acquire);
}

jmethodID AGetFinishActivityMethod() noexcept
{
    return s_finishActivityMethod.load(std::memory_order_acquire);
}

void ASetFinishActivityMethod(jmethodID method) noexcept
{
    s_finishActivityMethod.store(method, std::memory_order_release);
}

bool AClearPendingException(JNIEnv* environment, const char* operation) noexcept
{
    if (!environment || !environment->ExceptionCheck()) {
        return false;
    }

    environment->ExceptionDescribe();
    environment->ExceptionClear();
    NeoWPF::Diagnostics::Catastrophic(
        "Java exception during Android JNI operation: %s", operation ? operation : "unknown");
    return true;
}

}
