package ca.cgagnier.wlednativeandroid.ui.settings

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Test

class TransferPercentTest {

    @Test
    fun `half transferred is fifty percent`() {
        assertEquals(50, transferPercent(630_520L, 1_261_040L))
    }

    @Test
    fun `unknown total is zero percent`() {
        assertEquals(0, transferPercent(1_000L, 0L))
    }

    @Test
    fun `over total clamps to one hundred percent`() {
        assertEquals(100, transferPercent(2_000L, 1_000L))
    }
}
