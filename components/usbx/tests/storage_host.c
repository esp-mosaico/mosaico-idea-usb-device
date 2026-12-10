// SPDX-License-Identifier: Apache-2.0
// Production MSC callbacks/descriptors with a persistent fake block backend.
#include "usbx_priv.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t bytes[2048];
static unsigned opens, closes, syncs, reads, writes, checks;
static bool fail_open, fail_read, fail_write, fail_sync;
static uint8_t sense_key, asc, ascq;
static tusb_speed_t speed = TUSB_SPEED_HIGH;
int64_t esp_timer_get_time(void) { static int64_t now; return now += 1000; }
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "MSC failure at %d: %s\n", __LINE__, #x); assert(x); } } while (0)

tusb_speed_t tud_speed_get(void) { return speed; }
int esp_read_mac(uint8_t *p, int type) { (void)type; memset(p, 1, 6); return 0; }
const char *usbx_net_mac_string(void) { return "010101010101"; }
bool tud_msc_set_sense(uint8_t lun, uint8_t key, uint8_t code, uint8_t qualifier)
{ CHECK(lun == 0); sense_key = key; asc = code; ascq = qualifier; return true; }

static esp_err_t open_disk(void *ctx, uint32_t *blocks)
{ CHECK(ctx == bytes); ++opens; *blocks = sizeof(bytes) / 512; return fail_open ? ESP_FAIL : ESP_OK; }
static esp_err_t read_disk(void *ctx, uint64_t offset, void *out, size_t length)
{ CHECK(ctx == bytes && offset + length <= sizeof(bytes)); ++reads; if (fail_read) return ESP_FAIL; memcpy(out, bytes + offset, length); return ESP_OK; }
static esp_err_t write_disk(void *ctx, uint64_t offset, const void *in, size_t length)
{ CHECK(ctx == bytes && offset + length <= sizeof(bytes)); ++writes; if (fail_write) return ESP_FAIL; memcpy(bytes + offset, in, length); return ESP_OK; }
static esp_err_t sync_disk(void *ctx)
{ CHECK(ctx == bytes); ++syncs; return fail_sync ? ESP_FAIL : ESP_OK; }
static esp_err_t close_disk(void *ctx)
{ CHECK(ctx == bytes); ++closes; return ESP_OK; }
static usbx_state_t snapshot(void)
{ usbx_state_t state = {0}; usbx_storage_state(&state); return state; }
static void reconnect(void)
{ usbx_storage_stop(); usbx_storage_start(); CHECK(tud_msc_test_unit_ready_cb(0)); }

int main(void)
{
    usbx_storage_backend_t backend = {.ctx = bytes, .open = open_disk, .read = read_disk,
        .write = write_disk, .sync = sync_disk, .close = close_disk};
    CHECK(usbx_storage_configure(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(usbx_storage_configure(&backend) == ESP_OK);
    g_usbx_desc_mode = USBX_STORAGE;
    usbx_storage_start();
    CHECK(opens == 1 && snapshot().storage_ready);
    CHECK(usbx_storage_configure(&backend) == ESP_ERR_INVALID_STATE);
    uint32_t blocks; uint16_t block_size;
    tud_msc_capacity_cb(0, &blocks, &block_size);
    CHECK(blocks == 4 && block_size == 512 && tud_msc_is_writable_cb(0));

    uint8_t source[700], target[700];
    for (unsigned i = 0; i < sizeof(source); ++i) source[i] = (uint8_t)(i * 29);
    CHECK(tud_msc_write10_cb(0, 1, 17, source, sizeof(source)) == sizeof(source));
    CHECK(syncs == 1 && snapshot().storage_written_bytes == sizeof(source));
    CHECK(tud_msc_read10_cb(0, 1, 17, target, sizeof(target)) == sizeof(target));
    CHECK(!memcmp(source, target, sizeof(source)));
    CHECK(tud_msc_write10_cb(0, UINT32_MAX, 511, source, 512) == -1);
    CHECK(tud_msc_read10_cb(0, 3, 511, target, 2) == -1);
    CHECK(tud_msc_read10_cb(0, 0, 512, target, 1) == -1);
    CHECK(tud_msc_read10_cb(1, 0, 0, target, 1) == -1);
    CHECK(writes == 1 && reads == 1 && !snapshot().storage_error);

    uint8_t command[16] = {0x35};
    CHECK(tud_msc_scsi_cb(0, command, NULL, 0) == 0 && syncs == 2);
    CHECK(tud_msc_prevent_allow_medium_removal_cb(0, 1, 0));
    CHECK(!tud_msc_start_stop_cb(0, 0, false, true));
    CHECK(sense_key == SCSI_SENSE_ILLEGAL_REQUEST && asc == 0x53 && ascq == 2);
    usbx_storage_bus_reset();
    CHECK(!snapshot().storage_prevent_removal);
    CHECK(tud_msc_start_stop_cb(0, 0, false, true));
    CHECK(snapshot().storage_ejected && !tud_msc_test_unit_ready_cb(0));
    CHECK(tud_msc_write10_cb(0, 0, 0, source, 1) == -1 && writes == 1);
    CHECK(tud_msc_start_stop_cb(0, 0, true, true));
    CHECK(tud_msc_test_unit_ready_cb(0));
    reconnect();
    CHECK(!snapshot().storage_ejected && closes == 1);
    CHECK(tud_msc_read10_cb(0, 1, 17, target, sizeof(target)) == sizeof(target));
    CHECK(!memcmp(source, target, sizeof(source)));

    fail_sync = true;
    CHECK(tud_msc_write10_cb(0, 0, 0, source, 1) == -1);
    CHECK(snapshot().storage_error && snapshot().storage_written_bytes == 0);
    CHECK(sense_key == SCSI_SENSE_MEDIUM_ERROR && !tud_msc_test_unit_ready_cb(0));
    fail_sync = false; reconnect();
    fail_write = true;
    CHECK(tud_msc_write10_cb(0, 0, 0, source, 1) == -1 && snapshot().storage_error);
    fail_write = false; reconnect();
    fail_read = true;
    CHECK(tud_msc_read10_cb(0, 0, 0, target, 1) == -1 && snapshot().storage_error);
    fail_read = false; reconnect();
    command[0] = 0xff;
    CHECK(tud_msc_scsi_cb(0, command, NULL, 0) == -1 && asc == 0x20);

    const uint8_t *config = tud_descriptor_configuration_cb(0);
    CHECK(config[2] == 32); // configuration plus MSC descriptors
    CHECK(config[14] == TUSB_CLASS_MSC && config[15] == MSC_SUBCLASS_SCSI && config[16] == MSC_PROTOCOL_BOT);
    CHECK(config[22] == 0 && config[23] == 2); // 512-byte HS endpoint
    speed = TUSB_SPEED_FULL;
    config = tud_descriptor_configuration_cb(0);
    CHECK(config[22] == 64 && config[23] == 0);
    CHECK(tud_descriptor_other_speed_configuration_cb(0)[1] == TUSB_DESC_OTHER_SPEED_CONFIG);
    const tusb_desc_device_t *device = (const void *)tud_descriptor_device_cb();
    CHECK(device->idProduct == 0x82a6 && device->bDeviceClass == 0);
    CHECK(tud_descriptor_device_qualifier_cb() != NULL);

    usbx_storage_stop();
    CHECK(!snapshot().storage_ready && usbx_storage_configure(&backend) == ESP_OK);
    fail_open = true; usbx_storage_start();
    CHECK(snapshot().storage_error && !tud_msc_test_unit_ready_cb(0));
    usbx_storage_stop();
    g_usbx_desc_mode = USBX_CAMERA;
    CHECK(tud_msc_read10_cb(0, 0, 0, target, 1) == -1);
    printf("PASS production MSC data, persistence, bounds, errors, eject, reset and HS/FS descriptors (%u checks)\n", checks);
    return 0;
}
