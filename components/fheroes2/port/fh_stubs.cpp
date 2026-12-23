// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The map editor is not in this build (src/fheroes2/editor is 300 KB that
// the app has no room for). The main menu still knows its three modes
// (src/fheroes2/game/game_mainmenu.cpp): they lead back to the main menu.

#include "editor_mainmenu.h"

#include "game_mode.h"

fheroes2::GameMode Editor::menuMain( const bool straightToSelectMapSize )
{
    (void)straightToSelectMapSize;
    return fheroes2::GameMode::MAIN_MENU;
}

fheroes2::GameMode Editor::menuLoadMap()
{
    return fheroes2::GameMode::MAIN_MENU;
}
