// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A limit for the engine's sprite cache. The build puts this file into its
// copy of src/fheroes2/game/game_assets.cpp, inside the unnamed namespace,
// in front of loadICN().
//
// The engine decodes a whole ICN file the first time one of its pictures is
// asked for, at two bytes a pixel, and keeps it for ever: 22 MB with a map
// loaded and 36 MB after one battle, measured on a PC. The badge has about
// 28 MB. fhTrim() gives back the pixels of the ICN files that were asked
// for longest ago. loadICN() reads such a file again at the next question.
//
// What makes this safe: getImage() returns references, and the engine keeps
// some. So a freed ICN keeps its vector and its Sprite objects, and only
// the pixels go. A reference that somebody still holds then shows an empty
// picture, not freed memory, and it is whole again after the next
// getImage() of that ICN: readIcnFromAgg() fills the same objects.
//
// Only files from the AGG are freed (the engine can read those again),
// never the ones the engine draws itself, the ones with text in the
// player's language, or small ones (buttons, fonts, icons: little to win,
// and those are the ones the interface keeps references to).

std::vector<uint8_t> fhLoaded( ICN::LASTICN ); // loadICN() is done for this id
std::vector<uint64_t> fhLastUse( ICN::LASTICN );
uint64_t fhUseClock = 0;

bool isLanguageDependentIcnId( const int id );

size_t fhIcnBytes( const int id )
{
    size_t bytes = 0;
    for ( const fheroes2::Sprite & sprite : _icnVsSprite[id] ) {
        // An image and a transform layer.
        bytes += static_cast<size_t>( sprite.width() ) * sprite.height() * ( sprite.singleLayer() ? 1 : 2 );
    }
    return bytes;
}

size_t fhTrim( const size_t wanted )
{
    constexpr size_t smallest = 64 * 1024;

    std::vector<std::pair<uint64_t, int>> candidates;
    for ( int id = 0; id < ICN::LAST_VALID_FILE_ICN; ++id ) {
        if ( !fhLoaded[id] || id == ICN::ADVBTNS || id == ICN::ADVEBTNS || isLanguageDependentIcnId( id ) ) {
            continue;
        }
        if ( fhIcnBytes( id ) >= smallest ) {
            candidates.emplace_back( fhLastUse[id], id );
        }
    }
    std::sort( candidates.begin(), candidates.end() );

    size_t freed = 0;
    for ( const auto & [lastUse, id] : candidates ) {
        if ( freed >= wanted ) {
            break;
        }
        freed += fhIcnBytes( id );
        for ( fheroes2::Sprite & sprite : _icnVsSprite[id] ) {
            sprite.clear();
        }
        fhLoaded[id] = 0;
    }
    return freed;
}
