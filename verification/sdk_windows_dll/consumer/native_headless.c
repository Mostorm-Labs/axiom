/* Windows Native SDK ABI smoke test for a non-interactive session.
   This checks exported symbols and no-view rejection, not rendering/import. */
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <axiom/native.h>
#define LOAD(name) p_##name = (name##_fn)GetProcAddress(dll, #name); if (!p_##name) return 2
#define FN(name,ret,args) typedef ret (*name##_fn) args; name##_fn p_##name = NULL
int main(int argc, char **argv) {
 HMODULE dll;
 FN(axiom_native_initialize,int,(const char*,size_t));
 FN(axiom_native_create,int,(const char*,size_t,const uint8_t*,size_t,char*));
 FN(axiom_native_call_binary,int,(const char*,const char*,size_t,const uint8_t*,size_t,axiom_native_buffer*,axiom_native_buffer*));
 FN(axiom_native_import_legacy_json,int,(const char*,uint32_t,const uint8_t*,size_t,const char*,size_t,axiom_native_buffer*));
 FN(axiom_native_buffer_copy,int,(axiom_native_buffer,void*,size_t,size_t*));
 FN(axiom_native_buffer_release,int,(axiom_native_buffer));
 FN(axiom_native_close,int,(const char*));
 char session[33]={0},text[1024]={0};size_t size=0;axiom_native_buffer json=0,bytes=0;
 const char options[]="{\"documentId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"permission\":\"localSingleUser\",\"builtinFonts\":false}";
 if(argc!=2 || !(dll=LoadLibraryA(argv[1])))return 1;
 LOAD(axiom_native_initialize);LOAD(axiom_native_create);LOAD(axiom_native_call_binary);LOAD(axiom_native_import_legacy_json);
 LOAD(axiom_native_buffer_copy);LOAD(axiom_native_buffer_release);LOAD(axiom_native_close);
 if(p_axiom_native_initialize(NULL,0)!=0 || p_axiom_native_create(options,strlen(options),NULL,0,session)!=0)return 3;
 if(p_axiom_native_call_binary(session,"{\"command\":\"state\"}",19,NULL,0,&json,&bytes)!=0 || !json || bytes)return 4;
 if(p_axiom_native_buffer_copy(json,text,sizeof(text)-1,&size)!=0 || p_axiom_native_buffer_release(json)!=0)return 5;
 json=0;if(p_axiom_native_import_legacy_json(session,AXIOM_NATIVE_LEGACY_BEGIN,NULL,0,NULL,0,&json)!=0 || !json)return 6;
 memset(text,0,sizeof(text));if(p_axiom_native_buffer_copy(json,text,sizeof(text)-1,&size)!=0 || p_axiom_native_buffer_release(json)!=0)return 7;
 if(!strstr(text,"NOT_ATTACHED")) {fprintf(stderr,"unexpected semantic response: %s\n",text);return 8;}
 if(p_axiom_native_close(session)!=0)return 9;
 puts("PASS native C exports, binary response ownership, no-view import rejected; no render");return 0;
}
