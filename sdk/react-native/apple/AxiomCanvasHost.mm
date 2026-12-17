#import "AxiomCanvasView.h"
#import "AxiomNative.h"
#import <QuartzCore/CAMetalLayer.h>

#include <map>
#include <vector>

#if !TARGET_OS_OSX
@interface AxiomCanvasHost () <UIPointerInteractionDelegate>
@end
#endif

// Both host views use logical points with positive Y down. Center the path on
// the hotspot before rotating it into the octant supplied by the Runtime.
static CGPathRef newSelectionArrow(uint32_t cursor) {
 const bool turn=cursor>=5;
 // The curved arrow is drawn for the upper-right corner, resize for east.
 const auto angle=(turn ? (cursor-4)%8 : cursor-1)*0.7853981633974483;
 const auto t=CGAffineTransformMakeRotation(angle);
 CGMutablePathRef path=CGPathCreateMutable();
 if(turn) {
  CGPathMoveToPoint(path,&t,-11,-5);
  CGPathAddArcToPoint(path,&t,5,-5,5,11,11);
  CGPathAddLineToPoint(path,&t,5,11);
  CGPathMoveToPoint(path,&t,-7,-9); CGPathAddLineToPoint(path,&t,-11,-5);
  CGPathAddLineToPoint(path,&t,-7,-1);
  CGPathMoveToPoint(path,&t,1,7); CGPathAddLineToPoint(path,&t,5,11);
  CGPathAddLineToPoint(path,&t,9,7);
 } else {
  CGPathMoveToPoint(path,&t,-12,0); CGPathAddLineToPoint(path,&t,12,0);
  for(int sign : {-1,1}) {
   CGPathMoveToPoint(path,&t,7*sign,-5); CGPathAddLineToPoint(path,&t,12*sign,0);
   CGPathAddLineToPoint(path,&t,7*sign,5);
  }
 }
 return path;
}

@implementation AxiomCanvasHost{
 CAMetalLayer* _canonical;
 CAMetalLayer* _preview;
 NSTimer* _timer;
 std::uint64_t _attachment;
 CGSize _size;
 CGFloat _scale;
#if TARGET_OS_OSX
 BOOL _mouse;
 NSTrackingArea* _hoverArea;
 NSCursor* _selectionCursors[13];
 NSCursor* _brushCursor;
#else
 std::map<UITouch*,std::uint64_t> _touches;
 std::uint64_t _nextTouch;
 UIBezierPath* _brushShape;
 UIPointerInteraction* _pointerInteraction API_AVAILABLE(ios(13.4));
#endif
}
#if TARGET_OS_OSX
- (BOOL)isFlipped{return YES;}
- (BOOL)acceptsFirstResponder{return YES;}
#endif
- (instancetype)initWithFrame:(CGRect)frame{
 if((self=[super initWithFrame:frame])){
#if TARGET_OS_OSX
  self.wantsLayer=YES;
#else
  self.multipleTouchEnabled=YES;
  if (@available(iOS 13.4,*)) {
   _pointerInteraction=[[UIPointerInteraction alloc] initWithDelegate:self];
   [self addInteraction:_pointerInteraction];
  }
#endif
  _canonical=[CAMetalLayer layer];_preview=[CAMetalLayer layer];_preview.opaque=NO;
  // Do not rely on AppKit/Core Animation's implicit sublayer ordering. The
  // canonical surface is the base and the transparent preview must composite
  // above it while a pointer session is active.
  _canonical.zPosition=0.0;
  _preview.zPosition=1.0;
  [self.layer addSublayer:_canonical];[self.layer addSublayer:_preview];
  __weak AxiomCanvasHost* weak=self;
  _timer=[NSTimer timerWithTimeInterval:1.0/60 repeats:YES block:^(NSTimer*){[weak serviceFrame];}];
  // AppKit switches to NSEventTrackingRunLoopMode while the mouse is held
  // and dragged. Common modes keep preview/canonical frame servicing alive
  // during that mode instead of waiting until mouse-up.
  [[NSRunLoop currentRunLoop] addTimer:_timer forMode:NSRunLoopCommonModes];
 }return self;
}
- (void)dealloc{[_timer invalidate];[self detach];}
- (void)setSessionToken:(NSString*)token{if([_sessionToken isEqualToString:token])return;[self detach];_sessionToken=[token copy];[self bind];}
- (void)detach{if(_attachment&&_sessionToken)axiom_native_detach(_sessionToken.UTF8String,_attachment);_attachment=0;_preview.hidden=YES;}
- (void)bind{
 if(!_sessionToken.length||self.bounds.size.width<=0||self.bounds.size.height<=0)return;
#if TARGET_OS_OSX
 const auto scale=self.window.backingScaleFactor?:NSScreen.mainScreen.backingScaleFactor;
#else
 const auto scale=self.window.screen.scale?:UIScreen.mainScreen.scale;
#endif
 _canonical.frame=_preview.frame=self.bounds;_canonical.contentsScale=_preview.contentsScale=scale;
 if(!_attachment){axiom_native_view view{sizeof(view),1,(__bridge void*)_canonical,(__bridge void*)_preview,float(self.bounds.size.width),float(self.bounds.size.height),float(scale)};(void)axiom_native_attach(_sessionToken.UTF8String,&view,&_attachment);}
 else if(!CGSizeEqualToSize(_size,self.bounds.size)||_scale!=scale)(void)axiom_native_resize(_sessionToken.UTF8String,_attachment,float(self.bounds.size.width),float(self.bounds.size.height),float(scale));
 _size=self.bounds.size;_scale=scale;
}
#if TARGET_OS_OSX
- (void)layout{[super layout];[self bind];}
- (void)viewDidMoveToWindow{[super viewDidMoveToWindow];if(self.window)[self bind];else[self detach];}
#else
- (void)layoutSubviews{[super layoutSubviews];[self bind];}
- (void)didMoveToWindow{[super didMoveToWindow];if(self.window)[self bind];else[self detach];}
#endif
- (void)serviceFrame{if(_attachment&&_sessionToken)(void)axiom_native_frame(_sessionToken.UTF8String,_attachment);}
- (void)setMouseCursorPixels:(NSData*)value {
 if(_mouseCursorPixels==value || [_mouseCursorPixels isEqualToData:value])return;
 _mouseCursorPixels=[value copy];
 const auto* data=value.length==1026*sizeof(uint32_t) ? static_cast<const uint32_t*>(value.bytes) : nullptr;
 if(data && (data[0]>=32 || data[1]>=32))data=nullptr;
#if TARGET_OS_OSX
 const bool wasActive=_brushCursor && NSCursor.currentCursor==_brushCursor;
 _brushCursor=nil;
 if(data) {
  NSBitmapImageRep* rep=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:32 pixelsHigh:32
   bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
   bitmapFormat:NSBitmapFormatAlphaNonpremultiplied bytesPerRow:128 bitsPerPixel:32];
  auto* dst=rep.bitmapData;
  if(dst) {
   for(int i=0;i<1024;i++) {
    const auto pixel=data[2+i];
    *dst++=(pixel>>16)&255; *dst++=(pixel>>8)&255; *dst++=pixel&255; *dst++=pixel>>24;
   }
   NSImage* image=[[NSImage alloc]initWithSize:NSMakeSize(32,32)];
   [image addRepresentation:rep];
   _brushCursor=[[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(data[0],data[1])];
  }
 }
 if(wasActive)[(_brushCursor ?: NSCursor.arrowCursor) set];
#else
 // UIKit pointer shapes are monochrome. Trace opaque spans relative to the nib.
 _brushShape=nil;
 if(data) {
  _brushShape=[UIBezierPath bezierPath];
  for(int y=0;y<32;++y) {
   int start=-1;
   for(int x=0;x<=32;++x) {
    const bool opaque=x<32 && (data[2+32*y+x]>>24)>=128;
    if(opaque && start<0)start=x;
    if(!opaque && start>=0) {
     const auto rect=CGRectMake(start-int(data[0]),y-int(data[1]),x-start,1);
     [_brushShape appendPath:[UIBezierPath bezierPathWithRect:rect]];
     start=-1;
    }
   }
  }
 }
 if(@available(iOS 13.4,*))[_pointerInteraction invalidate];
#endif
}
- (uint32_t)cursorAt:(CGPoint)p {
 uint32_t cursor=0;
 if(_attachment && _sessionToken.length)
  axiom_native_hover_cursor(_sessionToken.UTF8String,_attachment,float(p.x),float(p.y),&cursor);
 return cursor;
}
#if TARGET_OS_OSX
- (void)updateTrackingAreas {
 [super updateTrackingAreas];
 if(_hoverArea) [self removeTrackingArea:_hoverArea];
 _hoverArea=[[NSTrackingArea alloc] initWithRect:NSZeroRect
   options:NSTrackingMouseMoved|NSTrackingMouseEnteredAndExited|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect
   owner:self userInfo:nil];
 [self addTrackingArea:_hoverArea];
}
- (void)mouseMoved:(NSEvent*)event {
 if(_mouse)return;
 if(_brushCursor) { [_brushCursor set]; return; }
 const auto code=[self cursorAt:[self convertPoint:event.locationInWindow fromView:nil]];
 if(!code || code>12) { [NSCursor.arrowCursor set]; return; }
 if(!_selectionCursors[code]) {
  NSImage* image=[NSImage imageWithSize:NSMakeSize(32,32) flipped:YES drawingHandler:^BOOL(NSRect rect) {
   auto context=NSGraphicsContext.currentContext.CGContext;
   CGPathRef arrow=newSelectionArrow(code);
   CGContextSaveGState(context);
   CGContextTranslateCTM(context,NSMidX(rect),NSMidY(rect));
   CGContextSetLineJoin(context,kCGLineJoinRound);
   CGContextSetLineCap(context,kCGLineCapRound);
   for(int w : {4,2}) {
    CGContextSetGrayStrokeColor(context,w==4?1:0,1);
    CGContextSetLineWidth(context,w);
    CGContextAddPath(context,arrow); CGContextStrokePath(context);
   }
   CGContextRestoreGState(context); CGPathRelease(arrow);
   return YES;
  }];
  _selectionCursors[code]=[[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(16,16)];
 }
 [_selectionCursors[code] set];
}
- (void)mouseEntered:(NSEvent*)event { [self mouseMoved:event]; }
- (void)mouseExited:(NSEvent*)event {
 (void)event;
 [self cursorAt:CGPointMake(-1,-1)];
 [NSCursor.arrowCursor set];
}
#else
- (UIPointerRegion*)pointerInteraction:(UIPointerInteraction*)interaction
                    regionForRequest:(UIPointerRegionRequest*)request
                       defaultRegion:(UIPointerRegion*)region API_AVAILABLE(ios(13.4)) {
 if(_brushShape)return [UIPointerRegion regionWithRect:self.bounds identifier:@"pen"];
 const auto code=[self cursorAt:request.location];
 if(!code)return nil;
 return [UIPointerRegion regionWithRect:CGRectMake(request.location.x-1,request.location.y-1,2,2)
                            identifier:@(code)];
}
- (UIPointerStyle*)pointerInteraction:(UIPointerInteraction*)interaction
                      styleForRegion:(UIPointerRegion*)region API_AVAILABLE(ios(13.4)) {
 if([region.identifier isEqual:@"pen"])
  return _brushShape ? [UIPointerStyle styleWithShape:[UIPointerShape shapeWithPath:_brushShape]
                                    constrainedAxes:static_cast<UIAxis>(0)] : nil;
 const auto code=[(NSNumber*)region.identifier unsignedIntValue];
 if(!code||code>12)return nil;
 CGPathRef line=newSelectionArrow(code);
 CGPathRef filled=CGPathCreateCopyByStrokingPath(line,nullptr,2.5,kCGLineCapRound,kCGLineJoinRound,1);
 UIBezierPath* path=[UIBezierPath bezierPathWithCGPath:filled];
 CGPathRelease(filled);CGPathRelease(line);
 return [UIPointerStyle styleWithShape:[UIPointerShape shapeWithPath:path] constrainedAxes:static_cast<UIAxis>(0)];
}
#endif
#if TARGET_OS_OSX
- (void)sendMouse:(NSEvent*)event phase:(unsigned)phase{
 if(!_attachment)return;const auto p=[self convertPoint:event.locationInWindow fromView:nil];
 axiom_native_sample s{1,1,std::uint64_t(event.timestamp*1e9),float(p.x),float(p.y),0,0,0,phase,0,0,0};
 (void)axiom_native_input(_sessionToken.UTF8String,_attachment,&s,1);
}
- (void)mouseDown:(NSEvent*)event{
 [self.window makeFirstResponder:self];_mouse=YES;[self sendMouse:event phase:0];
 // AppKit can keep the event-tracking loop ahead of the display timer. Give
 // the Runtime one immediate display opportunity so the independent preview
 // layer is visible from the first drag sample.
 [self serviceFrame];
}
- (void)mouseDragged:(NSEvent*)event{
 if(_mouse){[self sendMouse:event phase:1];[self serviceFrame];}
}
- (void)mouseUp:(NSEvent*)event{if(_mouse){[self sendMouse:event phase:2];[self serviceFrame];}_mouse=NO;}
- (void)magnifyWithEvent:(NSEvent*)event{
 if(!_attachment||!_sessionToken.length||event.magnification==0)return;
 const auto anchor=[self convertPoint:event.locationInWindow fromView:nil];
 const axiom_native_navigation_sample sample{sizeof(sample),AXIOM_NATIVE_ABI_VERSION,
  AXIOM_NATIVE_ZOOM,0,0,float(anchor.x),float(anchor.y),float(1.0+event.magnification)};
 if(axiom_native_navigation(_sessionToken.UTF8String,_attachment,&sample)==AXIOM_NATIVE_OK)
  [self serviceFrame];
}
- (void)scrollWheel:(NSEvent*)event{
 if(!_attachment||!_sessionToken.length)return;
 const float units=event.hasPreciseScrollingDeltas?1.0F:10.0F;
 const float dx=-float(event.scrollingDeltaX)*units,dy=-float(event.scrollingDeltaY)*units;
 if(dx==0&&dy==0)return;
 const axiom_native_navigation_sample sample{sizeof(sample),AXIOM_NATIVE_ABI_VERSION,
  AXIOM_NATIVE_PAN,dx,dy,0,0,1};
 if(axiom_native_navigation(_sessionToken.UTF8String,_attachment,&sample)==AXIOM_NATIVE_OK)
  [self serviceFrame];
}
#else
- (void)sendTouches:(NSSet<UITouch*>*)touches event:(UIEvent*)event phase:(unsigned)phase{
 if(!_attachment)return;
 for(UITouch* touch in touches){
  if(phase==0)_touches[touch]=++_nextTouch;
  const auto it=_touches.find(touch);if(it==_touches.end())continue;
  NSArray<UITouch*>* samples=phase==1?[event coalescedTouchesForTouch:touch]:@[touch];
  std::vector<axiom_native_sample> batch;
  for(UITouch* t in samples){const auto p=[t locationInView:self];const bool pressure=t.type==UITouchTypePencil&&t.maximumPossibleForce>0;
   batch.push_back({2,it->second,std::uint64_t(t.timestamp*1e9),float(p.x),float(p.y),pressure?float(t.force/t.maximumPossibleForce):0,0,0,phase,t.type==UITouchTypePencil?2U:1U,pressure?1U:0U,0});}
  (void)axiom_native_input(_sessionToken.UTF8String,_attachment,batch.data(),batch.size());
  if(phase==2||phase==3)_touches.erase(it);
 }
}
- (void)touchesBegan:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e{[self sendTouches:t event:e phase:0];}
- (void)touchesMoved:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e{[self sendTouches:t event:e phase:1];}
- (void)touchesEnded:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e{[self sendTouches:t event:e phase:2];}
- (void)touchesCancelled:(NSSet<UITouch*>*)t withEvent:(UIEvent*)e{[self sendTouches:t event:e phase:3];}
#endif
@end
