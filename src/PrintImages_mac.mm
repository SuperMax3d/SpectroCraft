/*
 * PrintImages_mac.mm - macOS printing for sc::print (issue #225): the Cocoa
 * print panel over a view that draws one picture per page, each fitted to the
 * paper. See include/PrintImages.h.
 */
#include "PrintRawPages.h"

#import <Cocoa/Cocoa.h>
#include <algorithm>

@interface SpectroCraftPrintPagesView : NSView
{
@public
    NSArray* pages;      // NSImage, one per page
    NSSize pageSize;
}
@end

@implementation SpectroCraftPrintPagesView
- (BOOL) isFlipped { return YES; }
- (BOOL) knowsPageRange: (NSRangePointer) range
{
    range->location = 1;
    range->length = (NSUInteger) [pages count];
    return YES;
}
- (NSRect) rectForPage: (NSInteger) page
{
    return NSMakeRect (0, (CGFloat) (page - 1) * pageSize.height, pageSize.width, pageSize.height);
}
- (void) drawRect: (NSRect) dirty
{
    (void) dirty;
    for (NSUInteger i = 0; i < [pages count]; ++i)
    {
        NSImage* img = [pages objectAtIndex: i];
        const NSSize s = [img size];
        const CGFloat k = std::min (pageSize.width / s.width, pageSize.height / s.height);
        const CGFloat w = s.width * k, h = s.height * k;
        const NSRect r = NSMakeRect ((pageSize.width - w) * 0.5, (CGFloat) i * pageSize.height + (pageSize.height - h) * 0.5, w, h);
        [img drawInRect: r fromRect: NSZeroRect operation: NSCompositingOperationSourceOver fraction: 1.0
         respectFlipped: YES hints: nil];
    }
}
@end

namespace sc::print
{
bool printRawPages (const std::vector<RawPage>& raw, const std::string& jobName, std::string* err)
{
    @autoreleasepool
    {
        NSMutableArray* images = [NSMutableArray array];
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        for (const auto& p : raw)
        {
            CGDataProviderRef dp = CGDataProviderCreateWithData (nullptr, p.bgra.data(), p.bgra.size(), nullptr);
            CGImageRef cg = CGImageCreate ((size_t) p.width, (size_t) p.height, 8, 32, (size_t) p.width * 4, cs,
                                           (CGBitmapInfo) kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little,
                                           dp, nullptr, false, kCGRenderingIntentDefault);
            CGDataProviderRelease (dp);
            if (cg == nullptr) continue;
            // Draw the pixels now: the provider points into `raw`, which the panel outlives.
            NSImage* img = [[[NSImage alloc] initWithSize: NSMakeSize (p.width, p.height)] autorelease];
            NSBitmapImageRep* rep = [[[NSBitmapImageRep alloc] initWithCGImage: cg] autorelease];
            [img addRepresentation: rep];
            CGImageRelease (cg);
            [images addObject: img];
        }
        CGColorSpaceRelease (cs);
        if ([images count] == 0)
        {
            if (err != nullptr) *err = "Nothing to print.";
            return false;
        }
        NSPrintInfo* info = [[[NSPrintInfo sharedPrintInfo] copy] autorelease];
        [info setHorizontalPagination: NSPrintingPaginationModeFit];
        [info setVerticalPagination: NSPrintingPaginationModeAutomatic];
        [info setVerticallyCentered: NO];
        const NSSize paper = [info paperSize];
        const NSSize page = NSMakeSize (paper.width - [info leftMargin] - [info rightMargin],
                                        paper.height - [info topMargin] - [info bottomMargin]);
        SpectroCraftPrintPagesView* view = [[[SpectroCraftPrintPagesView alloc]
            initWithFrame: NSMakeRect (0, 0, page.width, page.height * (CGFloat) [images count])] autorelease];
        view->pages = [images retain];
        view->pageSize = page;
        NSPrintOperation* op = [NSPrintOperation printOperationWithView: view printInfo: info];
        [op setJobTitle: [NSString stringWithUTF8String: jobName.c_str()]];
        [op setShowsPrintPanel: YES];
        [op setShowsProgressPanel: YES];
        [op runOperation];
        [view->pages release];
        view->pages = nil;
        return true;
    }
}
} // namespace sc::print
