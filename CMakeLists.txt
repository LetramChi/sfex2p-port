cmake_minimum_required(VERSION 3.20)
set(PSXRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp" CACHE PATH
    "Path to psxrecomp")
if(NOT EXISTS "${PSXRECOMP_ROOT}/runtime/runtime.cmake")
    message(FATAL_ERROR
        "PSXRecomp runtime is missing: ${PSXRECOMP_ROOT}/runtime/runtime.cmake\n"
        "This project expects the psxrecomp framework checkout at ${PSXRECOMP_ROOT}.\n"
        "Run: git submodule update --init --recursive\n"
        "If psxrecomp/ is not a submodule, set -DPSXRECOMP_ROOT=<path-to-psxrecomp>.")
endif()

project(SFEX2P_Port LANGUAGES C CXX)

# --- Parches propios sobre los submodulos (patches/<submodulo>/*.patch) -----
# Se aplican al configurar, asi un "cmake --build" despues de git pull los
# toma sin volver a correr build.sh. tools/apply_patches.py no toca nada si
# la serie ya esta aplicada; si cambio el commit fijado o algun parche,
# restaura el submodulo y aplica la serie entera.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_FOUND)
    message(FATAL_ERROR "Hace falta Python 3 para aplicar los parches de patches/")
endif()
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/apply_patches.py"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                RESULT_VARIABLE _sfex_patches_rc)
if(NOT _sfex_patches_rc EQUAL 0)
    message(FATAL_ERROR "No se pudieron aplicar los parches de patches/ (ver arriba)")
endif()
# Volver a configurar si cambia un parche.
file(GLOB _sfex_patch_files "${CMAKE_CURRENT_SOURCE_DIR}/patches/*/*.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_sfex_patch_files})

# --- Opt-in product surfaces (OFF by default in the framework) -------------
# Scaffold prompts / flags fill these. Without recomp-ui, PSX_RECOMP_UI is OFF.
# The wizard (WIZARD_CMAKE_BLOCK / ENABLE_SETUP_WIZARD) is the first-run disc
# picker; releases are compiled from the committed generated/ C, so it never
# needs to generate or rebuild anything on a player's machine.
# recomp-ui submodule present (PSX_RECOMP_UI defaults ON).
# Netplay: el de psxrecomp (recomp-net + rbengine, en psxrecomp/lib): rollback,
# LAN, IP directa y lobby en linea. Tiene que quedar fijado ANTES de incluir
# runtime.cmake (ahi se decide si el netplay compila de verdad o como stub).
# SFEX_NETPLAY=OFF lo apaga. El adaptador GekkoNet propio (src/net/,
# SFEX_GEKKONET) queda como alternativa en pausa. Ver docs/NETPLAY_GEKKONET.md.
option(SFEX_NETPLAY "Netplay de psxrecomp (rollback, LAN, lobby)" ON)
if(SFEX_NETPLAY AND EXISTS "${PSXRECOMP_ROOT}/lib/recomp-net/CMakeLists.txt"
   AND EXISTS "${PSXRECOMP_ROOT}/lib/retcomm-rbengine/CMakeLists.txt")
    set(PSX_NETPLAY ON CACHE BOOL "" FORCE)
    set(RECOMP_NET_ROOT "${PSXRECOMP_ROOT}/lib/recomp-net" CACHE PATH "" FORCE)
else()
    set(PSX_NETPLAY OFF CACHE BOOL "" FORCE)
endif()
option(SFEX_GEKKONET "Activar netplay GekkoNet (en pausa)" OFF)
set(PSX_SETUP_WIZARD ON CACHE BOOL
    "Advertise first-run setup wizard + Generate & rebuild in recomp-ui" FORCE)
include("${PSXRECOMP_ROOT}/runtime/runtime.cmake")

# This project's own mod catalog. The FRAMEWORK stages it -- together with its
# builtin psx.* packages -- into <exe-dir>/mods/bundled, and refuses to
# configure if a catalog exists here but is not declared. Shared Internal
# Resolution is included even with a builtin allowlist, enabled at 4x on fresh
# profiles, with 1x..32x choices; do not supply a title-local copy of that id.
# Never copy the catalog by hand: five titles did, and framework 4cc04be3's rename of the staged
# directory broke all five silently (bead beads-eio.3.101).
set(PSX_PRELOADED_MODS "${CMAKE_CURRENT_SOURCE_DIR}/mods/preloaded")
if(NOT IS_DIRECTORY "${PSX_PRELOADED_MODS}")
    set(PSX_PRELOADED_MODS "NONE")
endif()

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR "${PSX_PRELOADED_MODS}"
    ENABLE_NETPLAY_IF_PRESENT

    ENABLE_SETUP_WIZARD
    WINDOW_TITLE "Street Fighter EX2 Plus"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 2
    # LAUNCHER_BOXART "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/boxart.tga"
    APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/psxrecomp.ico"
    # Committed game C (psxrecomp_cli.py generate; git add generated). Release
    # CI configures with -DPSXRECOMP_REQUIRE_GAME_C=ON so a checkout without
    # it fails instead of building a setup host.
    GEN_MARKER "generated/SLUS_011.05_dispatch.c"
    GEN_FULL_GLOB "generated/SLUS_011.05_full_*.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
    # Codigo propio del port (paquete mods/preloaded/packages/sfex.port):
    # salida con confirmacion, cargas rapidas.
    EXTRAS_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_port.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_exit_dialog.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_hud_gl.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_panel.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_combo.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_frames.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_motion.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_replay.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_blood.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_jp_voice.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_jp_stage.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_practice_stage.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_clones.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_autosave.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_saves.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_data.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_director.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_loads.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_statelog.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_log.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_netbench.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_prof.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_wide.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_training.c"
)

# Mapa del enlazador junto al exe: el perfil por muestreo (SFEX_PROFILE=1,
# src/port/sfex_prof.c) lo lee para poner nombre a las direcciones.
if(MINGW)
    get_target_property(_sfex_exe psx-runtime OUTPUT_NAME)
    target_link_options(psx-runtime PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/${_sfex_exe}.map")
endif()

# El arte lateral de fabrica lo genera el port (sfex_panel_builtin_art); no
# se copia ninguna imagen junto al exe.

# Stage runtime configs next to the exe for direct build/ launches. Only copy
# files that exist — never fail POST_BUILD when game_options.toml is absent.
foreach(_PSX_RUNTIME_CONFIG game.toml game_options.toml)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}")
        add_custom_command(TARGET psx-runtime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${_PSX_RUNTIME_CONFIG}"
                "$<TARGET_FILE_DIR:psx-runtime>/${_PSX_RUNTIME_CONFIG}"
            COMMENT "Staging ${_PSX_RUNTIME_CONFIG}"
            VERBATIM)
    endif()
endforeach()

# --- Netplay GekkoNet (propio de este port) ---------------------------------
# Apagado por defecto mientras el puente con el runtime esta en desarrollo.
# Activar con: cmake -DSFEX_GEKKONET=ON ...
if(SFEX_GEKKONET)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/third_party/GekkoNet/GekkoLib"
                     "${CMAKE_CURRENT_BINARY_DIR}/gekkonet" EXCLUDE_FROM_ALL)
    target_sources(psx-runtime PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/net/sfex_gekko.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/net/sfex_psx_bridge.c")
    target_include_directories(psx-runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/net")
    target_link_libraries(psx-runtime PRIVATE GekkoNet)
    target_compile_definitions(psx-runtime PRIVATE SFEX_GEKKONET=1)
endif()
