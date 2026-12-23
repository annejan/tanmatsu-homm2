// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// fheroes2 without C++ exceptions: the build puts this file in front of
// every engine file. Exception tables and unwind code are 630 KB of the
// engine, and the app must stay under 3200 KB.
//
// The engine throws for two things only: to leave the game
// (UserRequestedApplicationClosure, caught in main()) and for errors that
// end it (missing or damaged data). Neither needs unwinding here: leaving
// goes back to the launcher, and an error shows its text first. So
//   throw X;      becomes a call that does not return, with X's text;
//   try { }       becomes a plain block;
//   catch () { }  becomes a block that never runs.
// The three places where the engine catches what the C++ library throws
// (std::stoi in two dialogs) and the one "throw;" are changed in copies of
// their files: see the patch list in ../CMakeLists.txt.
//
// The C++ library's own headers must be read before the three words change
// meaning, so they come first.

#pragma once

#ifdef __cplusplus

#include <bits/stdc++.h>

extern "C" {
/// The engine "threw". With a text: show it and go back to the launcher.
/// Without: go back to the launcher. Does not return.
void fh_thrown(const char* what) __attribute__((noreturn));
}

namespace fh_noexcept
{
    inline const char * what( const std::exception & e )
    {
        return e.what();
    }

    inline const char * what( ... )
    {
        return nullptr;
    }

    struct Thrower
    {
        template <class T>
        [[noreturn]] void operator=( const T & e ) const
        {
            fh_thrown( what( e ) );
        }
    };
}

#define throw      ::fh_noexcept::Thrower() =
#define try        if ( true )
#define catch( X ) if ( false )

#endif
