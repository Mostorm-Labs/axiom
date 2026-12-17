#import <TargetConditionals.h>
#import "AxiomCanvasView.h"
// Fabric owns the source vector. The view retains only its own copy.
template<class Pixels>
static NSData* cursorData(const Pixels& values) {
  if(values.size()!=1026 || unsigned(values[0])>=32 || unsigned(values[1])>=32)return nil;
  return [NSData dataWithBytes:values.data() length:values.size()*sizeof(int32_t)];
}
#if TARGET_OS_OSX
#import <React/RCTViewComponentView.h>
#import <react/renderer/components/AxiomNativeSpec/ComponentDescriptors.h>
#import <react/renderer/components/AxiomNativeSpec/Props.h>

@interface AxiomCanvasView : RCTViewComponentView
@end

@implementation AxiomCanvasView {
  AxiomCanvasHost* _host;
}

+ (facebook::react::ComponentDescriptorProvider)componentDescriptorProvider {
  return facebook::react::concreteComponentDescriptorProvider<
      facebook::react::AxiomCanvasViewComponentDescriptor>();
}

- (instancetype)initWithFrame:(NSRect)frame {
  if ((self = [super initWithFrame:frame])) {
    _host = [[AxiomCanvasHost alloc] initWithFrame:self.bounds];
    _host.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    self.contentView = _host;
  }
  return self;
}

- (void)updateProps:(const facebook::react::Props::Shared&)props
           oldProps:(const facebook::react::Props::Shared&)oldProps {
  [super updateProps:props oldProps:oldProps];
  const auto& value = *std::static_pointer_cast<const facebook::react::AxiomCanvasViewProps>(props);
  _host.sessionToken = @(value.sessionToken.c_str());
  _host.mouseCursorPixels = cursorData(value.mouseCursorPixels);
}

- (void)prepareForRecycle {
  [_host detach];
  _host.sessionToken = nil;
  _host.mouseCursorPixels = nil;
  [super prepareForRecycle];
}

@end

Class<RCTComponentViewProtocol> AxiomCanvasViewCls(void) {
  return AxiomCanvasView.class;
}
#else
#import <React/RCTViewComponentView.h>
#import <react/renderer/components/AxiomNativeSpec/ComponentDescriptors.h>
#import <react/renderer/components/AxiomNativeSpec/Props.h>
@interface AxiomCanvasView:RCTViewComponentView
@end
@implementation AxiomCanvasView{
 AxiomCanvasHost* _host;
}
+ (facebook::react::ComponentDescriptorProvider)componentDescriptorProvider{return facebook::react::concreteComponentDescriptorProvider<facebook::react::AxiomCanvasViewComponentDescriptor>();}
- (instancetype)initWithFrame:(CGRect)frame{if((self=[super initWithFrame:frame])){_host=[[AxiomCanvasHost alloc]initWithFrame:self.bounds];_host.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;self.contentView=_host;}return self;}
- (void)updateProps:(const facebook::react::Props::Shared&)props oldProps:(const facebook::react::Props::Shared&)oldProps{[super updateProps:props oldProps:oldProps];const auto& value=*std::static_pointer_cast<const facebook::react::AxiomCanvasViewProps>(props);_host.sessionToken=@(value.sessionToken.c_str());_host.mouseCursorPixels=cursorData(value.mouseCursorPixels);}
- (void)prepareForRecycle{[_host detach];_host.sessionToken=nil;_host.mouseCursorPixels=nil;[super prepareForRecycle];}
@end
Class<RCTComponentViewProtocol> AxiomCanvasViewCls(void){return AxiomCanvasView.class;}
#endif
