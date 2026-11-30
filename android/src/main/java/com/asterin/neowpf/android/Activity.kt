package com.asterin.neowpf.android

import android.content.pm.PackageManager
import android.content.res.Configuration
import android.os.Bundle
import android.util.Log
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.core.view.WindowCompat

class NeoWPFActivity : ComponentActivity() {
    private var nativeHandle = 0L
    private var nativeView: NeoWPFTextureView? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING)

        val metadata = packageManager
            .getApplicationInfo(packageName, PackageManager.GET_META_DATA)
            .metaData
            ?: throw IllegalStateException("NeoWPF application metadata is missing")

        val libraryName = metadata.getString(NATIVE_LIBRARY_METADATA)
            ?.takeIf(String::isNotBlank)
            ?: throw IllegalStateException(
                "Missing application metadata: $NATIVE_LIBRARY_METADATA"
            )
        System.loadLibrary(libraryName)
        nativeHandle = NativeBridge.nativeCreate(
            this,
            filesDir.absolutePath,
            intent?.data?.toString(),
            resources.configuration.densityDpi
        )
        check(nativeHandle != 0L) {
            "NeoWPF could not create the native Android host"
        }

        nativeView = NeoWPFTextureView(this, nativeHandle)
        setContentView(nativeView)
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        val handle = nativeHandle
        if (handle != 0L) {
            NativeBridge.nativeDensityChanged(handle, newConfig.densityDpi)
        }
    }

    override fun onDestroy() {
        val handle = nativeHandle
        nativeHandle = 0L
        val view = nativeView
        nativeView = null
        if (handle != 0L && view != null) {
            view.close {
                Log.i("NeoWPF", "TextureView leases retired; destroying host")
                NativeBridge.nativeDestroy(handle)
            }
        } else if (handle != 0L) {
            Thread {
                NativeBridge.nativeDestroy(handle)
            }.start()
        }
        super.onDestroy()
    }

    private companion object {
        const val NATIVE_LIBRARY_METADATA =
            "com.asterin.neowpf.android.native_library"
    }
}
