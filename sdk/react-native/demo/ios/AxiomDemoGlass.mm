#import <React/RCTViewManager.h>
#import <UIKit/UIKit.h>

#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST && __IPHONE_OS_VERSION_MAX_ALLOWED >= 260000

@interface AxiomDemoGlassView : UIVisualEffectView
@property(nonatomic) BOOL darkAppearance;
@property(nonatomic, copy) UIColor *glassTintColor;
@property(nonatomic) CGFloat glassCornerRadius;
@property(nonatomic) BOOL glassAuxiliary;
@end

@implementation AxiomDemoGlassView
- (void)didSetProps:(NSArray<NSString *> *)changedProps {
  if (@available(iOS 26.0, *)) {
    self.overrideUserInterfaceStyle = self.darkAppearance ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
    self.cornerConfiguration = self.glassCornerRadius > 0
        ? [UICornerConfiguration configurationWithRadius:[UICornerRadius fixedRadius:self.glassCornerRadius]]
        : [UICornerConfiguration capsuleConfiguration];
    UIGlassEffect *effect = [UIGlassEffect effectWithStyle:self.glassAuxiliary ? UIGlassEffectStyleClear : UIGlassEffectStyleRegular];
    effect.tintColor = self.glassTintColor;
    self.effect = effect;
  }
}
@end

@interface AxiomDemoGlassManager : RCTViewManager
@end

@implementation AxiomDemoGlassManager
RCT_EXTERN void RCTRegisterModule(Class);

+ (NSString *)moduleName {
  return @"AxiomDemoGlass";
}

+ (void)load {
  if (@available(iOS 26.0, *)) {
    if (!NSProcessInfo.processInfo.iOSAppOnMac) RCTRegisterModule(self);
  }
}

RCT_EXPORT_VIEW_PROPERTY(darkAppearance, BOOL)
RCT_EXPORT_VIEW_PROPERTY(glassTintColor, UIColor)
RCT_EXPORT_VIEW_PROPERTY(glassCornerRadius, CGFloat)
RCT_EXPORT_VIEW_PROPERTY(glassAuxiliary, BOOL)

- (UIView *)view {
  AxiomDemoGlassView *glass = [[AxiomDemoGlassView alloc] initWithEffect:nil];
  glass.userInteractionEnabled = NO;
  glass.accessibilityElementsHidden = YES;
  return glass;
}
@end

#endif
