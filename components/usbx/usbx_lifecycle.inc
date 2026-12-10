// SPDX-License-Identifier: Apache-2.0
// Private task-owned mode transaction; no old USB events run while detached.
#if PORT_USB_FULL_REINIT
static void defer_gate(bool accepting)
{
    taskENTER_CRITICAL(&s.defer_mux);
    s.defer_accepting = accepting;
    if (!accepting) s.deferred_count = 0;
    taskEXIT_CRITICAL(&s.defer_mux);
}

// The entire admission/publication is one short critical section. External
// tasks never obtain a reference to TinyUSB's queue or wait for its capacity.
bool usbx_defer(void (*function)(void *), void *argument)
{
    if (function == NULL) return false;
    taskENTER_CRITICAL(&s.defer_mux);
    if (!s.defer_accepting) {
        taskEXIT_CRITICAL(&s.defer_mux);
        return false;
    }
    for (unsigned i = 0; i < s.deferred_count; ++i) {
        if (s.deferred[i].function == function && s.deferred[i].argument == argument) {
            taskEXIT_CRITICAL(&s.defer_mux);
            return true;
        }
    }
    if (s.deferred_count == sizeof(s.deferred) / sizeof(s.deferred[0])) {
        taskEXIT_CRITICAL(&s.defer_mux);
        return false;
    }
    s.deferred[s.deferred_count].function = function;
    s.deferred[s.deferred_count++].argument = argument;
    taskEXIT_CRITICAL(&s.defer_mux);
    return true;
}

static void poll_deferred(void)
{
    // Called only by the same owner that performs mode transitions. Pop before
    // invocation, and never hold the mailbox lock across an application call.
    for (unsigned i = 0; i < sizeof(s.deferred) / sizeof(s.deferred[0]); ++i) {
        taskENTER_CRITICAL(&s.defer_mux);
        if (!s.defer_accepting || s.deferred_count == 0) {
            taskEXIT_CRITICAL(&s.defer_mux);
            return;
        }
        void (*function)(void *) = s.deferred[0].function;
        void *argument = s.deferred[0].argument;
        --s.deferred_count;
        memmove(&s.deferred[0], &s.deferred[1], s.deferred_count * sizeof(s.deferred[0]));
        taskEXIT_CRITICAL(&s.defer_mux);
        function(argument);
    }
}

static void stop_functions(void)
{
    // The same audio lock excludes a worker completing a codec read from
    // obtaining any TinyUSB FIFO after this returns.
    usbx_audio_enable(false);
    usbx_hid_reset();
    usbx_display_reset();
    usbx_video_reset();
    usbx_net_reset();
    usbx_storage_stop();
}

static bool stack_stop(void)
{
    port_dwc2_lifecycle_begin();
    bool ok = tusb_deinit(BOARD_TUD_RHPORT);
    // The pinned public stack always completes software cleanup even when
    // the private hardware backend records a timeout. Never leave an event
    // queue live merely because the peripheral did not acknowledge reset.
    if (tud_inited()) {
        ok = false;
        (void)tud_deinit(BOARD_TUD_RHPORT);
    }
    int error = port_dwc2_lifecycle_error();
    bool attached = port_dwc2_irq_attached(BOARD_TUD_RHPORT);
    s.stack_ready = false;
    if (!ok || error || attached) {
        ESP_LOGE(TAG, "USB deinit failed: api=%d hw=%d irq=%d", ok, error, attached);
        return false;
    }
    return true;
}

static bool stack_start(void)
{
    const tusb_rhport_init_t rh_init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_HIGH};
    tud_configure_param_t cfg = {.dwc2 = CFG_TUD_CONFIGURE_DWC2_DEFAULT};
    cfg.dwc2.bm_double_buffered = 1u << tu_edpt_number(USBX_NET_EP_IN);
    port_dwc2_lifecycle_begin();
    bool configured = tud_configure(BOARD_TUD_RHPORT, TUD_CFGID_DWC2, &cfg);
    bool ok = configured && tusb_init(BOARD_TUD_RHPORT, &rh_init);
    int error = port_dwc2_lifecycle_error();
    bool attached = port_dwc2_irq_attached(BOARD_TUD_RHPORT);
    s.stack_ready = ok && !error && attached;
    if (!s.stack_ready) {
        ESP_LOGE(TAG, "USB init failed: api=%d hw=%d irq=%d", ok, error, attached);
        if (tud_inited()) (void)stack_stop();
        return false;
    }
    // The private DCD leaves pull-up disabled until the transaction explicitly
    // connects after its new descriptors and producers are ready.
    return true;
}

static void start_functions(usbx_mode_t mode)
{
    if (mode == USBX_CAMERA) usbx_video_prepare();
    if (has_audio(mode)) usbx_audio_enable(true);
    if (mode == USBX_STORAGE) usbx_storage_start();
}

static void connect_mode(usbx_mode_t mode)
{
    g_usbx_desc_mode = mode;
    start_functions(mode);
    defer_gate(true);
    taskENTER_CRITICAL(&s.request_mux);
    s.link = USBX_LINKING;
    s.link_t0 = esp_timer_get_time();
    taskEXIT_CRITICAL(&s.request_mux);
    tud_connect();
}

static void rollback_mode(usbx_mode_t from, usbx_mode_t requested)
{
    defer_gate(false);
    stop_functions();
    g_usbx_desc_mode = USBX_NONE;
    if (tud_inited()) (void)stack_stop();
    // One attempt only. A later explicit UI request can try again; the worker
    // never retries automatically or spins on a deleted TinyUSB queue.
    if (from != USBX_NONE && stack_start()) {
        taskENTER_CRITICAL(&s.request_mux);
        /* A newer request may ask for the same mode. Its queued retry must
         * retain the requested state when this older transaction rolls back. */
        if (s.mode == requested && (!s.req || uxQueueMessagesWaiting(s.req) == 0)) s.mode = from;
        taskEXIT_CRITICAL(&s.request_mux);
        connect_mode(from);
        ESP_LOGE(TAG, "USB mode %d failed; restored mode %d", requested, from);
        return;
    }
    if (tud_inited()) (void)stack_stop();
    g_usbx_desc_mode = USBX_NONE;
    taskENTER_CRITICAL(&s.request_mux);
    s.mounted = false;
    if (s.mode == requested && (!s.req || uxQueueMessagesWaiting(s.req) == 0)) s.mode = USBX_NONE;
    s.link = USBX_OFF;
    taskEXIT_CRITICAL(&s.request_mux);
    ESP_LOGE(TAG, "USB mode %d failed; offline after one rollback", requested);
}

static void do_switch_full(usbx_mode_t to, bool force)
{
    if (xTaskGetCurrentTaskHandle() != s.task || xPortGetCoreID() != TASK_CORE) {
        ESP_LOGE(TAG, "USB mode switch rejected outside owner task");
        return;
    }
    usbx_mode_t from = g_usbx_desc_mode;
    // Selecting STORAGE again presents an ejected medium through a fresh bus
    // configuration, so the host cannot reuse stale FAT caches.
    if (!force && to == from && to != USBX_STORAGE &&
        (to == USBX_NONE || (s.stack_ready && tud_connected()))) return;
    ESP_LOGI(TAG, "switch %d -> %d (full stack rebuild)", from, to);
    defer_gate(false);
    g_usbx_desc_mode = USBX_NONE;
    stop_functions();
    taskENTER_CRITICAL(&s.request_mux);
    s.link = to == USBX_NONE ? USBX_OFF : USBX_LINKING;
    s.mounted = false;
    taskEXIT_CRITICAL(&s.request_mux);
    if (s.stack_ready) {
        tud_disconnect();
        dcd_int_disable(BOARD_TUD_RHPORT);
        if (port_dwc2_irq_attached(BOARD_TUD_RHPORT)) {
            ESP_LOGE(TAG, "USB IRQ did not detach");
            (void)stack_stop();
            rollback_mode(from, to);
            return;
        }
        // No old SETUP/STALL/configuration event is dispatched here. Some
        // pinned handlers contain unbounded legacy hardware waits. Mailbox
        // producers are nonblocking and no longer reference this event queue.
        vTaskDelay(pdMS_TO_TICKS(DETACH_HOLD_MS));
        if (!stack_stop()) {
            rollback_mode(from, to);
            return;
        }
    }
    if (to == USBX_NONE) return;
    if (!s.stack_ready && !stack_start()) {
        rollback_mode(from, to);
        return;
    }
    connect_mode(to);
}
#endif
