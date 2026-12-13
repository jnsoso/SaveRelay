package app.saverelay.data

import org.junit.Assert.assertEquals
import org.junit.Test

class WhatsNewTest {
    @Test
    fun markdown() {
        val md = "# Changelog\n\nIntro.\n\n## Unreleased\n\n### New\n- **Soon.** Later.\n\n" +
            "## 1.2.0 - Big one\n\n### New\n- **Thing.** It does\n  `stuff`.\n### Fixed\n- **Bug.** Gone.\n\n## 1.1.0\n- Plain line\n"
        val v = WhatsNew.parseMarkdown(md)
        assertEquals(listOf("1.2.0", "1.1.0"), v.map { it.version })
        assertEquals("Big one", v[0].title)
        assertEquals(WhatsNew.Change("Thing", "It does stuff."), v[0].groups[0].changes[0])
        assertEquals(listOf("New", "Fixed"), v[0].groups.map { it.name })
        assertEquals(WhatsNew.Change("Plain line", ""), v[1].groups[0].changes[0])
    }

    @Test
    fun hubText() {
        val v = WhatsNew.parseHubText("V\t1.2.0\tBig one\nG\tNew\nI\tThing\tIt does stuff.\nG\tFixed\nI\tBug\tGone.\n")
        assertEquals(1, v.size)
        assertEquals(2, v[0].count)
        assertEquals("Fixed", v[0].groups[1].name)
    }
}
