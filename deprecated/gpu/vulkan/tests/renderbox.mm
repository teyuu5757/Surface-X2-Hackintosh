// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.13. What SwiftUI draws with: this Mac's own RenderBox on the plug-in's device, against the stand-in kernel, so that
// its shaders go through the translation layer and the Adreno compiler. On the Surface 27.3-0.0.12 stopped at ControlCenter's
// first picture: the compiler had lost the upper half of an address in RenderBox's vertex shader, and none of our scenes had
// one like it. The driver in the bundle must be the one with Mesa's assertions (route.sh puts it there), which ends the
// process at a shader whose registers do not hold what they should. No picture is looked at here.
//     renderbox <bundle> <device class>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <dlfcn.h>

@protocol DeviceFactory
- (instancetype)initWithAcceleratorPort:(unsigned)port;
@end
struct Colour { float r, g, b, a; };
@protocol Shape
- (void)setRect:(CGRect)r;
- (void)setEllipseInRect:(CGRect)r;
- (void)setPath:(CGPathRef)p;
- (void)setRoundedRect:(CGRect)r cornerRadius:(double)radius cornerStyle:(int)style;
- (void)setStrokedRoundedRect:(CGRect)r cornerRadius:(double)radius cornerStyle:(int)style lineWidth:(double)w;
- (void)setStrokedPath:(CGPathRef)p transform:(CGAffineTransform)t lineWidth:(double)w lineCap:(int)c lineJoin:(int)j miterLimit:(double)m dashPhase:(double)d dashPattern:(const double *)pattern dashCount:(size_t)n;
- (void)setGlyphs:(const CGGlyph *)g positions:(const CGPoint *)p count:(size_t)n font:(CGFontRef)f renderingStyle:(unsigned)s;
@end
@protocol Fill
- (void)setColor:(Colour)c;
- (void)setAxialGradientStartPoint:(CGPoint)a endPoint:(CGPoint)b stopCount:(long)n colors:(const Colour *)c locations:(const double *)l flags:(unsigned)f;
- (void)setRadialGradientCenter:(CGPoint)c startRadius:(double)a endRadius:(double)b stopCount:(long)n colors:(const Colour *)k locations:(const double *)l flags:(unsigned)f;
- (void)setConicGradientCenter:(CGPoint)c angle:(double)a stopCount:(long)n colors:(const Colour *)k locations:(const double *)l flags:(unsigned)f;
- (void)setImage:(CGImageRef)i transform:(CGAffineTransform)t interpolation:(int)q tintColor:(Colour)c flags:(unsigned)f;
- (void)setTiledImage:(CGImageRef)i transform:(CGAffineTransform)t sourceRect:(CGRect)r interpolation:(int)q tintColor:(Colour)c flags:(unsigned)f;
@end
@protocol List
- (void)save;
- (void)restore;
- (void)rotateBy:(double)a;
- (void)translateByX:(double)x Y:(double)y;
- (void)setDeviceScale:(double)s;
- (void)setContentRect:(CGRect)r;
- (void)drawShape:(id)s fill:(id)f alpha:(float)a blendMode:(int)m;
- (void)clipShape:(id)s mode:(int)m;
- (void)beginLayer;
- (void)drawLayerWithAlpha:(float)a blendMode:(int)m;
- (void)addBlurFilterWithRadius:(double)r;
- (void)addBrightnessFilterWithAmount:(float)a;
- (void)addContrastFilterWithAmount:(float)a;
- (void)addSaturationFilterWithAmount:(float)a;
- (void)addGrayscaleFilterWithAmount:(float)a;
- (void)addHueRotationFilterWithAngle:(double)a;
- (void)addColorInvertFilter;
- (void)addLuminanceToAlphaFilter;
- (void)addColorMultiplyFilterWithColor:(Colour)c;
- (void)addAlphaMultiplyFilterWithColor:(Colour)c;
- (void)addShadowStyleWithRadius:(double)r offset:(CGSize)o color:(Colour)c mode:(unsigned)m;
- (void)addRotationStyleWithAngle:(double)a anchor:(CGPoint)p;
@end
@protocol Drawable
- (instancetype)initWithDevice:(id)d;
- (void)setPixelFormat:(MTLPixelFormat)f;
- (void)setSize:(CGSize)s;
- (void)setScale:(double)s;
- (void)setTexture:(id<MTLTexture>)t;
- (void)renderDisplayList:(id)l flags:(unsigned)f;
@end

static const Colour some[] = {{.9f, .3f, .2f, 1}, {.2f, .7f, .9f, .8f}, {.95f, .9f, .3f, .5f}, {.1f, .1f, .2f, 1}};
static const double stops[] = {0, .35, .7, 1};
static CGImageRef picture() {
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(nullptr, 96, 64, 8, 0, space, CGBitmapInfo(kCGImageAlphaPremultipliedFirst) | kCGBitmapByteOrder32Little);
    CGContextSetRGBFillColor(c, .2, .6, .4, 1); CGContextFillRect(c, CGRectMake(0, 0, 96, 64));
    CGContextSetRGBFillColor(c, 1, .8, .1, .6); CGContextFillEllipseInRect(c, CGRectMake(20, 8, 50, 50));
    return CGBitmapContextCreateImage(c);
}
int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 3) return 2;
        NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
        Class kind = [bundle load] ? [bundle classNamed:@(argv[2])] : Nil;
        id<MTLDevice> device = kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0] : nil;
        dlopen("/System/Library/PrivateFrameworks/RenderBox.framework/RenderBox", RTLD_NOW);
        id box = device ? [(id<Drawable>)[NSClassFromString(@"RBDevice") alloc] initWithDevice:(id)device] : nil;
        if (!box) { puts("no device"); return 1; }
        const auto make = [](NSString *name) { return [NSClassFromString(name) new]; };
        const auto fill = [&](unsigned k) {
            id<Fill> f = make(@"RBFill");
            static const CGImageRef image = picture();
            switch (k%7) {
            case 0: [f setColor:some[k/7%4]]; break;
            case 1: [f setAxialGradientStartPoint:{0, 0} endPoint:{120, 90} stopCount:4 colors:some locations:stops flags:0]; break;
            case 2: [f setRadialGradientCenter:{60, 45} startRadius:4 endRadius:70 stopCount:4 colors:some locations:stops flags:0]; break;
            case 3: [f setConicGradientCenter:{60, 45} angle:.4 stopCount:4 colors:some locations:stops flags:0]; break;
            case 4: [f setImage:image transform:CGAffineTransformMakeScale(120, 90) interpolation:int(k/7%4) tintColor:{1, 1, 1, 1} flags:0]; break;
            case 5: [f setTiledImage:image transform:CGAffineTransformMakeScale(.5, .5) sourceRect:CGRectMake(0, 0, 96, 64) interpolation:1 tintColor:some[1] flags:0]; break;
            default: [f setAxialGradientStartPoint:{0, 45} endPoint:{120, 45} stopCount:2 colors:some+1 locations:nullptr flags:0]; break;
            }
            return f;
        };
        const auto shape = [&](unsigned k) {
            id<Shape> s = make(@"RBShape");
            const CGRect r = CGRectMake(8, 6, 104, 78);
            CGMutablePathRef path = CGPathCreateMutable();
            CGPathMoveToPoint(path, nullptr, 10, 80); CGPathAddCurveToPoint(path, nullptr, 40, -40, 80, 140, 110, 10); CGPathAddLineToPoint(path, nullptr, 100, 80); CGPathCloseSubpath(path);
            switch (k%7) {
            case 0: [s setRect:r]; break;
            case 1: [s setRoundedRect:r cornerRadius:18 cornerStyle:int(k/7%2)]; break;
            case 2: [s setEllipseInRect:r]; break;
            case 3: [s setPath:path]; break;
            case 4: [s setStrokedRoundedRect:r cornerRadius:18 cornerStyle:1 lineWidth:3]; break;
            case 5: { const double dash[] = {9, 5}; [s setStrokedPath:path transform:CGAffineTransformIdentity lineWidth:4 lineCap:1 lineJoin:1 miterLimit:10 dashPhase:0 dashPattern:dash dashCount:k/7%2 ? 2 : 0]; break; }
            default: {
                CTFontRef font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 30, nullptr);
                UniChar text[] = {'R', 'a', 'g', '&'}; CGGlyph glyphs[4]; CTFontGetGlyphsForCharacters(font, text, glyphs, 4);
                const CGPoint at[] = {{4, 50}, {30, 50}, {54, 50}, {80, 50}};
                [s setGlyphs:glyphs positions:at count:4 font:CTFontCopyGraphicsFont(font, nullptr) renderingStyle:0];
            }
            }
            CGPathRelease(path);
            return s;
        };
        static void (^const styles[])(id<List>) = {
            ^(id<List>) {},
            ^(id<List> l) { [l addShadowStyleWithRadius:6 offset:CGSizeMake(2, 5) color:some[3] mode:0]; },
            ^(id<List> l) { [l addShadowStyleWithRadius:4 offset:CGSizeMake(0, 2) color:some[3] mode:1]; },
            ^(id<List> l) { [l addBlurFilterWithRadius:5]; },
            ^(id<List> l) { [l addBlurFilterWithRadius:22]; },
            ^(id<List> l) { [l addBrightnessFilterWithAmount:.2f]; [l addContrastFilterWithAmount:1.3f]; },
            ^(id<List> l) { [l addSaturationFilterWithAmount:1.8f]; [l addHueRotationFilterWithAngle:1]; },
            ^(id<List> l) { [l addGrayscaleFilterWithAmount:.7f]; [l addColorInvertFilter]; },
            ^(id<List> l) { [l addLuminanceToAlphaFilter]; },
            ^(id<List> l) { [l addColorMultiplyFilterWithColor:some[1]]; [l addAlphaMultiplyFilterWithColor:some[2]]; },
            ^(id<List> l) { [l addRotationStyleWithAngle:.3 anchor:CGPointMake(60, 45)]; }};
        const MTLPixelFormat formats[] = {MTLPixelFormatBGRA8Unorm, MTLPixelFormatBGRA8Unorm_sRGB, MTLPixelFormatRGBA16Float, MTLPixelFormatBGR10A2Unorm, MTLPixelFormatBGR10_XR_sRGB};
        id<MTLCommandQueue> queue = [device newCommandQueue];
        unsigned pictures = 0, drawn = 0;
        for (MTLPixelFormat format : formats) for (unsigned scene = 0; scene < 5; scene++) @autoreleasepool {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:1024 height:768 mipmapped:NO];
            d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModePrivate;
            id<List> list = make(@"RBDisplayList");
            [list setDeviceScale:2];
            [list setContentRect:CGRectMake(0, 0, 512, 384)];
            for (unsigned k = 0; k < 16; k++) {
                const unsigned n = scene*16+k;
                [list save];
                [list translateByX:4+k%4*127. Y:3+k/4*95.];
                if (scene == 3) { [list rotateBy:.05*k]; [list clipShape:shape(k+1) mode:0]; }
                const bool layer = scene == 2 || scene == 3;
                if (layer) [list beginLayer];
                if (scene) styles[(scene == 4 ? k : n)%(sizeof(styles)/sizeof(*styles))](list);
                [list drawShape:shape(scene == 1 ? k*3+1 : n) fill:fill(scene == 0 ? k : n*5+k/3) alpha:k%3 ? 1 : .6f blendMode:scene == 4 ? int(k) : 0];
                if (layer) { [list drawShape:shape(n+2) fill:fill(n+3) alpha:.8f blendMode:0]; [list drawLayerWithAlpha:.7f blendMode:scene == 3 ? int(1+k) : 0]; }
                [list restore];
                ++drawn;
            }
            id<Drawable> target = [(id<Drawable>)[NSClassFromString(@"RBDrawable") alloc] initWithDevice:box];
            [target setPixelFormat:format];
            [target setSize:CGSizeMake(1024, 768)];
            [target setScale:2];
            [target setTexture:[device newTextureWithDescriptor:d]];
            [target renderDisplayList:list flags:0];
            id<MTLCommandBuffer> end = [queue commandBuffer];
            [end commit]; [end waitUntilCompleted];
            ++pictures;
        }
        printf("done: %u pictures of %u shapes, %s\n", pictures, drawn, device.name.UTF8String);
    }
    return 0;
}
