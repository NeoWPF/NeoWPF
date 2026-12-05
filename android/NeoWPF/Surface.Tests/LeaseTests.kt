package com.asterin.neowpf.android.surface

import android.graphics.SurfaceTexture
import android.os.Handler
import android.os.Looper
import android.view.Surface
import androidx.test.filters.SdkSuppress
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.asterin.neowpf.android.TextureLeaseRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
@SdkSuppress(minSdkVersion = 26)
class TextureLeaseRegistryTests {
    @Test
    fun nativeReleaseReadyBeforeDetachReleasesObjectsOnlyAfterDetach() {
        val events = mutableListOf<String>()
        val registry = TextureLeaseRegistry(
            mainHandler = Handler(Looper.getMainLooper()),
            requestNativeRetirement = { _, _ ->
                events.add("retirement requested")
                true
            },
            acknowledgeNativeRelease = { hostId, leaseToken ->
                assertEquals(17L, hostId)
                assertEquals(23L, leaseToken)
                assertEquals(Looper.getMainLooper(), Looper.myLooper())
                events.add("acknowledged")
                true
            },
            releaseObjects = { _, _ ->
                assertEquals(Looper.getMainLooper(), Looper.myLooper())
                events.add("surface")
                events.add("texture")
            }
        )
        val texture = SurfaceTexture(false)
        val surface = Surface(texture)

        try {
            assertTrue(registry.register(17, 23, texture, surface) {})
            assertTrue(registry.onNativeReleaseReady(17, 23))
            assertTrue(events.isEmpty())
            assertTrue(registry.detach(17, 23))

            InstrumentationRegistry.getInstrumentation().waitForIdleSync()

            assertEquals(listOf("surface", "texture", "acknowledged"), events)
            assertFalse(registry.onNativeReleaseReady(17, 23))
        } finally {
            surface.release()
            texture.release()
        }
    }

    @Test
    fun failedAcknowledgementRetriesWithoutReleasingJavaObjectsTwice() {
        var acknowledgementAttempts = 0
        var releaseCount = 0
        var releasedCallbackCount = 0
        val registry = TextureLeaseRegistry(
            mainHandler = Handler(Looper.getMainLooper()),
            requestNativeRetirement = { _, _ -> true },
            acknowledgeNativeRelease = { _, _ ->
                acknowledgementAttempts++
                acknowledgementAttempts > 1
            },
            releaseObjects = { _, _ -> releaseCount++ }
        )
        val texture = SurfaceTexture(false)
        val surface = Surface(texture)

        try {
            assertTrue(registry.register(19, 29, texture, surface) {
                releasedCallbackCount++
            })
            assertTrue(registry.detach(19, 29))
            assertTrue(registry.onNativeReleaseReady(19, 29))
            InstrumentationRegistry.getInstrumentation().waitForIdleSync()

            assertEquals(1, releaseCount)
            assertEquals(1, acknowledgementAttempts)
            assertEquals(0, releasedCallbackCount)

            assertTrue(registry.onNativeReleaseReady(19, 29))
            InstrumentationRegistry.getInstrumentation().waitForIdleSync()

            assertEquals(1, releaseCount)
            assertEquals(2, acknowledgementAttempts)
            assertEquals(1, releasedCallbackCount)
        } finally {
            surface.release()
            texture.release()
        }
    }

    @Test
    fun closingHostRejectsNewLeasesButKeepsAcceptedLeaseReleasable() {
        val acknowledgements = mutableListOf<Pair<Long, Long>>()
        val existingTexture = SurfaceTexture(false)
        val existingSurface = Surface(existingTexture)
        val rejectedTexture = SurfaceTexture(false)
        val rejectedSurface = Surface(rejectedTexture)
        val released = mutableListOf<Pair<Long, Long>>()

        try {
            val registryWithNative = TextureLeaseRegistry(
                mainHandler = Handler(Looper.getMainLooper()),
                requestNativeRetirement = { hostId, leaseToken ->
                    assertEquals(31L, hostId)
                    assertEquals(41L, leaseToken)
                    true
                },
                acknowledgeNativeRelease = { hostId, leaseToken ->
                    acknowledgements.add(hostId to leaseToken)
                    true
                },
                releaseObjects = { _, _ -> }
            )
            assertTrue(registryWithNative.register(
                31,
                41,
                existingTexture,
                existingSurface,
            ) {
                released.add(31L to 41L)
            })
            assertTrue(registryWithNative.closeHost(31))
            assertFalse(registryWithNative.register(
                31,
                42,
                rejectedTexture,
                rejectedSurface,
            ) {})
            assertTrue(registryWithNative.onNativeReleaseReady(31, 41))

            InstrumentationRegistry.getInstrumentation().waitForIdleSync()

            assertEquals(listOf(31L to 41L), acknowledgements)
            assertEquals(listOf(31L to 41L), released)
        } finally {
            existingSurface.release()
            existingTexture.release()
            rejectedSurface.release()
            rejectedTexture.release()
        }
    }

    @Test
    fun rejectsInvalidAndDuplicateLeaseIdentities() {
        val registry = TextureLeaseRegistry(
            mainHandler = Handler(Looper.getMainLooper()),
            requestNativeRetirement = { _, _ -> true },
            acknowledgeNativeRelease = { _, _ -> true },
            releaseObjects = { _, _ -> }
        )
        val texture = SurfaceTexture(false)
        val surface = Surface(texture)

        try {
            assertFalse(registry.register(0, 51, texture, surface) {})
            assertFalse(registry.register(52, 0, texture, surface) {})
            assertTrue(registry.register(52, 51, texture, surface) {})
            assertFalse(registry.register(52, 51, texture, surface) {})
            assertTrue(registry.onNativeReleaseReady(52, 51))
            assertTrue(registry.detach(52, 51))
            InstrumentationRegistry.getInstrumentation().waitForIdleSync()
        } finally {
            surface.release()
            texture.release()
        }
    }
}
