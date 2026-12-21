# Applies our changes to the pinned fear-vr checkout (MIT) at configure time:
# host/patches/*.patch, in order. Used by both the mod and the host build,
# because the mod shares fear-vr's protocol.h. See THIRD_PARTY_NOTICES.md.
#
# Patches may touch the same lines (0003 and 0004 both change the eye
# shader), so they are not checked one by one: when the set of patches
# changes, the checkout's files are reset to the pinned commit and every
# patch is applied again in order. A stamp file remembers the applied set.
find_package(Git REQUIRED)
set(_fearvr ${CMAKE_CURRENT_LIST_DIR}/../third_party/fear-vr)
file(GLOB _patches ${CMAKE_CURRENT_LIST_DIR}/../host/patches/*.patch)
list(SORT _patches)
set(_sig "")
foreach(_p IN LISTS _patches)
  file(SHA1 ${_p} _h)
  get_filename_component(_n ${_p} NAME)
  string(APPEND _sig "${_n} ${_h}\n")
endforeach()
set(_stamp ${_fearvr}/.git/lhobvr-patches-applied)
set(_old "")
if(EXISTS ${_stamp})
  file(READ ${_stamp} _old)
endif()
if(NOT _old STREQUAL _sig)
  # only files the patches changed are tracked changes; reset them
  execute_process(COMMAND ${GIT_EXECUTABLE} -C ${_fearvr} checkout -- . RESULT_VARIABLE _r)
  if(NOT _r EQUAL 0)
    message(FATAL_ERROR "Could not reset third_party/fear-vr to its pinned files")
  endif()
  foreach(_p IN LISTS _patches)
    execute_process(COMMAND ${GIT_EXECUTABLE} -C ${_fearvr} apply ${_p} RESULT_VARIABLE _r)
    if(NOT _r EQUAL 0)
      message(FATAL_ERROR "Could not apply ${_p} to third_party/fear-vr (is it at the pinned commit 85b3af1?)")
    endif()
    message(STATUS "fear-vr: applied ${_p}")
  endforeach()
  file(WRITE ${_stamp} "${_sig}")
endif()
