CT-STEAM-FILES
The files of the Steam version of Chrono Trigger, ready for the PS Vita port.

What you get: the translations, the music, the sounds, the wider rooms, and the
movies at the Vita's resolution. You need your own copy of the game in Steam,
and some 550 MB free. Nothing in it is changed.

1. Extract the whole zip.
2. Open ct-steam-files.exe. It looks for the game by itself. If it does not find
   it, drag the game's folder onto it (in Steam: right click on the game >
   Manage > Browse local files).
3. Wait. The movies take from a few minutes to half an hour.
4. Copy the "resources" folder it made to ux0:data/ct/ on the Vita.

Windows may warn that the program is not known: it is not signed. Its source is
in https://github.com/JackRuss9/ct-vita (tools/steam).

The files are the game's: they are for your console, not to be shared.

ffmpeg.exe is FFmpeg 7.1 with x264, under the GPL 2 (ffmpeg-LICENSE.txt). Its
source, and how it is built: tools/steam/windows.sh, in the same place.

On Linux and macOS:  go build && ./ct-steam-files   (with FFmpeg installed)
