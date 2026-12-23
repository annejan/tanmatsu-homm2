// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// fheroes2 on the Tanmatsu: what main/ and the port files share.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FH_SD_MOUNT "/sd"
/// The game's folder as the player sees it on the card.
#define FH_FOLDER   "/fheroes2"
#define FH_GAME_DIR FH_SD_MOUNT FH_FOLDER

/// The speaker volume at start, 0 to 100.
#define FH_START_VOLUME 100

/// Shows a message, waits for a key and goes back to the launcher.
typedef void (*fh_fatal_fn)(const char* message);

/// Start the game on a task of its own. Returns at once.
void fh_tanmatsu_start(fh_fatal_fn fatal);

/// Time spent mixing and decoding music since the last call, in microseconds.
void fh_audio_take_stats(uint32_t* mix_us, uint32_t* decode_us);

/// Stop the sound, before a restart to the launcher.
void fh_audio_shutdown(void);

#ifdef __cplusplus
}
#endif
