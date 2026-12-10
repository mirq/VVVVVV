cmake_minimum_required(VERSION 3.10)
project(vvvvvv_host C CXX)

# Headless host build of the ORIGINAL VVVVVV game logic against the compat layer.
#   -DVVV_VFLOAT_FLOAT=ON  : vfloat = float (reference build)
#   default                : vfloat = 16.16 fixed point
option(VVV_VFLOAT_FLOAT "vfloat is plain float (reference build)" OFF)

get_filename_component(PORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(REPO_DIR "${PORT_DIR}/../.." ABSOLUTE)
set(VIEW_DIR "${CMAKE_BINARY_DIR}/view")
set(GEN_DIR "${CMAKE_BINARY_DIR}/levels")
set(CORE_DIR "${REPO_DIR}/amiga/game/src/core")

# 1. level classes + rooms.pak (configure time; re-run cmake after changing the extractor)
execute_process(COMMAND python3 ${REPO_DIR}/amiga/tools/levels/extract_rooms.py
    --src ${REPO_DIR}/desktop_version/src --out ${GEN_DIR}
    RESULT_VARIABLE rc OUTPUT_QUIET)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "extract_rooms.py failed")
endif()
# 2. source view: symlinks to desktop_version/src, overridden by amiga/port/src and the generated levels
file(GLOB PORT_SRC CONFIGURE_DEPENDS ${PORT_DIR}/src/*)
execute_process(COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/mkview.sh ${REPO_DIR} ${VIEW_DIR} ${GEN_DIR}
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "mkview.sh failed")
endif()

set(LOGIC_CPP
    CWrappers preloader Ent Entity Map Logic Game Script Scripts TerminalScripts Input Textbox BlockV
    UtilityClass Render RenderFixed Graphics GraphicsUtil
    Spacestation2 Otherlevel Labclass WarpClass Finalclass Tower)
set(LOGIC_C UTF8 VFormat Xoshiro GlitchrunnerMode DeferCallbacks)
# replaced platform files (amiga/port/src)
set(PLATFORM_CPP main BinaryBlob ButtonGlyphs GraphicsResources FileSystemUtils Music KeyPoll Screen Localization Font
    CustomLevels Editor PortStubs GameSave)
set(PLATFORM_C Network Vlogging)

set(SRCS)
foreach(f ${LOGIC_CPP} ${PLATFORM_CPP})
    list(APPEND SRCS ${VIEW_DIR}/${f}.cpp)
endforeach()
foreach(f ${LOGIC_C} ${PLATFORM_C})
    list(APPEND SRCS ${VIEW_DIR}/${f}.c)
endforeach()
list(APPEND SRCS ${CORE_DIR}/roompack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/host_main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/sdl_backend.cpp)

# lodepng (git submodule third_party/lodepng, or ACE's copy) in a normal-libstdc++ library
set(LODEPNG_CANDIDATES ${REPO_DIR}/third_party/lodepng $ENV{LODEPNG_DIR} $ENV{HOME}/ace/ACE/tools/src/common)
foreach(d ${LODEPNG_CANDIDATES})
    if(NOT LODEPNG_DIR AND EXISTS ${d}/lodepng.cpp)
        set(LODEPNG_DIR ${d})
    endif()
endforeach()
if(NOT LODEPNG_DIR)
    message(FATAL_ERROR "lodepng.cpp not found (init the submodule or set LODEPNG_DIR)")
endif()
# copy: ACE's directory also has an endian.h that would shadow the system one
file(COPY ${LODEPNG_DIR}/lodepng.cpp ${LODEPNG_DIR}/lodepng.h DESTINATION ${CMAKE_BINARY_DIR}/lodepng)
add_library(vvv_png STATIC ${CMAKE_BINARY_DIR}/lodepng/lodepng.cpp ${CMAKE_CURRENT_SOURCE_DIR}/png_host.cpp)
target_include_directories(vvv_png PRIVATE ${CMAKE_BINARY_DIR}/lodepng)
set_target_properties(vvv_png PROPERTIES CXX_STANDARD 17)
target_compile_options(vvv_png PRIVATE -w -O2)

add_executable(vvvvvv_host ${SRCS})
target_compile_definitions(vvvvvv_host PRIVATE VVV_PORT "VVV_DEFAULT_PAK=\"${GEN_DIR}/rooms.pak\"")
if(VVV_VFLOAT_FLOAT)
    target_compile_definitions(vvvvvv_host PRIVATE VVV_VFLOAT_FLOAT)
endif()
target_include_directories(vvvvvv_host PRIVATE ${PORT_DIR}/compat ${VIEW_DIR} ${CORE_DIR})
set_target_properties(vvvvvv_host PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
# our own <vector>/<string>/<map>: keep libstdc++'s out; no exceptions/RTTI like the Amiga build
target_compile_options(vvvvvv_host PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-nostdinc++ -fno-exceptions -fno-rtti>
    -w -O1 -g)
# rooms.pak consumer: Tower/level classes call into roompack
set_source_files_properties(
    ${VIEW_DIR}/Spacestation2.cpp ${VIEW_DIR}/Otherlevel.cpp ${VIEW_DIR}/Labclass.cpp
    ${VIEW_DIR}/WarpClass.cpp ${VIEW_DIR}/Finalclass.cpp ${VIEW_DIR}/Tower.cpp
    PROPERTIES COMPILE_OPTIONS "-include;${CORE_DIR}/roompack.h")
target_link_libraries(vvvvvv_host PRIVATE vvv_png -lstdc++ -lm)
