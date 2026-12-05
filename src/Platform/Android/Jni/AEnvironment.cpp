#include <NeoWPF/Platform/Android/AEnvironment.h>

#include <NeoWPF/Diagnostics/Logger.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace NeoWPF::Platform::Android {
namespace {

std::atomic<JavaVM*> s_javaVm{nullptr};
std::atomic<jmethodID> s_finishActivityMethod{nullptr};

struct SurfaceLeaseRelease final {
    std::int64_t hostId = 0;
    std::uint64_t surfaceLeaseId = 0;
};

struct JniCommandQueue final {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<SurfaceLeaseRelease> pending;
    jclass bridgeClass = nullptr;
    jmethodID releaseSurfaceLeaseMethod = nullptr;
    std::thread worker;
    bool started = false;
    bool stopping = false;
};

JniCommandQueue& Commands()
{
    static auto* const commands = new JniCommandQueue();
    return *commands;
}

void RunJniCommandQueue(
    JavaVM* javaVm,
    jclass bridgeClass,
    jmethodID releaseSurfaceLeaseMethod) noexcept
{
    auto& commands = Commands();
    for (;;) {
        SurfaceLeaseRelease command;
        {
            std::unique_lock<std::mutex> lock(commands.mutex);
            commands.changed.wait(lock, [&commands] {
                return commands.stopping || !commands.pending.empty();
            });
            if (commands.pending.empty() && commands.stopping) {
                return;
            }
            command = commands.pending.front();
            commands.pending.pop_front();
        }

        AEnvironment attachedEnvironment(javaVm);
        JNIEnv* const environment = attachedEnvironment.Get();
        if (!environment) {
            NeoWPF::Diagnostics::Catastrophic(
                "Could not attach the Android JNI command thread");
            {
                std::lock_guard<std::mutex> lock(commands.mutex);
                commands.pending.push_front(command);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        environment->CallStaticVoidMethod(
            bridgeClass,
            releaseSurfaceLeaseMethod,
            static_cast<jlong>(command.hostId),
            static_cast<jlong>(command.surfaceLeaseId));
        if (AClearPendingException(
                environment, "NativeBridge.releaseSurfaceLease")) {
            {
                std::lock_guard<std::mutex> lock(commands.mutex);
                commands.pending.push_front(command);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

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

bool AStartJniCommandQueue(
    JNIEnv* environment,
    jclass bridgeClass,
    jmethodID releaseSurfaceLeaseMethod) noexcept
{
    if (!environment || !bridgeClass || !releaseSurfaceLeaseMethod) {
        return false;
    }

    auto bridgeClassGlobal =
        static_cast<jclass>(environment->NewGlobalRef(bridgeClass));
    if (AClearPendingException(environment, "NewGlobalRef(NativeBridge)") ||
        !bridgeClassGlobal) {
        return false;
    }

    auto& commands = Commands();
    std::lock_guard<std::mutex> lock(commands.mutex);
    if (commands.started || !AGetJavaVm()) {
        environment->DeleteGlobalRef(bridgeClassGlobal);
        return false;
    }

    commands.bridgeClass = bridgeClassGlobal;
    commands.releaseSurfaceLeaseMethod = releaseSurfaceLeaseMethod;
    commands.stopping = false;
    try {
        commands.worker = std::thread(
            RunJniCommandQueue,
            AGetJavaVm(),
            commands.bridgeClass,
            commands.releaseSurfaceLeaseMethod);
    } catch (const std::exception& exception) {
        commands.bridgeClass = nullptr;
        commands.releaseSurfaceLeaseMethod = nullptr;
        environment->DeleteGlobalRef(bridgeClassGlobal);
        NeoWPF::Diagnostics::Catastrophic(
            "Could not start the Android JNI command thread: %s",
            exception.what());
        return false;
    } catch (...) {
        commands.bridgeClass = nullptr;
        commands.releaseSurfaceLeaseMethod = nullptr;
        environment->DeleteGlobalRef(bridgeClassGlobal);
        NeoWPF::Diagnostics::Catastrophic(
            "Could not start the Android JNI command thread");
        return false;
    }
    commands.started = true;
    return true;
}

bool AQueueSurfaceLeaseRelease(
    std::int64_t hostId,
    std::uint64_t surfaceLeaseId) noexcept
{
    if (hostId <= 0 || surfaceLeaseId == 0) {
        return false;
    }

    auto& commands = Commands();
    try {
        std::lock_guard<std::mutex> lock(commands.mutex);
        if (!commands.started || commands.stopping) {
            return false;
        }
        commands.pending.push_back({hostId, surfaceLeaseId});
    } catch (...) {
        return false;
    }
    commands.changed.notify_one();
    return true;
}

void AStopJniCommandQueue(JNIEnv* environment) noexcept
{
    auto& commands = Commands();
    std::thread worker;
    jclass bridgeClass = nullptr;
    {
        std::lock_guard<std::mutex> lock(commands.mutex);
        if (!commands.started) {
            return;
        }
        commands.stopping = true;
        worker = std::move(commands.worker);
    }
    commands.changed.notify_all();
    if (worker.joinable()) {
        worker.join();
    }

    {
        std::lock_guard<std::mutex> lock(commands.mutex);
        bridgeClass = std::exchange(commands.bridgeClass, nullptr);
        commands.releaseSurfaceLeaseMethod = nullptr;
        commands.started = false;
        commands.stopping = false;
        commands.pending.clear();
    }

    AEnvironment attachedEnvironment(AGetJavaVm());
    JNIEnv* const cleanupEnvironment =
        environment ? environment : attachedEnvironment.Get();
    if (bridgeClass && cleanupEnvironment) {
        cleanupEnvironment->DeleteGlobalRef(bridgeClass);
    } else if (bridgeClass) {
        NeoWPF::Diagnostics::Catastrophic(
            "Could not release the Android NativeBridge global reference");
    }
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
