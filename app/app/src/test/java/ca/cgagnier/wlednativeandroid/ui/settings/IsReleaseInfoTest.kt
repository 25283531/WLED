package ca.cgagnier.wlednativeandroid.ui.settings

import ca.cgagnier.wlednativeandroid.model.wledapi.Info
import ca.cgagnier.wlednativeandroid.model.wledapi.Leds
import ca.cgagnier.wlednativeandroid.model.wledapi.Wifi
import ca.cgagnier.wlednativeandroid.service.update.FirmwareRelease
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test

class IsReleaseInfoTest {

    private val release = FirmwareRelease(version = "0.1.100", versionCode = 2607220)

    private fun info(version: String?, buildId: Int?, mac: String? = "AABBCCDDEEFF") = Info(
        leds = Leds(),
        wifi = Wifi(),
        version = version,
        buildId = buildId,
        name = "Lamp",
        macAddress = mac,
    )

    @Test
    fun `matching vid counts as on release`() {
        assertTrue(isReleaseInfo(info(version = "0.1.100", buildId = 2607220), release, "AABBCCDDEEFF"))
    }

    @Test
    fun `matching version string counts even when vid is lower`() {
        assertTrue(isReleaseInfo(info(version = "0.1.100", buildId = 2607219), release, "AABBCCDDEEFF"))
    }

    @Test
    fun `old version and vid do not count`() {
        assertFalse(isReleaseInfo(info(version = "0.1.99", buildId = 2607219), release, "AABBCCDDEEFF"))
    }

    @Test
    fun `different mac does not count even on target version`() {
        assertFalse(
            isReleaseInfo(info(version = "0.1.100", buildId = 2607220, mac = "112233445566"), release, "AABBCCDDEEFF"),
        )
    }

    @Test
    fun `mac comparison ignores separators and case`() {
        assertTrue(
            isReleaseInfo(
                info(version = "0.1.100", buildId = 2607220, mac = "aa:bb:cc:dd:ee:ff"),
                release,
                "AABBCCDDEEFF",
            ),
        )
    }
}
