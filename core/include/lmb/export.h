#pragma once

// LMB_API marks the symbols exported from lmb_core.
// LMB_BUILDING is set while compiling the library itself, LMB_SHARED whenever
// lmb_core is a shared library (CMake sets both automatically).

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(LMB_SHARED)
#    if defined(LMB_BUILDING)
#      define LMB_API __declspec(dllexport)
#    else
#      define LMB_API __declspec(dllimport)
#    endif
#  else
#    define LMB_API
#  endif
#else
#  if defined(LMB_SHARED) && defined(LMB_BUILDING)
#    define LMB_API __attribute__((visibility("default")))
#  else
#    define LMB_API
#  endif
#endif
