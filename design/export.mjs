// Stream the shared vocabulary to tools/gen_ui.py without intermediate files.
import { S } from './strings.mjs';
import { PICT } from './glyphs.mjs';

process.stdout.write(JSON.stringify({ strings: S, glyphs: PICT }));
