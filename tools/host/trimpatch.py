# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# The sprite cache limit on a PC: makes the badge build's changes in a copy
# of upstream's game_assets.cpp, with wrappers that free FH_TRIM bytes at
# each change of screen. Link the host build with -no-pie and
# -Wl,--wrap= of the four names below (x86-64 names: int32_t is "i").
#   trimpatch.py <copy>/src/fheroes2/game/game_assets.cpp components/fheroes2/port/fh_assets_trim.inc
#   FH_TRIM=999999999 ./fheroes2      # frees everything it may, each time
# Apply the badge build's game_assets.cpp changes to a host copy, with wraps that trim everything.
import sys
src, inc = sys.argv[1], sys.argv[2]
s = open(src).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)
rep("""        if ( !_icnVsSprite[id].empty() ) {
            // The images have been loaded.
            return;
        }
""", """        fhLastUse[id] = ++fhUseClock;
        if ( fhLoaded[id] ) {
            return;
        }
        fhLoaded[id] = 1;
""")
rep("    void loadICN( const int id )\n    {", open(inc).read() + "\n    void loadICN( const int id )\n    {")
rep("namespace Assets\n{\n    const fheroes2::Sprite & getImage( const int icnId, const uint32_t index )", r'''
#include "battle.h"
#include "castle.h"
#include "game.h"
#include "game_language.h"
#include "game_mode.h"
#include "heroes.h"
#include <cstdio>
static void makeRoom( const char * where )
{
    const char * mode = getenv( "FH_TRIM" );
    if ( mode == nullptr ) return;
    const size_t freed = fhTrim( strtoull( mode, nullptr, 10 ) );
    fprintf( stderr, "TRIM %s: %zu K\n", where, freed / 1024 );
}
fheroes2::GameMode realStartGame() __asm__( "__real__ZN4Game9StartGameEv" );
Battle::Result realBattleLoader( Army &, Army &, const int32_t ) __asm__( "__real__ZN6Battle6LoaderER4ArmyS1_i" );
Castle::CastleDialogReturnValue realCastleDialog( Castle *, bool, bool, bool, bool ) __asm__( "__real__ZN6Castle10OpenDialogEbbbb" );
int realHeroDialog( Heroes *, bool, bool, bool, bool, bool, bool, fheroes2::SupportedLanguage ) __asm__( "__real__ZN6Heroes10OpenDialogEbbbbbbN8fheroes217SupportedLanguageE" );
fheroes2::GameMode wrapStartGame() __asm__( "__wrap__ZN4Game9StartGameEv" );
Battle::Result wrapBattleLoader( Army &, Army &, const int32_t ) __asm__( "__wrap__ZN6Battle6LoaderER4ArmyS1_i" );
Castle::CastleDialogReturnValue wrapCastleDialog( Castle *, bool, bool, bool, bool ) __asm__( "__wrap__ZN6Castle10OpenDialogEbbbb" );
int wrapHeroDialog( Heroes *, bool, bool, bool, bool, bool, bool, fheroes2::SupportedLanguage ) __asm__( "__wrap__ZN6Heroes10OpenDialogEbbbbbbN8fheroes217SupportedLanguageE" );
fheroes2::GameMode wrapStartGame() { makeRoom( "game start" ); return realStartGame(); }
Battle::Result wrapBattleLoader( Army & a, Army & b, const int32_t t ) { makeRoom( "battle start" ); const Battle::Result r = realBattleLoader( a, b, t ); makeRoom( "battle end" ); return r; }
Castle::CastleDialogReturnValue wrapCastleDialog( Castle * c, bool a, bool b, bool d, bool e ) { const auto r = realCastleDialog( c, a, b, d, e ); makeRoom( "castle closed" ); return r; }
int wrapHeroDialog( Heroes * h, bool a, bool b, bool c, bool d, bool e, bool f, fheroes2::SupportedLanguage l ) { const int r = realHeroDialog( h, a, b, c, d, e, f, l ); makeRoom( "hero closed" ); return r; }

namespace Assets
{
    const fheroes2::Sprite & getImage( const int icnId, const uint32_t index )''')
open(src, 'w').write(s)
