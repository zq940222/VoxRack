#include "ui/MacMenuBar.h"
#import <Cocoa/Cocoa.h>

@interface VoxRackMenuActions : NSObject
{
@public
    std::function<void()> showWindow;
}
@end

@implementation VoxRackMenuActions
- (void)didFinishLaunching:(NSNotification*)notification
{
    // AppKit installs its own reopen handler during launch, after JUCE creates the window.
    [NSAppleEventManager.sharedAppleEventManager setEventHandler:self
                                                    andSelector:@selector(reopen:withReplyEvent:)
                                                  forEventClass:kCoreEventClass
                                                     andEventID:kAEReopenApplication];
}

- (void)showMainWindow:(id)sender
{
    showWindow();
}

- (void)reopen:(NSAppleEventDescriptor*)event withReplyEvent:(NSAppleEventDescriptor*)reply
{
    showWindow();
}
@end

namespace voxrack {

static NSImage* makeMenuIcon()
{
    // Use the three bars of the app icon as a monochrome, resolution-independent template.
    NSImage* image = [NSImage imageWithSize:NSMakeSize (18, 18) flipped:NO drawingHandler:^BOOL (NSRect)
    {
        [NSColor.blackColor setFill];
        for (int i = 0; i < 3; ++i)
        {
            const CGFloat height = i == 1 ? 16 : 10;
            const auto bar = NSMakeRect (2 + 5 * i, (18 - height) / 2, 4, height);
            [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:2 yRadius:2] fill];
        }
        return YES;
    }];
    [image setTemplate:YES];
    return image;
}

struct MacMenuBar::Native
{
    VoxRackMenuActions* actions = [VoxRackMenuActions new];
    NSStatusItem* item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];

    explicit Native (std::function<void()> showWindow)
    {
        actions->showWindow = std::move (showWindow);
        item.button.image = makeMenuIcon();
        item.button.toolTip = @"VoxRack";
        item.button.accessibilityLabel = @"VoxRack";

        NSMenu* menu = [[NSMenu alloc] initWithTitle:@"VoxRack"];
        [menu addItemWithTitle:@"显示主窗口" action:@selector(showMainWindow:) keyEquivalent:@""].target = actions;
        [menu addItem:NSMenuItem.separatorItem];
        [menu addItemWithTitle:@"退出 VoxRack" action:@selector(terminate:) keyEquivalent:@""].target = NSApp;
        item.menu = menu;

        [NSNotificationCenter.defaultCenter addObserver:actions selector:@selector(didFinishLaunching:)
                                                  name:NSApplicationDidFinishLaunchingNotification object:NSApp];
    }

    ~Native()
    {
        [NSNotificationCenter.defaultCenter removeObserver:actions];
        [NSAppleEventManager.sharedAppleEventManager removeEventHandlerForEventClass:kCoreEventClass
                                                                         andEventID:kAEReopenApplication];
        [NSStatusBar.systemStatusBar removeStatusItem:item];
    }
};

MacMenuBar::MacMenuBar (std::function<void()> showWindow)
    : native_ (std::make_unique<Native> (std::move (showWindow))) {}

MacMenuBar::~MacMenuBar() = default;

} // namespace voxrack
