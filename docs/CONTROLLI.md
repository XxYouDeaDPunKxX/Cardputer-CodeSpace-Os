# Using CS OS

Before your first connection, complete [Setup](SETUP.md) and check the
[V2 wiring](CABLAGGIO-V2.md).

## Open your first session

1. On Home, open **Manage**, then **Network and access** and **Wi-Fi networks**.
   Select your network from the scan results and enter its password. Use **R** to scan again.
2. Check the Wi-Fi, Codespace and desktop states on Home. These are separate states.
3. If the Codespace is stopped, choose **Start Codespace**. Use **Check status**
   or **Check desktop** to check readiness. A running Codespace may still be preparing its desktop.
4. Choose **Connect** when the desktop is ready. Connecting is an explicit action.
5. Follow the touch-calibration prompt if there is no valid saved calibration.

Before Linux opens, the external TFT shows Home and local setup. While Linux is
open, the TFT shows the remote desktop and the Cardputer's small screen shows
local status and controls. Local settings stay on the small screen during a session.

## Calibrate the stylus

Calibrate before using touch in Linux. Use light, separate stylus touches on the
targets; release between touches.

1. Complete the nine calibration targets.
2. Complete the eight verification targets.
3. Read the result. Press **Enter** to save, **R** to repeat, or **Opt** to discard.
4. After a successful save, you return to Home. Choose **Connect** again.

If you continue without calibration, Linux opens with keyboard control and touch
disabled. The initial prompt appears once per device boot while a valid map is
missing. Discarding an attempt returns to that prompt. You can also open
**Screens and controls → Calibrate touch** before Linux; that menu command starts
the targets directly. Calibration is unavailable while Linux owns the TFT.

## Type or control the pointer

Tap **Opt** to switch between **Type** and **Control**. The small screen shows the
current mode. Hold **Opt** for one second to open local settings.

Changing modes releases held input and drag. Zoom and viewport position remain.
Keys used in a local menu operate the Cardputer rather than typing into Linux.

### Type

Type sends the physical keyboard to Linux.

| Key or action | Result |
| --- | --- |
| Tap Fn | Toggle the Fn layer. |
| Tap Aa on its own | Toggle Shift lock and the blue printed symbols. |
| Hold Aa | Hold Shift for the current input. |
| Tap Ctrl or Alt | Prepare the modifier for the next key or pointer action; tap again to cancel. |
| Hold Ctrl or Alt | Keep the modifier pressed. |
| Fn + 1..9, 0, minus, equals | Send F1..F12. |
| Fn + direction keys | Send arrow keys. |
| Fn + brackets | Send Page Up / Page Down. |
| Fn + H, E, I | Send Home, End, Insert. |
| Fn + P, M, Del, Esc | Send Print Screen, Menu, Delete, Escape. |
| Fn + Tab | Prepare Super; tap again to cancel, or hold to keep Super pressed. |

With Fn off, the Esc key types a grave accent. After Fn + Tab, Fn remains on;
turn it off to type normally. A prepared Super modifier remains available.
The focused Linux application decides what a shortcut does.

### Control

| Key | Result |
| --- | --- |
| Direction keys | Move the pointer. |
| Aa | Toggle precision. |
| Enter, then release | Left-click. |
| Hold Enter at least 0.6s, then release | Right-click. |
| Space | Start or release a left-button drag. |
| Esc | Release a drag. |
| Quote | Middle button. |
| Backslash | Held right button. |
| Brackets | Mouse wheel. |
| E / A / S / D | Move the viewport without moving the pointer. |
| Minus / equals | Adjust zoom. |
| Tab | Switch whole-desktop/native view. |
| F | Enter window movement; directions move the window, Enter accepts, Esc cancels. |

**F is a Control-mode key**, not another menu function. While dragging, directions
move the drag and E/A/S/D does not pan. Stylus input and Enter clicks are suspended.
The view stays where you pan it until the pointer returns to it and edge tracking can resume.

## Touch

A tap left-clicks at the touched point. Hold the stylus still for at least 0.6s
for a right-click at the initial point. Touch is absolute, not a trackpad.
Use a stylus near display edges.

For dragging, switch to Control and use Space. Prepared Ctrl, Alt and Super
modifiers also apply to pointer actions. Remote touch is suspended in local
menus, during drag/window movement and while the TFT light is off.

## Open local settings

From Home, open **Manage**. During Linux, hold **Opt** for one second to open the
quick controls. Use Up/Down to choose, Enter to open, Esc to return and Opt to close.

The in-session quick controls provide **Microphone**, **Playback**, **Audio levels**,
**Tools** and **Disconnect**. Under Tools:

| Section | Contents |
| --- | --- |
| Network and access | Wi-Fi, GitHub access, bridge service credentials, desktop PIN and connection checks. |
| Screens and controls | Brightness, TFT light, image quality, FPS limit, cursor, monitor, refresh, calibration and device information. |
| Audio | Playback, microphone, volume, microphone gain and output gain. |
| Codespace | Status, start/stop, disconnect and Super-key actions. |
| Help and status | On-device guide, diagnostics, events and device/session measures. |

Editors show the values you type, including passwords and access codes. Enter
accepts and Opt cancels an edit. Read the save result before leaving.

Known Wi-Fi profiles can reconnect automatically; a new profile is stored only
after a successful connection test. The list also supports a manual network name
and forgetting a saved network. A network change selected during Linux is queued
until you leave the current session.

## Image, lights and audio

Use **Video quality** and **FPS limit** under Screens and controls to adjust the
picture. Maximum FPS removes the chosen device limit; it does not promise a
particular frame rate. **Refresh image** requests a new image.

Brightness is adjustable from 10% to 100%. **TFT light on/off** darkens the TFT
without disconnecting. Restore it from the same control or by changing TFT brightness.

Playback and microphone are separate controls. Start with **Volume** for listening;
**Output gain** adds amplification. **Microphone gain** adjusts captured audio.
The audio-level controls are available directly from the quick menu.

The 3.5 mm jack provides headphone output. Inserting headphones mutes the speaker;
recording still uses the onboard microphone. The headset's own microphone is not
an input through this jack.

Volume, microphone gain, output gain, brightness, video quality and FPS preferences
are saved. Check any save-error message. Microphone activation is explicit for
each session. BLE test controls, when included in a diagnostic build, do not
provide a working paired keyboard/mouse adapter.

## Disconnect or stop the Codespace

**Disconnect** returns to the local screen and leaves the Linux computer running.
To stop the remote computer, use **Codespace → Stop Codespace** and confirm.
Switching off the Cardputer does not immediately stop the Codespace.

A normal stop/start retains stored files, preferences and installed applications,
but it does not keep processes and open windows running. A container rebuild
restores the project's managed Linux baseline and persistent desktop data;
applications added outside that baseline need separate update/rebuild checks.
Read the [update notes](VERSIONI.md) before rebuilding or changing versions.

## Help and recovery

Open **Tools → Help and status → Guide** during Linux. The guide moves to the
small screen so Linux remains visible. Up/Down changes topic; Enter/Right advances
within a topic; Left goes back. Esc returns and Opt closes local settings.

If a connection is lost, return to Home, check readiness and connect again.
For an uncertain Start/Stop result, use Check status rather than repeating the
lifecycle request. The [troubleshooting guide](TROUBLESHOOTING.md) separates
network, GitHub, bridge and desktop problems.
