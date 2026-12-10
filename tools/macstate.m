// What the Mac sees, for display_live.py: held mouse buttons and the online displays.
//   macstate buttons    {"left": .., "right": .., "hid_left": .., "hid_right": ..}
//   macstate displays   [{"id", "vendor", "model", "serial", "active", "x", "y", "w", "h"}, ...]
#import <AppKit/AppKit.h>

static const char *yes(bool b)
{
    return b ? "true" : "false";
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc > 1 && !strcmp(argv[1], "buttons")) {
            NSUInteger pressed = NSEvent.pressedMouseButtons;
            printf("{\"left\": %s, \"right\": %s, \"hid_left\": %s, \"hid_right\": %s}\n", yes(pressed & 1),
                   yes(pressed & 2), yes(CGEventSourceButtonState(kCGEventSourceStateHIDSystemState, kCGMouseButtonLeft)),
                   yes(CGEventSourceButtonState(kCGEventSourceStateHIDSystemState, kCGMouseButtonRight)));
            return 0;
        }
        if (argc > 1 && strcmp(argv[1], "displays") != 0) {
            fprintf(stderr, "usage: %s [buttons|displays]\n", argv[0]);
            return 2;
        }
        CGDirectDisplayID ids[32];
        uint32_t n = 0;
        CGError err = CGGetOnlineDisplayList(32, ids, &n);
        if (err != kCGErrorSuccess) {
            fprintf(stderr, "CGGetOnlineDisplayList failed (%d)\n", (int)err);
            return 1;
        }
        printf("[");
        for (uint32_t i = 0; i < n; i++) {
            CGRect b = CGDisplayBounds(ids[i]);
            printf("%s{\"id\": %u, \"vendor\": %u, \"model\": %u, \"serial\": %u, \"active\": %s, \"x\": %.0f, \"y\": %.0f, "
                   "\"w\": %.0f, \"h\": %.0f}",
                   i ? ", " : "", ids[i], CGDisplayVendorNumber(ids[i]), CGDisplayModelNumber(ids[i]),
                   CGDisplaySerialNumber(ids[i]), yes(CGDisplayIsActive(ids[i])), b.origin.x, b.origin.y, b.size.width,
                   b.size.height);
        }
        printf("]\n");
    }
    return 0;
}
