# Street Fighter EX2 Plus: port nativo. Como compilar: docs/COMPILAR.md.
cmake_minimum_required(VERSION 3.28)
project(SFEX2Plus LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)

# --- Lo que tiene que estar antes ------------------------------------------------------
# Los parches sobre psxrecomp se aplican al configurar: asi un "cmake --build" despues de
# git pull los toma. tools/apply_patches.py no toca nada si ya estan puestos.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/apply_patches.py"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" RESULT_VARIABLE _failed)
if(_failed)
    message(FATAL_ERROR "The patches in patches/ could not be applied (see above)")
endif()
file(GLOB _patches "${CMAKE_CURRENT_SOURCE_DIR}/patches/*/*.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_patches})

# El juego traducido a C desde el disco (build.sh). Los nombres dependen del disco.
file(GLOB SFEX_GAME CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/generated/SLUS_011.05_*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/generated/overlays_static*.c")
if(NOT SFEX_GAME MATCHES "SLUS_011.05_dispatch.c" OR NOT SFEX_GAME MATCHES "overlays_static_")
    message(FATAL_ERROR "generated/ is missing or incomplete. Build with build.ps1 (Windows) "
                        "or build.sh and your disc: they translate the game first.")
endif()

# ccache, si esta: cambiar de rama y volver no recompila todo.
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CCACHE_PROGRAM}")
endif()

# --- Bibliotecas -----------------------------------------------------------------------
include(FetchContent)

# SDL3: ventana, controles y sonido.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL "https://github.com/libsdl-org/SDL/releases/download/release-3.4.10/SDL3-3.4.10.tar.gz"
    URL_HASH SHA256=12b34280415ec8418c864408b93d008a20a6530687ee613d60bfbd20411f2785
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE EXCLUDE_FROM_ALL)

# libchdr: leer un disco .chd.
set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(WITH_SYSTEM_ZLIB OFF CACHE BOOL "" FORCE)
set(WITH_SYSTEM_ZSTD OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_RAW_DATA_SECTOR ON CACHE BOOL "" FORCE)
set(CHDR_WANT_SUBCODE ON CACHE BOOL "" FORCE)
set(CHDR_VERIFY_BLOCK_CRC ON CACHE BOOL "" FORCE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
set(CHDR_FLAC_BACKEND drflac CACHE STRING "" FORCE)
FetchContent_Declare(psx_libchdr
    URL "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp/third_party/libchdr-6cde5348eb118da3baf94f75a69577a005a484fd.tar.gz"
    URL_HASH SHA256=a222b1f1c842f988c2aad51e5f56ba94a423ed87ccab71f1abdb757caa7444f5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(SDL3 psx_libchdr)

# zlib: estados guardados. En Windows, la estatica: el .exe no depende de su DLL.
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

# --- Fuentes ---------------------------------------------------------------------------
set(SFEX_PORT
    sfex_autosave.c sfex_blood.c sfex_cd.c sfex_clones.c sfex_code.c sfex_combo.c sfex_crash.c
    sfex_data.cpp sfex_director.c sfex_disc.c sfex_dma.c sfex_exit_dialog.c sfex_frames.c sfex_gl.c
    sfex_gl_none.c sfex_gl_present.c sfex_gpu.c sfex_gpu_none.c sfex_gte.c sfex_host.cpp
    sfex_hud_gl.c sfex_icon.cpp sfex_input.c sfex_irq.c sfex_jp_stage.c sfex_jp_voice.c
    sfex_kernel.c sfex_kernel_dispatch.c sfex_keybinds.c sfex_loads.c sfex_log.c sfex_memory.c
    sfex_motion.c sfex_netbench.c sfex_options.cpp sfex_pads.cpp sfex_panel.c sfex_port.c
    sfex_practice_stage.c sfex_prof.c sfex_record.c sfex_replay.c sfex_restart.c sfex_saves.cpp
    sfex_settings.cpp sfex_setup.cpp sfex_slim.c sfex_slim_host.cpp sfex_slim_more.c
    sfex_slim_net.c sfex_sound.c sfex_state.c sfex_statelog.c sfex_threads.c sfex_time.c
    sfex_timers.c sfex_training.c sfex_wide.c)
list(TRANSFORM SFEX_PORT PREPEND "src/port/")

# El menu F1 y sus controles (de recomp-ui; src/menu/LICENSE) y la biblioteca que lo dibuja.
set(SFEX_MENU
    src/menu/psx_menu_provider.cpp src/menu/psx_menu_provider_imgui.cpp
    src/menu/psx_menu_controls.cpp src/menu/psx_menu_panel.cpp
    src/menu/recomp_runtime_ui.c src/menu/recomp_runtime_settings.c
    src/menu/psx_binds.c src/menu/psx_pad_binds.c src/menu/pad_binds.c src/menu/launcher_ini.c)
set(SFEX_IMGUI
    imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp
    backends/imgui_impl_sdl3.cpp backends/imgui_impl_opengl3.cpp)
list(TRANSFORM SFEX_IMGUI PREPEND "src/third_party/imgui/")

# Lo que todavia sale de psxrecomp (docs/NATIVO.md). Lo demas lo reemplaza src/port.
set(SFEX_PSXRECOMP
    recompiler/src/ps1_exe_parser.cpp runtime/src/audio_sync.c runtime/src/bios_hle.c
    runtime/src/bios_hle_plan.c runtime/src/crc32.c runtime/src/debug_server_policy.c
    runtime/src/disc_boot_image.cpp runtime/src/disc_identity.cpp runtime/src/disc_path.cpp
    runtime/src/fntrace.c runtime/src/frame_pacing.c runtime/src/game_mode.c
    runtime/src/gpu_render.c runtime/src/gpu_sw_renderer.c runtime/src/host_deadline.c
    runtime/src/host_keymap.c runtime/src/host_osd.c runtime/src/host_overlay.c
    runtime/src/host_time.c runtime/src/load_accel.c runtime/src/memcard.c
    runtime/src/mod_controller_source.c runtime/src/mod_guest_services.c
    runtime/src/mod_pad_transform.c runtime/src/pad_external_input.c runtime/src/pgxp.cpp
    runtime/src/pgxp_session.cpp runtime/src/projection_scale_config.cpp
    runtime/src/psx_bios_backend.c runtime/src/psx_disc_tray.c runtime/src/psx_host_menu.c
    runtime/src/psx_icache.c runtime/src/psx_menu_host.c runtime/src/psx_pad_apply.c
    runtime/src/psx_ram_geometry.c runtime/src/psx_runtime_menu.c runtime/src/psx_savestate_menu.c
    runtime/src/psx_sdl_audio.cpp runtime/src/psx_sha256.c runtime/src/psx_sha256_file.cpp
    runtime/src/psx_stick.c runtime/src/psx_video_timing.c runtime/src/text_source_guard.c
    runtime/src/turbo_loads_gate.c runtime/src/video_telemetry.cpp)
list(TRANSFORM SFEX_PSXRECOMP PREPEND "psxrecomp/")
set(SFEX_CORES
    recomp-audio-core/src/psx_audio.c recomp-image-core/src/cue_sheet.cpp
    recomp-image-core/src/image_reader.cpp recomp-image-core/src/image_sha256.c
    recomp-input-core/src/effects.c recomp-input-core/src/recomp_input.c
    recomp-mod-core/src/rmod_sha256.c recomp-persistence-core/src/atomic_file.c)
list(TRANSFORM SFEX_CORES PREPEND "psxrecomp/external/shared-cores/")

add_executable(sfex2plus ${SFEX_GAME} ${SFEX_PORT} ${SFEX_MENU} ${SFEX_IMGUI} ${SFEX_PSXRECOMP} ${SFEX_CORES})
set_target_properties(sfex2plus PROPERTIES OUTPUT_NAME Street_Fighter_EX2_Plus)

# --- Opciones --------------------------------------------------------------------------
target_include_directories(sfex2plus PRIVATE
    src/menu src/third_party/imgui src/third_party/imgui/backends
    psxrecomp/runtime/include psxrecomp/recompiler/include psxrecomp/recompiler/src
    psxrecomp/recompiler/lib/fmt/include psxrecomp/recompiler/lib/toml11
    psxrecomp/external/shared-cores/mips-recomp-core/include
    psxrecomp/external/shared-cores/recomp-audio-core/include
    psxrecomp/external/shared-cores/recomp-diagnostics-core/include
    psxrecomp/external/shared-cores/recomp-image-core/include
    psxrecomp/external/shared-cores/recomp-input-core/include
    psxrecomp/external/shared-cores/recomp-mod-core/include
    psxrecomp/external/shared-cores/recomp-persistence-core/include
    psxrecomp/external/shared-cores/recomp-presentation-core/include)
target_compile_definitions(sfex2plus PRIVATE
    PSX_WINDOW_TITLE="Street Fighter EX2 Plus"
    # La identidad de estados y repeticiones: fija, para que los guardados sigan abriendo.
    PSX_EXECUTION_PROFILE_CONFIG="${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_execution.h"
    SDL_MAIN_HANDLED PSX_SDL3=1 LNG_SDL3=1 FMT_HEADER_ONLY=1
    RECOMP_LAUNCHER RECOMP_UI_ENABLE_MODS=1        # el menu y los avisos en pantalla
    PSX_MAX_PLAYERS=2 PSX_MEMCARD_SLOTS=2 PSX_EXPECTED_BIOS_STEM=""
    # Como se comporta el codigo traducido: parte de lo que hace que una repeticion sea exacta.
    PSX_ENABLE_BLOCK_CYCLES=1 PSX_NATIVE_CPU_SPANS=1 PSX_NATIVE_STATIC_CALLS=0
    PSX_NATIVE_TAIL_CHAINS=0 PSX_DIRECT_GUEST_MEMORY=0 PSX_NATIVE_PRECISION_SLICES=0
    PSX_PGXP_DATAFLOW=0 PSX_PGXP_DEMAND_REGIONS=0 PSX_PGXP_OPERATIONS=0
    # Sin servidor de depuracion ni historiales.
    PSX_NO_DEBUG_TOOLS=1 PSX_HAS_TCP_DEBUG=0 PSX_HAS_DIAGNOSTIC_RINGS=0
    PSX_NATIVE_HOST_PACING=1 PSX_MOD_DEVELOPER_CHANNEL=1 PSX_MOD_SESSION_RESOURCES=0
    $<$<BOOL:${WIN32}>:NOMINMAX>)
# Los decimales, iguales en todos los compiladores: si no, una repeticion se separa.
target_compile_options(sfex2plus PRIVATE -ffp-contract=off)
target_link_libraries(sfex2plus PRIVATE SDL3::SDL3 chdr-static ZLIB::ZLIB OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS})

# Controles en un hilo aparte (src/port/sfex_pads.h): quienes los leen usan la copia, no SDL.
set_property(SOURCE src/port/sfex_host.cpp src/menu/psx_menu_controls.cpp
                    src/third_party/imgui/backends/imgui_impl_sdl3.cpp APPEND PROPERTY COMPILE_OPTIONS
    -DSFEX_PADS_REPLACE -include "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_pads.h")
# sfex_host.cpp usa cabeceras que psxrecomp guarda junto a sus fuentes.
set_property(SOURCE src/port/sfex_host.cpp APPEND PROPERTY COMPILE_OPTIONS
    -iquote "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp/runtime/src")

# De que version es el ejecutable, para los informes de fallo.
execute_process(COMMAND git log -1 --format=%h\ %cs WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE _build OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT _build)
    set(_build "unknown")
endif()
set_property(SOURCE src/port/sfex_crash.c APPEND PROPERTY COMPILE_DEFINITIONS "SFEX_BUILD=\"${_build}\"")

# --- Windows ---------------------------------------------------------------------------
if(MINGW)
    # Icono y manifiesto. Aparte: windres no entiende las definiciones con comillas.
    enable_language(RC)
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/sfex.rc" CONTENT
"1 ICON \"@CMAKE_CURRENT_SOURCE_DIR@/assets/icon.ico\"
1 24 \"@CMAKE_CURRENT_SOURCE_DIR@/assets/windows.manifest\"
" @ONLY)
    add_library(sfex_rc OBJECT "${CMAKE_BINARY_DIR}/sfex.rc")
    set_property(SOURCE "${CMAKE_BINARY_DIR}/sfex.rc" PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico;${CMAKE_CURRENT_SOURCE_DIR}/assets/windows.manifest")
    target_sources(sfex2plus PRIVATE $<TARGET_OBJECTS:sfex_rc>)
    # Los modulos traducidos pasan el limite de secciones de un .obj corriente.
    target_compile_options(sfex2plus PRIVATE -Wa,-mbig-obj)
    target_link_libraries(sfex2plus PRIVATE bcrypt comdlg32 shell32 winpthread)
    target_link_options(sfex2plus PRIVATE -static -Wl,--stack,67108864
        $<$<CONFIG:Release>:-mwindows>                            # sin ventana de consola
        # Para poner nombre a las direcciones de sfex_crash.txt y del perfil (sfex_prof.c).
        "-Wl,-Map=${CMAKE_BINARY_DIR}/Street_Fighter_EX2_Plus.map")
endif()

# --- Juego en red con GekkoNet, en pausa (docs/NETPLAY_GEKKONET.md) ----------------------
option(SFEX_GEKKONET "Compilar la base del juego en red" OFF)
if(SFEX_GEKKONET)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/GekkoNet/GekkoLib gekkonet EXCLUDE_FROM_ALL)
    target_sources(sfex2plus PRIVATE src/net/sfex_gekko.c src/net/sfex_psx_bridge.c)
    target_include_directories(sfex2plus PRIVATE src/net)
    target_link_libraries(sfex2plus PRIVATE GekkoNet)
    target_compile_definitions(sfex2plus PRIVATE SFEX_GEKKONET=1)
endif()
