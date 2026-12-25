#pragma once

#if defined(SSS_STATIC) || (defined(_WIN32) && defined(__MINGW32__))
#  define SSSENGINE_EXPORT
#elif defined(_WIN32)
#  if defined(SSSENGINE_BUILD)
#    define SSSENGINE_EXPORT __declspec(dllexport)
#  else
#    define SSSENGINE_EXPORT __declspec(dllimport)
#  endif
#else
#  define SSSENGINE_EXPORT __attribute__((visibility("default")))
#endif
