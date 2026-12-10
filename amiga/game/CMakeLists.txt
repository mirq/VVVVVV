cmake_minimum_required(VERSION 3.16)
project(vvvvvv LANGUAGES C)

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
add_custom_command(
  OUTPUT "${LEVEL_DIR}/rooms.pak" "${LEVEL_DIR}/rooms.json"
  COMMAND "${Python3_EXECUTABLE}" "${TOOLS}/levels/extract_rooms.py"
          --src "${REPO_ROOT}/desktop_version/src" --out "${LEVEL_DIR}"
  DEPENDS "${TOOLS}/levels/extract_rooms.py" ${LEVEL_SOURCES}
  VERBATIM)
set(GFX_OUTPUTS "${DATA_DIR}/rooms.pak" "${DATA_DIR}/roomgfx.pak"
  "${DATA_DIR}/tiles0.bin" "${DATA_DIR}/tiles1.bin" "${DATA_DIR}/tiles2.bin"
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
add_custom_target(vvvvvv_assets ALL DEPENDS ${GFX_OUTPUTS})

# External checkout, no submodule/symlink or modifications to ACE.
add_subdirectory("${ACE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/ace")
# Explicit sources: independent audio/logic work is intentionally not pulled in.
add_executable(vvvvvv.elf src/amiga/main.c src/core/roompack.c)
target_include_directories(vvvvvv.elf PRIVATE src/core)
target_compile_options(vvvvvv.elf PRIVATE -Wall -Wextra)
target_link_options(vvvvvv.elf PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/vvvvvv.map")
target_link_libraries(vvvvvv.elf ace)
add_dependencies(vvvvvv.elf vvvvvv_assets)
add_custom_command(TARGET vvvvvv.elf POST_BUILD
  COMMAND "${ELF2HUNK}" "$<TARGET_FILE:vvvvvv.elf>" "${CMAKE_CURRENT_BINARY_DIR}/vvvvvv.exe"
  VERBATIM)
