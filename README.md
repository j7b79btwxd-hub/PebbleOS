<p align="center">
  <img src="docs/_static/images/logo.svg" alt="PebbleOS" width="320">
</p>

# PebbleOS, with more features

An unofficial fork of [PebbleOS](https://github.com/coredevices/PebbleOS), made for the Pebble Round 2.

> [!WARNING]
> This is an experiment, and it comes with **no warranty of any kind**. It can crash, lose your data, drain the battery or leave your watch in recovery mode. If you install it, you do so at your own risk.

- [Why this fork](#why-this-fork)
- [Supported watches](#supported-watches)
- [New features](#new-features)
- [Language packs](#language-packs)
- [Word packs](#word-packs)
- [Battery life](#battery-life)
- [Try it](#try-it)
- [Test and contribute](#test-and-contribute)
- [No warranty](#no-warranty)

## Why this fork

We wanted a few things on our Pebble that PebbleOS does not have: light when you raise your wrist, a passcode, recent apps, a control center, a keyboard. So we added them, and kept going.

**Let's be frank: this was pretty much vibe coded.** An AI wrote nearly all of the new code, from ideas and feedback given while wearing the watch. It has unit tests and runs in the simulator, but nobody has reviewed it line by line. Expect rough edges.

The goal is to add **important features**, not to get the longest battery life. We aim for about one week in normal use for Pebble Round 2 (and probably 2-3 weeks on Pebble Time 2 - TBD)

This fork is not made, reviewed or supported by Core Devices. Please don't report its bugs to them.

## Supported watches

It is only tested on one real watch: a **Pebble Round 2 PV2**.

| Watch | Board | Status |
| --- | --- | --- |
| **Pebble Round 2 PV2** | `getafix@dvt2` | Tested on a real watch |
| Pebble Round 2, earlier revision | `getafix@dvt` | Should work, never tried |
| Pebble Time 2 | `obelix` | Should work. It builds and runs in the emulator, but was never tried on a real watch. Has no Finer Brightness |
| Pebble 2 Duo | `asterix` | Does not build at the moment, and needs a fix first. The screen is too small for the keyboard and the control center, and there is no touch |
| Older Pebbles | | Not supported |

<p>
  <img src="docs/_static/images/fork/time2-control-center.png" width="150" alt="Control center on a Pebble Time 2">
  <img src="docs/_static/images/fork/time2-launcher.png" width="150" alt="Launcher on a Pebble Time 2">
  <img src="docs/_static/images/fork/time2-recents.png" width="150" alt="Recent apps on a Pebble Time 2">
</p>

*Pebble Time 2, in the emulator*

## New features

The screenshots come from the emulator and the simulator. $\color{red}{\textsf{Red text}}$ marks what can affect your watch the most: its battery, its storage, your privacy, or what it does without asking.

### Control center

Lock, power, modes, screen and noise settings, and the battery, all on one screen. The battery is green while the watch is plugged in. Press Back in the launcher, or slide right from the left edge of the watchface.

<p>
  <img src="docs/_static/images/fork/control-center.png" width="170" alt="Control center with Lock, Power, four modes, Screen, Noise and the battery">
  <img src="docs/_static/images/fork/screen-settings.png" width="170" alt="Screen settings of the Normal mode">
  <img src="docs/_static/images/fork/noise-settings.png" width="170" alt="Noise settings of the Normal mode">
</p>

### Modes

Normal, Quiet, Theater and Sleep. Each one remembers its own brightness, light, touch, vibration, dark mode and watchface. A mode can start by hand, on a schedule or with your calendar.

Sleep mode also turns on when the watch detects that you are asleep, and off when you wake up.

<p>
  <img src="docs/_static/images/fork/control-center-sleep.png" width="170" alt="Control center in Sleep mode">
  <img src="docs/_static/images/fork/modes.png" width="170" alt="Settings of the Sleep mode">
  <img src="docs/_static/images/fork/mode-watchface.png" width="170" alt="Choice of a watchface for all modes or only Theater">
</p>

$\color{red}{\textsf{Sleep mode can silence your watch by itself.}}$ In Sleep mode, calls and notifications don't vibrate or light the screen by default. Alarms still do. To turn it off: Settings > Modes > Sleep > When Asleep.

### Raise to wake

Raise your wrist to light the screen, and lower it to turn the light off. A shake works too. Motion Test, in Settings > Display, shows why a movement was seen or not.

<p>
  <img src="docs/_static/images/fork/motion-test.png" width="170" alt="Motion Test showing that a wrist raise was detected">
</p>

$\color{red}{\textsf{More light, so more battery used.}}$ The screen lights up more often, and stays lit while your wrist is up, for 45 seconds at most. To change it: control center > Screen > Light stays on > Wrist up, from 15 seconds to 2 minutes. The watch also checks its position each time you move.

### Backlight

A real brightness slider, a different level and light time for each mode, and auto brightness curves, including one that you make yourself from the light around you. The light fades in and out. Covering the screen with your hand turns it off and goes back to the watchface, except in Music. To stay in the app: Settings > Display > Hand Cover.

<p>
  <img src="docs/_static/images/fork/brightness-slider.png" width="170" alt="Brightness slider with Auto on">
  <img src="docs/_static/images/fork/auto-curve-add.png" width="170" alt="Adding a level to the custom brightness curve">
  <img src="docs/_static/images/fork/auto-curve-custom.png" width="170" alt="List of levels of the custom brightness curve">
</p>

$\color{red}{\textsf{Brighter and lit for longer by default.}}$ On Round 2, the default maximum is 50% instead of 25%. The light stays on for 10 seconds after a button or a touch, and 5 seconds after a notification, instead of 3 seconds for both. The hardware limit has not changed.

$\color{red}{\textsf{Finer Brightness can flicker.}}$ On Round 2, the levels between the 4 real ones are made by switching quickly between two of them. The watch can't go into deep sleep while one of them is shown.

### Recent apps

The last 5 apps, with a picture of their screen, above the list of apps. Slide a card sideways to remove it. Some built-in apps reopen where you left them. Keep up to 8, or none, in Settings > Display > Recent Apps.

<p>
  <img src="docs/_static/images/fork/recents.png" width="170" alt="Recent apps with the Weather app selected">
  <img src="docs/_static/images/fork/launcher.png" width="170" alt="Launcher with the recent apps at the top">
</p>

$\color{red}{\textsf{Saves pictures of your apps on the watch.}}$ They stay in its storage, unencrypted, after a restart. They can show private information.

### Watchface previews

Choose a watchface from a picture instead of a name.

<p>
  <img src="docs/_static/images/fork/previews-generating.png" width="170" alt="Previews being generated">
  <img src="docs/_static/images/fork/previews.png" width="170" alt="Watchface menu with a preview of TicToc">
</p>

$\color{red}{\textsf{Saves pictures of all your watchfaces.}}$ To make them, the menu starts each new watchface for about 2 seconds. Each picture takes up to 17 KB, or 69 KB in full screen. To turn it off: Settings > Display > Watchface Menu > List.

### Launcher and folders

Put apps in folders, move them, or sort them by name or by last use. Hold an app or a folder to see its options.

When storage is full, the watch removes the apps you use least, and downloads them again when you open them. To stop that for an app, hold it and turn on Keep app installed. A small pin shows which apps are kept. Apps that come with the watch always stay, so the option is gray for them.

<p>
  <img src="docs/_static/images/fork/folder.png" width="170" alt="Launcher with a folder named Travel">
  <img src="docs/_static/images/fork/folder-open.png" width="170" alt="Folder opened in a popup">
  <img src="docs/_static/images/fork/launcher-order.png" width="170" alt="Launcher in alphabetical order">
</p>

### Slides and double presses

- On the watchface, slide down for notifications, up for the launcher, and right for the control center.
- Press Back twice, in any app, to return to the last app. To keep quick presses for the app: Settings > Quick Launch > Double Back in Apps. The other buttons can have a double press too, in Settings > Quick Launch.
- Back on the watchface opens the launcher.
- Hold Back for 1.5 seconds in an app to go back to the launcher.

<p>
  <img src="docs/_static/images/fork/double-tap.png" width="170" alt="Quick Launch settings with Double Tap Back set to Last App">
</p>

### Keyboard

Reply to notifications by typing, on a Grid 9, alphabetical, QWERTY or AZERTY keyboard. Grid 9 has the nine keys of old phones, with several letters on each. The globe key changes the layout. Hold a key for its accents. Touch your message to read all of it. The keyboard also opens in apps that ask for dictation, with dictation one press away.

With a word pack, every layout completes your words and adds the accents:

- The end of the best word is shown in gray. Space, punctuation or OK accepts it.
- Touch the word to choose another one, or to keep what you typed.
- The round arrow next to the microphone shows the next word. Hold it to list them all. A small box and a vibration tell when it is back at the first word, or has nothing to show. To hide the box: Settings > Experimental > Keyboard Info Box.
- Backspace right after a word was completed gives you back what you typed.
- On Grid 9, press each key once per letter. Grid 9 needs a word pack.

On the alphabetical, QWERTY and AZERTY keyboards, a word pack also gives you:

- **Autocorrection**: missed a key? The word you probably meant takes the place of what you typed, with the corrected letters in yellow. Touch the word to get back what you typed.
- **Swipe**: slide from letter to letter without lifting your finger to write a whole word. The best guess shows while you slide, with the letters still to come in gray. Touch the word to choose another one. A space is added between words.

Turn suggestions, autocorrection and swipe on or off from the globe key.

Fingers often land lower than you think, so the keyboard takes each touch a bit higher. To change it: Settings > Experimental > Keyboard Vertical Offset.

See [Word packs](#word-packs) to add one. Without one, the other layouts type letter by letter.

<p>
  <img src="docs/_static/images/fork/reply-menu.png" width="170" alt="Reply menu with Keyboard first, then Voice and Canned messages">
  <img src="docs/_static/images/fork/keyboard-t9.png" width="170" alt="Grid 9 keyboard completing the word Tomorrow">
  <img src="docs/_static/images/fork/keyboard-words.png" width="170" alt="List of the possible words">
  <img src="docs/_static/images/fork/keyboard-typing.png" width="170" alt="QWERTY keyboard completing a word">
  <img src="docs/_static/images/fork/keyboard-variants.png" width="170" alt="Accents of the letter e">
  <img src="docs/_static/images/fork/keyboard-correct.png" width="170" alt="Autocorrection with the corrected letter of Tomorrow in yellow">
  <img src="docs/_static/images/fork/keyboard-swipe.png" width="170" alt="Line that follows the finger while it swipes the word thanks">
  <img src="docs/_static/images/fork/keyboard-message.png" width="170" alt="Popup with the whole message">
  <img src="docs/_static/images/fork/keyboard-options.png" width="170" alt="Globe key menu with Suggestions, Autocorrection and Swipe">
</p>

### Passcode

A 4-digit passcode, off until you set one. The watch locks by hand, after 5 minutes without movement, on the charger and after a restart. While it is locked, notifications hide their content.

<p>
  <img src="docs/_static/images/fork/passcode.png" width="170" alt="Setting a 4-digit passcode">
  <img src="docs/_static/images/fork/locked.png" width="170" alt="Locked notification that hides its content">
</p>

$\color{red}{\textsf{This is not strong security.}}$ It stops a curious person, not someone with tools. If you forget the passcode, only a factory reset removes it.

### Good morning screen

When you wake up: how you slept, and the weather of the day. While the watch is locked, it only shows how long you slept.

<p>
  <img src="docs/_static/images/fork/morning.png" width="170" alt="Good morning screen with the weather and a sleep chart">
  <img src="docs/_static/images/fork/morning-locked.png" width="170" alt="Good morning screen on a locked watch">
</p>

### Wrist flick

Quickly turn your wrist away and back to close a notification or silence a call.

<p>
  <img src="docs/_static/images/fork/flick-notification.png" width="170" alt="Notification closed by a wrist flick">
  <img src="docs/_static/images/fork/flick-call.png" width="170" alt="Call silenced by a wrist flick">
</p>

$\color{red}{\textsf{Can close a notification by accident.}}$ It stays in the Notifications app. The motion sensor also works harder while a notification or a call is on the screen. To turn it off: Settings > Experimental > Flick to Dismiss.

### Low power mode

Tap the battery in the control center to make the battery last longer. Your settings come back when you turn it off.

<p>
  <img src="docs/_static/images/fork/low-power-box.png" width="170" alt="Message shown when low power mode turns on">
  <img src="docs/_static/images/fork/low-power.png" width="170" alt="Control center in low power mode">
</p>

$\color{red}{\textsf{Stops counting your steps and sleep.}}$ It also turns off raise to wake, and touch outside the control center.

### Status ring

A thin line around the screen shows the state of the watch. To turn it off: Settings > Experimental > Status Ring.

<p>
  <img src="docs/_static/images/fork/ring-asleep.png" width="170" alt="Blue ring around the launcher while the watch is asleep">
  <img src="docs/_static/images/fork/ring-locked.png" width="170" alt="Dashed white and gray ring around a watchface while the watch is locked">
  <img src="docs/_static/images/fork/ring-full.png" width="170" alt="Glowing green ring around a watchface while the watch is full on the charger">
</p>

| Ring | Meaning |
| --- | --- |
| Green | Charging |
| Green that glows | On the charger, and full |
| Blue that glows | Asleep |
| Red | Battery below 10% |
| Yellow | Low power mode |
| None | Awake, nothing to report |

If several apply, the first one in this list shows. While the watch is locked, gray dashes cover the ring, which is white if nothing else gives it a color.

$\color{red}{\textsf{Covers the 3 outer pixels of every screen.}}$ The glow covers up to 7 more, with black under it to stand out on light screens. To turn it off: Ring Glow When Asleep and Ring Glow When Full, in the same menu. Most screens have nothing there, but a watchface that draws along the edge loses a bit of it.

### Update reminder

The watch can't look for a new version by itself. Instead, a popup with a QR code reminds you to check [Reddit](https://www.reddit.com/r/pebble/s/LMwyjkfMck): 7 days after you install a version, 7 days later, then every 14 days. It shows without light or vibration, and stays until you press Back. To turn it off: Settings > Experimental > Update Reminder.

### Ignore the first press or touch

Lit the watch with a button or a touch, and opened something you had not seen yet? That first action now only wakes the watch, with a small double tick to tell you. Do it again and it works as usual.

The watch counts as asleep once its light went off, or would have in a bright room. Calls, alarms and the music controls in the Music app always answer at once.

$\color{red}{\textsf{Takes one more press when the watch is asleep.}}$ You notice it most if you use the buttons without looking, for example to open an app with a shortcut. To turn it off: Settings > Experimental > First Action When Asleep > Wake and Interact.

### Slower watchfaces when you don't look

A watchface with seconds only refreshes every 15 seconds while you are not using or looking at the watch. This saves battery.

<p>
  <img src="docs/_static/images/fork/idle-refresh.png" width="170" alt="List of refresh speeds for an idle watchface">
</p>

$\color{red}{\textsf{Seconds can look frozen for a moment.}}$ They come back when you raise your wrist or touch the watch. To turn it off: Settings > Experimental > Idle Watchface Refresh > 1 Second.

### Color grid and touch test

Two tools in Settings > Experimental. **Color Grid** shows the 64 colors of the watch. Select one to see it full screen, with its name and codes. **Touch Test** shows what the touch screen detects; Select changes the page.

## Language packs

The official language packs don't know the text of the new features, so it would stay in English. An **extra pack** adds it, next to the official pack of the same language.

| Language | Extra pack |
| --- | --- |
| French | `fr-extra.pbl` |
| Spanish | `es-extra.pbl` |
| German | `de-extra.pbl` |
| Italian | `it-extra.pbl` |
| Portuguese | `pt-extra.pbl` |
| Dutch | `nl-extra.pbl` |

<p>
  <img src="docs/_static/images/fork/french-control-center.png" width="170" alt="Control center in French">
  <img src="docs/_static/images/fork/french-screen-settings.png" width="170" alt="Screen settings in French">
  <img src="docs/_static/images/fork/french-brightness.png" width="170" alt="Brightness slider in French">
</p>

1. Install the firmware of this fork first. The original firmware can't combine two packs.
2. Install the official pack of your language with the Pebble app, and choose that language.
3. Download the extra pack of your language from the [releases](https://github.com/j7b79btwxd-hub/PebbleOS/releases).
4. Open it with the Pebble app on your phone. Keep the official pack installed.

To build the packs yourself, install GNU gettext for its `msgfmt`, then:

```shell
python pebble/tools/make_language_packs.py --output-dir build/lang
```

$\color{red}{\textsf{Only tried in French, on one Round 2 PV2.}}$ There, the extra pack installed with the Pebble app and the official pack stayed. The other languages and watches are untested. If the rest of your watch turns to English, installing the official pack again should bring it back.

An AI wrote the translations. Only the French screens were looked at, so text may sound odd or be cut in the other languages. Names of apps and folders are not translated. To fix a translation, edit its file in `pebble/apps/normal/lang`.

## Word packs

The firmware comes without words, so you choose the languages and the number of words.

1. Open the [word file page](https://j7b79btwxd-hub.github.io/PebbleOS/) on your phone or computer. It makes the file in your browser.
2. Choose a language, try the words on the page if you like, and save the `.pbl` file.
3. Open it with the Pebble app on your phone.

The word lists come from [wmkeyboard-data](https://github.com/wasi-master/wmkeyboard-data). You can also use your own list. Only a French word pack was tried on a real watch.

## Battery life

**We don't know how long the battery lasts yet.** The code changes all the time, so it is hard to measure. We expect less than with the original firmware, and hope to get as close to it as possible.

For us, about half of the original battery life is worth it for these features. The goal is about **one week in normal use on Pebble Round 2**, but we have not measured it yet.

**You can help:** use it for a few days and [tell us how it goes](https://github.com/j7b79btwxd-hub/PebbleOS/issues). Please include:

- your watch model, and the version or commit you installed
- the battery level at the start and at the end, and the time between them
- your watchface, and if it shows seconds
- the settings that you changed

### Settings that matter the most

The order and the effects below are what we expect from the code. None of them has been measured.

| What uses the battery | Default | To use less |
| --- | --- | --- |
| **Brightness** | Auto, 50% at most on Round 2 | Settings > Display > Backlight > **Battery Saver**, or a lower maximum in control center > Screen > Brightness |
| **How long the light stays on** | 10 s after a button or touch | Control center > Screen > Light stays on > After a press > **5 s** |
| **How long a raised wrist keeps the light on** | 45 s at most | Control center > Screen > Light stays on > Wrist up > **15 s** |
| **Raise to wake** | On | Control center > Screen > Wrist raise > **Off**, or Settings > Display > Wake Gesture > **Shake** |
| **Watchface with seconds** | Every second in use, every 15 s when idle | Use a watchface **without seconds**, or Settings > Experimental > Idle Watchface Refresh > **30 Seconds** |
| **Touch** | On | Control center > Screen > Touch > **Off**. The buttons do everything |
| **Finer Brightness** (Round 2) | On | Settings > Experimental > Finer Brightness > **Off** |
| **Vibration** | High | Control center > Noise > Vibration > **Medium** or **Low** |
| **Notifications that light the screen** | On | Control center > Screen > Turn light on for > Notifications > **Off** |
| **Wrist flick** | On | Settings > Experimental > Flick to Dismiss > **Off** |

Settings in the control center only change the mode that you are in.

**The quickest way:** tap the battery in the control center to turn on low power mode. It limits the light to 5 seconds and turns off raise to wake, touch, and step and sleep tracking.

Recent apps and watchface previews mostly use storage. We expect them to have little effect on the battery.

## Try it

### Install a test version

Download the firmware for your watch from the [releases](https://github.com/j7b79btwxd-hub/PebbleOS/releases). Each file only fits one watch and revision, and the release says which one.

1. Copy the `.pbz` file to the phone paired with your watch.
2. In the Pebble app, turn on Settings > Show debug options.
3. In the Devices tab, tap your watch, then Firmware Update Debug > Sideload FW, and choose the file.

If the watch stops responding, hold Back and Select for 5 seconds to restart it. Hold Up as well to start recovery mode, where you can install another firmware. In recovery mode, don't hold Down alone: after 5 seconds, it erases the watch.

### Build it yourself

1. Follow the [getting started guide](docs/getting_started/index.md) of PebbleOS, but clone this repository.
2. Try it in the emulator first, with the screen of a Round 2:

   ```shell
   pbl configure --board qemu_pebble/m33 -DCONFIG_PLATFORM_GABBRO=y -DCONFIG_SERVICE_LOCK=y pebble/apps/normal
   pbl build
   pbl run
   ```

3. For a real watch, build for its board from [the table above](#supported-watches).

## Test and contribute

You are welcome here, whether you write code or not.

- **Test it.** Wear it and tell us what breaks, what feels wrong and how long the battery lasts. Reports from a Pebble Time 2 would help the most, as we don't have one.
- **Report a bug.** [Open an issue](https://github.com/j7b79btwxd-hub/PebbleOS/issues) with your watch model, the version, and the steps to see it again.
- **Check a translation.** Tell us which text sounds wrong in your language, or does not fit on the screen.
- **Suggest a feature.** Tell us what you miss on your watch.
- **Send code.** Open a pull request on this repository, with one feature or fix in each, and say how you tested it. Code written with AI is fine, as long as you say so.
- **Review the code.** Most of it has never been read by an experienced firmware developer. If you are one, your eyes are precious.

## No warranty

One more time: this software is provided **as is, without warranty of any kind**. Nobody here is responsible for a broken watch, lost data, a missed alarm or call, or anything else that comes from using it. Don't rely on it for your health or your safety.

## License and credits

PebbleOS is developed by [Core Devices](https://github.com/coredevices/PebbleOS) and its contributors, and this fork would not exist without their work. The license is the same as the original: [Apache 2.0](LICENSE).

For everything about PebbleOS itself, see its [documentation](https://pebbleos.readthedocs.io/latest).
