#!/usr/bin/env python3
"""Generate PORT's UAC1 High-Speed feedback correction without editing TinyUSB."""
import hashlib
import pathlib
import sys

EXPECTED_SHA256 = '347ac32ce077f8b34b6b21069afb1959f6eb89d8dc32d80c4a672a19ecabc8bc'

def patched(source):
    if hashlib.sha256(source).hexdigest() != EXPECTED_SHA256:
        raise ValueError('TinyUSB audio source changed: review the UAC1 HS feedback correction before building')
    text = source.decode()
    old = '''  uint8_t uac_version = tud_audio_n_version(func_id);
  // Format the feedback value
  if (uac_version == 1) {'''
    new = '''  uint8_t uac_version = tud_audio_n_version(func_id);
  // UAC1 uses 10.14 at Full Speed; High Speed uses 16.16, as does UAC2.
  bool const full_speed_uac1 = uac_version == 1 && tud_speed_get() == TUSB_SPEED_FULL;
  // Format the feedback value
  if (full_speed_uac1) {'''
    old_size = 'audio->fb_buf, uac_version == 1 ? 3 : 4, is_isr);'
    new_size = 'audio->fb_buf, full_speed_uac1 ? 3 : 4, is_isr);'
    if text.count(old) != 1 or text.count(old_size) != 1:
        raise ValueError('TinyUSB feedback patch context did not match exactly once')
    return text.replace(old, new).replace(old_size, new_size)

def main():
    source, output = map(pathlib.Path, sys.argv[1:])
    result = patched(source.read_bytes())
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text() != result:
        output.write_text(result)

if __name__ == '__main__':
    main()
