package com.asterin.neowpf.android

import android.app.Activity
import android.view.Surface

object NativeBridge {
    @JvmStatic
    fun finishActivity(activity: Activity) {
        activity.runOnUiThread {
            if (!activity.isFinishing) {
                activity.finish()
            }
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
        handle: Long,
        surfaceLeaseId: Long,
        surface: Surface,
        width: Int,
        height: Int
    )

    @JvmStatic
    external fun nativeSurfaceDestroyed(handle: Long, surfaceLeaseId: Long)

    @JvmStatic
    external fun nativeDensityChanged(handle: Long, densityDpi: Int)

    @JvmStatic
    external fun nativeDestroy(handle: Long)
}
