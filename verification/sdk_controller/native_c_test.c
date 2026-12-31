#include <axiom/native.h>
#include <math.h>
#undef NDEBUG
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>

static BOOL CALLBACK find_preview(HWND window, LPARAM context) {
 wchar_t name[64];
 if (!GetClassNameW(window,name,64) || wcscmp(name,L"AxiomD3D12PreviewOverlay")) return TRUE;
 *(HWND*)context=window;
 return FALSE;
}

static void verify_preview_follows_window_region(const char* token) {
 HWND window=CreateWindowExW(0,L"STATIC",L"Canvas clip test",WS_POPUP,0,0,320,240,NULL,NULL,GetModuleHandleW(NULL),NULL);
 assert(window);
 int preview_identity=0;
 const axiom_native_view view={sizeof(view),AXIOM_NATIVE_ABI_VERSION,window,&preview_identity,320,240,1};
 uint64_t generation=0;
 assert(axiom_native_attach(token,&view,&generation)==AXIOM_NATIVE_OK);
 HWND preview=NULL;
 EnumThreadWindows(GetCurrentThreadId(),find_preview,(LPARAM)&preview);
 assert(preview);

 HRGN canvas=CreateRectRgn(0,0,320,240);
 HRGN toolbar=CreateRoundRectRgn(100,190,220,228,38,38);
 assert(canvas && toolbar);
 assert(CombineRgn(canvas,canvas,toolbar,RGN_DIFF)==COMPLEXREGION);
 assert(DeleteObject(toolbar));
 assert(SetWindowRgn(window,canvas,FALSE));

 HRGN observed=CreateRectRgn(0,0,0,0);
 assert(observed);
 assert(GetWindowRgn(preview,observed)==COMPLEXREGION);
 assert(PtInRegion(observed,40,210));
 assert(!PtInRegion(observed,160,210));
 assert(SetWindowRgn(window,NULL,FALSE));
 assert(GetWindowRgn(preview,observed)==ERROR);

 assert(DeleteObject(observed));
 assert(axiom_native_detach(token,generation)==AXIOM_NATIVE_OK);
 assert(DestroyWindow(window));
}
#endif

int main(int argc,char** argv){
#ifdef AXIOM_TEST_WINDOWS_BINDING
 HMODULE runtime=GetModuleHandleW(L"axiom.dll");
 assert(runtime && GetProcAddress(runtime,"axiom_create") && GetProcAddress(runtime,"axiom_window") &&
        GetProcAddress(runtime,"axiom_close"));
#endif
 assert(argc==2);assert(axiom_native_initialize(argv[1],strlen(argv[1]))==0);
 const char* invalid="{\"diagnostics\":{\"cacheProfile\":\"unknown\"}}";
 const char* open="{\"documentId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"builtinFonts\":false,\"diagnostics\":{\"cacheProfile\":\"unlimited\"}}";
 char token[33]={0};assert(axiom_native_create(invalid,strlen(invalid),NULL,0,token)==AXIOM_NATIVE_INVALID_ARGUMENT);
 assert(axiom_native_create(open,strlen(open),NULL,0,token)==0);assert(strlen(token)==32);
 axiom_native_sample_v2 touch={0};touch.size=sizeof(touch);touch.version=1;
 touch.sample.source=2;touch.sample.pointer=1;touch.sample.phase=0;touch.sample.tool=1;
 touch.contact_width=3;touch.contact_height=3;touch.geometry_available=1;
 assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_REJECTED); /* no surface */
 touch.version=0;assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_INVALID_ARGUMENT);
 touch.version=1;touch.geometry_available=2;assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_INVALID_ARGUMENT);
 touch.geometry_available=1;touch.contact_width=0;assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_INVALID_ARGUMENT);
 touch.contact_width=NAN;assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_INVALID_ARGUMENT);
 touch.contact_width=3;touch.geometry_available=0;
 assert(axiom_native_input_v2(token,1,&touch,1)==AXIOM_NATIVE_REJECTED);
 assert(axiom_native_input_v2(token,1,NULL,1)==AXIOM_NATIVE_INVALID_ARGUMENT);
 const axiom_native_navigation_sample navigation={sizeof(navigation),AXIOM_NATIVE_ABI_VERSION,
   AXIOM_NATIVE_ZOOM,0,0,0,0,1.5f};
 assert(axiom_native_navigation(token,1,&navigation)==AXIOM_NATIVE_REJECTED);
 assert(axiom_native_navigation(token,1,NULL)==AXIOM_NATIVE_INVALID_ARGUMENT);
 assert(axiom_native_hover(token,1,25,25)==AXIOM_NATIVE_REJECTED);
 assert(axiom_native_hover(token,1,NAN,25)==AXIOM_NATIVE_INVALID_ARGUMENT);
 uint32_t cursor=99;
 assert(axiom_native_hover_cursor(token,1,25,25,&cursor)==AXIOM_NATIVE_REJECTED && cursor==0);
 assert(axiom_native_hover_cursor(token,1,25,25,NULL)==AXIOM_NATIVE_INVALID_ARGUMENT);
 assert(axiom_native_hover_cursor(token,1,NAN,25,&cursor)==AXIOM_NATIVE_INVALID_ARGUMENT && cursor==0);
 axiom_native_buffer buffer=0;const char* read="{\"command\":\"state\"}";assert(axiom_native_call(token,read,strlen(read),NULL,0,&buffer)==0);
 size_t n=0;assert(axiom_native_buffer_copy(buffer,NULL,0,&n)==AXIOM_NATIVE_BUFFER_TOO_SMALL);char* reply=calloc(n+1,1);assert(reply);assert(axiom_native_buffer_copy(buffer,reply,n,&n)==0);assert(strstr(reply,"NOT_ATTACHED"));
 axiom_native_buffer held[127];for(unsigned i=0;i<127;++i)assert(axiom_native_call(token,read,strlen(read),NULL,0,&held[i])==0);
 axiom_native_buffer overflow=99;assert(axiom_native_call(token,read,strlen(read),NULL,0,&overflow)==AXIOM_NATIVE_REJECTED);assert(overflow==0);
 for(unsigned i=0;i<127;++i)assert(axiom_native_buffer_release(held[i])==0);
#ifdef _WIN32
 verify_preview_follows_window_region(token);
#endif
 assert(axiom_native_close(token)==0);assert(axiom_native_buffer_copy(buffer,reply,n,&n)==0);assert(axiom_native_buffer_release(buffer)==0);assert(axiom_native_buffer_release(buffer)==AXIOM_NATIVE_INVALID_ARGUMENT);free(reply);
 assert(axiom_native_close(token)==AXIOM_NATIVE_REJECTED);puts("external C ABI session/buffer lifetime PASS");
}
