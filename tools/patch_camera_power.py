#!/usr/bin/env python3
"""Compile the pinned SC101IOT driver with the CameraBoard power sequence."""
import argparse
import hashlib
from pathlib import Path

PINNED_SHA256 = 'b8ef09bc9e7a862e67f2cfdee995bb46e08e90c7d3bdd480859f7f6c91862803'
REGISTRY_SHA256 = '56e752f09d7d4afa710338d33e954e8104b119527e32cd30e117793d616e3196'
OV3640_SHA256 = 'fb1c98233a8ff8b72a3c45851c8aed2faa45c00c1166574bcad288189361cf11'
FAST_TABLE_SHA256 = '606d858ebfe817cadabc9ba519dbc12d4dcba23ea2a0c5917dc038835caef6be'


def fast_vga_table(source):
    if hashlib.sha256(source).hexdigest() != FAST_TABLE_SHA256:
        raise ValueError('SC101IOT fast mode table changed; review the VGA crop')
    text = source.decode().replace(
        'sc101iot_dvp_8bit_20Minput_1280x720_yuv422_uyvy_25fps', 'usbd_sc101iot_vga_25fps')
    before = '''    {0x70, 0x02},
    {0x71, 0x02},
    {0x72, 0x50},
    {0x73, 0x02},
    {0x74, 0xd2},
    {0x75, 0x20},'''
    after = '''    /* The factory VGA window; retain the vendor's faster sensor timing. */
    {0x70, 0x40},
    {0x71, 0xc0},
    {0x72, 0x31},
    {0x73, 0x78},
    {0x74, 0x58},
    {0x75, 0x20},'''
    if text.count(before) != 1:
        raise ValueError('SC101IOT native window anchors changed')
    return text.replace(before, after)


def patch_sc101iot(source, extension, fast_table):
    definition = '#define SC101IOT_PCLK_DELAY_STEP 0U\n'
    clock_write = '''    ret = sc101iot_write_reg_bits_a16v8(dev->sccb_handle, 0x3640, 0, 2, SC101IOT_PCLK_DELAY_STEP);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set PCLK delay fail");
        return ESP_CAM_SENSOR_ERR_FAILED_SET_FORMAT;
    }
    ESP_LOGI(TAG, "PCLK delay set to %u ns", SC101IOT_PCLK_DELAY_STEP * 2U);

'''
    if hashlib.sha256(source).hexdigest() == REGISTRY_SHA256:
        # Accept either verified input through the same normalized SHA.
        text = source.decode()
        if text.count(definition) != 1 or text.count(clock_write) != 1:
            raise ValueError('SC101IOT PCLK normalization anchors changed')
        source = text.replace(definition, '').replace(clock_write, '').encode()
    if hashlib.sha256(source).hexdigest() != PINNED_SHA256:
        raise ValueError('SC101IOT source changed; review the CameraBoard power patch')
    text = source.decode()
    formats = 'static const esp_cam_sensor_format_t sc101iot_format_info[] = {'
    if text.count(formats) != 1:
        raise ValueError('SC101IOT format table anchor changed')
    text = text.replace(formats, fast_vga_table(fast_table) + '\n' + formats + '''
    {
        .name = "PORT_DVP_20Minput_UYVY_640x480_25fps",
        .format = ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,
        .port = ESP_CAM_SENSOR_DVP,
        .xclk = 20000000,
        .width = 640, .height = 480,
        .regs = usbd_sc101iot_vga_25fps,
        .regs_size = ARRAY_SIZE(usbd_sc101iot_vga_25fps),
        .fps = 25,
    },
''')
    # The new entry precedes the unchanged vendor entries/default-index map.
    index_table = 'static const uint8_t sc101iot_format_index[] = {'
    if text.count(index_table) != 1:
        raise ValueError('SC101IOT format index anchor changed')
    text = text.replace(index_table, index_table + '\n    6,')
    # Restore the registry driver's explicit phase after each mode table.
    tag = 'static const char *TAG = "sc101iot";'
    current_format = '    dev->cur_format = format;'
    if text.count(tag) != 1 or text.count(current_format) != 1:
        raise ValueError('SC101IOT format phase anchors changed')
    text = text.replace(tag, 'extern unsigned usbd_camera_capture_sensor_phase(void);\n'
        '#define SC101IOT_PCLK_DELAY_STEP usbd_camera_capture_sensor_phase()\n\n' + tag)
    timing_read = '''    uint8_t hts_hi, hts_lo, vts_hi, vts_lo;
    if (sc101iot_read_a16v8(dev->sccb_handle, 0x320c, &hts_hi) == ESP_OK &&
        sc101iot_read_a16v8(dev->sccb_handle, 0x320d, &hts_lo) == ESP_OK &&
        sc101iot_read_a16v8(dev->sccb_handle, 0x320e, &vts_hi) == ESP_OK &&
        sc101iot_read_a16v8(dev->sccb_handle, 0x320f, &vts_lo) == ESP_OK) {
        ESP_LOGI(TAG, "Timing %s: HTS %u VTS %u", format->name,
                 ((unsigned)hts_hi << 8) | hts_lo, ((unsigned)vts_hi << 8) | vts_lo);
    } else {
        ESP_LOGW(TAG, "Sensor timing readback unavailable");
    }

'''
    text = text.replace(current_format, clock_write + timing_read + current_format)
    reset = '    dev->reset_pin = -1; /* SC101IOT has no reset pin */'
    if text.count(reset) != 1:
        raise ValueError('SC101IOT detect reset assignment changed')
    text = text.replace(reset, '''    /* Preserve the board reset supplied by the caller, including -1. */
    dev->reset_pin = config->reset_pin;''')
    # Diagnostic register IO uses full paged addresses, like stream/pattern IO.
    for operation in ('read', 'write'):
        call = ('esp_sccb_transmit_receive_reg_a8v8(sccb_handle, reg_low, read_buf)' if operation == 'read'
                else 'esp_sccb_transmit_reg_a8v8(sccb_handle, reg_low, data)')
        before = '    ret = sc101iot_set_page(sccb_handle, reg_high);\n    ret |= ' + call + ';'
        after = ('    ret = sc101iot_set_page(sccb_handle, reg_high);\n'
                 '    if (ret != ESP_OK) { return ret; }\n    ret = ' + call + ';')
        if text.count(before) != 1:
            raise ValueError('SC101IOT paged register transfer changed')
        text = text.replace(before, after)
    text = text.replace('ret = esp_sccb_transmit_receive_reg_a8v8(sccb_handle, reg_low, read_buf);',
                        'ret = sc101iot_read(sccb_handle, reg_low, read_buf);')
    text = text.replace('ret = sc101iot_write(dev->sccb_handle, sensor_reg->regaddr, sensor_reg->value);',
                        'ret = sc101iot_write_a16v8(dev->sccb_handle, sensor_reg->regaddr, sensor_reg->value);')
    text = text.replace('ret = sc101iot_read(dev->sccb_handle, sensor_reg->regaddr, &regval);',
                        'ret = sc101iot_read_a16v8(dev->sccb_handle, sensor_reg->regaddr, &regval);')
    begin = text.index('static esp_err_t sc101iot_power_on(')
    end = text.index('static esp_err_t sc101iot_delete(', begin)
    return text[:begin] + extension + '\n' + text[end:]


def patch_ov3640(source):
    if hashlib.sha256(source).hexdigest() != OV3640_SHA256:
        raise ValueError('OV3640 source changed; review the stream-start ordering fix')
    anchor = '    ESP_RETURN_ON_FALSE(ret == ESP_OK, ret, TAG, "Set format regs failed");'
    assert source.decode().count(anchor) == 1
    return source.decode().replace(anchor, anchor+'''
    /* Format tables enable DVP output. Leave it stopped until the capture
     * controller and DMA are armed by VIDIOC_STREAMON. */
    ret = ov3640_set_stream(dev, 0);
    ESP_RETURN_ON_FALSE(ret == ESP_OK, ret, TAG, "Stop output after format failed");''')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--extension', type=Path)
    parser.add_argument('--fast-table', type=Path)
    parser.add_argument('--ov3640', action='store_true')
    args = parser.parse_args()
    original = args.source.read_bytes()
    if args.ov3640:
        try:
            result = patch_ov3640(original)
        except ValueError as error:
            parser.error(str(error))
    else:
        if not args.extension or not args.fast_table:
            parser.error('--extension and --fast-table are required for SC101IOT')
        try:
            result = patch_sc101iot(original, args.extension.read_text(), args.fast_table.read_bytes())
        except ValueError as error:
            parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
