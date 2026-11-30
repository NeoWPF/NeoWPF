/*
Apache 2.0 License — Copyright (c) 2026 Asterin Digital
See LICENSE file in the project root for full license text.
*/

#pragma once

#include <jni.h>

namespace NeoWPF::Platform::Android {

jint RegisterBridge(JNIEnv* environment) noexcept;
void* AGetModuleSymbol() noexcept;

}
