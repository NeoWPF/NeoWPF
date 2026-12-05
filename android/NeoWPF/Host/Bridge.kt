package com.asterin.neowpf.android

import android.app.Activity
import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Surface

object NativeBridge {
    internal val surfaceLeases = TextureLeaseRegistry(
        mainHandler = Handler(Looper.getMainLooper()),
        requestNativeRetirement = { hostId, leaseToken ->
            nativeSurfaceDestroyed(hostId, leaseToken)
        },
        acknowledgeNativeRelease = { hostId, leaseToken ->
            nativeSurfaceLeaseReleased(hostId, leaseToken)
        }
    )

    @JvmStatic
    fun finishActivity(activity: Activity) {
        activity.runOnUiThread {
            if (!activity.isFinishing) {
                activity.finish()
            }
        }
    }

    @JvmStatic
    fun releaseSurfaceLease(hostId: Long, leaseToken: Long) {
        if (!surfaceLeases.onNativeReleaseReady(hostId, leaseToken)) {
            Log.e(
                "NeoWPF",
                "Native release referenced an unknown surface lease " +
                    "host=$hostId lease=$leaseToken"
            )
        }
    }

    @JvmStatic
    external fun nativeCreate(
        activity: Activity,
        dataDirectory: String,
        dataUri: String?,
        densityDpi: Int
    ): Long

    @JvmStatic
    external fun nativeSurfaceChanged(
        hostId: Long,
        surfaceLeaseId: Long,
        surface: Surface,
        width: Int,
        height: Int
    ): Boolean

    @JvmStatic
    external fun nativeSurfaceDestroyed(hostId: Long, surfaceLeaseId: Long): Boolean

    @JvmStatic
    external fun nativeSurfaceLeaseReleased(
        hostId: Long,
        surfaceLeaseId: Long
    ): Boolean

    @JvmStatic
    external fun nativeDensityChanged(hostId: Long, densityDpi: Int)

    @JvmStatic
    external fun nativeDestroy(hostId: Long)
}
