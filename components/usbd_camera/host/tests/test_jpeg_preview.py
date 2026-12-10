#!/usr/bin/env python3
"""Exercise wrapper bounds with the pinned public codec header and a host stub.

This does not execute the RISC-V JPEG implementation or verify its crop pixels.
Actual compressed-image decoding, centered clipping and timing require S31 tests.
"""
from host_compiler import host_cc
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[4]
COMPONENT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "build-test/factory-camera/jpeg-preview-host"

ERROR_HEADER = """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_INVALID_RESPONSE 0x108
"""

HEAP_HEADER = """#pragma once
#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_SPIRAM (1U << 10)
#define MALLOC_CAP_8BIT (1U << 2)
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void *heap_caps_calloc(size_t count, size_t size, uint32_t caps);
void heap_caps_free(void *pointer);
"""

LOG_HEADER = """#pragma once
void fake_preview_log(char level, const char *format, ...);
#define ESP_LOGW(tag, ...) ((void)(tag), fake_preview_log('W', __VA_ARGS__))
#define ESP_LOGI(tag, ...) ((void)(tag), fake_preview_log('I', __VA_ARGS__))
"""

TEST = r'''
#include "usbd_camera_jpeg_preview.h"
#include "esp_jpeg_dec.h"
#include "esp_heap_caps.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int opens, closes, parses, processes, warnings, infos;
static jpeg_error_t open_error, parse_error, query_error, process_error;
static int required = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES;
static int written = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES;
static unsigned decoded_width = 640, decoded_height = 480;
static uint8_t *scratch_base;
static bool allocation_failure;
static void *context_base;
static bool context_allocation_failure;
static int context_allocations, context_frees;
static int allocations, frees;
static char last_warning[1024];
void fake_preview_log(char level, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    char message[1024];
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (level == 'W') { ++warnings; snprintf(last_warning, sizeof(last_warning), "%s", message); }
    else ++infos;
}
void *heap_caps_calloc(size_t count, size_t size, uint32_t caps)
{
    assert(count == 1 && size && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (context_allocation_failure) return NULL;
    assert(!context_base);
    context_base = calloc(count, size); assert(context_base); ++context_allocations;
    return context_base;
}
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    assert(alignment == USBD_CAMERA_JPEG_PREVIEW_VGA_ALIGNMENT && size == USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (allocation_failure) return NULL;
    assert(!scratch_base);
    scratch_base = aligned_alloc(USBD_CAMERA_JPEG_PREVIEW_VGA_ALIGNMENT, size + 256); assert(scratch_base);
    memset(scratch_base, 0x5a, size + 256); ++allocations;
    return scratch_base + 128;
}
void heap_caps_free(void *pointer)
{
    if (!pointer) return;
    if (pointer == context_base) {
        free(context_base); context_base = NULL; ++context_frees;
        return;
    }
    assert(pointer == scratch_base + 128);
    for (unsigned i = 0; i < 128; ++i) {
        assert(scratch_base[i] == 0x5a);
        assert(scratch_base[128 + USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES + i] == 0x5a);
    }
    free(scratch_base); scratch_base = NULL; ++frees;
}
jpeg_error_t jpeg_dec_open(jpeg_dec_config_t *config, jpeg_dec_handle_t *decoder)
{
    assert(config->output_type == JPEG_PIXEL_FORMAT_RGB565_LE);
    assert(config->scale.width == 640 && config->scale.height == 480);
    assert(config->clipper.width == 0 && config->clipper.height == 0);
    assert(config->rotate == JPEG_ROTATE_0D && !config->block_enable);
    ++opens;
    if (open_error) { *decoder = NULL; return open_error; }
    *decoder = malloc(16);
    assert(*decoder);
    return JPEG_ERR_OK;
}
jpeg_error_t jpeg_dec_parse_header(jpeg_dec_handle_t decoder, jpeg_dec_io_t *io,
                                  jpeg_dec_header_info_t *info)
{
    assert(decoder && io->inbuf && io->inbuf_len > 0 && !io->outbuf);
    ++parses;
    info->width = decoded_width; info->height = decoded_height;
    return parse_error;
}
jpeg_error_t jpeg_dec_get_outbuf_len(jpeg_dec_handle_t decoder, int *length)
{
    assert(decoder); *length = required; return query_error;
}
jpeg_error_t jpeg_dec_process(jpeg_dec_handle_t decoder, jpeg_dec_io_t *io)
{
    assert(decoder && io->outbuf && ((uintptr_t)io->outbuf & 15) == 0);
    ++processes;
    uint16_t *pixels = (uint16_t *)io->outbuf;
    for (unsigned y = 0; y < 480; ++y)
        for (unsigned x = 0; x < 640; ++x) pixels[y * 640 + x] = (uint16_t)(y * 31 + x);
    io->out_size = written;
    return process_error;
}
jpeg_error_t jpeg_dec_close(jpeg_dec_handle_t decoder)
{
    assert(decoder); ++closes; free(decoder); return JPEG_ERR_OK;
}

/* Minimal marker/entropy fixture for the wrapper, not a codec-valid image.
 * Missing quantization/Huffman tables are intentionally the stub's boundary. */
static const uint8_t jpeg[] = {
    0xff,0xd8, 0xff,0xe0,0x00,0x04,0x00,0x00,
    0xff,0xc0,0x00,0x11,0x08,0x06,0x00,0x08,0x00,0x03,
    0x01,0x22,0x00,0x02,0x11,0x01,0x03,0x11,0x01,
    0xff,0xda,0x00,0x0c,0x03,0x01,0x00,0x02,0x11,0x03,0x11,0x00,0x3f,0x00,
    0x32,0xff,0x00,0x41,0xff,0xd0,0x11,0xff,0xd9,
};
static esp_err_t decode(usbd_camera_jpeg_preview_t *p, const uint8_t *input, size_t bytes,
                         uint16_t *out, size_t pixels, bool flip)
{
    return usbd_camera_jpeg_preview_decode(p,input,bytes,2048,1536,out,pixels,flip);
}
static void canaries(const uint8_t *buffer)
{
    for (unsigned i = 0; i < 16; ++i) assert(buffer[i] == 0xa5);
    for (unsigned i = 0; i < 16; ++i) assert(buffer[16 + USBD_CAMERA_JPEG_PREVIEW_BYTES + i] == 0xa5);
}
int main(void)
{
    assert(usbd_camera_jpeg_preview_validate(jpeg,sizeof(jpeg),2048,1536) == ESP_OK);
    assert(usbd_camera_jpeg_preview_validate(NULL,sizeof(jpeg),2048,1536) == ESP_ERR_INVALID_ARG);
    assert(usbd_camera_jpeg_preview_validate(jpeg,USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES+1,2048,1536) == ESP_ERR_INVALID_SIZE);
    assert(usbd_camera_jpeg_preview_validate((const uint8_t *)(UINTPTR_MAX-1),sizeof(jpeg),2048,1536) == ESP_ERR_INVALID_ARG);
    assert(usbd_camera_jpeg_preview_validate(jpeg,sizeof(jpeg),1024,768) == ESP_ERR_INVALID_SIZE);
    assert(usbd_camera_jpeg_preview_validate(jpeg,sizeof(jpeg),1280,720) == ESP_ERR_NOT_SUPPORTED);
    for (size_t cut = 0; cut < sizeof(jpeg); ++cut)
        assert(usbd_camera_jpeg_preview_validate(jpeg,cut,2048,1536) != ESP_OK);
    assert(usbd_camera_jpeg_preview_open(NULL) == ESP_ERR_INVALID_ARG);
    usbd_camera_jpeg_preview_t *p = NULL;
    context_allocation_failure = true;
    assert(usbd_camera_jpeg_preview_open(&p) == ESP_ERR_NO_MEM && !p && !opens && !scratch_base);
    context_allocation_failure = false;
    open_error = JPEG_ERR_NO_MEM;
    assert(usbd_camera_jpeg_preview_open(&p) == ESP_ERR_NO_MEM && !p);
    open_error = 0;
    allocation_failure = true;
    assert(usbd_camera_jpeg_preview_open(&p) == ESP_ERR_NO_MEM && !p);
    allocation_failure = false;
    assert(usbd_camera_jpeg_preview_open(&p) == ESP_OK && p);
    assert(!usbd_camera_jpeg_preview_vga(p) && !usbd_camera_jpeg_preview_vga(NULL));
    const size_t bytes = USBD_CAMERA_JPEG_PREVIEW_BYTES + 32;
    uint8_t *buffer = aligned_alloc(16, bytes); assert(buffer);
    memset(buffer, 0xa5, bytes);
    uint16_t *output = (uint16_t *)(buffer + 16);
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_OK);
    for (unsigned y = 0; y < 360; ++y)
        for (unsigned x = 0; x < 480; ++x) assert(output[y*480+x] == (uint16_t)(x*31+499-y));
    canaries(buffer);
    const uint16_t *vga = usbd_camera_jpeg_preview_vga(p); assert(vga);
    assert(vga[0] == 0 && vga[479*640+639] == (uint16_t)(479*31+639));
    assert(decode(p,jpeg,sizeof(jpeg),(uint16_t *)vga,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_ARG);
    assert(!usbd_camera_jpeg_preview_vga(p));
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,true) == ESP_OK);
    for (unsigned y = 0; y < 360; ++y)
        for (unsigned x = 0; x < 480; ++x) assert(output[y*480+x] == (uint16_t)((479-x)*31+499-y));
    vga = usbd_camera_jpeg_preview_vga(p); assert(vga && vga[0] == 0);
    assert(infos == 1 && warnings == 1); /* Allocation failure has its own diagnostic. */
    int before = parses;
    for (size_t cut = 0; cut < sizeof(jpeg); ++cut)
        assert(decode(p,jpeg,cut,output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) != ESP_OK);
    assert(parses == before && warnings == 2);
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS-1,false) == ESP_ERR_INVALID_SIZE);
    assert(decode(p,jpeg,sizeof(jpeg),(uint16_t *)(buffer+18),USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_ARG);
    assert(decode(p,jpeg,USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES+1,output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    assert(decode(p,(uint8_t *)output,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_ARG);
    assert(usbd_camera_jpeg_preview_decode(p,jpeg,sizeof(jpeg),1280,720,output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_NOT_SUPPORTED);
    assert(usbd_camera_jpeg_preview_decode(p,jpeg,sizeof(jpeg),1024,768,output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    uint8_t modified[sizeof(jpeg)+1]; memcpy(modified,jpeg,sizeof(jpeg));
    modified[9] = 0xc2;
    assert(decode(p,modified,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_NOT_SUPPORTED);
    memcpy(modified,jpeg,sizeof(jpeg)); modified[sizeof(jpeg)] = 0;
    assert(decode(p,modified,sizeof(modified),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_RESPONSE);
    memcpy(modified,jpeg,sizeof(jpeg)); modified[10] = 0xff; modified[11] = 0xff;
    assert(decode(p,modified,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    /* Deterministic malformed input lengths/bytes exercise all bounded reads. */
    uint32_t seed = 0x1483;
    uint8_t random_data[128];
    for (unsigned trial = 0; trial < 4096; ++trial) {
        seed = seed * 1664525U + 1013904223U;
        size_t length = seed % sizeof(random_data);
        for (size_t i = 0; i < length; ++i) {
            seed = seed * 1664525U + 1013904223U; random_data[i] = seed >> 24;
        }
        assert(usbd_camera_jpeg_preview_validate(random_data,length,2048,1536) != ESP_OK);
        assert(decode(p,random_data,length,output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) != ESP_OK);
    }
    assert(parses == before && warnings == 2);
    before = processes;
    required = (int)USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES + 16;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    assert(processes == before);
    required = -1;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    required = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES;
    decoded_width = 2048; decoded_height = 1536;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    assert(processes == before);
    decoded_width = 640; decoded_height = 480;
    parse_error = JPEG_ERR_BAD_DATA;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_RESPONSE);
    parse_error = 0; query_error = JPEG_ERR_NO_MEM;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_NO_MEM);
    query_error = 0; process_error = JPEG_ERR_NO_MORE_DATA;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    process_error = 0; written = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES - 2;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    written = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES;
    assert(warnings == 2); canaries(buffer);
    assert(usbd_camera_jpeg_preview_reset(p) == ESP_OK);
    assert(!usbd_camera_jpeg_preview_vga(p));
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_OK);
    open_error = JPEG_ERR_NO_MEM;
    assert(usbd_camera_jpeg_preview_reset(p) == ESP_ERR_NO_MEM);
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_STATE);
    open_error = 0;
    assert(usbd_camera_jpeg_preview_reset(p) == ESP_OK);
    assert(!usbd_camera_jpeg_preview_vga(p));
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_OK);
    usbd_camera_jpeg_preview_close(p); usbd_camera_jpeg_preview_close(NULL);
    assert(opens == closes + 2); /* Two injected open failures allocate no handle. */
    free(buffer);
    /* A new context reports a real codec mismatch once, with actionable sizes. */
    assert(usbd_camera_jpeg_preview_open(&p) == ESP_OK);
    buffer = aligned_alloc(16,bytes); assert(buffer); output=(uint16_t *)(buffer+16);
    required = USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES + 16;
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    assert(warnings == 3 && strstr(last_warning,"output capacity") && strstr(last_warning,"required=614416"));
    assert(decode(p,jpeg,sizeof(jpeg),output,USBD_CAMERA_JPEG_PREVIEW_PIXELS,false) == ESP_ERR_INVALID_SIZE);
    assert(warnings == 3);
    usbd_camera_jpeg_preview_close(p); free(buffer);
    assert(allocations == frees);
    assert(context_allocations == context_frees && !context_base);
    puts("PASS: preview wrapper guards, 4096 malformed inputs, every truncation, exact capacity, PSRAM context/scratch, centered crop/rotation, 16-byte alignment, overlap, flip, canaries, lifecycle, bounded diagnostics (codec stub only)");
    return 0;
}
'''


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    (OUTPUT / "esp_err.h").write_text(ERROR_HEADER)
    (OUTPUT / "esp_log.h").write_text(LOG_HEADER)
    (OUTPUT / "esp_heap_caps.h").write_text(HEAP_HEADER)
    (OUTPUT / "test.c").write_text(TEST)
    compiler = host_cc()
    command = [*compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
               "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
               "-I" + str(OUTPUT), "-I" + str(COMPONENT),
               "-I" + str(ROOT / "managed_components/espressif__esp_new_jpeg/include"),
               str(COMPONENT / "usbd_camera_jpeg_preview.c"), str(OUTPUT / "test.c"),
               "-o", str(OUTPUT / "test")]
    subprocess.run(command, check=True)
    result = subprocess.run([str(OUTPUT / "test")], check=True, text=True, capture_output=True)
    (OUTPUT / "result.json").write_text(json.dumps({
        "codec": "host stub using pinned esp_new_jpeg public header",
        "actualCodecExecuted": False,
        "sanitizers": ["address", "undefined"],
        "command": command,
        "exitCode": result.returncode,
        "output": result.stdout.strip(),
    }, indent=2) + "\n")
    print(result.stdout.strip())


if __name__ == "__main__":
    main()
