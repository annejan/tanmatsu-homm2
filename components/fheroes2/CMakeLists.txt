# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-2.0-or-later
#
# fheroes2, the open-source engine for Heroes of Might and Magic II, as an
# ESP-IDF component.
#
# fheroes2/ is the unchanged upstream (a git submodule). Everything of
# src/engine and src/fheroes2 builds except:
#  - src/engine/audio.cpp: SDL_mixer. port/fh_audio.cpp has its functions.
#  - src/fheroes2/game/fheroes2.cpp: main(), which catches what the engine
#    throws. port/fh_tanmatsu.cpp has the same start-up, without.
#  - src/fheroes2/editor: the map editor, 300 KB that the app has no room
#    for. port/fh_stubs.cpp has its two entry points.
#  - three files that are built from changed copies (the patch list below).
# The engine builds without C++ exceptions: port/fh_noexcept.h.
# SDL/ (2.32.10, unchanged) gives the headers only; port/sdl2_*.c have the
# SDL calls that the engine makes. zlib/ is the unchanged zlib 1.2.13, stb/
# gives stb_vorbis for the music.

set(FH_DIR ${CMAKE_CURRENT_LIST_DIR}/fheroes2)
set(FH_SRC ${FH_DIR}/src)
set(SDL ${CMAKE_CURRENT_LIST_DIR}/SDL)
set(ZLIB ${CMAKE_CURRENT_LIST_DIR}/zlib)
set(STB ${CMAKE_CURRENT_LIST_DIR}/stb)

if(NOT EXISTS ${FH_SRC}/engine/screen.cpp OR NOT EXISTS ${SDL}/include/SDL.h OR NOT EXISTS ${ZLIB}/zlib.h)
    message(FATAL_ERROR "fheroes2, SDL or zlib is missing. Run: git submodule update --init")
endif()

file(GLOB engine_srcs ${FH_SRC}/engine/*.cpp)
list(REMOVE_ITEM engine_srcs ${FH_SRC}/engine/audio.cpp)
file(GLOB_RECURSE game_srcs ${FH_SRC}/fheroes2/*.cpp)
list(FILTER game_srcs EXCLUDE REGEX "/src/fheroes2/editor/")
list(REMOVE_ITEM game_srcs ${FH_SRC}/fheroes2/game/fheroes2.cpp)

# The files that are built from a changed copy.
set(FH_GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(patched
    engine/rand.cpp
    fheroes2/game/game_assets.cpp
    fheroes2/game/game_init.cpp
    fheroes2/game/game_mainmenu.cpp
    fheroes2/game/game_video.cpp
    fheroes2/gui/ui_keyboard.cpp
    fheroes2/gui/ui_tool.cpp
)
set(patched_srcs)
foreach(rel ${patched})
    if(NOT EXISTS ${FH_SRC}/${rel})
        message(FATAL_ERROR "${rel} is gone upstream")
    endif()
    list(REMOVE_ITEM game_srcs ${FH_SRC}/${rel})
    list(REMOVE_ITEM engine_srcs ${FH_SRC}/${rel})
    list(APPEND patched_srcs ${FH_GEN}/${rel})
endforeach()
set(fh_srcs ${engine_srcs} ${game_srcs} ${patched_srcs})
file(GLOB_RECURSE fh_dirs LIST_DIRECTORIES true ${FH_SRC}/fheroes2/*)
set(fh_incs ${FH_SRC}/engine)
foreach(d ${fh_dirs})
    if(IS_DIRECTORY ${d})
        list(APPEND fh_incs ${d})
    endif()
endforeach()

set(lib_srcs
    ${FH_SRC}/thirdparty/libsmacker/smacker.c
    ${ZLIB}/adler32.c ${ZLIB}/compress.c ${ZLIB}/crc32.c ${ZLIB}/deflate.c
    ${ZLIB}/inffast.c ${ZLIB}/inflate.c ${ZLIB}/inftrees.c
    ${ZLIB}/trees.c ${ZLIB}/uncompr.c ${ZLIB}/zutil.c
    ${STB}/stb_vorbis.c
)

set(port_srcs
    port/fh_audio.cpp
    port/fh_memory.cpp
    port/fh_stubs.cpp
    port/fh_tanmatsu.cpp
    port/sdl2_core.c
    port/sdl2_events.c
    port/sdl2_video.c
    port/usb_mouse.c
)

idf_component_register(
    SRCS ${fh_srcs} ${lib_srcs} ${port_srcs}
    INCLUDE_DIRS port
    PRIV_INCLUDE_DIRS ${fh_incs} ${FH_SRC}/thirdparty/libsmacker ${SDL}/include ${ZLIB} ${STB}
    PRIV_REQUIRES esp_timer esp_app_format esp_pm pthread badge-bsp
                  tpk_display tpk_audio tpk_sdlog tpk_crashlog tpk_badge_hid tpk_profiler
    LDFRAGMENTS linker.lf
)

# ESP-IDF reads this file twice; the first pass must make nothing.
if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

# The changed copies. Each change must match exactly once: after a
# submodule update that moves the text, the configure step stops here.
function(fh_patch rel)
    file(READ ${FH_SRC}/${rel} text)
    set(args ${ARGN})
    while(args)
        list(POP_FRONT args old new)
        string(REPLACE "@SEMI@" ";" old "${old}")
        string(REPLACE "@SEMI@" ";" new "${new}")
        string(FIND "${text}" "${old}" first)
        string(FIND "${text}" "${old}" last REVERSE)
        if(first EQUAL -1 OR NOT first EQUAL last)
            message(FATAL_ERROR "${rel}: the text to change is not there exactly once: ${old}")
        endif()
        string(REPLACE "${old}" "${new}" text "${text}")
    endwhile()
    # Only when it differs: an unchanged copy is not compiled again.
    set(out ${FH_GEN}/${rel})
    if(EXISTS ${out})
        file(READ ${out} have)
    else()
        set(have "")
    endif()
    if(NOT "${have}" STREQUAL "${text}")
        file(WRITE ${out} "${text}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FH_SRC}/${rel})
endfunction()

# ESP-IDF puts a copy of all thread-local data on the stack of every task,
# the system's own tasks of 1 KB too. std::random_device is 2500 bytes of
# it: the first task that the system made wrote over the heap. One device
# for all threads is enough; each thread keeps its own generator.
fh_patch(engine/rand.cpp
    "    thread_local std::random_device rd@SEMI@"
    "    static std::random_device rd@SEMI@"
)
# The bars beside a film (640x480 in 800x480). The film player fills the
# display with the darkest colour of the film's first palette, but its
# comparison is the wrong way round and it always takes colour 0: white in
# the intro. A PC redraws only the film's rectangle, so nobody sees it;
# port/sdl2_video.c draws the whole picture again when the palette changes.
# Also: fill the bars again for each new palette, before it is shown.
fh_patch(fheroes2/game/game_video.cpp
    "                        if ( bestColorValue < value ) {"
    "                        if ( value < bestColorValue ) {"
    "                        if ( prevPalette != currPalette ) {
                            screenRestorer.changePalette( currPalette.data() )@SEMI@"
    "                        if ( prevPalette != currPalette ) {
                            if ( currPalette.size() == fheroes2::paletteSize * 3 ) {
                                int fhBest = 255 * 255 * 3 + 1@SEMI@
                                uint8_t fhDarkest = 0@SEMI@
                                for ( size_t i = 0@SEMI@ i < 256@SEMI@ ++i ) {
                                    const int r = currPalette[i * 3]@SEMI@
                                    const int g = currPalette[i * 3 + 1]@SEMI@
                                    const int b = currPalette[i * 3 + 2]@SEMI@
                                    if ( r * r + g * g + b * b < fhBest ) {
                                        fhBest = r * r + g * g + b * b@SEMI@
                                        fhDarkest = static_cast<uint8_t>( i )@SEMI@
                                    }
                                }
                                const int32_t fhRight = videoRoi.x + videoRoi.width@SEMI@
                                const int32_t fhBottom = videoRoi.y + videoRoi.height@SEMI@
                                fheroes2::Fill( display, 0, 0, display.width(), videoRoi.y, fhDarkest )@SEMI@
                                fheroes2::Fill( display, 0, fhBottom, display.width(), display.height() - fhBottom, fhDarkest )@SEMI@
                                fheroes2::Fill( display, 0, videoRoi.y, videoRoi.x, videoRoi.height, fhDarkest )@SEMI@
                                fheroes2::Fill( display, fhRight, videoRoi.y, display.width() - fhRight, videoRoi.height, fhDarkest )@SEMI@
                            }
                            screenRestorer.changePalette( currPalette.data() )@SEMI@"
)
# No editor in this build (port/fh_stubs.cpp): no Editor button in the main
# menu. In this function the flag is used for that button only.
fh_patch(fheroes2/game/game_mainmenu.cpp
    "    const bool isPOLPresent = conf.isPriceOfLoyaltySupported()@SEMI@"
    "    const bool isPOLPresent = false@SEMI@"
)
# Missing data: the catch block that showed upstream's picture never runs
# (port/fh_noexcept.h), so its "throw@SEMI@" has nothing to throw again.
fh_patch(fheroes2/game/game_init.cpp
    "                showMissingAssetsImage()@SEMI@

                throw@SEMI@"
    "                showMissingAssetsImage()@SEMI@

                std::terminate()@SEMI@"
)
# A limit for the sprite cache: port/fh_assets_trim.inc has the reason.
# "Loaded" can no longer be "the vector is not empty", because a freed ICN
# keeps its (empty) pictures.
fh_patch(fheroes2/game/game_assets.cpp
    "        if ( !_icnVsSprite[id].empty() ) {
            // The images have been loaded.
            return@SEMI@
        }
"
    "        fhLastUse[id] = ++fhUseClock@SEMI@
        if ( fhLoaded[id] ) {
            return@SEMI@
        }
        fhLoaded[id] = 1@SEMI@
"
    "    void loadICN( const int id )
    {"
    "#include \"fh_assets_trim.inc\"

    void loadICN( const int id )
    {"
    "namespace Assets
{
    const fheroes2::Sprite & getImage( const int icnId, const uint32_t index )"
    "extern \"C\" size_t fh_assets_trim( const size_t wanted )
{
    return fhTrim( wanted )@SEMI@
}

namespace Assets
{
    const fheroes2::Sprite & getImage( const int icnId, const uint32_t index )"
)
# A number typed into a dialog: std::stoi() throws for an empty text and for
# a number that is too large, and the engine catches that. strtoll() tells
# the same without throwing.
fh_patch(fheroes2/gui/ui_keyboard.cpp
    "                    const int32_t intValue = std::stoi( strValue )@SEMI@"
    "                    char * fhEnd = nullptr@SEMI@
                    const long long fhValue = strtoll( strValue.c_str(), &fhEnd, 10 )@SEMI@
                    if ( fhEnd == strValue.c_str() ) {
                        handleInvalidValue()@SEMI@
                        break@SEMI@
                    }
                    if ( fhValue < INT32_MIN || fhValue > INT32_MAX ) {
                        handleOutOfRange()@SEMI@
                        break@SEMI@
                    }
                    const int32_t intValue = static_cast<int32_t>( fhValue )@SEMI@"
)
fh_patch(fheroes2/gui/ui_tool.cpp
    "                    return std::stoi( valueBuf )@SEMI@"
    "                    char * fhEnd = nullptr@SEMI@
                    const long long fhValue = strtoll( valueBuf.c_str(), &fhEnd, 10 )@SEMI@
                    if ( fhEnd == valueBuf.c_str() || fhValue < INT32_MIN || fhValue > INT32_MAX ) {
                        return {}@SEMI@
                    }
                    return static_cast<int32_t>( fhValue )@SEMI@"
)
foreach(rel ${patched})
    # A copy no longer finds the headers next to the original.
    get_filename_component(dir ${FH_SRC}/${rel} DIRECTORY)
    set_property(SOURCE ${FH_GEN}/${rel} APPEND PROPERTY COMPILE_OPTIONS -iquote ${dir})
endforeach()

# No C++ exceptions in the engine: see port/fh_noexcept.h.
set_property(SOURCE ${fh_srcs} port/fh_stubs.cpp port/fh_tanmatsu.cpp APPEND PROPERTY COMPILE_OPTIONS
    -include ${CMAKE_CURRENT_LIST_DIR}/port/fh_noexcept.h)
set_property(SOURCE port/fh_memory.cpp APPEND PROPERTY COMPILE_OPTIONS
    -include ${CMAKE_CURRENT_LIST_DIR}/port/fh_noexcept.h)

# Upstream's code is not ours to fix: no warnings for it. Small code first:
# the app must stay under 50 AppFS pages (3200 KB).
set_property(SOURCE ${fh_srcs} APPEND PROPERTY COMPILE_OPTIONS -w -std=gnu++17 -Os)
set_property(SOURCE ${lib_srcs} APPEND PROPERTY COMPILE_OPTIONS -w -O2)
# The drawing primitives are the hot code.
set_property(SOURCE ${FH_SRC}/engine/image.cpp ${FH_SRC}/engine/image_palette.cpp
    APPEND PROPERTY COMPILE_OPTIONS -O2)
set_property(SOURCE port/fh_audio.cpp port/fh_memory.cpp port/fh_stubs.cpp port/fh_tanmatsu.cpp APPEND PROPERTY COMPILE_OPTIONS -std=gnu++17)
set_property(SOURCE ${port_srcs} APPEND PROPERTY COMPILE_OPTIONS -O2)

# int32_t is long on this compiler and int in SDL's prototypes: the same
# size, another name (SDL_GetWindowPosition() and SDL_GetWindowSize()).
set_property(SOURCE ${FH_SRC}/engine/screen.cpp APPEND PROPERTY COMPILE_OPTIONS -fpermissive)

# The game's folder on the card (system/settings.cpp, GetRootDirs()).
set_property(SOURCE ${fh_srcs} APPEND PROPERTY COMPILE_DEFINITIONS
    NDEBUG # as upstream's release build; readIcnFromAgg() asserts an empty vector
    FHEROES2_DATA=/sd/fheroes2
    # Not _GLIBCXX_HAVE_ATOMIC_LOCK_POLICY (tanmatsu-xcom has it): libstdc++
    # itself is built without, and std::filesystem's directory_iterator
    # holds a shared_ptr that libstdc++ makes. With the define the engine's
    # inlined half changed the wrong word: a crash at the first folder
    # listing (build 4). The engine has few shared_ptr objects.
)
# Only the decoder that reads a file: no push API.
set_property(SOURCE ${STB}/stb_vorbis.c APPEND PROPERTY COMPILE_DEFINITIONS STB_VORBIS_NO_PUSHDATA_API)

# opendir("/") opens the card; exit() goes back to the launcher
# (port/fh_tanmatsu.cpp).
foreach(sym opendir exit)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()

# The changes of screen where the sprite cache gives memory back
# (port/fh_memory.cpp).
foreach(sym
        _ZN4Game9StartGameEv
        _ZN6Battle6LoaderER4ArmyS1_l
        _ZN6Castle10OpenDialogEbbbb
        _ZN6Heroes10OpenDialogEbbbbbbN8fheroes217SupportedLanguageE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()

if(FH2_RELEASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FH2_RELEASE=1)
endif()
