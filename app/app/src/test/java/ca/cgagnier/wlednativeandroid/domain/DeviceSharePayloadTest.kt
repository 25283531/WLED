package ca.cgagnier.wlednativeandroid.domain

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Test

class DeviceSharePayloadTest {

    @Test
    fun `encode then parse round trips name address mac and product`() {
        val encoded = DeviceSharePayloadCodec.encode(
            name = "客厅灯",
            address = "192.168.1.50",
            macAddress = "aa:bb:cc:dd:ee:ff",
            product = "G01",
        )

        val parsed = encoded?.let { DeviceSharePayloadCodec.parse(it) }

        assertEquals(
            DeviceSharePayload(name = "客厅灯", address = "192.168.1.50", macAddress = "AABBCCDDEEFF", product = "G01"),
            parsed,
        )
    }

    @Test
    fun `encode rejects placeholder mac and public address`() {
        assertNull(
            DeviceSharePayloadCodec.encode(
                name = "Lamp",
                address = "192.168.1.50",
                macAddress = "AP-MODE",
                product = null,
            ),
        )
        assertNull(
            DeviceSharePayloadCodec.encode(
                name = "Lamp",
                address = "8.8.8.8",
                macAddress = "AABBCCDDEEFF",
                product = null,
            ),
        )
    }

    @Test
    fun `parse accepts private ranges and local hostname`() {
        assertEquals(
            "10.0.0.5",
            DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=10.0.0.5&mac=AABBCCDDEEFF")?.address,
        )
        assertEquals(
            "172.16.0.5",
            DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=172.16.0.5&mac=AABBCCDDEEFF")?.address,
        )
        assertEquals(
            "lamp.local",
            DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=lamp.local&mac=AABBCCDDEEFF")?.address,
        )
    }

    @Test
    fun `parse rejects public and loopback addresses`() {
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=8.8.8.8&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=127.0.0.1&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=172.32.0.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=example.com&mac=AABBCCDDEEFF"))
    }

    @Test
    fun `parse rejects unknown version duplicate and unknown keys`() {
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=2&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(
            DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=192.168.1.5&ip=192.168.1.6&mac=AABBCCDDEEFF"),
        )
        assertNull(
            DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=192.168.1.5&mac=AABBCCDDEEFF&psk=secret"),
        )
    }

    @Test
    fun `parse rejects malformed escapes control characters and bad mac`() {
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%zz&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%0A&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=192.168.1.5&mac=XYZ"))
        assertNull(DeviceSharePayloadCodec.parse("https://example.com/?v=1&ip=192.168.1.5&mac=AABBCCDDEEFF"))
    }

    @Test
    fun `parse rejects leading zero ipv4 octets`() {
        // 0172 按八进制读是 122，校验与下游理解不一致必须拒绝
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=0172.20.0.1&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=010.0.0.1&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=192.168.001.001&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=192.168.1.256&mac=AABBCCDDEEFF"))
    }

    @Test
    fun `parse rejects malformed local hostnames`() {
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=-lamp.local&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=lamp-.local&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=.local&mac=AABBCCDDEEFF"))
        val longLabel = "a".repeat(64)
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&ip=$longLabel.local&mac=AABBCCDDEEFF"))
    }

    @Test
    fun `parse rejects raw control characters and bad utf8 escapes`() {
        assertNull(DeviceSharePayloadCodec.parse("\nlumii://add?v=1&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%F0%28%8C%28&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%C0%AF&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%00&ip=192.168.1.5&mac=AABBCCDDEEFF"))
        assertNull(DeviceSharePayloadCodec.parse("lumii://add?v=1&name=%7F&ip=192.168.1.5&mac=AABBCCDDEEFF"))
    }
}
