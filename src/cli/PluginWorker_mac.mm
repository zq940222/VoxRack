#import <AppKit/AppKit.h>

void initialisePluginWorkerApp();

// A console entry point does not go through JUCEApplicationBase::main.
// Create NSApp before the JUCE message manager installs its delegate.
void initialisePluginWorkerApp()
{
    @autoreleasepool
    {
        [[NSApplication sharedApplication] setActivationPolicy:NSApplicationActivationPolicyAccessory];
    }
}
