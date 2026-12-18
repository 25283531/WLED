package ca.cgagnier.wlednativeandroid.ui.effects

/** 灯效参数名：由固件 metadata（FX.cpp _data_FX_MODE_*）解析，顺序 sx,ix,c1,c2,c3,o1,o2,o3。空串=该参数不参与运算，不显示滑杆/开关。 */
object EffectParams {
    val labels: Map<Int, List<String>> = mapOf(
        0 to listOf("", "", "", "", "", "", "", ""), // Solid
        1 to listOf("速度", "点亮时长", "", "", "", "", "", ""), // Blink
        2 to listOf("速度", "", "", "", "", "", "", ""), // Breathe
        3 to listOf("速度", "饱和度", "", "", "", "", "", ""), // Colorloop
        4 to listOf("速度", "尺寸", "", "", "", "", "", ""), // Rainbow
        6 to listOf("速度", "波浪宽度", "", "", "", "", "", ""), // Running
        7 to listOf("重复速度", "溶解速度", "", "", "", "随机", "完整溶解", ""), // Dissolve
        9 to listOf("速度", "宽度", "", "", "", "", "", ""), // Chase
        11 to listOf("速度", "柔和度", "", "", "", "", "", ""), // Colorful
        12 to listOf("", "喷发频率", "", "", "", "", "", ""), // Fireworks
        13 to listOf("速度", "扩散范围", "", "", "", "", "", ""), // Gradient
        14 to listOf("速度", "球数量", "", "", "", "碰撞", "叠加", "拖尾"), // Rolling Balls
        15 to listOf("闪烁速度", "光点数量", "", "", "", "", "", ""), // Fairy
        16 to listOf("速度", "模糊", "", "", "", "", "", ""), // Image
        17 to listOf("速度", "拖尾", "", "", "", "", "", ""), // Juggle
        18 to listOf("速度", "色相偏移", "", "", "", "", "", ""), // Colorwaves
        21 to listOf("速度", "拖尾", "", "", "", "渐变", "", "平滑"), // Meteor
        22 to listOf("速度", "平滑度", "", "", "", "", "", ""), // Railway
        23 to listOf("速度", "波纹数量", "模糊", "", "", "", "叠加", ""), // Ripple
        24 to listOf("速度", "强度", "", "", "", "", "叠加", ""), // Glitter
        27 to listOf("速度", "模糊", "", "", "", "涂抹", "", ""), // Crazy Bees
        28 to listOf("消退速度", "模糊", "", "", "", "", "", ""), // Ghost Rider
        30 to listOf("速度", "纵向位置", "拖尾", "字号", "旋转", "渐变", "自定义字体", "反向"), // Scrolling Text
        31 to listOf("速度", "缩放", "", "", "", "填充", "缩放聚焦", "交替模式"), // Distortion Waves
        32 to listOf("速度", "平滑度", "密度", "", "", "", "", ""), // Soap
        33 to listOf("速度", "", "横向偏移", "纵向偏移", "触手数量", "快速三角", "", ""), // Octopus
        34 to listOf("速度", "模糊", "振幅1", "振幅2", "振幅3", "", "流动", ""), // Waving Cell
        35 to listOf("速度", "灵敏度", "", "", "", "", "", ""), // Pixelwave
        39 to listOf("相位", "像素数量", "", "", "", "", "", ""), // Plasmoid
        40 to listOf("消退速度", "水洼大小", "", "", "", "", "", ""), // Puddles
        41 to listOf("速度", "颜色调整", "频段选择", "最小音量", "", "", "", ""), // Waterfall
        42 to listOf("", "", "", "", "", "", "", ""), // Freqpixels
        43 to listOf("速度", "强度", "", "", "", "", "", ""), // Noisefire
        45 to listOf("速度", "缩放", "", "", "", "", "", ""), // Noise2D
        47 to listOf("速度", "生成速率", "拖尾", "", "", "自定义颜色", "", ""), // Matrix
        48 to listOf("速度", "", "", "", "", "", "", ""), // Metaballs
        49 to listOf("下落速度", "灵敏度", "", "", "", "", "", ""), // Gravcenter
        50 to listOf("滚动速度", "", "频段数量", "", "", "", "", ""), // Funky Plank
        51 to listOf("速度", "模糊", "", "", "", "", "", ""), // Pulser
        52 to listOf("消退速度", "模糊", "", "", "", "", "", ""), // Blurz
        53 to listOf("旋转速度", "模糊", "", "", "", "双生", "涂抹", ""), // Drift
        54 to listOf("放大倍数", "灵敏度", "", "", "", "", "模糊", ""), // Waverly
        55 to listOf("变化幅度", "亮度", "", "", "", "", "", ""), // Sun Radiation
        56 to listOf("速度", "光线数量", "", "", "模糊", "渐变", "涂抹", "光点"), // Colored Bursts
        57 to listOf("", "迭代次数", "中心横坐标", "中心纵坐标", "区域大小", "模糊", "", ""), // Julia
        61 to listOf("速度", "灵敏度", "模糊", "", "", "", "", ""), // Swirl
        63 to listOf("横向频率", "纵向频率", "模糊", "", "", "涂抹", "", ""), // Frizzles
        64 to listOf("色相速度", "效果速度", "", "", "", "", "", ""), // Flow Stripe
        67 to listOf("滚动速度", "纵向频率", "模糊", "", "", "涂抹", "", ""), // DNA Spiral
        68 to listOf("消退速度", "外层纵向频率", "外层横向频率", "内层横向频率", "内层纵向频率", "实心", "", "模糊"), // Black Hole
        69 to listOf("", "", "", "", "", "", "", ""), // Rocktaves
        74 to listOf("速度", "强度", "云朵", "颜色数量", "距离", "", "", "柔和氛围"), // Color Clouds
        75 to listOf("速度", "交织幅度", "", "", "", "", "", ""), // 极光之舞
        76 to listOf("速度", "萤火虫数量", "呼吸幅度", "", "", "", "", ""), // Lumi Forest
        77 to listOf("速度", "网格密度", "锐度", "", "", "", "", ""), // Lumi Caustics
        78 to listOf("", "", "", "", "", "", "", ""), // Stage Light
        79 to listOf("速度", "强度", "", "", "", "", "", ""), // Tri-band Breath
        80 to listOf("速度", "强度", "", "", "", "", "", ""), // Audio Spiral
        81 to listOf("", "", "", "", "", "", "", ""), // Sonic Pulse
        82 to listOf("速度", "强度", "", "", "", "", "", ""), // Bass Lava
        83 to listOf("速度", "强度", "", "", "", "", "", ""), // Spectrum Lamp
        84 to listOf("", "", "", "", "", "", "", ""), // Audio Solution
        85 to listOf("速度", "丝带宽度", "螺旋扭转", "", "", "", "", ""), // Cyl Neon Vortex
        86 to listOf("速度", "熔岩球数量", "暖色倾向", "", "", "", "", ""), // Cyl Lava Lamp
        87 to listOf("速度", "光环数量", "波浪倾角", "", "", "", "", ""), // Cyl Cyber Rings
        88 to listOf("速度", "地平线高度", "微光波纹", "", "", "", "", ""), // Cyl Sunrise Halo
        89 to listOf("速度", "浪峰高度", "海沫高光", "", "", "", "", ""), // Cyl Ocean Wave
        90 to listOf("速度", "横梁脉动", "螺旋扭转", "", "", "", "", ""), // Cyl Double Helix
        91 to listOf("流沙速度", "旋涡转速", "停顿时长", "", "", "", "", ""), // Cyl Hourglass
        92 to listOf("扫射转速", "光束宽度", "双光束", "", "", "", "", ""), // Cyl Lighthouse
        93 to listOf("下落速度", "密度", "水花强度", "", "", "", "", ""), // Cyl Neon Rain
        94 to listOf("旋涡转速", "灵敏度", "螺旋扭转", "", "", "", "", ""), // Cyl Sonic Tornado
        95 to listOf("速度", "泡泡数量", "主题配色", "", "", "", "", ""), // Cyl Boba Parade
        96 to listOf("玩耍速度", "腮红强度", "心情模式", "", "", "", "", ""), // Cyl Cloud Pet
        97 to listOf("相位", "锐度", "密度", "", "", "", "", ""), // Cyl Quantum Lattice
        98 to listOf("信号速度", "突触数量", "主题配色", "", "", "", "", ""), // Cyl Neural Pulse
        99 to listOf("流沙速度", "虹彩强度", "暖色倾向", "", "", "", "", ""), // Cyl Prism Glass
        100 to listOf("弹跳速度", "灵敏度", "糖果配色", "", "", "", "", ""), // Cyl Jelly Bounce
        101 to listOf("摇摆速度", "灵敏度", "主题配色", "", "", "", "", ""), // Cyl Cat Ears EQ
        102 to listOf("巡航速度", "灵敏度", "反应堆强度", "", "", "", "", ""), // Cyl Warp Drive
        103 to listOf("扫描速度", "灵敏度", "雷达配色", "", "", "", "", ""), // Cyl Holo HUD
        104 to listOf("流沙速度", "灵敏度", "主题配色", "", "", "", "", ""), // Cyl Cyber Equator
        105 to listOf("演化速度", "纹理", "珊瑚类型", "", "", "", "", ""), // Cyl Turing Coral
        106 to listOf("流沙速度", "旋涡强度", "残留时长", "", "", "", "", ""), // Cyl Fluid Smoke
        107 to listOf("旋转速度", "光带宽度", "双环", "", "", "", "", ""), // Cyl 3D Mobius
        108 to listOf("滴落频率", "灵敏度", "共振强度", "", "", "", "", ""), // Cyl Wave PDE
        109 to listOf("磁场旋转", "灵敏度", "金属质感", "", "", "", "", ""), // Cyl Ferrofluid
        110 to listOf("轨道速度", "引力强度", "拖尾", "", "", "", "", ""), // Cyl Gravity Well
        111 to listOf("漫游速度", "同步耦合度", "丛林金·海蓝·樱粉", "", "", "", "", ""), // Cyl Firefly Sync
        112 to listOf("飘落速度", "阵风强度", "樱花·冬雪·秋枫", "", "", "", "", ""), // Cyl Petal Snow
        113 to listOf("游动速度", "伞盖收缩幅度", "深海荧光·粉蓝·彩虹", "", "", "", "", ""), // Cyl Jellyfish
        114 to listOf("结霜速度", "分叉密度", "冰蓝·极光紫", "", "", "", "", ""), // Cyl Hoarfrost
        115 to listOf("流速", "层次柔和度", "欧泊·暖阳·壁炉", "", "", "", "", ""), // Cyl Opal Sunbeam
        116 to listOf("倾倒速度", "气泡绵密度", "香槟金·桃红·薄荷苏打", "", "", "", "", ""), // Cyl Champagne
        117 to listOf("流淌速度", "湿润高光", "色系偏移", "", "", "", "", ""), // Cyl Paint Pour
        118 to listOf("下落速度", "方块高光", "经典色·霓虹色", "", "", "", "", ""), // Cyl Tetris 360
        119 to listOf("雷暴频率", "音频灵敏度", "电蓝·紫电·金雷", "", "", "", "", ""), // Cyl Storm Lightning
        120 to listOf("微风速度", "音频灵敏度", "暖金·星蓝·粉紫", "", "", "", "", ""), // Cyl Dandelion
        121 to listOf("重力流速", "音频灵敏度", "色相偏移", "", "", "", "", ""), // Cyl Sound Paint
        122 to listOf("光影流速", "正面柔光亮度", "洗墙朝向", "", "", "", "", ""), // Cyl Wall Wash
    )
    fun label(effectId: Int?, index: Int): String = effectId?.let { labels[it]?.getOrNull(index) }.orEmpty()
}
