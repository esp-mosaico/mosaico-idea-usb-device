#!/usr/bin/env python3
"""Keep native control checks on the exact production TinyUSB callbacks."""
from pathlib import Path
import re
import sys
root=Path(__file__).resolve().parents[3]
source=(root/'components/usbx/usbx_audio.c').read_text()
functions=[]
for name in ['tud_audio_get_req_entity_cb','tud_audio_set_req_entity_cb',
             'tud_audio_get_req_ep_cb','tud_audio_set_req_ep_cb']:
    match=re.search(r'^bool '+name+r'\([^;]*?\)\s*\{',source,re.M)
    if not match:
        raise RuntimeError('missing production callback '+name)
    at=match.end(); depth=1
    while depth:
        depth+=(source[at]=='{')-(source[at]=='}')
        at+=1
    functions.append(source[match.start():at])
output=Path(sys.argv[1]); output.parent.mkdir(parents=True,exist_ok=True)
output.write_text('\n\n'.join(functions)+'\n')
