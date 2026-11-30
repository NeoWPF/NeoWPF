/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

#pragma once

#include <jni.h>

namespace NeoWPF::Platform::Android {

class AEnvironment final {
public:
    explicit AEnvironment(JavaVM* javaVm) noexcept;
    ~AEnvironment();

    AEnvironment(const AEnvironment&) = delete;
    AEnvironment& operator=(const AEnvironment&) = delete;

    JNIEnv* Get() const noexcept;

private:
    JavaVM* m_javaVm = nullptr;
    JNIEnv* m_environment = nullptr;
    bool m_attachedByThisScope = false;
};

void ASetJavaVm(JavaVM* javaVm) noexcept;
JavaVM* AGetJavaVm() noexcept;
jmethodID AGetFinishActivityMethod() noexcept;
void ASetFinishActivityMethod(jmethodID method) noexcept;
bool AClearPendingException(JNIEnv* environment, const char* operation) noexcept;

}
