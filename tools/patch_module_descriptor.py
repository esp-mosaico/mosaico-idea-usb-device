#!/usr/bin/env python3
"""Recheck transient descriptor validation failures in a pinned private BSP copy."""
import argparse
import hashlib
from pathlib import Path

PINNED_SHA256 = '3278642055523d1c191b2d0dcfca76ea60a745cd801f6ca3e9cbc59aeb5812bb'
ANCHOR = 'static void log_scan_change('
ORIGINAL = '''    const esp_err_t read_ret = read_eeprom(device, raw);
    const esp_err_t descriptor_ret = read_ret == ESP_OK ? parse_descriptor(raw, &descriptor) : read_ret;'''
REPLACEMENT = '''    esp_err_t read_ret = ESP_OK;
    const esp_err_t descriptor_ret = read_verified_descriptor(device, raw, &descriptor, &read_ret);'''
HELPER = '''static esp_err_t read_verified_descriptor(i2c_master_dev_handle_t device,
                                          uint8_t raw[MOSAICO_MODULE_MGR_EEPROM_IMAGE_SIZE],
                                          mosaico_module_mgr_eeprom_v1_t *out, esp_err_t *read_result)
{
    esp_err_t result = ESP_ERR_INVALID_CRC;
    for (unsigned attempt = 0; attempt < 3U; ++attempt) {
        /* Restart the read at address zero; never accept a partial or stale
         * descriptor after connector bounce. Persistent corruption still
         * fails all CRC checks and follows the original invalidation path. */
        *read_result = read_eeprom(device, raw);
        result = *read_result == ESP_OK ? parse_descriptor(raw, out) : *read_result;
        if (*read_result != ESP_OK || result == ESP_OK) {
            break;
        }
    }
    return result;
}

'''


def patch(source):
    if hashlib.sha256(source).hexdigest() != PINNED_SHA256:
        raise ValueError('Module manager changed; review the bounded descriptor recheck')
    text = source.decode()
    if text.count(ANCHOR) != 1 or text.count(ORIGINAL) != 1:
        raise ValueError('Descriptor validation anchors are no longer unique')
    return text.replace(ANCHOR, HELPER + ANCHOR).replace(ORIGINAL, REPLACEMENT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        result = patch(args.source.read_bytes())
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)


if __name__ == '__main__':
    main()
