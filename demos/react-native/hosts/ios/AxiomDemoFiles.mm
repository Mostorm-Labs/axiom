#import <React/RCTBridgeModule.h>
#import <React/RCTUtils.h>
#import <CommonCrypto/CommonDigest.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <cmath>
#include <zlib.h>

// Consumer-app file dialogs. Runtime owns image and Snapshot validation.
static const NSUInteger AxiomMaxImageFile = 32 * 1024 * 1024;
static const NSUInteger AxiomMaxDiagnosticFile = 256 * 1024 * 1024;
static const NSUInteger AxiomMaxDiagnosticPart = 128 * 1024 * 1024;

static NSData *AxiomTransformDiagnosticSnapshot(NSData *input, NSUInteger byteLength) {
  const BOOL decode = byteLength != 0;
  z_stream stream{};
  const int initialized = decode
      ? inflateInit2(&stream, MAX_WBITS + 16)
      : deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY);
  if (initialized != Z_OK) return nil;

  // Leave one byte for detecting excess output while still consuming the gzip trailer.
  const NSUInteger capacity = decode ? byteLength + 1 : deflateBound(&stream, input.length);
  NSMutableData *output = [NSMutableData dataWithLength:capacity];
  stream.next_in = const_cast<Bytef *>(static_cast<const Bytef *>(input.bytes));
  stream.avail_in = static_cast<uInt>(input.length);
  stream.next_out = static_cast<Bytef *>(output.mutableBytes);
  stream.avail_out = static_cast<uInt>(output.length);
  const int status = decode ? inflate(&stream, Z_FINISH) : deflate(&stream, Z_FINISH);
  const BOOL valid = status == Z_STREAM_END && stream.avail_in == 0 && stream.total_out > 0 &&
      (!decode || stream.total_out == byteLength);
  const NSUInteger length = stream.total_out;
  if (decode) inflateEnd(&stream);
  else deflateEnd(&stream);
  if (!valid) return nil;
  output.length = length;
  return output;
}

static NSString *AxiomFontDigest(NSData *data) {
  unsigned char digest[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(data.bytes, static_cast<CC_LONG>(data.length), digest);
  NSMutableString *sha256 = [NSMutableString stringWithString:@"sha256:"];
  for (unsigned char byte : digest) [sha256 appendFormat:@"%02x", static_cast<unsigned int>(byte)];
  return sha256;
}

@interface AxiomDemoFiles : NSObject <RCTBridgeModule, UIDocumentPickerDelegate>
@property(nonatomic, copy) RCTPromiseResolveBlock pickResolve;
@property(nonatomic, copy) RCTPromiseRejectBlock pickReject;
@property(nonatomic) BOOL pickingDiagnostic;
@property(nonatomic, copy) NSDictionary<NSString *, NSDictionary *> *diagnosticFonts;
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

- (NSDictionary<NSString *, NSDictionary *> *)bundledFonts {
  if (self.diagnosticFonts) return self.diagnosticFonts;
  NSURL *bundle = [NSBundle.mainBundle URLForResource:@"AxiomDemoFonts" withExtension:nil];
  if (!bundle) return @{};
  NSMutableDictionary<NSString *, NSDictionary *> *fonts = [NSMutableDictionary dictionary];
  void (^addFont)(NSDictionary *, NSString *) = ^(NSDictionary *entry, NSString *path) {
    NSString *digest = entry[@"sha256"];
    NSNumber *size = entry[@"bytes"];
    if (![digest isKindOfClass:NSString.class] || digest.length != 64 ||
        ![size isKindOfClass:NSNumber.class] || !size.unsignedLongLongValue ||
        size.unsignedLongLongValue > AxiomMaxDiagnosticPart) return;
    fonts[[@"sha256:" stringByAppendingString:digest]] =
      @{@"url": [bundle URLByAppendingPathComponent:path], @"byteLength": size};
  };
  NSData *notoData = [NSData dataWithContentsOfURL:[bundle URLByAppendingPathComponent:@"fonts/noto-sans-cjk-sc/resource.json"]];
  id noto = notoData ? [NSJSONSerialization JSONObjectWithData:notoData options:0 error:nil] : nil;
  if ([noto isKindOfClass:NSDictionary.class]) {
    addFont(noto, @"fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf");
  } else {
    NSURL *url = [bundle URLByAppendingPathComponent:@"fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf"];
    NSData *data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:nil];
    if (data.length && data.length <= AxiomMaxDiagnosticPart)
      fonts[AxiomFontDigest(data)] = @{@"url": url, @"byteLength": @(data.length)};
  }
  NSData *catalog = [NSData dataWithContentsOfURL:[bundle URLByAppendingPathComponent:@"fonts/catalog.json"]];
  NSDictionary *descriptor = catalog ? [NSJSONSerialization JSONObjectWithData:catalog options:0 error:nil] : nil;
  if ([descriptor isKindOfClass:NSDictionary.class] && [descriptor[@"fonts"] isKindOfClass:NSArray.class]) {
    for (id entry in descriptor[@"fonts"]) {
      NSString *file = [entry isKindOfClass:NSDictionary.class] ? entry[@"file"] : nil;
      if ([file isKindOfClass:NSString.class] && file.length && !file.isAbsolutePath &&
          ![file.pathComponents containsObject:@".."]) {
        addFont(entry, [@"fonts/" stringByAppendingString:file]);
      }
    }
  }
  self.diagnosticFonts = fonts;
  return self.diagnosticFonts;
}

RCT_EXPORT_METHOD(readDemoFont:(NSString *)path
                  resolve:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
  NSURL *root = [NSBundle.mainBundle URLForResource:@"AxiomDemoFonts" withExtension:nil];
  if (!root) { resolve(nil); return; }
  NSURL *url = [[root URLByAppendingPathComponent:path] URLByResolvingSymlinksInPath];
  if (![url.path hasPrefix:[root.URLByResolvingSymlinksInPath.path stringByAppendingString:@"/"]]) {
    reject(@"DEMO_FONT_PATH", @"无法读取 Demo 字体路径", nil);
    return;
  }
  NSData *data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:nil];
  if (data.length > AxiomMaxDiagnosticPart) {
    reject(@"DEMO_FONT_TOO_LARGE", @"Demo 字体超过读取限制", nil);
    return;
  }
  resolve(data ? [data base64EncodedStringWithOptions:0] : nil);
}

RCT_EXPORT_METHOD(listDiagnosticFonts:(RCTPromiseResolveBlock)resolve reject:(RCTPromiseRejectBlock)reject) {
  NSMutableDictionary *sizes = [NSMutableDictionary dictionary];
  [[self bundledFonts] enumerateKeysAndObjectsUsingBlock:^(NSString *sha256, NSDictionary *entry, BOOL *) {
    sizes[sha256] = entry[@"byteLength"];
  }];
  resolve(sizes);
}

RCT_EXPORT_METHOD(readDiagnosticFont:(NSString *)sha256
                  resolve:(RCTPromiseResolveBlock)resolve
                  reject:(RCTPromiseRejectBlock)reject) {
  NSDictionary *entry = [self bundledFonts][sha256];
  NSURL *url = entry[@"url"];
  NSData *data = url ? [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:nil] : nil;
  if (!data.length || data.length != [entry[@"byteLength"] unsignedLongLongValue] ||
      ![AxiomFontDigest(data) isEqualToString:sha256]) {
    reject(@"DIAGNOSTIC_FONT_UNAVAILABLE", @"无法读取匹配的字体资源", nil);
    return;
  }
  resolve([data base64EncodedStringWithOptions:0]);
}

RCT_EXPORT_METHOD(transformDiagnosticSnapshot:(NSString *)base64
                  byteLength:(nonnull NSNumber *)byteLength
                  resolve:(RCTPromiseResolveBlock)resolve
                  reject:(RCTPromiseRejectBlock)reject) {
  const double length = byteLength.doubleValue;
  if (base64.length > ((AxiomMaxDiagnosticPart + 2) / 3) * 4 || !std::isfinite(length) ||
      length < 0 || length > AxiomMaxDiagnosticPart || std::floor(length) != length) {
    reject(@"DIAGNOSTIC_SNAPSHOT_REJECTED", @"诊断快照长度无效", nil);
    return;
  }
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    NSData *input = [[NSData alloc] initWithBase64EncodedString:base64 options:0];
    NSData *output = input.length && input.length <= AxiomMaxDiagnosticPart
        ? AxiomTransformDiagnosticSnapshot(input, static_cast<NSUInteger>(length)) : nil;
    if (!output) reject(@"DIAGNOSTIC_SNAPSHOT_REJECTED", @"无法处理诊断快照", nil);
    else resolve([output base64EncodedStringWithOptions:0]);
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
