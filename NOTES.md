# NOTES: Heroes of Might and Magic II (fheroes2) on the Tanmatsu

## The human's answers
- 2026-12-23: gave the path of the GOG installer
  `~/Downloads/setup_heroes_of_might_and_magic_2_gold_1.01_(2.1)_(33438).exe` in the empty
  `tanmatsu-homm2`; "Good going" during the fit check. No other instruction yet.

- 2026-12-23: "card is in SD": the card was in this PC's reader. `/fheroes2` copied onto it (210 files,
  175 MB, checksums verified), unmounted; the human put it back in the badge (seen with `fs_list`).

- 2026-12-23, build 5: "I was playing game :-)" and "didn't hear any audi[o]". Before that, after four
  installs that crashed at start: "perhaps you should throw less shit at the tanmatsu and look at the
  previous ports and why they did start"; then "you did go further than earlier builds".
- 2026-12-23: "you can take off the C64" "and the N&N": both deleted from AppFS.

- 2026-12-23, build 5: "all looks good, the bars on side of intro are white, then they turn sand, mud ..
  brown textured .. the white is a bit much .. other than that .. perfect".

- 2026-12-23, build 6: "playing sounds and looks great".

- 2026-12-23: "just publish it"; "i'm away from computer .. you finish PR"; "game is tested no need for
  final test or whatever". So: repository public, tag v0.1.0, pull request 346 opened and merged, no start
  of the CI binary on the badge.

## Questions for the human (open)
- Not played yet: a fought battle, the castle screen, the power button.

## Decisions
- Engine: ihhub/fheroes2 89bd46b (1.1.18 + 37), an unchanged submodule at `components/fheroes2/fheroes2`.
  It is the only source for the game. GPL-2.0-or-later (header of every file); libsmacker LGPL-2.1-or-later.
- Licence: GPL-2.0-or-later like fheroes2, with REUSE. No GPL-3.0 file goes in: the SDL 2 layer is
  tanmatsu-fallout's (`fallout_port/port/sdl2_*.c`, `usb_mouse.c`, MIT, 03ccd73), the kit is MIT/BSD,
  the mixer and the glue are new. (For an hour on 2026-12-23 the plan was GPL-3.0-or-later with
  tanmatsu-keen's files; dropped.) SDL 2.32.10 is a submodule for its headers only (Zlib);
  zlib 1.2.13 (Zlib) and stb (stb_vorbis, MIT OR Unlicense) are submodules too.
- Scaffold: tanmatsu-julius 60906bb (committed state only; itself from tanmatsu-dethrace e25862f).
  Kit: annejan/tanmatsu-port-kit 2dd8dd4.
- Slug `com.annejan.fheroes2`, release macro `FH2_RELEASE`, port file prefix `fh_`.
- Data: GOG Gold (with The Price of Loyalty), extracted with innoextract: `DATA/HEROES2.AGG` 43.4 MB,
  `HEROES2X.AGG` 2.6 MB, `*.SMK`, `MAPS/` 31 MB, `MUSIC/homm2_NN.ogg` 42 files (44.1 kHz stereo), 57 MB.
- Data folder on the card: `/sd/fheroes2` with `data/`, `maps/`, `music/`; fheroes2's own
  `files/data/resurrection.h2d` from the repository goes there too.
- NVS: never erase. Volume starts at 60.
- Audio (reader report `2-audio.md`): `src/engine/audio.cpp` is left out and `port/` implements `audio.h`
  (17 functions) on our own mixer: 32 channels, mono 22050 Hz 8-bit effects plus the SMK track formats,
  angle and distance panning. Music is the GOG OGG set through stb_vorbis; the names match the engine's
  `DOS_VERSION` scheme (`mus.cpp:120-126`). No MIDI. The mixer is new (`port/fh_audio.cpp`), on
  `tpk_audio` (BSD-2-Clause); a task of its own decodes the music into a ring.
  Not measured: Vorbis decode cost at 44.1 kHz. Fallback: re-encode to 22050 Hz.

- Video (reader report `1-video.md`): upstream `src/engine/screen.cpp` stays in the build; it has no hook for
  a custom engine (`Display::Display()` hard-codes `RenderEngine::create()`, `screen.cpp:1457-1459`). `port/sdl2_video.c` gives it an ACCELERATED driver with `SDL_PIXELFORMAT_INDEX8`
  (`:1252`), so the engine links our 8-bit surface (`:1374`). `SDL_UpdateTexture` only marks the dirty area
  (it passes the surface base, `:1158`); `SDL_RenderPresent` converts that area to RGB565 for `tpk_display`.
  `SDL_SetPaletteColors` must present too: no `render()` follows a cycling palette update (`:1583-1588`).
  The window needs `SDL_WINDOW_MOUSE_FOCUS` (`:1355`) and stored fullscreen flags (assert `:1444`).
- Resolution: 800x480, one display mode; `FilterResolutions` (`:116-195`) then gives 800x480 and 640x480.
  Read, not run. Software cursor: `cursor soft rendering = on` (`settings.cpp:355`).
  `port/fh_tanmatsu.cpp` writes a first `fheroes2.cfg` with both, and `first time game run = off`.
  Two RGB565 pictures, each with its own stale rectangle; the CPU converts only that part.
- System (reader report `3-system.md`): `System::GetCaseInsensitivePath` starts with `opendir("/")`
  (`system.cpp:454-518`) and ESP-IDF's VFS has no root folder: `--wrap=opendir` opens `/sd` for "/": the
  engine then opens each next part by name (`:480-490`) and never lists the root.
  Root: `-DFHEROES2_DATA=/sd/fheroes2`, `APPDATA=/sd`, argv[0] `/sd/fheroes2/fheroes2`
  (`settings.cpp:650-714`). The shim also needs `SDL_GetPrefPath` and `SDL_free`.
  Must exist: `data/heroes2.agg`, `files/data/resurrection.h2d` (from upstream, same version), `maps/*.mp2`.
  RTTI on (24 `dynamic_cast`). C++ exceptions off: see "Code size" below.
  No `-D_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY`: it breaks `std::filesystem` (build 4). Game task: 256 KB PSRAM stack, core 0.
  Threads: two `AsyncManager` workers only; `esp_pthread_set_cfg` before they start.
  `first time game run = off` in `fheroes2.cfg` skips the first-run dialogs; films are skipped when absent.
- Input: the events file of tanmatsu-fallout, changed to a pointer with a place in the picture
  (`SDL_MOUSEMOTION` with x and y): arrows move it, left and right space are the mouse buttons, Fn + arrows
  are the arrow keys, USB mouse. Hotkey names come from `SDL_GetKeyName` and must be unique.
- Plan B for video: `-DTARGET_PS_VITA` on `screen.cpp` with a fake `vita2d.h`.

- Code size (reader report `5-size.md`, then the real build): with everything in, the app was 3,846,160 B,
  569 KB over the 3,276,800 limit. Exception tables and unwind code were 630 KB of the engine. Now:
  - No C++ exceptions. `port/fh_noexcept.h` goes in front of every engine file: `throw X` becomes a call of
    `fh_thrown(text)` (error screen, or the launcher for the quit throw), `try` a plain block, `catch` a
    block that never runs. The engine throws only to quit and for fatal data errors. Three files are built
    from changed copies (`fh_patch()` in `components/fheroes2/CMakeLists.txt`): `std::stoi` in two dialogs
    becomes `strtoll` (it throws on an empty text), and one `throw;`.
  - `port/fh_tanmatsu.cpp` has upstream's `main()` sequence, without the catch blocks; `fheroes2.cpp` is out.
  - No map editor (`src/fheroes2/editor`, 300 KB): `port/fh_stubs.cpp` sends its menu modes to the main menu.
    The main menu has no Editor button (a changed copy of `game_mainmenu.cpp`); not seen on the badge yet.
  - `-DNDEBUG` for the engine, as upstream's release build.
  Result: 2,777,680 B, 499 KB free. An overlay on the card is not needed.
- Memory (reader report `4-memory.md`): 84 % of the heap is the sprite cache in `game_assets.cpp`: a whole
  ICN is decoded at 2 bytes a pixel on first use and never freed. Host, 64-bit: map 22.0 MB, castle 23.5,
  hero screen 26.9, battle start 31.4, battle end 36.8. A 32-bit build saves only 0.9 MB.
  `port/fh_assets_trim.inc` goes into a changed copy of `game_assets.cpp`: at four changes of screen
  (`port/fh_memory.cpp`, `-Wl,--wrap` of `Game::StartGame`, `Battle::Loader`, `Castle::OpenDialog`,
  `Heroes::OpenDialog`) the oldest ICN files of 64 KB and more give their pixels back until 12 MB (battle)
  or 6 MB (other) of PSRAM is free. A freed ICN keeps its Sprite objects, so a kept reference shows an empty
  picture, not freed memory; `loadICN()` fills the same objects at the next `getImage()`.
  Not freed: pictures the engine draws itself (4.6 MB on the map), ones with text, `ADVBTNS`/`ADVEBTNS`
  (`Interface::ControlPanel` keeps references), tiles (1.8 MB).
  Host test (same patch, x86-64, every point frees everything it may): game start freed 6.4 MB, hero screen
  closed 8.3 MB, castle closed 4.6 MB, battle start 3.5 MB, battle end 2.0 MB; every screen drew complete
  afterwards (map, hero, castle, quick battle result). `tools/host/trimpatch.py`. A fought battle and
  the AI turn were not tested.
  Not done yet: MINIMON copies (1.5 MB), the WAV cache, a trim point inside a long battle.
  `rgbToId` (262 KB of .bss, `image.cpp`) is in PSRAM (`linker.lf`; checked in the map).

- Review before the first boot (one reader, port against engine), fixed in the same build:
  `esp_pthread_set_cfg` is kept per task, so it must run in the game task (else the music worker gets 3 KB);
  `SDL_SetPaletteColors` presents (the cursor is in the surface only then); `scroll speed = 2` in the first
  cfg (a missing key reads as 0: no scrolling); the second power press goes through the leave task;
  `Mixer::isPlaying(-1)` means any channel; `std::cerr` goes to ESP_LOG; `CONFIG_FREERTOS_HZ=1000` (the
  engine sleeps 1 ms per event round); stall limit 120 s; `SPIRAM_MALLOC_ALWAYSINTERNAL=64`.
  Only one `AsyncManager` worker exists in this build (music), not two.

## Fit check (host, 2026-12-23)
- Code: native x86-64 MinSizeRel, everything in: text 3,564,980, data 7,140, bss 296,368. The app limit is
  3200 K with ESP-IDF and the platform in it: needs cuts (editor is 14 k lines) or an overlay.
- Heap, counted only for allocations made by the game binary's own code (LD_PRELOAD counter, 64-bit host):
  intro 4.8 MB, main menu 3.8 MB, game set-up 9.3 MB, small map "Alteris" loaded 22.1 MB.
  RSS and whole-process heap are useless on the host: SDL3 and X11 allocate about 40 MB of their own.
- heaptrack and valgrind massif write nothing in this sandbox.

## Badge protocol
- `badge_claim` with `sd_folders: ["/sd/fheroes2"]`, `appfs_install`, `badge_release`. The claim queues.
- Sessions that share the badge (broker session "Tanmatsu", 2026-12-23): tanmatsu-julius (Caesar III),
  tanmatsu-mor (Master of Orion), Fold and Shatter (`~/Projects/one-take-badge`), this one.
- AppFS is full: `appfs_list` before an install; another session's app goes only on the human's word.

## Builds
| # | Commit | What changed | Result |
|---|---|---|---|
| 1 | 9d5ed7f | First install. | Back to the launcher before the first log line: `assert` in `esp_ipc_init` (the task `ipc1` could not be made). |
| 2 | (not committed) | `SPIRAM_MALLOC_ALWAYSINTERNAL` back to 512: a wrong guess. | The same assert. |
| 3 | (not committed) | A probe around `xTaskCreatePinnedToCore`. | After `ipc0` was made, every heap read 0 bytes free: the heap's own data was overwritten. Cause: 2896 bytes of thread-local data (`thread_local std::random_device` in `rand.cpp` is 2500), which ESP-IDF copies onto each new task's stack, also the 1 KB system tasks. |
| 4 | (not committed) | `rand.cpp` built from a copy with a `static` random device: 384 bytes of thread-local data. | Boots: SD log, first cfg written, "fheroes2 engine, version: 1.1.18". Then `Load access fault` in `fh-game`: `directory_iterator::operator++` frees its `shared_ptr`, `pthread_mutex_destroy` on a bad mutex. Cause: `-D_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY` (port-game `toolchain.md:139` says so). |
| 5 | c14a095 | Without `_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY`. | Runs. First picture after 4.2 s with 28.2 MB PSRAM free. Intro film 15 pictures/s; menu 40 presents/s, 4.6 ms conversion each (30 % of the picture), 8 ms at 57 %. Music decode 240-400 ms a second. Menu: 16.5 MB free. "game start" had 14.3 MB free, so nothing was trimmed; map loaded: 4.1-4.5 MB free. Internal RAM 36.7 K free, stable. USB mouse works. The game loop returned 22 s after the game start ("The game ended"), cause not known yet: ask the human. The first start of this build reported a crash record (assert on core 1 in IDLE1): probably another kit app's, see the lessons. |
| 6 | | The game start frees every freeable ICN, whatever is free. Speaker volume 100 at start (was 60: the human heard nothing in build 5; the BSP's scale is decibels and the kit's default is 100). | The bars beside a film are the darkest colour of each palette (they were white in the intro: upstream's search for the darkest colour always gives colour 0). | 637b23f. Runs. Game start: sprites gave back 6554 K, 23.0 MB free; map loaded: 13.2 MB free (build 5: 4.4). The microphone hears 8 to 16 dB more than the silent room. The human: "playing sounds and looks great". Hero screen closed twice: 8.3 and 8.1 MB free, lowest 7.9 MB in 80 s of play; no trim needed. The human quit from the game's menu: "The game ended", launcher. Not tested: a fought battle, the power button. |
| 7 | | No Editor button in the main menu. | Built (2,786,256 B), not installed. |
| 0.1.0 | 2185506 | The release build from GitHub Actions (2,623,568 B), tag v0.1.0. In the app repository: Nicolai-Electronics/app-repository pull request 346, merged as cb46bef. | Not installed on the badge (the human: no final test needed). The badge still holds build 6. |
| 8 | | Port kit 8a93df8: a crash record carries the app's identity, so this app drops another app's record (the build 5 report). No other change. | Built, not installed, not pushed. For the next version. |

## Lessons for the skill
- An engine that throws only to quit and for fatal errors builds without C++ exceptions from outside:
  a force-included header with `#define throw ::Thrower() =`, `#define try if (true)`,
  `#define catch(X) if (false)`, after `#include <bits/stdc++.h>` so the library's headers are read first.
  Saved 630 KB of 3.8 MB (fheroes2). Source: `components/fheroes2/port/fh_noexcept.h`. Badge: no (links;
  not run yet). Belongs: scaffold/size-and-make.md.
- `-Wl,--wrap` of a C++ function, with the right ABI and no `extern "C"` tricks: declare the real and the
  wrapping function with `__asm__("__real_<mangled>")` and `__asm__("__wrap_<mangled>")`; a member function
  takes `this` as its first argument. `int32_t` is `l` in riscv32 names and `i` on x86-64.
  Source: `components/fheroes2/port/fh_memory.cpp`. Badge: no. Belongs: scaffold/patching.md.
- `esp_pthread_set_cfg()` is stored for the calling task only (ESP-IDF 6.0.2 `components/pthread/pthread.c:169-179`):
  set it in the task that creates the `std::thread`, not in `app_main`. Source: `port/fh_tanmatsu.cpp`,
  `gameTask()`. Badge: no (read). Belongs: scaffold/toolchain.md.
- All thread-local data of the app is copied onto the stack of every new task (ESP-IDF, RISC-V), also the
  1 KB `ipc` tasks that a constructor makes before `app_main`. 2896 bytes of it (`thread_local
  std::random_device` is 2500) overwrote the heap: `assert` in `esp_ipc_init`, no log line, back to the
  launcher. Check `readelf -S app.elf | grep -E 'tdata|tbss'` after the first link; keep it under a few
  hundred bytes. Source: `components/fheroes2/CMakeLists.txt`, the `engine/rand.cpp` patch. Badge: yes
  (builds 1 to 4). Belongs: scaffold/toolchain.md, next to the `thread_local` entry; symptoms/2-boot-loop.md.
- `-D_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY` with `std::filesystem::directory_iterator` crashes at the first
  folder listing: `Load access fault` in `xQueueSemaphoreTake` from `pthread_mutex_destroy` from
  `_Sp_counted_ptr_inplace<std::filesystem::_Dir>`. toolchain.md:139 predicted it from the headers; now seen.
  Badge: yes (build 4). Belongs: scaffold/toolchain.md:139 ("on the badge").
- To read an app's first console lines: start a read loop on the P4's tty before `app_start`; the tty goes
  away and comes back at the start, and `console_read` after the start misses the boot. Source: this port,
  builds 1 to 4; `tools/p4capture.py`. Badge: yes. Belongs: tanmatsu skill, references/serial.md.
- `tpk_crashlog` keeps its record in RTC memory without the app's identity (`src/tpk_crashlog.c`,
  `RTC_NOINIT_ATTR crash_record_t record`). On a shared badge an app reports the crash of another kit app
  that ran before it: build 5's first start reported an assert on core 1 in `IDLE1` that no run of this app
  made (the Master of Orion session had its first boot in between; my reading, not proved). The record
  should hold the ELF's SHA-256 prefix and be dropped when it is another app's. Source: this port, build 5.
  Badge: yes. Belongs: tanmatsu-port-kit `tpk_crashlog`; diagnostics.md; shared-badge.md.
- fheroes2 at 800x480: the film player's bars are colour 0 of the film's palette (upstream's "darkest
  colour" search compares the wrong way, `game_video.cpp:212`). A PC redraws only the film's rectangle; a
  shim that converts the whole picture on a palette change shows white bars. Source:
  `components/fheroes2/CMakeLists.txt`, the `game_video.cpp` patch. Badge: yes (build 5 seen, build 6 fixed
  as built; the human has not confirmed the bars). Belongs: symptoms/5-picture.md.
- On a host with sdl2-compat, whole-process heap of an SDL2 game is about 40 MB too high (SDL3, X11): count
  only allocations whose near callers are in the game binary. Source: `tools/host/gamemalloc.c`, this port's
  fit check. Badge: no. Belongs: choosing.md, "Build natively first", step 4.
