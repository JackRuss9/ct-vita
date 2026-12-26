The first release of the native port of *Chrono Trigger* (Nintendo DS) to the PS Vita, built on [Egg of Time](https://github.com/power-pudu/egg-of-time).

**There is no VPK here, and there will not be one**: the program holds the game's code, translated from the ROM. You build your own from your own dump, on Linux or Windows with WSL. The steps are in the [README](https://github.com/JackRuss9/ct-vita#building).

## What it does

- The field, the world map and battles at 60 pictures a second most of the time, wide, on the whole screen. It drops for a moment while a scene loads.
- European, American and Japanese ROMs.
- HD movies, save states, cheats, filters, and the rest of Egg of Time's settings (Select, on the title menu or with the game paused).
- With your own copy of the Steam version: its translations (Spanish, German, Italian and more), music, sounds, movies and wider rooms. The language can be changed while playing.

## Downloads

- **ct-steam-files-windows.zip**: gets the Steam version's files ready for the Vita. Extract it, open `ct-steam-files.exe`, and copy the `resources` folder it makes to `ux0:data/ct/`. Optional. Windows may warn that the program is not signed.
- **Source code**: to build the VPK.

## Before you start

- The console needs `ur0:data/libshacccg.suprx`. The first start compiles the shaders and may start again by itself.
- [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker/releases) is recommended: it opens the fourth core.
- With the Steam version's sounds, the first start measures them for a minute or more. Until then the game's own are heard.

## Known limits

- It has not been played through to the end yet. Save often, and in the game's own slots as well as in save states.
- It has been played on the console with the European ROM. The other two have been checked on a PC only.
- Changing to one of the Steam version's languages stops the game for a few seconds.

If something goes wrong, open an [issue](https://github.com/JackRuss9/ct-vita/issues) with `ux0:data/ct/ct.log`.
