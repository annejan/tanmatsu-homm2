// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Room for the next screen. The engine's sprite cache only grows
// (port/fh_assets_trim.inc), so at each change of screen this file asks it
// to give back the oldest pictures until enough PSRAM is free. The linker
// leads the engine's calls of four functions through here
// (-Wl,--wrap, ../CMakeLists.txt): the start of a game, a battle, the
// castle screen and the hero screen.
//
// The names are the ones the compiler gives these functions. After a
// submodule update that changes an argument list, the link fails with an
// undefined __real_ name: take the new name from
//   riscv32-esp-elf-nm build/tanmatsu/application.elf | grep OpenDialog

#include "battle.h"
#include "castle.h"
#include "game.h"
#include "game_language.h"
#include "game_mode.h"
#include "heroes.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

extern "C" size_t fh_assets_trim( size_t wanted );

namespace
{
    const char * TAG = "fh-memory";

    // A battle decodes about 10 MB of creatures, spells and backgrounds
    // (4.4 MB at its start, the rest while it runs: measured on a PC).
    constexpr size_t roomForBattle = 12 * 1024 * 1024;
    // The castle and hero screens: 1.5 MB and 3.4 MB.
    constexpr size_t roomForScreen = 6 * 1024 * 1024;

    void makeRoom( const char * where, const size_t room )
    {
        const size_t freeBefore = heap_caps_get_free_size( MALLOC_CAP_SPIRAM );
        if ( freeBefore >= room ) {
            ESP_LOGI( TAG, "%s: PSRAM %u K free", where, (unsigned)( freeBefore / 1024 ) );
            return;
        }
        const int64_t start = esp_timer_get_time();
        const size_t freed = fh_assets_trim( room - freeBefore );
        ESP_LOGI( TAG, "%s: PSRAM %u K free, wanted %u K: sprites gave back %u K in %d ms, now %u K free, largest block %u K", where, (unsigned)( freeBefore / 1024 ),
                  (unsigned)( room / 1024 ), (unsigned)( freed / 1024 ), (int)( ( esp_timer_get_time() - start ) / 1000 ),
                  (unsigned)( heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) / 1024 ), (unsigned)( heap_caps_get_largest_free_block( MALLOC_CAP_SPIRAM ) / 1024 ) );
    }
}

// The engine's functions, under the names the linker gives them now.
fheroes2::GameMode realStartGame() __asm__( "__real__ZN4Game9StartGameEv" );
Battle::Result realBattleLoader( Army & attackingArmy, Army & defendingArmy, const int32_t tileIndex ) __asm__( "__real__ZN6Battle6LoaderER4ArmyS1_l" );
Castle::CastleDialogReturnValue realCastleDialog( Castle * castle, const bool openConstructionWindow, const bool openMageGuildWindow, const bool fade,
                                                  const bool renderBackgroundDialog ) __asm__( "__real__ZN6Castle10OpenDialogEbbbb" );
int realHeroDialog( Heroes * hero, const bool readonly, const bool fade, const bool disableDismiss, const bool disableSwitch, const bool renderBackgroundDialog,
                    const bool isEditor, const fheroes2::SupportedLanguage language ) __asm__( "__real__ZN6Heroes10OpenDialogEbbbbbbN8fheroes217SupportedLanguageE" );

// And what the engine calls in their place.
fheroes2::GameMode wrapStartGame() __asm__( "__wrap__ZN4Game9StartGameEv" );
Battle::Result wrapBattleLoader( Army & attackingArmy, Army & defendingArmy, const int32_t tileIndex ) __asm__( "__wrap__ZN6Battle6LoaderER4ArmyS1_l" );
Castle::CastleDialogReturnValue wrapCastleDialog( Castle * castle, const bool openConstructionWindow, const bool openMageGuildWindow, const bool fade,
                                                  const bool renderBackgroundDialog ) __asm__( "__wrap__ZN6Castle10OpenDialogEbbbb" );
int wrapHeroDialog( Heroes * hero, const bool readonly, const bool fade, const bool disableDismiss, const bool disableSwitch, const bool renderBackgroundDialog,
                    const bool isEditor, const fheroes2::SupportedLanguage language ) __asm__( "__wrap__ZN6Heroes10OpenDialogEbbbbbbN8fheroes217SupportedLanguageE" );

fheroes2::GameMode wrapStartGame()
{
    // The menus' pictures are 6.5 MB and more that the game does not show.
    // All of them go, whatever is free: build 5 had 14.3 MB free here, kept
    // them, and had 4.4 MB left with the map loaded.
    const size_t freed = fh_assets_trim( SIZE_MAX );
    ESP_LOGI( TAG, "game start: sprites gave back %u K, PSRAM %u K free", (unsigned)( freed / 1024 ),
              (unsigned)( heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) / 1024 ) );
    return realStartGame();
}

Battle::Result wrapBattleLoader( Army & attackingArmy, Army & defendingArmy, const int32_t tileIndex )
{
    makeRoom( "battle start", roomForBattle );
    const Battle::Result result = realBattleLoader( attackingArmy, defendingArmy, tileIndex );
    makeRoom( "battle end", roomForScreen );
    return result;
}

Castle::CastleDialogReturnValue wrapCastleDialog( Castle * castle, const bool openConstructionWindow, const bool openMageGuildWindow, const bool fade,
                                                  const bool renderBackgroundDialog )
{
    const Castle::CastleDialogReturnValue result = realCastleDialog( castle, openConstructionWindow, openMageGuildWindow, fade, renderBackgroundDialog );
    makeRoom( "castle screen closed", roomForScreen );
    return result;
}

int wrapHeroDialog( Heroes * hero, const bool readonly, const bool fade, const bool disableDismiss, const bool disableSwitch, const bool renderBackgroundDialog,
                    const bool isEditor, const fheroes2::SupportedLanguage language )
{
    const int result = realHeroDialog( hero, readonly, fade, disableDismiss, disableSwitch, renderBackgroundDialog, isEditor, language );
    makeRoom( "hero screen closed", roomForScreen );
    return result;
}
