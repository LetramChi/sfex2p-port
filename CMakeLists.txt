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
# The wizard (WIZARD_CMAKE_BLOCK / ENABLE_SETUP_WIZARD) is the first-run disc
# picker; releases are compiled from the committed generated/ C, so it never
# needs to generate or rebuild anything on a player's machine.
# Sin el juego en red de psxrecomp (recomp-net, rbengine, lobby): el del port sera
# con GekkoNet (src/net/, SFEX_GEKKONET; docs/NETPLAY_GEKKONET.md). FORCE: un build
# anterior lo dejo en ON.
set(PSX_NETPLAY OFF CACHE BOOL "" FORCE)
unset(SFEX_NETPLAY CACHE)
option(SFEX_GEKKONET "Activar netplay GekkoNet (en pausa)" OFF)
# Sin launcher: el .exe entra directo al juego y, si falta, pide el disco
# (src/port/sfex_setup.cpp). FORCE: un build anterior lo dejo en ON.
set(PSX_RECOMP_UI OFF CACHE BOOL "" FORCE)
unset(RECOMP_UI_ROOT CACHE)
set(PSX_SETUP_WIZARD ON CACHE BOOL
    "Primera vez: pedir el disco" FORCE)
# Video: OpenGL, y software de respaldo. Sin rebobinar durante el juego (retroceder
# en una repeticion no lo usa). FORCE: un build anterior los dejo en ON.
set(PSX_ENABLE_VULKAN OFF CACHE BOOL "" FORCE)
set(PSX_REWIND OFF CACHE BOOL "" FORCE)
# Eligen entre dos variantes de un mismo archivo, y SFEX_SLIM_OUT nombra una. FORCE:
# un build de antes del cambio de psxrecomp guarda PSX_BLOCK_AUDIO en OFF.
set(PSX_EXECUTION_PROFILE ENHANCED CACHE STRING "" FORCE)
set(PSX_BLOCK_AUDIO ON CACHE BOOL "" FORCE)
set(PSX_NATIVE_MEDIA_JOBS ON CACHE BOOL "" FORCE)
# Sin BIOS: el nucleo es del port (src/port/sfex_kernel.c, patch 0025).
set(PSXRECOMP_NO_BIOS ON)

include("${PSXRECOMP_ROOT}/runtime/runtime.cmake")

# El menu F1 y sus controles (de recomp-ui; src/menu/LICENSE) e imgui.
set(SFEX_MENU_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/menu")
set(SFEX_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/third_party/imgui")
set(SFEX_MENU_SOURCES
    "${SFEX_MENU_DIR}/psx_menu_provider.cpp"
    "${SFEX_MENU_DIR}/psx_menu_provider_imgui.cpp"
    "${SFEX_MENU_DIR}/psx_menu_controls.cpp"
    "${SFEX_MENU_DIR}/psx_menu_panel.cpp"
    "${SFEX_MENU_DIR}/recomp_runtime_ui.c"
    "${SFEX_MENU_DIR}/recomp_runtime_settings.c"
    "${SFEX_MENU_DIR}/psx_binds.c"
    "${SFEX_MENU_DIR}/psx_pad_binds.c"
    "${SFEX_MENU_DIR}/pad_binds.c"
    "${SFEX_MENU_DIR}/launcher_ini.c"
    "${SFEX_IMGUI_DIR}/imgui.cpp"
    "${SFEX_IMGUI_DIR}/imgui_draw.cpp"
    "${SFEX_IMGUI_DIR}/imgui_tables.cpp"
    "${SFEX_IMGUI_DIR}/imgui_widgets.cpp"
    "${SFEX_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
    "${SFEX_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp")

psxrecomp_add_game_runtime(psx-runtime
    PRELOADED_MODS_DIR NONE    # las opciones estan en src/port/sfex_options.cpp
    ENABLE_SETUP_WIZARD
    WINDOW_TITLE "Street Fighter EX2 Plus"
    DEFAULT_GAME_CONFIG_PATH "game.toml"
    MAX_PLAYERS 2
    # Paquetes de lo que se quita mas abajo (SFEX_SLIM_OUT).
    EXCLUDE_BUILTIN_MODS psx.integration.debug-server psx.enhancement.hd-textures
                         psx.enhancement.8mb-ram psx.integration.playable-replays
                         psx.enhancement.fast-loading psx.enhancement.cd-speed
                         psx.presentation.bezel
    # LAUNCHER_BOXART "${CMAKE_CURRENT_SOURCE_DIR}/launcher_assets/img/boxart.tga"
    APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico"
    # Committed game C (psxrecomp_cli.py generate; git add generated). Release
    # CI configures with -DPSXRECOMP_REQUIRE_GAME_C=ON so a checkout without
    # it fails instead of building a setup host.
    GEN_MARKER "generated/SLUS_011.05_dispatch.c"
    GEN_FULL_GLOB "generated/SLUS_011.05_full_*.c"
    # Los modulos del disco (personajes, menus, escenarios), dentro del ejecutable:
    # aot/overlays.json dice cuales y donde se cargan; los genera build.sh.
    GAME_OVERLAY_STATIC_C "${CMAKE_CURRENT_SOURCE_DIR}/generated/overlays_static.c"
    CODEGEN_SETUP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/codegen_setup.c"
    # Codigo propio del port.
    EXTRAS_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_options.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_settings.cpp"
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
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_restart.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_host.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_saves.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_slim.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_slim_more.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gte.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_dma.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_timers.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_memory.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_code.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_state.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_record.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_time.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_irq.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_threads.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_slim_net.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_slim_host.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_kernel.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_kernel_dispatch.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_data.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_setup.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_director.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_cd.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_loads.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_statelog.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_log.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_crash.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_icon.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_keybinds.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_netbench.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_prof.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gl.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gl_present.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gl_none.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_pads.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_input.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_sound.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gpu.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_gpu_none.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_disc.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_wide.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_training.c"
        ${SFEX_MENU_SOURCES}
)

# Lo que este juego no usa de psxrecomp sale del build; lo minimo que otros
# archivos les piden esta en src/port/sfex_slim.c (docs/NATIVO.md, "Limpieza").
set(SFEX_SLIM_OUT
    runtime/src/main.cpp
    runtime/src/program_set_lock.c runtime/src/host_executable_identity.cpp
    runtime/src/host_fp_environment.c runtime/src/stderr_async.c
    runtime/src/source_stateio_identity.c runtime/src/cue_sheet.cpp runtime/src/iso_reader.cpp
    runtime/src/guest_cycle_profile.c runtime/src/card_data_writes.c
    runtime/third_party/json11/json11.cpp runtime/src/psx_board.c
    runtime/src/gte.cpp runtime/src/dma_media_jobs.c runtime/src/dma_gpu_ll.c
    runtime/src/timers.c runtime/src/psx_cycles.c runtime/src/interrupts_block_audio.c
    runtime/src/traps.c runtime/src/psx_fiber.c runtime/src/memory.c
    runtime/src/kernel_patch_ranges.c
    runtime/src/dirty_ram_interp.c runtime/src/overlay_loader.c runtime/src/overlay_backend.c
    runtime/src/overlay_path_canon.c runtime/src/overlay_posix.c runtime/src/code_provider.c
    runtime/src/interp_report.c runtime/src/psx_segment_miss.c runtime/src/game_dispatch_compat.c
    runtime/src/boot_state_capture_jobs.c runtime/src/savestate.c runtime/src/mod_snapshot.c
    runtime/src/psx_rewind.c runtime/src/gpu_vram_dirty.c
    runtime/src/replay_session.c runtime/src/replay_file.c runtime/src/replay_identity.c
    runtime/src/replay_frontend.cpp runtime/src/replay_checkpoint.cpp runtime/src/replay_input_scope.c
    runtime/src/replay_recording_policy.c runtime/src/mod_builtin_replay.c
    runtime/src/netplay_state_digest.c
    runtime/src/sio.c runtime/src/spu.c runtime/src/cdrom.c
    runtime/src/gpu.c runtime/src/gpu_gl_renderer.c
    runtime/src/present_thread.c
    runtime/src/presentation_scene.c runtime/src/presentation_draw.c
    runtime/src/gl_batch_policy_lle.c runtime/src/gl_batch_policy_hle.c
    runtime/src/gl_batch_policy_select.c
    runtime/src/debug_server.c runtime/src/debug_bulk_write.c
    runtime/src/tas_checkpoint.c runtime/src/cosim.c
    runtime/src/autocompile.c
    runtime/src/psx_openxr.c
    runtime/src/mdec.c runtime/src/gpu_fmv_hd.c
    runtime/src/text_xlate.cpp
    runtime/src/gpu_hd_textures.cpp runtime/src/hd_texture_pack.cpp
    runtime/src/duckstation_texture_pack.cpp runtime/src/texture_pack_install.cpp
    runtime/src/mod_builtin_hd_textures.c
    runtime/src/overlay_capture.c runtime/src/data_shards.c
    runtime/src/frame_trace.c runtime/src/audio_trace.c
    runtime/src/spu_shadow.c runtime/src/audio_shadow.c
    runtime/src/parity_trace.c runtime/src/device_trace.c
    runtime/src/debug_trace_ranges.c runtime/src/event_ring.c
    runtime/src/host_span_ring.c runtime/src/host_sampler.c
    runtime/src/headroom_counters.c
    runtime/src/bios_phase_report.c runtime/src/card_read_summary.c
    runtime/src/cosim_state.c runtime/src/present_image_ring.c
    runtime/src/live_commands.c
    runtime/src/local_mouse_policy.cpp runtime/src/local_mouse_sdl.cpp
    runtime/src/psx_jogcon_ffb_sdl.cpp
    runtime/src/vr_geometry_math.c runtime/src/vr_pose_math.c
    runtime/src/nd_intro_ot.c
    runtime/src/mod_builtin_ram.c runtime/src/mod_builtin_debug.c
    # segunda tanda: sfex_slim_more.c
    runtime/src/gpu_vk_renderer.c runtime/src/render_thread.c
    runtime/src/render_pass.c runtime/src/render_pass_plan.c runtime/src/render_pass_frame.c
    runtime/src/stereo_shed_policy.c runtime/src/dynamic_resolution.c
    runtime/src/draw_distance.c runtime/src/ws_ui_group.c runtime/src/ws_aspect_cone_math.c
    runtime/src/mod_texture_banks.c runtime/src/native_text.cpp
    runtime/src/mod_media.cpp runtime/src/mod_resident.cpp
    runtime/src/psx_capture.c runtime/src/gpu_render_record.c
    runtime/src/input_replay.c runtime/src/input_replay_format.c
    runtime/src/latency_ring.c runtime/src/gpu_timeline.c runtime/src/host_vblank.c
    runtime/src/guest_tty.c runtime/src/game_options.c runtime/src/color_lut.c
    runtime/src/static_code_validity.c runtime/src/stub_interpreter.c
    # el juego en red: sfex_slim_net.c.
    runtime/src/psx_netplay.c runtime/src/psx_netplay_rb.c runtime/src/psx_netplay_sched.c
    runtime/src/psx_lobby_client.c runtime/src/mod_netplay.c runtime/src/psx_net_pad.c
    runtime/src/netplay_exit_reason.c runtime/src/netplay_host_profile.c
    runtime/src/netplay_host_gate.c runtime/src/netplay_host_cpu_sdl3.c
    runtime/src/netplay_snap_ring.c runtime/src/netplay_input_hist.c
    runtime/src/netplay_bios_settle.c runtime/src/netplay_lan_version.c
    runtime/src/netplay_ice_hub.c runtime/src/host_session_nonce.c
    runtime/src/psx_selfcheck.c
    # las opciones: sfex_options.cpp.
    runtime/src/mod_runtime.cpp runtime/src/mod_packages.cpp runtime/src/legacy_player_settings.cpp
    runtime/src/iso_reader_c.cpp runtime/src/mod_builtin_bezel.c runtime/src/mod_builtin_speed.c
    runtime/src/mod_function_replacements.c runtime/src/func_override.c
    runtime/src/mod_immediate.c runtime/src/mod_internal_resolution.c
    # los ajustes: sfex_settings.cpp.
    recompiler/src/config_loader.cpp runtime/src/host_enhancements.c
    # los informes de fallo: sfex_crash.c.
    runtime/src/crash_trace.c runtime/src/freeze_heartbeat.c runtime/src/freeze_dump_policy.c
    runtime/src/starvation_ring.c runtime/src/start_refusal.c runtime/src/execution_counts.c
    # el icono y las teclas: sfex_icon.cpp, sfex_keybinds.c.
    runtime/src/psx_window_icon.cpp runtime/src/psx_keybinds.c)
# La identidad de estados y repeticiones es del port, no de los fuentes de psxrecomp.
get_target_property(_sfex_defs psx-runtime COMPILE_DEFINITIONS)
list(FILTER _sfex_defs EXCLUDE REGEX "^PSX_EXECUTION_PROFILE_CONFIG=")
# Contaba las instrucciones del juego para el informe de psxrecomp: una suma por cada
# tramo del codigo traducido, en unos 190.000 lugares.
if(NOT "PSX_EXECUTION_COUNTS=1" IN_LIST _sfex_defs)
    message(FATAL_ERROR "PSX_EXECUTION_COUNTS=1 ya no esta en psxrecomp")
endif()
list(REMOVE_ITEM _sfex_defs "PSX_EXECUTION_COUNTS=1")
list(APPEND _sfex_defs
    "PSX_EXECUTION_PROFILE_CONFIG=\"${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_execution.h\"")
set_property(TARGET psx-runtime PROPERTY COMPILE_DEFINITIONS "${_sfex_defs}")
target_include_directories(psx-runtime PRIVATE
    "${SFEX_MENU_DIR}" "${SFEX_IMGUI_DIR}" "${SFEX_IMGUI_DIR}/backends")
# RECOMP_LAUNCHER: en psxrecomp enciende la lista de mods y los avisos en pantalla.
target_compile_definitions(psx-runtime PRIVATE
    RECOMP_LAUNCHER RECOMP_UI_ENABLE_MODS=1 LNG_SDL3=1 SDL_MAIN_HANDLED)
get_target_property(_sfex_sources psx-runtime SOURCES)
foreach(_out ${SFEX_SLIM_OUT})
    set(_left "")
    set(_seen FALSE)
    foreach(_src ${_sfex_sources})
        if(_src STREQUAL "${PSXRECOMP_ROOT}/${_out}")
            set(_seen TRUE)
        else()
            list(APPEND _left "${_src}")
        endif()
    endforeach()
    if(NOT _seen)
        message(FATAL_ERROR "SFEX_SLIM_OUT: ${_out} ya no esta en psxrecomp")
    endif()
    set(_sfex_sources "${_left}")
endforeach()
set_target_properties(psx-runtime PROPERTIES SOURCES "${_sfex_sources}")
# sfex_host.cpp usa cabeceras que psxrecomp guarda junto a sus fuentes.
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_host.cpp" APPEND PROPERTY
    COMPILE_OPTIONS -iquote "${PSXRECOMP_ROOT}/runtime/src")

# De que version es el ejecutable, para los informes de fallo.
execute_process(COMMAND git log -1 --format=%h\ %cs WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE _sfex_build OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT _sfex_build)
    set(_sfex_build "unknown")
endif()
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_crash.c" APPEND PROPERTY
    COMPILE_DEFINITIONS "SFEX_BUILD=\"${_sfex_build}\"")

# Controles en un hilo aparte (src/port/sfex_pads.h): los fuentes que los leen
# durante el juego usan la copia en vez de SDL.
set(_sfex_pads_seen 0)
foreach(_src ${_sfex_sources})
    if(_src MATCHES "/src/port/sfex_host\\.cpp$|/imgui_impl_sdl3\\.cpp$|/psx_menu_controls\\.cpp$")
        math(EXPR _sfex_pads_seen "${_sfex_pads_seen} + 1")
        set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_OPTIONS
            -DSFEX_PADS_REPLACE -include "${CMAKE_CURRENT_SOURCE_DIR}/src/port/sfex_pads.h")
    endif()
endforeach()
if(NOT _sfex_pads_seen EQUAL 3)
    message(FATAL_ERROR "sfex_pads: se esperaban 3 fuentes de controles y hay ${_sfex_pads_seen}")
endif()

# Sin servidor de depuracion ni historiales: en modo desarrollo psxrecomp los
# deja puestos y anotan cada escritura de memoria del juego.
get_target_property(_sfex_defs psx-runtime COMPILE_DEFINITIONS)
foreach(_def PSX_HAS_TCP_DEBUG PSX_HAS_DIAGNOSTIC_RINGS)
    if(NOT "${_def}=1" IN_LIST _sfex_defs)
        message(FATAL_ERROR "${_def}=1 ya no esta en psxrecomp")
    endif()
    list(TRANSFORM _sfex_defs REPLACE "^${_def}=1$" "${_def}=0")
endforeach()
set_target_properties(psx-runtime PROPERTIES COMPILE_DEFINITIONS "${_sfex_defs}")

# Mapa del enlazador junto al exe: el perfil por muestreo (SFEX_PROFILE=1,
# src/port/sfex_prof.c) lo lee para poner nombre a las direcciones.
if(MINGW)
    get_target_property(_sfex_exe psx-runtime OUTPUT_NAME)
    target_link_options(psx-runtime PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/${_sfex_exe}.map")
endif()

# El arte lateral de fabrica lo genera el port (sfex_panel_builtin_art); no
# se copia ninguna imagen junto al exe.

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
