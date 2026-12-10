#!/usr/bin/env python3
"""Backport upstream I2C RX ownership and stale-interrupt fixes privately."""
import argparse
import hashlib
import os
from pathlib import Path

PINNED_SHA256 = '3ebaeee176e2ff731d15c69a7629c32c0339817afcd31e93da167f4f6b9d9ca0'
# ESP-IDF 4118f4f72d7983063490cc1981aced0273df602d and
# 83b6b87669e4caf54dde9f641d64f9afebc563c2; no public ABI changes.


def patch(source):
    digest = hashlib.sha256(source).hexdigest()
    experimental = os.environ.get('FACTORY_EXPERIMENTAL_IDF') == '1'
    # 0dbf385b4a1c already moves RX notification and allocates atomics in
    # internal RAM. Keep those changes and still clear stale transfer state.
    if digest != PINNED_SHA256 and not (experimental and digest ==
            'a235f01f9bb2dd665624fb0fde57998a1c7446db1aaa32a75c487bba82723e49'):
        raise ValueError('I2C source changed; review the upstream lifecycle backports')
    text = source.decode()
    notify = '''    if (i2c_master->event != I2C_EVENT_ALIVE) {
        xQueueSendFromISR(i2c_master->event_queue, (void *)&i2c_master->event, &HPTaskAwoken);
    }
'''
    if text.count(notify) != 1:
        raise ValueError('I2C completion notification anchor is no longer unique')
    text = text.replace(notify, '')
    replacements = {
        '    if (i2c_master->async_trans) {':
            '    /* RX must finish before the other core can reuse its buffer or start a probe. */\n'
            + notify + '\n    if (i2c_master->async_trans) {',
        '    i2c_ll_rxfifo_rst(hal->dev);\n    i2c_ll_enable_intr_mask(hal->dev, I2C_LL_MASTER_EVENT_INTR);':
            '    i2c_ll_rxfifo_rst(hal->dev);\n'
            '    /* Discard read ownership and late STOP/NACK events from the previous transfer. */\n'
            '    i2c_master->contains_read = false;\n'
            '    i2c_ll_clear_intr_mask(hal->dev, I2C_LL_INTR_MASK);\n'
            '    i2c_ll_enable_intr_mask(hal->dev, I2C_LL_MASTER_EVENT_INTR);',
        '    i2c_ll_master_set_fractional_divider(hal->dev, 0, 0);\n'
        '    i2c_ll_enable_intr_mask(hal->dev, I2C_LL_MASTER_EVENT_INTR);':
            '    i2c_ll_master_set_fractional_divider(hal->dev, 0, 0);\n'
            '    /* A probe has no RX buffer, even if the preceding read failed. */\n'
            '    bus_handle->contains_read = false;\n'
            '    i2c_ll_clear_intr_mask(hal->dev, I2C_LL_INTR_MASK);\n'
            '    i2c_ll_enable_intr_mask(hal->dev, I2C_LL_MASTER_EVENT_INTR);',
    }
    for before, after in replacements.items():
        if text.count(before) != 1:
            raise ValueError('I2C lifecycle anchor is no longer unique')
        text = text.replace(before, after)
    return text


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
