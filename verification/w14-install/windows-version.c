/* Link only the installed Native import library. The caller checks the JSON. */
#include <axiom/native.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

int wmain(int argc, wchar_t **argv) {
    const char options[] = "{\"permission\":\"localSingleUser\"}";
    const char request[] = "{\"command\":\"version\"}";
    char session[33] = {0};
    axiom_native_buffer result = 0;
    size_t size = 0;
    char *json = NULL;
    int ok = 0;
    wchar_t path[32768];
    HMODULE module = GetModuleHandleW(L"axiom.dll");
    DWORD n = module ? GetModuleFileNameW(module, path, ARRAYSIZE(path)) : 0;
    if (argc != 2 || !n || n >= ARRAYSIZE(path) || _wcsicmp(path, argv[1])) return 2;
    if (AXIOM_NATIVE_ABI_VERSION != 1 || axiom_native_initialize(NULL, 0) != AXIOM_NATIVE_OK) return 3;
    if (axiom_native_create_headless(options, strlen(options), NULL, 0, 512, 512, session)
        != AXIOM_NATIVE_OK) return 4;
    if (axiom_native_call(session, request, strlen(request), NULL, 0, &result)
        == AXIOM_NATIVE_OK && result) {
        int rc = axiom_native_buffer_copy(result, NULL, 0, &size);
        if ((rc == AXIOM_NATIVE_BUFFER_TOO_SMALL || rc == AXIOM_NATIVE_OK)
            && size && size <= 1024 * 1024) {
            json = malloc(size);
            ok = json && axiom_native_buffer_copy(result, json, size, &size) == AXIOM_NATIVE_OK;
        }
    }
    if (result && axiom_native_buffer_release(result) != AXIOM_NATIVE_OK) ok = 0;
    if (axiom_native_close(session) != AXIOM_NATIVE_OK) ok = 0;
    if (ok) ok = fwrite(json, 1, size, stdout) == size;
    free(json);
    return ok ? 0 : 5;
}
