/* Test client transport. Only the installed Native SDK C ABI is linked. */
#include <axiom/native.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <wchar.h>
#include <windows.h>
#endif

#define MAX_INPUT (128u * 1024u * 1024u)

static int read_exact(void *p, size_t n) { return n == 0 || fread(p, 1, n, stdin) == n; }
static int write_exact(const void *p, size_t n) { return n == 0 || fwrite(p, 1, n, stdout) == n; }
static int read_u32(uint32_t *out) {
    unsigned char b[4];
    if (!read_exact(b, sizeof b)) return 0;
    *out = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    return 1;
}
static int write_u32(uint32_t n) {
    const unsigned char b[4] = {(unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n};
    return write_exact(b, sizeof b);
}
static int write_buffer(axiom_native_buffer h) {
    size_t n = 0;
    if (!h) return write_u32(0);
    int status = axiom_native_buffer_copy(h, NULL, 0, &n);
    if ((status != AXIOM_NATIVE_OK && status != AXIOM_NATIVE_BUFFER_TOO_SMALL) || n > MAX_INPUT) return 0;
    unsigned char *data = n ? malloc(n) : NULL;
    if (n && (!data || axiom_native_buffer_copy(h, data, n, &n) != AXIOM_NATIVE_OK)) { free(data); return 0; }
    int ok = write_u32((uint32_t)n) && write_exact(data, n);
    free(data);
    return ok;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    wchar_t loaded[32768];
    HMODULE dll = GetModuleHandleW(L"axiom.dll");
    DWORD length = dll ? GetModuleFileNameW(dll, loaded, ARRAYSIZE(loaded)) : 0;
    if (argc != 2 || !length || length >= ARRAYSIZE(loaded) || _wcsicmp(loaded, argv[1]) ||
        _setmode(_fileno(stdin), _O_BINARY) == -1 || _setmode(_fileno(stdout), _O_BINARY) == -1) return 6;
#else
int main(void) {
#endif
    char session[33] = {0};
    if (axiom_native_initialize(NULL, 0) != AXIOM_NATIVE_OK) return 2;
    for (;;) {
        int action = getchar(); uint32_t jn, bn;
        if (action == EOF) break;
        if (!read_u32(&jn) || !read_u32(&bn) || jn > 1024u * 1024u || bn > MAX_INPUT) return 3;
        char *json = jn ? malloc(jn) : NULL;
        unsigned char *bytes = bn ? malloc(bn) : NULL;
        if ((jn && !json) || (bn && !bytes) || !read_exact(json, jn) || !read_exact(bytes, bn)) return 4;
        int status = AXIOM_NATIVE_INVALID_ARGUMENT;
        axiom_native_buffer reply = 0, output = 0;
        if (action == 'O' && !session[0])
            status = axiom_native_create_headless(json, jn, bytes, bn, 512, 512, session);
        else if (action == 'C' && session[0])
            status = axiom_native_call_binary(session, json, jn, bytes, bn, &reply, &output);
        else if (action == 'P' && session[0] && !jn && !bn)
            status = axiom_native_headless_pump(session, 1);
        else if (action == 'Q' && session[0] && !jn && !bn) {
            status = axiom_native_close(session);
            if (status == AXIOM_NATIVE_OK) session[0] = 0;
        }
        free(json); free(bytes);
        int ok = write_u32((uint32_t)status) && write_buffer(reply) && write_buffer(output) && fflush(stdout) == 0;
        if (reply) axiom_native_buffer_release(reply);
        if (output) axiom_native_buffer_release(output);
        if (!ok) return 5;
        if (action == 'Q') break;
    }
    if (session[0]) axiom_native_close(session);
    return 0;
}
