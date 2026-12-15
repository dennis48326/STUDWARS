cmake_minimum_required(VERSION 3.25)
project(lsw LANGUAGES C CXX)

# LSW: PC port of LEGO Star Wars: The Video Game (GameCube, GL5E4F), built on aurora.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (MSVC)
  add_compile_options(/fp:precise)
else ()
  add_compile_options(-ffp-contract=off -fno-fast-math)
endif ()

# aurora: a local checkout, else the revision the Sims 2 and Splinter Cell ports use, fetched with git.
set(LSW_AURORA_DIR "" CACHE PATH "Local aurora checkout (leave empty to fetch it with git)")
set(LSW_AURORA_TAG "505b5ebc91d585948f41ff5b6ec14694af078891" CACHE STRING "aurora git ref to fetch")

# Reuse already-downloaded dependency sources (aurora, Dawn, SDL3, ...) from the Sims 2 port's build.
set(LSW_DEPS_FROM "Q:/Claude/SIMMY/decomp/build/_deps" CACHE PATH "A build's _deps folder to reuse sources from")
if (LSW_DEPS_FROM AND EXISTS "${LSW_DEPS_FROM}/aurora-src")
  foreach (dep abseil-cpp aurora dawn_prebuilt fmt freetype googletest imgui nlohmann_json nod_prebuilt
               png sdl3_prebuilt sqlite3 tracy xxhash zlib zstd)
    string(TOUPPER "${dep}" DEP)
    if (EXISTS "${LSW_DEPS_FROM}/${dep}-src" AND NOT FETCHCONTENT_SOURCE_DIR_${DEP})
      set(FETCHCONTENT_SOURCE_DIR_${DEP} "${LSW_DEPS_FROM}/${dep}-src" CACHE PATH "" FORCE)
    endif ()
  endforeach ()
  message(STATUS "lsw: reusing dependency sources from ${LSW_DEPS_FROM}")
endif ()

include(FetchContent)
if (LSW_AURORA_DIR)
  add_subdirectory(${LSW_AURORA_DIR} aurora EXCLUDE_FROM_ALL)
else ()
  FetchContent_Declare(aurora
    GIT_REPOSITORY https://github.com/encounter/aurora.git
    GIT_TAG ${LSW_AURORA_TAG}
    SOURCE_SUBDIR lsw-populate-only)
  FetchContent_MakeAvailable(aurora)
  # A downloaded aurora (inside this build folder) gets the port's patches (cmake/LswAuroraPatches.cmake);
  # a tree reused through LSW_DEPS_FROM is another build's and already has them.
  cmake_path(IS_PREFIX CMAKE_BINARY_DIR "${aurora_SOURCE_DIR}" NORMALIZE _lsw_aurora_ours)
  if (_lsw_aurora_ours)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/LswAuroraPatches.cmake)
    lsw_patch_aurora(${aurora_SOURCE_DIR})
  endif ()
  add_subdirectory(${aurora_SOURCE_DIR} ${aurora_BINARY_DIR})
endif ()

# --- generated table of original functions (decomp/analysis) ---
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(LSW_GEN ${CMAKE_CURRENT_SOURCE_DIR}/gen)
set(LSW_ANALYSIS ${CMAKE_CURRENT_SOURCE_DIR}/../analysis CACHE PATH "decomp/analysis")
set(LSW_GENERATOR ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_port.py)
execute_process(COMMAND ${Python3_EXECUTABLE} ${LSW_GENERATOR} ${CMAKE_CURRENT_SOURCE_DIR} ${LSW_ANALYSIS}
                RESULT_VARIABLE _gen_result)
if (NOT _gen_result EQUAL 0)
  message(FATAL_ERROR "gen_port.py failed")
endif ()
add_custom_target(lsw_gen
  COMMAND ${Python3_EXECUTABLE} ${LSW_GENERATOR} ${CMAKE_CURRENT_SOURCE_DIR} ${LSW_ANALYSIS}
  BYPRODUCTS ${LSW_GEN}/original_names.inc
  DEPENDS ${LSW_GENERATOR} ${LSW_ANALYSIS}/names.tsv ${LSW_ANALYSIS}/files.tsv ${LSW_ANALYSIS}/functions.tsv
          ${LSW_ANALYSIS}/calls.tsv
  COMMENT "Regenerating the original-function table")

file(GLOB_RECURSE LSW_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp)
add_executable(lsw ${LSW_SOURCES})
add_dependencies(lsw lsw_gen)
# The port is called Stud Wars (the user's name for it): StudWars.exe. The target stays "lsw".
set_target_properties(lsw PROPERTIES OUTPUT_NAME StudWars)
target_include_directories(lsw PRIVATE include src ${LSW_GEN})
target_link_libraries(lsw PRIVATE aurora::core aurora::gx aurora::main aurora::vi aurora::os aurora::pad
                                  aurora::card aurora::mtx)
if (TARGET SDL3::SDL3)
  target_link_libraries(lsw PRIVATE SDL3::SDL3)
elseif (TARGET SDL3::SDL3-static)
  target_link_libraries(lsw PRIVATE SDL3::SDL3-static)
endif ()
if (WIN32)
  target_link_libraries(lsw PRIVATE dbghelp)
endif ()
# The play log's default folder (platform/playlog.cpp): decomp/playlogs.
target_compile_definitions(lsw PRIVATE "LSW_PLAYLOG_DIR_DEFAULT=\"${CMAKE_CURRENT_SOURCE_DIR}/../playlogs\"")
# The disc image next to the project (decomp/..), used when --iso is not given.
file(GLOB LSW_ISO_CANDIDATES "${CMAKE_CURRENT_SOURCE_DIR}/../../*.iso")
if (LSW_ISO_CANDIDATES)
  list(GET LSW_ISO_CANDIDATES 0 LSW_ISO)
  target_compile_definitions(lsw PRIVATE "LSW_DEFAULT_ISO=\"${LSW_ISO}\"")
endif ()
if (MSVC)
  target_compile_options(lsw PRIVATE /W3 /bigobj /wd4100 /wd4068 /utf-8)
  # LSW_ASAN=ON (a separate build folder): AddressSanitizer on the port's own code, for out-of-bounds reads.
  option(LSW_ASAN "Build lsw with AddressSanitizer" OFF)
  if (LSW_ASAN)
    target_compile_options(lsw PRIVATE /fsanitize=address)
    target_compile_definitions(lsw PRIVATE _DISABLE_STL_ANNOTATION)  # (aurora is built without ASan)
    target_link_options(lsw PRIVATE /INCREMENTAL:NO)
  endif ()
else ()
  target_compile_options(lsw PRIVATE -Wall -Wno-unused-parameter -Wno-unknown-pragmas)
endif ()

# Windows: copy aurora's runtime DLLs (Dawn, SDL3, ...) next to lsw.exe.
if (WIN32)
  if (LSW_AURORA_DIR)
    set(LSW_AURORA_SRC ${LSW_AURORA_DIR})
  else ()
    set(LSW_AURORA_SRC ${aurora_SOURCE_DIR})
  endif ()
  include(${LSW_AURORA_SRC}/cmake/AuroraCopyRuntimeDLLs.cmake)
  aurora_copy_runtime_dlls(lsw)
endif ()
