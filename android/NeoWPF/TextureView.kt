package com.asterin.neowpf.android

import android.content.Context
import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Log
import android.view.Surface
import android.view.TextureView
import java.util.concurrent.atomic.AtomicLong

class NeoWPFTextureView(
    context: Context,
    private val nativeHandle: Long
) : TextureView(context), TextureView.SurfaceTextureListener {
    private class SurfaceLease(
        val id: Long,
        val texture: SurfaceTexture,
        val surface: Surface
    ) {
        var retirementStarted = false
    }

    private val nativeThread = HandlerThread("NeoWPF-SurfacePrototype").apply { start() }
    private val nativeHandler = Handler(nativeThread.looper)
    private val mainHandler = Handler(Looper.getMainLooper())
    private var lease: SurfaceLease? = null
    private var closing = false
    private var onClosed: (() -> Unit)? = null

    init {
        surfaceTextureListener = this
        isFocusable = true
        isFocusableInTouchMode = true
    }

    override fun onSurfaceTextureAvailable(
        surfaceTexture: SurfaceTexture,
        width: Int,
        height: Int
    ) {
        if (closing) {
            Log.w("NeoWPF", "Ignoring SurfaceTexture created during host close")
            surfaceTexture.release()
            return
        }

        val surfaceLease = SurfaceLease(
            nextSurfaceLeaseId.incrementAndGet(),
            surfaceTexture,
            Surface(surfaceTexture)
        )
        lease = surfaceLease
        nativeHandler.post {
            NativeBridge.nativeSurfaceChanged(
                nativeHandle,
                surfaceLease.id,
                surfaceLease.surface,
                width,
                height
            )
            Log.i("NeoWPF", "TextureView surface submitted to native Vulkan renderer")
        }
    }

    override fun onSurfaceTextureSizeChanged(
        surfaceTexture: SurfaceTexture,
        width: Int,
        height: Int
    ) {
        val surfaceLease = lease?.takeIf { it.texture === surfaceTexture } ?: return
        nativeHandler.post {
            NativeBridge.nativeSurfaceChanged(
                nativeHandle,
                surfaceLease.id,
                surfaceLease.surface,
                width,
                height
            )
        }
    }

    override fun onSurfaceTextureDestroyed(surfaceTexture: SurfaceTexture): Boolean {
        val surfaceLease = lease?.takeIf { it.texture === surfaceTexture }
        if (surfaceLease == null) {
            Log.e("NeoWPF", "TextureView destroyed an untracked SurfaceTexture")
            surfaceTexture.release()
            return false
        }

        retire(surfaceLease)
        return false
    }

    override fun onSurfaceTextureUpdated(surfaceTexture: SurfaceTexture) = Unit

    fun close(callback: () -> Unit) {
        closing = true
        onClosed = callback
        if (lease == null) {
            finishClose()
        }
    }

    private fun retire(surfaceLease: SurfaceLease) {
        if (surfaceLease.retirementStarted) {
            return
        }
        surfaceLease.retirementStarted = true
        nativeHandler.post {
            NativeBridge.nativeSurfaceDestroyed(nativeHandle, surfaceLease.id)
            Log.i("NeoWPF", "Native surface retirement returned; releasing Java lease")
            mainHandler.post {
                surfaceLease.surface.release()
                surfaceLease.texture.release()
                if (lease === surfaceLease) {
                    lease = null
                }
                if (closing) {
                    finishClose()
                }
            }
        }
    }

    private fun finishClose() {
        val callback = onClosed ?: return
        onClosed = null
        nativeHandler.post {
            callback()
            nativeThread.quitSafely()
        }
    }

    private companion object {
        val nextSurfaceLeaseId = AtomicLong(0)
    }
}
