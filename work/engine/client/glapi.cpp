#include "glapi.h"
#ifndef __APPLE__
#define GLAPI_DEFINE(ret, name, ...) ret (*name)(__VA_ARGS__) = nullptr;
GLAPI_FUNCTIONS(GLAPI_DEFINE)
bool glapiLoad(void* (*getProc)(const char*)) {
	bool ok = true;
#define GLAPI_LOAD(ret, name, ...) name = (ret (*)(__VA_ARGS__))getProc(#name); ok = ok && name;
	GLAPI_FUNCTIONS(GLAPI_LOAD)
	return ok;
}
#endif
