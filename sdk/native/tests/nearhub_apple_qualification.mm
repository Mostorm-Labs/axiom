#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>
#include <axiom/native.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>
static NSDictionary *request(const char *session, NSDictionary *request, NSData *payload = nil) {
  NSData *encoded=[NSJSONSerialization dataWithJSONObject:request options:0 error:nil];
  axiom_native_buffer buffer=0;
  if (axiom_native_call(session,(const char *)encoded.bytes,encoded.length,(const uint8_t *)payload.bytes,payload.length,&buffer)!=0) std::abort();
  size_t length=0; if (axiom_native_buffer_copy(buffer,nullptr,0,&length)!=AXIOM_NATIVE_BUFFER_TOO_SMALL) std::abort();
  NSMutableData *data=[NSMutableData dataWithLength:length];
  if (axiom_native_buffer_copy(buffer,data.mutableBytes,length,&length)!=0 || axiom_native_buffer_release(buffer)!=0) std::abort();
  NSDictionary *reply=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  if (![reply[@"ok"] boolValue]) {std::fprintf(stderr,"request failed: %s\n",[[reply description] UTF8String]); std::abort();}
  return reply;
}
static NSDictionary *legacy(const char *session, uint32_t action, NSData *payload = nil) {
  axiom_native_buffer buffer=0;
  if (axiom_native_import_legacy_json(session,action,(const uint8_t *)payload.bytes,payload.length,
                                      nullptr,0,&buffer)!=0) std::abort();
  size_t length=0; if (axiom_native_buffer_copy(buffer,nullptr,0,&length)!=AXIOM_NATIVE_BUFFER_TOO_SMALL) std::abort();
  NSMutableData *data=[NSMutableData dataWithLength:length];
  if (axiom_native_buffer_copy(buffer,data.mutableBytes,length,&length)!=0 || axiom_native_buffer_release(buffer)!=0) std::abort();
  NSDictionary *reply=[NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
  if (![reply[@"ok"] boolValue]) {std::fprintf(stderr,"legacy failed: %s\n",[[reply description] UTF8String]); std::abort();}
  return reply;
}
static void waitForInput(const char *session) {
  for(int n=0;n<5000;n++) {
    NSDictionary *state=legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS);
    if([state[@"phase"] isEqual:@"scanning"] && [state[@"readyForInput"] boolValue])return;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  std::fprintf(stderr,"input worker did not become ready\n");std::abort();
}
int main() { @autoreleasepool {
  if (axiom_native_initialize(nullptr,0)!=0) return 1;
  NSDictionary *opts=@{@"documentId":@"77777777777777777777777777777777",@"permission":@"localSingleUser",@"builtinFonts":@NO};
  NSData *optsBytes=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil]; char session[33]={};
  if (axiom_native_create((const char *)optsBytes.bytes,optsBytes.length,nullptr,0,session)!=0) return 2;
  CAMetalLayer *a=[CAMetalLayer layer], *b=[CAMetalLayer layer];
  axiom_native_view view={sizeof(view),AXIOM_NATIVE_ABI_VERSION,(__bridge void *)a,(__bridge void *)b,512,512,1};
  uint64_t generation=0; if (axiom_native_attach(session,&view,&generation)!=0) {std::fprintf(stderr,"attach failed\n");return 3;}
  const char *stateCommand="{\"command\":\"state\"}";axiom_native_buffer emptyJson=0,emptyBytes=99;
  if(axiom_native_call_binary(session,stateCommand,std::strlen(stateCommand),nullptr,0,&emptyJson,&emptyBytes)!=0 ||
     !emptyJson || emptyBytes!=0 || axiom_native_buffer_release(emptyJson)!=0)return 29;
  int wrongThread=0;std::thread other([&]{axiom_native_buffer a=0,b=0;
    wrongThread=axiom_native_call_binary(session,stateCommand,std::strlen(stateCommand),nullptr,0,&a,&b);});other.join();
  if(wrongThread!=AXIOM_NATIVE_WRONG_THREAD)return 36;
  axiom_native_buffer held[127]{};
  for(auto& item:held)if(axiom_native_call(session,stateCommand,std::strlen(stateCommand),nullptr,0,&item)!=0)return 37;
  axiom_native_buffer capacityJson=1,capacityBytes=1;
  if(axiom_native_call_binary(session,stateCommand,std::strlen(stateCommand),nullptr,0,&capacityJson,&capacityBytes)!=AXIOM_NATIVE_REJECTED ||
     capacityJson || capacityBytes)return 38;
  for(auto item:held)if(axiom_native_buffer_release(item)!=0)return 39;
  // The public generic transport cannot invoke the private qualification protocol.
  const char *generic="{\"command\":\"legacyImport\",\"action\":\"beginStream\"}";
  axiom_native_buffer rejected=0;
  if(axiom_native_call(session,generic,std::strlen(generic),nullptr,0,&rejected)!=0)return 10;
  size_t rejectedSize=0;
  if(axiom_native_buffer_copy(rejected,nullptr,0,&rejectedSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 11;
  NSMutableData *rejectedBytes=[NSMutableData dataWithLength:rejectedSize];
  if(axiom_native_buffer_copy(rejected,rejectedBytes.mutableBytes,rejectedSize,&rejectedSize)!=0 ||
     axiom_native_buffer_release(rejected)!=0)return 12;
  NSDictionary *genericReply=[NSJSONSerialization JSONObjectWithData:rejectedBytes options:0 error:nil];
  if([genericReply[@"ok"] boolValue] || ![genericReply[@"code"] isEqual:@"UNSUPPORTED"])return 13;
  axiom_native_buffer bad=1;
  if(axiom_native_import_legacy_json(session,99,nullptr,0,nullptr,0,&bad)!=AXIOM_NATIVE_INVALID_ARGUMENT || bad!=0)return 14;
  axiom_native_buffer foreign=0;
  if(axiom_native_import_legacy_json("ffffffffffffffffffffffffffffffff",AXIOM_NATIVE_LEGACY_BEGIN,
       nullptr,0,nullptr,0,&foreign)!=0)return 25;
  size_t foreignSize=0;if(axiom_native_buffer_copy(foreign,nullptr,0,&foreignSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 26;
  NSMutableData *foreignBytes=[NSMutableData dataWithLength:foreignSize];
  if(axiom_native_buffer_copy(foreign,foreignBytes.mutableBytes,foreignSize,&foreignSize)!=0 ||
     axiom_native_buffer_release(foreign)!=0 ||
     axiom_native_buffer_copy(foreign,nullptr,0,&foreignSize)!=AXIOM_NATIVE_INVALID_ARGUMENT)return 27;
  NSDictionary *foreignReply=[NSJSONSerialization JSONObjectWithData:foreignBytes options:0 error:nil];
  if([foreignReply[@"ok"] boolValue] || ![foreignReply[@"code"] isEqual:@"INVALID_SESSION"])return 28;
  NSDictionary *(^shape)(NSString *,int)=^NSDictionary *(NSString *ident,int x){return @{@"status":@1,@"data":@{@"id":ident,@"name":@"displayGraphics",@"x":@(x),@"y":@20,@"width":@80,@"height":@50,@"item":@{@"id":@0},@"bgColor":@"{\"placeIndex\":11}",@"lineColor":@"{\"placeIndex\":0}"}};};
  NSDictionary *(^stroke)(NSString*,int,BOOL)=^NSDictionary*(NSString* ident,int time,BOOL eraser){return @{@"status":@1,@"data":@{@"id":ident,@"name":@"displayLine",@"x":@0,@"y":@150,@"createTime":@(time),@"isEraser":@(eraser),@"lineWidth":@2,@"lineColor":@"{\"placeIndex\":0}",@"points":@[@{@"x":@0,@"y":@0},@{@"x":@80,@"y":@0}]}};};
  NSDictionary *link=@{@"status":@1,@"data":@{@"id":@"link",@"name":@"displayLink",@"from":@{@"target":@"a",@"direction":@"InRectPosition.rightCenter"},@"to":@{@"target":@"b",@"direction":@"InRectPosition.leftCenter"},@"linkStyle":@1,@"lineColor":@"{\"placeIndex\":0}",@"arrowStyle":@[@"none",@"triangle"],@"unused":@"汉字"}};
  NSData *first=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":@[link,shape(@"b",160),stroke(@"erase",2,YES)]} options:0 error:nil];
  NSData *second=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":@[shape(@"a",20),stroke(@"old",1,NO),stroke(@"later",3,NO)]} options:0 error:nil];
  legacy(session,AXIOM_NATIVE_LEGACY_BEGIN);
  const char *blockedSnapshot="{\"command\":\"snapshot\",\"generation\":\"0\",\"documentRevision\":\"1\",\"recoveryFrontier\":[8,1,16,1,24,1]}";
  axiom_native_buffer blockedJson=0,blockedBytes=123;
  if(axiom_native_call_binary(session,blockedSnapshot,std::strlen(blockedSnapshot),nullptr,0,&blockedJson,&blockedBytes)!=0 ||
     !blockedJson || blockedBytes)return 40;
  size_t blockedSize=0;if(axiom_native_buffer_copy(blockedJson,nullptr,0,&blockedSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 41;
  NSMutableData *blockedData=[NSMutableData dataWithLength:blockedSize];
  if(axiom_native_buffer_copy(blockedJson,blockedData.mutableBytes,blockedSize,&blockedSize)!=0 ||
     axiom_native_buffer_release(blockedJson)!=0)return 42;
  if([[NSJSONSerialization JSONObjectWithData:blockedData options:0 error:nil][@"ok"] boolValue])return 43;
  NSString *largePadding=[@"x" stringByPaddingToLength:270000 withString:@"x" startingAtIndex:0];
  NSData *largeRecord=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":@[@{@"status":@0,@"data":@{@"id":@"inactive-large",@"padding":largePadding}}]} options:0 error:nil];
  legacy(session,AXIOM_NATIVE_LEGACY_APPEND,largeRecord);
  waitForInput(session);
  const axiom_native_sample sample{1,1,1,20,20,0,0,0,0,0,0,0};
  if(axiom_native_input(session,generation,&sample,1)!=AXIOM_NATIVE_REJECTED ||
     axiom_native_detach(session,generation)!=AXIOM_NATIVE_REJECTED ||
     axiom_native_resize(session,generation,500,500,1)!=AXIOM_NATIVE_REJECTED)return 15;
  legacy(session,AXIOM_NATIVE_LEGACY_FRAGMENT_BEGIN);
  waitForInput(session);
  for (NSUInteger offset=0;offset<first.length;offset+=7) {
    legacy(session,AXIOM_NATIVE_LEGACY_FRAGMENT_APPEND,
           [first subdataWithRange:NSMakeRange(offset,MIN((NSUInteger)7,first.length-offset))]);
    waitForInput(session);
  }
  legacy(session,AXIOM_NATIVE_LEGACY_FRAGMENT_END);
  waitForInput(session);
  legacy(session,AXIOM_NATIVE_LEGACY_APPEND,second);
  waitForInput(session);
  legacy(session,AXIOM_NATIVE_LEGACY_FINISH);
  NSDictionary *idle=legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS);
  NSDictionary *again=legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS);
  if(([idle[@"phase"] isEqual:@"converting"] && [idle[@"processed"] unsignedLongLongValue]!=0) ||
     ([again[@"phase"] isEqual:@"converting"] && [again[@"processed"] unsignedLongLongValue]!=0))return 16;
  bool done=false, observedSkipped=false; int frames=0;
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  while (std::chrono::steady_clock::now()<deadline) {
    (void)axiom_native_frame(session,generation); ++frames;
    NSDictionary *r=legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS);
    if ([r[@"skipped"] integerValue] >= 2) observedSkipped=true;
    if ([r[@"phase"] isEqual:@"completed"]) {
      bool erased=false;
      for(NSDictionary *skip in r[@"report"][@"skipped"])
        if([skip[@"id"] isEqual:@"old"] && [skip[@"reason"] isEqual:@"erased-stroke"])erased=true;
      if(!erased)return 17;
      done=true;break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (!done || !observedSkipped) {std::fprintf(stderr,"not completed or skips not observed, frames=%d\n",frames);return 4;}
  NSDictionary *state=request(session,@{@"command":@"state"})[@"value"];
  if ([state[@"objects"] integerValue]!=4) return 5;
  NSDictionary *snap=request(session,@{@"command":@"snapshot",@"generation":state[@"generation"],@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1]});
  NSArray *raw=snap[@"bytes"]; NSMutableData *snapshot=[NSMutableData dataWithLength:raw.count];
  for (NSUInteger i=0;i<raw.count;i++) ((uint8_t *)snapshot.mutableBytes)[i]=[raw[i] unsignedCharValue];
  NSDictionary *snapshotRequest=@{@"command":@"snapshot",@"generation":state[@"generation"],@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1]};
  NSData *snapshotCommand=[NSJSONSerialization dataWithJSONObject:snapshotRequest options:0 error:nil];
  axiom_native_buffer jsonOut=0,binaryOut=0;
  if(axiom_native_call_binary(session,(const char*)snapshotCommand.bytes,snapshotCommand.length,nullptr,0,&jsonOut,&jsonOut)!=AXIOM_NATIVE_INVALID_ARGUMENT)return 30;
  if(axiom_native_call_binary(session,(const char*)snapshotCommand.bytes,snapshotCommand.length,nullptr,0,&jsonOut,&binaryOut)!=0||!jsonOut||!binaryOut)return 31;
  size_t jsonSize=0,binarySize=0;
  if(axiom_native_buffer_copy(jsonOut,nullptr,0,&jsonSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL ||
     axiom_native_buffer_copy(binaryOut,nullptr,0,&binarySize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 32;
  NSMutableData *jsonData=[NSMutableData dataWithLength:jsonSize],*binaryData=[NSMutableData dataWithLength:binarySize];
  if(axiom_native_buffer_copy(jsonOut,jsonData.mutableBytes,jsonSize,&jsonSize)!=0 ||
     axiom_native_buffer_copy(binaryOut,binaryData.mutableBytes,binarySize,&binarySize)!=0 ||
     axiom_native_buffer_release(jsonOut)!=0)return 33;
  NSDictionary *binaryReply=[NSJSONSerialization JSONObjectWithData:jsonData options:0 error:nil];
  if(![binaryReply[@"ok"] boolValue] || binaryReply[@"bytes"] ||
     ![binaryReply[@"checkpointDigest"] isEqual:snap[@"checkpointDigest"]] || ![binaryData isEqual:snapshot])return 34;
  NSDictionary *restore=@{@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1],@"checkpointDigest":snap[@"checkpointDigest"],@"resourceBinding":@"1"};
  if (axiom_native_detach(session,generation)!=0 || axiom_native_close(session)!=0) return 6;
  if(axiom_native_buffer_copy(binaryOut,binaryData.mutableBytes,binarySize,&binarySize)!=0 ||
     axiom_native_buffer_release(binaryOut)!=0 ||
     axiom_native_buffer_copy(binaryOut,nullptr,0,&binarySize)!=AXIOM_NATIVE_INVALID_ARGUMENT)return 35;
  opts=@{@"documentId":@"77777777777777777777777777777777",@"permission":@"localSingleUser",@"builtinFonts":@NO,@"restore":restore};
  optsBytes=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];
  if (axiom_native_create((const char *)optsBytes.bytes,optsBytes.length,(const uint8_t *)snapshot.bytes,snapshot.length,session)!=0 || axiom_native_attach(session,&view,&generation)!=0) return 7;
  state=request(session,@{@"command":@"state"})[@"value"];
  if ([state[@"objects"] integerValue]!=4) return 8;
  if (axiom_native_detach(session,generation)!=0 || axiom_native_close(session)!=0) return 9;
  // Cancelled staging must not yield a binary snapshot; a fresh instance can retry.
  opts=@{@"documentId":@"66666666666666666666666666666666",@"permission":@"localSingleUser",@"builtinFonts":@NO};
  optsBytes=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];
  if(axiom_native_create((const char*)optsBytes.bytes,optsBytes.length,nullptr,0,session)!=0 ||
     axiom_native_attach(session,&view,&generation)!=0)return 44;
  legacy(session,AXIOM_NATIVE_LEGACY_BEGIN);legacy(session,AXIOM_NATIVE_LEGACY_CANCEL);
  axiom_native_buffer cancelledJson=0,cancelledBytes=1;
  if(axiom_native_call_binary(session,blockedSnapshot,std::strlen(blockedSnapshot),nullptr,0,&cancelledJson,&cancelledBytes)!=0 ||
     !cancelledJson || cancelledBytes)return 45;
  size_t cancelledSize=0;if(axiom_native_buffer_copy(cancelledJson,nullptr,0,&cancelledSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 46;
  NSMutableData *cancelledData=[NSMutableData dataWithLength:cancelledSize];
  if(axiom_native_buffer_copy(cancelledJson,cancelledData.mutableBytes,cancelledSize,&cancelledSize)!=0 ||
     axiom_native_buffer_release(cancelledJson)!=0 ||
     [[NSJSONSerialization JSONObjectWithData:cancelledData options:0 error:nil][@"ok"] boolValue])return 47;
  if(axiom_native_detach(session,generation)!=AXIOM_NATIVE_REJECTED || axiom_native_close(session)!=0)return 48;
  if(axiom_native_create((const char*)optsBytes.bytes,optsBytes.length,nullptr,0,session)!=0 ||
     axiom_native_attach(session,&view,&generation)!=0)return 49;
  NSData *retry=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":@[shape(@"retry",20)]} options:0 error:nil];
  legacy(session,AXIOM_NATIVE_LEGACY_ONCE,retry);bool retried=false;
  for(int i=0;i<1000;i++){if(axiom_native_frame(session,generation)!=0)return 50;
    if([legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS)[@"phase"] isEqual:@"completed"]){retried=true;break;}
    std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  if(!retried || [request(session,@{@"command":@"state"})[@"value"][@"objects"] integerValue]!=1)return 51;
  if(axiom_native_detach(session,generation)!=0 || axiom_native_close(session)!=0)return 52;
  // One append with 1,000 active records crosses the internal byte chunk
  // size; the SDK, not the caller, handles its scheduling and backpressure.
  opts=@{@"documentId":@"55555555555555555555555555555555",@"permission":@"localSingleUser",@"builtinFonts":@NO};
  optsBytes=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];
  if(axiom_native_create((const char*)optsBytes.bytes,optsBytes.length,nullptr,0,session)!=0 ||
     axiom_native_attach(session,&view,&generation)!=0)return 53;
  NSMutableArray *many=[NSMutableArray arrayWithCapacity:1000];NSString *padding=[@"x" stringByPaddingToLength:256 withString:@"x" startingAtIndex:0];
  for(int i=0;i<1000;i++){NSDictionary *row=shape([NSString stringWithFormat:@"s-%d",i],i%30*12);
    NSMutableDictionary *data=[row[@"data"] mutableCopy];data[@"padding"]=padding;[many addObject:@{@"status":@1,@"data":data}];}
  NSData *largePage=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":many} options:0 error:nil];
  if(largePage.length<=262144)return 54;
  legacy(session,AXIOM_NATIVE_LEGACY_BEGIN);legacy(session,AXIOM_NATIVE_LEGACY_APPEND,largePage);waitForInput(session);
  legacy(session,AXIOM_NATIVE_LEGACY_FINISH);bool largeDone=false;auto largeDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
  while(std::chrono::steady_clock::now()<largeDeadline){if(axiom_native_frame(session,generation)!=0)return 55;
    if([legacy(session,AXIOM_NATIVE_LEGACY_PROGRESS)[@"phase"] isEqual:@"completed"]){largeDone=true;break;}
    std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  if(!largeDone)return 56;state=request(session,@{@"command":@"state"})[@"value"];
  if([state[@"objects"] integerValue]!=1000)return 57;
  NSDictionary *largeRequest=@{@"command":@"snapshot",@"generation":state[@"generation"],@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1]};
  NSData *largeCommand=[NSJSONSerialization dataWithJSONObject:largeRequest options:0 error:nil];axiom_native_buffer largeJson=0,largeBinary=0;
  if(axiom_native_call_binary(session,(const char*)largeCommand.bytes,largeCommand.length,nullptr,0,&largeJson,&largeBinary)!=0 || !largeJson || !largeBinary)return 58;
  size_t largeJsonSize=0,largeBinarySize=0;if(axiom_native_buffer_copy(largeJson,nullptr,0,&largeJsonSize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL ||
     axiom_native_buffer_copy(largeBinary,nullptr,0,&largeBinarySize)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 59;
  NSMutableData *largeJsonData=[NSMutableData dataWithLength:largeJsonSize],*largeSnapshot=[NSMutableData dataWithLength:largeBinarySize];
  if(axiom_native_buffer_copy(largeJson,largeJsonData.mutableBytes,largeJsonSize,&largeJsonSize)!=0 ||
     axiom_native_buffer_copy(largeBinary,largeSnapshot.mutableBytes,largeBinarySize,&largeBinarySize)!=0 ||
     axiom_native_buffer_release(largeJson)!=0 || axiom_native_buffer_release(largeBinary)!=0)return 60;
  NSDictionary *largeMeta=[NSJSONSerialization JSONObjectWithData:largeJsonData options:0 error:nil];
  if(![largeMeta[@"ok"] boolValue])return 61;
  NSDictionary *largeRestore=@{@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1],@"checkpointDigest":largeMeta[@"checkpointDigest"],@"resourceBinding":@"1"};
  if(axiom_native_detach(session,generation)!=0 || axiom_native_close(session)!=0)return 62;
  opts=@{@"documentId":@"55555555555555555555555555555555",@"permission":@"localSingleUser",@"builtinFonts":@NO,@"restore":largeRestore};
  optsBytes=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];
  if(axiom_native_create((const char*)optsBytes.bytes,optsBytes.length,(const uint8_t*)largeSnapshot.bytes,largeSnapshot.length,session)!=0 ||
     axiom_native_attach(session,&view,&generation)!=0 || [request(session,@{@"command":@"state"})[@"value"][@"objects"] integerValue]!=1000)return 63;
  if(axiom_native_detach(session,generation)!=0 || axiom_native_close(session)!=0)return 64;
  std::printf("native Metal synthetic import/reload: objects=4 frames=%d snapshotBytes=%lu\n",frames,(unsigned long)snapshot.length);
} return 0; }
