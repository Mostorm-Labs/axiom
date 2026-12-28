#ifndef AXIOM_API_H
#define AXIOM_API_H
#include <stddef.h>
#include <stdint.h>
#if defined(AXIOM_DLL_BUILD)
#define AXIOM_API __declspec(dllexport)
#else
#define AXIOM_API __declspec(dllimport)
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define AXIOM_ABI_VERSION 1u
typedef uint64_t axiom_runtime;
typedef uint64_t axiom_buffer;
typedef uint64_t axiom_subscription;
enum axiom_legacy_action {
    AXIOM_LEGACY_ONCE=0, AXIOM_LEGACY_BEGIN=1, AXIOM_LEGACY_APPEND=2,
    AXIOM_LEGACY_FINISH=3, AXIOM_LEGACY_PROGRESS=4, AXIOM_LEGACY_CANCEL=5,
    AXIOM_LEGACY_FRAGMENT_BEGIN=6, AXIOM_LEGACY_FRAGMENT_APPEND=7, AXIOM_LEGACY_FRAGMENT_END=8
};
enum axiom_event_mask {
    AXIOM_EVENT_OPERATION = 1,
    AXIOM_EVENT_STATE = 2,
    /* Initial then changed windowsInkPreview read values, no binary payload.
       Check version.features.windowsInkPreviewEvents before subscribing. */
    AXIOM_EVENT_INK_PREVIEW = 4
};
enum axiom_data_progress {
    AXIOM_DATA_UNAVAILABLE = 0,
    AXIOM_DATA_PENDING = 1,
    AXIOM_DATA_FAILED = 2,
    AXIOM_DATA_CONFIRMED = 3
};
/* Deferred by dispatch_events, borrowed JSON/bytes. Return nonzero to retain
   this subscriber's cursor for explicit retry. Never reenter Runtime here. */
typedef int (*axiom_event_callback)(void*, uint32_t, const char*, size_t, const uint8_t*, size_t);
enum axiom_status {
    AXIOM_OK = 0,
    AXIOM_INVALID_ARGUMENT = 1,
    AXIOM_INVALID_HANDLE = 2,
    AXIOM_WRONG_THREAD = 3,
    AXIOM_REENTRANT = 4,
    AXIOM_OUT_OF_MEMORY = 5,
    AXIOM_REJECTED = 6,
    AXIOM_BUSY = 7,
    AXIOM_BUFFER_TOO_SMALL = 8,
    AXIOM_INTERNAL_ERROR = 9
};
typedef void (*axiom_operation_callback)(void*, const uint8_t*, size_t);
typedef void (*axiom_error_callback)(void*, uint32_t);
typedef struct axiom_options {
    uint32_t size, abi_version;
    void* parent_window;
    const wchar_t* asset_root; /* absolute; null = DLL/share/axiom */
    /* Includes documentId, restore/resources and Windows startup options.
       Ordinary child HWNDs and windowsAnnotationOverlay try Windows Ink by default.
       Round pens follow the brush. Set windowsInkPreview.enabled to false to disable.
       windowsInkReleaseHoldMs is an optional integer in [0, 1000] for retained Windows Ink previews.
       windowsInkPreview supplies per-session overlay settings. Use the same
       command with action read/configure through axiom_call to inspect or update them.
       See sdk/windows/README.md. */
    const char* open_json;
    const uint8_t* snapshot;
    size_t snapshot_size;
    void* callback_context;
    axiom_operation_callback on_operation;
    axiom_error_callback on_error;
} axiom_options;
/* All runtime calls are owner-thread, non-reentrant. No STL/CRT allocation crosses this ABI.
   JSON buffers are UTF-8 without NUL. Byte responses are separate immutable handles.
   A rejected JSON command still returns AXIOM_OK: inspect response.ok/code.
   Buffer copy/size/release are any-thread and remain valid after runtime close. */
AXIOM_API uint32_t axiom_abi_version(void);
/* Optional, non-nesting reuse across sequential windows on one UI thread.
   The nonzero token is owned by the thread and is valid until successful end.
   End after closing those windows and before exiting the thread or unloading
   the DLL. BUSY leaves an existing scope intact. Do not call from callbacks. */
typedef uint64_t axiom_windows_ink_scope;
AXIOM_API int axiom_windows_ink_begin(axiom_windows_ink_scope* out);
AXIOM_API int axiom_windows_ink_end(axiom_windows_ink_scope scope);
AXIOM_API int axiom_create(const axiom_options*, axiom_runtime*, axiom_buffer* error);
/* Session-local navigation controls, no input bytes:
   {"command":"control","kind":"panConstraint","horizontal":false,"vertical":true}
   {"command":"control","kind":"canvasBounds","x":0,"y":0,"width":800}
   Omit width or height for an unlimited axis. Omit both to clear bounds. */
AXIOM_API int axiom_call(
    axiom_runtime, const char*, size_t, const uint8_t*, size_t, axiom_buffer*, axiom_buffer* bytes);
/* One legacy page into one isolated fresh document. Inputs are borrowed for
   this owner-thread call and copied before return. ONCE accepts a complete
   {"version":1,"rows":[...]} page; BEGIN, FINISH, PROGRESS and CANCEL have
   empty input, while each APPEND accepts that envelope with any number of
   complete rows in source order. Wait for PROGRESS.readyForInput before the
   next APPEND or FINISH. FRAGMENT_BEGIN/FRAGMENT_APPEND/FRAGMENT_END may
   instead deliver one envelope as raw UTF-8 fragments split at any byte.
   The returned buffer is UTF-8 JSON; transport OK is
   distinct from import success and persistence. See the NearHub contract. */
AXIOM_API int axiom_import_legacy_json(axiom_runtime, uint32_t action, const uint8_t* json,
    size_t size, const char* font, size_t font_length, axiom_buffer* result);
AXIOM_API int axiom_window(axiom_runtime, void**);
AXIOM_API int
    axiom_close(axiom_runtime); /* BUSY: pump native work or drain data custody, then retry. */
AXIOM_API int axiom_abandon(axiom_runtime); /* forced teardown, no IME/persistence promise */
AXIOM_API int
axiom_subscribe(axiom_runtime, uint32_t mask, axiom_event_callback, void*, axiom_subscription*);
AXIOM_API int axiom_unsubscribe(axiom_runtime, axiom_subscription);
AXIOM_API int axiom_dispatch_events(axiom_runtime);
AXIOM_API int axiom_buffer_size(axiom_buffer, size_t*);
AXIOM_API int axiom_buffer_copy(axiom_buffer, void*, size_t, size_t* written);
AXIOM_API int axiom_buffer_release(axiom_buffer);
/* Native Windows collection is automatic. Custom input uses full contact generations.
   source >= 0x100000000, registered explicitly; logical coordinates, one source per batch.
   flags bits: pressure,barrel,hardwareEraser,history,geometry. Do not invent capabilities. */
typedef struct axiom_sample {
    uint64_t source, pointer, sequence, timestamp_ns;
    float x, y, pressure, tilt_x, tilt_y, width, height, orientation;
    uint32_t phase, tool, flags, provenance, modifiers;
} axiom_sample;
typedef struct axiom_contact {
    uint64_t runtime, source, pointer, generation;
} axiom_contact;
AXIOM_API int axiom_input_source(axiom_runtime, uint64_t source, int add);
AXIOM_API int axiom_input_begin(axiom_runtime, const axiom_sample*, size_t, axiom_contact*);
AXIOM_API int axiom_input_submit(axiom_runtime, const axiom_contact*, const axiom_sample*, size_t);
AXIOM_API int
axiom_input_cancel(axiom_runtime, const axiom_contact*, uint64_t sequence, uint64_t timestamp_ns);
#ifdef __cplusplus
}
#endif
#endif
