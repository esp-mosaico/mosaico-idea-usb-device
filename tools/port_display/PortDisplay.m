// SPDX-License-Identifier: Apache-2.0
// PORT Display: PORT as a real second screen on macOS (DISPLAY mode).
//
// Windows drives PORT with Espressif's IDD driver; macOS has no driver for the
// udisp vendor protocol, so this menu-bar app stands in for one. While PORT is
// in DISPLAY mode on USB it adds a 480x480 virtual display ("PORT" in System
// Settings > Displays), captures it, sends it to the board as full-screen
// RGB565 frames on the vendor bulk endpoint, and turns panel touches (8-byte
// 'T' packets on the vendor IN endpoint) into clicks and drags on it, and the
// board's Boot key ('B' packets) into the right mouse button.
#import <ApplicationServices/ApplicationServices.h>
#import <Cocoa/Cocoa.h>
#import <IOSurface/IOSurface.h>
#import <libusb.h>
#import <pthread.h>
#import <stdatomic.h>
#include "PortPixels.h"

/* CoreGraphics exports these classes without public headers. */
@interface CGVirtualDisplayDescriptor : NSObject
@property(retain, nonatomic) dispatch_queue_t queue;
@property(retain, nonatomic) NSString *name;
@property(nonatomic) unsigned int maxPixelsWide, maxPixelsHigh, vendorID, productID, serialNum;
@property(nonatomic) CGSize sizeInMillimeters;
@property(copy, nonatomic) void (^terminationHandler)(id, id);
@end
@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(unsigned int)w height:(unsigned int)h refreshRate:(double)hz;
@end
@interface CGVirtualDisplaySettings : NSObject
@property(retain, nonatomic) NSArray *modes;
@property(nonatomic) unsigned int hiDPI;
@end
@interface CGVirtualDisplay : NSObject
@property(readonly, nonatomic) unsigned int displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)settings;
@end

#define VID 0x303A
#define PID 0x2986 /* DISPLAY mode */
#define EP_OUT 0x01
#define EP_IN 0x81
#define W 480
#define H 480
#define FRAME_BYTES (W * H * 2)
#define HDR_LEN 16
#define TYPE_RGB565 0
#define TYPE_END 0xFF
#define CMD_TOUCH 'P' /* END: send touches on vendor IN */
#define CMD_QUIT 'Q'  /* END: the host stopped sending */
static atomic_uint capture_epoch;

#define FPS 30        /* the udisp string advertises Fps30 */
#define CAPTURE_FPS 60 /* select a fresher source frame at each USB deadline */
#define IDLE_REPEAT_S 1
/* A small dead zone rejects sensor jitter without delaying a deliberate
 * drag. Double taps retain a wider landing tolerance. */
#define TOUCH_SLOP_PX 4
#define DOUBLE_TAP_PX 80
/* WindowServer keeps a virtual display offline when its declared density is
 * far above a desktop monitor's, so the 2.16" panel is declared at ~96 ppi. */
#define DECLARED_MM 127
#define AGENT_LABEL @"com.espressif.mosaico.port-display"

static BOOL zh(void)
{
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
}
#define TR(z, e) (zh() ? (z) : (e))

/* ---- USB link (libusb) ------------------------------------------------------ */
static struct {
    libusb_context *ctx;
    libusb_device_handle *h;
    pthread_t tx, rx;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    uint8_t *staging, *next, *out; /* HDR_LEN + FRAME_BYTES: capture scratch, newest frame, frame on the wire */
    bool has_next;
    atomic_bool run, failed;
    uint16_t frame_id;
    atomic_uint sent;
    void (^on_touch)(int x, int y, bool down);
    void (^on_right)(bool down);
} L;

typedef enum { OPEN_OK, OPEN_ABSENT, OPEN_BUSY } open_rc_t;

static void put_header(uint8_t *p, uint8_t type, uint8_t cmd, uint16_t w, uint16_t h, uint32_t total)
{
    memset(p, 0, HDR_LEN);
    p[2] = type;
    p[3] = cmd;
    p[8] = (uint8_t)w;
    p[9] = (uint8_t)(w >> 8);
    p[10] = (uint8_t)h;
    p[11] = (uint8_t)(h >> 8);
    uint32_t v = (L.frame_id++ & 0x3FFu) | total << 10;
    memcpy(p + 12, &v, 4);
}

/* A short write leaves the board's parser mid-frame, so after a timeout only
 * the rest is sent; any other error drops the link. */
static bool write_all_ex(const uint8_t *p, int len, bool abortable, int max_tries)
{
    for (int tries = 0; len > 0 && tries < max_tries; tries++) {
        if (abortable && !atomic_load(&L.run)) {
            return false;
        }
        int n = 0;
        int rc = libusb_bulk_transfer(L.h, EP_OUT, (unsigned char *)p, len, &n, 250);
        p += n;
        len -= n;
        if (rc && rc != LIBUSB_ERROR_TIMEOUT) {
            return false;
        }
    }
    return len == 0;
}

static bool write_all(const uint8_t *p, int len)
{
    return write_all_ex(p, len, true, 20);
}

static bool send_end_ex(uint8_t cmd, bool abortable, int max_tries)
{
    uint8_t hdr[HDR_LEN];
    put_header(hdr, TYPE_END, cmd, 0, 0, 0);
    return write_all_ex(hdr, HDR_LEN, abortable, max_tries);
}

static bool send_end(uint8_t cmd)
{
    return send_end_ex(cmd, true, 20);
}

/* The board's parser cannot find a header by itself: a host that stopped
 * mid-frame leaves it reading pixels as headers and skipping up to 4 MB at a
 * time, so no picture ever lands again. In these 16-byte blocks, wherever a
 * header read starts, the low four bits of payload_total make its skip end on
 * a block boundary. 4.25 MB of blocks (longer than any skip) puts the parser
 * on the boundaries, then 1 MB of zeros (longer than the blocks' own skips)
 * leaves it waiting for a header. */
#define RESYNC_CHUNK 65536
#define RESYNC_BLOCK_CHUNKS 68
#define RESYNC_ZERO_CHUNKS 16

static bool resync(void)
{
    static uint8_t blocks[RESYNC_CHUNK], zeros[RESYNC_CHUNK];
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        for (int i = 0; i < RESYNC_CHUNK; i++) {
            blocks[i] = (uint8_t)(((13 - i) & 15) << 2);
        }
    });
    for (int i = 0; i < RESYNC_BLOCK_CHUNKS + RESYNC_ZERO_CHUNKS; i++) {
        if (!atomic_load(&L.run)) {
            return false;
        }
        if (!write_all(i < RESYNC_BLOCK_CHUNKS ? blocks : zeros, RESYNC_CHUNK)) {
            return false;
        }
    }
    return true;
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* The board drops the touch request and the picture when its bus is suspended
 * or reset while this link stays open, so the request goes out every second
 * and an unchanged picture is sent again after a second. */
static void *tx_main(void *arg)
{
    (void)arg;
    if (!resync()) {
        atomic_store(&L.failed, true);
        return NULL;
    }
    bool have = false;
    double touch_at = 0, frame_at = 0, next_frame_at = 0;
    for (;;) {
        pthread_mutex_lock(&L.mu);
        if (L.run && !L.has_next) {
            pthread_cond_timedwait_relative_np(&L.cv, &L.mu, &(struct timespec){IDLE_REPEAT_S, 0});
        }
        if (!L.run) {
            pthread_mutex_unlock(&L.mu);
            return NULL;
        }
        /* Capture can update at 60 Hz, but USB keeps its 30 Hz budget. Wait
         * before swapping so the deadline always takes the newest frame. */
        double remaining = next_frame_at - now_s();
        if (have && L.has_next && remaining > 0) {
            pthread_cond_timedwait_relative_np(&L.cv, &L.mu,
                &(struct timespec){0, (long)(remaining * 1e9)});
            pthread_mutex_unlock(&L.mu);
            continue;
        }
        bool fresh = L.has_next;
        if (fresh) {
            uint8_t *t = L.out;
            L.out = L.next;
            L.next = t;
            L.has_next = false;
            have = true;
        }
        pthread_mutex_unlock(&L.mu);
        double now = now_s();
        if (now - touch_at >= IDLE_REPEAT_S) {
            touch_at = now;
            if (!send_end(CMD_TOUCH)) {
                atomic_store(&L.failed, true);
                return NULL;
            }
        }
        if (!have || (!fresh && now - frame_at < IDLE_REPEAT_S)) {
            continue;
        }
        frame_at = now;
        /* Keep deadlines on their original grid: lock/capture jitter must
         * not accumulate into a lower frame rate. Skip expired slots. */
        next_frame_at = next_frame_at ? next_frame_at + 1.0 / FPS : now + 1.0 / FPS;
        if (next_frame_at <= now) next_frame_at = now + 1.0 / FPS;
        put_header(L.out, TYPE_RGB565, 0, W, H, FRAME_BYTES);
        if (!write_all(L.out, HDR_LEN + FRAME_BYTES)) {
            atomic_store(&L.failed, true);
            return NULL;
        }
        atomic_fetch_add(&L.sent, 1);
    }
}

static void *rx_main(void *arg)
{
    (void)arg;
    uint8_t buf[512];
    while (L.run) {
        int n = 0;
        int rc = libusb_bulk_transfer(L.h, EP_IN, buf, sizeof(buf), &n, 200);
        if (rc == LIBUSB_ERROR_TIMEOUT) {
            continue;
        }
        if (rc) {
            if (L.run) {
                atomic_store(&L.failed, true);
            }
            return NULL;
        }
        for (int i = 0; i + 8 <= n; i += 8) {
            bool down = buf[i + 1];
            if (buf[i] == 'B') {
                dispatch_async(dispatch_get_main_queue(), ^{
                    L.on_right(down);
                });
                continue;
            }
            if (buf[i] != 'T') {
                continue;
            }
            int x = buf[i + 2] | buf[i + 3] << 8, y = buf[i + 4] | buf[i + 5] << 8;
            dispatch_async(dispatch_get_main_queue(), ^{
                L.on_touch(x, y, down);
            });
        }
    }
    return NULL;
}

static open_rc_t link_open(uint32_t *serial)
{
    libusb_device_handle *h = libusb_open_device_with_vid_pid(L.ctx, VID, PID);
    if (!h) {
        return OPEN_ABSENT;
    }
    if (libusb_claim_interface(h, 0)) {
        libusb_close(h);
        return OPEN_BUSY;
    }
    struct libusb_device_descriptor dd;
    unsigned char s[32] = {0};
    *serial = 1;
    if (!libusb_get_device_descriptor(libusb_get_device(h), &dd) && dd.iSerialNumber &&
        libusb_get_string_descriptor_ascii(h, dd.iSerialNumber, s, sizeof(s) - 1) > 0) {
        size_t n = strlen((char *)s);
        *serial = (uint32_t)strtoul((char *)s + (n > 8 ? n - 8 : 0), NULL, 16) ?: 1;
    }
    L.h = h;
    pthread_mutex_lock(&L.mu);
    L.has_next = false;
    atomic_store(&L.failed, false);
    L.run = true;
    pthread_mutex_unlock(&L.mu);
    if (!send_end(CMD_TOUCH)) {
        L.run = false;
        libusb_release_interface(h, 0);
        libusb_close(h);
        L.h = NULL;
        return OPEN_BUSY;
    }
    if (pthread_create(&L.tx, NULL, tx_main, NULL)) {
        goto fail;
    }
    if (pthread_create(&L.rx, NULL, rx_main, NULL)) {
        pthread_mutex_lock(&L.mu);
        L.run = false;
        pthread_cond_broadcast(&L.cv);
        pthread_mutex_unlock(&L.mu);
        pthread_join(L.tx, NULL);
        goto fail;
    }
    return OPEN_OK;
fail:
    L.run = false;
    libusb_release_interface(h, 0);
    libusb_close(h);
    L.h = NULL;
    return OPEN_BUSY;
}

static void link_close(bool tell_board)
{
    if (!L.h) {
        return;
    }
    pthread_mutex_lock(&L.mu);
    L.run = false;
    pthread_cond_broadcast(&L.cv);
    pthread_mutex_unlock(&L.mu);
    pthread_join(L.tx, NULL);
    pthread_join(L.rx, NULL);
    if (tell_board) {
        send_end_ex(CMD_QUIT, false, 2);
    }
    libusb_release_interface(L.h, 0);
    libusb_close(L.h);
    L.h = NULL;
}

/* Newest frame wins: the sender takes whatever is here when the last frame
 * has left, so a slow panel never builds a backlog. */
static unsigned menu_height_for_display(CGDirectDisplayID display)
{
    CGRect bounds = CGDisplayBounds(display);
    if (bounds.size.width <= 0 || bounds.size.height <= 0) return 0;
    CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
    unsigned height = 0;
    for (NSDictionary *info in (__bridge NSArray *)windows) {
        if ([info[(__bridge NSString *)kCGWindowLayer] intValue] != CGWindowLevelForKey(kCGMainMenuWindowLevelKey) ||
            [info[(__bridge NSString *)kCGWindowAlpha] doubleValue] <= 0) continue;
        NSDictionary *description = info[(__bridge NSString *)kCGWindowBounds];
        CGRect frame;
        if (!description || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)description, &frame)) continue;
        if (frame.size.width < bounds.size.width * .8 || fabs(frame.origin.y - bounds.origin.y) > 2) continue;
        CGRect overlap = CGRectIntersection(bounds, frame);
        if (!CGRectIsNull(overlap)) {
            unsigned pixels = (unsigned)ceil(overlap.size.height * H / bounds.size.height);
            if (pixels <= 64 && pixels > height) height = pixels;
        }
    }
    if (windows) CFRelease(windows);
    return height;
}

static void push_bgra_menu(const uint8_t *src, size_t stride, unsigned menu_height)
{
    static port_pixel_quantizer_t quantizer;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ port_pixels_init(&quantizer); });
    if (!L.staging || !L.next) {
        return;
    }
    uint16_t *d = (uint16_t *)(L.staging + HDR_LEN);
    port_pixels_convert(&quantizer, d, src, stride, W, H, menu_height);
    pthread_mutex_lock(&L.mu);
    uint8_t *t = L.next;
    L.next = L.staging;
    L.staging = t;
    L.has_next = true;
    pthread_cond_signal(&L.cv);
    pthread_mutex_unlock(&L.mu);
}

static void push_bgra(const uint8_t *src, size_t stride)
{
    push_bgra_menu(src, stride, 0);
}

/* Shown on the panel when the Mac cannot capture the PORT display yet. */
static void push_card(NSString *title, NSString *body)
{
    uint8_t *px = calloc((size_t)W * H, 4);
    CGColorSpaceRef cs = px ? CGColorSpaceCreateDeviceRGB() : NULL;
    CGContextRef cg = cs ? CGBitmapContextCreate(px, W, H, 8, W * 4, cs,
                                                 kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little)
                         : NULL;
    if (!cg) {
        if (cs) CGColorSpaceRelease(cs);
        free(px);
        return;
    }
    NSGraphicsContext *g = [NSGraphicsContext graphicsContextWithCGContext:cg flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext = g;
    [NSColor.blackColor setFill];
    NSRectFill(NSMakeRect(0, 0, W, H));
    [[NSColor colorWithRed:1 green:0.3 blue:0.004 alpha:1] setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(40, 360, 18, 18)] fill];
    NSMutableParagraphStyle *ps = [NSMutableParagraphStyle new];
    ps.lineSpacing = 6;
    [title drawInRect:NSMakeRect(40, 250, 400, 96)
        withAttributes:@{NSFontAttributeName: [NSFont boldSystemFontOfSize:34],
                         NSForegroundColorAttributeName: NSColor.whiteColor, NSParagraphStyleAttributeName: ps}];
    [body drawInRect:NSMakeRect(40, 40, 400, 200)
        withAttributes:@{NSFontAttributeName: [NSFont systemFontOfSize:22],
                         NSForegroundColorAttributeName: [NSColor colorWithWhite:0.7 alpha:1],
                         NSParagraphStyleAttributeName: ps}];
    [NSGraphicsContext restoreGraphicsState];
    push_bgra(px, W * 4);
    CGContextRelease(cg);
    CGColorSpaceRelease(cs);
    free(px);
}

/* ---- app -------------------------------------------------------------------- */
typedef enum { ST_WAIT, ST_BUSY, ST_LIVE } state_t;

@interface App : NSObject <NSApplicationDelegate, NSMenuDelegate>
@end

@implementation App {
    NSStatusItem *_item;
    NSMenuItem *_status, *_capture, *_access, *_touch, *_login;
    dispatch_queue_t _usbQ, _capQ;
    CGVirtualDisplay *_vd;
    CGDisplayStreamRef _stream;
    state_t _state;
    BOOL _opening, _sleeping, _askedAccess, _askedCapture;
    uint32_t _serial, _lastSent, _fps, _ticks, _tenSent;
    uint64_t _displayGeneration;
    /* touch -> mouse */
    BOOL _down, _dragging;
    CGPoint _downPt, _fingerPt, _mousePt;
    int64_t _clicks;
    NSTimeInterval _upTime;
    CGPoint _upPt;
    BOOL _rightDown;
    CGPoint _rightPt;
}

- (NSMenuItem *)add:(NSMenu *)m title:(NSString *)t action:(SEL)a
{
    NSMenuItem *i = [m addItemWithTitle:t action:a keyEquivalent:@""];
    i.target = self;
    return i;
}

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    if ([NSRunningApplication runningApplicationsWithBundleIdentifier:NSBundle.mainBundle.bundleIdentifier].count > 1) {
        [NSApp terminate:nil];
        return;
    }
    pthread_mutex_init(&L.mu, NULL);
    pthread_cond_init(&L.cv, NULL);
    L.staging = calloc(1, HDR_LEN + FRAME_BYTES);
    L.next = calloc(1, HDR_LEN + FRAME_BYTES);
    L.out = calloc(1, HDR_LEN + FRAME_BYTES);
    if (!L.staging || !L.next || !L.out) {
        NSLog(@"frame buffer allocation failed");
        [NSApp terminate:nil];
        return;
    }
    if (libusb_init(&L.ctx)) {
        NSLog(@"libusb_init failed");
    }
    __weak App *weak = self;
    L.on_touch = ^(int x, int y, bool down) {
        [weak touchX:x y:y down:down];
    };
    L.on_right = ^(bool down) {
        [weak rightButton:down];
    };
    _usbQ = dispatch_queue_create("port.usb", DISPATCH_QUEUE_SERIAL);
    _capQ = dispatch_queue_create("port.capture", DISPATCH_QUEUE_SERIAL);

    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [ud registerDefaults:@{@"touch": @YES}];
    NSString *apps = [NSHomeDirectory() stringByAppendingPathComponent:@"Applications"];
    NSString *path = NSBundle.mainBundle.bundlePath;
    if (![ud boolForKey:@"loginChosen"] && ([path hasPrefix:apps] || [path hasPrefix:@"/Applications"])) {
        [ud setBool:YES forKey:@"loginChosen"];
        [self setLogin:YES];
    }

    _item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    _item.button.image = [NSImage imageWithSystemSymbolName:@"rectangle.on.rectangle" accessibilityDescription:@"PORT"];
    _item.button.image.template = YES;
    NSMenu *m = [NSMenu new];
    m.delegate = self;
    m.autoenablesItems = NO;
    [m addItemWithTitle:@"PORT Display" action:nil keyEquivalent:@""].enabled = NO;
    _status = [m addItemWithTitle:@"" action:nil keyEquivalent:@""];
    _status.enabled = NO;
    _capture = [self add:m title:TR(@"允许录制屏幕…", @"Allow Screen Recording…") action:@selector(askCapture)];
    _access = [self add:m title:TR(@"允许触摸控制 Mac…", @"Allow Touch Control…") action:@selector(askAccess)];
    [m addItem:NSMenuItem.separatorItem];
    _touch = [self add:m title:TR(@"用 PORT 触摸控制 Mac", @"Touch on PORT Controls the Mac") action:@selector(toggleTouch)];
    _login = [self add:m title:TR(@"登录时自动打开", @"Open at Login") action:@selector(toggleLogin)];
    [self add:m title:TR(@"显示器设置…", @"Displays Settings…") action:@selector(openDisplays)];
    [m addItem:NSMenuItem.separatorItem];
    [self add:m title:TR(@"退出 PORT Display", @"Quit PORT Display") action:@selector(quit)];
    _item.menu = m;

    NSNotificationCenter *nc = NSWorkspace.sharedWorkspace.notificationCenter;
    [nc addObserver:self selector:@selector(willSleep:) name:NSWorkspaceWillSleepNotification object:nil];
    [nc addObserver:self selector:@selector(didWake:) name:NSWorkspaceDidWakeNotification object:nil];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [self tick];
}

- (void)menuNeedsUpdate:(NSMenu *)menu
{
    [self refresh];
}

- (void)refresh
{
    BOOL touch = [NSUserDefaults.standardUserDefaults boolForKey:@"touch"];
    switch (_state) {
    case ST_WAIT:
        _status.title = TR(@"等待 PORT：在 PORT 上打开 DISPLAY", @"Waiting for PORT: open DISPLAY on PORT");
        break;
    case ST_BUSY:
        _status.title = TR(@"PORT 正被其他程序占用", @"PORT is in use by another program");
        break;
    case ST_LIVE:
        _status.title = _stream ? [NSString stringWithFormat:TR(@"投屏中 · %u fps", @"Showing · %u fps"), _fps]
                                : TR(@"已连接，等待屏幕录制权限", @"Connected, needs Screen Recording");
        break;
    }
    _capture.hidden = !(_state == ST_LIVE && !_stream);
    _access.hidden = !(_state == ST_LIVE && touch && !AXIsProcessTrusted());
    _touch.state = touch ? NSControlStateValueOn : NSControlStateValueOff;
    _login.state = [self loginEnabled] ? NSControlStateValueOn : NSControlStateValueOff;
    _item.button.appearsDisabled = _state != ST_LIVE;
}

- (void)tick
{
    if (_sleeping) {
        return;
    }
    /* A worker may fail before linkUp reaches the main queue. Keep its failure
     * latched instead of dropping a notification while still in ST_WAIT. */
    if (_state == ST_LIVE && atomic_load(&L.failed)) {
        [self linkDown];
    }
    uint32_t sent = atomic_load(&L.sent);
    _fps = sent - _lastSent;
    _lastSent = sent;
    if (_state == ST_LIVE && ++_ticks % 10 == 0) {
        NSLog(@"sent %u frames in the last 10 s", sent - _tenSent);
        _tenSent = sent;
    }
    if (_state != ST_LIVE && !_opening) {
        _opening = YES;
        dispatch_async(_usbQ, ^{
            uint32_t serial = 1;
            open_rc_t rc = link_open(&serial);
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_opening = NO;
                if (rc == OPEN_OK) {
                    [self linkUp:serial];
                } else {
                    self->_state = rc == OPEN_BUSY ? ST_BUSY : ST_WAIT;
                }
                [self refresh];
            });
        });
    } else if (_state == ST_LIVE && !_stream && CGPreflightScreenCaptureAccess()) {
        [self startCapture];
    }
    [self refresh];
}

/* ---- virtual display and capture ---- */
- (void)linkUp:(uint32_t)serial
{
    _state = ST_LIVE;
    if (_sleeping || atomic_load(&L.failed)) {
        [self linkDown];
        return;
    }
    _serial = serial;
    [self createDisplay];
    [self startCapture];
    NSLog(@"PORT connected (serial %08X), display %u", serial, _vd.displayID);
}

- (void)linkDown
{
    if (_state != ST_LIVE) {
        return;
    }
    _state = ST_WAIT;
    [self stopCapture];
    [self releaseButtons];
    _vd = nil;
    dispatch_async(_usbQ, ^{
        link_close(false);
    });
    NSLog(@"PORT disconnected");
    [self refresh];
}

- (void)willSleep:(NSNotification *)n
{
    _sleeping = YES;
    [self linkDown];
}

- (void)didWake:(NSNotification *)n
{
    _sleeping = NO;
    /* Opening a new link resynchronizes the board even if sleep interrupted a
     * frame. Never resume a partial transfer against the board's reset parser. */
    [self tick];
}

- (void)createDisplay
{
    CGVirtualDisplayDescriptor *d = [CGVirtualDisplayDescriptor new];
    d.queue = dispatch_get_main_queue();
    d.name = @"ESP-Mosaico Display";
    d.maxPixelsWide = W;
    d.maxPixelsHigh = H;
    d.sizeInMillimeters = CGSizeMake(DECLARED_MM, DECLARED_MM);
    d.vendorID = VID;
    d.productID = PID;
    d.serialNum = _serial;
    __weak App *weak = self;
    uint64_t generation = ++_displayGeneration;
    d.terminationHandler = ^(id a, id b) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [weak displayEnded:generation];
        });
    };
    CGVirtualDisplaySettings *s = [CGVirtualDisplaySettings new];
    s.hiDPI = 0;
    s.modes = @[[[CGVirtualDisplayMode alloc] initWithWidth:W height:H refreshRate:60]];
    _vd = [[CGVirtualDisplay alloc] initWithDescriptor:d];
    if (![_vd applySettings:s]) {
        NSLog(@"virtual display settings rejected");
    }
}

- (void)displayEnded:(uint64_t)generation
{
    /* A released display can notify us after its ID was reused by a new one. */
    if (!_vd || _displayGeneration != generation) {
        return;
    }
    NSLog(@"WindowServer ended the PORT display");
    [self stopCapture];
    [self releaseButtons];
    _vd = nil;
    if (_state == ST_LIVE) {
        [self createDisplay];
        [self startCapture];
    }
}

- (void)startCapture
{
    if (_stream || !_vd) {
        return;
    }
    if (!CGPreflightScreenCaptureAccess()) {
        if (!_askedCapture) {
            _askedCapture = YES;
            CGRequestScreenCaptureAccess();
        }
        dispatch_async(_capQ, ^{
            push_card(TR(@"允许屏幕录制", @"Allow Screen Recording"),
                      TR(@"在 Mac 上打开「系统设置 › 隐私与安全性 › 屏幕与系统录音」，允许 PORT Display，然后重新打开它。",
                         @"On the Mac, open System Settings › Privacy & Security › Screen & System Audio Recording, "
                         @"allow PORT Display, then reopen it."));
        });
        return;
    }
    CGColorSpaceRef color_space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!color_space) {
        NSLog(@"capture failed: sRGB color space unavailable");
        return;
    }
    NSDictionary *props = @{(__bridge NSString *)kCGDisplayStreamMinimumFrameTime: @(1.0 / CAPTURE_FPS),
                            (__bridge NSString *)kCGDisplayStreamShowCursor: @YES,
                            (__bridge NSString *)kCGDisplayStreamColorSpace: (__bridge id)color_space,
                            (__bridge NSString *)kCGDisplayStreamQueueDepth: @1};
    CGDirectDisplayID display = _vd.displayID;
    __block BOOL first = YES;
    __block unsigned cached_menu = 0;
    __block double menu_checked_at = 0;
    __block CGDisplayStreamRef stream = NULL;
    const unsigned epoch = atomic_fetch_add(&capture_epoch, 1) + 1;
    __weak App *weak = self;
    stream = CGDisplayStreamCreateWithDispatchQueue(
        _vd.displayID, W, H, 'BGRA', (__bridge CFDictionaryRef)props, _capQ,
        ^(CGDisplayStreamFrameStatus st, uint64_t t, IOSurfaceRef sf, CGDisplayStreamUpdateRef u) {
            if (st == kCGDisplayStreamFrameStatusStopped) {
                /* Stop is asynchronous: retain Create ownership until the
                 * terminal callback has returned, including old streams. */
                CGDisplayStreamRef ended = stream;
                stream = NULL;
                if (ended) dispatch_async(dispatch_get_main_queue(), ^{
                    App *app = weak;
                    if (app && app->_stream == ended) app->_stream = NULL;
                    CFRelease(ended);
                });
                return;
            }
            if (epoch != atomic_load(&capture_epoch) ||
                st != kCGDisplayStreamFrameStatusFrameComplete || !sf || IOSurfaceGetWidth(sf) < W ||
                IOSurfaceGetHeight(sf) < H) {
                return;
            }
            /* A virtual display delivers every refresh; unchanged ones would
             * only take USB time from the audio sharing this link. The first
             * one is the picture the board starts from. */
            size_t dirty = 1;
            if (u) {
                CGDisplayStreamUpdateGetRects(u, kCGDisplayStreamUpdateDirtyRects, &dirty);
            }
            if (!dirty && !first) {
                return;
            }
            first = NO;
            double now = now_s();
            if (now - menu_checked_at >= 0.15) {
                cached_menu = menu_height_for_display(display);
                menu_checked_at = now;
            }
            if (IOSurfaceLock(sf, kIOSurfaceLockReadOnly, NULL) != kIOReturnSuccess) {
                return;
            }
            const uint8_t *base = IOSurfaceGetBaseAddress(sf);
            size_t stride = IOSurfaceGetBytesPerRow(sf);
            if (base && stride >= (size_t)W * 4) {
                push_bgra_menu(base, stride, cached_menu);
            }
            IOSurfaceUnlock(sf, kIOSurfaceLockReadOnly, NULL);
        });
    CGColorSpaceRelease(color_space);
    _stream = stream;
    if (_stream && CGDisplayStreamStart(_stream) != kCGErrorSuccess) {
        CFRelease(_stream);
        _stream = stream = NULL;
    }
    NSLog(@"capture %s", _stream ? "started" : "failed");
}

- (void)stopCapture
{
    atomic_fetch_add(&capture_epoch, 1);
    if (_stream) {
        CGDisplayStreamRef stream = _stream;
        _stream = NULL;
        CGDisplayStreamStop(stream);
    }
}

/* ---- touch -> mouse on the PORT display ---- */
- (void)releaseButtons
{
    if (_down) {
        CGEventRef e = CGEventCreateMouseEvent(NULL, kCGEventLeftMouseUp, _mousePt, kCGMouseButtonLeft);
        if (e) {
            CGEventSetIntegerValueField(e, kCGMouseEventClickState, _clicks);
            CGEventPost(kCGHIDEventTap, e);
            CFRelease(e);
        }
    }
    _down = _dragging = NO;
    _upTime = 0;
    _clicks = 0;
    [self rightButton:NO];
}

- (void)touchX:(int)x y:(int)y down:(BOOL)down
{
    if (!down && _down && (!_vd || ![NSUserDefaults.standardUserDefaults boolForKey:@"touch"] || !AXIsProcessTrusted())) {
        if (AXIsProcessTrusted()) {
            [self releaseButtons];
        } else {
            _down = _dragging = NO;
            _clicks = 0;
        }
        return;
    }
    if (!_vd || ![NSUserDefaults.standardUserDefaults boolForKey:@"touch"]) {
        return;
    }
    if (!AXIsProcessTrusted()) {
        if (down && !_down) {
            NSLog(@"touch ignored: Accessibility is not granted");
        }
        if (!_askedAccess) {
            _askedAccess = YES;
            [self askAccess];
        }
        return;
    }
    CGRect b = CGDisplayBounds(_vd.displayID);
    CGPoint p = CGPointMake(b.origin.x + (x + 0.5) * b.size.width / W, b.origin.y + (y + 0.5) * b.size.height / H);
    NSTimeInterval now = NSDate.timeIntervalSinceReferenceDate;
    CGEventType type;
    if (down && !_down) {
        BOOL again = now - _upTime < NSEvent.doubleClickInterval && hypot(p.x - _upPt.x, p.y - _upPt.y) < DOUBLE_TAP_PX;
        _clicks = again ? _clicks + 1 : 1;
        _fingerPt = p;
        if (again) {
            p = _upPt;
        }
        _downPt = p;
        _dragging = NO;
        type = kCGEventLeftMouseDown;
    } else if (down) {
        /* A double tap's second press is posted where the first one was, so
         * the slop is measured from where the finger actually landed. */
        if (!_dragging && hypot(p.x - _fingerPt.x, p.y - _fingerPt.y) < TOUCH_SLOP_PX) {
            return;
        }
        _dragging = YES;
        type = kCGEventLeftMouseDragged;
    } else if (_down) {
        if (!_dragging) {
            p = _downPt;
        }
        type = kCGEventLeftMouseUp;
        _upTime = now;
        _upPt = p;
    } else {
        return;
    }
    _down = down;
    _mousePt = p;
    CGEventRef e = CGEventCreateMouseEvent(NULL, type, p, kCGMouseButtonLeft);
    if (e) {
        CGEventSetIntegerValueField(e, kCGMouseEventClickState, _clicks);
        CGEventPost(kCGHIDEventTap, e);
        CFRelease(e);
    }
    if (type != kCGEventLeftMouseDragged) {
        NSLog(@"touch %s at (%d,%d) -> (%.0f,%.0f)", down ? "down" : "up", x, y, p.x, p.y);
    }
}

/* The press lands at the cursor while it is on the PORT display, else where
 * the last touch lifted (the middle before any touch); the release lands at
 * the press, and comes even if touch control was switched off meanwhile. */
- (void)rightButton:(BOOL)down
{
    if (down == _rightDown) {
        return;
    }
    if (down) {
        if (!_vd || ![NSUserDefaults.standardUserDefaults boolForKey:@"touch"] || !AXIsProcessTrusted()) {
            return;
        }
        CGRect b = CGDisplayBounds(_vd.displayID);
        CGPoint p = CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b));
        CGEventRef now = CGEventCreate(NULL);
        if (now) {
            p = CGEventGetLocation(now);
            CFRelease(now);
        }
        if (!CGRectContainsPoint(b, p)) {
            p = CGRectContainsPoint(b, _upPt) ? _upPt : CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b));
        }
        _rightPt = p;
    }
    _rightDown = down;
    CGEventRef e = CGEventCreateMouseEvent(NULL, down ? kCGEventRightMouseDown : kCGEventRightMouseUp, _rightPt,
                                           kCGMouseButtonRight);
    if (e) {
        CGEventSetIntegerValueField(e, kCGMouseEventClickState, 1);
        CGEventPost(kCGHIDEventTap, e);
        CFRelease(e);
    }
    NSLog(@"right button %s at (%.0f,%.0f)", down ? "down" : "up", _rightPt.x, _rightPt.y);
}

/* ---- menu actions ---- */
- (void)askCapture
{
    CGRequestScreenCaptureAccess();
    [NSWorkspace.sharedWorkspace
        openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"]];
}

- (void)askAccess
{
    AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) @{(__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES});
}

- (void)toggleTouch
{
    [self releaseButtons];
    NSUserDefaults *ud = NSUserDefaults.standardUserDefaults;
    [ud setBool:![ud boolForKey:@"touch"] forKey:@"touch"];
    [self refresh];
}

- (void)openDisplays
{
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.Displays-Settings.extension"]];
}

static NSString *agent_path(void)
{
    return [NSHomeDirectory() stringByAppendingFormat:@"/Library/LaunchAgents/%@.plist", AGENT_LABEL];
}

- (BOOL)loginEnabled
{
    return [NSFileManager.defaultManager fileExistsAtPath:agent_path()];
}

- (void)setLogin:(BOOL)on
{
    if (!on) {
        [NSFileManager.defaultManager removeItemAtPath:agent_path() error:nil];
        return;
    }
    [NSFileManager.defaultManager createDirectoryAtPath:agent_path().stringByDeletingLastPathComponent
                            withIntermediateDirectories:YES
                                             attributes:nil
                                                  error:nil];
    [@{@"Label": AGENT_LABEL, @"ProgramArguments": @[@"/usr/bin/open", @"-g", NSBundle.mainBundle.bundlePath],
       @"RunAtLoad": @YES, @"LimitLoadToSessionType": @"Aqua"} writeToFile:agent_path() atomically:YES];
}

- (void)toggleLogin
{
    [self setLogin:![self loginEnabled]];
    [self refresh];
}

- (void)quit
{
    [NSApp terminate:nil];
}

- (void)applicationWillTerminate:(NSNotification *)n
{
    [self stopCapture];
    [self releaseButtons];
    if (_usbQ) {
        dispatch_sync(_usbQ, ^{
            link_close(true);
        });
    }
    _vd = nil;
}
@end

int main(void)
{
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        App *delegate = [App new];
        app.delegate = delegate;
        app.activationPolicy = NSApplicationActivationPolicyAccessory;
        [app run];
    }
    return 0;
}
