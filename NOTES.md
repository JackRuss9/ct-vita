# Notes

## The crash of the first attempt

The Vita's kernel refuses a system call made with the stack pointer outside the stack of the thread that makes it, and ends the
program as a stack overflow. Egg of Time runs each of the game's threads on a coroutine whose stack comes from the heap, so the first
system call from one ended the program: the SP in the dumps was always in the coroutine's stack, with plenty left. Dragon Quest IX (v015b)
had the same crash. Here the coroutines' stacks are inside the stack of the game thread (12 MB, `vita/vita.c`, `vita_stack_alloc`).

Measured on a PC: five game threads; the first one uses 318 KB (the movies' decoder), the others under 10.

## Threads

| Thread | Core | |
|---|---|---|
| game | 0 | the game's code, sound mixing, and its share of the drawing |
| side | 1 | the bottom screen's lines |
| strip 2 | 3, or 2 without CapUnlocker | columns of the top screen's lines |
| display | 2 | presentation, input |

## Paced time

On a PC emulated time follows the clock, and the game thread sleeps up to each scanline: 15 thousand waits a second. With `fast_halt`
(`runtime/sched.c`, `rt_paced`) a frame runs as fast as it can and waits once, at its VBlank. Emulated time stands still while a line is drawn, goes on at
half the clock's pace while the game's code runs, and goes to the next event when the game waits. It counts as waiting: a halt, a loop
that comes to the same place with the same registers, and reading the line counter over and over.

`EGG_PACED=1` turns it on in the PC build. Measured there: 60 frames a second at every moment, movie included (56-60 before).

## Versions

- **00.01** First one. Tried on a PC with the same sources: boot, intro movie, title, name, the world map, the first room, save states.

## Next

- See it start on the console, and its first `ct.log`: the time of each part of the drawing.
- The drawing is all in software: 4.1 ms a frame on a PC in the first room. It will be the slow part.

## 00.02

What the first console log (00.01) showed: about 9 fps in the logos, and a crash as the intro movie started.

- **Crash**: the movie decoder is one function that calls itself about a thousand deep; at `-O2` each call took 2480
  bytes of stack (the 3 MB of the game's main thread ran out), at `-O1` 28. Those two files are compiled at `-O1`.
- **Mixing the layers** took 68 ms of each frame (some 260 cycles a pixel). `mix_fast.h` cuts a line where something
  changes along it (windows, margins, the room's ends) and does each segment eight pixels at a time (GCC vectors, NEON
  on the Vita, SSE on the PC); what is out of the ordinary still goes pixel by pixel. PC, one thread: 134 -> 32 ms
  every 60 frames. `fast_mix=0` in `vita.ini` turns it off.
- **Backgrounds**: a 16-colour tile's row is one table lookup (`vtbl`); empty rows are skipped.
- Compared with the reference renderer (`EGG_RENDER_CHECK=1`, or `check=1` in `vita.ini`): 9.9 million lines (logos,
  movie, title, menus, world map intro, first room with a text box), no difference. No battle checked yet. The NEON
  parts were compared with the scalar ones under qemu-arm.
- **Frame skip** (Auto) never started, as the lateness was reset before it was read. Fixed.
- The renderer's helper threads never went over two while a frame took more than 33 ms. Fixed.
- **Log**: `frame:` gives where each frame's time goes (draw, end, wait, game). In 00.01 about 50 of the 110 ms were in
  none of the renderer's timers.
- `game_rate` in `vita.ini`: how fast the console's clock runs while the game's code does (50 % of real time).

## 00.03

- **Crash of 00.02** (as the game first read its save, before the logos): newlib here is built without the C99 formats,
  so `%zu` takes no argument and the `%s` after it read a number as an address. The four `%zu` are `%u` now.
- `rename` over a file that is there fails on the Vita: save states and the resume state would not have been replaced.
  Wrapped (`--wrap=rename`).

## 00.04

00.03 on the console: logos 57 fps, intro movie 31-39, menus 20, map and field 26-34 (one picture in four drawn).

- **The clock**: in the field the game thread polled 1900 times a frame, about 10 us each on the Vita (a system call and
  64-bit divisions). Paced time now reads the clock when the ticker says so (twice a millisecond), and a masked
  interrupt is polled as it is unmasked, not at every poll until then. Room: 530 polls a frame -> 6 (PC).
- **A frame drawn at once** (`frame_draw`): the lines keep their registers and are drawn together at the last one,
  each screen on its own core, instead of handing over each line (191 a frame). Drawn before the palette, sprites or
  VRAM change; in the scenes tried that never happens in mid-frame.
- **Fast mixer** also for the bottom screen under the menus' buttons (menus, title, movie), without the second layer
  where nothing blends.
- **Saving**: the .sav was written whole for each of the thirty pieces the game writes, with a resume state for each;
  now once, a third of a second after the last (two for a save).
- **Sound**: when little is left to play, notes last longer instead of the output running dry.
- **Shortcuts**: D-pad Right + Square settings, Left + Circle cheats, Up + R save state, Down + L load state.
- **Menu**: Show FPS, Resolution (native 960x544 by default), rows by name, what the console lacks left out.
- **Cheats**: Gold multiplier (battle rewards +0x508) and One hit kills (enemies' HP, battle slots 3 to 10, kept at 1).
- `profile` times one frame in fifteen: timing them all cost milliseconds.
- Checked against the reference renderer: 5.7 million lines (boot, movie, title, menus, world map, forest, a battle),
  no difference. Cheats tried in a battle on the PC.

## 00.05

00.04 on the console: menus 57-60 fps, map and rooms 33-38 (one picture in three drawn). There a frame took 15-20 ms of
the game thread and a drawn one 25 ms more, with the game waiting for it.

- **Drawn beside the game** (`beside`): in the field, the map and battles a finished frame's registers, palette,
  sprites and the VRAM pages written since the last copy are kept, and two threads (cores 1 and 3) draw it in five
  pieces while the game goes on; the frames made meanwhile are not drawn. Menus are still drawn in their time.
- **Sound**: the mixer in integers (it was the dearest thing on the game thread). Differs from the original's by 0.05 %
  of full scale at most.
- The empty 3D picture is no longer cleared every frame (400 KB of writes); interrupt handlers are looked up once;
  the 128 sprites are listed by line once a frame.
- No pixel goes the slow way any more in the scenes tried.
- Checked: 11,000 frames drawn in pieces and whole (map, forest, battle, room), equal.
- **Steam text**: `resources.bin` of the player's Steam copy is found beside the ROM, and its languages (Spanish
  among them) are listed in Settings > Language. Not tried yet for want of the file.
- Log: `beside the game:` and `display:`.

## 00.06

00.05 on the console: the game at 57-60 fps nearly everywhere, 20-28 pictures a second in the field.

- **Minimap**: its outline was cut out again for every picture, some 40 ms on the display thread (35 ms a window frame
  with the minimap, 2 without): now only when the map under the marker changes (once for the whole of a walk on the map).
- Screens the layout does not show are no longer colour-corrected and uploaded.
- Mods on the Vita: cutscenes, music and sounds need FFmpeg, which this build leaves out; shaders need OpenGL;
  translation patches are applied as the game is built, so not here.

## 00.07

- **Movies' speed.** The player (`f_ov017_02198670`) decodes ahead and then goes round a loop until an interrupt changes a word. `rt_poll` recognised that and skipped time ahead, but forgot it at each interrupt (the handlers poll at places of their own), so the loop ran until the next tick, half a millisecond each time. Remembered now: the game's part of a movie frame went from 2.4 to 0.8 ms on the PC.
- **Movies drawn beside the game** (`movie_frame`): as the field; and the decoder's writes to VRAM no longer draw the frame's lines so far (up to 19 times a frame on the console).
- **Movies' sound.** The pitch followed the audio queue's level at once, and wavered by up to 6% even at full speed. It now goes by the queue's average (`stretch`): some tenths of a percent.
- **The bottom screen is drawn when it changes** (`bottom_compare`, `reuse` in vita.ini): the same in 39 to 60 of every 60 pictures, and it was the dearest piece (11-20 ms on the console).
- **An even rhythm** (`rhythm`): the game's thread helps to finish a picture that is late (`bands_help`); where that is not enough, exactly one of every two frames is drawn. Pictures came every 2, 3, 2... frames, and still characters seemed to shake as the view scrolled. `rhythm_set` goes back to every frame when there is time for it.
- Log: "bottom screen as it was in N", "beside, the game's part: ... rhythm 1 of N".
- Checked on the PC: field, forest, world map, battle and the opening movie, frame by frame against the whole drawing (`bands check`: no differences). `EGG_BAND_MS=n` makes the PC a slower host.

## 00.08

- **People shaking as the view scrolls** (Truce's houses and others): the real cause. The view's shift at a room's ends goes from frame to frame (`ws_sprite_lag`: a frame's sprites were placed with the shift of two frames before), and it was only moved on in the frames drawn. With frames skipped the sprites were off by the shift's change. `ws_frame_skipped` moves it on in the others. Reproduced in the forest with `EGG_BAND_MS=5` (a slow host): 3 pictures with everybody displaced, 0 now.
- **HBlank interrupts** (`hdma_direct`): the game's software HDMA took some 200 interrupts a frame; it is done in place when nothing else is pending. 680 polls a frame to 36. `EGG_CHECK_NATIVE=1` compares it with the game's (170,000 lines, no differences); `EGG_SLOW_HDMA=1` turns it off.
- **SDK copies and fills, `strcmp`, the movies' colour conversion** in C (`overrides.txt`, `memory.c`), and DMA by pages. Same check, no differences.
- **Sound** mixed on core 1 (`sound` in vita.ini).
- **The end of a picture**: one copy instead of four (`present_alone`); it took 5 ms of the game's thread.
- **The start of a battle's frame**: `ws_hdma_bgs` was asked three times and did the dear test first (2.8 to 0.9 M instructions on the PC).
- The game's thread in the field: about 5 to 2.2 M instructions a frame on the PC.

## 00.09

- **Movies stuttering in places.** The decoder takes two or three frames' time for some pictures. Emulated time went at half the host's pace meanwhile, the sound with it, and lateness over two frames was dropped. In a movie it goes at the host's pace and up to eight frames are caught up. With `EGG_DECODE_MS=40` (a slow decoder, one picture in eight twice that) the sound's queue ran dry (0.0 ms) and the pitch went to a half; now never under 21 ms, the pitch within 1.7%.
- The game's thread does not help with the drawing during a movie.

## 00.10

- **The GPU puts the top screen's layers together** (`gpu` in vita.ini; the field, the maps and battles). `runtime/gpu_lines.h`: the drawing threads no longer fetch the BGs' pixels nor mix them; for each piece of a line within which only the pixels change they write where the maps and tiles are, the scroll, the layers' order and the blending, and pieces alike on lines that follow are one. 17 to 36 quads a picture. A shader (`runtime/gpu_shader.h`, GLSL ES and Cg alike) reads a copy of the VRAM. Sprites are drawn by the CPU into a texture. Text boxes' lines, fades, affine and 256-colour BGs, the effects that `gpu_line_plain` leaves out and the screen's side columns are drawn whole by the CPU and laid as pixels.
- `EGG_GPU=1 EGG_RENDER_CHECK=1` draws the same lists with OpenGL ES on the PC (Mesa will do; `gpu_check.c`) and compares each frame with the CPU's: no pixel differs in the field, the forest, the world map, a battle and the way into one (some 5,400 frames), 90 to 94% of the pixels by the GPU. With one bit of the shader wrong every frame differs.
- The Vita's side: `vita/gpu.c`, eight programs (1 to 4 layers, blending or not) compiled at the first start with libshacccg.suprx and kept as `ux0:data/ct/gpu-*.gxp`; SDL lends its GXM context (`patches/sdl-vitagxm.patch`). Whatever fails is logged as `gpu: ...` and the CPU draws as before.
- The picture is not copied by the game's thread, nor gone through the Color curve or uploaded by the display's.

## 00.11

- **00.10 did not start.** The console's shader compiler ended in "fatal internal error" with the vertex shader, and `shark_end`, called after it, faulted (`sceShaccCgReleaseCompiler`, seen in the dump). The compiler is no longer closed after that error.
- The vertex shader only passes its inputs on; `gpu_verts` unpacks them. Why the compiler gave up on the other is not known: every such error met before, in another port, was with vertex shaders.
- The shaders are compiled before the window is made (`vita_gpu_shaders`). If one ends in that error, the way it was compiled is noted in `ux0:data/ct/gpu.try`, the program starts itself again and tries the next of four; after the last the CPU draws. The log says how each went and the memory the compiler took.
- Compared again on the PC: 2,400 frames of the world map and a house, no pixel differs.

## 00.12

- **Why no shader compiled** (00.10, 00.11): `shark_compile_shader_extended` takes the source's length in the variable where it leaves the program's, and it was given 0: an empty source, "fatal internal error" whatever the options. The notes of 00.11 on the vertex shader are therefore moot; the plainer one stays.
- How often the game itself moves things, counted on the PC in frames of 60: characters in a house about 30, the world map's scroll while walking some 45 (its clouds included), its birds 60. So the DS shows 60 pictures a second, with characters at 30.

## 00.13

- 00.12 compiled every shader, then showed nothing more once a new game began: `end_frame` drops a GPU picture whose scene has changed (from the field to the name entry), and left before renewing `present_alone`, which `gpu_wanted` goes by, so every later picture was made by the GPU and dropped. After a drop the next one is the CPU's (`gpu_rest`), and the bottom screen is not taken for shown. The PC build now goes the same way; it did not, which hid this.
- A few of the GPU's pictures (1st, 30th, 200th, 1000th, each 5000th) are drawn by the CPU too and compared on the console: "gpu check" in the log, by kind of piece. Over 2% different: `gpu-got.bmp` and `gpu-want.bmp` are kept and the CPU draws from then on.

## 00.14

- The GPU's pictures were plain white on the console (00.12): the colour curve and the VRAM were `U8_R111` textures. GXM names a format's channels from alpha to red, so that one gives the byte as alpha and 1 in the others (vita2d's fonts use it so). `U8_RRRR` gives it in all four. The PC's test (OpenGL) has its own textures and could not see it.

## 00.15

- 00.14 on the console: the GPU's pictures are the CPU's to the pixel (seven comparisons). But where a room's layers are blended a picture took it some 44 ms ("ms a window frame"): the shader worked out map and tile for every pixel of every layer, 143 to 544 instructions (cgc). Now each set keeps up to 8 maps as pixels (`GpuSet.bgs`, 512 x 512 each, a palette index a byte), whose tiles are drawn on the display's thread as their map entry or their 16 KB of VRAM change (`gpu_textures`), and what is the same all over a piece comes as uniforms: 61 to 217 instructions, and a drawing for each run of alike pieces. More than 8 maps in a picture: the CPU draws it.
- The sprites' line for the GPU is packed with NEON; sprites are drawn a tile's row at a time (they were 5-10 ms a picture in battles), and what only HD art reads is no longer kept without it. EGG_RENDER_CHECK compares both ways ("sprites check").
- The rhythm: from 1 of 2 back to 1 of 1 after 2 s where a picture costs the threads under 9 ms, instead of up to 64 s after some vain tries.
- Log: "gpu: a picture is ... ms to hand over", with the drawings, the tiles renewed, and how long the GPU takes (waited for, one picture in 60).

## 00.16

- 00.15 did not start: the console's compiler refused shader 2 ("unexpected undeclared identifier 'color_at'", which cgc takes), an ordinary error, and `shark_end` after it faulted in `sceShaccCgReleaseCompiler` as after a fatal one. `color_at` and `bg_pixel` are macros now; after any failure the compiler is left alone, the log written at once with all its messages, and the next way tried in a new start, the CPU drawing if none does.

## 00.17

- 00.16 on the console: every shader compiled, all comparisons 0, a picture 3-4 ms of the GPU's (up to 11), and pictures shown at 60 where the threads keep up.
- A frame with a text box has its top screen in four bands as any other (it was one piece, 20 ms): the box's first line is the least of the bands', and the lines at the top it is on (`top_box_now`) are put together after (`band_box`).
- While only the map in the corner shows it, a bottom screen that changed is drawn for one picture of four ("waiting in" in the log); its half megabyte for the map is copied only when it is another.
- `ws_fill_margins` was 83% of a frame's start (callgrind): some thousand tiles of the room looked up through the game's memory each time. `room_look` reads the masks and the tileset's place once while it works.
- `box_waves_find` (10 ms where the HDMA sways a layer) is only asked when its answer is used, with the zoom out or the camera's glide.
- The GPU's copy of the VRAM counts changes by 512 bytes, not 16 KB: an animated tile renewed some 2,700 tiles a picture.
- Shaders left by earlier versions are removed once the present ones are there.

## 00.18

- 00.17 on the console: 82 of 142 five-second stretches at 55 pictures a second or more, the mean 50.8 (37.8 before). What is left is mostly where scenes change.
- A fade (master brightness, the same on every line) is the GPU's too: the tables from 5 bits to 8 that its colours go through take it in (`GpuSet.fade`); what the CPU draws of such a line is brightened as it is copied.
- The rhythm is looked at three times a second, not once: a scene's change left it at 1 of 2 for two seconds or more after.
- The resume point (25 ms on the game's thread, once a minute) waits for a dark screen, five minutes at most.
- The warp (45 ms a picture, whole on one thread): its sprites' columns were stretched with a division for each (the A9 has none) and whole `ObjLine`s copied; a table now, by lane, so it is drawn in four bands as well. Affine BGs look a tile up once for the pixels in a row on it ("affine check" compares 40 lines of random registers a frame). `MIi_CpuClear16` in C.
- Shaders live in ux0:data/ct/shaders/; those of 00.17 are moved there.
- Still slow, not understood: before the warp, some 12 ms of `framestart` with the room swayed by the HDMA (150 pieces a picture).

## 00.19

- 00.18 on the console: 92 of 130 five-second stretches at 55 pictures a second or more, the mean 54.4. The sound was stretched in some 50 of them, nearly all where a scene changes.
- The sound no longer goes by the game's pace. The DS has a processor for it; here the driver ran from the game's thread, so loading a room made too little sound. A "keeper" thread runs the driver's frames when under 40 ms are left to play, and the game's own next frames are left out once there are over 85 (`KEEP_LOW`, `KEEP_HIGH`, snd.c). Not for streams, the game's own movies. On a busy PC, the same three minutes: the output ran dry 49 times before, 3 with it. Log: "pieces made with the game late, N times none left". vita.ini: `keep_sound`.
- `MI_CpuFill8`, `MI_CpuCopy8`, `MI_UncompressLZ8` and `MI_UncompressLZ16` in C, for the loads (which functions matter: seen in HctrRB's egg-of-time-vita; the code is another). `EGG_CHECK_NATIVE`: 220,000 calls, 0 differ.
- Movies: `mods/cutscenes/<name>.mp4`, or the Steam copy's, play on SceAvPlayer (movie_hw.c, vita/movie.c), with an output port of their own for the sound. One it cannot play leaves the game's own. vita.ini: `movies`.
- `tools/hd_movies.py` makes them from the ROM's. The DS movies are 256x142 inside black bars, 16:9, at 15 pictures a second, in YCoCg.

## 00.20

- 00.19 on the console: the sound ran dry twice, both as it started, and never again in four minutes; 36 of 51 five-second stretches at 55 pictures a second or more, the mean 54.2.
- A portal standing open in a room was 30 pictures a second: `window_margins` fitted lines to its circle, 12 ms a frame, always with the same result. What it finds for the last four sets of window lines is kept, and `fit_edge` counts its points four at a time and stops when a line cannot win. On the PC, 0.40 ms to 0.07, as without the portal.
- The warp's tunnel is drawn by the GPU too: its BG3 is a turned one (mode 1), which none of the pieces took. Its line is worked out as places in the palette, into the last place of `bgs` (`gpu_flat_line`); its 128 x 128 map is made one picture first, so a pixel is one look. The sprites are stretched to the wide picture with NEON (stretch.h).
- Log: "late in", the game's last returns when the sound's keeper finds it late: where the time of a scene change goes.
- Checked on the PC from two of the user's save states (portal, tunnel, forest, a battle): 5,700 frames, 0 differ.

## 00.21

- 00.20 on the console: both portals at 60.
- The MP4 movies did not play: the player got no memory for its pictures (2.3 MB). SDL takes all the video memory as it starts, and the main memory in one piece refused the way it was asked. SDL now leaves 16 MB (patches/sdl-vitagxm.patch), it is asked for in four ways, each logged, and its pictures are copied by the DMA controller (`sceDmacMemcpy`), as the processor reads video memory very slowly.
- The LCD (DS) filter was black: its grid, one pixel's worth tiled over the screen, is 65,000 pieces a frame, over the 2 MB SDL has for corners ("POOL OVERFLOW"). The texture holds as many as fit in 256 pixels now.
- "late in" said what a new room waits for: above all the SDK's search of a file by its path, that asks itself for each entry of each folder. `rt_sdk_find_path` does the same on the folders' table in RAM; `rt_sdk_unpack_overlay`, the overlays' unpacking. `EGG_CHECK_NATIVE`: 0 differ.

## 00.22

- 00.21 on the console: the opening movie played whole, 2,345 pictures of 2,345, its sound waited for 17 ms in all. The player takes 2.3 MB for its pictures and 14 MB for the decoder at 960x544. No file search among the "late in" places any more.
- The Steam copy's files are looked for in `ux0:data/ct/resources/` first, then loose beside the ROM.
- SDL leaves 40 MB of video memory, not 16, for its 1080p movies; `tools/steam_movies.py` brings them down to 960x544.

## 00.23

- All of the Steam version's files are used. Its music and sounds need FFmpeg, built for the Vita with sound alone (scripts/ffmpeg.sh). The compiler makes an enum as narrow as it can, and FFmpeg writes ints into its options that are enums: it, and the two files that read its structures, are compiled with `-fno-short-enums`.
- An effect's file is opened on the thread that mixes, not the driver's: 0.25 ms on a PC. The 417 effects stay in memory (33 MB), and up to three tracks (24 MB with the one being unpacked, 30 for the longest). Measuring how loud the DS plays each effect takes a console a minute or more: kept in resources/levels.dat.
- Rooms with the Steam version's wider maps are the GPU's as well: only the columns past the room's own are the processor's (`gpu_edge`).
- In Spanish, everything was drawn by one thread, and without fonts on the console some lines would have stayed in English: the letters the DS lacks were made from TrueType fonts, as HD art, which neither the GPU nor the bands draw. The European ROM has every accented letter; what is missing for the European languages is a dozen signs (`…`, `;`), drawn now in the game's style (`signs`, gfx_font.c).
- The ROM is read as far as it is used, 84 MB of 128. The rest is 0xFF.
- The European and the American game are the same program but for the order of 18 of the console's system calls at its start: one's code plays the other's ROM (`stub_here`, rt_dispatch.c). Tried with a ROM made from the European one with the American order; there was no American dump to try. "rom: ... functions differ" in the log says whether it is so (2 always do: they are changed as the game runs).
- scripts/build.sh takes any of the three ROMs. The addresses this port adds to overrides.txt are the same in the Japanese game (config/regions/YQUJ).
- PC: a new game in Spanish with everything of the Steam copy, 8,100 frames, 0 differ, 72% of their pixels the GPU's.
- Log: "memory ...", what the program uses and what is left, at the start and once the effects and the longest track are in.
- scripts/build.sh was run from nothing on the European ROM, 50 minutes on two cores. VitaSDK's package of vitaShaRK is too old (no `shark_init_simple`): it is built from source.

## 00.24

- **00.23 crashed at the first music of the Steam version**, once the opening ended: a data abort in the thread "sound", `ff_vector_fmul_window_neon`. FFmpeg's HCA decoder gives that function a table, `window`, which nothing puts at a multiple of 16, and the NEON code says it is (`vld1.32 {d4-d5}, [r3 :128]!`). scripts/ffmpeg.sh aligns it. A PC cannot show it. The same FFmpeg for ARM Linux, in qemu-arm, does: with the table displaced it ends in the same place, and with the change it decodes the 85 tracks, the 417 effects and OGG, Opus, FLAC, MP3, WAV and M4A, each as loud as the PC's.
- With real dumps: the American ROM differs from the European in the 18 stubs, 8 calls to them, and a word of ov013 that seems the wireless play's identifier. With the European's code, a new game, 8,100 frames, 0 differ. The Japanese one with its own code, 3,600 frames, 0 differ.
- A VPK can hold two programs, eboot.bin and other.bin, for the two kinds of ROM: each looks at the ROM's code as it starts, and goes to the other if it is that one's (`vita_right_program`). Both in one program would take 20 MB more of memory.
- tools/steam: a program that takes from the Steam copy what the port uses. The movies, 960x544, are `resources/NNN.mp4`. The smaller resources.bin gives the same texts, music and sounds (the checks EGG_STEAMTEXT_CHECK and EGG_STEAMMUSIC_CHECK).
- Memory on the console (00.23): 89 MB in use at the start, 47 MB left outside the heap.

## 00.25

- **Rooms with the Steam version's wider maps ran at 30 pictures a second** on the console: 27 ms a picture against 7 elsewhere. The columns beside the room, some 30% of the picture, were the processor's, a pixel at a time, and mixed the slow way. They are the GPU's now: the Steam map of each BG has a place in the texture of the maps, in the world's columns and rows, drawn a tile at a time as they change (`gpu_steam_tiles`), and the pieces beside the room say so (`gpu_steam_line`). A layer that goes on beside the room as its reflection (the shade in Crono's house) uses the turned BG's place. In Crono's house the GPU has 85-94% of the picture's pixels, from 72.
- Where the processor still draws them (a text box's lines, layers that slide apart), by tiles (`steam_line_tiles`) and with the fast mixer. EGG_STEAM_TILES=0 is the old way.
- PC, with the Steam copy: drawing in Crono's house takes 0.47 of what it took. A new game in English, 8,100 frames, and in Spanish, 6,000; the portal, forest and battle, 12,300: 0 differ.

## 00.26

- 00.25 on the console: the rooms with wider maps at 60, but down to 30 while somebody speaks. A text box's lines were still the processor's, whole: 45 to 65 lines of 192, 13-16 ms a picture. They are the GPU's now (`gpu_box`): on the screen the box's maps, beside it the room's as the frame started, with its windows and blending (`bases`, by left, screen and right in `gpu_mix`; `frame_win_seg`).
- With the box's two maps, a room with the Steam version's has nine, over the eight places of the maps' texture, and the set was "dropped": the CPU drew the next two seconds. Sixteen places, in two rows of eight (`GPU_AT`); 8 MB more.
- The side columns are only looked at until what they are looked at for is known (`sides_known`).
- The rhythm went down to one picture in two after four late in a third of a second, as while a tune is read, and came back only for pictures of 13 ms or less. Now two thirds of a second in a row, or half of them late; and back up to 15.5 ms, as the game's thread ends a picture when it has time to.
- **After a change of the Steam language in the game, it stuttered until the program was closed.** The old text's blocks are kept while anything points into them, and every half second main RAM was gone through once a block to see: some 200 ms on the console. Now a piece of 32 KB a frame, a pass every few seconds (`retired_look`), the whole look only for a block that seems free.
- Each step through the languages read one in and rewrote the text, 2 to 5 s each. It is done once the option has stayed for 0.9 s (`LANGUAGE_WAIT_MS`).
- Log: "gpu: and pixels" and "a frame's lines left to the CPU, by cause" (the numbers in `gpu_line_plain`).
- PC, with the Steam copy: a new game with its talks, 10,800 frames, and two of the user's save states, 12,600: 0 differ, 92-96% of the pixels the GPU's, none dropped. A change of language with others passed by on the way (EGG_LANG_TEST): one change, and the old blocks freed.

## 00.27

- 00.26 on the console: 76 stretches of 120 at 55 pictures a second or more, one in the rhythm of one of two outside loads, and languages changed in the game without the stutter.
- **After two changes of the Steam language, the characters' names were a row of one letter.** Their letters are looked up through a reader (main 0x0207090c) that keeps the place where the file first was. That block waited on the one that replaced it; at the second change this one was replaced too, no buffer held it, and the first was freed with the reader still in it. A block now waits on the newest (`retire`), and is not written over if its bytes match again (`is_retired`).
- With that alone the old blocks added up: 23 after eight changes, in a heap of 256 KB. What kept them were words of other data that look like a place inside them. Only a reader's start, the block's own first byte, counts now.
- PC: nine changes between Spanish, French and English before the first talk and during it: the names right, one old block kept.

## 01.00

- 00.27 on the console, languages changed four times: the names right, at most two old blocks kept, one stretch of a hundred in the rhythm of one of two.
- The first release: 00.27 with another number.
