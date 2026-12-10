cmake_minimum_required(VERSION 3.16)
project(vvvvvv LANGUAGES C CXX)

if(NOT AMIGA OR NOT M68K_CPU STREQUAL "68000")
  message(FATAL_ERROR "Use the Bartman toolchain and -DM68K_CPU=68000")
endif()
set(CMAKE_C_STANDARD 11)
set(ACE_DIR "$ENV{HOME}/ace/ACE" CACHE PATH "ACE checkout (tested at 5feb792)")
set(VVVVVV_DATA "$ENV{VVVVVV_DATA}" CACHE PATH "Original VVVVVV data directory")
if(NOT VVVVVV_DATA)
  set(VVVVVV_DATA "$ENV{HOME}/vvvvvv-data/data")
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(TOOLS "${REPO_ROOT}/amiga/tools")
set(LEVEL_DIR "${CMAKE_CURRENT_BINARY_DIR}/levels")
set(DATA_DIR "${CMAKE_CURRENT_BINARY_DIR}/data")
file(GLOB LEVEL_SOURCES CONFIGURE_DEPENDS
  "${REPO_ROOT}/desktop_version/src/Spacestation2.cpp"
  "${REPO_ROOT}/desktop_version/src/Otherlevel.cpp"
  "${REPO_ROOT}/desktop_version/src/Labclass.cpp"
  "${REPO_ROOT}/desktop_version/src/WarpClass.cpp"
  "${REPO_ROOT}/desktop_version/src/Finalclass.cpp"
  "${REPO_ROOT}/desktop_version/src/Tower.cpp")
file(GLOB GFX_TOOLS CONFIGURE_DEPENDS "${TOOLS}/gfx/*.py")
file(GLOB SOURCE_PNGS CONFIGURE_DEPENDS "${VVVVVV_DATA}/graphics/*.png")
# the font comes from the game's own fonts/font.png (make_masks.py)
list(APPEND SOURCE_PNGS "${REPO_ROOT}/desktop_version/fonts/font.png")
add_custom_command(
  OUTPUT "${LEVEL_DIR}/rooms.pak" "${LEVEL_DIR}/rooms.json"
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/levels/extract_rooms.py"
          --src "${REPO_ROOT}/desktop_version/src" --out "${LEVEL_DIR}"
  DEPENDS "${TOOLS}/levels/extract_rooms.py" ${LEVEL_SOURCES}
  VERBATIM)
set(GFX_OUTPUTS "${DATA_DIR}/rooms.pak" "${DATA_DIR}/roomgfx.pak" "${DATA_DIR}/finalpal.bin"
  "${DATA_DIR}/tiles0.bin" "${DATA_DIR}/tiles1.bin" "${DATA_DIR}/tiles2.bin"
  "${DATA_DIR}/tower.bin"
  "${DATA_DIR}/sprites.bin" "${DATA_DIR}/flipsprites.bin" "${DATA_DIR}/font.bin"
  "${DATA_DIR}/teleporter.bin" "${DATA_DIR}/minimap.bin"
  "${DATA_DIR}/gamecomplete.bin" "${DATA_DIR}/levelcomplete.bin"
  "${DATA_DIR}/flipgamecomplete.bin" "${DATA_DIR}/fliplevelcomplete.bin"
  "${DATA_DIR}/ending.bin" "${DATA_DIR}/elephant.bin")
add_custom_command(
  OUTPUT ${GFX_OUTPUTS}
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/gfx/make_tiles.py"
          --levels "${LEVEL_DIR}" --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/gfx/make_masks.py"
          --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/gfx/make_images.py"
          --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/gfx/validate_gfx.py"
          --levels "${LEVEL_DIR}" --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  DEPENDS "${LEVEL_DIR}/rooms.pak" "${LEVEL_DIR}/rooms.json" ${GFX_TOOLS} ${SOURCE_PNGS}
  VERBATIM)
# Extra per-tile masks for tiles that are not in any room map (text box frames, platforms...)
set(MASK_OUTPUTS "${DATA_DIR}/tilemask0.bin" "${DATA_DIR}/tilemask1.bin" "${DATA_DIR}/tilemask2.bin")
add_custom_command(
  OUTPUT ${MASK_OUTPUTS}
  COMMAND "${Python3_EXECUTABLE}" "${REPO_ROOT}/amiga/port/tools/make_tilemasks.py"
          --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  DEPENDS "${REPO_ROOT}/amiga/port/tools/make_tilemasks.py" ${SOURCE_PNGS}
  VERBATIM)
# Audio: 28 sound effects (.sfx) and the streamed music (.v6m, needs ffmpeg; skipped without it)
find_program(FFMPEG ffmpeg)
set(AUDIO_OUTPUTS "${DATA_DIR}/sfx/manifest.txt")
add_custom_command(
  OUTPUT ${AUDIO_OUTPUTS}
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/audio/make_sfx.py" --data "${VVVVVV_DATA}" --out "${DATA_DIR}"
  COMMAND "${CMAKE_COMMAND}" -DFFMPEG=${FFMPEG} -DPY=${Python3_EXECUTABLE}
          -DSCRIPT=${TOOLS}/audio/make_music.py -DDATA=${VVVVVV_DATA} -DOUT=${DATA_DIR}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/music.cmake"
  DEPENDS "${TOOLS}/audio/make_sfx.py" "${TOOLS}/audio/make_music.py"
  VERBATIM)
add_custom_target(vvvvvv_assets ALL DEPENDS ${GFX_OUTPUTS} ${MASK_OUTPUTS} ${AUDIO_OUTPUTS})

# External checkout, no submodule/symlink or modifications to ACE.
add_subdirectory("${ACE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/ace")

# ---------------------------------------------------------------- roombrowser.exe
# The Phase 1 room browser (tiles + mono bob), unchanged behaviour.
add_executable(roombrowser.elf src/amiga/main.c src/core/roompack.c)
target_include_directories(roombrowser.elf PRIVATE src/core)
target_compile_options(roombrowser.elf PRIVATE -Wall -Wextra)
target_link_options(roombrowser.elf PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/roombrowser.map")
target_link_libraries(roombrowser.elf ace)
add_dependencies(roombrowser.elf vvvvvv_assets)
add_custom_command(TARGET roombrowser.elf POST_BUILD
  COMMAND "${ELF2HUNK}" "$<TARGET_FILE:roombrowser.elf>" "${CMAKE_CURRENT_BINARY_DIR}/roombrowser.exe"
  VERBATIM)

# ---------------------------------------------------------------- vvvvvv.exe
# The ORIGINAL game logic (desktop_version/src, see amiga/port) + compat layer + Amiga platform.
set(PORT_DIR "${REPO_ROOT}/amiga/port")
set(VIEW_DIR "${CMAKE_CURRENT_BINARY_DIR}/view")
set(PLATFORM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/platform")
# Level classes (rooms moved to rooms.pak) generated at configure time, then the source view:
# symlinks to desktop_version/src overridden by amiga/port/src, generated levels and
# src/platform/overrides (Amiga FileSystemUtils / GraphicsResources / Vlogging).
execute_process(COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/levels/extract_rooms.py"
  --src "${REPO_ROOT}/desktop_version/src" --out "${LEVEL_DIR}" RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "extract_rooms.py failed")
endif()
file(GLOB PORT_SRC_FILES CONFIGURE_DEPENDS "${PORT_DIR}/src/*" "${PLATFORM_DIR}/overrides/*")
execute_process(COMMAND sh "${PORT_DIR}/host/mkview.sh" "${REPO_ROOT}" "${VIEW_DIR}" "${LEVEL_DIR}"
  "${PLATFORM_DIR}/overrides" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "mkview.sh failed")
endif()

set(LOGIC_CPP CWrappers preloader Ent Entity Map Logic Game Script Scripts TerminalScripts Input
  Textbox BlockV UtilityClass Render RenderFixed Graphics GraphicsUtil)
set(LEVEL_CPP Spacestation2 Otherlevel Labclass WarpClass Finalclass Tower)
set(PLATFORM_CPP main BinaryBlob ButtonGlyphs GraphicsResources FileSystemUtils Music KeyPoll Screen
  Localization Font CustomLevels Editor PortStubs GameSave)
set(LOGIC_C UTF8 VFormat Xoshiro GlitchrunnerMode DeferCallbacks)
set(PLATFORM_C Network Vlogging)
set(GAME_CXX_SRCS)
foreach(f ${LOGIC_CPP} ${LEVEL_CPP} ${PLATFORM_CPP})
  list(APPEND GAME_CXX_SRCS "${VIEW_DIR}/${f}.cpp")
endforeach()
set(GAME_C_SRCS)
foreach(f ${LOGIC_C} ${PLATFORM_C})
  list(APPEND GAME_C_SRCS "${VIEW_DIR}/${f}.c")
endforeach()
list(APPEND GAME_C_SRCS src/core/roompack.c)
set(AMIGA_SRCS
  ${PLATFORM_DIR}/amiga_main.c ${PLATFORM_DIR}/amiga_libc.c ${PLATFORM_DIR}/vvv_alloc.c ${PLATFORM_DIR}/amiga_sys.c ${PLATFORM_DIR}/amiga_fs.c ${PLATFORM_DIR}/hw.c
  ${PLATFORM_DIR}/prof.c ${PLATFORM_DIR}/prof_isr.c ${PLATFORM_DIR}/stack_switch.c ${PLATFORM_DIR}/amiga_new.cpp ${PLATFORM_DIR}/sdl_amiga.cpp src/audio/paula.c)

add_executable(vvvvvv.elf ${GAME_CXX_SRCS} ${GAME_C_SRCS} ${AMIGA_SRCS})
target_include_directories(vvvvvv.elf PRIVATE src/core src/audio ${PLATFORM_DIR}
  "${PORT_DIR}/compat" "${VIEW_DIR}")
# Port options for the moving backgrounds (starfield of the space station, final stretch):
# none at all (default, cheapest), or sliding vertical lines on hardware sprites
option(VVV_NO_STARFIELD "No starfield background (plain black)" ON)
option(VVV_STAR_LINES "Background lines instead of the starfield" OFF)
target_compile_definitions(vvvvvv.elf PRIVATE VVV_PORT VVV_AMIGA)
if(VVV_NO_STARFIELD)
  target_compile_definitions(vvvvvv.elf PRIVATE VVV_NO_STARFIELD)
endif()
if(VVV_STAR_LINES)
  target_compile_definitions(vvvvvv.elf PRIVATE VVV_STAR_LINES)
endif()
option(VVV_PERF_OVERLAY "Show the logic/render raster-line overlay from the start (F10/Help toggles)" OFF)
# prof_isr.c holds a top-level asm interrupt wrapper that LTO cannot see into.
set_source_files_properties(${PLATFORM_DIR}/prof_isr.c ${PLATFORM_DIR}/stack_switch.c
  PROPERTIES COMPILE_OPTIONS "-fno-lto;-fno-whole-program")
option(VVV_PROFILE "Sampling profiler: 9 resets, 0 writes profile.bin (amiga/tools/prof_report.py)" OFF)
if(VVV_PROFILE)
  target_compile_definitions(vvvvvv.elf PRIVATE VVV_PROFILE)
endif()
option(VVV_HW_PROF "Per-primitive raster timing in the renderer (shown on the perf overlay)" OFF)
if(VVV_HW_PROF)
  target_compile_definitions(vvvvvv.elf PRIVATE VVV_HW_PROF)
endif()
if(VVV_PERF_OVERLAY)
  target_compile_definitions(vvvvvv.elf PRIVATE VVV_OVERLAY_DEFAULT=1)
endif()
set(VVV_CXX_FLAGS -std=c++17 -nostdinc++ -ffreestanding -fno-exceptions -fno-rtti
  -fno-threadsafe-statics -fno-use-cxa-atexit -w -Os)
target_compile_options(vvvvvv.elf PRIVATE
  $<$<COMPILE_LANGUAGE:CXX>:${VVV_CXX_FLAGS}>
  $<$<COMPILE_LANGUAGE:C>:-Os>)
# Hot game-logic files: speed over size (option to compare in the profiler)
option(VVV_HOT_O2 "Compile Entity/Map/Logic/Ent at -O2 instead of -Os" ON)
if(VVV_HOT_O2)
  foreach(f Entity Map Logic Ent Tower)
    set_property(SOURCE "${VIEW_DIR}/${f}.cpp" APPEND PROPERTY COMPILE_OPTIONS "-O2")
  endforeach()
endif()
# Level classes call roompack_get/load through the platform wrappers (room id -> graphics record).
foreach(f ${LEVEL_CPP})
  set_source_files_properties("${VIEW_DIR}/${f}.cpp" PROPERTIES COMPILE_OPTIONS
    "-include;${CMAKE_CURRENT_SOURCE_DIR}/src/core/roompack.h;-Droompack_get=vvv_roompack_get;-Droompack_load=vvv_roompack_load")
endforeach()
target_link_options(vvvvvv.elf PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/vvvvvv.map")
target_link_libraries(vvvvvv.elf ace)
add_dependencies(vvvvvv.elf vvvvvv_assets)
add_custom_command(TARGET vvvvvv.elf POST_BUILD
  COMMAND "${ELF2HUNK}" "$<TARGET_FILE:vvvvvv.elf>" "${CMAKE_CURRENT_BINARY_DIR}/vvvvvv.exe"
  VERBATIM)

# ---------------------------------------------------------------- vvvbench.elf (profiling)
# Bare-metal build of the same game code for amiga/tools/m68kprof (Musashi cycle profiler):
# display stubs, files through the profiler's host port. Not an Amiga executable.
option(VVV_BENCH "Build vvvbench.elf for the m68kprof cycle profiler" OFF)
if(VVV_BENCH)
  set(BENCH_DIR "${REPO_ROOT}/amiga/tools/m68kprof/guest")
  add_executable(vvvbench.elf ${GAME_CXX_SRCS} ${GAME_C_SRCS}
    ${PLATFORM_DIR}/amiga_libc.c ${PLATFORM_DIR}/vvv_alloc.c ${PLATFORM_DIR}/amiga_new.cpp
    ${PLATFORM_DIR}/sdl_amiga.cpp ${BENCH_DIR}/bench.c)
  target_include_directories(vvvbench.elf PRIVATE src/core src/audio ${PLATFORM_DIR}
    "${PORT_DIR}/compat" "${VIEW_DIR}")
  target_compile_definitions(vvvbench.elf PRIVATE VVV_PORT VVV_AMIGA VVV_BENCH)
  target_compile_options(vvvbench.elf PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${VVV_CXX_FLAGS}>
    $<$<COMPILE_LANGUAGE:C>:-Os>)
  target_link_options(vvvbench.elf PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/vvvbench.map")
  target_link_libraries(vvvbench.elf ace)
  add_dependencies(vvvbench.elf vvvvvv_assets)
endif()
