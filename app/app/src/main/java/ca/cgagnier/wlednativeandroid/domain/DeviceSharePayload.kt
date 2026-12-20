package ca.cgagnier.wlednativeandroid.domain

/**
 * 二维码分享载荷：第二台手机扫码添加同一台灯。
 *
 * 只编码添加所需的最少信息——设备名、局域网地址、MAC、型号。
 * 绝不编码 Wi-Fi 密码、热点密码或任何密钥：二维码会被拍照转发，
 * 放进去等于公开。扫码只是省去手输 IP，不构成授权；灯在局域网内
 * 本身没有鉴权，同一 Wi-Fi 下知道 IP 的人都能控制，防护靠路由器
 * （访客网络隔离、不做端口映射）。
 *
 * 格式：`lumii://add?v=1&name=...&ip=...&mac=...&product=...`
 * 带版本号，将来改格式时老 App 能明确拒绝而不是误解析。
 */
data class DeviceSharePayload(
    val name: String,
    val address: String,
    /** 12 位大写十六进制，无分隔符。 */
    val macAddress: String,
    val product: String?,
)

object DeviceSharePayloadCodec {

    private const val PREFIX = "lumii://add?"
    private const val VERSION = "1"
    private const val MAX_PAYLOAD_LENGTH = 512
    private const val MAX_NAME_LENGTH = 64
    private const val MAX_PRODUCT_LENGTH = 32
    private const val MAC_HEX_LENGTH = 12
    private const val IPV4_PARTS = 4
    private const val IPV4_OCTET_MAX = 255
    private const val IPV4_OCTET_MAX_LENGTH = 3
    private const val MAX_HOSTNAME_LENGTH = 253
    private const val MAX_HOSTNAME_LABEL_LENGTH = 63
    private const val PRIVATE_FIRST_OCTET_10 = 10
    private const val PRIVATE_FIRST_OCTET_172 = 172
    private const val PRIVATE_FIRST_OCTET_192 = 192
    private const val PRIVATE_192_SECOND_OCTET = 168
    private const val PRIVATE_172_SECOND_MIN = 16
    private const val PRIVATE_172_SECOND_MAX = 31
    private const val HEX_RADIX = 16
    private const val PERCENT_ESCAPE_LENGTH = 3
    private const val BYTE_MASK = 0xFF
    private const val UNRESERVED_EXTRA = "-._~"

    private val allowedKeys = setOf("v", "name", "ip", "mac", "product")

    /**
     * 生成分享字符串；地址或 MAC 不合法时返回 null（例如热点模式的
     * 占位 MAC、非局域网地址），调用方应提示无法分享而不是生成废码。
     */
    fun encode(name: String, address: String, macAddress: String, product: String?): String? {
        val cleanAddress = address.trim()
        val cleanMac = normalizeMac(macAddress) ?: return null
        if (!isShareableAddress(cleanAddress)) return null
        val cleanName = name.trim().take(MAX_NAME_LENGTH)
        val cleanProduct = product?.trim()?.takeIf { it.isNotEmpty() }?.take(MAX_PRODUCT_LENGTH)
        return buildString {
            append(PREFIX)
            append("v=").append(VERSION)
            if (cleanName.isNotEmpty()) append("&name=").append(percentEncode(cleanName))
            append("&ip=").append(percentEncode(cleanAddress))
            append("&mac=").append(cleanMac)
            if (cleanProduct != null) append("&product=").append(percentEncode(cleanProduct))
        }
    }

    /**
     * 严格解析扫到的内容。任何畸形输入（未知版本、重复键、未知键、
     * 坏的百分号转义、控制字符、非私网地址、坏 MAC）一律返回 null，
     * 不做猜测式修复——扫码入口面对的是不可信输入。
     */
    fun parse(raw: String): DeviceSharePayload? {
        // 先查原始输入：控制字符不能靠 trim 洗白后继续解析
        if (raw.any { it.isISOControl() }) return null
        val text = raw.trim()
        val wellFormed = text.length <= MAX_PAYLOAD_LENGTH &&
            !text.contains('#') &&
            text.lowercase().startsWith(PREFIX)
        if (!wellFormed) return null
        val params = parseParams(text.substring(PREFIX.length)) ?: return null
        val address = params["ip"]?.trim().orEmpty()
        val mac = params["mac"]?.let { normalizeMac(it) }
        val name = params["name"]?.trim().orEmpty()
        val product = params["product"]?.trim()?.takeIf { it.isNotEmpty() }
        val valid = params["v"] == VERSION &&
            isShareableAddress(address) &&
            mac != null &&
            name.length <= MAX_NAME_LENGTH &&
            (product == null || product.length <= MAX_PRODUCT_LENGTH)
        if (!valid || mac == null) return null
        return DeviceSharePayload(name = name, address = address, macAddress = mac, product = product)
    }

    private fun parseParams(query: String): Map<String, String>? {
        val params = mutableMapOf<String, String>()
        var valid = true
        for (pair in query.split('&')) {
            val separator = pair.indexOf('=')
            val key = if (separator > 0) pair.substring(0, separator) else ""
            val value = if (separator > 0) percentDecode(pair.substring(separator + 1)) else null
            if (key !in allowedKeys || key in params || value == null || value.any { it.isISOControl() }) {
                valid = false
                break
            }
            params[key] = value
        }
        return params.takeIf { valid }
    }

    /** MAC 归一化为 12 位大写十六进制；占位值（如 AP-MODE）返回 null。 */
    fun normalizeMac(macAddress: String): String? {
        val hex = macAddress.filter { it != ':' && it != '-' && it != '.' }.uppercase()
        if (hex.length != MAC_HEX_LENGTH) return null
        return hex.takeIf { value -> value.all { it in '0'..'9' || it in 'A'..'F' } }
    }

    /**
     * 只允许私网 IPv4（10/8、172.16/12、192.168/16）或 `.local` 主机名。
     * 拒绝公网地址：恶意二维码不应能让手机向任意公网 IP 发请求；
     * 灯本来就只在局域网内可达，公网地址对添加没有意义。
     */
    fun isShareableAddress(address: String): Boolean {
        val octets = address.split('.')
        // 只认 ASCII 数字：Char.isDigit 还认其它文字的数字，下游解析器未必认
        val isIpv4Shape = octets.size == IPV4_PARTS &&
            octets.all { part -> part.isNotEmpty() && part.all { it in '0'..'9' } }
        return when {
            address.isEmpty() -> false
            isIpv4Shape -> isPrivateIpv4(octets)
            else -> isLocalHostname(address)
        }
    }

    private fun isPrivateIpv4(octets: List<String>): Boolean {
        // 规范十进制：除单独的 0 外不许前导零。0172 有的解析器按八进制
        // 读成 122，校验层与下游对同一串地址理解不一致等于白名单可绕过。
        val canonical = octets.all { part ->
            part.length <= IPV4_OCTET_MAX_LENGTH && (part.length == 1 || part.first() != '0')
        }
        if (!canonical) return false
        val values = octets.map { it.toInt() }
        if (values.joinToString(".") != octets.joinToString(".")) return false
        return values.none { it > IPV4_OCTET_MAX } && when (values[0]) {
            PRIVATE_FIRST_OCTET_10 -> true
            PRIVATE_FIRST_OCTET_172 -> values[1] in PRIVATE_172_SECOND_MIN..PRIVATE_172_SECOND_MAX
            PRIVATE_FIRST_OCTET_192 -> values[1] == PRIVATE_192_SECOND_OCTET
            else -> false
        }
    }

    private fun isLocalHostname(address: String): Boolean {
        val host = address.lowercase()
        if (host.length > MAX_HOSTNAME_LENGTH || !host.endsWith(".local")) return false
        val labels = host.split('.')
        // 至少一个主机名标签 + local；每标签 1-63、首尾不许连字符
        return labels.size >= 2 && labels.all { label ->
            label.length in 1..MAX_HOSTNAME_LABEL_LENGTH &&
                !label.startsWith('-') &&
                !label.endsWith('-') &&
                label.all { it in 'a'..'z' || it in '0'..'9' || it == '-' }
        }
    }

    private fun percentEncode(value: String): String = buildString {
        for (byte in value.toByteArray(Charsets.UTF_8)) {
            val char = byte.toInt().toChar()
            if (char in 'A'..'Z' || char in 'a'..'z' || char in '0'..'9' || char in UNRESERVED_EXTRA) {
                append(char)
            } else {
                append('%')
                append((byte.toInt() and BYTE_MASK).toString(HEX_RADIX).uppercase().padStart(2, '0'))
            }
        }
    }

    private fun percentDecode(value: String): String? {
        val bytes = mutableListOf<Byte>()
        var index = 0
        var valid = true
        while (valid && index < value.length) {
            val char = value[index]
            when {
                char == '%' && index + PERCENT_ESCAPE_LENGTH <= value.length -> {
                    val hex = value.substring(index + 1, index + PERCENT_ESCAPE_LENGTH)
                    val byte = hex.toIntOrNull(HEX_RADIX)
                    if (byte == null) {
                        valid = false
                    } else {
                        bytes.add(byte.toByte())
                        index += PERCENT_ESCAPE_LENGTH
                    }
                }

                // 未转义字符只接受 ASCII 可见字符，避免编码歧义
                char != '%' && char.code in 0x21..0x7E -> {
                    bytes.add(char.code.toByte())
                    index++
                }

                else -> valid = false
            }
        }
        // 严格 UTF-8：坏字节序列直接拒绝，不用替换字符蒙混
        return if (!valid) {
            null
        } else {
            runCatching {
                Charsets.UTF_8.newDecoder()
                    .onMalformedInput(java.nio.charset.CodingErrorAction.REPORT)
                    .onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT)
                    .decode(java.nio.ByteBuffer.wrap(bytes.toByteArray()))
                    .toString()
            }.getOrNull()
        }
    }
}
