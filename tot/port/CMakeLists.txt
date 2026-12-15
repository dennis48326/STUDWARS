cmake_minimum_required(VERSION 3.25)
project(tot LANGUAGES C CXX)

# TOT: PC port of LEGO Star Wars II: The Original Trilogy (GameCube, GL7E64), built on aurora like Stud Wars
# (decomp/port) but with its own code: nothing here is compiled from decomp/port.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (MSVC)
  add_compile_options(/fp:precise)
else ()
  add_compile_options(-ffp-contract=off -fno-fast-math)
endif ()

set(TOT_AURORA_DIR "" CACHE PATH "Local aurora checkout (leave empty to fetch it with git)")
set(TOT_AURORA_TAG "505b5ebc91d585948f41ff5b6ec14694af078891" CACHE STRING "aurora git ref to fetch (Stud Wars' revision)")
set(TOT_DEPS_FROM "Q:/Claude/SIMMY/decomp/build/_deps" CACHE PATH "A build's _deps folder to reuse sources from")
if (TOT_DEPS_FROM AND EXISTS "${TOT_DEPS_FROM}/aurora-src")
  foreach (dep abseil-cpp aurora dawn_prebuilt fmt freetype googletest imgui nlohmann_json nod_prebuilt
               png sdl3_prebuilt sqlite3 tracy xxhash zlib zstd)
    string(TOUPPER "${dep}" DEP)
    if (EXISTS "${TOT_DEPS_FROM}/${dep}-src" AND NOT FETCHCONTENT_SOURCE_DIR_${DEP})
      set(FETCHCONTENT_SOURCE_DIR_${DEP} "${TOT_DEPS_FROM}/${dep}-src" CACHE PATH "" FORCE)
    endif ()
  endforeach ()
  message(STATUS "tot: reusing dependency sources from ${TOT_DEPS_FROM}")
endif ()

include(FetchContent)
if (TOT_AURORA_DIR)
  add_subdirectory(${TOT_AURORA_DIR} aurora EXCLUDE_FROM_ALL)
else ()
  FetchContent_Declare(aurora
    GIT_REPOSITORY https://github.com/encounter/aurora.git
    GIT_TAG ${TOT_AURORA_TAG}
    SOURCE_SUBDIR tot-populate-only)
  FetchContent_MakeAvailable(aurora)
  # A downloaded aurora gets Stud Wars' patches (the same aurora revision); a reused tree already has them.
  cmake_path(IS_PREFIX CMAKE_BINARY_DIR "${aurora_SOURCE_DIR}" NORMALIZE _tot_aurora_ours)
  if (_tot_aurora_ours)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../../decomp/port/cmake/LswAuroraPatches.cmake)
    lsw_patch_aurora(${aurora_SOURCE_DIR})
  endif ()
  add_subdirectory(${aurora_SOURCE_DIR} ${aurora_BINARY_DIR})
endif ()

# --- generated table of original functions (tot/analysis) ---
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(TOT_GEN ${CMAKE_CURRENT_SOURCE_DIR}/gen)
set(TOT_ANALYSIS ${CMAKE_CURRENT_SOURCE_DIR}/../analysis CACHE PATH "tot/analysis")
set(TOT_GENERATOR ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_port.py)
execute_process(COMMAND ${Python3_EXECUTABLE} ${TOT_GENERATOR} ${CMAKE_CURRENT_SOURCE_DIR} ${TOT_ANALYSIS}
                RESULT_VARIABLE _gen_result)
if (NOT _gen_result EQUAL 0)
  message(FATAL_ERROR "gen_port.py failed")
endif ()
add_custom_target(tot_gen
  COMMAND ${Python3_EXECUTABLE} ${TOT_GENERATOR} ${CMAKE_CURRENT_SOURCE_DIR} ${TOT_ANALYSIS}
  BYPRODUCTS ${TOT_GEN}/original_names.inc
  DEPENDS ${TOT_GENERATOR} ${TOT_ANALYSIS}/names.tsv ${TOT_ANALYSIS}/files.tsv ${TOT_ANALYSIS}/functions.tsv
  COMMENT "Regenerating the original-function table")

file(GLOB_RECURSE TOT_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp)
add_executable(tot ${TOT_SOURCES})
add_dependencies(tot tot_gen)
target_include_directories(tot PRIVATE include src ${TOT_GEN})
target_link_libraries(tot PRIVATE aurora::core aurora::gx aurora::main aurora::vi aurora::os aurora::pad
                                  aurora::card aurora::mtx)
if (TARGET SDL3::SDL3)
  target_link_libraries(tot PRIVATE SDL3::SDL3)
elseif (TARGET SDL3::SDL3-static)
  target_link_libraries(tot PRIVATE SDL3::SDL3-static)
endif ()
if (WIN32)
  target_link_libraries(tot PRIVATE dbghelp)
endif ()
# The disc image next to the project (INDIANA), used when --iso is not given.
file(GLOB TOT_ISO_CANDIDATES "${CMAKE_CURRENT_SOURCE_DIR}/../../*Original Trilogy*.iso")
if (TOT_ISO_CANDIDATES)
  list(GET TOT_ISO_CANDIDATES 0 TOT_ISO)
  target_compile_definitions(tot PRIVATE "TOT_DEFAULT_ISO=\"${TOT_ISO}\"")
endif ()
if (MSVC)
  target_compile_options(tot PRIVATE /W3 /bigobj /wd4100 /wd4068 /utf-8)
else ()
  target_compile_options(tot PRIVATE -Wall -Wno-unused-parameter -Wno-unknown-pragmas)
endif ()

if (WIN32)
  if (TOT_AURORA_DIR)
    set(TOT_AURORA_SRC ${TOT_AURORA_DIR})
  else ()
    set(TOT_AURORA_SRC ${aurora_SOURCE_DIR})
  endif ()
  include(${TOT_AURORA_SRC}/cmake/AuroraCopyRuntimeDLLs.cmake)
  aurora_copy_runtime_dlls(tot)
endif ()
