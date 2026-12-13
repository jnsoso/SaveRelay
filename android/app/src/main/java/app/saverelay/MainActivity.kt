package app.saverelay

import android.Manifest
import android.app.ActivityOptions
import android.app.Presentation
import android.content.Intent
import android.content.pm.PackageManager
import androidx.activity.result.contract.ActivityResultContracts
import app.saverelay.data.NewSaveChecker
import android.content.Context
import android.hardware.display.DisplayManager
import android.os.Bundle
import android.view.Display
import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.compose.LocalOnBackPressedDispatcherOwner
import androidx.activity.compose.setContent
import androidx.compose.runtime.CompositionLocalProvider
import androidx.activity.viewModels
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.platform.UriHandler
import androidx.lifecycle.setViewTreeLifecycleOwner
import androidx.lifecycle.setViewTreeViewModelStoreOwner
import androidx.savedstate.setViewTreeSavedStateRegistryOwner
import app.saverelay.ui.App
import app.saverelay.ui.AppViewModel
import app.saverelay.ui.BottomScreen
import app.saverelay.ui.SaveRelayTheme

class MainActivity : ComponentActivity() {
    private val vm: AppViewModel by viewModels()
    private var bottom: Presentation? = null

    private val displayListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(displayId: Int) = updateSecondScreen()
        override fun onDisplayRemoved(displayId: Int) = updateSecondScreen()
        override fun onDisplayChanged(displayId: Int) {}
    }

    private val askNotify = registerForActivityResult(ActivityResultContracts.RequestPermission()) { }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        vm.onDualSettingChanged = { updateSecondScreen() }
        // Apps, web pages and settings open on the top screen, wherever the button was.
        vm.launcher = { i ->
            runCatching {
                @Suppress("DEPRECATION")
                val top = windowManager.defaultDisplay.displayId
                startActivity(i, ActivityOptions.makeBasic().setLaunchDisplayId(top).toBundle())
            }.isSuccess
        }
        setContent { SaveRelayTheme { App(vm) } }
        getSystemService(DisplayManager::class.java).registerDisplayListener(displayListener, null)
        openFromNotification(intent)
        // "New save" notifications: check the hub in the background.
        NewSaveChecker.schedule(this)
        if (android.os.Build.VERSION.SDK_INT >= 33 && vm.settings.notifyNewSaves && !vm.settings.askedNotifyPermission &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            vm.settings.askedNotifyPermission = true
            askNotify.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        openFromNotification(intent)
    }

    /** Tapped "Wind Waker HD is ready": show that game. */
    private fun openFromNotification(i: Intent?) {
        i?.getStringExtra(NewSaveChecker.EXTRA_SELECT)?.let { vm.selectedKey = it }
    }

    override fun onResume() {
        super.onResume()
        updateSecondScreen()
        // Coming back from playing a game: pick up the new saves.
        vm.refresh()
    }

    // The bottom screen is a separate window, so Android won't hide it for us when the app
    // goes away (home button, recents, swiping the app closed). Close it whenever the app
    // isn't on screen; onResume puts it back.
    override fun onPause() {
        super.onPause()
        if (isFinishing) closeSecondScreen()
    }

    override fun onStop() {
        closeSecondScreen()
        super.onStop()
    }

    override fun onDestroy() {
        getSystemService(DisplayManager::class.java).unregisterDisplayListener(displayListener)
        vm.launcher = null
        closeSecondScreen()
        super.onDestroy()
    }

    private fun closeSecondScreen() {
        try { bottom?.dismiss() } catch (_: Exception) {}
        bottom = null
    }

    /** Ayn Thor and friends: put the touch controls on the second (bottom) screen. */
    private fun updateSecondScreen() {
        // Not on screen (e.g. a display event while in the background): keep it closed.
        if (!lifecycle.currentState.isAtLeast(androidx.lifecycle.Lifecycle.State.STARTED)) {
            closeSecondScreen()
            return
        }
        val dm = getSystemService(DisplayManager::class.java)
        @Suppress("DEPRECATION")
        val mine = windowManager.defaultDisplay.displayId
        val second = dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).firstOrNull { it.displayId != mine }
            ?: dm.displays.firstOrNull { it.displayId != mine && it.displayId != Display.DEFAULT_DISPLAY && it.isValid }
        if (second == null || !vm.settings.dualScreen) {
            bottom?.dismiss()
            bottom = null
            vm.dualScreen = false
            return
        }
        if (bottom?.display?.displayId == second.displayId && bottom?.isShowing == true) return
        bottom?.dismiss()
        bottom = try {
            BottomPresentation(this, second, vm).also { it.show() }
        } catch (e: Exception) {
            null   // some devices refuse; fall back to one screen
        }
        vm.dualScreen = bottom != null
    }

    /** Controller buttons work everywhere: D-pad picks, A acts, B backs out, X uploads, Y downloads. */
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.action == KeyEvent.ACTION_DOWN && (vm.dualScreen || vm.sendTo != null || vm.confirm != null || vm.message != null)) {
            val key = when (event.keyCode) {
                KeyEvent.KEYCODE_DPAD_UP -> "up"
                KeyEvent.KEYCODE_DPAD_DOWN -> "down"
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> "a"
                KeyEvent.KEYCODE_BUTTON_B -> "b"
                KeyEvent.KEYCODE_BUTTON_X -> "x"
                KeyEvent.KEYCODE_BUTTON_Y -> "y"
                KeyEvent.KEYCODE_BUTTON_START -> "start"
                else -> null
            }
            if (key != null && vm.onKey(key)) return true
        }
        return super.dispatchKeyEvent(event)
    }
}

private class BottomPresentation(
    private val activity: ComponentActivity,
    display: Display,
    private val vm: AppViewModel,
) : Presentation(activity as Context, display) {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val view = ComposeView(context).apply {
            setViewTreeLifecycleOwner(activity)
            setViewTreeViewModelStoreOwner(activity)
            setViewTreeSavedStateRegistryOwner(activity)
            // The bottom screen isn't the activity's own window, so hand it the activity's
            // back button and file-picker plumbing explicitly.
            setContent {
                CompositionLocalProvider(
                    LocalActivityResultRegistryOwner provides activity,
                    LocalOnBackPressedDispatcherOwner provides activity,
                    // Links tapped down here open on the top screen.
                    LocalUriHandler provides object : UriHandler {
                        override fun openUri(uri: String) = vm.openUrl(uri)
                    },
                ) { SaveRelayTheme { BottomScreen(vm) } }
            }
        }
        setContentView(view)
    }

    // Buttons pressed while the bottom screen has focus go through the same handler.
    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
        activity.dispatchKeyEvent(event) || super.dispatchKeyEvent(event)
}
