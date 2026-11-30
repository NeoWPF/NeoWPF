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
#include <optional>
#include <string>
#include <thread>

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

        @internal
    */
    bool SurfaceChanged(JNIEnv* environment, jlong surfaceLeaseId, jobject surface,
                        int width, int height) noexcept;
    /*
        @summary
        Queues retirement of the specified Java-owned surface lease.

        @internal
    */
    void SurfaceDestroyed(jlong surfaceLeaseId) noexcept;
    void DensityChanged(int densityDpi) noexcept;
    bool Destroy(JNIEnv* environment) noexcept;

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

}
