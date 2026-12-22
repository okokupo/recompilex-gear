# recompiler

## add Functional

- [Player](../../../core/recompiler/player/Player.mm) (iOS player) - **Quit to library** stops the game in place (the runtime parks the game thread at its next library call and its host worker threads exit), hides the game window and shows the library again, so LiveContainer stays open; the stopped game cannot be unloaded or restarted: a second launch is refused until the user closes RecompileX, and the game's memory, graphics device and parked threads stay in the process. Closes when: the runtime can reset its singletons and release the guest arena for a second launch.
- [Player](../../../core/recompiler/player/Player.mm) (iOS player) - the in-game menu opens with a three-finger tap on the game, so it cannot be opened from a controller, and a game that reads three-finger touches also receives that tap. Closes when: on-screen controls add a menu button, or a controller shortcut opens the menu.
- [Player](../../../core/recompiler/player/Player.mm) (iOS player) - the diagnostics overlay shows the system's thermal state instead of a battery temperature, which iOS gives apps no public way to read, and counts frames as the drawables the game requests from Metal, which can exceed the frames shown when the system drops some. Closes when: the overlay reads the temperature and the shown frames from a public API.

# TechnicalDebt

## add Functional

- [PackageGame](../../tools/ios/probe/GamePackage.cpp) (iOS game library) - every converted game's library is packaged into the player, so adding a game means importing the whole player again through LiveContainer, which signs only the Mach-O files in the app it installs. The base IPA chosen for a conversion decides which games the new player keeps. Closes when: a game can be added to an installed player without importing it again.
