#import <React/RCTBridgeModule.h>
#import <UIKit/UIKit.h>
#import <mach/mach.h>
#import <sys/resource.h>

// Compiled only in a disposable copy of the external Demo host.
@interface SoakEvidence : NSObject <RCTBridgeModule>
@property(nonatomic, strong) NSFileHandle *output;
@end
@implementation SoakEvidence
RCT_EXPORT_MODULE(SoakEvidence)
+ (BOOL)requiresMainQueueSetup { return NO; }

RCT_EXPORT_METHOD(config:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
    NSString *spec = NSProcessInfo.processInfo.environment[@"AXIOM_SOAK"];
    if (!spec || [spec rangeOfString:@"^[a-f0-9]{16}:[0-9]+:[0-9]+:[a-z]+(?::[a-z]+)?$"
                             options:NSRegularExpressionSearch].location == NSNotFound) {
        reject(@"NO_CONFIG", @"Launch through run.py", nil);
        return;
    }
    NSURL *dir = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *url = [dir URLByAppendingPathComponent:[[spec substringToIndex:16] stringByAppendingString:@".jsonl"]];
    NSError *error = nil;
    if (![[NSData data] writeToURL:url options:NSDataWritingWithoutOverwriting error:&error] ||
        !(self.output = [NSFileHandle fileHandleForWritingToURL:url error:&error])) {
        reject(@"WRITE", @"Cannot open evidence", error);
        return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ UIApplication.sharedApplication.idleTimerDisabled = YES; });
    resolve(spec);
}

RCT_EXPORT_METHOD(record:(NSString *)line terminal:(BOOL)terminal
                  resolve:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
    NSData *data = [[line stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    NSError *error = nil;
    if (![self.output writeData:data error:&error]) {
        reject(@"WRITE", @"Cannot store evidence", error);
        return;
    }
    if (terminal) {
        [self.output closeFile];
        dispatch_async(dispatch_get_main_queue(), ^{ UIApplication.sharedApplication.idleTimerDisabled = NO; });
    }
    resolve(@YES);
}

RCT_EXPORT_METHOD(metrics:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
    task_vm_info_data_t vm = {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    struct rusage cpu = {};
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count) != KERN_SUCCESS ||
        getrusage(RUSAGE_SELF, &cpu)) {
        reject(@"METRICS", @"Cannot read process footprint", nil);
        return;
    }
    auto millis = [](timeval t) { return t.tv_sec*1000 + t.tv_usec/1000; };
    resolve(@{@"memoryKB":@(vm.phys_footprint / 1024), @"cpuMs":@(millis(cpu.ru_utime)+millis(cpu.ru_stime))});
}
@end
