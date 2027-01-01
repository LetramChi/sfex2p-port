# Street Fighter EX2 Plus: native port. How to build: docs/BUILDING.md.
cmake_minimum_required(VERSION 3.28)
project(SFEX2Plus LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)

# --- What has to be there first -------------------------------------------------------
# The game translated to C from the disc (build.sh). The names depend on the disc.
file(GLOB SFEX_GAME CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/generated/SLUS_011.05_*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/generated/overlays_static*.c")
if(NOT SFEX_GAME MATCHES "SLUS_011.05_dispatch.c" OR NOT SFEX_GAME MATCHES "overlays_static_")
    message(FATAL_ERROR "generated/ is missing or incomplete. Build with build.ps1 (Windows) "
                        "or build.sh and your disc: they translate the game first.")
endif()

# ccache, if present: switching branches and back does not recompile everything.
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

# The .exe does not keep the folder it was built in, which has the name of whoever built it.
add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=." "-ffile-prefix-map=${CMAKE_BINARY_DIR}=build")

# --- Libraries -------------------------------------------------------------------------
include(FetchContent)

# SDL3: window, controls and sound.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL "https://github.com/libsdl-org/SDL/releases/download/release-3.4.10/SDL3-3.4.10.tar.gz"
    URL_HASH SHA256=12b34280415ec8418c864408b93d008a20a6530687ee613d60bfbd20411f2785
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE EXCLUDE_FROM_ALL)

# libchdr: reading a .chd disc.
set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(WITH_SYSTEM_ZLIB OFF CACHE BOOL "" FORCE)
set(WITH_SYSTEM_ZSTD OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_RAW_DATA_SECTOR ON CACHE BOOL "" FORCE)
set(CHDR_WANT_SUBCODE ON CACHE BOOL "" FORCE)
set(CHDR_VERIFY_BLOCK_CRC ON CACHE BOOL "" FORCE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
set(CHDR_FLAC_BACKEND drflac CACHE STRING "" FORCE)
FetchContent_Declare(psx_libchdr
    URL "${CMAKE_CURRENT_SOURCE_DIR}/src/third_party/libchdr/libchdr-6cde5348eb118da3baf94f75a69577a005a484fd.tar.gz"
    URL_HASH SHA256=a222b1f1c842f988c2aad51e5f56ba94a423ed87ccab71f1abdb757caa7444f5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(SDL3 psx_libchdr)

# zlib: save states. On Windows, the static one: the .exe does not depend on its DLL.
if(MINGW)
    set(ZLIB_USE_STATIC_LIBS ON)
    set(CMAKE_FIND_LIBRARY_SUFFIXES .a)
    if(ZLIB_LIBRARY_RELEASE MATCHES "\\.dll\\.a$")
        unset(ZLIB_LIBRARY_RELEASE CACHE)
    endif()
endif()
find_package(ZLIB REQUIRED)
find_package(OpenGL REQUIRED)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# --- Sources ---------------------------------------------------------------------------
set(SFEX_PORT
    sfex_audio.c sfex_autosave.c sfex_blood.c sfex_cd.c sfex_clock.c sfex_clones.c
    sfex_code.c sfex_combo.c sfex_crash.c sfex_data.cpp sfex_director.c sfex_disc.c
    sfex_boxes.c sfex_dma.c sfex_exact.c sfex_exit_dialog.c sfex_file.c sfex_frames.c sfex_gl.c
    sfex_gl_present.c sfex_gpu.c sfex_gte.c sfex_hash.c sfex_host.cpp
    sfex_hotkeys.c sfex_image.cpp sfex_hud_gl.c sfex_icon.cpp sfex_input.c sfex_irq.c sfex_jp_stage.c
    sfex_jp_voice.c sfex_kernel.c sfex_kernel_dispatch.c sfex_keybinds.c sfex_loads.c
    sfex_log.c sfex_memory.c sfex_motion.c sfex_options.cpp sfex_osd.c
    sfex_overlay.c sfex_pads.cpp sfex_panel.c sfex_port.c sfex_practice_stage.c sfex_prof.c
    sfex_record.c sfex_replay.c sfex_card.cpp sfex_restart.c sfex_rollback.c sfex_saves.cpp sfex_settings.cpp
    sfex_setup.cpp sfex_slim.c sfex_soft.c sfex_sound.c sfex_state.c sfex_statelog.c
    sfex_threads.c sfex_time.c sfex_timers.c sfex_training.c sfex_update.c sfex_wide.c)
list(TRANSFORM SFEX_PORT PREPEND "src/port/")

# The F1 menu and its controls (from recomp-ui; src/menu/LICENSE) and the library that draws it.
set(SFEX_MENU
    src/menu/psx_menu_provider.cpp src/menu/psx_menu_provider_imgui.cpp
    src/menu/psx_menu_controls.cpp src/menu/psx_menu_panel.cpp src/menu/psx_menu_netplay.cpp
    src/menu/recomp_runtime_ui.c src/menu/recomp_runtime_settings.c
    src/menu/psx_binds.c src/menu/psx_pad_binds.c src/menu/pad_binds.c src/menu/launcher_ini.c)
set(SFEX_IMGUI
    imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp
    backends/imgui_impl_sdl3.cpp backends/imgui_impl_opengl3.cpp)
list(TRANSFORM SFEX_IMGUI PREPEND "src/third_party/imgui/")

add_executable(sfex2plus ${SFEX_GAME} ${SFEX_PORT} ${SFEX_MENU} ${SFEX_IMGUI})
set_target_properties(sfex2plus PROPERTIES OUTPUT_NAME Street_Fighter_EX2_Plus)

# --- Options ---------------------------------------------------------------------------
target_include_directories(sfex2plus PRIVATE
    src/game src/port src/menu src/third_party/imgui src/third_party/imgui/backends)
target_compile_definitions(sfex2plus PRIVATE
    SDL_MAIN_HANDLED RECOMP_LAUNCHER RECOMP_UI_ENABLE_MODS=1
    # What this port chose from what the translator offers (src/port/sfex_cpu.h): counting time
    # by stretches and without a debugger. It is part of what makes a replay exact.
    PSX_ENABLE_BLOCK_CYCLES=1 PSX_NATIVE_CPU_SPANS=1 PSX_NO_DEBUG_TOOLS=1
    $<$<BOOL:${WIN32}>:NOMINMAX>)
# Decimals the same in every compiler: if not, a replay drifts apart.
target_compile_options(sfex2plus PRIVATE -ffp-contract=off)
target_link_libraries(sfex2plus PRIVATE SDL3::SDL3 chdr-static ZLIB::ZLIB OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS})

# Controllers in a separate thread (src/port/sfex_pads.h): whoever reads them uses the copy, not SDL.
set_property(SOURCE src/port/sfex_host.cpp src/menu/psx_menu_controls.cpp
                    src/third_party/imgui/backends/imgui_impl_sdl3.cpp APPEND PROPERTY COMPILE_OPTIONS
    -DSFEX_PADS_REPLACE -include "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_pads.h")
# Which version the executable is, for the failure reports.
execute_process(COMMAND git log -1 --format=%h\ %cs WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE _build OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT _build)
    set(_build "unknown")
endif()
set_property(SOURCE src/port/sfex_crash.c APPEND PROPERTY COMPILE_DEFINITIONS "SFEX_BUILD=\"${_build}\"")
# The number of the release, to know if there is a newer one (sfex_update.c).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS VERSION SFEX_VERSION LIMIT_COUNT 1)
set_property(SOURCE src/port/sfex_update.c APPEND PROPERTY COMPILE_DEFINITIONS "SFEX_VERSION=\"${SFEX_VERSION}\"")

# --- Windows ---------------------------------------------------------------------------
if(MINGW)
    # Icon and manifest. Separate: windres does not understand definitions with quotes.
    enable_language(RC)
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/sfex.rc" CONTENT
"1 ICON \"@CMAKE_CURRENT_SOURCE_DIR@/assets/icon.ico\"
1 24 \"@CMAKE_CURRENT_SOURCE_DIR@/assets/windows.manifest\"
" @ONLY)
    add_library(sfex_rc OBJECT "${CMAKE_BINARY_DIR}/sfex.rc")
    set_property(SOURCE "${CMAKE_BINARY_DIR}/sfex.rc" PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico;${CMAKE_CURRENT_SOURCE_DIR}/assets/windows.manifest")
    target_sources(sfex2plus PRIVATE $<TARGET_OBJECTS:sfex_rc>)
    # The translated modules go over the section limit of an ordinary .obj.
    target_compile_options(sfex2plus PRIVATE -Wa,-mbig-obj)
    target_link_libraries(sfex2plus PRIVATE advapi32 bcrypt comdlg32 shell32 winpthread)
    target_link_options(sfex2plus PRIVATE -static -Wl,--stack,67108864
        $<$<CONFIG:Release>:-mwindows>                            # no console window
        # To put names to the addresses in sfex_crash.txt and in the profile (sfex_prof.c).
        "-Wl,-Map=${CMAKE_BINARY_DIR}/Street_Fighter_EX2_Plus.map")
endif()

# --- Online play with GekkoNet (docs/NETPLAY_GEKKONET.md) ------------------------------
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(NO_ASIO_BUILD ON CACHE BOOL "" FORCE)                          # sfex_link.c handles the port
add_subdirectory(third_party/GekkoNet/GekkoLib gekkonet EXCLUDE_FROM_ALL)
target_sources(sfex2plus PRIVATE src/net/sfex_link.c src/net/sfex_net.c
    src/net/room/line.c src/net/room/meet.c src/net/room/room.c src/net/room/router.c)       # the same ones as KOF XI United
target_include_directories(sfex2plus PRIVATE src/net src/port)
target_link_libraries(sfex2plus PRIVATE GekkoNet)
if(WIN32)
    target_link_libraries(sfex2plus PRIVATE ws2_32)
endif()
# Both PCs have to run the same code of the port: what identifies it is the content of these folders in the commit, not the
# commit itself, so that a change in the documents does not keep anybody apart. tools/make_portable.py works it out too.
execute_process(COMMAND git ls-tree HEAD CMakeLists.txt psxrecomp src third_party
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE _code OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(_code)
    string(REPLACE "\r" "" _code "${_code}")
    string(SHA256 SFEX_REV "${_code}")
    string(SUBSTRING "${SFEX_REV}" 0 10 SFEX_REV)
else()
    set(SFEX_REV "dev")
endif()
set_source_files_properties(src/net/sfex_net.c src/net/room/room.c PROPERTIES COMPILE_DEFINITIONS "SFEX_NET_BUILD=\"${SFEX_REV}\"")
