#define HIASM_DLL_BUILD
#include "hiasm_dll_abi.h"

#include <cstring>

struct Library {
    void *host;
    HiasmDllCallback event;
    HiasmDllCallback data;
};

void *hiasm_dll_open_v1(void *host, HiasmDllCallback event, HiasmDllCallback data) {
    return new Library{host, event, data};
}

void hiasm_dll_close_v1(void *library) { delete static_cast<Library *>(library); }

void hiasm_dll_work_v1(void *library, const char *point, HiasmDllValue *value) {
    if (std::strcmp(point, "run") != 0) return;
    auto *state = static_cast<Library *>(library);
    state->event(state->host, "done", value);
    HiasmDllValue data{};
    state->data(state->host, "source", &data);
    state->event(state->host, "done", &data);
}

void hiasm_dll_read_v1(void *, const char *point, HiasmDllValue *value) {
    static const double result = 1.25;
    if (std::strcmp(point, "constant") == 0) *value = {HIASM_DLL_REAL, &result};
}

namespace {
using Indexed = void (*)(HiasmDllValue *, uint16_t, void *);
void *indexedHost = nullptr;
Indexed indexedEvent = nullptr;
Indexed indexedData = nullptr;
}

extern "C" HIASM_DLL_EXPORT void DllInit(Indexed event, Indexed data, void *host) {
    indexedHost = host;
    indexedEvent = event;
    indexedData = data;
}

extern "C" HIASM_DLL_EXPORT void doWork(HiasmDllValue *value, uint16_t index) {
    if (index != 0) return;
    indexedEvent(value, index, indexedHost);
    HiasmDllValue data{};
    indexedData(&data, index, indexedHost);
    indexedEvent(&data, index, indexedHost);
}

extern "C" HIASM_DLL_EXPORT void GetVar(HiasmDllValue *value, uint16_t index) {
    static const int32_t result = -42;
    if (index == 0) *value = {HIASM_DLL_INTEGER, &result};
}
