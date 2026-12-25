#pragma once

#if defined(SSS_STATIC) || (defined(_WIN32) && defined(__MINGW32__))
#  define SSSCORE_EXPORT
#elif defined(_WIN32)
#  if defined(SSSCORE_BUILD)
#    define SSSCORE_EXPORT __declspec(dllexport)
#  else
#    define SSSCORE_EXPORT __declspec(dllimport)
#  endif
#else
#  define SSSCORE_EXPORT __attribute__((visibility("default")))
#endif
