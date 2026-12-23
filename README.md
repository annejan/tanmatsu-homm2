# Heroes of Might and Magic II for Tanmatsu

[fheroes2](https://github.com/ihhub/fheroes2), the free engine for Heroes of
Might and Magic II, on the [Tanmatsu](https://tanmatsu.cloud) badge
(ESP32-P4, 800x480, no GPU).

In the Tanmatsu app repository as "Heroes of Might and Magic II"
(`com.annejan.fheroes2`).

**Status (0.1.0):** it plays on the badge with picture, sound, music and
a USB mouse: the intro film, the menus, a standard game on a map, the hero
screen, and the way back to the launcher from the game's own Quit. The menu
shows about 40 pictures a second. Not tested yet: a fought battle, the
castle screen, saves, campaigns, the power button, long games on the
largest maps. The badge has 28 MB for a game that takes more on a PC:
see "What is different".

You need your own copy of the game. The app and this repository contain no
game data.

## Game data

Make a folder `fheroes2` on the SD card and copy into it, from an installed
or extracted copy of the game (the GOG edition works; `innoextract` opens
its installer):

| On the card | From the game | Size |
|---|---|---|
| `/sd/fheroes2/data/` | `DATA/` (`HEROES2.AGG`, and `HEROES2X.AGG` for The Price of Loyalty) | 50 MB |
| `/sd/fheroes2/maps/` | `MAPS/` | 31 MB |
| `/sd/fheroes2/music/` | `MUSIC/` (`homm2_01.ogg` ...), optional | 57 MB |
| `/sd/fheroes2/files/data/resurrection.h2d` | fheroes2: [`files/data/resurrection.h2d`](https://github.com/ihhub/fheroes2/raw/89bd46b/files/data/resurrection.h2d) of commit 89bd46b | 0.1 MB |

Tested with the GOG edition "Heroes of Might and Magic 2 Gold" 1.01. Without
the files the app says which one it misses and goes back to the launcher.
Saves, settings and, in a debug build, the log (`fheroes2-log.txt`) go into
the same folder.

## Keys

| Key | Does |
|---|---|
| Arrows | move the pointer (faster while held) |
| Left space bar | left mouse button |
| Right space bar | right mouse button |
| Middle space bar | Space |
| Fn + arrows | arrow keys (scroll the map) |
| Fn + F1 ... F6 | F7 ... F12 |
| Fn + Backspace | Delete |
| Fn + F | pictures per second |
| Volume keys | volume |
| Power button | leave the game (twice: at once) |

A USB mouse on the USB-A port works too. The other keys are the engine's
own hotkeys.

## What is different from fheroes2 on a PC

- No map editor: the app has no room for it (3200 KB is the limit for an app).
- No MIDI music: music plays from the OGG files in `music/`.
- Pictures that were not shown for a while are read from the card again:
  the engine's picture cache has a limit here, because the badge has 28 MB.

## Build

```
git clone --recursive <this repository>
make build DEVICE=tanmatsu
make install DEVICE=tanmatsu   # over badgelink, with the launcher running
```

ESP-IDF v6.0.2. `RELEASE=1` builds without log and console. The engine is an
unchanged submodule; the build changes seven of its files in copies (`components/fheroes2/CMakeLists.txt` says what and
why). `NOTES.md` has the decisions and the measurements.

## Licence

GPL-2.0-or-later, like fheroes2. `LICENSE` lists the parts.

Heroes of Might and Magic is a trademark of Ubisoft Entertainment. This port
is not made, endorsed or supported by Ubisoft or by the fheroes2 team.
