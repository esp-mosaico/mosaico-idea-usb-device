#!/usr/bin/env python3
"""Generate the reviewed Dhara 1.1.0 GC progress correction, never edit input."""
import hashlib
import pathlib
import sys

EXPECTED_SHA256 = "38c321f0885e5925e5fc8daddfee5817774ba222d698a8389c5dcd93bd599355"
BEFORE = """    for (i = 0; i <= m->gc_ratio; i++)
        if (dhara_map_gc(m, err) < 0) {
            return -1;
        }

    return 0;
}

static int prepare_write"""
AFTER = """    for (i = 0; i <= m->gc_ratio; i++) {
        if (dhara_map_gc(m, err) < 0) {
            return -1;
        }
        /* Preserve the original capacity, trigger and worst-case GC budget.
         * Once below that trigger, stock auto_gc already admits a write. */
        if (dhara_journal_size(&m->journal) < dhara_map_capacity(m)) {
            break;
        }
    }

    return 0;
}

static int prepare_write"""


def main():
    source, output = map(pathlib.Path, sys.argv[1:])
    raw = source.read_bytes()
    if hashlib.sha256(raw).hexdigest() != EXPECTED_SHA256:
        raise SystemExit("Dhara map source changed; review the PORT GC progress correction")
    original = raw.decode()
    if original.count(BEFORE) != 1:
        raise SystemExit("Pinned Dhara GC correction context did not match exactly once")
    generated = original.replace(BEFORE, AFTER)
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text() != generated:
        output.write_text(generated)


if __name__ == "__main__":
    main()
