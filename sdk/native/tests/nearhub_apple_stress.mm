#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>
#include <axiom/native.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/resource.h>
#include <mach/mach.h>
#include <thread>
#include <vector>
using Clock = std::chrono::steady_clock;
static double admissionTotal=0, admissionMax=0, workerWaitTotal=0;
static NSMutableData *wholePage=nil;
static bool needsComma=false;
enum Phase : unsigned { Input, Scan, Plan, Commit, Render, SnapshotSdk, SnapshotHost, Reopen, PhaseCount };
static std::atomic<unsigned> phase{Input};
static std::array<std::atomic<std::uint64_t>,PhaseCount> phasePeak{},phaseStart{},phaseEnd{};
static std::atomic<bool> sampling{true};
static std::uint64_t residentBytes() {
 mach_task_basic_info_data_t info{}; mach_msg_type_number_t count=MACH_TASK_BASIC_INFO_COUNT;
 return task_info(mach_task_self(),MACH_TASK_BASIC_INFO,reinterpret_cast<task_info_t>(&info),&count)==KERN_SUCCESS
     ? static_cast<std::uint64_t>(info.resident_size) : 0;
}
static void recordPeak(unsigned p,std::uint64_t rss) {
 auto prev=phasePeak[p].load(std::memory_order_relaxed);
 while(prev<rss && !phasePeak[p].compare_exchange_weak(prev,rss,std::memory_order_relaxed)) {}
}
static void enterPhase(Phase next) {
 auto rss=residentBytes();auto old=phase.exchange(next);phaseEnd[old].store(rss);phaseStart[next].store(rss);recordPeak(next,rss);
}
static double ms(Clock::time_point t) { return std::chrono::duration<double,std::milli>(Clock::now()-t).count(); }
static NSDictionary *decode(axiom_native_buffer b) {
 size_t n=0; if(axiom_native_buffer_copy(b,nullptr,0,&n)!=AXIOM_NATIVE_BUFFER_TOO_SMALL) std::abort();
 NSMutableData *bytes=[NSMutableData dataWithLength:n];
 if(axiom_native_buffer_copy(b,bytes.mutableBytes,n,&n)!=0 || axiom_native_buffer_release(b)!=0) std::abort();
 NSDictionary *out=[NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
 if(![out[@"ok"] boolValue]) { std::fprintf(stderr,"SDK rejected synthetic test: %s\n",[[out description] UTF8String]);std::abort(); }
 return out;
}
static NSDictionary *legacy(const char *s,uint32_t action,NSData *payload=nil) {
 axiom_native_buffer b=0;
 if(axiom_native_import_legacy_json(s,action,(const uint8_t*)payload.bytes,payload.length,nullptr,0,&b)!=0)std::abort();
 return decode(b);
}
static NSDictionary *request(const char *s,NSDictionary *value) {
 NSData *data=[NSJSONSerialization dataWithJSONObject:value options:0 error:nil]; axiom_native_buffer b=0;
 if(axiom_native_call(s,(const char*)data.bytes,data.length,nullptr,0,&b)!=0)std::abort();return decode(b);
}
static void waitInput(const char *s) {
 for(int i=0;i<60000;i++) {
  NSDictionary *p=legacy(s,AXIOM_NATIVE_LEGACY_PROGRESS);
  if([p[@"readyForInput"] boolValue])return;
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }
 std::fprintf(stderr,"input timeout\n");std::abort();
}
static void append(const char *s,NSArray *rows,std::size_t& sourceBytes) {
 if(wholePage){
  NSData *part=[NSJSONSerialization dataWithJSONObject:rows options:0 error:nil];
  if(needsComma)[wholePage appendBytes:"," length:1];
  [wholePage appendBytes:static_cast<const char*>(part.bytes)+1 length:part.length-2];needsComma=true;return;
 }
 NSData *batch=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"rows":rows} options:0 error:nil];
 sourceBytes+=batch.length;
 auto start=Clock::now();legacy(s,AXIOM_NATIVE_LEGACY_APPEND,batch);
 const double admission=ms(start);admissionTotal+=admission;admissionMax=std::max(admissionMax,admission);
 start=Clock::now();waitInput(s);workerWaitTotal+=ms(start);
}
int main(){ @autoreleasepool {
 const char* countEnv=std::getenv("AXIOM_NEARHUB_STRESS_SHAPES");
 const int shapeCount=countEnv?std::atoi(countEnv):11000;
 if(shapeCount<2 || shapeCount>100000)return 10;
 if(axiom_native_initialize(nullptr,0)!=0)return 1;
 NSDictionary *opts=@{@"documentId":@"11111111111111111111111111111111",@"permission":@"localSingleUser",@"builtinFonts":@YES};
 NSData *o=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];char s[33]={};
 if(axiom_native_create((const char*)o.bytes,o.length,nullptr,0,s)!=0)return 2;
 CAMetalLayer *a=[CAMetalLayer layer],*b=[CAMetalLayer layer];
 axiom_native_view view={sizeof(view),AXIOM_NATIVE_ABI_VERSION,(__bridge void*)a,(__bridge void*)b,512,512,1};uint64_t generation=0;
 if(axiom_native_attach(s,&view,&generation)!=0)return 3;
 struct rusage initialUsage{};getrusage(RUSAGE_SELF,&initialUsage);
 phaseStart[Input]=residentBytes();recordPeak(Input,phaseStart[Input]);
 std::thread sampler([]{while(sampling.load(std::memory_order_relaxed)) {
  auto p=phase.load(std::memory_order_relaxed);recordPeak(p,residentBytes());
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
 }});
 const auto begin=Clock::now();std::size_t sourceBytes=0;
 if(std::getenv("AXIOM_NEARHUB_STRESS_ONCE")){
  wholePage=[NSMutableData new];const char *prefix="{\"version\":1,\"rows\":[";[wholePage appendBytes:prefix length:std::strlen(prefix)];
 } else legacy(s,AXIOM_NATIVE_LEGACY_BEGIN);
 NSDictionary *link=@{@"status":@1,@"data":@{@"id":@"link",@"name":@"displayLink",@"from":@{@"target":@"shape-0",@"direction":@"InRectPosition.rightCenter"},@"to":@{@"target":@"shape-1",@"direction":@"InRectPosition.leftCenter"},@"lineColor":@"{\"placeIndex\":0}",@"linkStyle":@1}};
 NSDictionary *erase=@{@"status":@1,@"data":@{@"id":@"erase",@"name":@"displayLine",@"x":@0,@"y":@5000,@"createTime":@90,@"isEraser":@YES,@"lineWidth":@2,@"points":@[@{@"x":@0,@"y":@0},@{@"x":@100,@"y":@0}]}};
 append(s,@[link,erase],sourceBytes);
 NSString *padding=[@"x" stringByPaddingToLength:800 withString:@"x" startingAtIndex:0];
 for(int base=0;base<shapeCount;base+=1000){ @autoreleasepool {
  NSMutableArray *rows=[NSMutableArray arrayWithCapacity:1000];
  for(int i=base;i<std::min(base+1000,shapeCount);i++){
   NSMutableDictionary *data=[@{@"id":[NSString stringWithFormat:@"shape-%d",i],@"name":@"displayGraphics",@"x":@(i%100*12),@"y":@(i/100*12),@"width":@10,@"height":@10,@"item":@{@"id":@0},@"bgColor":@"{\"placeIndex\":11}",@"lineColor":@"{\"placeIndex\":0}",@"unusedPadding":padding} mutableCopy];
   if(i==0){data[@"text"]=@"synthetic";data[@"fontColor"]=@"{\"placeIndex\":0}";}
   [rows addObject:@{@"status":@1,@"data":data}];
  }
  append(s,rows,sourceBytes);
 }}
 for(int i=0;i<71;i++){ @autoreleasepool {
  NSMutableArray *points=[NSMutableArray arrayWithCapacity:4096];
  for(int j=0;j<4096;j++)[points addObject:@{@"x":@(j),@"y":@(std::getenv("AXIOM_NEARHUB_STRESS_ZIGZAG") ? j%2 : 0)}];
  NSDictionary *data=@{@"id":[NSString stringWithFormat:@"ink-%d",i],@"name":@"displayLine",@"x":@0,@"y":@(i==70?5000:5000+i*100),@"createTime":@(i==70?100:i+1),@"isEraser":@NO,@"lineWidth":@2,@"lineColor":@"{\"placeIndex\":0}",@"points":points};
  append(s,@[@{@"status":@1,@"data":data}],sourceBytes);
 }}
 struct rusage beforeSubmit{};getrusage(RUSAGE_SELF,&beforeSubmit);
 if(wholePage){
  [wholePage appendBytes:"]}" length:2];sourceBytes=wholePage.length;
  enterPhase(Scan);
  auto start=Clock::now();legacy(s,AXIOM_NATIVE_LEGACY_ONCE,wholePage);
  admissionTotal=admissionMax=ms(start);wholePage=nil;
 } else { enterPhase(Scan); legacy(s,AXIOM_NATIVE_LEGACY_FINISH); }
 const double scan=ms(begin);const auto commitStart=Clock::now();
 std::vector<double> frames,commitFrames;bool done=false;int converted=0,skipped=0;
 double scanAfterSubmit=-1, planFinished=-1, finalFrame=0;
 double longestFrame=0;unsigned long long previousProcessed=0,longestBefore=0,longestAfter=0;
 NSString *longestPhase=@"unknown";
 const auto deadline=Clock::now()+std::chrono::minutes(3);
 while(Clock::now()<deadline){ @autoreleasepool {
  auto start=Clock::now();if(axiom_native_frame(s,generation)!=0)return 4;frames.push_back(ms(start));
  NSDictionary *p=legacy(s,AXIOM_NATIVE_LEGACY_PROGRESS);
  const auto processed=[p[@"processed"] unsignedLongLongValue];
  if(frames.back()>longestFrame){longestFrame=frames.back();longestBefore=previousProcessed;
   longestAfter=processed;longestPhase=[p[@"phase"] copy]?:@"unknown";}
  previousProcessed=processed;
  if([p[@"phase"] isEqual:@"planning"] && phase.load()==Scan)enterPhase(Plan);
  if([p[@"phase"] isEqual:@"converting"] && phase.load()!=Commit)enterPhase(Commit);
  if([p[@"phase"] isEqual:@"converting"] || [p[@"phase"] isEqual:@"completed"])
   commitFrames.push_back(frames.back());
  if(scanAfterSubmit<0 && ![p[@"phase"] isEqual:@"scanning"])scanAfterSubmit=ms(commitStart);
  if(planFinished<0 && ([p[@"phase"] isEqual:@"converting"] || [p[@"phase"] isEqual:@"completed"]))
   planFinished=ms(commitStart);
  if([p[@"phase"] isEqual:@"completed"]){ converted=[p[@"report"][@"converted"] intValue];skipped=(int)[p[@"report"][@"skipped"] count];done=true;break;}
  if([p[@"phase"] isEqual:@"scanning"] || [p[@"phase"] isEqual:@"planning"])
   std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }}
 if(!done || (shapeCount>=10000 && sourceBytes<=8388608) || converted!=shapeCount+71 || skipped!=2){std::fprintf(stderr,"count/time failure bytes=%zu converted=%d skipped=%d\n",sourceBytes,converted,skipped);return 5;}
 const double commit=ms(commitStart);enterPhase(Render);auto renderStart=Clock::now();
 if(axiom_native_frame(s,generation)!=0)return 11;finalFrame=ms(renderStart);
 enterPhase(SnapshotSdk);auto snapshotStart=Clock::now();
 NSDictionary *state=request(s,@{@"command":@"state"})[@"value"];
 NSData *bytes=nil;NSDictionary *restore=nil;double snapshotSdkMs=0, snapshotHostMs=0;
 @autoreleasepool {
  NSDictionary *cmd=@{@"command":@"snapshot",@"generation":state[@"generation"],@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1]};
  NSData *encoded=[NSJSONSerialization dataWithJSONObject:cmd options:0 error:nil];axiom_native_buffer out=0,binary=0;
  const bool separate=std::getenv("AXIOM_NEARHUB_STRESS_BINARY")!=nullptr;
  const int status=separate?axiom_native_call_binary(s,(const char*)encoded.bytes,encoded.length,nullptr,0,&out,&binary)
                           :axiom_native_call(s,(const char*)encoded.bytes,encoded.length,nullptr,0,&out);
  if(status!=0)return 12;
  snapshotSdkMs=ms(snapshotStart);enterPhase(SnapshotHost);auto hostStart=Clock::now();
  NSDictionary *snap=decode(out);NSMutableData *data=nil;
  if(separate) {
   size_t size=0;if(!binary||axiom_native_buffer_copy(binary,nullptr,0,&size)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)return 13;
   data=[NSMutableData dataWithLength:size];
   if(axiom_native_buffer_copy(binary,data.mutableBytes,size,&size)!=0 || axiom_native_buffer_release(binary)!=0)return 14;
  } else {
   NSArray *raw=snap[@"bytes"];data=[NSMutableData dataWithLength:raw.count];
   for(NSUInteger i=0;i<raw.count;i++)((uint8_t*)data.mutableBytes)[i]=[raw[i] unsignedCharValue];
  }
  bytes=[data copy];restore=[@{@"documentRevision":@"1",@"recoveryFrontier":@[@8,@1,@16,@1,@24,@1],@"checkpointDigest":snap[@"checkpointDigest"],@"resourceBinding":@"1"} copy];
  snapshotHostMs=ms(hostStart);
 }
 enterPhase(Reopen);
 const double snapshot=ms(snapshotStart);auto reopenStart=Clock::now();
 if(axiom_native_detach(s,generation)!=0||axiom_native_close(s)!=0)return 6;
 opts=@{@"documentId":@"11111111111111111111111111111111",@"permission":@"localSingleUser",@"builtinFonts":@YES,@"restore":restore};
 o=[NSJSONSerialization dataWithJSONObject:opts options:0 error:nil];
 if(axiom_native_create((const char*)o.bytes,o.length,(const uint8_t*)bytes.bytes,bytes.length,s)!=0||axiom_native_attach(s,&view,&generation)!=0)return 7;
 NSDictionary *reopened=request(s,@{@"command":@"state"})[@"value"];
 if([reopened[@"objects"] integerValue]!=[state[@"objects"] integerValue])return 8;
 double reopen=ms(reopenStart);if(axiom_native_detach(s,generation)!=0||axiom_native_close(s)!=0)return 9;
 phaseEnd[Reopen]=residentBytes();sampling=false;sampler.join();
 std::sort(frames.begin(),frames.end());std::sort(commitFrames.begin(),commitFrames.end());struct rusage usage{};getrusage(RUSAGE_SELF,&usage);
 std::printf("bytes=%zu rows=%d converted=%d skipped=%d objects=%ld scan_wall_ms=%.1f admission_total_ms=%.1f admission_max_ms=%.2f worker_wait_ms=%.1f scan_after_submit_ms=%.1f planning_ms=%.1f commit_ms=%.1f final_frame_ms=%.1f snapshot_ms=%.1f reopen_ms=%.1f frames=%zu frame_p95_ms=%.2f frame_max_ms=%.2f commit_frame_p95_ms=%.2f commit_frame_max_ms=%.2f initial_highwater_rss_bytes=%ld presubmit_highwater_rss_bytes=%ld peak_rss_bytes=%ld peak_above_presubmit_highwater_bytes=%ld snapshot_bytes=%lu\n",sourceBytes,shapeCount+73,converted,skipped,(long)[state[@"objects"] integerValue],scan,admissionTotal,admissionMax,workerWaitTotal,scanAfterSubmit,planFinished-scanAfterSubmit,commit-planFinished,finalFrame,snapshot,reopen,frames.size(),frames[frames.size()*95/100],frames.back(),commitFrames[commitFrames.size()*95/100],commitFrames.back(),initialUsage.ru_maxrss,beforeSubmit.ru_maxrss,usage.ru_maxrss,usage.ru_maxrss-beforeSubmit.ru_maxrss,(unsigned long)bytes.length);
 const char* names[]={"input","scan","plan","commit","render","snapshot_sdk","snapshot_host","reopen"};
 for(unsigned i=0;i<PhaseCount;i++)std::printf("rss phase=%s start=%llu peak=%llu end=%llu\n",names[i],(unsigned long long)phaseStart[i].load(),(unsigned long long)phasePeak[i].load(),(unsigned long long)phaseEnd[i].load());
 std::printf("snapshot_sdk_ms=%.1f snapshot_host_ms=%.1f rss_sample_interval_ms=2\n",snapshotSdkMs,snapshotHostMs);
 std::printf("longest_frame_ms=%.2f phase=%s processed_before=%llu processed_after=%llu\n",longestFrame,longestPhase.UTF8String,longestBefore,longestAfter);
 }return 0;}
