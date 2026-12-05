/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

#pragma once

#include <NeoWPF/Feedback/Result.h>
#include <NeoWPF/Platform/Android/AHostLifecycle.h>

#include <jni.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>

namespace NeoWPF::Platform::Android {

class AHost final {
public:
    AHost(
        jlong handle,
        JavaVM* javaVm,
        jobject activity,
        jclass bridgeClass,
        jmethodID finishActivityMethod,
        std::filesystem::path applicationDataDirectory,
        NeoWPF::Result<std::optional<std::string>> dataUri,
        int densityDpi);
    ~AHost();

    bool Start() noexcept;
    /*
        @summary
        Queues a Java-owned Android surface lease for the application.

        @param environment
        JNI environment for the current callback.

        @param surfaceLeaseId
        Java surface lease identifier.

        @param surface
        Java Surface object.

        @param width
        Surface width in pixels.

        @param height
        Surface height in pixels.

        @returns
        True when the native window reference was queued.

        @internal
    */
    bool SurfaceChanged(JNIEnv* environment, jlong surfaceLeaseId, jobject surface,
                        int width, int height) noexcept;
    /*
        @summary
        Queues retirement of the specified Java-owned surface lease.

        @param surfaceLeaseId
        Java surface lease identifier.

        @returns
        True when the retirement event was queued.

        @internal
    */
    bool SurfaceDestroyed(jlong surfaceLeaseId) noexcept;
    /*
        @summary
        Acknowledges release of a Java-owned surface lease.

        @param surfaceLeaseId
        Java surface lease identifier.

        @returns
        True when the lease was outstanding for this host.

        @internal
    */
    bool SurfaceLeaseReleased(jlong surfaceLeaseId) noexcept;
    void DensityChanged(int densityDpi) noexcept;
    bool Destroy(JNIEnv* environment) noexcept;
    /*
        @summary
        Reaps the application thread and finalizes host retirement.

        @internal
    */
    void ReapApplication() noexcept;

    jlong Handle() const noexcept;
    AHostLifecycle& Lifecycle() noexcept;

private:
    friend jlong CreateAHost(
        JNIEnv* environment,
        jclass bridgeClass,
        jobject activity,
        std::filesystem::path applicationDataDirectory,
        NeoWPF::Result<std::optional<std::string>> dataUri,
        int densityDpi) noexcept;

    void RunApplication() noexcept;
    void RequestFinishActivity() noexcept;
    void ReleaseJavaReferences(JNIEnv* environment) noexcept;

    const jlong m_handle;
    JavaVM* const m_javaVm;
    jobject m_activity;
    jclass m_bridgeClass;
    jmethodID const m_finishActivityMethod;
    std::filesystem::path m_applicationDataDirectory;
    NeoWPF::Result<std::optional<std::string>> m_dataUri;
    const int m_initialDensityDpi;
    AHostLifecycle m_lifecycle;
    std::thread m_applicationThread;
    bool m_javaReferencesReleased = false;
    std::mutex m_surfaceLeasesMutex;
    std::unordered_set<jlong> m_surfaceLeases;
};

jlong CreateAHost(
    JNIEnv* environment,
    jclass bridgeClass,
    jobject activity,
    std::filesystem::path applicationDataDirectory,
    NeoWPF::Result<std::optional<std::string>> dataUri,
    int densityDpi) noexcept;

std::shared_ptr<AHost> FindAHost(jlong handle) noexcept;

bool DestroyAHost(
    jlong handle,
    JNIEnv* environment) noexcept;

/*
    @summary
    Finishes host retirement in the process registry.

    @param handle
    Host handle being finalized.

    @internal
*/
void FinalizeAHost(jlong handle) noexcept;

}
