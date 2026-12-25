#pragma once

#if defined(SSS_STATIC) || (defined(_WIN32) && defined(__MINGW32__))
#  define SSSAPP_EXPORT
#elif defined(_WIN32)
#  if defined(SSSAPP_BUILD)
#    define SSSAPP_EXPORT __declspec(dllexport)
#  else
#    define SSSAPP_EXPORT __declspec(dllimport)
#  endif
#else
#  define SSSAPP_EXPORT __attribute__((visibility("default")))
#endif
