package ca.cgagnier.wlednativeandroid.util

import java.io.ByteArrayOutputStream

/**
 * 最小 GIF89a 编码器（单帧、全局调色板）。
 *
 * 用途：把创作工坊的自定义图文（文字 / 时间 / 图片叠加）编码成 GIF 上传到设备，
 * 交给固件的 `Image` 效果显示。WLED 只认 GIF/图片文件，跨平台层没有可用的编码库，
 * 所以这里手写一份 —— 索引色 + LZW 的编码逻辑不复杂，比引入一个大依赖可控。
 *
 * 支持多帧（内容超出矩阵宽度时用于横向跑马灯），多帧会自动无限循环。
 */
object GifEncoder {

    private const val MAX_COLORS = 256
    private const val MIN_CODE_SIZE = 8

    // GIF89a 协议字节与位宽（见规范 Logical Screen Descriptor / 扩展块定义）
    private const val BYTE_MASK = 0xFF
    private const val BITS_PER_BYTE = 8
    private const val RED_SHIFT = 16
    private const val GREEN_SHIFT = 8

    /** LSD packed field：全局调色板存在、8 位色深、256 色表。 */
    private const val LSD_PACKED_FIELD = 0xF7
    private const val EXTENSION_INTRODUCER = 0x21
    private const val APPLICATION_EXTENSION_LABEL = 0xFF
    private const val NETSCAPE_BLOCK_SIZE = 0x0B
    private const val NETSCAPE_SUB_BLOCK_SIZE = 0x03
    private const val GRAPHIC_CONTROL_LABEL = 0xF9
    private const val GRAPHIC_CONTROL_BLOCK_SIZE = 0x04

    /** GCE packed field：disposal=1（保留上一帧），无透明色。 */
    private const val GRAPHIC_CONTROL_PACKED_FIELD = 0x04
    private const val IMAGE_SEPARATOR = 0x2C
    private const val TRAILER = 0x3B

    /** 数据子块长度字段只有一字节，单块最多 255 字节。 */
    private const val MAX_SUB_BLOCK_SIZE = 255

    /** LZW 码长上限；再大就必须发 Clear Code 重来。 */
    private const val MAX_CODE_SIZE = 12
    private const val MAX_CODES = 1 shl MAX_CODE_SIZE

    /**
     * 一帧像素数据。
     *
     * @param delayCentis 该帧停留时间，单位 1/100 秒；单帧图忽略。
     */
    data class Frame(val indices: ByteArray, val delayCentis: Int = 0)

    /**
     * @param indices 逐像素的调色板下标，长度必须是 [width] * [height]，行优先。
     * @param palette 调色板，ARGB 或 RGB 均可，只用低 24 位；不足 256 色时补黑。
     */
    fun encode(indices: ByteArray, width: Int, height: Int, palette: IntArray): ByteArray =
        encodeFrames(listOf(Frame(indices)), width, height, palette)

    /**
     * 多帧 GIF（自定义图文内容超宽时用于横向跑马灯），自动循环播放。
     */
    fun encodeFrames(frames: List<Frame>, width: Int, height: Int, palette: IntArray): ByteArray {
        require(width > 0 && height > 0) { "尺寸必须为正" }
        require(frames.isNotEmpty()) { "至少需要一帧" }
        require(frames.all { it.indices.size == width * height }) { "像素数量与尺寸不匹配" }
        require(palette.size <= MAX_COLORS) { "调色板最多 $MAX_COLORS 色" }

        val out = ByteArrayOutputStream()
        // Header + Logical Screen Descriptor
        out.write("GIF89a".toByteArray(Charsets.US_ASCII))
        writeShort(out, width)
        writeShort(out, height)
        out.write(LSD_PACKED_FIELD)
        out.write(0x00) // 背景色索引
        out.write(0x00) // 像素宽高比

        // Global Color Table
        for (index in 0 until MAX_COLORS) {
            val color = palette.getOrElse(index) { 0 }
            out.write(color shr RED_SHIFT and BYTE_MASK)
            out.write(color shr GREEN_SHIFT and BYTE_MASK)
            out.write(color and BYTE_MASK)
        }

        // 多帧时声明无限循环，否则播放器只放一遍
        if (frames.size > 1) {
            out.write(EXTENSION_INTRODUCER)
            out.write(APPLICATION_EXTENSION_LABEL)
            out.write(NETSCAPE_BLOCK_SIZE)
            out.write("NETSCAPE2.0".toByteArray(Charsets.US_ASCII))
            out.write(NETSCAPE_SUB_BLOCK_SIZE)
            out.write(0x01)
            writeShort(out, 0)
            out.write(0x00)
        }

        frames.forEach { frame ->
            // Graphic Control Extension
            out.write(EXTENSION_INTRODUCER)
            out.write(GRAPHIC_CONTROL_LABEL)
            out.write(GRAPHIC_CONTROL_BLOCK_SIZE)
            out.write(GRAPHIC_CONTROL_PACKED_FIELD)
            writeShort(out, frame.delayCentis.coerceAtLeast(0))
            out.write(0x00)
            out.write(0x00)

            // Image Descriptor
            out.write(IMAGE_SEPARATOR)
            writeShort(out, 0)
            writeShort(out, 0)
            writeShort(out, width)
            writeShort(out, height)
            out.write(0x00)

            out.write(MIN_CODE_SIZE)
            writeSubBlocks(out, lzwEncode(frame.indices))
        }
        out.write(TRAILER)
        return out.toByteArray()
    }

    private fun writeShort(out: ByteArrayOutputStream, value: Int) {
        out.write(value and BYTE_MASK)
        out.write(value shr BITS_PER_BYTE and BYTE_MASK)
    }

    /** GIF 的压缩数据按 ≤255 字节分块，每块前面是长度，最后以 0 结尾。 */
    private fun writeSubBlocks(out: ByteArrayOutputStream, data: ByteArray) {
        var offset = 0
        while (offset < data.size) {
            val size = minOf(MAX_SUB_BLOCK_SIZE, data.size - offset)
            out.write(size)
            out.write(data, offset, size)
            offset += size
        }
        out.write(0x00)
    }

    /**
     * GIF 变体的 LZW：码长从 minCodeSize+1 起，字典满 4096 时发 Clear Code 重来。
     * 位数按 LSB 优先打包。
     */
    private fun lzwEncode(indices: ByteArray): ByteArray {
        val clearCode = 1 shl MIN_CODE_SIZE
        val endCode = clearCode + 1

        val out = ByteArrayOutputStream()
        val dictionary = HashMap<Int, Int>(MAX_CODES * 2)

        var nextCode = endCode + 1
        var codeSize = MIN_CODE_SIZE + 1
        var bitBuffer = 0
        var bitCount = 0

        fun writeCode(code: Int) {
            bitBuffer = bitBuffer or (code shl bitCount)
            bitCount += codeSize
            while (bitCount >= BITS_PER_BYTE) {
                out.write(bitBuffer and BYTE_MASK)
                bitBuffer = bitBuffer ushr BITS_PER_BYTE
                bitCount -= BITS_PER_BYTE
            }
        }

        writeCode(clearCode)

        var prefix = indices[0].toInt() and BYTE_MASK
        for (index in 1 until indices.size) {
            val next = indices[index].toInt() and BYTE_MASK
            val key = (prefix shl MIN_CODE_SIZE) or next
            val existing = dictionary[key]
            if (existing != null) {
                prefix = existing
                continue
            }
            writeCode(prefix)
            if (nextCode < MAX_CODES) {
                dictionary[key] = nextCode
                // 码长切换用「刚分配出去的码」判定：解码器要读到下一个码才会补登这条表项，
                // 所以编码器必须按已分配的码号提升位宽，不能等 nextCode 自增之后再比。
                val codeLimit = 1 shl codeSize
                if (nextCode >= codeLimit && codeSize < MAX_CODE_SIZE) {
                    codeSize++
                }
                nextCode++
            } else {
                writeCode(clearCode)
                dictionary.clear()
                nextCode = endCode + 1
                codeSize = MIN_CODE_SIZE + 1
            }
            prefix = next
        }
        writeCode(prefix)
        writeCode(endCode)
        if (bitCount > 0) {
            out.write(bitBuffer and BYTE_MASK)
        }
        return out.toByteArray()
    }
}
