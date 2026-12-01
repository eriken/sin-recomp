#ifndef SIN_MACOS_COMPAT_H
#define SIN_MACOS_COMPAT_H
#include <stdint.h>
#ifdef __cplusplus
#include <new>
#endif
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#ifndef _WIN32
#define stricmp strcasecmp
#define strcmpi strcasecmp
#define __min(a,b) (((a)<(b))?(a):(b))
#define strnicmp strncasecmp
#endif
#endif
