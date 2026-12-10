#!/usr/bin/env python3
"""Execute the actual TinyUSB feedback sender for UAC1 HS/FS and UAC2."""
import importlib.util
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build-test/audio-uac1'
patcher_path = ROOT / 'components/usbx/tools/patch_audio_uac1.py'
spec = importlib.util.spec_from_file_location('audio_patch', patcher_path)
patcher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patcher)
source = (ROOT / 'managed_components/espressif__tinyusb/src/class/audio/audio_device.c').read_bytes()
patched = patcher.patched(source)
try:
    patcher.patched(source + b'\n')
except ValueError:
    pass
else:
    raise AssertionError('changed upstream source must fail closed')

prefix = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
enum { TUSB_SPEED_FULL=1, TUSB_SPEED_HIGH=2 };
typedef struct {
  uint8_t rhport, ep_fb;
  uint32_t *fb_buf;
  struct { uint32_t value; } feedback;
} audiod_function_t;
static audiod_function_t _audiod_fct[1];
static uint8_t version, speed;
static unsigned sent;
static uint8_t wire[4];
static uint8_t tud_audio_n_version(uint8_t id) { (void)id; return version; }
static uint8_t tud_speed_get(void) { return speed; }
static bool usbd_edpt_xfer(uint8_t rhport, uint8_t ep, uint8_t *buf, uint16_t len, bool isr) {
  (void)rhport; (void)ep; (void)isr;
  if (len>4) abort();
  sent=len; memcpy(wire,buf,len); return true;
}
'''
suffix = r'''
int main(void) {
  uint32_t storage;
  (void)tud_speed_get();
  _audiod_fct[0].fb_buf=&storage;
  for (version=1; version<=2; version++) {
    speed=TUSB_SPEED_HIGH;
    _audiod_fct[0].feedback.value=6U<<16;
    if (!audiod_fb_send(0,false) || sent!=4 || memcmp(wire,"\x00\x00\x06\x00",4)) return 1;
    speed=TUSB_SPEED_FULL;
    _audiod_fct[0].feedback.value=48U<<16;
    if (!audiod_fb_send(0,false)) return 2;
    if (version==1) {
      if (sent!=3 || memcmp(wire,"\x00\x00\x0c",3)) return 3;
    } else {
      if (sent!=4 || memcmp(wire,"\x00\x00\x30\x00",4)) return 4;
    }
  }
  return 0;
}
'''

def run(text, name):
    start = text.index('static inline bool audiod_fb_send(')
    end = text.index('\nuint32_t tud_audio_feedback_update(', start)
    c = OUT / (name + '.c')
    binary = OUT / name
    c.write_text(prefix + text[start:end] + suffix)
    command = [os.environ.get('CC') or 'cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
               '-fsanitize=address,undefined']
    if os.uname().sysname == 'Darwin':
        sdk = os.environ.get('SDKROOT') or subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
        command += ['-isysroot', sdk]
    subprocess.run(command + [str(c), '-o', str(binary)], check=True)
    return subprocess.run([str(binary)]).returncode

OUT.mkdir(parents=True, exist_ok=True)
assert run(patched, 'feedback-host') == 0
assert run(source.decode(), 'feedback-negative-control') == 1
print('PASS actual feedback sender: UAC1 HS/FS and UAC2, original-bug negative control, SHA guard')
