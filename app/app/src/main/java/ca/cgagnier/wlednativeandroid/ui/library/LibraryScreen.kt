package ca.cgagnier.wlednativeandroid.ui.library

import android.widget.Toast
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ca.cgagnier.wlednativeandroid.R
import ca.cgagnier.wlednativeandroid.ui.effects.CuratedEffects
import ca.cgagnier.wlednativeandroid.ui.effects.EffectFilter
import ca.cgagnier.wlednativeandroid.ui.effects.EffectInfo
import ca.cgagnier.wlednativeandroid.ui.effects.EffectTuningPolicy
import ca.cgagnier.wlednativeandroid.ui.isle.EffectArtwork
import ca.cgagnier.wlednativeandroid.ui.isle.Glyph
import ca.cgagnier.wlednativeandroid.ui.isle.GlyphIcon
import ca.cgagnier.wlednativeandroid.ui.isle.IsleBackdrop
import ca.cgagnier.wlednativeandroid.ui.isle.IsleCapsule
import ca.cgagnier.wlednativeandroid.ui.isle.IsleColors
import ca.cgagnier.wlednativeandroid.ui.isle.StarButton
import org.koin.androidx.compose.koinViewModel

/** 搜索按钮与搜索框的玻璃底色。 */
private const val SEARCH_SURFACE_ARGB: Long = 0x14FFFFFF
private val SEARCH_SURFACE_COLOR = Color(SEARCH_SURFACE_ARGB)

/** 灯效卡片宽高比。 */
private const val LIBRARY_CARD_ASPECT_RATIO = 1.32f

/** 灯效卡片底色：预览图加载前不闪灰。 */
private const val LIBRARY_CARD_BACKGROUND_ARGB: Long = 0xFF101218
private val LIBRARY_CARD_BACKGROUND = Color(LIBRARY_CARD_BACKGROUND_ARGB)

/** 卡片底部渐隐的中间与底端颜色，保证标题文字可读。 */
private const val LIBRARY_CARD_SCRIM_MID_ARGB: Long = 0x26000000
private const val LIBRARY_CARD_SCRIM_BOTTOM_ARGB: Long = 0xE6040508
private val LIBRARY_CARD_SCRIM_MID = Color(LIBRARY_CARD_SCRIM_MID_ARGB)
private val LIBRARY_CARD_SCRIM_BOTTOM = Color(LIBRARY_CARD_SCRIM_BOTTOM_ARGB)

/** 卡片副标题色。 */
private const val LIBRARY_CARD_SUBTITLE_ARGB: Long = 0xFFB4BCC9
private val LIBRARY_CARD_SUBTITLE_COLOR = Color(LIBRARY_CARD_SUBTITLE_ARGB)

/**
 * 灯效库：一行筛选胶囊 + 搜索 + 星标收藏。
 *
 * 筛选是扁平的一维选择（全部 / 收藏 / 幻彩 / 音乐律动），
 * 点亮星标后该灯效会同步到首页的 2×2 快捷卡片。
 */
@Composable
@Suppress("LongMethod") // 声明式布局：标题、搜索、筛选与网格同属一屏，拆分反而割裂阅读顺序
fun LibraryScreen(
    modifier: Modifier = Modifier,
    onOpenTextEditor: () -> Unit = {},
    viewModel: LibraryViewModel = koinViewModel(),
) {
    val context = LocalContext.current
    val devices by viewModel.devices.collectAsStateWithLifecycle()
    val selectedMac by viewModel.selectedMacAddress.collectAsStateWithLifecycle()
    val filter by viewModel.filter.collectAsStateWithLifecycle()
    val query by viewModel.query.collectAsStateWithLifecycle()
    val effects by viewModel.visibleEffects.collectAsStateWithLifecycle()
    val favoriteIds by viewModel.favoriteIds.collectAsStateWithLifecycle()

    val device = devices.firstOrNull { it.device.macAddress == selectedMac }
    val currentEffect = device?.stateInfo?.state?.segment?.firstOrNull()?.effect
    var searchOpen by remember { mutableStateOf(false) }

    IsleBackdrop(modifier = modifier) {
        LazyVerticalGrid(
            columns = GridCells.Fixed(2),
            modifier = Modifier
                .fillMaxSize()
                .statusBarsPadding(),
            contentPadding = PaddingValues(start = 18.dp, end = 18.dp, top = 6.dp, bottom = 28.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            item(span = { GridItemSpan(maxLineSpan) }) {
                Column {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = stringResource(R.string.isle_library_title),
                            style = TextStyle(fontSize = 28.sp, fontWeight = FontWeight.Light, letterSpacing = 1.sp),
                            color = IsleColors.TextPrimary,
                            modifier = Modifier.weight(1f),
                        )
                        Box(
                            modifier = Modifier
                                .size(40.dp)
                                .background(SEARCH_SURFACE_COLOR, CircleShape)
                                .border(1.dp, IsleColors.Stroke, CircleShape)
                                .clickable { searchOpen = !searchOpen },
                            contentAlignment = Alignment.Center,
                        ) {
                            GlyphIcon(
                                glyph = if (searchOpen) Glyph.Check else Glyph.Search,
                                size = 19.dp,
                                tint = IsleColors.TextSecondary,
                            )
                        }
                    }

                    AnimatedVisibility(visible = searchOpen) {
                        Box(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(top = 12.dp)
                                .background(SEARCH_SURFACE_COLOR, RoundedCornerShape(14.dp))
                                .border(1.dp, IsleColors.Stroke, RoundedCornerShape(14.dp))
                                .padding(horizontal = 14.dp, vertical = 10.dp),
                        ) {
                            if (query.isEmpty()) {
                                Text(
                                    text = stringResource(R.string.isle_search),
                                    color = IsleColors.TextMuted,
                                    fontSize = 13.sp,
                                )
                            }
                            BasicTextField(
                                value = query,
                                onValueChange = viewModel::updateQuery,
                                singleLine = true,
                                textStyle = TextStyle(color = IsleColors.TextPrimary, fontSize = 13.sp),
                                cursorBrush = SolidColor(IsleColors.Cyan),
                                modifier = Modifier.fillMaxWidth(),
                            )
                        }
                    }

                    Row(
                        horizontalArrangement = Arrangement.spacedBy(7.dp),
                        modifier = Modifier
                            .padding(top = 16.dp, bottom = 4.dp)
                            .horizontalScroll(rememberScrollState()),
                    ) {
                        EffectFilter.entries.forEach { item ->
                            IsleCapsule(
                                selected = item == filter,
                                onClick = { viewModel.selectFilter(item) },
                                contentPadding = 11.dp,
                            ) {
                                Text(
                                    text = stringResource(item.labelRes()),
                                    color = if (item == filter) IsleColors.TextPrimary else IsleColors.TextMuted,
                                    fontSize = 12.sp,
                                    maxLines = 1,
                                    softWrap = false,
                                )
                            }
                        }
                    }
                }
            }

            if (effects.isEmpty()) {
                item(span = { GridItemSpan(maxLineSpan) }) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(top = 60.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(
                            text = stringResource(
                                if (filter == EffectFilter.FAVORITE) {
                                    R.string.isle_favorite_empty
                                } else {
                                    R.string.isle_search_empty
                                },
                            ),
                            color = IsleColors.TextMuted,
                            fontSize = 13.sp,
                        )
                    }
                }
            }

            items(effects, key = { it.id }) { effect ->
                LibraryCard(
                    effect = effect,
                    isFavorite = effect.id in favoriteIds,
                    isActive = effect.id == currentEffect,
                    onClick = {
                        val target = device
                        if (target == null) {
                            Toast.makeText(context, R.string.effects_no_device, Toast.LENGTH_SHORT).show()
                        } else {
                            viewModel.applyEffect(target, effect.id) { ok ->
                                if (!ok) {
                                    Toast.makeText(context, R.string.effects_apply_failed, Toast.LENGTH_SHORT).show()
                                } else if (EffectTuningPolicy.isScrollingText(effect.id)) {
                                    // 字画灯效选中后直接进入创作页的自定义图文输入
                                    onOpenTextEditor()
                                }
                            }
                        }
                    },
                    onToggleFavorite = {
                        val target = device
                        if (target == null) {
                            Toast.makeText(context, R.string.effects_no_device, Toast.LENGTH_SHORT).show()
                        } else {
                            viewModel.toggleFavorite(target, effect)
                        }
                    },
                )
            }
        }
    }
}

@Composable
@Suppress("LongMethod") // 声明式布局：卡片各层（底衬、预览、渐隐、文字、星标、描边）叠放顺序即阅读顺序
private fun LibraryCard(
    effect: EffectInfo,
    isFavorite: Boolean,
    isActive: Boolean,
    onClick: () -> Unit,
    onToggleFavorite: () -> Unit,
) {
    // 精选灯效有自己的产品名与推荐观感，卡片上用产品名而不是固件技术名 ——
    // 「流光溢彩」比「Aurora / 极光」好认得多，而点下去拿到的也正是那套推荐观感。
    val curated = CuratedEffects.find(effect.id)
    val shape = RoundedCornerShape(18.dp)
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .aspectRatio(LIBRARY_CARD_ASPECT_RATIO)
            .background(LIBRARY_CARD_BACKGROUND, shape)
            .clickable(onClick = onClick),
    ) {
        // 精选灯效的渐变底衬：GIF 解码完成前不会闪出灰底，
        // 同时让每张精选卡片有独立的色彩标识。
        if (curated != null) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(
                        Brush.linearGradient(
                            // 精选色板写的是 6 位 RGB，直接 Color(int) 会被当成 alpha=0 透明色，
                            // 这里补上不透明通道，底衬才真正带上该灯效的色调。
                            curated.gradient.map { Color(it or 0xFF000000.toInt()).copy(alpha = 0.38f) },
                        ),
                    ),
            )
        }
        EffectArtwork(effect = effect, modifier = Modifier.fillMaxSize())
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(
                    Brush.verticalGradient(
                        listOf(Color.Transparent, LIBRARY_CARD_SCRIM_MID, LIBRARY_CARD_SCRIM_BOTTOM),
                    ),
                ),
        )
        Column(
            modifier = Modifier
                .align(Alignment.BottomStart)
                .padding(start = 12.dp, end = 12.dp, bottom = 9.dp),
        ) {
            Text(
                text = curated?.title ?: effect.nameZh,
                color = Color.White,
                fontSize = 14.5.sp,
                fontWeight = FontWeight.Medium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            val subtitle = curated?.tagline ?: effect.name.takeIf { effect.hasChineseName }
            if (subtitle != null) {
                Text(
                    text = subtitle,
                    color = LIBRARY_CARD_SUBTITLE_COLOR,
                    fontSize = 10.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
        }
        StarButton(
            selected = isFavorite,
            onClick = onToggleFavorite,
            size = 24.dp,
            modifier = Modifier
                .align(Alignment.TopEnd)
                .padding(7.dp),
        )
        // 选中描边统一用主题蓝紫渐变，并画在所有内容之上。
        // 以前精选卡片拿自己的暖色渐变当描边，又被卡片底衬盖住，
        // 像「暖阳呼吸」这种暖色精选几乎看不出被选中。
        Box(
            modifier = Modifier
                .matchParentSize()
                .border(
                    width = if (isActive) 2.dp else 1.dp,
                    brush = if (isActive) {
                        Brush.linearGradient(IsleColors.Accent)
                    } else {
                        Brush.linearGradient(listOf(IsleColors.Stroke, IsleColors.Stroke))
                    },
                    shape = shape,
                ),
        )
    }
}

private fun EffectFilter.labelRes(): Int = when (this) {
    EffectFilter.ALL -> R.string.isle_filter_all
    EffectFilter.FAVORITE -> R.string.isle_filter_favorite
    EffectFilter.AURORA -> R.string.isle_filter_aurora
    EffectFilter.MUSIC -> R.string.isle_mood_music
}
