// SPDX-License-Identifier: Apache-2.0
// Descriptor sets, one per mode. TinyUSB asks for them during enumeration;
// g_usbx_desc_mode selects the set and only changes while detached.
#include <stdio.h>
#include <string.h>

#include "esp_mac.h"
#include "usbx_priv.h"

#define USBX_VID 0x303A
/* One PID per function so Windows and macOS never reuse another mode's
 * cached driver binding. DISPLAY keeps 0x2986 for the Espressif IDD driver. */
static const uint16_t k_pid[USBX__COUNT] = {
    [USBX_DISPLAY] = 0x2986, [USBX_AUDIO] = 0x82A5,   [USBX_CAMERA] = 0x82A2,
    [USBX_INPUT] = 0x82A3,   [USBX_NETWORK] = 0x82A4, [USBX_STORAGE] = 0x82A6,
};
static const char *const k_product[USBX__COUNT] = {
    [USBX_DISPLAY] = "ESP-Mosaico Display", [USBX_AUDIO] = "ESP-Mosaico Audio",
    [USBX_CAMERA] = "ESP-Mosaico Camera",   [USBX_INPUT] = "ESP-Mosaico Input",
    [USBX_NETWORK] = "ESP-Mosaico Network",
    [USBX_STORAGE] = "ESP-Mosaico Storage",
};
static const char *s_manufacturer_override;
static const char *s_product_override[USBX__COUNT];

void usbx_set_identity(const char *manufacturer, const char *const product_names[USBX__COUNT])
{
    s_manufacturer_override = (manufacturer && manufacturer[0]) ? manufacturer : NULL;
    for (int i = 0; i < USBX__COUNT; i++) {
        const char *p = product_names ? product_names[i] : NULL;
        s_product_override[i] = (p && p[0]) ? p : NULL;
    }
}

volatile usbx_mode_t g_usbx_desc_mode = USBX_NONE;
static char s_serial[13];

/* The IDD driver reads the panel size, encoding, frame-rate cap and largest
 * payload from this string. 30 fps is what the QSPI panel can show. */
static const char k_udisp[] = "esp32s31udisp0_R480x480_Ergb16_Fps30_Bl500000";

/* ---- HID reports ------------------------------------------------------------
 */
/* INPUT: keyboard, mouse, consumer keys */
static const uint8_t k_hid_report[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(USBX_RID_KEYBOARD)),
    TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(USBX_RID_MOUSE)),
    TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(USBX_RID_CONSUMER)),
};

/* DISPLAY: 5-finger touchscreen, same layout as the extend-screen example.
 * Per finger: tip bit + 7 pad bits, contact id, x, y, width, height. */
#define TOUCH_FINGER                                                                                           \
    HID_USAGE(0x42), HID_COLLECTION(HID_COLLECTION_LOGICAL), HID_USAGE(0x42), HID_LOGICAL_MIN(0),              \
        HID_LOGICAL_MAX(1), HID_REPORT_SIZE(1), HID_REPORT_COUNT(1),                                           \
        HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE), HID_REPORT_COUNT(7),                                \
        HID_INPUT(HID_CONSTANT | HID_ARRAY | HID_ABSOLUTE), HID_REPORT_SIZE(8), HID_USAGE(0x51),               \
        HID_REPORT_COUNT(1), HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),                                \
        HID_USAGE_PAGE(HID_USAGE_PAGE_DESKTOP), HID_LOGICAL_MAX_N(USBX_DISPLAY_W - 1, 2), HID_REPORT_SIZE(16), \
        HID_UNIT_EXPONENT(0x0e), HID_UNIT(0x13), HID_USAGE(0x30), HID_PHYSICAL_MIN(0),                         \
        HID_PHYSICAL_MAX_N(USBX_DISPLAY_W - 1, 2), HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),          \
        HID_LOGICAL_MAX_N(USBX_DISPLAY_H - 1, 2), HID_PHYSICAL_MAX_N(USBX_DISPLAY_H - 1, 2), HID_USAGE(0x31),  \
        HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE), HID_USAGE_PAGE(HID_USAGE_PAGE_DIGITIZER),           \
        HID_USAGE(0x48), HID_USAGE(0x49), HID_REPORT_COUNT(2),                                                 \
        HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE), HID_COLLECTION_END

static const uint8_t k_touch_report[] = {
    HID_USAGE_PAGE(HID_USAGE_PAGE_DIGITIZER),
    HID_USAGE(0x04),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_REPORT_ID(USBX_RID_TOUCH) TOUCH_FINGER,
    TOUCH_FINGER,
    TOUCH_FINGER,
    TOUCH_FINGER,
    TOUCH_FINGER,
    /* contact count */
    HID_USAGE(0x54),
    HID_LOGICAL_MAX(127),
    HID_REPORT_COUNT(1),
    HID_REPORT_SIZE(8),
    HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
    /* contact count maximum (feature) */
    HID_REPORT_ID(USBX_RID_TOUCH_MAX) HID_USAGE(0x55),
    HID_REPORT_COUNT(1),
    HID_LOGICAL_MAX(0x10),
    HID_FEATURE(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
    HID_COLLECTION_END,
};

uint16_t usbx_desc_hid_report_len(void)
{
    return g_usbx_desc_mode == USBX_DISPLAY ? sizeof(k_touch_report) : sizeof(k_hid_report);
}

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return g_usbx_desc_mode == USBX_DISPLAY ? k_touch_report : k_hid_report;
}

/* ---- configuration descriptors ------------------------------------------- */
/* Function strings start at 4, as in the extend-screen example (the driver
 * looks for the udisp string there). */
enum { STR_LANG = 0, STR_MANUFACTURER, STR_PRODUCT, STR_SERIAL, STR_FUNC };

#define AUDIO_CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_AUDIO_DEVICE_DESC_LEN)
static const uint8_t k_audio_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USBX_AUDIO_ITF_TOTAL, 0, AUDIO_CONFIG_LEN, 0x00, 100),
    UAC_HEADSET_DESCRIPTOR(USBX_AUDIO_ITF_CTRL, STR_FUNC, USBX_AUDIO_EP_OUT, USBX_AUDIO_EP_IN,
                           USBX_AUDIO_EP_FB),
};

#define INPUT_CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)
static const uint8_t k_input_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USBX_INPUT_ITF_TOTAL, 0, INPUT_CONFIG_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP,
                          100),
    /* bInterval 4 at High Speed = 1 ms polling */
    TUD_HID_DESCRIPTOR(USBX_INPUT_ITF_HID, STR_FUNC, HID_ITF_PROTOCOL_NONE, sizeof(k_hid_report),
                       USBX_INPUT_EP_HID, CFG_TUD_HID_EP_BUFSIZE, 4),
};

#define STORAGE_CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)
#define STORAGE_CONFIG(type, packet_size) \
    9, type, U16_TO_U8S_LE(STORAGE_CONFIG_LEN), USBX_STORAGE_ITF_TOTAL, 1, 0, 0x80, 50, \
    TUD_MSC_DESCRIPTOR(USBX_STORAGE_ITF, STR_FUNC, USBX_STORAGE_EP_OUT, USBX_STORAGE_EP_IN, packet_size)
static const uint8_t k_storage_hs[] = {STORAGE_CONFIG(TUSB_DESC_CONFIGURATION, 512)};
static const uint8_t k_storage_fs[] = {STORAGE_CONFIG(TUSB_DESC_CONFIGURATION, 64)};
static const uint8_t k_storage_other_hs[] = {STORAGE_CONFIG(TUSB_DESC_OTHER_SPEED_CONFIG, 512)};
static const uint8_t k_storage_other_fs[] = {STORAGE_CONFIG(TUSB_DESC_OTHER_SPEED_CONFIG, 64)};

#define DISPLAY_CONFIG_LEN                                                                                     \
    (TUD_CONFIG_DESC_LEN + TUD_VENDOR_DESC_LEN + TUD_HID_DESC_LEN + UAC2_DEVICE_DESC_LEN)
static const uint8_t k_display_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USBX_DISP_ITF_TOTAL, 0, DISPLAY_CONFIG_LEN, 0x00, 100),
    TUD_VENDOR_DESCRIPTOR(USBX_DISP_ITF_VENDOR, STR_FUNC, USBX_DISP_EP_VENDOR, 0x80 | USBX_DISP_EP_VENDOR, 512),
    TUD_HID_DESCRIPTOR(USBX_DISP_ITF_HID, STR_FUNC + 1, HID_ITF_PROTOCOL_NONE, sizeof(k_touch_report),
                       USBX_DISP_EP_HID, CFG_TUD_HID_EP_BUFSIZE, 4),
    UAC2_HEADSET_DESCRIPTOR(USBX_DISP_ITF_AUDIO, STR_FUNC + 2, USBX_DISP_EP_AUDIO_OUT, USBX_DISP_EP_AUDIO_IN,
                           USBX_DISP_EP_AUDIO_FB),
};

#define CAMERA_CONFIG_LEN (TUD_CONFIG_DESC_LEN + 2 * UVC_CAMERA_DESC_LEN)
static const uint8_t k_camera_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USBX_CAM_ITF_TOTAL, 0, CAMERA_CONFIG_LEN, 0x00, 100),
    UVC_CAMERA_DESCRIPTOR(STR_FUNC, USBX_CAM_ITF_VC1, USBX_CAM_EP_1),
    UVC_CAMERA_DESCRIPTOR(STR_FUNC + 1, USBX_CAM_ITF_VC2, USBX_CAM_EP_2),
};
#define CAMERA_NATIVE_CONFIG_LEN (TUD_CONFIG_DESC_LEN + UVC_CAMERA_DESC_LEN + UVC_CAMERA_DESC_LEN_N(2))
static uint8_t s_camera_native_config[CAMERA_NATIVE_CONFIG_LEN];
static const uint8_t *s_camera_config = k_camera_config;

/* Called only by the USB worker while detached. TinyUSB keeps descriptor
 * pointers for its entire configuration, so storage is never stack-owned. */
void usbx_desc_camera_caps(const usbx_camera_caps_t *caps)
{
    if (!caps || caps->sensor == USBX_CAMERA_SENSOR_NONE) {
        s_camera_config = k_camera_config;
        return;
    }
    const uint8_t config[] = {
        TUD_CONFIG_DESCRIPTOR(1, USBX_CAM_ITF_TOTAL, 0, CAMERA_NATIVE_CONFIG_LEN, 0x00, 100),
        UVC_CAMERA_DESCRIPTOR(STR_FUNC, USBX_CAM_ITF_VC1, USBX_CAM_EP_1),
        UVC_CAMERA_NATIVE_DESCRIPTOR(STR_FUNC + 1, USBX_CAM_ITF_VC2, USBX_CAM_EP_2, caps->width, caps->height,
                                     caps->interval_100ns, caps->sensor == USBX_CAMERA_SENSOR_SC101IOT
                                                              ? UVC_SC_VGA_INTERVAL_100NS : UVC_INTERVAL_100NS),
    };
    _Static_assert(sizeof(config) == sizeof(s_camera_native_config), "native UVC descriptor length");
    memcpy(s_camera_native_config, config, sizeof(config));
    s_camera_config = s_camera_native_config;
}

/* High Speed interrupt intervals are 2^(n-1) microframes: 9 = 32 ms (the
 * macro's default of 50 is a Full Speed millisecond count). */
#define NETWORK_CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN)
static const uint8_t k_network_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USBX_NET_ITF_TOTAL, 0, NETWORK_CONFIG_LEN, 0x00, 100),
    TUD_CDC_NCM_DESCRIPTOR(USBX_NET_ITF_CTRL, STR_FUNC, STR_FUNC + 1, USBX_NET_EP_NOTIF, 64, USBX_NET_EP_OUT,
                           USBX_NET_EP_IN, 512, CFG_TUD_NET_MTU, 9,
                           NCM_NETWORK_CAPS_ETH_FILTER | NCM_NETWORK_CAPS_NTB_INPUT_SIZE),
};

uint8_t usbx_desc_audio_itf(void)
{
    return g_usbx_desc_mode == USBX_DISPLAY ? USBX_DISP_ITF_AUDIO : USBX_AUDIO_ITF_CTRL;
}

static tusb_desc_device_t s_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USBX_VID,
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MANUFACTURER,
    .iProduct = STR_PRODUCT,
    .iSerialNumber = STR_SERIAL,
    .bNumConfigurations = 1,
};

void usbx_desc_init(void)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BASE);
    snprintf(s_serial, sizeof(s_serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);
}

uint8_t const *tud_descriptor_device_cb(void)
{
    usbx_mode_t m = g_usbx_desc_mode;
    bool iad = m == USBX_AUDIO || m == USBX_DISPLAY || m == USBX_CAMERA || m == USBX_NETWORK;
    s_device.bDeviceClass = iad ? TUSB_CLASS_MISC : TUSB_CLASS_UNSPECIFIED;
    s_device.bDeviceSubClass = iad ? MISC_SUBCLASS_COMMON : 0;
    s_device.bDeviceProtocol = iad ? MISC_PROTOCOL_IAD : 0;
    s_device.idProduct = (m >= 0 && m < USBX__COUNT) ? k_pid[m] : 0x82A0;
    return (uint8_t const *)&s_device;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    switch (g_usbx_desc_mode) {
    case USBX_DISPLAY:
        return k_display_config;
    case USBX_AUDIO:
        return k_audio_config;
    case USBX_CAMERA:
        return s_camera_config;
    case USBX_INPUT:
        return k_input_config;
    case USBX_NETWORK:
        return k_network_config;
    case USBX_STORAGE:
        return tud_speed_get() == TUSB_SPEED_HIGH ? k_storage_hs : k_storage_fs;
    default:
        return k_input_config; /* never enumerated: detached */
    }
}

uint8_t const *tud_descriptor_other_speed_configuration_cb(uint8_t index)
{
    (void)index;
    if (g_usbx_desc_mode != USBX_STORAGE) return NULL;
    return tud_speed_get() == TUSB_SPEED_HIGH ? k_storage_other_fs : k_storage_other_hs;
}

uint8_t const *tud_descriptor_device_qualifier_cb(void)
{
    static const tusb_desc_device_qualifier_t qualifier = {
        .bLength = sizeof(tusb_desc_device_qualifier_t), .bDescriptorType = TUSB_DESC_DEVICE_QUALIFIER,
        .bcdUSB = 0x0200, .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .bNumConfigurations = 1,
    };
    return g_usbx_desc_mode == USBX_STORAGE ? (const uint8_t *)&qualifier : NULL;
}

static const char *string_for(uint8_t index)
{
    static const char *const display[] = {k_udisp, "ESP-Mosaico Touch", "ESP-Mosaico Audio",
                                          "ESP-Mosaico Speaker", "ESP-Mosaico Microphone"};
    static const char *const audio[] = {"ESP-Mosaico Audio", "ESP-Mosaico Speaker", "ESP-Mosaico Microphone"};
    static const char *const input[] = {"ESP-Mosaico Keys"};
    static const char *const camera[] = {"ESP-Mosaico Sign", "ESP-Mosaico Camera"}; /* in function order */
    usbx_mode_t m = g_usbx_desc_mode;
    switch (index) {
    case STR_MANUFACTURER:
        return s_manufacturer_override ? s_manufacturer_override : "ESP-Mosaico";
    case STR_PRODUCT:
        if (m >= 0 && m < USBX__COUNT) {
            return s_product_override[m] ? s_product_override[m] : k_product[m];
        }
        return s_manufacturer_override ? s_manufacturer_override : "ESP-Mosaico";
    case STR_SERIAL:
        return s_serial;
    default:
        break;
    }
    if (index < STR_FUNC) {
        return NULL;
    }
    unsigned k = index - STR_FUNC;
    switch (m) {
    case USBX_DISPLAY:
        return k < TU_ARRAY_SIZE(display) ? display[k] : NULL;
    case USBX_AUDIO:
        return k < TU_ARRAY_SIZE(audio) ? audio[k] : NULL;
    case USBX_CAMERA:
        return k < TU_ARRAY_SIZE(camera) ? camera[k] : NULL;
    case USBX_NETWORK:
        return k == 0 ? "ESP-Mosaico Network" : k == 1 ? usbx_net_mac_string() : NULL;
    case USBX_STORAGE:
        return k == 0 ? "ESP-Mosaico Storage" : NULL;
    default:
        return k < TU_ARRAY_SIZE(input) ? input[k] : NULL;
    }
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    static uint16_t desc[64];
    size_t n;
    if (index == STR_LANG) {
        desc[1] = 0x0409;
        n = 1;
    } else {
        const char *s = string_for(index);
        if (!s) {
            return NULL;
        }
        n = strlen(s);
        if (n > TU_ARRAY_SIZE(desc) - 1) {
            n = TU_ARRAY_SIZE(desc) - 1;
        }
        for (size_t i = 0; i < n; i++) {
            desc[1 + i] = (uint8_t)s[i];
        }
    }
    desc[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return desc;
}
