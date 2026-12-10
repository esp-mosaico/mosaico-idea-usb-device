// SPDX-License-Identifier: Apache-2.0
// Exercise the real app lifecycle without posting input or touching preferences.
#import <Cocoa/Cocoa.h>
#import <ApplicationServices/ApplicationServices.h>
#import <libusb.h>
#include <time.h>

static BOOL trusted = YES;
static CGEventType events[64];
static CGPoint points[64];
static int64_t clicks[64];
static unsigned event_count, failures, checks;

static bool test_trusted(void) { return trusted; }
static CGRect test_bounds(CGDirectDisplayID display) { return CGRectMake(100, 200, 480, 480); }
static void test_post(CGEventTapLocation tap, CGEventRef event)
{
    if (event_count < 64) {
        events[event_count] = CGEventGetType(event);
        points[event_count] = CGEventGetLocation(event);
        clicks[event_count++] = CGEventGetIntegerValueField(event, kCGMouseEventClickState);
    }
}

@interface TestDefaults : NSObject
+ (instancetype)standardUserDefaults;
- (BOOL)boolForKey:(NSString *)key;
- (void)setBool:(BOOL)value forKey:(NSString *)key;
- (void)registerDefaults:(NSDictionary *)defaults;
@end
@implementation TestDefaults {
    NSMutableDictionary *_values;
}
+ (instancetype)standardUserDefaults
{
    static TestDefaults *defaults;
    if (!defaults) { defaults = [TestDefaults new]; defaults->_values = [NSMutableDictionary new]; }
    return defaults;
}
- (BOOL)boolForKey:(NSString *)key { return [_values[key] boolValue]; }
- (void)setBool:(BOOL)value forKey:(NSString *)key { _values[key] = @(value); }
- (void)registerDefaults:(NSDictionary *)defaults { [_values addEntriesFromDictionary:defaults]; }
@end

/* Deliver the terminal callback separately, as WindowServer does. */
static CGDisplayStreamFrameAvailableHandler stream_handlers[8];
static unsigned stream_created, stream_stopped, stream_released[8];
static CGError stream_start_result;
static CGDisplayStreamRef stream_token(unsigned i) { return (CGDisplayStreamRef)(uintptr_t)(0x10000 + i); }
static CGDisplayStreamRef test_stream_create(CGDirectDisplayID display, size_t width, size_t height,
        int32_t format, CFDictionaryRef properties, dispatch_queue_t queue,
        CGDisplayStreamFrameAvailableHandler handler)
{
    unsigned i = stream_created++;
    stream_handlers[i] = [handler copy];
    return stream_token(i);
}
static CGError test_stream_start(CGDisplayStreamRef stream) { return stream_start_result; }
static CGError test_stream_stop(CGDisplayStreamRef stream) { stream_stopped++; return kCGErrorSuccess; }
static bool test_capture_access(void) { return true; }
static void test_release(CFTypeRef object)
{
    for (unsigned i = 0; i < stream_created; ++i)
        if (object == stream_token(i)) { stream_released[i]++; return; }
    CFRelease(object);
}
#define CGDisplayStreamCreateWithDispatchQueue test_stream_create
#define CGDisplayStreamStart test_stream_start
#define CGDisplayStreamStop test_stream_stop
#define CGPreflightScreenCaptureAccess test_capture_access
#define CFRelease test_release

static double send_times[128];
static uint32_t send_markers[128];
static unsigned send_count;
static int test_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint,
        unsigned char *data, int length, int *transferred, unsigned int timeout)
{
    if (endpoint == 1) {
        if (length == 16 + 480 * 480 * 2 && send_count < 128) {
            struct timespec at; clock_gettime(CLOCK_MONOTONIC, &at);
            send_times[send_count] = at.tv_sec + at.tv_nsec * 1e-9;
            memcpy(&send_markers[send_count++], data + 16, sizeof(uint32_t));
        }
        *transferred = length;
        return 0;
    }
    *transferred = 0;
    return LIBUSB_ERROR_TIMEOUT;
}
#define libusb_bulk_transfer test_bulk_transfer

#define AXIsProcessTrusted test_trusted
#define CGDisplayBounds test_bounds
#define CGEventPost test_post
#define NSUserDefaults TestDefaults
#define main port_display_app_main
#ifndef PORT_DISPLAY_SOURCE
#define PORT_DISPLAY_SOURCE "../PortDisplay.m"
#endif
#include PORT_DISPLAY_SOURCE
#undef main

// Declarations also allow the baseline source to compile for negative controls.
@interface App (LifecycleChecks)
- (void)willSleep:(NSNotification *)notification;
- (void)didWake:(NSNotification *)notification;
- (void)displayEnded:(uint64_t)generation;
@end

@interface TestDisplay : NSObject
@property(readonly) unsigned int displayID;
@end
@implementation TestDisplay
- (unsigned int)displayID { return 7; }
@end

@interface TestApp : App
@property unsigned stopped, created, captured, tickCalls;
@property dispatch_queue_t testQueue;
@end
@implementation TestApp
- (instancetype)init
{
    if ((self = [super init])) {
        _testQueue = dispatch_queue_create("port.lifecycle.test", DISPATCH_QUEUE_SERIAL);
        [self setValue:_testQueue forKey:@"usbQ"];
        [self setValue:[TestDisplay new] forKey:@"vd"];
        [self setValue:@(ST_LIVE) forKey:@"state"];
#if !PORT_TEST_BASELINE
        [self setValue:@7 forKey:@"displayGeneration"];
#endif
    }
    return self;
}
- (void)refresh {}
- (void)askAccess {}
- (void)stopCapture { _stopped++; }
- (void)createDisplay
{
    _created++;
    [self setValue:[TestDisplay new] forKey:@"vd"];
#if !PORT_TEST_BASELINE
    [self setValue:@([[self valueForKey:@"displayGeneration"] unsignedLongLongValue] + 1) forKey:@"displayGeneration"];
#endif
}
- (void)startCapture { _captured++; }
- (void)tick { _tickCalls++; }
@end

static void check(NSString *name, BOOL ok)
{
    checks++;
    failures += !ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name.UTF8String);
}

static TestApp *new_app(void)
{
    event_count = 0;
    trusted = YES;
    [TestDefaults.standardUserDefaults setBool:YES forKey:@"touch"];
    return [TestApp new];
}

int main(void)
{
    @autoreleasepool {
        TestApp *a = new_app();
        [a touchX:20 y:20 down:YES];
        [a touchX:100 y:120 down:YES];
        CGPoint dragged = points[1];
        [a linkDown];
        dispatch_sync(a.testQueue, ^{});
        check(@"disconnect releases a drag at its last posted point", event_count == 3 &&
              events[2] == kCGEventLeftMouseUp && CGPointEqualToPoint(points[2], dragged));

        a = new_app();
        [a touchX:20 y:20 down:YES];
        [a rightButton:YES];
        [a toggleTouch];
        check(@"turning touch off releases both buttons", event_count == 4 &&
              events[2] == kCGEventLeftMouseUp && events[3] == kCGEventRightMouseUp);
        [a touchX:20 y:20 down:NO];
        [a rightButton:NO];
        check(@"late releases after disabling touch are harmless", event_count == 4);
        [a toggleTouch];
        [a touchX:20 y:20 down:YES];
        check(@"re-enabling touch starts a new click", event_count == 5 &&
              events[4] == kCGEventLeftMouseDown && clicks[4] == 1);
        [a touchX:20 y:20 down:NO];

        a = new_app();
        [a touchX:20 y:20 down:YES];
        [a touchX:22 y:21 down:YES];
        check(@"small sensor jitter retains the tap", event_count == 1);
        [a touchX:25 y:20 down:YES];
        check(@"a deliberate five-pixel move starts dragging immediately",
              event_count == 2 && events[1] == kCGEventLeftMouseDragged &&
              CGPointEqualToPoint(points[1], CGPointMake(125.5,220.5)));
        [a touchX:26 y:20 down:YES];
        check(@"dragging does not reapply the dead zone", event_count == 3 &&
              CGPointEqualToPoint(points[2], CGPointMake(126.5,220.5)));
        [a touchX:26 y:20 down:NO];
        check(@"the drag lift stays at its final position", event_count == 4 &&
              events[3] == kCGEventLeftMouseUp && CGPointEqualToPoint(points[3],points[2]));

        a = new_app();
        trusted = NO;
        [a touchX:20 y:20 down:YES];
        check(@"no mouse event without Accessibility", event_count == 0);
        trusted = YES;
        [a touchX:100 y:120 down:YES];
        check(@"granting permission starts with mouse-down", event_count == 1 && events[0] == kCGEventLeftMouseDown);
        [a touchX:100 y:120 down:NO];

        a = new_app();
        [a touchX:20 y:20 down:YES];
        [a rightButton:YES];
        [a applicationWillTerminate:[NSNotification notificationWithName:NSApplicationWillTerminateNotification object:nil]];
        check(@"quitting releases both buttons", event_count == 4 &&
              events[2] == kCGEventLeftMouseUp && events[3] == kCGEventRightMouseUp);

        a = new_app();
        if ([a respondsToSelector:@selector(displayEnded:)]) {
            [a displayEnded:6];
            check(@"old display termination leaves its replacement alone", a.stopped == 0 && a.created == 0);
            [a touchX:20 y:20 down:YES];
            [a displayEnded:7];
            check(@"current display termination releases before replacing", event_count == 2 &&
                  events[1] == kCGEventLeftMouseUp && a.created == 1 && a.captured == 1);
            [a displayEnded:7]; // TestDisplay always returns ID 7, including its replacement.
            check(@"old termination stays ignored when the display ID is reused", a.created == 1 && a.stopped == 1);
        } else {
            check(@"display termination is tied to the display identity", NO);
        }

        a = new_app();
        if ([a respondsToSelector:@selector(willSleep:)]) {
            [a touchX:20 y:20 down:YES];
            [a rightButton:YES];
            [a willSleep:nil];
            dispatch_sync(a.testQueue, ^{});
            check(@"sleep releases both buttons and closes the link", event_count == 4 &&
                  events[2] == kCGEventLeftMouseUp && events[3] == kCGEventRightMouseUp &&
                  [[a valueForKey:@"sleeping"] boolValue] && [[a valueForKey:@"state"] intValue] == ST_WAIT);
            [a linkUp:1]; // An open that was in flight when sleep began.
            dispatch_sync(a.testQueue, ^{});
            check(@"open completing during sleep cannot revive the display", a.created == 0 &&
                  [[a valueForKey:@"state"] intValue] == ST_WAIT);
            [a didWake:nil];
            check(@"wake retries a fresh connection", a.tickCalls == 1 && ![[a valueForKey:@"sleeping"] boolValue]);
        } else {
            check(@"sleep/wake explicitly restarts the USB session", NO);
        }
#if !PORT_TEST_BASELINE
        a = new_app();
        atomic_store(&L.failed, true); // A worker failed before the main queue handled linkUp.
        [a linkUp:1];
        dispatch_sync(a.testQueue, ^{});
        check(@"worker failure before linkUp is retained", a.created == 0 &&
              [[a valueForKey:@"state"] intValue] == ST_WAIT);
        atomic_store(&L.failed, false);
        a = new_app();
        [a setValue:nil forKey:@"usbQ"]; // Duplicate-instance exit happens before queue initialization.
        [a applicationWillTerminate:[NSNotification notificationWithName:NSApplicationWillTerminateNotification object:nil]];
        check(@"termination before USB queue initialization is safe", a.stopped == 1);
#endif
#if !PORT_TEST_BASELINE
        App *capture = [App new];
        [capture setValue:[TestDisplay new] forKey:@"vd"];
        [capture setValue:dispatch_queue_create("capture.mock", DISPATCH_QUEUE_SERIAL) forKey:@"capQ"];
        [capture startCapture];
        [capture stopCapture];
        check(@"stopping capture retains the stream until its terminal callback",
              stream_created == 1 && stream_stopped == 1 && stream_released[0] == 0);
        [capture startCapture];
        // A late frame from the retired stream must not even inspect its surface.
        stream_handlers[0](kCGDisplayStreamFrameStatusFrameComplete, 0, (IOSurfaceRef)(uintptr_t)1, NULL);
        stream_handlers[0](kCGDisplayStreamFrameStatusStopped, 0, NULL, NULL);
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
        [capture startCapture];
        check(@"old terminal callbacks cannot clear or restart a replacement stream",
              stream_created == 2 && stream_released[0] == 1 && stream_released[1] == 0);
        [capture stopCapture];
        [capture stopCapture];
        stream_handlers[1](kCGDisplayStreamFrameStatusStopped, 0, NULL, NULL);
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
        check(@"repeated stop releases each retired stream exactly once",
              stream_stopped == 2 && stream_released[0] == 1 && stream_released[1] == 1);
        stream_start_result = kCGErrorFailure;
        [capture startCapture];
        check(@"a stream that failed to start is released immediately", stream_released[2] == 1);
        for (unsigned i = 0; i < stream_created; ++i) stream_handlers[i] = nil;
#endif
        // An intentionally fast producer and instant fake USB expose both
        // missing pacing and swapping an old frame before the deadline.
        L.next = calloc(1, HDR_LEN + FRAME_BYTES);
        L.out = calloc(1, HDR_LEN + FRAME_BYTES);
        L.has_next = false; L.run = true;
        pthread_t sender; pthread_create(&sender, NULL, tx_main, NULL);
        uint32_t marker = 0;
        double begin = now_s();
        while (now_s() - begin < .35) {
            pthread_mutex_lock(&L.mu);
            ++marker; memcpy(L.next + HDR_LEN, &marker, sizeof(marker));
            L.has_next = true; pthread_cond_signal(&L.cv);
            pthread_mutex_unlock(&L.mu);
            struct timespec pause = {0,4000000}; nanosleep(&pause,NULL);
        }
        struct timespec settle = {0,70000000}; nanosleep(&settle,NULL);
        pthread_mutex_lock(&L.mu); L.run = false; pthread_cond_signal(&L.cv); pthread_mutex_unlock(&L.mu);
        pthread_join(sender,NULL);
        BOOL paced = send_count >= 5 && send_count <= 13;
        for (unsigned i = 1; i < send_count; ++i) if (send_times[i]-send_times[i-1] < .032) paced = NO;
        check(@"fast capture cannot overrun the USB30fps budget", paced);
        check(@"each send deadline takes the newest frame", send_count && send_markers[send_count-1] == marker &&
              send_markers[send_count-2] > send_count);
        free(L.next); free(L.out); L.next = L.out = NULL;
        printf("\n%u/%u checks pass (mouse events intercepted; no USB writes)\n", checks - failures, checks);
    }
    return failures ? 1 : 0;
}
