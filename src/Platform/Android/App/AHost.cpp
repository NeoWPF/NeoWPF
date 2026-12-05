#include <NeoWPF/Platform/Android/AHost.h>

#include <NeoWPF/Core/Application/Application.h>
#include <NeoWPF/Core/Application/Startup/EntryRunner.h>
#include <NeoWPF/Core/Threading/BackgroundExecutor.h>
#include <NeoWPF/Diagnostics/Logger.h>
#include <NeoWPF/Platform/Android/AEnvironment.h>
#include <NeoWPF/Platform/Android/APlatform.h>
#include <NeoWPF/Platform/PlatformRegistry.h>

#include <android/native_window_jni.h>

#include <exception>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace NeoWPF::Platform::Android {
namespace {

struct HostRegistry final {
    std::mutex mutex;
    NeoWPF::Core::Threading::BackgroundExecutor reaper{1};
    std::shared_ptr<AHost> active;
    std::shared_ptr<AHost> quarantined;
    jlong nextHandle = 1;
    bool poisoned = false;
    bool destroyInProgress = false;
};

HostRegistry& Hosts()
{
    static auto* const registry = new HostRegistry();
    return *registry;
}

APlatform* CurrentAndroidPlatform() noexcept
{
    return dynamic_cast<APlatform*>(NeoWPF::Platform::CurrentPlatform());
}

AWindowing* CurrentAndroidWindowing() noexcept
{
    auto* const platform = CurrentAndroidPlatform();
    return platform
        ? &static_cast<AWindowing&>(platform->Windowing())
        : nullptr;
}

}

AHost::AHost(
    jlong handle,
    JavaVM* javaVm,
    jobject activity,
    jclass bridgeClass,
    jmethodID finishActivityMethod,
    std::filesystem::path applicationDataDirectory,
    NeoWPF::Result<std::optional<std::string>> dataUri,
    int densityDpi)
    : m_handle(handle),
      m_javaVm(javaVm),
      m_activity(activity),
      m_bridgeClass(bridgeClass),
      m_finishActivityMethod(finishActivityMethod),
      m_applicationDataDirectory(std::move(applicationDataDirectory)),
      m_dataUri(std::move(dataUri)),
      m_initialDensityDpi(densityDpi)
{
}

AHost::~AHost()
{
    if (m_applicationThread.joinable()) {
        std::terminate();
    }
}

bool AHost::Start() noexcept
{
    try {
        auto platform = std::make_unique<APlatform>(m_applicationDataDirectory);
        auto* const androidPlatform = platform.get();
        NeoWPF::Platform::RegisterPlatform(std::move(platform));
        auto& windowing =
            static_cast<AWindowing&>(androidPlatform->Windowing());
        if (!windowing.SetDensityDpi(m_initialDensityDpi)) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android host received an invalid initial display density");
            NeoWPF::Platform::RegisterPlatform(nullptr);
            return false;
        }

        m_applicationThread = std::thread(&AHost::RunApplication, this);
        return true;
    } catch (const std::exception& exception) {
        NeoWPF::Diagnostics::Catastrophic(
            "Failed to start the Android application thread: %s", exception.what());
    } catch (...) {
        NeoWPF::Diagnostics::Catastrophic(
            "Failed to start the Android application thread");
    }

    NeoWPF::Platform::RegisterPlatform(nullptr);
    return false;
}

bool AHost::SurfaceChanged(
    JNIEnv* environment, jlong surfaceLeaseId, jobject surface,
    int width, int height) noexcept
{
    if (!environment || !surface || surfaceLeaseId <= 0) {
        return false;
    }

    ANativeWindow* const nativeWindow =
        ANativeWindow_fromSurface(environment, surface);
    if (!nativeWindow) {
        AClearPendingException(environment, "ANativeWindow_fromSurface");
        NeoWPF::Diagnostics::Catastrophic(
            "Android could not acquire the surface native window");
        return false;
    }

    if (width <= 0) {
        width = ANativeWindow_getWidth(nativeWindow);
    }
    if (height <= 0) {
        height = ANativeWindow_getHeight(nativeWindow);
    }

    auto* const windowing = CurrentAndroidWindowing();
    if (!windowing) {
        ANativeWindow_release(nativeWindow);
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface arrived without a registered platform");
        return false;
    }

    bool insertedLease = false;
    try {
        std::lock_guard<std::mutex> lock(m_surfaceLeasesMutex);
        insertedLease =
            m_surfaceLeases.insert(surfaceLeaseId).second;
    } catch (const std::exception& exception) {
        ANativeWindow_release(nativeWindow);
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface lease tracking failed: %s", exception.what());
        return false;
    } catch (...) {
        ANativeWindow_release(nativeWindow);
        NeoWPF::Diagnostics::Catastrophic(
            "Android surface lease tracking failed");
        return false;
    }

    if (!insertedLease) {
        ANativeWindow_release(nativeWindow);
        return windowing->QueueSurfaceResized(
            static_cast<std::uint64_t>(surfaceLeaseId),
            width > 0 ? static_cast<unsigned int>(width) : 0u,
            height > 0 ? static_cast<unsigned int>(height) : 0u);
    }

    const bool queued = windowing->QueueSurfaceAvailable(
        nativeWindow,
        m_handle,
        static_cast<std::uint64_t>(surfaceLeaseId),
        width > 0 ? static_cast<unsigned int>(width) : 0u,
        height > 0 ? static_cast<unsigned int>(height) : 0u);
    if (!queued) {
        std::lock_guard<std::mutex> lock(m_surfaceLeasesMutex);
        m_surfaceLeases.erase(surfaceLeaseId);
    }
    return queued;
}

bool AHost::SurfaceDestroyed(jlong surfaceLeaseId) noexcept
{
    if (surfaceLeaseId <= 0) {
        NeoWPF::Diagnostics::LogWarn(
            "Rejected Android surface-destroy callback with invalid lease %lld",
            static_cast<long long>(surfaceLeaseId));
        return false;
    }
    if (auto* const windowing = CurrentAndroidWindowing()) {
        return windowing->QueueSurfaceDestroyed(
            static_cast<std::uint64_t>(surfaceLeaseId));
    }
    return false;
}

bool AHost::SurfaceLeaseReleased(jlong surfaceLeaseId) noexcept
{
    if (surfaceLeaseId <= 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_surfaceLeasesMutex);
    return m_surfaceLeases.erase(surfaceLeaseId) != 0;
}

void AHost::DensityChanged(int densityDpi) noexcept
{
    if (auto* const windowing = CurrentAndroidWindowing()) {
        if (!windowing->SetDensityDpi(densityDpi)) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android reported an invalid display density");
        }
    }
}

bool AHost::Destroy(JNIEnv* environment) noexcept
{
    if (!environment) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android host destruction requires a live JNI environment");
        return false;
    }

    m_lifecycle.BeginDestroy();
    return true;
}

void AHost::ReapApplication() noexcept
{
    m_lifecycle.WaitForRetirement();

    if (m_applicationThread.joinable()) {
        for (;;) {
            try {
                m_applicationThread.join();
                break;
            } catch (const std::exception& exception) {
                NeoWPF::Diagnostics::Catastrophic(
                    "Android application thread join retry: %s", exception.what());
            } catch (...) {
                NeoWPF::Diagnostics::Catastrophic(
                    "Android application thread join retry");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    NeoWPF::Platform::RegisterPlatform(nullptr);

    for (;;) {
        AEnvironment attachedEnvironment(m_javaVm);
        JNIEnv* const environment = attachedEnvironment.Get();
        if (!environment) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        ReleaseJavaReferences(environment);
        break;
    }

    m_lifecycle.MarkDestroyed();
    FinalizeAHost(m_handle);
}

jlong AHost::Handle() const noexcept
{
    return m_handle;
}

AHostLifecycle& AHost::Lifecycle() noexcept
{
    return m_lifecycle;
}

void AHost::RunApplication() noexcept
{
    int exitCode = 1;
    try {
        exitCode = NeoWPF::Core::EntryRunner::Run(
            NeoWPF::Success<std::vector<std::wstring>>{
                std::vector<std::wstring>{}},
            std::move(m_dataUri),
            NeoWPF::Success<std::filesystem::path>{std::filesystem::path{}});
    } catch (const std::exception& exception) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android entry runner failed: %s", exception.what());
        try {
            NeoWPF::Core::Application::Shutdown();
        } catch (...) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android fallback application shutdown failed");
        }
    } catch (...) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android entry runner failed with an unknown exception");
        try {
            NeoWPF::Core::Application::Shutdown();
        } catch (...) {
            NeoWPF::Diagnostics::Catastrophic(
                "Android fallback application shutdown failed");
        }
    }

    NeoWPF::Diagnostics::LogInfo(
        "Android application entry completed with exit code %d", exitCode);
    if (m_lifecycle.CompleteApplication() && m_lifecycle.BeginCallback()) {
        RequestFinishActivity();
        m_lifecycle.EndCallback();
    }
    m_lifecycle.MarkThreadFinished();
}

void AHost::RequestFinishActivity() noexcept
{
    AEnvironment attachedEnvironment(m_javaVm);
    JNIEnv* const environment = attachedEnvironment.Get();
    if (!environment || !m_bridgeClass || !m_activity || !m_finishActivityMethod) {
        NeoWPF::Diagnostics::Catastrophic(
            "Android Activity finish could not attach to the Java VM");
        return;
    }

    environment->CallStaticVoidMethod(
        m_bridgeClass, m_finishActivityMethod, m_activity);
    AClearPendingException(environment, "NativeBridge.finishActivity");
}

void AHost::ReleaseJavaReferences(JNIEnv* environment) noexcept
{
    if (m_javaReferencesReleased || !environment) {
        return;
    }

    if (m_activity) {
        environment->DeleteGlobalRef(m_activity);
        m_activity = nullptr;
    }
    if (m_bridgeClass) {
        environment->DeleteGlobalRef(m_bridgeClass);
        m_bridgeClass = nullptr;
    }
    m_javaReferencesReleased = true;
}

jlong CreateAHost(
    JNIEnv* environment,
    jclass bridgeClass,
    jobject activity,
    std::filesystem::path applicationDataDirectory,
    NeoWPF::Result<std::optional<std::string>> dataUri,
    int densityDpi) noexcept
{
    if (!environment || !bridgeClass || !activity) {
        return 0;
    }

    jobject activityGlobal = environment->NewGlobalRef(activity);
    if (AClearPendingException(environment, "NewGlobalRef(Activity)") ||
        !activityGlobal) {
        return 0;
    }

    auto bridgeClassGlobal = static_cast<jclass>(
        environment->NewGlobalRef(bridgeClass));
    if (AClearPendingException(environment, "NewGlobalRef(NativeBridge)") ||
        !bridgeClassGlobal) {
        environment->DeleteGlobalRef(activityGlobal);
        return 0;
    }

    auto& registry = Hosts();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (registry.poisoned || registry.active) {
        environment->DeleteGlobalRef(bridgeClassGlobal);
        environment->DeleteGlobalRef(activityGlobal);
        NeoWPF::Diagnostics::Catastrophic(
            "Android native host is already active or the process host slot is poisoned");
        return 0;
    }

    const jlong handle = registry.nextHandle++;
    try {
        auto host = std::make_shared<AHost>(
            handle,
            AGetJavaVm(),
            activityGlobal,
            bridgeClassGlobal,
            AGetFinishActivityMethod(),
            std::move(applicationDataDirectory),
            std::move(dataUri),
            densityDpi);
        if (!host->Start()) {
            host->ReleaseJavaReferences(environment);
            return 0;
        }
        registry.active = std::move(host);
        return handle;
    } catch (const std::exception& exception) {
        environment->DeleteGlobalRef(bridgeClassGlobal);
        environment->DeleteGlobalRef(activityGlobal);
        NeoWPF::Diagnostics::Catastrophic(
            "Failed to allocate Android host: %s", exception.what());
    } catch (...) {
        environment->DeleteGlobalRef(bridgeClassGlobal);
        environment->DeleteGlobalRef(activityGlobal);
        NeoWPF::Diagnostics::Catastrophic(
            "Failed to allocate Android host");
    }
    return 0;
}

std::shared_ptr<AHost> FindAHost(jlong handle) noexcept
{
    auto& registry = Hosts();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (!registry.active || registry.active->Handle() != handle) {
        return {};
    }
    return registry.active;
}

bool DestroyAHost(
    jlong handle,
    JNIEnv* environment) noexcept
{
    auto& registry = Hosts();
    std::shared_ptr<AHost> host;
    {
        std::lock_guard<std::mutex> lock(registry.mutex);
        if (!registry.active || registry.active->Handle() != handle ||
            registry.destroyInProgress) {
            return false;
        }
        registry.destroyInProgress = true;
        host = registry.active;
    }

    const bool destroyed = host->Destroy(environment);
    if (destroyed) {
        if (!registry.reaper.Post([host] {
                host->ReapApplication();
            })) {
            std::lock_guard<std::mutex> lock(registry.mutex);
            registry.destroyInProgress = false;
            host->Lifecycle().CancelDestroy();
            return false;
        }

        if (auto* const platform = CurrentAndroidPlatform()) {
            platform->Windowing().RequestQuit(0);
        }
        host->Lifecycle().MarkRetirementPumpRequested();
    } else {
        std::lock_guard<std::mutex> lock(registry.mutex);
        registry.destroyInProgress = false;
    }
    return destroyed;
}

void FinalizeAHost(jlong handle) noexcept
{
    auto& registry = Hosts();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (registry.active && registry.active->Handle() == handle) {
        registry.active.reset();
    }
    registry.destroyInProgress = false;
}

}
