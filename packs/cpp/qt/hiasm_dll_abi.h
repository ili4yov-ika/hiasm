#pragma once

#include <stdint.h>

#if defined(HIASM_DLL_BUILD) && defined(_WIN32)
#define HIASM_DLL_EXPORT __declspec(dllexport)
#elif defined(HIASM_DLL_BUILD)
#define HIASM_DLL_EXPORT __attribute__((visibility("default")))
#else
#define HIASM_DLL_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Native HiAsm library ABI v1. Strings are NUL-terminated UTF-8. Values are
// borrowed until the caller copies them, and callbacks are synchronous.
enum HiasmDllType {
    HIASM_DLL_NULL = 0,
    HIASM_DLL_INTEGER = 1, // int32_t
    HIASM_DLL_STRING = 2,
    HIASM_DLL_REAL = 7     // double
};

typedef struct HiasmDllValue {
    uint8_t type;
    const void *data;
} HiasmDllValue;

typedef void (*HiasmDllCallback)(void *host, const char *point, HiasmDllValue *value);

HIASM_DLL_EXPORT void *hiasm_dll_open_v1(void *host, HiasmDllCallback emitEvent, HiasmDllCallback readData);
HIASM_DLL_EXPORT void hiasm_dll_close_v1(void *instance);
HIASM_DLL_EXPORT void hiasm_dll_work_v1(void *instance, const char *point, HiasmDllValue *value);
HIASM_DLL_EXPORT void hiasm_dll_read_v1(void *instance, const char *point, HiasmDllValue *value);

#ifdef __cplusplus
}
#endif
