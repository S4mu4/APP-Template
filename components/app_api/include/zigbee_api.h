/**
 * @file zigbee_api.h
 * @brief Zigbee API exposed by the base firmware to .so apps.
 *
 * IMPORTANT: this header is a binary ABI contract between the base firmware
 * and independently-built apps. Copies of this file live in each app's
 * components/app_api/include/ and MUST stay byte-identical. All functions are
 * exported to plugins via main/elf_customer_symbols.c.
 *
 * The base firmware hosts the Zigbee stack (ZBOSS) with an ESP32-C6 radio
 * co-processor on UART. The stack is dormant until enabled: every function
 * here is safe to call while dormant and fails soft (-1 / false / 0 results)
 * so an app binary always loads regardless of the Zigbee state.
 *
 * Threading: zigbee_report_cb_t fires on the Zigbee stack task — copy the
 * data out and return quickly; never block. Apps MUST detach their callback
 * (register NULL) in plugin_stop, or the firmware calls into unmapped code
 * after dlclose.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Request a Zigbee mode. role: "coordinator" | "router" | "off".
 *
 * Persists the enable flag + role to NVS. Changes apply at the NEXT BOOT
 * (the stack and radio are configured at boot, like the USB descriptor).
 *
 * @return 1 if a reboot is required to apply, 0 if already in that state,
 *         <0 on invalid argument. Call zigbee_request_reboot() (or let the
 *         user reboot) when 1 is returned.
 */
int zigbee_enable(const char *role);

/** @brief Reboot the node (applies pending Zigbee/USB mode changes). */
void zigbee_request_reboot(void);

/** @brief True when the stack is up (network formed / joined). */
bool zigbee_ready(void);

/**
 * @brief Open the network for joining for `seconds` (0 closes it).
 * @return 0 on success, <0 if the stack is not running.
 */
int zigbee_permit_join(uint16_t seconds);

/** One paired/known device on the network. */
typedef struct {
    uint16_t short_addr;    /* network short address */
    uint8_t  ieee_addr[8];  /* EUI-64, little-endian as delivered by the stack */
    bool     active;        /* false after a leave indication */
} zigbee_device_t;

/**
 * @brief Copy the known-device table (populated from join announcements
 *        since boot; RAM-only, repopulates as devices re-announce/report).
 * @return number of entries written to out (<= max), or <0 when dormant.
 */
int zigbee_get_devices(zigbee_device_t *out, size_t max);

/**
 * @brief Send a cluster-specific ZCL command to a device.
 *
 * Example: On/Off cluster 0x0006, cmd_id 0x01 (On), no payload.
 *
 * @param short_addr destination network address
 * @param endpoint   destination endpoint
 * @param cluster    ZCL cluster id
 * @param cmd_id     cluster-specific command id
 * @param payload    raw command payload (may be NULL when len is 0)
 * @param len        payload length in bytes
 * @return 0 queued, <0 on error / stack not running.
 */
int zigbee_zcl_command(uint16_t short_addr, uint8_t endpoint, uint16_t cluster,
                       uint8_t cmd_id, const uint8_t *payload, size_t len);

/**
 * @brief Request a ZCL attribute read; the value arrives asynchronously via
 *        the registered report callback (same shape as an attribute report).
 * @return 0 queued, <0 on error / stack not running.
 */
int zigbee_zcl_read_attr(uint16_t short_addr, uint8_t endpoint,
                         uint16_t cluster, uint16_t attr_id);

/**
 * @brief Attribute report / read-response callback.
 *
 * @param short_addr reporting device's network address
 * @param endpoint   source endpoint
 * @param cluster    ZCL cluster id
 * @param attr_id    attribute id
 * @param value      raw attribute value (valid only during the call — copy it)
 * @param len        value length in bytes
 * @param type       ZCL attribute type code (e.g. 0x10 bool, 0x29 int16)
 */
typedef void (*zigbee_report_cb_t)(uint16_t short_addr, uint8_t endpoint,
                                   uint16_t cluster, uint16_t attr_id,
                                   const uint8_t *value, size_t len,
                                   uint8_t type);

/**
 * @brief Register (or detach with NULL) the attribute report callback.
 *        Single consumer: the last registered callback wins.
 */
void zigbee_register_report_cb(zigbee_report_cb_t cb);

/* ── Full stack access (raw esp-zigbee API) ─────────────────────────────────
 *
 * Apps get the ENTIRE Zigbee stack: the base firmware exports the raw
 * esp_zb_* functions of esp-zigbee-lib to plugins (see the "Zigbee stack"
 * section of main/elf_customer_symbols.c) exactly like FreeRTOS/GPIO/RMT.
 * Include the real esp-zigbee headers in your app for types and prototypes
 * (add espressif/esp-zigbee-lib to the app's main/idf_component.yml — used
 * for HEADERS only; symbols resolve from the base firmware at load, nothing
 * of the lib links into the .so).
 *
 * The base owns only the ZBOSS *lifecycle* (platform config → esp_zb_init →
 * YOUR SETUP HOOK → esp_zb_device_register → esp_zb_start → main loop, at
 * boot), because ZBOSS is a single-instance stack. Three raw forwarding
 * hooks make every stack event reachable from apps:
 *
 *   setup hook  — runs between init and start. Add your endpoints to the
 *                 passed endpoint list (cast to esp_zb_ep_list_t*), set
 *                 security (e.g. esp_zb_enable_joining_to_distributed +
 *                 esp_zb_secur_TC_standard_distributed_key_set for Hue),
 *                 channels, … Do NOT call esp_zb_device_register or
 *                 esp_zb_start — the base does, right after the hook.
 *   signal hook — raw ZBOSS app-signal forwarding (cast the argument to
 *                 esp_zb_app_signal_t*). Fires BEFORE the base's own signal
 *                 handling; use it for steering results, self-leave, …
 *   action hook — raw ZCL action forwarding (every esp_zb_core action id,
 *                 e.g. ESP_ZB_CORE_SET_ATTR_VALUE_CB_ID when a controller
 *                 writes one of OUR attributes). Return an esp_err_t value;
 *                 when registered it becomes the handler result.
 *
 * Boot order: apps auto-start BEFORE the stack comes up, so hooks registered
 * in plugin_start are honored on every boot. Started later (stack already
 * up, zigbee_stack_started() == true)? Persist your config and call
 * zigbee_request_reboot() to apply it at the next boot.
 *
 * Rules: all hooks fire on the Zigbee task — copy data out, return quickly,
 * never block. Apps MUST detach every hook (register NULL) in plugin_stop,
 * or the firmware calls into unmapped code after dlclose. Any esp_zb_* call
 * made from YOUR OWN tasks must be wrapped in esp_zb_lock_acquire()/
 * esp_zb_lock_release(); calls made inside these hooks (or inside
 * esp_zb_scheduler_alarm callbacks) already run on the stack's context.
 */

/** Setup hook: ep_list is the stack's esp_zb_ep_list_t* to add endpoints to. */
typedef void (*zigbee_setup_cb_t)(void *ep_list);
void zigbee_register_setup_cb(zigbee_setup_cb_t cb);

/** Signal hook: signal_struct is the raw esp_zb_app_signal_t*. */
typedef void (*zigbee_signal_cb_t)(void *signal_struct);
void zigbee_register_signal_cb(zigbee_signal_cb_t cb);

/** Action hook: raw esp_zb_core action (callback_id, message). Return an
 *  esp_err_t (0 = ESP_OK); it is used as the handler result when registered. */
typedef int (*zigbee_action_cb_t)(uint32_t callback_id, const void *message);
void zigbee_register_action_cb(zigbee_action_cb_t cb);

/** True once the stack started this boot — too late for the setup hook. */
bool zigbee_stack_started(void);

#ifdef __cplusplus
}
#endif
