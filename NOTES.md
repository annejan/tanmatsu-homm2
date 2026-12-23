# NOTES: Heroes of Might and Magic II (fheroes2) on the Tanmatsu

## The human's answers
- 2026-12-23: gave the path of the GOG installer
  `~/Downloads/setup_heroes_of_might_and_magic_2_gold_1.01_(2.1)_(33438).exe` in the empty
  `tanmatsu-homm2`; "Good going" during the fit check. No other instruction yet.

## Questions for the human (open)
- Is the badge free, and which sessions share it? (tanmatsu-julius started the same day.)
- Can the SD card go in a card reader? The data is about 135 MB (DATA 50, MAPS 31, MUSIC 57).

## Decisions
- Engine: ihhub/fheroes2 89bd46b (1.1.18 + 37), an unchanged submodule at `components/fheroes2/fheroes2`.
  It is the only source for the game. GPL-2.0-or-later (header of every file); libsmacker LGPL-2.1-or-later.
- Licence of the port: GPL-2.0-or-later, with REUSE.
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
  `DOS_VERSION` scheme (`mus.cpp:120-126`). No MIDI. Mixer from tanmatsu-themehospital `thsdl_mixer.c` (MIT)
  and `tpk_audio` (BSD-2-Clause): no GPL-3.0 sibling file, so the app stays GPL-2.0-or-later.
  Not measured: Vorbis decode cost at 44.1 kHz. Fallback: re-encode to 22050 Hz.

## Fit check (host, 2026-12-23)
- Code: native x86-64 MinSizeRel, everything in: text 3,564,980, data 7,140, bss 296,368. The app limit is
  3200 K with ESP-IDF and the platform in it: needs cuts (editor is 14 k lines) or an overlay.
- Heap, counted only for allocations made by the game binary's own code (LD_PRELOAD counter, 64-bit host):
  intro 4.8 MB, main menu 3.8 MB, game set-up 9.3 MB, small map "Alteris" loaded 22.1 MB.
  RSS and whole-process heap are useless on the host: SDL3 and X11 allocate about 40 MB of their own.
- heaptrack and valgrind massif write nothing in this sandbox.

## Badge protocol
- `badge_claim` with `sd_folders: ["fheroes2"]`, `appfs_install`, `badge_release`. Ask before each.

## Builds
| # | Commit | What changed | Result |
|---|---|---|---|

## Lessons for the skill
- On a host with sdl2-compat, whole-process heap of an SDL2 game is about 40 MB too high (SDL3, X11): count
  only allocations whose near callers are in the game binary. Source: scratchpad `tools/gm.c`, this port's
  fit check. Badge: no. Belongs: choosing.md, "Build natively first", step 4.
