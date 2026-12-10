#!/usr/bin/env python3
"""Generate pinned project-only DWC2 lifecycle sources; dependencies stay read-only."""
from pathlib import Path
import hashlib
import importlib.util
import sys

COMMON_C_SHA = '3971bcb1b0fd639dad056dab97a2671aa430a5892347938427a11d864679559b'


def once(text, before, after):
    if text.count(before) != 1:
        raise RuntimeError('pinned lifecycle anchor changed: ' + before[:80])
    return text.replace(before, after, 1)


def function(text, signature):
    start = text.index(signature)
    brace = text.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


def patch_common(data):
    if hashlib.sha256(data).hexdigest() != COMMON_C_SHA:
        raise RuntimeError('unreviewed DWC2 common C SHA')
    text = once(data.decode(), '#include "dwc2_common.h"',
                '#include "port_dwc2_common.h"\n#include "usbx_dwc2_lifecycle.inc"')
    old = function(text, 'static void reset_core(')
    legacy = old.replace('static void reset_core(', 'static void port_legacy_reset_core(', 1)
    text = once(text, old, '''#if !PORT_USB_FULL_REINIT
''' + legacy + '''
#endif

static bool reset_core(dwc2_regs_t* dwc2) {
#if PORT_USB_FULL_REINIT
  return port_lifecycle_reset(dwc2);
#else
  port_legacy_reset_core(dwc2);
  return true;
#endif
}''')
    text = once(text, 'static void phy_fs_init(', 'static bool phy_fs_init(')
    text = once(text, 'static void phy_hs_init(', 'static bool phy_hs_init(')
    if text.count('  reset_core(dwc2);') != 3:
        raise RuntimeError('pinned reset call count changed')
    text = text.replace('  reset_core(dwc2);', '  if (!reset_core(dwc2)) return false;', 2)
    # Deinit must let the public stack finish freeing its queue/mutex even on
    # a hardware timeout. The task reads the sticky error before any rollback.
    text = once(text, '  reset_core(dwc2);', '  if (!reset_core(dwc2)) return;')
    text = once(text, '  dwc2_phy_update(dwc2, GHWCFG2_HSPHY_NOT_SUPPORTED);\n}',
                '  dwc2_phy_update(dwc2, GHWCFG2_HSPHY_NOT_SUPPORTED);\n  return true;\n}')
    text = once(text, '  dwc2_phy_update(dwc2, ghwcfg2.hs_phy_type);\n}',
                '  dwc2_phy_update(dwc2, ghwcfg2.hs_phy_type);\n  return true;\n}')
    text = once(text, '''  // Check Synopsys ID register, failed if controller clock/power is not enabled''',
                '''#if PORT_USB_FULL_REINIT && TU_CHECK_MCU(OPT_MCU_ESP32S31)
  // S31 PCGCCTL is retained by CSRST. A new session must restore these
  // documented clocks BEFORE selecting the PHY and waiting for core reset.
  dwc2->pcgcctl &= ~(PCGCCTL_STOPPCLK | PCGCCTL_GATEHCLK);
#endif

  // Check Synopsys ID register, failed if controller clock/power is not enabled''')
    text = once(text, '    phy_hs_init(dwc2);', '    TU_VERIFY(phy_hs_init(dwc2));')
    text = once(text, '    phy_fs_init(dwc2);', '    TU_VERIFY(phy_fs_init(dwc2));')
    text = once(text, '''  dfifo_flush_tx(dwc2, 0x10); // all tx fifo
  dfifo_flush_rx(dwc2);''', '''#if PORT_USB_FULL_REINIT
  TU_VERIFY(port_lifecycle_flush(dwc2, GRSTCTL_TXFFLSH | (0x10u << GRSTCTL_TXFNUM_Pos),
                                 GRSTCTL_TXFFLSH, 5));
  TU_VERIFY(port_lifecycle_flush(dwc2, GRSTCTL_RXFFLSH, GRSTCTL_RXFFLSH, 6));
#else
  dfifo_flush_tx(dwc2, 0x10); // all tx fifo
  dfifo_flush_rx(dwc2);
#endif''')
    return text


def generate(dcd, common_h, port, common_c):
    spec = importlib.util.spec_from_file_location('port_irq', Path(__file__).with_name('patch_dwc2_irq.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    result = module.generate(dcd, common_h, port)
    result['port_dwc2_common.h'] = once(result['port_dwc2_common.h'],
        '#include "common/tusb_common.h"', '#include "common/tusb_common.h"\n#include "usbx_lifecycle.h"')
    result['dcd_dwc2.c'] = once(result['dcd_dwc2.c'], '#include "usbx_dwc2_iso.inc"', '''#include "usbx_dwc2_iso.inc"

#if PORT_USB_FULL_REINIT
bool port_dwc2_irq_attached(uint8_t rhport) {
#if TU_CHECK_MCU(OPT_MCU_ESP32S31)
  return rhport < TU_ARRAY_SIZE(usb_ih) && usb_ih[rhport] != NULL &&
         esp_intr_get_cpu(usb_ih[rhport]) == xPortGetCoreID();
#else
  (void)rhport;
  return false;
#endif
}
#endif''')
    result['dcd_dwc2.c'] = once(result['dcd_dwc2.c'],
        '  dcd_connect(rhport);\n  return true;\n}',
        '''#if !PORT_USB_FULL_REINIT
  dcd_connect(rhport);
#endif
  return true;
}''')
    result['port_dwc2_common.c'] = patch_common(common_c)
    return result


if __name__ == '__main__':
    try:
        dcd, common_h, port, common_c, output = map(Path, sys.argv[1:])
        output.mkdir(parents=True, exist_ok=True)
        for name, text in generate(dcd.read_bytes(), common_h.read_bytes(), port.read_bytes(), common_c.read_bytes()).items():
            target = output / name
            if not target.exists() or target.read_text() != text:
                target.write_text(text)
    except Exception as exc:
        sys.exit(f'PORT DWC2 lifecycle generation failed: {exc}')
