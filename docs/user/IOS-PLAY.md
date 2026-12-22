# Convert and play a game on your iPhone

RecompileX turns the code of a PS5 game you own into a native iPhone app, right on your phone. Your game files never leave the device, and nothing is uploaded.

> **Status: working, early.** On December 17, 2026 an iPhone converted Dreaming Sarah from its original files offline in 27 minutes and the game was played. So far that is the only game tested, and only some scenes have been played. Expect rough edges, and keep a copy of anything you care about. Prefer a computer? See [Convert a game on a PC](PC-CONVERT.md).

## What you need

- **An iPhone with iOS 18 or newer.** Conversion is heavy work, so a recent iPhone helps: our test phone (A20 Pro) converted Dreaming Sarah in 27 minutes.
- **LiveContainer,** already installed and working on your iPhone. RecompileX apps run inside it.
- **Your own game files, already decrypted:** the game's folder with `eboot.bin` and the `sce_sys` folder inside. RecompileX does not decrypt, download or share games.
- **Two RecompileX files:**
  - **RxProbe** (`RxProbe-unsigned.ipa`), the converter app. *(It will be renamed and get the RecompileX icon soon.)*
  - **The RxPlayer base** (`RxPlayer-unsigned.ipa`), the empty player your game gets built into.

  *Download both from the [Releases page](https://github.com/icbto09/RecompileX/releases). Use the newest release, the December 18 preview or later; the December 17 preview made one app per converted game.*
- **About 1 GB of free space,** more for bigger games.
- **A charger.** Plug in while converting.

## Step 1: Put your files on the iPhone

1. Open the **Files** app.
2. Copy your game's folder (the one holding `eboot.bin` and `sce_sys`) somewhere easy to find, such as **On My iPhone**.
3. Save `RxPlayer-unsigned.ipa` there too.

## Step 2: Install the converter

1. Open **LiveContainer**.
2. Tap **+** and choose `RxProbe-unsigned.ipa`. LiveContainer signs and installs it.
3. Launch **RxProbe** from LiveContainer.

## Step 3: Convert your game

1. *(Optional, to prove it works offline:)* turn on **Airplane Mode**.
2. In RxProbe, tap **7. Convert Game**.
3. **First** choose your **game's folder**, the one with `eboot.bin` in it.
4. **Then** choose **`RxPlayer-unsigned.ipa`**. An earlier RecompileX game IPA also works here.
5. Within a second RxProbe checks the player file and starts. You'll see the steps scroll by: `unwrap`, `relink`, `translate`, then `compiled 1/35 …` and so on.
6. **Leave RxProbe open** until it finishes. The screen stays on by itself. To stop, tap **7. Convert Game** again.

When it's done, a share sheet opens. Save all three files to Files:

- `RecompileX-Game-….ipa.zip`, the app to install;
- `RecompileX-Game-….ipa`, the same app unzipped;
- `RecompileX-Game-…-convert.json`, a small report. Keep it in case you need help.

## Step 4: Install your game

1. In **LiveContainer**, tap **+** and choose the new `RecompileX-Game-….ipa.zip` (or the `.ipa`).
2. It installs as **RecompileX**. If RecompileX is already installed, replace it: its Documents folder, with your games and saves, stays.

## Step 5: Add the game's data

The app holds the game's code. The game's pictures, sounds and other data go into the app's Documents folder.

1. In LiveContainer, open the RecompileX app's settings and note its **data folder** name. LiveContainer keeps each app's files in their own folder.
2. In **Files**, go to **On My iPhone › LiveContainer › Data › Application ›** *that folder* **› Documents**.
3. Copy your game's folder there as it is. (With the December 17 preview, rename the copy to **`app0`**.)

## Step 6: Play

1. Launch **RecompileX** from LiveContainer.
2. Connect a controller (a GameSir G8+ and a DualShock 4 have been tested). On-screen controls are coming.
3. **Foldable iPhones:** RecompileX from the December 18 preview or newer fills the screen when opened unfolded. If yours shows a black screen, update it with RxProbe's **8. Update RecompileX**.

## Your game library

RecompileX is one app that holds all your converted games (RxProbe from the December 18 release or newer):

- **Add a game in LiveContainer, without importing** (RxProbe and RecompileX from the December 19 preview on, both installed as private apps in the main LiveContainer): convert the game as in Step 3. RxProbe also puts it in LiveContainer's **Tweaks** folder as `RecompileX-Game-<title ID>.dylib.disabled`, which LiveContainer never loads into other apps. RecompileX from December 22, 2026 on reads the game's title from that library file itself, so it is the only file a game added this way needs; the `RecompileX-Game-<title ID>.json` beside it is kept for older versions. It shows in LiveContainer's **Tweaks** tab, switched off; leave it that way. **Sign it once:** in the Tweaks tab, tap the signing button at the top right. Then close RecompileX and open it **from LiveContainer's app list**, and the library lists the game. If a game says it cannot load because of a missing code signature, sign again in the Tweaks tab. The first time, import the ZIP once so your RecompileX can read games added this way.
- **Add a game by importing** (outside LiveContainer, or with an older RecompileX): in Step 3, choose your **current RecompileX game IPA** (the last `RecompileX-Game-….ipa` you made) as the second file. The new game is added and your other games stay. Choosing `RxPlayer-unsigned.ipa` instead starts an empty library.
- **Install it:** import the new ZIP in LiveContainer, or install the IPA with your signing app, and replace the existing **RecompileX** app. Your saves and game folders are in its Documents folder, which LiveContainer normally keeps when you replace an app. If your games don't show up, check that their folders are in the Documents folder of the data folder RecompileX uses.
- **Game data:** copy each game's folder into the app's **Documents** folder as it is; there's no need to rename it. A Dreaming Sarah folder already named `app0` keeps working, saves included.
- **Play:** RecompileX opens on a **library** with each game's title and icon. Tap a game to start it.
- **Converting again is faster:** RxProbe keeps each game's compiled parts in its Documents folder (`ConvertCache`). If a conversion is cancelled or fails, or a later RxProbe only changes how games are put together, converting the same game again reuses them and takes minutes. Deleting `ConvertCache` frees the space; the next conversion then starts from scratch.
- **Update RecompileX without converting:** when a new RxProbe comes out, install it, tap **8. Update RecompileX** and choose your current RecompileX IPA (the last `RecompileX-Game-….ipa` you made). In about a minute it makes a copy with the new player and all your games, ready to import or install like any other conversion. You only need to convert a game again when a release says that game needs it.
- **Remove a game:** swipe left on it and tap **Remove**. **Remove game** keeps its folder and saves, so adding it again brings it back as it was; **Remove game and its files** also deletes the game's folder and its saves. Outside LiveContainer, RecompileX can't change its own files, so a removed game is hidden from the library and its code still takes space until you install a RecompileX converted again.
- **In-game menu:** tap the screen with **three fingers**. You can change the **display**, show or hide the **diagnostics**, **quit to the library** or resume.
- **Display:** choose how the picture fills your screen. **Fit** shows the whole picture with black bars, **Fill** removes the bars by cropping the edges, **Stretch** removes them by stretching the picture, and **Zoom in** and **Zoom out** go from 100% to 300% in 10% steps. RecompileX remembers the choice for each game. Quitting closes RecompileX; open it again from LiveContainer to pick another game. Save in the game first, because unsaved progress is lost.
- **Diagnostics:** a small overlay with frames per second, CPU and memory use, how hot the phone is running and the battery level. Turn it on for every game in the library's **Settings**, or from the in-game menu. iPhones don't let apps read the battery's temperature, so the overlay shows the phone's heat level (normal, warm, hot or critical) instead.
- **On-screen controls** are planned for later. For now, use a controller.
- **Older RxProbe** (the December 17 preview) makes one app per game: each new conversion replaces the last, and the game's folder must be named `app0`.

## If something goes wrong

- **"Conversion failed: …"** The message says what went wrong. Tap **Copy** (or **Export**) under the buttons to save the whole log.
- **"cannot open … No such file or directory":** pick the files again and restart the conversion.
- **The conversion stopped or the app closed:** start it again. Nothing is half-installed, because a game is only made at the very end.
- **The game says `app0` or `Game.dylib` is missing:** redo Step 5, or reinstall the converted app.
- **Asking for help:** share the RxProbe log, the `-convert.json` report and the game's `Documents/player.log`. They hold no game files.

## Privacy

Everything happens on your phone. RecompileX never uploads your games, and the converted app is for your own use.
