package ca.cgagnier.wlednativeandroid.audio

/**
 * FFT 频段映射与粉噪归一化数据表，逐字对齐固件 `audio_reactive.cpp`。
 *
 * 本文件只放数据表（bin 边界/阻尼/粉噪系数本身就是数据），分析逻辑在 [FftAnalyzer]，
 * 逻辑文件不受 MagicNumber 豁免。数值与固件同分布约定绑定，不要单独调整。
 *
 * 固件同款 bin 映射（非带通路径，对应 ES7210 I2S）：bin 宽度 43.07Hz，
 * [BandSpec.from, BandSpec.to] 闭区间取平均，再乘 damping。与 `audio_reactive.cpp` L536-553 一致。
 */
internal val FftBands: List<BandSpec> = listOf(
    BandSpec(1, 2, 1.00f), // 43 - 86   sub-bass
    BandSpec(2, 3, 1.00f), // 86 - 129  bass
    BandSpec(3, 5, 1.00f), // 129 - 216 bass
    BandSpec(5, 7, 1.00f), // 216 - 301 bass + mid
    BandSpec(7, 10, 1.00f), // 301 - 430 mid
    BandSpec(10, 13, 1.00f), // 430 - 560 mid
    BandSpec(13, 19, 1.00f), // 560 - 818 mid
    BandSpec(19, 26, 1.00f), // 818 - 1120 mid (1kHz 居中)
    BandSpec(26, 33, 1.00f), // 1120 - 1421 mid
    BandSpec(33, 44, 1.00f), // 1421 - 1895 mid
    BandSpec(44, 56, 1.00f), // 1895 - 2412 mid + high-mid
    BandSpec(56, 70, 1.00f), // 2412 - 3015 high-mid
    BandSpec(70, 86, 1.00f), // 3015 - 3704 high-mid
    BandSpec(86, 104, 1.00f), // 3704 - 4479 high-mid
    BandSpec(104, 165, 0.88f), // 4479 - 7106 high-mid + high (轻微阻尼)
    BandSpec(165, 215, 0.70f), // 7106 - 9259 high (阻尼，避开混叠段)
)

/** 粉噪归一化表，逐字对齐固件 `fftResultPink`。 */
internal val FftPink: List<Float> = listOf(
    1.70f, 1.71f, 1.73f, 1.78f, 1.68f, 1.56f, 1.55f, 1.63f,
    1.79f, 1.62f, 1.80f, 2.06f, 2.47f, 3.35f, 6.83f, 9.55f,
)
