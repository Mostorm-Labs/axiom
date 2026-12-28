#include <axiom/native.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
static void* wrong_thread(void* token) {
 return (void*)(size_t)axiom_native_headless_pump((const char*)token,1);
}
#endif
static void need(int ok,const char* message) {if(!ok){fprintf(stderr,"%s\n",message);exit(1);}}
static unsigned char* copy(axiom_native_buffer b,size_t* n) {
 *n=0; if(!b)return NULL;
 (void)axiom_native_buffer_copy(b,NULL,0,n);
 unsigned char* p=(unsigned char*)malloc(*n+1);need(p!=NULL,"allocation");
 need(axiom_native_buffer_copy(b,p,*n,n)==AXIOM_NATIVE_OK,"copy");p[*n]=0;
 need(axiom_native_buffer_release(b)==AXIOM_NATIVE_OK,"release");return p;
}
static unsigned char* request(const char* session,const char* request,const unsigned char* input,size_t input_size,size_t* size,const char* expected) {
 axiom_native_buffer j=0,b=0;size_t n=0;
 need(axiom_native_call_binary(session,request,strlen(request),input,input_size,&j,&b)==AXIOM_NATIVE_OK,"transport");
 unsigned char* reply=copy(j,&n);need(reply&&strstr((char*)reply,"\"ok\":true"),reply?(char*)reply:"missing reply");
 if(expected)need(strstr((char*)reply,expected)!=NULL,(char*)reply);
 free(reply);
 return copy(b,size);
}
static unsigned char* call(const char* s,const char* q,size_t* n) {return request(s,q,NULL,0,n,NULL);}
int main(int argc,char** argv) {
 need(argc==2,"output file required");char session[33]={0};size_t size=0;unsigned char* bytes;
 const char* options="{\"permission\":\"localSingleUser\"}";
 need(axiom_native_initialize(NULL,0)==AXIOM_NATIVE_OK,"initialize");
 need(axiom_native_create_headless(options,strlen(options),NULL,0,0,512,session)==AXIOM_NATIVE_INVALID_ARGUMENT,"invalid viewport");
 need(axiom_native_create_headless(options,strlen(options),NULL,0,512,512,session)==AXIOM_NATIVE_OK,"create");
 need(axiom_native_headless_pump(session,0)==AXIOM_NATIVE_INVALID_ARGUMENT,"pump bounds");
 need(axiom_native_headless_pump(session,1)==AXIOM_NATIVE_OK,"pump");
 free(call(session,"{\"command\":\"control\",\"kind\":\"panConstraint\",\"horizontal\":false,\"vertical\":true}",&size));
 free(call(session,"{\"command\":\"control\",\"kind\":\"canvasBounds\",\"width\":128}",&size));
 free(request(session,"{\"command\":\"state\"}",NULL,0,&size,"\"x\":192"));
 #ifndef _WIN32
 pthread_t thread;void* status=NULL;
 need(pthread_create(&thread,NULL,wrong_thread,session)==0&&pthread_join(thread,&status)==0,"thread");
 need((size_t)status==AXIOM_NATIVE_WRONG_THREAD,"wrong thread");
 #endif
 bytes=call(session,"{\"command\":\"fonts\",\"action\":\"list\"}",&size);free(bytes);
 bytes=call(session,"{\"command\":\"resource\",\"action\":\"list\"}",&size);free(bytes);
 bytes=call(session,"{\"command\":\"createShape\",\"kind\":\"rectangle\",\"bounds\":{\"x\":20,\"y\":30,\"width\":80,\"height\":50},\"style\":{\"fill\":[1,0,0,1],\"stroke\":[0,0,0,1],\"fillEnabled\":true,\"strokeEnabled\":false,\"strokeWidth\":1,\"opacity\":1}}",&size);free(bytes);
 bytes=request(session,"{\"command\":\"queryObjects\",\"kinds\":[\"shape\"]}",NULL,0,&size,"\"kind\":\"shape\"");free(bytes);
 bytes=call(session,"{\"command\":\"exportImage\",\"options\":{\"format\":\"png\",\"bounds\":[0,0,300,150],\"padding\":0}}",&size);
 need(bytes&&size>8&&!memcmp(bytes,"\x89PNG\r\n\x1a\n",8),"PNG signature");
 FILE* f=fopen(argv[1],"wb");need(f&&fwrite(bytes,1,size,f)==size&&fclose(f)==0,"write PNG");free(bytes);
 {
  static const unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130};
  bytes=request(session,"{\"command\":\"image\",\"action\":\"import\",\"mime\":\"image/png\"}",png,sizeof png,&size,NULL);free(bytes);
  bytes=request(session,"{\"command\":\"resource\",\"action\":\"list\"}",NULL,0,&size,"\"resourceId\"");free(bytes);
 }
 need(axiom_native_headless_pump("11111111111111111111111111111111",1)==AXIOM_NATIVE_REJECTED,"foreign session");
 axiom_native_buffer state=0,output=0;const char* q="{\"command\":\"state\"}";
 need(axiom_native_call_binary(session,q,strlen(q),NULL,0,&state,&output)==AXIOM_NATIVE_OK&&state!=0&&output==0,"state buffer");
 need(axiom_native_close(session)==AXIOM_NATIVE_OK,"close");
 bytes=copy(state,&size);need(bytes&&strstr((char*)bytes,"\"ok\":true"),"buffer after close");free(bytes);
 need(axiom_native_close(session)==AXIOM_NATIVE_REJECTED,"duplicate close");
 return 0;
}
