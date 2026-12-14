## What's new in 1.9: install and play in seconds

- **Play straight from your ROM.** There is now a ready-made program, so you no longer have to download 260 MB of build tools or wait for a build. It plays exactly like the built game, at the same speed, in all six versions. It has no game code in it: you still need your own ROM.
- **You can still build the game first.** Setup asks which way you want to play.
- **A simpler Setup:** one page instead of four. It looks for your ROM next to itself and in Downloads, takes a .zip, and is done in seconds.
- **A ready-to-play .zip:** unzip it, put your ROM in the `rom` folder and open `BeyondOasis.exe`.
- **`BeyondOasis.exe` is now always at the top of the folder**, also when you build with the .bat, so Quiver, LaunchBox, Steam and other launchers can find it. Settings, saves and save states from the old `build\cmake` folder are copied over the first time.
- **ROMs are found by themselves** in the `rom` folder. You can also drop one on the launcher's window.

**Fixes**
- Widescreen in the European, French, German, Spanish and Japanese versions: the camera now stops at the map's left and right edges, as it did in the USA version.
- Folders and ROM names with accents or other special characters work.
- "Build Beyond Oasis.bat" remembers your ROM when it rebuilds.

**Using Quiver?** After updating, choose `BeyondOasis.exe` as the program to start instead of the .bat.
