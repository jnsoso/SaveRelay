package app.saverelay.data

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Test

class TarTest {
    private val sample = listOf(
        Tar.Entry("user/80000002/save0.dat", "hello world".toByteArray()),
        Tar.Entry("user/common/cfg", "abc".toByteArray()),
        Tar.Entry("meta/meta.xml", "<x/>".toByteArray()),
    )

    @Test
    fun roundTrip() {
        val back = Tar.read(Tar.write(sample))
        assertEquals(sample.map { it.path }, back.map { it.path })
        sample.zip(back).forEach { (a, b) -> assertArrayEquals(a.data, b.data) }
    }

    @Test
    fun longPathsUsePrefix() {
        val path = "user/80000001/" + "d".repeat(80) + "/" + "f".repeat(60) + ".bin"
        val back = Tar.read(Tar.write(listOf(Tar.Entry(path, ByteArray(3)))))
        assertEquals(path, back.single().path)
    }

    /** Must match the hub (Python) and the Wii U app (C) exactly, or "In sync" breaks. */
    @Test
    fun fingerprintMatchesHub() {
        assertEquals("e0699bf1040be74a361a820ce5d7b49d28f73580", SaveHash.of(sample, "wiiu"))
    }

    @Test
    fun fingerprintIgnoresAccountFolderAndMeta() {
        val other = listOf(
            Tar.Entry("user/80000001/save0.dat", "hello world".toByteArray()),
            Tar.Entry("user/common/cfg", "abc".toByteArray()),
        )
        assertEquals(SaveHash.of(sample, "wiiu"), SaveHash.of(other, "wiiu"))
        assertNotEquals(SaveHash.of(sample, "wiiu"), SaveHash.of(sample, "gc"))
    }
}
