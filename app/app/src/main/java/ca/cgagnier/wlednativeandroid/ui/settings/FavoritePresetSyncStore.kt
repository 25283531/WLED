package ca.cgagnier.wlednativeandroid.ui.settings

import android.content.Context

/**
 * 记录每台设备上一次同步到预设区的收藏数量。
 *
 * 同步会用 1–9 号预设存放收藏，收藏减少时需要把上一次多出来的编号删掉；
 * 只根据这里记录的数量删除自己写过的编号，避免误删用户在网页里手动创建的预设。
 */
class FavoritePresetSyncStore(context: Context) {
    private val preferences =
        context.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun lastCount(address: String): Int = preferences.getInt(address, 0)

    fun setLastCount(address: String, count: Int) {
        preferences.edit().putInt(address, count).apply()
    }

    private companion object {
        const val PREFS_NAME = "favorite_preset_sync"
    }
}
