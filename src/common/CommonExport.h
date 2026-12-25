#pragma once

#if defined(SSS_STATIC) || (defined(_WIN32) && defined(__MINGW32__))
#  define SSSCOMMON_EXPORT
#elif defined(_WIN32)
#  if defined(SSSCOMMON_BUILD)
#    define SSSCOMMON_EXPORT __declspec(dllexport)
#  else
#    define SSSCOMMON_EXPORT __declspec(dllimport)
#  endif
#else
#  define SSSCOMMON_EXPORT __attribute__((visibility("default")))
#endif
