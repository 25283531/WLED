"""从固件灯效清单生成 App 侧的 Kotlin 灯效目录。

数据源: firmware/effects_enabled.json（由 tools/gen_effect_index.py 从固件源码解析）
        —— 槽位与固件运行时 fx 值严格一一对应，`idx` 就是可以直接写进 `seg.fx` 的值。
输出:   app/app/src/main/java/ca/cgagnier/wlednativeandroid/ui/effects/EffectCatalog.kt

「律动模式」（mood）是 App 侧的产品分类，固件没有这个概念：
    AURORA 幻彩极光 —— 一切以色彩流动为主的氛围效果
    MUSIC  音乐律动 —— 由音频频谱驱动的效果（GEQ、频谱、声波类）
    TEXT   动态字幕 —— 设备页专用胶囊，对应「创作」页收藏的自定义图文，
                        灯效库里不再提供该分类
「睡眠夜灯」不是分类，而是设备页的一键暖光动作，故不在此建模。
分类按固件宏名（FX_MODE_*）白名单硬编码，与 id 解耦，宁可漏收也不猜。

用法:
    python tools/gen_effect_catalog.py
"""

from __future__ import annotations

import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, "firmware", "effects_enabled.json")
TARGET = os.path.join(
    ROOT,
    "app", "app", "src", "main", "java", "ca", "cgagnier", "wlednativeandroid",
    "ui", "effects", "EffectCatalog.kt",
)

# 「字画」：自定义图片 + 自定义文字（固件里只有这两个效果直接消费用户内容）
ART_EFFECT_NAMES = {"Image", "Scrolling Text"}

# 不再进入灯效库、但仍需按名反查 id 的固件效果。
# 自定义图文改由「创作」页直接上传 GIF + 切到 Image 播放，因此这两个效果
# 只在目录里保留 id 映射（hidden），不出现在灯效库、筛选和快捷卡片中。
HIDDEN_NAMES = {"Image", "Scrolling Text"}

# 「常用」：按实际使用频率人工挑选，覆盖开关灯之外最常触碰的效果
POPULAR_NAMES = {
    "Blink", "Breathe", "Colorloop", "Rainbow", "Chase",
    "Fireworks", "Meteor", "Ripple",
    "Scrolling Text", "Matrix", "Image",
    "极光之舞",
}

# 「音乐律动」：音频直接决定画面主体的效果。
# 只收频谱 / 节拍 / 音量包络真正驱动视觉的那一批；音量仅作为亮度辅助、
# 关掉音乐也能独立成景的老式 1D 效果（Pixelwave、Juggles、Matripix、Plasmoid、
# 2D Swirl、PS Attractor）不再强行归入。
MUSIC_IDS = {
    # 频谱 / 节拍 / 音量包络驱动
    "FX_MODE_FREQPIXELS", "FX_MODE_PS1DGEQ",
    "FX_MODE_STAGELIGHT", "FX_MODE_TRIBREATH", "FX_MODE_AUDIOSPIRAL",
    "FX_MODE_SONICPULSE", "FX_MODE_BASSLAVA", "FX_MODE_SPECTRUMLAMP",
    "FX_MODE_AUDIOSOLUTION",
    "FX_MODE_CYL_SONIC_TORNADO",
    "FX_MODE_CYL_JELLY_BOUNCE", "FX_MODE_CYL_CAT_EQ",
    "FX_MODE_CYL_WARP_DRIVE", "FX_MODE_CYL_HOLO_HUD",
    "FX_MODE_CYL_CYBER_EQUATOR",
    "FX_MODE_CYL_WAVE_PDE", "FX_MODE_CYL_FERROFLUID",
    "FX_MODE_CYL_GRAVITY_WELL",
    # WLED 传统音频效果中，画面主体仍由声音驱动的部分
    "FX_MODE_NOISEFIRE", "FX_MODE_PUDDLES", "FX_MODE_WATERFALL",
    "FX_MODE_NOISEMOVE", "FX_MODE_BLURZ", "FX_MODE_ROCKTAVES",
    "FX_MODE_GRAVIMETER", "FX_MODE_GRAVCENTER",
    # 2D 频谱 / 声波
    "FX_MODE_2DFUNKYPLANK", "FX_MODE_2DWAVERLY",
}

# 中文显示名：只收录当前固件实际启用的 95 个灯效。
# 命名原则是「一眼能想到画面」优先，再兼顾一点意境，避免直译造成的生硬感。
NAME_ZH = {
    # ── 基础与 1D ──────────────────────────────────────────────
    "FX_MODE_STATIC": "静谧纯色",
    "FX_MODE_BLINK": "明灭之间",
    "FX_MODE_BREATH": "暖阳呼吸",
    "FX_MODE_RAINBOW": "流光循环",
    "FX_MODE_RAINBOW_CYCLE": "七彩长虹",
    "FX_MODE_THEATER_CHASE": "跑马灯",
    "FX_MODE_RUNNING_LIGHTS": "追光而跑",
    "FX_MODE_DISSOLVE": "星尘溶解",
    "FX_MODE_MULTI_STROBE": "疾速频闪",
    "FX_MODE_CHASE_COLOR": "流光追逐",
    "FX_MODE_CHASE_FLASH_RANDOM": "乱序惊鸿",
    "FX_MODE_COLORFUL": "缤纷万象",
    "FX_MODE_FIREWORKS": "烟火人间",
    "FX_MODE_GRADIENT": "渐变流光",
    "FX_MODE_ROLLINGBALLS": "滚珠逐光",
    "FX_MODE_FAIRY": "绿野迷踪",
    "FX_MODE_IMAGE": "自定义图片",
    "FX_MODE_JUGGLE": "抛光弄影",
    "FX_MODE_COLORWAVES": "彩浪翻涌",
    "FX_MODE_NOISE16_4": "雾海浮光",
    "FX_MODE_COLORTWINKLE": "彩屑星闪",
    "FX_MODE_METEOR": "流星赶月",
    "FX_MODE_RAILWAY": "铁轨流光",
    "FX_MODE_RIPPLE": "涟漪轻漾",
    "FX_MODE_GLITTER": "碎钻微光",
    "FX_MODE_STARBURST": "星芒逐夜",
    "FX_MODE_SUNRISE": "晨曦初露",
    "FX_MODE_PIXELWAVE": "像素涟漪",
    "FX_MODE_JUGGLES": "流光飞舞",
    "FX_MODE_MATRIPIX": "像素星河",
    "FX_MODE_GRAVIMETER": "声压浮标",
    "FX_MODE_PLASMOID": "等离子团",
    "FX_MODE_PUDDLES": "声波水洼",
    "FX_MODE_WATERFALL": "声瀑流泉",
    "FX_MODE_FREQPIXELS": "频谱像素",
    "FX_MODE_NOISEFIRE": "噪声之火",
    "FX_MODE_NOISEMOVE": "声随影动",
    "FX_MODE_GRAVCENTER": "声压重心",
    "FX_MODE_BLURZ": "朦胧幻影",
    "FX_MODE_ROCKTAVES": "摇滚音阶",
    "FX_MODE_FLOWSTRIPE": "流光条纹",
    "FX_MODE_PS1DGEQ": "线型频谱",
    # ── 2D ────────────────────────────────────────────────────
    "FX_MODE_2DCRAZYBEES": "疯狂蜜蜂",
    "FX_MODE_2DGHOSTRIDER": "幽影骑士",
    "FX_MODE_2DBLOBS": "灵团浮游",
    "FX_MODE_2DSCROLLTEXT": "动态字幕",
    "FX_MODE_2DDISTORTIONWAVES": "扭曲波纹",
    "FX_MODE_2DSOAP": "皂泡幻影",
    "FX_MODE_2DOCTOPUS": "八爪流光",
    "FX_MODE_2DWAVINGCELL": "波动细胞",
    "FX_MODE_2DNOISE": "二维噪声",
    "FX_MODE_2DDNA": "基因链",
    "FX_MODE_2DMATRIX": "数字雨",
    "FX_MODE_2DMETABALLS": "融球幻境",
    "FX_MODE_2DFUNKYPLANK": "律动光板",
    "FX_MODE_2DPULSER": "脉冲心跳",
    "FX_MODE_2DDRIFT": "星云漂移",
    "FX_MODE_2DWAVERLY": "声之波纹",
    "FX_MODE_2DSUNRADIATION": "日冕辐射",
    "FX_MODE_2DCOLOREDBURSTS": "彩光迸发",
    "FX_MODE_2DJULIA": "朱莉娅集",
    "FX_MODE_2DGAMEOFLIFE": "生命游戏",
    "FX_MODE_2DTARTAN": "格纹呢喃",
    "FX_MODE_2DPOLARLIGHTS": "极地漫游",
    "FX_MODE_2DSWIRL": "流光旋涡",
    "FX_MODE_2DLISSAJOUS": "李萨如曲线",
    "FX_MODE_2DFRIZZLES": "蜷曲星火",
    "FX_MODE_2DHIPHOTIC": "催眠漩涡",
    "FX_MODE_2DSINDOTS": "正弦光点",
    "FX_MODE_2DDNASPIRAL": "基因螺旋",
    "FX_MODE_2DBLACKHOLE": "黑洞引力",
    "FX_MODE_PARTICLEPERLIN": "朦胧噪声",
    "FX_MODE_PARTICLEBOX": "光盒",
    "FX_MODE_PARTICLEATTRACTOR": "粒子吸引子",
    "FX_MODE_COLORCLOUDS": "彩云",
    # ── 光屿自研 ──────────────────────────────────────────────
    "FX_MODE_LUMI_AURORA": "极光之舞",
    "FX_MODE_LUMI_FOREST": "林间萤光",
    "FX_MODE_LUMI_CAUSTICS": "深海波光",
    "FX_MODE_STAGELIGHT": "舞台灯",
    "FX_MODE_TRIBREATH": "三频呼吸",
    "FX_MODE_AUDIOSPIRAL": "音律螺旋",
    "FX_MODE_SONICPULSE": "声波脉冲",
    "FX_MODE_BASSLAVA": "低频熔岩",
    "FX_MODE_SPECTRUMLAMP": "频谱灯",
    "FX_MODE_AUDIOSOLUTION": "音律溶液",
    # ── 圆柱专有（Gemini 套件，百分比自适应） ──
    "FX_MODE_CYL_NEON_VORTEX": "霓虹流光旋涡",
    "FX_MODE_CYL_LAVA_LAMP": "日落熔岩灯",
    "FX_MODE_CYL_CYBER_RINGS": "赛博脉冲光环",
    "FX_MODE_CYL_SUNRISE_HALO": "晨曦破晓渐变",
    "FX_MODE_CYL_OCEAN_WAVE": "海浪极光幕",
    "FX_MODE_CYL_DOUBLE_HELIX": "双螺旋星轨",
    "FX_MODE_CYL_HOURGLASS": "沙漏流金",
    "FX_MODE_CYL_LIGHTHOUSE": "灯塔探照扫光",
    "FX_MODE_CYL_NEON_RAIN": "霓虹雨瀑",
    "FX_MODE_CYL_SONIC_TORNADO": "音波能量柱",
    "FX_MODE_CYL_BOBA_PARADE": "啵啵奶茶派对",
    "FX_MODE_CYL_CLOUD_PET": "云朵小萌宠",
    "FX_MODE_CYL_QUANTUM_LATTICE": "量子晶格场",
    "FX_MODE_CYL_NEURAL_PULSE": "神经网络突触",
    "FX_MODE_CYL_PRISM_GLASS": "液态全息棱镜",
    "FX_MODE_CYL_JELLY_BOUNCE": "果冻蹦蹦糖",
    "FX_MODE_CYL_CAT_EQ": "猫耳音浪舞",
    "FX_MODE_CYL_WARP_DRIVE": "曲率跃迁引擎",
    "FX_MODE_CYL_HOLO_HUD": "全息雷达扫描",
    "FX_MODE_CYL_CYBER_EQUATOR": "超导赤道共振",
    "FX_MODE_CYL_TURING_CORAL": "反应扩散珊瑚",
    "FX_MODE_CYL_FLUID_SMOKE": "旋涡星云流体",
    "FX_MODE_CYL_3D_MOBIUS": "3D 莫比乌斯星环",
    "FX_MODE_CYL_WAVE_PDE": "实时波动方程涟漪",
    "FX_MODE_CYL_FERROFLUID": "音频磁流体尖峰",
    "FX_MODE_CYL_GRAVITY_WELL": "星际引力井轨道",
}

# 每个灯效点开时的默认观感。用户手动调过之后不再跟随设备当前值，
# 避免「上一个灯效的速度/强度/颜色」把敏感灯效直接带跑偏。
# 值为 (速度, 强度, 调色板名) 或 (速度, 强度, 调色板名, [三个颜色])。
DEFAULT_COLORS = [0xFFD9A0, 0x7FE7FF, 0xFF7AC8]  # 暖金 / 冰青 / 柔粉

DEFAULTS = {
    "Solid": (0, 128, "Color 1", [0xFFD9A0, 0x7FE7FF, 0xFF7AC8]),
    "Blink": (128, 128, "Color 1"),
    "Breathe": (45, 60, "Color 1"),
    "Colorloop": (100, 180, "Default"),
    "Rainbow": (120, 200, "Rainbow"),
    "Theater": (150, 128, "Color 1"),
    "Running": (150, 128, "Color 1"),
    "Dissolve": (120, 160, "Rainbow"),
    "Strobe Mega": (200, 200, "Color 1"),
    "Chase": (150, 180, "Color 1"),
    "Chase Flash Rnd": (150, 160, "Default"),
    "Colorful": (120, 180, "Rainbow"),
    "Fireworks": (160, 200, "Fire"),
    "Gradient": (100, 160, "Default"),
    "Rolling Balls": (120, 128, "Rainbow"),
    "Fairy": (100, 150, "Default"),
    "Image": (0, 128, "Default"),
    "Juggle": (120, 150, "Default"),
    "Colorwaves": (100, 160, "Rainbow"),
    "Noise 4": (90, 150, "Aurora"),
    "Colortwinkles": (100, 150, "Rainbow"),
    "Meteor": (150, 160, "Ocean"),
    "Railway": (130, 128, "Color 1"),
    "Ripple": (100, 160, "Ocean"),
    "Glitter": (140, 180, "Color 1"),
    "Fireworks Starburst": (160, 200, "Fire"),
    "Sunrise": (80, 150, "Sunset"),
    "Pixelwave": (130, 160, "Default"),
    "Juggles": (120, 150, "Default"),
    "Matripix": (140, 160, "Default"),
    "Gravimeter": (150, 160, "Default"),
    "Plasmoid": (120, 150, "Default"),
    "Puddles": (110, 160, "Ocean"),
    "Waterfall": (150, 180, "Ocean"),
    "Freqpixels": (128, 180, "Default", [0x00F5FF, 0x1E78FF, 0xAF28FF]),
    "Noisefire": (120, 180, "Fire"),
    "Noisemove": (110, 160, "Rainbow"),
    "Gravcenter": (150, 160, "Default"),
    "Blurz": (120, 160, "Rainbow"),
    "Rocktaves": (128, 180, "Rainbow"),
    "Flow Stripe": (140, 160, "Rainbow"),
    "PS GEQ 1D": (128, 190, "Rainbow"),
    "Crazy Bees": (130, 160, "Default"),
    "Ghost Rider": (120, 170, "Fire"),
    "Blobs": (110, 150, "Default"),
    "Scrolling Text": (120, 128, "Default"),
    "Distortion Waves": (110, 150, "Aurora"),
    "Soap": (100, 150, "Default"),
    "Octopus": (110, 150, "Default"),
    "Waving Cell": (100, 150, "Default"),
    "Noise2D": (100, 150, "Ocean"),
    "DNA": (100, 160, "Aurora"),
    "Matrix": (130, 170, "Forest"),
    "Metaballs": (100, 150, "Lava"),
    "Funky Plank": (140, 180, "Rainbow"),
    "Pulser": (100, 160, "Default"),
    "Drift": (100, 150, "Ocean"),
    "Waverly": (110, 160, "Aurora"),
    "Sun Radiation": (100, 160, "Fire"),
    "Colored Bursts": (140, 190, "Rainbow"),
    "Julia": (90, 160, "Magenta"),
    "Game Of Life": (120, 150, "Forest"),
    "Tartan": (100, 150, "Default"),
    "Polar Lights": (95, 150, "Aurora"),
    "Swirl": (120, 160, "Ocean"),
    "Lissajous": (100, 150, "Default"),
    "Frizzles": (150, 190, "Fire"),
    "Hiphotic": (100, 160, "Default"),
    "Sindots": (120, 150, "Rainbow"),
    "DNA Spiral": (100, 160, "Aurora"),
    "Black Hole": (90, 170, "Magenta"),
    "PS Fuzzy Noise": (100, 160, "Default"),
    "PS Box": (100, 150, "Default"),
    "PS Attractor": (100, 160, "Default"),
    "Color Clouds": (100, 160, "Default"),
    "极光之舞": (115, 140, "Aurora"),
    "Lumi Forest": (100, 150, "Forest"),
    "Lumi Caustics": (90, 150, "Ocean"),
    "Stage Light": (128, 192, "Colors Only", [0xFFFFFF, 0xFFFFFF, 0xFFFFFF]),
    "Tri-band Breath": (128, 160, "Colors Only", [0xFF7020, 0x30FF90, 0x5080FF]),
    "Audio Spiral": (128, 150, "Colors Only", [0xF56E0F, 0x1491FF, 0xFFFFFF]),
    "Sonic Pulse": (128, 160, "Colors Only", [0x2060FF, 0x00E5FF, 0x66FFFF]),
    "Bass Lava": (100, 160, "Colors Only", [0xFFA523, 0xA50E1C, 0x1A083A]),
    "Spectrum Lamp": (128, 170, "Colors Only", [0xFF4020, 0x20FF80, 0x4060FF]),
    "Audio Solution": (128, 160, "Colors Only", [0x00F5FF, 0xF5A623, 0x1A083A]),
    "Cyl Neon Vortex": (110, 140, "Default"),
    "Cyl Lava Lamp": (70, 140, "Default"),
    "Cyl Cyber Rings": (120, 130, "Default"),
    "Cyl Sunrise Halo": (50, 128, "Default"),
    "Cyl Ocean Wave": (90, 140, "Default"),
    "Cyl Double Helix": (100, 150, "Default"),
    "Cyl Hourglass": (90, 128, "Default"),
    "Cyl Lighthouse": (85, 110, "Default"),
    "Cyl Neon Rain": (130, 150, "Default"),
    "Cyl Sonic Tornado": (110, 180, "Default"),
    "Cyl Boba Parade": (100, 180, "Default"),
    "Cyl Cloud Pet": (90, 180, "Default"),
    "Cyl Quantum Lattice": (110, 180, "Default"),
    "Cyl Neural Pulse": (125, 180, "Default"),
    "Cyl Prism Glass": (85, 190, "Default"),
    "Cyl Jelly Bounce": (130, 180, "Default"),
    "Cyl Cat Ears EQ": (110, 180, "Default"),
    "Cyl Warp Drive": (125, 180, "Default"),
    "Cyl Holo HUD": (115, 180, "Default"),
    "Cyl Cyber Equator": (120, 185, "Default"),
    "Cyl Turing Coral": (128, 140, "Default"),
    "Cyl Fluid Smoke": (120, 170, "Default"),
    "Cyl 3D Mobius": (105, 140, "Default"),
    "Cyl Wave PDE": (120, 185, "Default"),
    "Cyl Ferrofluid": (115, 185, "Default"),
    "Cyl Gravity Well": (120, 180, "Default"),
    "Cyl Firefly Sync": (90, 185, "Default"),
    "Cyl Petal Snow": (110, 150, "Default"),
    "Cyl Jellyfish": (85, 160, "Default"),
    "Cyl Hoarfrost": (110, 160, "Default"),
    "Cyl Opal Sunbeam": (55, 170, "Default"),
    "Cyl Champagne": (115, 180, "Default"),
    "Cyl Paint Pour": (110, 170, "Default"),
    "Cyl Tetris 360": (145, 140, "Default"),
    "Cyl Storm Lightning": (125, 180, "Default"),
    "Cyl Dandelion": (105, 185, "Default"),
    "Cyl Sound Paint": (125, 190, "Default"),
    "Cyl Wall Wash": (75, 140, "Default"),
}


def default_of(entry: dict):
    """返回 (速度, 强度, 调色板名, 颜色列表)。每个启用灯效都必须有一条默认值。"""
    value = DEFAULTS.get(entry["name"])
    if value is None:
        print(f"警告: 灯效「{entry['name']}」缺少默认观感，已回落到通用默认值", file=sys.stderr)
        return 128, 128, "Default", DEFAULT_COLORS
    if len(value) == 3:
        return value[0], value[1], value[2], DEFAULT_COLORS
    return value[0], value[1], value[2], value[3]


CATEGORY_CONST = {
    "ONE_D": "ONE_D",
    "TWO_D": "TWO_D",
    "ART": "ART",
}


def categorize(entry: dict) -> str:
    name = entry["name"]
    fx = entry["fx"]
    if name in ART_EFFECT_NAMES:
        return "ART"
    # FX_MODE_LUMI_AURORA 是自定义命名的 2D 效果，用 setPixelColorXY 逐点绘制，
    # 宏名不带 2D 前缀，只能靠白名单识别。LUMI 系列同理。
    if fx.startswith(("FX_MODE_LUMI", "FX_MODE_CYL")):
        return "TWO_D"
    if fx.startswith(("FX_MODE_2D", "FX_MODE_PARTICLE", "FX_MODE_PS")):
        return "TWO_D"
    return "ONE_D"


def mood_of(entry: dict) -> str:
    fx = entry["fx"]
    # Image 只用于播放「创作」页投送的自定义图文，归到设备页的「动态字幕」胶囊。
    if fx == "FX_MODE_IMAGE":
        return "TEXT"
    if fx in MUSIC_IDS:
        return "MUSIC"
    return "AURORA"


def kotlin_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"').replace("$", "\\$") + '"'


def main() -> int:
    if not os.path.exists(SOURCE):
        print(f"缺少数据源: {SOURCE}", file=sys.stderr)
        return 1

    with open(SOURCE, encoding="utf-8") as handle:
        raw = json.load(handle)

    # 清单是槽位表，未被固件注册的槽位是 null（固件里是 "RSVD" 占位）。
    # 只有真正注册了的效果才会出现在 App 的灯效库里。
    effects = [e for e in raw if e and e.get("name")]

    seen_names = {e["name"] for e in effects}
    missing = (ART_EFFECT_NAMES | POPULAR_NAMES) - seen_names
    if missing:
        print(f"警告: 以下名称在固件清单中不存在 -> {sorted(missing)}", file=sys.stderr)

    lines = [
        "// 由 tools/gen_effect_catalog.py 自动生成，请勿手工编辑。",
        "// 数据源: firmware/effects_enabled.json（idx 即 WLED 运行时 fx 值）",
        "package ca.cgagnier.wlednativeandroid.ui.effects",
        "",
        "/** 灯效分类。1D 与 2D 由固件效果类型决定，「字画」是能直接显示用户内容的效果子集。 */",
        "enum class EffectCategory { ONE_D, TWO_D, ART }",
        "",
        "/**",
        " * 律动模式：App 侧的产品分类，对应设备页的律动胶囊与灯效库的 Tab。",
        " *",
        " * 固件没有这个概念，分类由 [EffectCatalog] 的 id 白名单决定。",
        " */",
        "enum class EffectMood { AURORA, MUSIC, TEXT }",
        "",
        "/**",
        " * 一个固件灯效。",
        " *",
        " * @property id 运行时 fx 值，可直接写入 `seg.fx`。",
        " * @property name 固件提供的英文名称（`/json/effects` 同一份数据，此处固化以便离线展示）。",
        " * @property nameZh 中文显示名；未收录时与 [name] 相同。",
        " * @property category 见 [EffectCategory]。",
        " * @property mood 律动胶囊的分组，见 [EffectMood]。",
        " * @property isPopular 是否列入「常用」。",
        " * @property preview 预览 GIF 的资源名（assets/effect_previews/<preview>.webp），即效果 id。",
        " * @property defaultSpeed 点选该灯效时下发的默认速度（0..255）。",
        " * @property defaultIntensity 点选该灯效时下发的默认强度（0..255）。",
        " * @property defaultPalette 默认调色板的固件名，运行时经 [PaletteCatalog] 反查 id。",
        " * @property defaultColors 默认的三个颜色槽，`0xRRGGBB`。",
        " * @property hidden 为 true 时仅保留 id 映射，不出现在灯效库、筛选与快捷卡片中。",
        " */",
        "data class EffectInfo(",
        "    val id: Int,",
        "    val name: String,",
        "    val nameZh: String,",
        "    val category: EffectCategory,",
        "    val mood: EffectMood,",
        "    val defaultSpeed: Int,",
        "    val defaultIntensity: Int,",
        "    val defaultPalette: String,",
        "    val defaultColors: List<Int>,",
        "    val isPopular: Boolean,",
        "    val preview: String?,",
        "    val hidden: Boolean = false,",
        ") {",
        "    val hasPreview: Boolean get() = preview != null",
        "",
        "    /** 有中文名时优先显示中文，英文名作为副标题。 */",
        "    val hasChineseName: Boolean get() = nameZh != name",
        "}",
        "",
        "object EffectCatalog {",
        "    val all: List<EffectInfo> = listOf(",
    ]

    for entry in effects:
        name = entry["name"]
        idx = entry["idx"]
        category = categorize(entry)
        popular = "true" if name in POPULAR_NAMES else "false"
        # 预览图以效果 id 命名；资产不存在时输出 null，App 显示占位块
        preview_path = os.path.join(ROOT, "app", "app", "src", "main", "assets", "effect_previews", f"{idx}.webp")
        preview_literal = kotlin_string(str(idx)) if os.path.exists(preview_path) else "null"
        zh = NAME_ZH.get(entry["fx"], name)
        hidden_literal = ", hidden = true" if name in HIDDEN_NAMES else ""
        speed, intensity, palette_name, colors = default_of(entry)
        colors_literal = ", ".join(f"0x{c:06X}" for c in colors)
        lines.append(
            f"        EffectInfo({idx}, {kotlin_string(name)}, {kotlin_string(zh)}, "
            f"EffectCategory.{CATEGORY_CONST[category]}, EffectMood.{mood_of(entry)}, "
            f"{speed}, {intensity}, {kotlin_string(palette_name)}, listOf({colors_literal}), "
            f"{popular}, {preview_literal}{hidden_literal}),"
        )

    lines += [
        "    )",
        "",
        "    private val byId: Map<Int, EffectInfo> = all.associateBy { it.id }",
        "",
        "    fun find(id: Int?): EffectInfo? = id?.let { byId[it] }",
        "",
        "    fun nameOf(id: Int?): String? = find(id)?.name",
        "",
        "    /** 按固件英文名反查灯效。业务代码不写死 id —— 固件插入新效果后 id 会整体前移。 */",
        "    fun byName(name: String): EffectInfo? = all.firstOrNull { it.name == name.trim() }",
        "",
        "    /** 灯效库、筛选与快捷卡片只展示可见项；hidden 仅用于按名反查 id。 */",
        "    val visible: List<EffectInfo> = all.filter { !it.hidden }",
        "",
        "    val popular: List<EffectInfo> = visible.filter { it.isPopular }",
        "",
        "    fun byCategory(category: EffectCategory): List<EffectInfo> = visible.filter { it.category == category }",
        "",
        "    fun byMood(mood: EffectMood): List<EffectInfo> = visible.filter { it.mood == mood }",
        "}",
        "",
    ]

    os.makedirs(os.path.dirname(TARGET), exist_ok=True)
    with open(TARGET, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(lines))

    counts = {}
    for entry in effects:
        key = categorize(entry)
        counts[key] = counts.get(key, 0) + 1
    print(f"已生成 {TARGET}")
    moods = {}
    for entry in effects:
        key = mood_of(entry)
        moods[key] = moods.get(key, 0) + 1
    missing_zh = [e["name"] for e in effects if e["fx"] not in NAME_ZH]
    missing_defaults = [e["name"] for e in effects if e["name"] not in DEFAULTS]
    print(f"共 {len(effects)} 个灯效: {counts}, 常用 {len(POPULAR_NAMES)}, 预览 {len(effects)}")
    print(f"律动模式: {moods}")
    if missing_zh:
        print(f"未收录中文名: {missing_zh}", file=sys.stderr)
    if missing_defaults:
        print(f"缺少默认观感: {missing_defaults}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
