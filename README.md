# Red Alert 3 native conversion (experimental)

Tools that translate a copy of Command & Conquer: Red Alert 3, or of its expansion Uprising, that you own from 32-bit x86 to ARM64 code, on your own computer. The goal is to run it on macOS, Android and iOS without an x86 emulator.

**Skirmish and the first Soviet campaign mission are playable on a Mac. Skirmish matches also start on an iPhone and in an Android emulator.** Most units, maps and missions are untested. See the status table.

## Rules

- You must supply your own legally purchased copy. Nothing here downloads the game.
- This repository contains no game code, art, sound or text. Do not submit any.
- Translated output is derived from your game files. Keep it to yourself; never share or upload it.
- Cracked copies are not supported, and this project does not remove copy protection.

This is an unofficial project, not affiliated with or endorsed by Electronic Arts.

## Status

Red Alert 3 was tested with patch 1.12 from the Steam version, on an Apple M1 Mac and an iPhone 15 Pro Max.

| Stage | State |
|---|---|
| Translate the game | 44,432 functions found, 5 of them with an unsupported instruction |
| Translate `d3dx9_35.dll` | 11,767 functions found, 98.6% fully translated. Most of the rest is AMD 3DNow code, which is not used |
| Match the original code | Sampled functions of patch 1.13 were compared with an x86 emulator. This has not been repeated for 1.12 or for the newest instructions |
| Play on macOS | Opening videos, menus and skirmish. One match was played to defeat against an Easy opponent, through to the statistics screen. In the Soviet campaign, mission 1 was won, mission 2 starts, and saving and loading work |
| Graphics | Direct3D 9 on Metal. Videos, menus, text and 3D battles draw. Tested at 1024x768 with low detail settings only. No anti-aliasing |
| Input | Mouse and keyboard messages from the Mac window |
| Sound | Music, effects and voices play in stereo through Core Audio (`recomp/runtime/sound.c`). A sound follows its click after 0.30 to 0.37 seconds. No surround sound or microphone |
| Network | Offline only |
| Play on iOS | Menus and skirmish run at about 30 frames per second on an iPhone 15 Pro Max. One match ran to its end there, but with an idle player. The touch controls, larger battle panels and automatic keyboard work in short tests. On screens wider than 16:9 the menus have black sides, because the game leaves parts of other menus there. Processor use is high enough for iOS to log a warning |
| Play on Android | Menus, text entry and the start of a skirmish work in the Android 14 emulator, drawn with OpenGL ES 3 (`recomp/runtime/gles.c`). Not yet tried on a real phone; sound there is unchecked |
| Uprising | Version 1.0 from the Steam version, on the Mac: films, menus, a new profile, the start of a skirmish and of the first Soviet mission, and the touch controls. In the Android emulator: menus and the start of a skirmish. 44,535 functions found, 8 of them with an unsupported instruction. The iPhone app builds but has not been run |
| Red Alert 3 Launcher | Its script built the iOS and Android apps and installed the Android one with game files in the emulator. The buttons, the tool downloads, the Mac installation and Apple's profile step are untested |

## Red Alert 3 Launcher

A Mac app that builds Red Alert 3 from your own copy and installs it on an iPhone, iPad, Android device or this Mac.

    scripts/build-launcher.sh <output folder>

Choose Red Alert 3, Uprising or both, then your game folder and a target. Uprising is an app of its own with its own files, so both can be on one device. It does not need Red Alert 3. The app checks which build tools are missing; it installs them with one button or links to them. Then press Build and Install. The first build takes a while.

**Saved games** can sync between iPhone, iPad and Mac through iCloud, for profiles with the same name. This needs a paid Apple developer account and is on by default in the launcher. The build registers the container `iCloud.<your app ID>`, which Apple does not let you delete later. Uprising's app ID is yours with `.uprising` added; it shares the container but keeps its saves in a folder of their own there. Use the same app ID everywhere, and install on an iPhone or iPad before the Mac. Two different saves with one name are both kept. Campaign progress, options and replays are not synced. The sync rules are tested (`recomp/tests/cloud_saves.cpp`); syncing between real devices is not.

Everything it does is in `scripts/ra3.sh`, which also works from a terminal. Run it without arguments for help. Do not share the apps it builds: they contain code made from your game.

## Build and run on a Mac by hand

    scripts/build-mac.sh <your ra3_1.12.game> <your d3dx9_35.dll> <work folder outside this repository>
    scripts/run-mac.sh <work folder> <your ra3_1.12.game> <your game folder> <your d3dx9_35.dll>

`d3dx9_35.dll` is a Microsoft library that the game uses. Take it from the DirectX installer that Steam puts in `Steamworks Shared/_CommonRedist/DirectX/Jun2010`: it is inside `AUG2007_d3dx9_35_x86.cab`, which `bsdtar -xf` can open.

Your game folder is only read. Saves go to `~/Library/Application Support/RA3Native`, or to `RA3_SAVE_DIR` if you set it. Set `SOUND_MUTE=1` to silence the speakers, or `SOUND_DUMP=file` to record the mix as raw 48 kHz stereo floats. Set `TRACE=1` to list the Windows calls the game makes.

For Uprising, give `Data/ra3ep1_1.0.game` and its own work folder instead, and set `RA3_TITLE=uprising` for the scripts that link the iOS and Android apps.

## Build for iPhone and iPad by hand

Run `scripts/translate.sh` first, then:

    scripts/build-ios.sh <work folder>
    BUNDLE_ID=<app identifier> IDENTITY=<signing certificate> PROFILE=<.mobileprovision file> scripts/link-ios.sh <work folder>

You need your own Apple development certificate and profile. The app contains code translated from your game, so install it only on your own devices.

Install the app, connect the device to your computer, and drag your game folder and `d3dx9_35.dll` onto the app in Finder's Files tab. `Data/WBData.big` is needed for matches. Without `Data/Movies` and `Data/EnglishMovieAudio.big` the game starts, but films are missing. Saves go to `Saves`, and the log is `log.txt`.

| Touch | In a battle |
|---|---|
| Tap | Select, or order the selected units to move or attack. Touch builds switch on the game's left-click orders for this |
| Double tap | Double click |
| Drag, with one or two fingers | Move the camera; a quick flick glides on |
| Hold, then drag | Selection box |
| Pinch, twist | Zoom, turn the camera |
| Two-finger tap | Right click: cancel or deselect |
| Tap or drag on the small map | Move the view there |
| Hold a panel button | Show its description |

In menus one finger is the mouse, and a pinch enlarges the picture. The keyboard opens and closes with the game's text boxes; a button at the top left opens it by hand.

The game runs at the shape of the device's screen. On a phone the battle panels are drawn larger and inside the safe area: the map moves to the top left, and the build and unit panels fill the right side. The buttons above them open the game menu, select all units, go to the base, and cancel. On a tablet the panels stay in their corners.

The camera and panel code is in `recomp/runtime/touch.c`. It uses addresses inside the game program, listed for each game in `recomp/runtime/game.c`. `recomp/ios/gestures.m` plays made-up fingers for tests.

`recomp/tests/packed.c` checks the vector instructions in `recomp/runtime/neon.h` against real x86 instructions. `recomp/tests/semantics.c` checks the other instruction helpers against real x86 instructions (needs Rosetta). `recomp/tests/differential.c` compares whole functions with the Unicorn emulator.

## Build for Android by hand

    scripts/translate.sh <your ra3_1.12.game> <your d3dx9_35.dll> <work folder>
    scripts/build-android.sh <work folder>
    scripts/link-android.sh <work folder>

Set `ANDROID_HOME`, `ANDROID_NDK_HOME` and `JAVA_HOME`. The app needs Android 10 and a 64-bit ARM device. `scripts/ra3.sh copy android <device>` copies your game files to it. Touch works as on the iPhone.

**Save an .ipa.** **More > Build and Save IPA…** builds the app and saves it as an `.ipa` file in a folder you choose, with no device connected. It is signed
for the devices registered with your Apple team and does not hold your game files, so copy those to the device as well.
Keep it to yourself: it holds code made from your copy of the game.

**Keep it from expiring.** An app you build yourself stops opening when its signing profile or certificate runs out, after a year with a
paid Apple developer account. Install [Renewal](https://github.com/Sausagerolls/renewal), a free tool for the Mac, and leave
**Keep it from expiring with Renewal** on. It gets a copy of the app and installs it again in time.
If its library is on a server, it also keeps your game files there, and can install both again.

## Related projects

- [Generals Launcher](https://github.com/Sausagerolls/generals-launcher): Command & Conquer Generals and Zero Hour on iPhone, iPad, Android and Mac
- [C&C 3 Native](https://github.com/Sausagerolls/cnc3-native): Command & Conquer 3 Tiberium Wars and Kane's Wrath on iPhone, iPad, Android and Mac
- [Dawn of War Native](https://github.com/Sausagerolls/dawn-of-war-native): Dawn of War, Winter Assault, Dark Crusade and Soulstorm on iPhone, iPad and Mac
- [BFME2 Mobile](https://github.com/Sausagerolls/bfme2-mobile): The Battle for Middle-earth II and The Rise of the Witch-king on phones and tablets
- [Renewal](https://github.com/Sausagerolls/renewal): keeps the iPhone and iPad apps you built yourself from expiring

## Known gaps

- A device too slow to decode the films would show them behind their sound, because the game skips no pictures. An M1 Mac keeps up.
- x87 values are held as 64-bit doubles, not 80-bit. This can change results and desynchronise multiplayer or replays.
- Many indirect jumps are resolved while the game runs. A target the mapper missed stops the program with its address.
- Red Alert 3 patch 1.13 and Uprising 1.1 check ownership through Steam, which is not implemented. This project will not fake it.

## Licence

GPL v3, see [LICENSE](LICENSE). It covers this project's own code, not the games or anything made from them.
