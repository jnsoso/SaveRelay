package app.saverelay.data

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NewSaveCheckerTest {
    private fun save(hash: String, base: String, forMe: Boolean = false) =
        HubSave("wiiu", "0005000010143500", "Wind Waker HD", 2, 0, 0, "Wii U", hash, forMe, base)

    @Test fun sentToYouIsNew() = assertTrue(NewSaveChecker.isNewForMe(save("aaa", "", forMe = true)))
    @Test fun newerThanWhatYouSyncedIsNew() = assertTrue(NewSaveChecker.isNewForMe(save("bbb", "aaa")))
    @Test fun alreadySyncedIsNotNew() = assertFalse(NewSaveChecker.isNewForMe(save("aaa", "aaa")))
    @Test fun neverSyncedGameIsNotNew() = assertFalse(NewSaveChecker.isNewForMe(save("aaa", "")))
}
