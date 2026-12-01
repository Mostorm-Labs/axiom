#import <React/RCTBridgeModule.h>
#import <React/RCTUtils.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// Consumer-app file dialogs. Runtime owns image and Snapshot validation.
static const NSUInteger AxiomMaxImageFile = 32 * 1024 * 1024;
static const NSUInteger AxiomMaxDiagnosticFile = 256 * 1024 * 1024;
@interface AxiomDemoFiles : NSObject <RCTBridgeModule, UIDocumentPickerDelegate>
@property(nonatomic, copy) RCTPromiseResolveBlock pickResolve;
@property(nonatomic, copy) RCTPromiseRejectBlock pickReject;
@property(nonatomic) BOOL pickingDiagnostic;
@end

@implementation AxiomDemoFiles
RCT_EXPORT_MODULE(AxiomDemoFiles)

+ (BOOL)requiresMainQueueSetup {
  return NO;
}

- (void)pickFiles:(NSArray<UTType *> *)types
      diagnostic:(BOOL)diagnostic
          resolve:(RCTPromiseResolveBlock)resolve
           reject:(RCTPromiseRejectBlock)reject {
  dispatch_async(dispatch_get_main_queue(), ^{
    UIViewController *presenter = RCTPresentedViewController();
    if (!presenter.view.window || presenter.isBeingDismissed || self.pickResolve) {
      reject(@"PICKER_UNAVAILABLE", @"当前无法打开文件选择器", nil);
      return;
    }
    UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types
                                                                                                       asCopy:YES];
    self.pickResolve = resolve;
    self.pickReject = reject;
    self.pickingDiagnostic = diagnostic;
    picker.delegate = self;
    [presenter presentViewController:picker animated:YES completion:nil];
  });
}

RCT_EXPORT_METHOD(pickImage:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
  [self pickFiles:@[UTTypePNG, UTTypeJPEG, UTTypeWebP] diagnostic:NO resolve:resolve reject:reject];
}

RCT_EXPORT_METHOD(pickDiagnostic:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
  UTType *type = [UTType typeWithFilenameExtension:@"axiom-debug" conformingToType:UTTypeData];
  [self pickFiles:@[type ?: UTTypeData] diagnostic:YES resolve:resolve reject:reject];
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller {
  RCTPromiseResolveBlock resolve = self.pickResolve;
  self.pickResolve = nil;
  self.pickReject = nil;
  if (resolve) resolve(nil);
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
  RCTPromiseResolveBlock resolve = self.pickResolve;
  RCTPromiseRejectBlock reject = self.pickReject;
  BOOL diagnostic = self.pickingDiagnostic;
  self.pickResolve = nil;
  self.pickReject = nil;
  if (!resolve || !reject) return;
  NSURL *url = urls.firstObject;
  if (!url) {
    resolve(nil);
    return;
  }
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    BOOL accessible = [url startAccessingSecurityScopedResource];
    NSError *error = nil;
    NSNumber *length = nil;
    NSString *extension = url.pathExtension.lowercaseString;
    NSString *mime = [UTType typeWithFilenameExtension:extension].preferredMIMEType;
    const NSUInteger maxBytes = diagnostic ? AxiomMaxDiagnosticFile : AxiomMaxImageFile;
    const BOOL validType = diagnostic ? [extension isEqualToString:@"axiom-debug"]
        : [@[@"image/png", @"image/jpeg", @"image/webp"] containsObject:mime ?: @""];
    [url getResourceValue:&length forKey:NSURLFileSizeKey error:&error];
    NSData *data = nil;
    if (validType && length && length.unsignedLongLongValue <= maxBytes) {
      data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:&error];
    }
    if (accessible) [url stopAccessingSecurityScopedResource];
    if (!data.length || data.length > maxBytes) {
      if (diagnostic) reject(@"DIAGNOSTIC_FILE_REJECTED", @"请选择可读取且不超过 256 MiB 的 .axiom-debug 文件", error);
      else reject(@"IMAGE_FILE_REJECTED", @"请选择可读取且不超过 32 MB 的 PNG、JPEG 或 WebP 图片", error);
      return;
    }
    NSString *base64 = [data base64EncodedStringWithOptions:0];
    if (diagnostic) resolve(base64);
    else resolve(@{@"base64": base64, @"mime": mime});
  });
}

- (void)shareFile:(NSString *)filename
          base64:(NSString *)base64
         resolve:(RCTPromiseResolveBlock)resolve
          reject:(RCTPromiseRejectBlock)reject {
  const BOOL diagnostic = [filename.pathExtension isEqualToString:@"axiom-debug"];
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSData *data = [[NSData alloc] initWithBase64EncodedString:base64 options:0];
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *directory = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *location = [directory URLByAppendingPathComponent:filename];
    NSError *error = nil;
    if (!data.length || (diagnostic && data.length > AxiomMaxDiagnosticFile) ||
        ![files createDirectoryAtURL:directory withIntermediateDirectories:NO attributes:nil error:&error] ||
        ![data writeToURL:location options:NSDataWritingAtomic error:&error]) {
      [files removeItemAtURL:directory error:nil];
      reject(diagnostic ? @"DIAGNOSTIC_WRITE_FAILED" : @"IMAGE_WRITE_FAILED", @"无法保存导出的文件", error);
      return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{
      UIViewController *presenter = RCTPresentedViewController();
      if (!presenter.view.window || presenter.isBeingDismissed) {
        [files removeItemAtURL:directory error:nil];
        reject(@"SHARE_UNAVAILABLE", @"当前无法打开系统分享菜单", nil);
        return;
      }
      UIActivityViewController *share = [[UIActivityViewController alloc] initWithActivityItems:@[location]
                                                                          applicationActivities:nil];
      share.popoverPresentationController.sourceView = presenter.view;
      CGRect bounds = presenter.view.bounds;
      share.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds), 1, 1);
      share.completionWithItemsHandler = ^(UIActivityType activity, BOOL completed, NSArray *items, NSError *shareError) {
        [files removeItemAtURL:directory error:nil];
        if (shareError) reject(diagnostic ? @"DIAGNOSTIC_SHARE_FAILED" : @"IMAGE_SHARE_FAILED", @"文件分享未完成", shareError);
        else resolve(nil);
      };
      [presenter presentViewController:share animated:YES completion:nil];
    });
  });
}

RCT_EXPORT_METHOD(shareImage:(NSString *)filename
                  base64:(NSString *)base64
                  resolve:(RCTPromiseResolveBlock)resolve
                  reject:(RCTPromiseRejectBlock)reject) {
  if (![@[@"axiom-board.png", @"axiom-board.jpg", @"axiom-board.jpeg",
          @"axiom-image.png", @"axiom-image.jpg", @"axiom-image.webp"] containsObject:filename]) {
    reject(@"INVALID_FILENAME", @"图片文件名无效", nil);
    return;
  }
  [self shareFile:filename base64:base64 resolve:resolve reject:reject];
}

RCT_EXPORT_METHOD(shareDiagnostic:(NSString *)base64
                  resolve:(RCTPromiseResolveBlock)resolve
                  reject:(RCTPromiseRejectBlock)reject) {
  if (base64.length > ((AxiomMaxDiagnosticFile + 2) / 3) * 4) {
    reject(@"DIAGNOSTIC_FILE_REJECTED", @"诊断文件不能超过 256 MiB", nil);
    return;
  }
  [self shareFile:@"axiom-board.axiom-debug" base64:base64 resolve:resolve reject:reject];
}
@end
