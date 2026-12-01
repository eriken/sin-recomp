/* Extra shims so the SiN gameplay code also builds with GCC on Linux
   (used for fast headless engine testing; macOS builds use clang). */
#ifndef SIN_GCC_COMPAT_H
#define SIN_GCC_COMPAT_H
#include "compat.h"
#ifndef __clang__
#define __cdecl
#endif
#endif
