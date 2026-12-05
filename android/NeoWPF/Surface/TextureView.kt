package com.asterin.neowpf.android

import android.content.Context
import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.HandlerThread
import android.util.AttributeSet
import android.util.Log
import android.view.Surface
import android.view.TextureView
import java.util.IdentityHashMap
import java.util.concurrent.atomic.AtomicLong

class NeoWPFTextureView @JvmOverloads constructor(
    context: Context,
    private val hostId: Long,
    attrs: AttributeSet? = null,
    defStyleAttr: Int = 0,
) : TextureView(context, attrs, defStyleAttr), TextureView.SurfaceTextureListener {
    private data class SurfaceLease(
        val token: Long,
        val texture: SurfaceTexture,
        val surface: Surface,
    )

    private val nativeThread = HandlerThread("NeoWPFNative").apply { start() }
    private val nativeHandler = Handler(nativeThread.looper)
    private val leases = IdentityHashMap<SurfaceTexture, SurfaceLease>()
    private var isClosing = false
    private var closeCallback: (() -> Unit)? = null

    init {
        surfaceTextureListener = this
    }

    override fun onSurfaceTextureAvailable(
        surfaceTexture: SurfaceTexture,
        width: Int,
        height: Int,
    ) {
        if (isClosing) {
            NativeBridge.surfaceLeases.releaseUntrackedTexture(surfaceTexture)
            return
        }

        val lease = SurfaceLease(
            token = nextSurfaceLeaseId.getAndIncrement(),
            texture = surfaceTexture,
            surface = Surface(surfaceTexture),
        )
        if (!NativeBridge.surfaceLeases.register(
                hostId,
                lease.token,
                lease.texture,
                lease.surface,
            ) {
                onLeaseReleased(lease)
            }) {
            Log.e(
                "NeoWPF",
                "Failed to register surface lease host=$hostId lease=${lease.token}"
            )
            NativeBridge.surfaceLeases.releaseUnregistered(
                lease.surface,
                lease.texture,
            )
            return
        }

        leases[surfaceTexture] = lease
        if (!NativeBridge.nativeSurfaceChanged(
                hostId,
                lease.token,
                lease.surface,
                width,
                height,
            )) {
            Log.e(
                "NeoWPF",
                "Native rejected surface lease host=$hostId lease=${lease.token}"
            )
            if (!NativeBridge.surfaceLeases.reject(hostId, lease.token)) {
                Log.e(
                    "NeoWPF",
                    "Failed to retire rejected surface lease " +
                        "host=$hostId lease=${lease.token}"
                )
            }
        }
    }

    override fun onSurfaceTextureSizeChanged(
        surfaceTexture: SurfaceTexture,
        width: Int,
        height: Int,
    ) {
        val lease = leases[surfaceTexture] ?: return
        if (!NativeBridge.nativeSurfaceChanged(
                hostId,
                lease.token,
                lease.surface,
                width,
                height,
            )) {
            Log.e(
                "NeoWPF",
                "Native rejected surface resize host=$hostId lease=${lease.token}"
            )
        }
    }

    override fun onSurfaceTextureDestroyed(surfaceTexture: SurfaceTexture): Boolean {
        val lease = leases[surfaceTexture]
        if (lease == null) {
            Log.e("NeoWPF", "Destroyed surface texture has no registered lease")
            NativeBridge.surfaceLeases.releaseUntrackedTexture(surfaceTexture)
            return false
        }

        if (!NativeBridge.surfaceLeases.detach(hostId, lease.token)) {
            Log.e(
                "NeoWPF",
                "Failed to detach surface lease host=$hostId lease=${lease.token}"
            )
        }
        return false
    }

    override fun onSurfaceTextureUpdated(surfaceTexture: SurfaceTexture) = Unit

    fun close(callback: () -> Unit) {
        if (isClosing) {
            Log.e("NeoWPF", "Texture view close requested more than once")
            return
        }
        isClosing = true
        closeCallback = callback
        if (!NativeBridge.surfaceLeases.closeHost(hostId)) {
            Log.e("NeoWPF", "Failed to close surface leases for host=$hostId")
        }
        finishCloseIfReady()
    }

    private fun onLeaseReleased(lease: SurfaceLease) {
        if (leases[lease.texture] === lease) {
            leases.remove(lease.texture)
        }
        finishCloseIfReady()
    }

    private fun finishCloseIfReady() {
        if (!isClosing || leases.isNotEmpty()) {
            return
        }

        val callback = closeCallback ?: return
        closeCallback = null
        check(nativeHandler.post {
            try {
                callback()
            } finally {
                nativeThread.quitSafely()
            }
        }) {
            "Failed to schedule native host destruction"
        }
    }

    companion object {
        private val nextSurfaceLeaseId = AtomicLong(1)
    }
}
