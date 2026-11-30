#import <React/RCTBridgeModule.h>
#import <React/RCTUtils.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// Consumer-app file dialogs. The SDK still owns image decoding and export.
@interface AxiomDemoFiles : NSObject <RCTBridgeModule, UIDocumentPickerDelegate>
@property(nonatomic, copy) RCTPromiseResolveBlock pickResolve;
@property(nonatomic, copy) RCTPromiseRejectBlock pickReject;
@end

@implementation AxiomDemoFiles
RCT_EXPORT_MODULE(AxiomDemoFiles)

+ (BOOL)requiresMainQueueSetup {
  return NO;
}

RCT_EXPORT_METHOD(pickImage:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
  dispatch_async(dispatch_get_main_queue(), ^{
    UIViewController *presenter = RCTPresentedViewController();
    if (!presenter.view.window || presenter.isBeingDismissed || self.pickResolve) {
      reject(@"PICKER_UNAVAILABLE", @"当前无法打开文件选择器", nil);
      return;
    }
    UIDocumentPickerViewController *picker =
        [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypePNG, UTTypeJPEG, UTTypeWebP]
                                                                   asCopy:YES];
    self.pickResolve = resolve;
    self.pickReject = reject;
    picker.delegate = self;
    [presenter presentViewController:picker animated:YES completion:nil];
  });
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
    UTType *type = [UTType typeWithFilenameExtension:url.pathExtension];
    NSString *mime = type.preferredMIMEType;
    const NSUInteger maxBytes = 32 * 1024 * 1024;
    [url getResourceValue:&length forKey:NSURLFileSizeKey error:&error];
    NSData *data = nil;
    if (length && length.unsignedLongLongValue <= maxBytes) {
      data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:&error];
    }
    if (accessible) [url stopAccessingSecurityScopedResource];
    if (![@[@"image/png", @"image/jpeg", @"image/webp"] containsObject:mime ?: @""] ||
        !data.length || data.length > maxBytes) {
      reject(@"IMAGE_FILE_REJECTED", @"请选择可读取且不超过 32 MB 的 PNG、JPEG 或 WebP 图片", error);
      return;
    }
    resolve(@{@"base64": [data base64EncodedStringWithOptions:0], @"mime": mime});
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
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSData *data = [[NSData alloc] initWithBase64EncodedString:base64 options:0];
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *directory = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *location = [directory URLByAppendingPathComponent:filename];
    NSError *error = nil;
    if (!data.length || ![files createDirectoryAtURL:directory withIntermediateDirectories:NO attributes:nil error:&error] ||
        ![data writeToURL:location options:NSDataWritingAtomic error:&error]) {
      [files removeItemAtURL:directory error:nil];
      reject(@"IMAGE_WRITE_FAILED", @"无法保存导出的图片", error);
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
        if (shareError) reject(@"IMAGE_SHARE_FAILED", @"图片分享未完成", shareError);
        else resolve(nil);
      };
      [presenter presentViewController:share animated:YES completion:nil];
    });
  });
}
@end
