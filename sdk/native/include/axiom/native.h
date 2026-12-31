#ifndef AXIOM_NATIVE_H
#define AXIOM_NATIVE_H
#include <stddef.h>
#include <stdint.h>
#if defined(_WIN32)
#if defined(AXIOM_NATIVE_BUILD)
#define AXIOM_NATIVE_API __declspec(dllexport)
#else
#define AXIOM_NATIVE_API __declspec(dllimport)
#endif
#else
#define AXIOM_NATIVE_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define AXIOM_NATIVE_ABI_VERSION 1u
/* All Session/View operations run on the UI owner thread, non-reentrant.
   Session strings are 32 ASCII hex digits; revision/generation values are uint64.
   JSON and byte inputs are borrowed for the call and copied before returning.
   Opaque output buffers are immutable and survive session close. Copy/release
   use these functions; no CRT allocation is transferred across this ABI. */
typedef uint64_t axiom_native_buffer;
/* One legacy page is imported into one fresh, isolated document. JSON is
   already decoded by the host; inputs are borrowed only for this owner-thread
   call. Results are UTF-8 JSON in a normal immutable buffer and distinguish
   admission, commit, cancellation, errors and skips; persistence is external.
   A failed/cancelled staging document must be discarded. Calls are non-reentrant.
   ONCE takes one complete {"version":1,"rows":[...]} page. BEGIN takes no
   JSON; each APPEND takes the same envelope with any number of complete rows,
   supplied once in source order; FINISH, PROGRESS and CANCEL take no JSON.
   APPEND may report backpressure until PROGRESS.readyForInput is true. The
   worker owns an input copy after return; never retain caller pointers.
   Alternatively, after BEGIN, FRAGMENT_BEGIN/FRAGMENT_APPEND/FRAGMENT_END
   deliver one envelope as raw UTF-8 fragments, including splits within a row
   or multibyte character. Poll readyForInput between these calls. Fragments
   are consumed once and do not commit until FINISH.
   An attached view and its normal frame callbacks advance Runtime commits.
   Android C hosts should set legacyImportCacheDir to their private application
   cache directory in the creation JSON; the Kotlin Context overload supplies it.
   See the NearHub contract for resource limits, progress and cancellation. */
enum axiom_native_legacy_action {
 AXIOM_NATIVE_LEGACY_ONCE=0, AXIOM_NATIVE_LEGACY_BEGIN=1,
 AXIOM_NATIVE_LEGACY_APPEND=2, AXIOM_NATIVE_LEGACY_FINISH=3,
 AXIOM_NATIVE_LEGACY_PROGRESS=4, AXIOM_NATIVE_LEGACY_CANCEL=5,
 AXIOM_NATIVE_LEGACY_FRAGMENT_BEGIN=6, AXIOM_NATIVE_LEGACY_FRAGMENT_APPEND=7,
 AXIOM_NATIVE_LEGACY_FRAGMENT_END=8
};
enum axiom_native_status { AXIOM_NATIVE_OK=0, AXIOM_NATIVE_INVALID_ARGUMENT=1,
 AXIOM_NATIVE_WRONG_THREAD=2, AXIOM_NATIVE_REJECTED=3, AXIOM_NATIVE_INTERNAL=4,
 AXIOM_NATIVE_BUFFER_TOO_SMALL=5 };
/* Apple: two CAMetalLayer*. Android: two ANativeWindow*. Windows: parent HWND
   and a distinct reserved view identity. Handles are borrowed until detach;
   Apple/Android providers retain their native references. Logical units + DPR. */
typedef struct axiom_native_view {uint32_t size,abi_version;void* canonical;void* preview;float width,height,dpr;} axiom_native_view;
typedef struct axiom_native_sample {
 uint64_t source,pointer,timestamp_ns;
 float x,y,pressure,tilt_x,tilt_y;
 uint32_t phase,tool,flags,provenance;
} axiom_native_sample;
/* Additive input value: geometry is in logical screen/view units. Set
   geometry_available only when both dimensions are measured by the platform.
   A zero value means unavailable, never a zero-area measurement. */
typedef struct axiom_native_sample_v2 {
 uint32_t size,version;
 axiom_native_sample sample;
 float contact_width,contact_height;
 uint32_t geometry_available;
} axiom_native_sample_v2;
enum axiom_native_navigation_kind { AXIOM_NATIVE_PAN=0, AXIOM_NATIVE_ZOOM=1 };
/* Host viewport facts, not document edits. Values are logical view points;
   pan subtracts delta_x/y, zoom multiplies Runtime scale by scale_delta around
   anchor_x/y (including zero). All fields must be finite; scale_delta > 0.
   Runtime clamps camera zoom to 10% through 300% and preserves the anchor. */
typedef struct axiom_native_navigation_sample {
 uint32_t size,abi_version,kind;
 float delta_x,delta_y,anchor_x,anchor_y,scale_delta;
} axiom_native_navigation_sample;
/* Optional UTF-8 absolute host asset path. Pass NULL, 0 when unused.
   One library initializes once on the platform UI thread. */
AXIOM_NATIVE_API int axiom_native_initialize(const char* asset_root,size_t length);
/* A Windows child HWND tries Windows Ink for round pens by default.
   Pass windowsInkPreview.enabled=false in the creation JSON to disable.
   Use the windowsInkPreview read/configure command through axiom_native_call
   on the attached session. See sdk/native/host_contract.md. */
AXIOM_NATIVE_API int axiom_native_create(const char* json,size_t length,const uint8_t* snapshot,size_t size,char session[33]);
/* CPU offscreen logical viewport; no platform view is attached. The same
   owner-thread, non-reentrancy, input and buffer rules as call() apply.
   width and height are 1..16384; export bounds/scale are independent.
   On failure no session is returned. This is not a durability receipt. */
AXIOM_NATIVE_API int axiom_native_create_headless(const char* json,size_t length,const uint8_t* snapshot,size_t size,uint32_t width,uint32_t height,char session[33]);
/* Drive at most max_steps owner opportunities (1..1024). A step is not
   preemptible and this call does not establish a wall-clock deadline or a
   completion receipt. Inspect command-specific status/receipts separately. */
AXIOM_NATIVE_API int axiom_native_headless_pump(const char* session,uint32_t max_steps);
AXIOM_NATIVE_API int axiom_native_attach(const char* session,const axiom_native_view*,uint64_t* generation);
AXIOM_NATIVE_API int axiom_native_detach(const char* session,uint64_t generation);
AXIOM_NATIVE_API int axiom_native_resize(const char* session,uint64_t generation,float width,float height,float dpr);
AXIOM_NATIVE_API int axiom_native_frame(const char* session,uint64_t generation);
AXIOM_NATIVE_API int axiom_native_input(const char* session,uint64_t generation,const axiom_native_sample*,size_t count);
/* Version is 1 and size is sizeof(axiom_native_sample_v2); no retained data. */
AXIOM_NATIVE_API int axiom_native_input_v2(const char* session,uint64_t generation,const axiom_native_sample_v2*,size_t count);
#if defined(__ANDROID__)
/* Optional status for an Android host's temporary ink layer. Input is routed
   exactly once. A contact admitted to persistent ink can report the captured
   width in logical view units and straight RGBA with effective brush opacity.
   RGB includes the board color mode, independent of the Skia preview tint. */
enum axiom_android_ink_kind { AXIOM_ANDROID_INK_NONE=0, AXIOM_ANDROID_INK_ROUND=1,
 AXIOM_ANDROID_INK_OTHER=2 };
typedef struct axiom_android_ink_feedback {
 uint32_t size,abi_version,admitted,kind;
 float width,rgba[4];
 uint64_t committed_generation;
} axiom_android_ink_feedback;
AXIOM_NATIVE_API int axiom_native_android_ink_input(const char* session,uint64_t generation,
 const axiom_native_sample*,size_t count,int read_style,axiom_android_ink_feedback*);
AXIOM_NATIVE_API int axiom_native_android_ink_input_v2(const char* session,uint64_t generation,
 const axiom_native_sample_v2*,size_t count,int read_style,axiom_android_ink_feedback*);
/* Service the normal frame and report the current attachment's last accepted
   canonical generation. As with frame(), Android acknowledges EGL submission. */
AXIOM_NATIVE_API int axiom_native_android_ink_frame(const char* session,uint64_t generation,
 uint64_t* presented_generation);
/* Same frame and output ownership as ink_frame. A host that is already
   displaying one round contact can skip its duplicate preview for this frame.
   Pass the same source and pointer as ink_input with read_style. A missing or
   non-round contact falls back to regular rendering. No retained pointers. */
AXIOM_NATIVE_API int axiom_native_android_ink_covered_frame(const char* session,uint64_t generation,
 uint64_t source,uint64_t pointer,uint64_t* presented_generation);
#endif
/* Host-only mouse hover in finite, view-local logical coordinates. Pass -1,-1
   on leave. This call uses the current attachment generation and has no
   borrowed buffers. OK means the fact was accepted for transient feedback. */
AXIOM_NATIVE_API int axiom_native_hover(const char* session,uint64_t generation,float x,float y);
/* Same admission and coordinates as hover. cursor is required, borrowed only
   during this call and set to zero on leave or error. On OK: 0 default,
   1..4 resize (EW, NWSE, NS, NESW), 5..12 curved rotation arrows facing
   east, southeast, south, southwest, west, northwest, north, northeast. */
AXIOM_NATIVE_API int axiom_native_hover_cursor(const char* session,uint64_t generation,
 float x,float y,uint32_t* cursor);
/* Borrowed for this synchronous UI-owner-thread, non-reentrant call only.
   Requires the exact current attachment generation; no buffer is retained.
   OK means camera applied, not frame presentation or document persistence. */
AXIOM_NATIVE_API int axiom_native_navigation(const char* session,uint64_t generation,const axiom_native_navigation_sample*);
/* JS pointer/hover/surface/close JSON is rejected. Return OK indicates transport
   succeeded; inspect JSON ok/code for semantic rejection. For native marked text,
   see the textInput transport contract in sdk/native/host_contract.md. */
/* Session-local navigation controls, no input bytes:
   {"command":"control","kind":"panConstraint","horizontal":false,"vertical":true}
   {"command":"control","kind":"canvasBounds","x":0,"y":0,"width":800}
   Omit width or height for an unlimited axis. Omit both to clear bounds. */
AXIOM_NATIVE_API int axiom_native_call(const char* session,const char* json,size_t length,const uint8_t*,size_t size,axiom_native_buffer*);
/* Like call(), but returns binary command output in a separate immutable buffer
   instead of expanding it into the response JSON's numeric bytes array. Both
   output pointers are required and must be distinct. On transport success,
   result_json is a valid JSON buffer and result_bytes is zero when no binary
   payload exists. Copy/release each nonzero buffer using the functions below;
   they remain valid after session close and may be copied/released on any
   thread. Inputs are borrowed for the owner-thread, non-reentrant call only.
   Transport OK is distinct from result_json.ok and durable persistence. */
AXIOM_NATIVE_API int axiom_native_call_binary(const char* session,const char* json,size_t length,
 const uint8_t* input,size_t size,axiom_native_buffer* result_json,axiom_native_buffer* result_bytes);
/* font is absent (NULL,0) or 32 lowercase hexadecimal bytes, only on ONCE or
   BEGIN. Transport OK does not mean import success; inspect JSON. */
AXIOM_NATIVE_API int axiom_native_import_legacy_json(const char* session,uint32_t action,
 const uint8_t* json,size_t size,const char* font,size_t font_length,axiom_native_buffer* result);
AXIOM_NATIVE_API int axiom_native_close(const char* session);
AXIOM_NATIVE_API int axiom_native_buffer_copy(axiom_native_buffer,void*,size_t capacity,size_t* required);
AXIOM_NATIVE_API int axiom_native_buffer_release(axiom_native_buffer);
#ifdef __cplusplus
}
#endif
#endif
