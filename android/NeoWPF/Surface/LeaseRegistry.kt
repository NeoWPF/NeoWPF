package com.asterin.neowpf.android

import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Surface
import java.util.Collections
import java.util.WeakHashMap

internal class TextureLeaseRegistry(
    private val mainHandler: Handler,
    private val requestNativeRetirement: (hostId: Long, leaseToken: Long) -> Boolean,
    private val acknowledgeNativeRelease: (hostId: Long, leaseToken: Long) -> Boolean,
    private val releaseObjects: (surface: Surface, texture: SurfaceTexture) -> Unit =
        { surface, texture ->
            surface.release()
            texture.release()
        }
) {
    private data class LeaseKey(val hostId: Long, val leaseToken: Long)

    private enum class LeaseState {
        AwaitingNativeRelease,
        ReleaseQueued,
        RejectedReleaseQueued,
        Releasing,
        JavaObjectsReleased,
        AcknowledgementQueued,
    }

    private class Lease(
        val surface: Surface,
        val texture: SurfaceTexture,
        val onReleased: () -> Unit,
        var viewAttached: Boolean = true,
        var retirementRequested: Boolean = false,
        var nativeReleaseReady: Boolean = false,
        var state: LeaseState = LeaseState.AwaitingNativeRelease,
    )

    private val lock = Any()
    private val leases = mutableMapOf<LeaseKey, Lease>()
    private val closingHosts = mutableSetOf<Long>()
    private val releasedUntrackedTextures =
        Collections.newSetFromMap(WeakHashMap<SurfaceTexture, Boolean>())

    init {
        require(mainHandler.looper === Looper.getMainLooper()) {
            "Surface leases must be released through the Android main looper"
        }
    }

    fun register(
        hostId: Long,
        leaseToken: Long,
        texture: SurfaceTexture,
        surface: Surface,
        onReleased: () -> Unit,
    ): Boolean {
        if (hostId <= 0 || leaseToken <= 0) {
            return false
        }

        synchronized(lock) {
            val key = LeaseKey(hostId, leaseToken)
            if (hostId in closingHosts || key in leases) {
                return false
            }
            leases[key] = Lease(surface, texture, onReleased)
            return true
        }
    }

    fun releaseUnregistered(surface: Surface, texture: SurfaceTexture) {
        postMain {
            releaseObjects(surface, texture)
        }
    }

    fun reject(hostId: Long, leaseToken: Long): Boolean {
        val key = LeaseKey(hostId, leaseToken)
        val lease: Lease
        synchronized(lock) {
            lease = leases[key] ?: return false
            if (lease.retirementRequested || lease.nativeReleaseReady ||
                lease.state != LeaseState.AwaitingNativeRelease) {
                return false
            }
            lease.viewAttached = false
            lease.state = LeaseState.RejectedReleaseQueued
        }

        try {
            postMain {
                releaseRejected(key, lease)
            }
        } catch (exception: IllegalStateException) {
            synchronized(lock) {
                if (leases[key] === lease &&
                    lease.state == LeaseState.RejectedReleaseQueued) {
                    lease.state = LeaseState.AwaitingNativeRelease
                }
            }
            throw exception
        }
        return true
    }

    fun releaseUntrackedTexture(texture: SurfaceTexture) {
        synchronized(lock) {
            if (!releasedUntrackedTextures.add(texture)) {
                return
            }
        }

        try {
            postMain {
                texture.release()
            }
        } catch (exception: IllegalStateException) {
            synchronized(lock) {
                releasedUntrackedTextures.remove(texture)
            }
            throw exception
        }
    }

    fun detach(hostId: Long, leaseToken: Long): Boolean {
        val key = LeaseKey(hostId, leaseToken)
        val lease: Lease
        val requestRetirement: Boolean
        val releaseReady: Boolean
        synchronized(lock) {
            lease = leases[key] ?: return false
            if (lease.state == LeaseState.RejectedReleaseQueued) {
                lease.viewAttached = false
                return true
            }
            lease.viewAttached = false
            requestRetirement =
                !lease.retirementRequested && !lease.nativeReleaseReady
            if (requestRetirement) {
                lease.retirementRequested = true
            }
            releaseReady = lease.nativeReleaseReady &&
                lease.state == LeaseState.AwaitingNativeRelease
            if (releaseReady) {
                lease.state = LeaseState.ReleaseQueued
            }
        }

        if (requestRetirement) {
            submitRetirement(key, lease)
        }
        if (releaseReady) {
            postRelease(key, lease)
        }
        return true
    }

    fun closeHost(hostId: Long): Boolean {
        if (hostId <= 0) {
            return false
        }

        val retirements = mutableListOf<Pair<LeaseKey, Lease>>()
        val readyLeases = mutableListOf<Pair<LeaseKey, Lease>>()
        synchronized(lock) {
            closingHosts.add(hostId)
            for ((key, lease) in leases) {
                if (key.hostId != hostId) {
                    continue
                }
                lease.viewAttached = false
                if (lease.state != LeaseState.RejectedReleaseQueued &&
                    !lease.retirementRequested && !lease.nativeReleaseReady) {
                    lease.retirementRequested = true
                    retirements.add(key to lease)
                }
                if (lease.nativeReleaseReady &&
                    lease.state == LeaseState.AwaitingNativeRelease) {
                    lease.state = LeaseState.ReleaseQueued
                    readyLeases.add(key to lease)
                }
            }
        }

        for ((key, lease) in retirements) {
            submitRetirement(key, lease)
        }
        for ((key, lease) in readyLeases) {
            postRelease(key, lease)
        }
        return true
    }

    fun onNativeReleaseReady(hostId: Long, leaseToken: Long): Boolean {
        val key = LeaseKey(hostId, leaseToken)
        val lease: Lease
        val retryAcknowledgement: Boolean
        synchronized(lock) {
            lease = leases[key] ?: return false
            if (lease.state == LeaseState.RejectedReleaseQueued) {
                return false
            }
            lease.nativeReleaseReady = true
            when (lease.state) {
                LeaseState.AwaitingNativeRelease -> {
                    if (lease.viewAttached) {
                        return true
                    }
                    lease.state = LeaseState.ReleaseQueued
                    retryAcknowledgement = false
                }
                LeaseState.JavaObjectsReleased -> {
                    lease.state = LeaseState.AcknowledgementQueued
                    retryAcknowledgement = true
                }
                LeaseState.ReleaseQueued,
                LeaseState.Releasing,
                LeaseState.AcknowledgementQueued -> return true
                LeaseState.RejectedReleaseQueued -> return false
            }
        }

        if (retryAcknowledgement) {
            postAcknowledgement(key, lease)
        } else {
            postRelease(key, lease)
        }
        return true
    }

    private fun submitRetirement(key: LeaseKey, lease: Lease) {
        if (requestNativeRetirement(key.hostId, key.leaseToken)) {
            return
        }

        synchronized(lock) {
            if (leases[key] === lease) {
                lease.retirementRequested = false
            }
        }
        throw IllegalStateException(
            "Native surface retirement rejected host=${key.hostId} lease=${key.leaseToken}"
        )
    }

    private fun postRelease(key: LeaseKey, lease: Lease) {
        postMain {
            release(key, lease)
        }
    }

    private fun release(key: LeaseKey, lease: Lease) {
        check(Looper.myLooper() === Looper.getMainLooper()) {
            "Surface leases must be released through the Android main looper"
        }

        synchronized(lock) {
            if (leases[key] !== lease || lease.state != LeaseState.ReleaseQueued) {
                return
            }
            lease.state = LeaseState.Releasing
        }

        releaseObjects(lease.surface, lease.texture)

        synchronized(lock) {
            if (leases[key] !== lease || lease.state != LeaseState.Releasing) {
                return
            }
            lease.state = LeaseState.JavaObjectsReleased
            lease.state = LeaseState.AcknowledgementQueued
        }
        acknowledge(key, lease)
    }

    private fun releaseRejected(key: LeaseKey, lease: Lease) {
        check(Looper.myLooper() === Looper.getMainLooper()) {
            "Rejected surface leases must be released through the Android main looper"
        }

        synchronized(lock) {
            if (leases[key] !== lease ||
                lease.state != LeaseState.RejectedReleaseQueued) {
                return
            }
            lease.state = LeaseState.Releasing
        }

        releaseObjects(lease.surface, lease.texture)

        synchronized(lock) {
            if (leases[key] !== lease || lease.state != LeaseState.Releasing) {
                return
            }
            leases.remove(key)
        }
        lease.onReleased()
    }

    private fun postAcknowledgement(key: LeaseKey, lease: Lease) {
        postMain {
            acknowledge(key, lease)
        }
    }

    private fun acknowledge(key: LeaseKey, lease: Lease) {
        check(Looper.myLooper() === Looper.getMainLooper()) {
            "Native surface release acknowledgements must run on the Android main looper"
        }

        synchronized(lock) {
            if (leases[key] !== lease ||
                lease.state != LeaseState.AcknowledgementQueued) {
                return
            }
        }

        val acknowledged = acknowledgeNativeRelease(key.hostId, key.leaseToken)
        val releasedCallback: (() -> Unit)?
        synchronized(lock) {
            if (leases[key] !== lease ||
                lease.state != LeaseState.AcknowledgementQueued) {
                return
            }
            if (acknowledged) {
                leases.remove(key)
                releasedCallback = lease.onReleased
            } else {
                lease.state = LeaseState.JavaObjectsReleased
                releasedCallback = null
            }
        }

        if (releasedCallback != null) {
            releasedCallback()
        } else if (!acknowledged) {
            Log.e(
                "NeoWPF",
                "Native surface release acknowledgement rejected " +
                    "host=${key.hostId} lease=${key.leaseToken}"
            )
        }
    }

    private fun postMain(action: () -> Unit) {
        if (!mainHandler.post(action)) {
            throw IllegalStateException(
                "Android main looper rejected surface lease work"
            )
        }
    }
}
