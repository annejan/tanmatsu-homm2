// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Starts fheroes2 on a task of its own and gives it a way out: leaving the
// game and the power button go back to the launcher.
//
// The engine finds its files below one root (src/fheroes2/system/
// settings.cpp, GetRootDirs()): FHEROES2_DATA from the build, and the folder
// "fheroes2" in APPDATA. Both are /sd/fheroes2 here, with data/, maps/,
// music/ and files/ in it.

#include "fh_tanmatsu.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <streambuf>

#include <dirent.h>
#include <sys/stat.h>

#include <SDL.h>

extern "C" {
#include "badge_hid_host.h" // has no C++ guard
}
#include "bsp/device.h"
#include "bsp/power.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdl2_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_profiler.h"
#include "tpk_sdlog.h"
#include "usb_mouse.h"

// The engine's own headers.
#include "component_base.h"
#include "game.h"
#include "game_init.h"

namespace
{
    const char TAG[] = "fheroes2";

    // Upstream's Emscripten build runs with a 256 KB stack. In PSRAM.
    const uint32_t gameStackSize = 256 * 1024;
    // The engine's two worker threads (sound and music requests).
    const size_t workerStackSize = 64 * 1024;
    // How long the game gets to stop after the power button.
    const uint32_t leaveTimeoutMs = 5000;

    TaskHandle_t gameHandle;
    TaskHandle_t leaveHandle;
    fh_fatal_fn showError;
    std::atomic<bool> gameEnded{ false };
    char errorText[256];

    // A failed allocation is logged at once, at most 5 lines a second.
    void allocFailed( size_t size, uint32_t caps, const char * function )
    {
        static int64_t windowUs;
        static int lines;
        const int64_t now = esp_timer_get_time();
        if ( now - windowUs > 1000000 ) {
            windowUs = now;
            lines = 0;
        }
        if ( ++lines > 5 ) {
            return;
        }
        ESP_LOGW( TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free, PSRAM %u free", (unsigned)size, (unsigned)caps,
                  function ? function : "?", (unsigned)heap_caps_get_free_size( MALLOC_CAP_INTERNAL ), (unsigned)heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) );
    }

    // The settings of a first start: no first-run dialogs, the panel's size,
    // and a cursor that the game draws itself (there is no other).
    void writeFirstSettings()
    {
        const char * path = FH_GAME_DIR "/fheroes2.cfg";
        struct stat st;
        if ( stat( path, &st ) == 0 ) {
            return;
        }
        FILE * f = fopen( path, "w" );
        if ( f == nullptr ) {
            ESP_LOGW( TAG, "Could not write %s", path );
            return;
        }
        fputs( "videomode = 800x480:800x480\n"
               "fullscreen = on\n"
               "first time game run = off\n"
               "cursor soft rendering = on\n"
               "music = external\n"
               "sound volume = 6\n"
               "music volume = 6\n"
               "v-sync = off\n"
               // Without this key the engine reads 0: a map that does not
               // scroll (settings.cpp:203).
               "scroll speed = 2\n",
               f );
        fclose( f );
        ESP_LOGI( TAG, "Wrote %s", path );
    }

    // Collects a line and gives it to ESP_LOG, which the SD log follows.
    class LogBuffer final : public std::streambuf
    {
    protected:
        int_type overflow( const int_type c ) override
        {
            const std::scoped_lock<std::mutex> lock( _lock );
            if ( c == '\n' || _used == sizeof( _line ) - 1 ) {
                _line[_used] = '\0';
                if ( _used > 0 ) {
                    ESP_LOGI( "fheroes2", "%s", _line );
                }
                _used = 0;
                if ( c == '\n' ) {
                    return c;
                }
            }
            if ( c != traits_type::eof() && c != '\r' ) {
                _line[_used++] = static_cast<char>( c );
            }
            return c;
        }

    private:
        std::mutex _lock;
        char _line[240];
        size_t _used{ 0 };
    };

    void gameTask( void * )
    {
        ESP_LOGI( TAG, "Starting fheroes2, files in %s", FH_GAME_DIR );
        tpk_sdlog_flush();

        // The engine's std::thread worker (music, engine/thread.cpp): a
        // stack in PSRAM, on the second core. ESP-IDF keeps this setting
        // for each task, so it is made here, in the task that starts the
        // thread. The default is 3 KB of internal RAM.
        esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
        cfg.stack_size = workerStackSize;
        cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
        cfg.pin_to_core = 1;
        cfg.prio = 4;
        cfg.inherit_cfg = true;
        esp_pthread_set_cfg( &cfg );

        // The engine's messages go to std::cerr (engine/logging.h): into
        // the log on the card with them.
        static LogBuffer logBuffer;
        std::cerr.rdbuf( &logBuffer );
        std::cout.rdbuf( &logBuffer );
        std::clog.rdbuf( &logBuffer );
        // As main() in src/fheroes2/game/fheroes2.cpp (89bd46b), which is
        // not in this build: it catches what the engine throws, and this
        // build has no exceptions (port/fh_noexcept.h). What the engine
        // "throws" ends in fh_thrown() below. Compare after a submodule
        // update.
        {
            auto hardwareComponent = Game::createHardwareComponent();

            Game::initLogging();
            Game::initDataDir();
            Game::initConfigDir( FH_GAME_DIR "/fheroes2" );

            auto coreComponent = Game::createCoreComponent();
            auto displayComponent = Game::createDisplayComponent();
            auto dataComponent = Game::createDataComponent();
            auto audioComponent = Game::createAudioComponent( dataComponent.get() );

            Game::initPalette();
            Game::initTranslations();
            Game::initEventHandler();
            Game::initAnimation();
            Game::initHotKeys();

            ESP_LOGI( TAG, "Start-up done: PSRAM %u free", (unsigned)heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) );
            tpk_sdlog_flush();

            Game::runMainGameLoop();
        }
        gameEnded = true;
        ESP_LOGI( TAG, "The game ended" );
        sdl2_tanmatsu_quit();
    }

#ifndef FH2_RELEASE
    // Every few seconds: pictures shown, sound cost, free memory, the game's
    // stack. Free sizes only: walking the heap for the largest block made
    // the panel blink in tanmatsu-fallout.
    void heartbeatTask( void * )
    {
        uint32_t lastShown = 0;
        int64_t lastUs = esp_timer_get_time();
        for ( ;; ) {
            vTaskDelay( pdMS_TO_TICKS( 4000 ) );
            const int64_t now = esp_timer_get_time();
            tpk_display_stats_t shown;
            tpk_display_get_stats( &shown );
            uint32_t mixUs, decodeUs;
            fh_audio_take_stats( &mixUs, &decodeUs );
            const float secs = (float)( now - lastUs ) / 1e6f;
            ESP_LOGI( TAG, "alive: %.1f pictures/s shown; mixing %.1f ms, music decoding %.1f ms a second; internal %u free, PSRAM %u free, game stack %u left",
                      (float)( shown.presented - lastShown ) / secs, (float)mixUs / 1000.0f / secs, (float)decodeUs / 1000.0f / secs,
                      (unsigned)heap_caps_get_free_size( MALLOC_CAP_INTERNAL ), (unsigned)heap_caps_get_free_size( MALLOC_CAP_SPIRAM ),
                      gameHandle ? (unsigned)uxTaskGetStackHighWaterMark( gameHandle ) : 0u );
            lastShown = shown.presented;
            lastUs = now;
            tpk_sdlog_sync();
        }
    }
#endif

    // The power button: the game gets a quit request and asks the player.
    // A game that is loading or hangs does not get there: a second press
    // wakes this task, which then leaves at once.
    void leaveTask( void * )
    {
        const bool pressedAgain = ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( leaveTimeoutMs ) ) != 0;
        if ( pressedAgain ) {
            sdl2_tanmatsu_quit();
        }
        // The game answered the request with its own question: let it be.
        leaveHandle = nullptr;
        vTaskDelete( nullptr );
    }
}

extern "C" void fh_tanmatsu_start( fh_fatal_fn fatal )
{
    showError = fatal;
#if CONFIG_PM_ENABLE
    // The sdkconfig turns on frequency scaling. The game wants full speed.
    static esp_pm_lock_handle_t pmLock;
    if ( esp_pm_lock_create( ESP_PM_CPU_FREQ_MAX, 0, "fheroes2", &pmLock ) == ESP_OK ) {
        esp_pm_lock_acquire( pmLock );
    }
#endif
    heap_caps_register_failed_alloc_callback( allocFailed );

    setenv( "APPDATA", FH_SD_MOUNT, 1 );
    writeFirstSettings();

    usb_mouse_start();

    const BaseType_t res
        = xTaskCreatePinnedToCoreWithCaps( gameTask, "fh-game", gameStackSize, nullptr, 5, &gameHandle, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT );
    if ( res != pdPASS ) {
        ESP_LOGE( TAG, "Could not start the game task" );
        if ( showError != nullptr ) {
            showError( "Not enough memory to start the game." );
        }
        sdl2_tanmatsu_quit();
    }
#ifndef FH2_RELEASE
    xTaskCreatePinnedToCore( heartbeatTask, "fh-heartbeat", 6144, nullptr, 2, nullptr, 1 );
    // The last minute before the quit, for port-kit/tools/profile_report.py.
    tpk_profiler_start( gameHandle, 0 );
#endif
    tpk_crashlog_watch();
}

// What the engine "throws" (port/fh_noexcept.h). Without a text the player
// asked to leave. With one the game cannot go on: show it.
extern "C" void fh_thrown( const char * what )
{
    if ( what == nullptr ) {
        ESP_LOGI( TAG, "The player left the game" );
        sdl2_tanmatsu_quit();
    }
    ESP_LOGE( TAG, "The engine stopped: %s", what );
    static std::atomic_flag once = ATOMIC_FLAG_INIT;
    if ( !once.test_and_set() && showError != nullptr ) {
        strlcpy( errorText, what, sizeof( errorText ) );
        // Lines of at most 44 characters for the error screen.
        int column = 0, lastSpace = -1;
        for ( int i = 0; errorText[i] != '\0'; ++i ) {
            if ( errorText[i] == '\n' ) {
                column = 0;
                lastSpace = -1;
                continue;
            }
            if ( errorText[i] == ' ' ) {
                lastSpace = i;
            }
            if ( ++column > 44 && lastSpace >= 0 ) {
                errorText[lastSpace] = '\n';
                column = i - lastSpace;
                lastSpace = -1;
            }
        }
        tpk_crashlog_pause( true );
        fh_audio_shutdown();
        tpk_sdlog_flush();
        sdl2_video_stop();
        sdl2_events_stop();
        showError( errorText ); // waits for a key and goes to the launcher
    }
    sdl2_tanmatsu_quit();
    for ( ;; ) {
    }
}

extern "C" void sdl2_tanmatsu_error_text( const char * text )
{
    if ( text != nullptr ) {
        strlcpy( errorText, text, sizeof( errorText ) );
    }
}

extern "C" void sdl2_tanmatsu_leave( void )
{
    if ( leaveHandle != nullptr ) {
        ESP_LOGI( TAG, "Asked to leave again: leaving now" );
        xTaskNotifyGive( leaveHandle );
        return;
    }
    ESP_LOGI( TAG, "Asked to leave: the game gets a quit request" );
    SDL_Event ev;
    memset( &ev, 0, sizeof( ev ) );
    ev.type = SDL_QUIT;
    SDL_PushEvent( &ev );
    // 8 KB: the quit flushes files and stops USB on this stack.
    if ( xTaskCreatePinnedToCore( leaveTask, "fh-leave", 8192, nullptr, 7, &leaveHandle, 1 ) != pdPASS ) {
        leaveHandle = nullptr;
    }
}

extern "C" void sdl2_tanmatsu_quit( void )
{
    // The game that stops and the power button can both get here.
    static std::atomic_flag quitting = ATOMIC_FLAG_INIT;
    if ( quitting.test_and_set() ) {
        for ( ;; ) {
            vTaskDelay( portMAX_DELAY );
        }
    }
    tpk_crashlog_pause( true );
    ESP_LOGI( TAG, "Quitting to the launcher" );
#ifndef FH2_RELEASE
    tpk_profiler_stop( FH_GAME_DIR "/fheroes2-profile.bin" );
#endif
    // Nothing may keep running that could hold the badge on a blank screen:
    // the sound, the last picture, USB.
    fh_audio_shutdown();
    sdl2_video_stop();
    sdl2_events_stop();
    if ( badge_hid_deinit() == ESP_OK ) {
        bsp_power_set_usb_host_boost_enabled( false );
    }
    tpk_sdlog_flush();
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
    for ( ;; ) {
        vTaskDelay( portMAX_DELAY );
    }
}

// ESP-IDF's VFS has no root folder, and the engine walks every path from
// "/" (src/engine/system.cpp, GetCaseInsensitivePath()). It only needs the
// root to open: the next step opens "/sd" by name.
extern "C" DIR * __real_opendir( const char * name );
extern "C" DIR * __wrap_opendir( const char * name )
{
    if ( name != nullptr && name[0] == '/' && name[1] == '\0' ) {
        return __real_opendir( FH_SD_MOUNT );
    }
    return __real_opendir( name );
}

// exit() from anywhere in the engine goes back to the launcher.
extern "C" void __wrap_exit( int status )
{
    ESP_LOGI( TAG, "exit(%d)", status );
    sdl2_tanmatsu_quit();
    for ( ;; ) {
    }
}
