package app.saverelay.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class ThemesTest {
    // made by the hub's theme maker (hub/saverelay_hub.py theme_code) from the built-in "Deep Ocean"
    private val code = "SR1-AxAaBhkqCiM4EjRQ6Pb_jLPMT3KHLsT_Xv_EBURlZXAgT2NlYW4AU2F2ZVJlbGF5AAM"
    // the same from before animated backgrounds: still reads, with none
    private val oldCode = "SR1-AxAaBhkqCiM4EjRQ6Pb_jLPMT3KHLsT_Xv_EBURlZXAgT2NlYW4AU2F2ZVJlbGF5"

    @Test
    fun code() {
        val t = Themes.parseCode("my theme: $code !")!!
        val ocean = Themes.BUILTIN.first { it.name == "Deep Ocean" }
        assertEquals(ocean.copy(source = "code"), t)
        assertEquals("bubbles", t.effect)
        assertEquals(ocean.copy(source = "code", effect = "none"), Themes.parseCode(oldCode))
        assertNull(Themes.parseCode("SR1-nope"))
        assertNull(Themes.parseCode("hello"))
    }

    @Test
    fun line() {
        val t = Themes.BUILTIN.first { it.name == "Northern Lights" }.copy(source = "mine")
        assertEquals(t, Themes.parseLine(t.line()))
        assertNull(Themes.parseLine("T\tmine\tbroken"))
    }
}
