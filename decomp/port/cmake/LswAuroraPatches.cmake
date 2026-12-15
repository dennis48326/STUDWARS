# Stud Wars: the changes this port builds with in aurora, applied to a downloaded aurora tree at configure time.
#
# The patches in cmake/aurora_patches are the Sims 2 port's (Q:/Claude/SIMMY/decomp/port/cmake/aurora_patches,
# a `git diff` each against LSW_AURORA_TAG). Locally the port reuses the Sims 2 build's aurora tree, which has
# them already; a fresh clone downloads aurora, and these bring it to the same source. The port itself needs
# 0003 (aurora_card_set_base_dir, card.h: LSW_MEMCARD_DIR); the rest come along so every build compiles the
# same aurora.
#
# Each patch is applied once, in name order. Applied patches are listed in <aurora>/.lsw_patches (name and
# SHA1); a patch that isn't listed but reverses cleanly is already in the tree and is skipped. A patch that
# neither applies nor is already applied stops the configure with a message.

function(lsw_patch_aurora source_dir)
  file(GLOB _patches ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/aurora_patches/*.patch)
  list(SORT _patches)
  if (NOT _patches)
    return()
  endif ()
  find_package(Git QUIET)
  if (NOT GIT_FOUND)
    message(FATAL_ERROR "lsw: git is needed to apply the aurora patches in cmake/aurora_patches")
  endif ()
  set(_stamp ${source_dir}/.lsw_patches)
  set(_done "")
  if (EXISTS ${_stamp})
    file(STRINGS ${_stamp} _done)
  endif ()
  foreach (_patch IN LISTS _patches)
    get_filename_component(_name ${_patch} NAME)
    file(SHA1 ${_patch} _sha)
    if ("${_name} ${_sha}" IN_LIST _done)
      continue()
    endif ()
    execute_process(COMMAND ${GIT_EXECUTABLE} apply --reverse --check --ignore-whitespace ${_patch}
                    WORKING_DIRECTORY ${source_dir} RESULT_VARIABLE _applied OUTPUT_QUIET ERROR_QUIET)
    if (_applied EQUAL 0)
      message(STATUS "lsw: aurora patch ${_name} is applied")
    else ()
      execute_process(COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace ${_patch}
                      WORKING_DIRECTORY ${source_dir} RESULT_VARIABLE _result ERROR_VARIABLE _error)
      if (NOT _result EQUAL 0)
        message(FATAL_ERROR "lsw: cannot apply ${_patch} to ${source_dir}:\n${_error}\n"
                            "The aurora tree must be LSW_AURORA_TAG (${LSW_AURORA_TAG}) without local changes "
                            "(delete the build folder's _deps\\aurora-src and _deps\\aurora-subbuild to download it again).")
      endif ()
      message(STATUS "lsw: applied aurora patch ${_name}")
    endif ()
    list(APPEND _done "${_name} ${_sha}")
    list(JOIN _done "\n" _text)
    file(WRITE ${_stamp} "${_text}\n")
  endforeach ()
endfunction()
