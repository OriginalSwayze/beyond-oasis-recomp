## What's new in 1.8: fixes from your reports

- **Widescreen HUD:** the health and spirit bars now sit at the edge of the wider picture instead of where the 4:3 picture ended. The play timer moved to the bottom right corner, clear of them.
- **Water:**
  - The foam is much lighter and only follows real shores. Characters, posts and cracks standing in water no longer get a white outline.
  - Waves, foam and glints stay fixed to the scenery while the view scrolls, so the water no longer glitches when the camera moves up or down.
  - The water dungeon's purple stone floor is no longer mistaken for water.
- **Enemy health bars** hang from the enemy's own position and glide with it, instead of jumping around with the outline of its sprites.
- **Footsteps:** dust, grass and splashes now start at Ali's feet and trail behind him, and dry dungeon stone gives dust instead of splashes.
- **Footstep sounds** are no longer silenced by a waterfall nearby, and neither are other sounds.
- **Busy scenes:** particles are now drawn on all processor cores, so a screen full of them no longer drops the frame rate.
- **"Build Beyond Oasis.bat"** now just starts the game once it is built, and rebuilds only after an update.

**Using a game launcher** (Quiver, LaunchBox, Steam and so on)? Point it at `BeyondOasis.exe`, not at the .bat: it is in the folder Setup installed to, or in `build\cmake` if you used the .zip. Add `--no-launcher` to its arguments to go straight into the game.

**Not changed yet:** the map still shows only the area you are in.

**Updating:** run the new Setup over your install, or unzip the new .zip over the old folder and run the .bat. Your settings, saves and save states are kept.
