#pragma once

#if defined(SSS_STATIC) || (defined(_WIN32) && defined(__MINGW32__))
#  define SSSIO_EXPORT
#elif defined(_WIN32)
#  if defined(SSSIO_BUILD)
#    define SSSIO_EXPORT __declspec(dllexport)
#  else
#    define SSSIO_EXPORT __declspec(dllimport)
#  endif
#else
#  define SSSIO_EXPORT __attribute__((visibility("default")))
#endif
