// The Zigbee stack under the hub (zb_port.h): esp-zigbee-lib 2 on the ESP32-C6's own radio, as the coordinator. It runs in
// a task of its own. What the frame loop asks is posted there, and what it says is copied into a queue: neither ever waits
// for the other. The library sees to the network (joining, keys, routing, parents of sleeping devices) and hands frames for
// the hub over raw; only those of the Zigbee Device Object stay its own.
//
// Its data is in the partition "zb_storage" (NVS). It shares the antenna with Wi-Fi: Wi-Fi keeps to its modem sleep while
// this runs (core/pm.c), so the radio gets its turns.
#include "zb_port.h"

#include "sdkconfig.h"

#if CONFIG_ZB_ENABLED

#include <stddef.h>
#include <string.h>

#include "esp_coexist.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "pm.h"
#include "radio.h"

static const char *TAG = "zb";
#define PARTITION "zb_storage"
#define CHILDREN 32                      // devices that may have the hub itself as their parent; the rest join through others
#define NEWS 32

static QueueHandle_t news;
static volatile bool running;
static int channel;                      // to form on (0: only what's stored)
static uint64_t me;

bool zbp_supported(void) { return true; }
bool zbp_running(void) { return running; }
uint64_t zbp_ieee(void) { return me; }

// ----- the news -----

static void tell(const zb_event_t *e)
{
    const size_t n = offsetof(zb_event_t, data) + e->len;
    zb_event_t *c = malloc(n);
    if (!c) return;
    memcpy(c, e, n);
    if (xQueueSend(news, &c, 0) != pdTRUE) { free(c); ESP_LOGW(TAG, "news lost"); return; }
    pm_kick();
}
static void fail(fig_err_t e) { tell(&(zb_event_t){ .type = ZBE_FAILED, .status = (uint8_t)e }); }
bool zbp_next(zb_event_t *e)
{
    zb_event_t *c;
    if (!news || xQueueReceive(news, &c, 0) != pdTRUE) return false;
    memcpy(e, c, offsetof(zb_event_t, data) + c->len);
    free(c);
    return true;
}
static uint64_t ieee_of(uint16_t nwk)
{
    ezb_extaddr_t a;
    return ezb_address_extended_by_short(nwk, &a) == EZB_ERR_NONE ? a.u64 : 0;
}

// ----- from the stack (its task) -----

static void up(void)
{
    ezb_extaddr_t a;
    ezb_get_extended_address(&a);
    me = a.u64;
    tell(&(zb_event_t){ .type = ZBE_UP, .channel = ezb_nwk_get_current_channel(), .pan = ezb_nwk_get_panid() });
}
static void again(void *arg)
{
    (void)arg;
    if (channel) { ezb_bdb_set_primary_channel_set(1u << channel); ezb_bdb_set_secondary_channel_set(1u << channel); }
    ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_INITIALIZATION);
}
static void again_timer(void *arg) { esp_zigbee_task_queue_post(again, arg); }
static void later(void (*cb)(void *), int ms)
{
    static esp_timer_handle_t t;
    if (t) { esp_timer_stop(t); esp_timer_delete(t); t = NULL; }
    if (esp_timer_create(&(esp_timer_create_args_t){ .callback = cb, .name = "zb" }, &t) == ESP_OK) esp_timer_start_once(t, (uint64_t)ms * 1000);
}
static bool on_signal(const ezb_app_signal_t *s)
{
    const ezb_app_signal_type_t type = ezb_app_signal_get_type(s);
    const void *p = ezb_app_signal_get_params(s);
    switch (type) {
    case EZB_ZDO_SIGNAL_SKIP_STARTUP: ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_INITIALIZATION); break;
    case EZB_BDB_SIGNAL_DEVICE_FIRST_START: case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
        static int tries;
        const uint8_t st = *(const uint8_t *)p;
        if (st != EZB_BDB_STATUS_SUCCESS) {
            ESP_LOGW(TAG, "it didn't start (%d)", st);
            if (++tries < 5) later(again_timer, 1000); else fail(FIG_ERR_IO);
        } else if (!ezb_bdb_is_factory_new()) up();
        else if (channel) ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_NETWORK_FORMATION);
        else fail(FIG_ERR_NOT_FOUND);
        break;
    }
    case EZB_BDB_SIGNAL_FORMATION:
        if (*(const uint8_t *)p == EZB_BDB_STATUS_SUCCESS) up();
        else { ESP_LOGW(TAG, "no network formed (%d)", *(const uint8_t *)p); fail(FIG_ERR_IO); }
        break;
    case EZB_ZDO_SIGNAL_DEVICE_ANNCE: {
        const ezb_zdo_signal_device_annce_params_t *a = p;
        tell(&(zb_event_t){ .type = ZBE_HERE, .ieee = a->device_addr.u64, .nwk = a->short_addr });
        break;
    }
    case EZB_ZDO_SIGNAL_DEVICE_AUTHORIZED: {
        const ezb_zdo_signal_device_authorized_params_t *a = p;
        ESP_LOGI(TAG, "a device joined (%d)", a->status);
        if (a->status == EZB_ZDO_AUTH_STATUS_SUCCESS) tell(&(zb_event_t){ .type = ZBE_JOINED, .ieee = a->device_addr.u64, .nwk = a->short_addr });
        break;
    }
    case EZB_ZDO_SIGNAL_LEAVE_INDICATION: {
        const ezb_zdo_signal_leave_indication_params_t *l = p;
        if (l->leave_type == EZB_ZDO_LEAVE_TYPE_RESET) tell(&(zb_event_t){ .type = ZBE_LEFT, .ieee = l->device_addr.u64, .nwk = l->short_addr });
        break;
    }
    case EZB_NWK_SIGNAL_PERMIT_JOIN_STATUS: tell(&(zb_event_t){ .type = ZBE_PERMIT, .status = *(const uint8_t *)p }); break;
    default: ESP_LOGD(TAG, "%s", ezb_app_signal_to_string(type));
    }
    return true;
}
static bool on_data(const ezb_apsde_data_ind_t *d)
{
    if (!d->profile_id || !d->dst_endpoint || d->src_address.addr_mode != EZB_ADDR_MODE_SHORT) return false;    // (the Device Object's: the stack's)
    if (d->status || !d->asdu || d->asdu_length > ZB_DATA_MAX) return true;
    zb_event_t e = { .type = ZBE_DATA, .nwk = d->src_address.u.short_addr, .ep = d->src_endpoint, .cluster = d->cluster_id, .lqi = d->lqi, .len = (uint8_t)d->asdu_length };
    e.ieee = ieee_of(e.nwk);
    memcpy(e.data, d->asdu, d->asdu_length);
    tell(&e);
    return true;
}
static void on_sent(const ezb_apsde_data_confirm_t *c)
{
    if (!c->profile_id || c->dst_address.addr_mode != EZB_ADDR_MODE_SHORT) return;
    tell(&(zb_event_t){ .type = ZBE_SENT, .nwk = c->dst_address.u.short_addr, .ep = c->dst_endpoint, .cluster = c->cluster_id, .status = c->status });
}

static esp_err_t set_up(void)
{
    esp_err_t e = nvs_flash_init_partition(PARTITION);
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "its storage can't be read: emptied");
        nvs_flash_erase_partition(PARTITION);
        e = nvs_flash_init_partition(PARTITION);
    }
    if (e) return e;
    esp_coex_wifi_i154_enable();
    const esp_zigbee_config_t cfg = {
        .device_config = { .device_type = EZB_NWK_DEVICE_TYPE_COORDINATOR, .install_code_policy = false, .zczr_config = { .max_children = CHILDREN } },
        .platform_config = { .storage_partition_name = PARTITION, .radio_config = { .radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE } },
    };
    if ((e = esp_zigbee_init(&cfg))) return e;
    const uint32_t mask = channel ? 1u << channel : 0x07FFF800u;
    ezb_aps_secur_enable_distributed_security(false);
    // those from before Zigbee 3.0 (Aqara's, IKEA's first) never ask for a key of their own: they may stay without one
    ezb_secur_set_tclk_exchange_required(false);
    ezb_bdb_set_primary_channel_set(mask);
    ezb_bdb_set_secondary_channel_set(mask);
    if (ezb_app_signal_add_handler(on_signal) != EZB_ERR_NONE) return ESP_FAIL;
    ezb_af_device_desc_t dev = ezb_af_create_device_desc();
    ezb_zha_custom_gateway_config_t gw = EZB_ZHA_CUSTOM_GATEWAY_CONFIG();
    ezb_af_ep_desc_t ep = ezb_zha_create_custom_gateway(ZB_MY_EP, &gw);
    if (!dev || !ep || ezb_af_device_add_endpoint_desc(dev, ep) != EZB_ERR_NONE || ezb_af_device_desc_register(dev) != EZB_ERR_NONE) return ESP_FAIL;
    ezb_apsde_data_indication_handler_register(on_data);
    ezb_apsde_data_confirm_handler_register(on_sent);
    return esp_zigbee_start(false);
}
static void task(void *arg)
{
    (void)arg;
    const esp_err_t e = set_up();
    if (e) { ESP_LOGE(TAG, "the stack didn't start: %s", esp_err_to_name(e)); fail(e == ESP_ERR_NO_MEM ? FIG_ERR_NO_MEM : FIG_ERR_IO); running = false; vTaskDelete(NULL); return; }
    esp_zigbee_launch_mainloop();
    running = false;
    vTaskDelete(NULL);
}

fig_err_t zbp_start(int ch)
{
    static bool begun;                   // it's set up once a boot
    channel = ch;
    if (begun && running) { esp_zigbee_task_queue_post(again, NULL); return FIG_OK; }     // (it had found no network: now it makes one)
    if (begun) return FIG_ERR_IO;
    if (!news && !(news = xQueueCreate(NEWS, sizeof(zb_event_t *)))) return FIG_ERR_NO_MEM;
    fig__radio_taken = true;
    pm_radio(true);
    running = true;
    if (xTaskCreate(task, "zigbee", 6144, NULL, 5, NULL) != pdPASS) { running = false; fig__radio_taken = false; pm_radio(false); return FIG_ERR_NO_MEM; }
    begun = true;
    return FIG_OK;
}

// ----- from the frame loop: posted to the stack's task -----

typedef struct { uint8_t op, ep, len; uint16_t nwk, cluster; uint64_t ieee; uint8_t data[]; } job_t;
enum { J_PERMIT, J_ENDPOINTS, J_CLUSTERS, J_BIND, J_SEND, J_LEAVE };

#define WHO(ctx) ((uint16_t)(uintptr_t)(ctx))
static void got_endpoints(const ezb_zdo_active_ep_req_result_t *r, void *ctx)
{
    zb_event_t e = { .type = ZBE_ENDPOINTS, .nwk = WHO(ctx), .status = 1 };
    if (r->error == EZB_ERR_NONE && r->rsp && !r->rsp->status) {
        e.status = 0;
        e.len = r->rsp->active_ep_count > ZB_DATA_MAX ? ZB_DATA_MAX : r->rsp->active_ep_count;
        memcpy(e.data, r->rsp->active_ep_list, e.len);
    }
    tell(&e);
}
static void got_clusters(const ezb_zdo_simple_desc_req_result_t *r, void *ctx)
{
    zb_event_t e = { .type = ZBE_CLUSTERS, .nwk = WHO(ctx), .ep = (uint8_t)((uintptr_t)ctx >> 16), .status = 1 };
    if (r->error == EZB_ERR_NONE && r->rsp && !r->rsp->status) {
        const ezb_af_simple_desc_t *d = &r->rsp->desc;
        const int n = d->app_input_cluster_count > ZB_DATA_MAX / 2 ? ZB_DATA_MAX / 2 : d->app_input_cluster_count;
        e.status = 0; e.device = d->app_device_id; e.len = (uint8_t)(2 * n);
        for (int i = 0; i < n; i++) { e.data[2 * i] = (uint8_t)d->app_cluster_list[i]; e.data[2 * i + 1] = d->app_cluster_list[i] >> 8; }
    }
    tell(&e);
}
static void got_bound(const ezb_zdp_bind_req_result_t *r, void *ctx)
{
    tell(&(zb_event_t){ .type = ZBE_BOUND, .nwk = WHO(ctx), .status = r->error != EZB_ERR_NONE || !r->rsp ? 1 : r->rsp->status });
}
static void run(void *arg)
{
    job_t *j = arg;
    ezb_err_t e = EZB_ERR_NONE;
    void *who = (void *)(uintptr_t)(j->nwk | (uint32_t)j->ep << 16);
    switch (j->op) {
    case J_PERMIT: if (j->len) e = ezb_bdb_open_network(j->len); else e = ezb_bdb_close_network(); break;
    case J_ENDPOINTS: e = ezb_zdo_active_ep_req(&(ezb_zdo_active_ep_req_t){ .dst_nwk_addr = j->nwk, .field = { .nwk_addr_of_interest = j->nwk }, .cb = got_endpoints, .user_ctx = who }); break;
    case J_CLUSTERS: e = ezb_zdo_simple_desc_req(&(ezb_zdo_simple_desc_req_t){ .dst_nwk_addr = j->nwk, .field = { .nwk_addr_of_interest = j->nwk, .endpoint = j->ep }, .cb = got_clusters, .user_ctx = who }); break;
    case J_BIND: {
        ezb_zdo_bind_req_t b = { .dst_nwk_addr = j->nwk, .field = { .src_ep = j->ep, .cluster_id = j->cluster, .dst_addr_mode = 3, .dst_ep = ZB_MY_EP }, .cb = got_bound, .user_ctx = who };
        b.field.src_addr.u64 = j->ieee; b.field.dst_addr.extended_addr.u64 = me;
        e = ezb_zdo_bind_req(&b);
        break;
    }
    case J_SEND: {
        const ezb_apsde_data_req_t r = { .dst_address = EZB_ADDRESS_SHORT(j->nwk), .src_endpoint = ZB_MY_EP, .dst_endpoint = j->ep, .cluster_id = j->cluster, .profile_id = 0x0104,
                                         .radius = 30, .tx_options = EZB_APSDE_TX_OPT_ACK_TX, .asdu_length = j->len, .asdu = j->data };
        e = ezb_apsde_data_request(&r);
        if (e != EZB_ERR_NONE) tell(&(zb_event_t){ .type = ZBE_SENT, .nwk = j->nwk, .ep = j->ep, .cluster = j->cluster, .status = 0xFF });
        break;
    }
    case J_LEAVE: {
        ezb_zdo_nwk_mgmt_leave_req_t l = { .dst_nwk_addr = j->nwk };
        l.field.device_addr.u64 = j->ieee;
        e = ezb_zdo_nwk_mgmt_leave_req(&l);
        break;
    }
    }
    if (e != EZB_ERR_NONE) ESP_LOGW(TAG, "job %d refused: %d", j->op, (int)e);
    free(j);
}
static fig_err_t post(job_t head, const uint8_t *data, int n)
{
    if (!running) return FIG_ERR_OFFLINE;
    job_t *j = malloc(sizeof *j + n);
    if (!j) return FIG_ERR_NO_MEM;
    *j = head;
    if (n) { j->len = (uint8_t)n; memcpy(j->data, data, n); }
    if (esp_zigbee_task_queue_post(run, j) == ESP_OK) return FIG_OK;
    free(j);
    return FIG_ERR_BUSY;
}
fig_err_t zbp_permit(int s) { return post((job_t){ .op = J_PERMIT, .len = (uint8_t)(s > 254 ? 254 : s) }, NULL, 0); }
fig_err_t zbp_endpoints(uint16_t nwk) { return post((job_t){ .op = J_ENDPOINTS, .nwk = nwk }, NULL, 0); }
fig_err_t zbp_clusters(uint16_t nwk, uint8_t ep) { return post((job_t){ .op = J_CLUSTERS, .nwk = nwk, .ep = ep }, NULL, 0); }
fig_err_t zbp_bind(uint64_t ieee, uint16_t nwk, uint8_t ep, uint16_t cluster) { return post((job_t){ .op = J_BIND, .nwk = nwk, .ep = ep, .cluster = cluster, .ieee = ieee }, NULL, 0); }
fig_err_t zbp_send(uint16_t nwk, uint8_t ep, uint16_t cluster, const uint8_t *data, int n)
{
    return n > 0 && n <= ZB_DATA_MAX ? post((job_t){ .op = J_SEND, .nwk = nwk, .ep = ep, .cluster = cluster }, data, n) : FIG_ERR_ARG;
}
fig_err_t zbp_leave(uint64_t ieee, uint16_t nwk) { return post((job_t){ .op = J_LEAVE, .nwk = nwk, .ieee = ieee }, NULL, 0); }

static void reset(void *arg) { (void)arg; esp_zigbee_factory_reset(); }
static void reset_timer(void *arg) { if (esp_zigbee_task_queue_post(reset, arg) != ESP_OK) { nvs_flash_erase_partition(PARTITION); esp_restart(); } }
void zbp_reset(void)
{
    if (running) later(reset_timer, 2500);          // (its goodbyes go out first, and the user reads what happened)
    else nvs_flash_erase_partition(PARTITION);
}

#else   // no such radio in this chip, or no stack in this build

bool zbp_supported(void) { return false; }
bool zbp_running(void) { return false; }
bool zbp_next(zb_event_t *e) { (void)e; return false; }
uint64_t zbp_ieee(void) { return 0; }
fig_err_t zbp_start(int c) { (void)c; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_permit(int s) { (void)s; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_endpoints(uint16_t n) { (void)n; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_clusters(uint16_t n, uint8_t e) { (void)n; (void)e; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_bind(uint64_t i, uint16_t n, uint8_t e, uint16_t c) { (void)i; (void)n; (void)e; (void)c; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_send(uint16_t n, uint8_t e, uint16_t c, const uint8_t *d, int l) { (void)n; (void)e; (void)c; (void)d; (void)l; return FIG_ERR_UNSUPPORTED; }
fig_err_t zbp_leave(uint64_t i, uint16_t n) { (void)i; (void)n; return FIG_ERR_UNSUPPORTED; }
void zbp_reset(void) { }

#endif
