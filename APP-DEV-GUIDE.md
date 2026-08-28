# App Development Guide — domotics base firmware

Everything you need to build a `.so` app: the app↔firmware APIs, every callable
symbol, the hard limits, the gotchas, and the guidelines. For the 5-minute
quick-start (copy, rename, build, deploy) see [README.md](README.md); this guide
is the reference behind it.

---

## Contents
1. [Model & entry points](#1-model--entry-points)
2. [The manifest](#2-the-manifest)
3. [App-facing APIs](#3-app-facing-apis)
4. [Hard limits](#4-hard-limits-abi--platform)
5. [Good-to-know facts](#5-good-to-know-facts)
6. [Guidelines & gotchas](#6-guidelines--gotchas)
7. [Exhaustive symbol reference](#7-exhaustive-symbol-reference)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. Model & entry points

An app is a **position-independent `.so`** the base firmware loads at runtime
(`dlopen`/`esp_elf_open`). It is **not** standalone firmware. Every firmware
function it calls is **resolved at load time** from the base's exported symbol
table (`main/elf_customer_symbols.c`). If a symbol isn't there, load fails with
`E ELF: Can't find symbol <name>`.

Your app exports exactly two entry points:

```c
void plugin_start(const char *config_json);  // started (config_json may be NULL)
void plugin_stop(void);                       // stopped — clean up EVERYTHING
```

**`plugin_stop` must undo everything `plugin_start` did** — stop tasks, free
memory, `app_manifest_unregister(APP_ID)`, and **detach every callback**
(`app_bus_register(APP_ID, NULL)`, `zigbee_register_*_cb(NULL)`,
`zigbee_register_report_cb(NULL)`, `usb_hid_register(NULL,0,NULL)`). A callback
left registered after the `.so` is unmapped = the firmware jumps into freed
memory → crash.

Everything the firmware offers **fails soft**: bus/USB/Zigbee calls return
`0`/`-1`/`false` when the relevant subsystem is dormant, so an app binary always
loads and runs regardless of node role or hardware state.

---

## 2. The manifest

`plugin_start` fills an `app_manifest_t` (see
[`app_manifest.h`](components/app_api/include/app_manifest.h)) and calls
`app_manifest_register(&m)`. The struct layout is a **binary ABI** — never edit
the header; keep it byte-identical to the base firmware's copy.

### Key fields
| Field | Purpose |
|---|---|
| `id` | unique id, **≤ 15 chars** (NVS namespace limit), identical in `CMakeLists.txt` + `manifest.json` |
| `name`, `version` | display name, semver |
| `icon_svg` | inline SVG (≤ 256 B) |
| `html_content` + `html_content_len` + `has_ui` | in-`.so` UI (or ship `appstore/ui.html`) |
| `needs_config` + `default_config` + `default_config_len` | persist a JSON config in NVS |
| `on_start`/`on_stop`/`on_config_changed` | optional lifecycle callbacks |
| `on_command` | handle routed commands (§3.3) |
| `endpoints[]` + `endpoint_count` | HTTP handlers registered by the base |
| `flow_components[]` + `flow_component_count` | ports shown in the Flow editor |

`memset(&m, 0, sizeof m)` first, always. Register in `plugin_start`, and
`app_manifest_unregister(APP_ID)` in `plugin_stop`.

### Flow components (the connectors in the Flow editor)

Each `flow_component_t` is one port. **The `type` enum names the port's ROLE in
the dataflow, not the connector direction — and it is counter-intuitive:**

| `type` | Meaning | Your app… | Editor draws |
|---|---|---|---|
| `FLOW_COMPONENT_INPUT` (0) | **data source** | **EMITS** (`app_emit`) | an **outgoing** connector |
| `FLOW_COMPONENT_OUTPUT` (1) | **data sink** | **RECEIVES** (via `app_bus_register`) | an **incoming** connector |
| `FLOW_COMPONENT_TRANSFORM` (2) | processor | both | |
| `FLOW_COMPONENT_HARDWARE` (3) | physical resource | | |

> **Gotcha:** a port you *emit* on is declared `FLOW_COMPONENT_INPUT`; a port you
> *receive* on is `FLOW_COMPONENT_OUTPUT`. (Verified against `flow_editor.js`.)
> Get this backwards and the port shows the wrong connector and can't be wired.

Other per-component fields: `name` (the port id used by `app_emit`/routing),
`label`, `category`, `port_type` (a data-type tag like `"led_pixel_data"`; `""` =
any), `params[]` (up to 8 UI parameters), `param_count`.

---

## 3. App-facing APIs

All declared in `components/app_api/include/`. These headers are **binary ABI
contracts** — byte-identical across every app and the base. All functions
resolve from the base symbol table at load.

### 3.1 Manifest (`app_manifest.h`)
```c
int  app_manifest_register(app_manifest_t *m);   // in plugin_start
int  app_manifest_unregister(const char *app_id);// in plugin_stop
app_manifest_t*  app_manifest_get(const char *app_id);
app_manifest_t** app_manifest_get_all(int *count);
const char*      get_node_type(void);            // "leader" | "slave" | "new-node"
```

### 3.2 Flow message bus (`app_bus.h`)
Plugins can't call each other directly; they pass data through the bus, routed by
the Flow graph (locally or across the mesh). The emitter never names a target.

```c
int  app_emit(const char *app_id, const char *out_port,
              const void *payload, size_t len);          // fire-and-forget, 1:N
int  app_request(const char *app_id, const char *target, const char *command,
                 const char *payload, char *resp, size_t resp_max); // 1:1, blocks
void app_bus_register(const char *app_id, app_bus_cb_t cb);   // inbound; NULL to detach
```
- `app_emit`: payload copied by the bus; **cap ~1 KB** (larger is dropped + logged).
- Inbound `app_bus_cb_t(src_app, in_port, payload, len)` fires on the **bus
  dispatcher task** — **copy the payload and return immediately, never block**
  (do HTTP/Zigbee/file work on your own worker task; see §6).
- `app_request` blocks the caller until the reply (or ~5 s timeout for remote).

### 3.3 Commands (`on_command`)
```c
int on_command(const char *cmd, const char *payload, char *resp, size_t resp_max);
```
Reached via `POST /api/apps/action {"action":"command","appId":"…","command":"…","payload":{…}}`
and from `app_request`. Write a JSON reply into `resp`. **`resp_max` is ~1024
bytes** — respect it, and beware the classic `snprintf`-accumulator overflow
(`n += snprintf(...)` can exceed `resp_max`; clamp `n` each iteration).

### 3.4 HTTP endpoints
Register your own URIs on the running server:
```c
httpd_handle_t web_server_get_handle(void);
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t*);
// + httpd_req_recv / httpd_resp_send[str] / httpd_resp_set_{type,status,hdr} / 404 / 500
int app_ws_push(const char *app_id, const char *json_str);  // push to the app's WebSocket
```
Unregister them in `plugin_stop`. Handlers run on the httpd task — **keep them
fast** (the server is single-task; a slow handler starves `accept()`, see the
socket-budget notes in `TODO-ram-headroom.md`).

### 3.5 USB (`usb_api.h`)
The base owns the single TinyUSB composite; the descriptor is assembled **once at
boot** from NVS class flags, never hot-swapped.
```c
int  usb_enable(const char *cls);       // "serial"|"eth"|"hid"|"uac"; sets flag, reboot to apply
int  usb_hid_register(const uint8_t *report_desc, uint16_t len,
                      const usb_hid_handlers_t *h); // 0 live / <0 unavailable / reboots on change
bool usb_hid_ready(void);   int usb_hid_send_report(uint8_t id, const void *data, uint16_t len);
int  usb_uac_register(const usb_uac_handlers_t *h);  bool usb_uac_ready();  int usb_uac_write(...);
int  usb_cdc_write(const void *data, size_t len);
void usb_request_reboot(void);
```
Constraint: **≤ 2 heavy classes at once** (the S3 has 6 IN endpoints incl. EP0);
HID and UAC share a string slot and **can never both be enabled**. `usb_hid_register`
owns enabling HID and reboots the ESP itself when the descriptor changes.

### 3.6 Zigbee (`zigbee_api.h`)
The base hosts ZBOSS (ESP32-C6 radio over UART). Two layers:

**Convenience wrappers** (device-table + simple commands):
```c
int  zigbee_enable(const char *role);   // "coordinator"|"router"|"off"; applies NEXT BOOT
bool zigbee_ready(void);   int zigbee_permit_join(uint16_t seconds);
int  zigbee_get_devices(zigbee_device_t *out, size_t max);
int  zigbee_zcl_command(short_addr, ep, cluster, cmd_id, payload, len);
int  zigbee_zcl_read_attr(short_addr, ep, cluster, attr_id);
void zigbee_register_report_cb(zigbee_report_cb_t cb);   // NULL to detach
```

**Full raw stack** — the base exports the entire `esp_zb_*` API (63 symbols) and
forwards ZBOSS lifecycle to three hooks, so an app defines *what the node is*:
```c
void zigbee_register_setup_cb (zigbee_setup_cb_t);   // add endpoints/security (ep_list = esp_zb_ep_list_t*)
void zigbee_register_signal_cb(zigbee_signal_cb_t);  // raw esp_zb_app_signal_t* (steering, leave, …)
void zigbee_register_action_cb(zigbee_action_cb_t);  // raw ZCL actions (SET_ATTR writes, …) → esp_err_t
bool zigbee_stack_started(void);
```
**Own the join sequence.** By default the base initiates and retries network
steering/formation at `DEVICE_FIRST_START`. Call `zigbee_set_app_join(true)` (in
`plugin_start`, before the stack starts) to take that over: the base backs off,
and your `signal_hook` drives commissioning — steer on `DEVICE_FIRST_START` when
`esp_zb_bdb_is_factory_new()`, retry via `esp_zb_scheduler_alarm` on a failed
`STEERING` signal, re-steer on `LEAVE`. Call `zigbee_set_app_join(false)` in
`plugin_stop` so the base resumes if the stack outlives your app. (See
APP-HUElight's `signal_hook` for the full pattern.)

Include the real `espressif/esp-zigbee-lib` in `idf_component.yml` (**headers
only** — nothing links into the `.so`). **Rules:** hooks fire on the Zigbee task
(copy + return fast, never block); **detach all in `plugin_stop`**; any `esp_zb_*`
call from *your own* task must be wrapped in `esp_zb_lock_acquire()/release()`
(calls inside the hooks or `esp_zb_scheduler_alarm` callbacks already hold it).

### 3.7 HTTP client & JSON (LAN/cloud REST)
`esp_http_client_*` (16 fns) + `cJSON_*` (22 fns) are exported — headers-only
deps (`esp_http_client`, `json`). Never run a blocking HTTP transfer on the bus
dispatcher; copy the request and do it on a worker task.

### 3.8 Rooms (`room_api.h`) — find the boards around you
A room is a string label ("Kitchen") the board owns; the user sets it from the
dashboard. Two boards share a room iff the strings match — no registry, no ids.
Use it to self-configure against nearby hardware instead of making the user wire
everything by hand:

```c
#include "room_api.h"

char room[APP_ROOM_LEN];
app_room_get(room, sizeof room);              /* "" = this board is unassigned */

app_room_peer_t peers[8];
int n = app_room_peers(peers, 8);             /* others in MY room; excludes self */
for (int i = 0; i < n; i++)
    app_request(APP_ID, peers[i].device_id, "describe", NULL, buf, sizeof buf);
```

`app_room_peers_in("Kitchen", …)` queries any room. All three read a local cache
filled from the mesh announce, so they do **no** network or flash I/O, work the
same on a leader and a slave, and are safe to call from `plugin_start`.

Two things to respect: a peer ages out after ~90 s of silence, so **re-query
periodically** rather than caching the array — boards join, leave and get
reassigned at runtime, and nothing notifies you. And a board that reports no
peers is normal (unassigned, or alone in its room) — never treat it as an error.

### 3.9 Peripherals
GPIO (+ dedicated GPIO + ISR service), LEDC (+ fade), RMT (tx+rx), SPI master,
I2S (std/pdm), MCPWM, I2C master, PCNT, GPTimer, UART, ADC (oneshot + cali),
`heap_caps_*`, `elf_adc1_read` (battery), `elf_wifi_sta_ip4` (STA IPv4 for
multicast). Full list in §7.

---

## 4. Hard limits (ABI & platform)

| Limit | Value | Notes |
|---|---|---|
| App `id` length | **≤ 15 chars** | NVS namespace limit |
| Flow components / app | **4** | `APP_MANIFEST_MAX_FLOW_COMPONENTS` — multiplex ids in the payload to scale |
| Params / flow component | **8** | `APP_MANIFEST_MAX_COMPONENT_PARAMS` |
| HTTP endpoints / app | **16** | `APP_MANIFEST_MAX_ENDPOINTS` |
| `icon_svg` | 256 B | inline |
| `html_content` | 32 KB | |
| `default_config` | 8 KB | |
| flow component `name`/`label`/`category` | 64 B each | |
| flow param `name`/`label` 32 B, `default_value` 64 B, `options` 256 B | | `flow_component_param_t` = 400 B |
| `on_command` / `app_request` reply buffer | **~1024 B** | truncate; don't overflow |
| `app_emit` payload | **~1 KB** | larger dropped + logged |
| **No libm** | — | `__*sf3`/`__*df3` cover float **arithmetic** only. `logf`/`powf`/`sinf`/`sqrtf`/… are **not exported** → won't link. Do transcendentals with lookup tables / polynomials, or add & export a helper in the base. |
| Plugin `.text` | internal exec RAM | needs one **contiguous** `MALLOC_CAP_EXEC` block; budget ~tens of KB, no PSRAM for code |
| Loader sections | `.text .data .rodata .data.rel.ro .bss` only | see README §8 |

---

## 5. Good-to-know facts

- **Saving a config reloads the plugin.** `POST /api/apps/config` → the base
  runs `plugin_stop` + `plugin_start` with the new JSON. So just re-read
  `config_json` in `plugin_start`; you rarely need `on_config_changed`.
- **Apps auto-start BEFORE the Zigbee stack** each boot, so setup/signal/action
  hooks registered in `plugin_start` are honored. Started later (stack already
  up)? Persist config + `zigbee_request_reboot()` to apply at next boot.
- **USB & Zigbee mode changes need a reboot** — the composite descriptor and the
  ZBOSS role are configured at boot. `usb_enable`/`zigbee_enable` return `1` when
  a reboot is required.
- **The bus fails soft with no graph** — `app_emit`/`app_request` are no-ops
  returning 0/negative, so apps run fine before any flow is wired.
- **Leader vs slave** — only the leader serves the combined dashboard and stores
  manifests; slaves forward to it. `get_node_type()` tells you which you're on.
- **The `id` must match in three places** — `CMakeLists.txt` (`project()` +
  `APPSTORE_ID`), `main.c` (`APP_ID`), `appstore/manifest.json` (`id`).
- **Config saves are flash-cheap on boot** — the base skips the manifest NVS
  write when the serialized manifest is unchanged (no per-boot flash wear).

---

## 6. Guidelines & gotchas

1. **Never block a callback.** `app_bus_cb_t`, `zigbee_report_cb_t`, and the raw
   Zigbee hooks all run on shared firmware tasks. Copy the data, `xQueueSend` to
   your own worker task, and return. HTTP (up to ~3 s), Zigbee locks, and file
   I/O belong on a worker, never in the callback.
2. **Detach before unload.** Every registered callback/hook must be set to `NULL`
   in `plugin_stop`, *before* the `.so` is unmapped. This is the #1 cause of
   post-uninstall crashes.
3. **Flow port direction is inverted** — emit ports = `FLOW_COMPONENT_INPUT`,
   receive ports = `FLOW_COMPONENT_OUTPUT` (§2).
4. **`esp_zb_*` from your task needs the lock** — wrap in
   `esp_zb_lock_acquire()/release()`. Inside hooks/scheduler-alarm callbacks it's
   already held.
5. **Zigbee endpoint changes need a re-pair.** A Hue-style bridge reads a
   device's endpoint list only at join. Change the endpoints/types → the node
   must erase its Zigbee NVRAM and re-steer, and you must delete + re-pair it on
   the bridge. (See APP-HUElight for the SPIFFS-marker auto-re-steer pattern.)
6. **No `IRAM_ATTR` in the `.so`** — IRAM code isn't mapped by the loader →
   `StoreProhibited`. Disable driver IRAM options in `sdkconfig.defaults`.
7. **Compile external libs as PIC** — add their `.c` sources to `ELF_LIBS` in
   `CMakeLists.txt`; never link a prebuilt `.a` (non-PIC → dangerous relocation).
8. **Keep HTTP/httpd handlers fast** — the web server is single-task; a slow
   handler stalls `accept()` and can exhaust the tiny socket pool.
9. **Watch the largest free EXEC block, not total free** — a plugin's `.text`
   needs one contiguous run; fragmentation, not total KB, is what blocks loading.

---

## 7. Exhaustive symbol reference

Everything callable from a `.so`, as exported in `main/elf_customer_symbols.c`
(the authoritative source — this list mirrors it). Anything not here must be
added there and the **base firmware reflashed**.

### App manifest
`manifest_local_receive` `app_manifest_register` `app_manifest_unregister` `app_manifest_get` `app_manifest_get_all` `get_node_type` `manifest_routing` `manifest_store` `manifest_clear_leader_cache`

### Service registration
`esp_elf_register_symbol` `esp_elf_unregister_symbol`

### HTTP server
`web_server_get_handle` `app_ws_push` `httpd_register_uri_handler` `httpd_unregister_uri_handler` `httpd_req_recv` `httpd_resp_send` `httpd_resp_sendstr` `httpd_resp_set_type` `httpd_resp_set_status` `httpd_resp_set_hdr` `httpd_resp_send_404` `httpd_resp_send_500`

### Logging
`esp_log_write` `esp_log_level_get` `esp_log_timestamp` `esp_log`

### FreeRTOS — tasks
`xTaskCreate` `xTaskCreatePinnedToCore` `xTaskCreateStatic` `vTaskDelete` `vTaskDelay` `vTaskSuspend` `vTaskResume` `xTaskGetTickCount` `xTaskGetCurrentTaskHandle` `pcTaskGetName`

### FreeRTOS — queues & semaphores
`xQueueGenericCreate` `xQueueGenericSend` `xQueueReceive` `vQueueDelete` `xQueueCreateMutex` `xQueueSemaphoreTake` `xQueueGenericSendFromISR`

### esp_timer
`esp_timer_create` `esp_timer_start_periodic` `esp_timer_start_once` `esp_timer_stop` `esp_timer_delete` `esp_timer_get_time`

### LEDC (PWM)
`ledc_timer_config` `ledc_channel_config` `ledc_set_duty` `ledc_update_duty` `ledc_stop` `ledc_set_freq` `ledc_get_freq` `ledc_get_duty` `ledc_set_duty_with_hpoint` `ledc_get_hpoint` `ledc_set_duty_and_update` `ledc_set_pin` `ledc_bind_channel_timer` `ledc_timer_rst` `ledc_timer_pause` `ledc_timer_resume` `ledc_fade_func_install` `ledc_fade_func_uninstall` `ledc_set_fade_with_time` `ledc_set_fade_with_step` `ledc_fade_start` `ledc_set_fade_step_and_start`

### RMT (WS2812B etc.)
`rmt_new_tx_channel` `rmt_del_channel` `rmt_enable` `rmt_disable` `rmt_transmit` `rmt_tx_wait_all_done` `rmt_new_bytes_encoder` `rmt_new_copy_encoder` `rmt_del_encoder` `rmt_encoder_reset` `rmt_new_rx_channel` `rmt_receive` `rmt_rx_register_event_callbacks` `rmt_tx_register_event_callbacks` `rmt_apply_carrier` `rmt_new_sync_manager` `rmt_del_sync_manager` `rmt_sync_reset`

### SPI master
`spi_bus_initialize` `spi_bus_free` `spi_bus_add_device` `spi_bus_remove_device` `spi_device_transmit` `spi_device_get_actual_freq` `spi_periph_signal` `esp_rom_gpio_connect_out_signal` `esp_rom_delay_us` `spi_device_queue_trans` `spi_device_get_trans_result` `spi_device_polling_transmit` `spi_device_polling_start` `spi_device_polling_end` `spi_device_acquire_bus` `spi_device_release_bus`

### GPIO
`gpio_config` `gpio_set_drive_capability` `gpio_set_level` `gpio_get_level` `gpio_set_direction` `gpio_reset_pin` `gpio_set_pull_mode` `gpio_set_intr_type` `gpio_intr_enable` `gpio_intr_disable` `gpio_pullup_en` `gpio_pullup_dis` `gpio_pulldown_en` `gpio_pulldown_dis` `gpio_get_drive_capability` `gpio_install_isr_service` `gpio_uninstall_isr_service` `gpio_isr_handler_add` `gpio_isr_handler_remove` `gpio_wakeup_enable` `gpio_wakeup_disable` `gpio_hold_en` `gpio_hold_dis` `gpio_deep_sleep_hold_en` `gpio_deep_sleep_hold_dis`

### Dedicated GPIO (fast bit-bang)
`dedic_gpio_new_bundle` `dedic_gpio_del_bundle` `dedic_gpio_bundle_write` `dedic_gpio_bundle_read_out` `dedic_gpio_bundle_read_in`

### I2S
`i2s_new_channel` `i2s_del_channel` `i2s_channel_init_std_mode` `i2s_channel_enable` `i2s_channel_disable` `i2s_channel_read` `i2s_channel_write` `i2s_channel_register_event_callback` `i2s_channel_init_pdm_tx_mode` `i2s_channel_init_pdm_rx_mode`

### MCPWM
`mcpwm_new_timer` `mcpwm_del_timer` `mcpwm_timer_enable` `mcpwm_timer_disable` `mcpwm_timer_start_stop` `mcpwm_timer_set_period` `mcpwm_new_operator` `mcpwm_del_operator` `mcpwm_operator_connect_timer` `mcpwm_new_comparator` `mcpwm_comparator_set_compare_value` `mcpwm_new_generator` `mcpwm_generator_set_force_level` `mcpwm_generator_set_action_on_timer_event` `mcpwm_generator_set_action_on_compare_event`

### I2C (5.x master)
`i2c_new_master_bus` `i2c_del_master_bus` `i2c_master_bus_add_device` `i2c_master_bus_rm_device` `i2c_master_transmit` `i2c_master_receive` `i2c_master_transmit_receive` `i2c_master_probe` `i2c_master_bus_reset`

### PCNT (pulse counter)
`pcnt_new_unit` `pcnt_del_unit` `pcnt_new_channel` `pcnt_del_channel` `pcnt_unit_enable` `pcnt_unit_disable` `pcnt_unit_start` `pcnt_unit_stop` `pcnt_unit_clear_count` `pcnt_unit_get_count` `pcnt_channel_set_edge_action` `pcnt_channel_set_level_action` `pcnt_unit_add_watch_point` `pcnt_unit_remove_watch_point` `pcnt_unit_register_event_callbacks` `pcnt_unit_set_glitch_filter`

### GPTimer
`gptimer_new_timer` `gptimer_del_timer` `gptimer_enable` `gptimer_disable` `gptimer_start` `gptimer_stop` `gptimer_set_raw_count` `gptimer_get_raw_count` `gptimer_set_alarm_action` `gptimer_register_event_callbacks`

### UART
`uart_driver_install` `uart_driver_delete` `uart_param_config` `uart_set_pin` `uart_write_bytes` `uart_read_bytes`

### ADC
`elf_adc1_read` `adc_oneshot_new_unit` `adc_oneshot_del_unit` `adc_oneshot_config_channel` `adc_oneshot_read` `adc_cali_raw_to_voltage` `adc_cali_create_scheme_curve_fitting` `adc_cali_delete_scheme_curve_fitting` `adc_cali_create_scheme_line_fitting` `adc_cali_delete_scheme_line_fitting`

### DAC (ESP32/S2 only — NOT on ESP32-S3)
`dac_oneshot_new_channel` `dac_oneshot_del_channel` `dac_oneshot_output_voltage` `dac_continuous_new_channels` `dac_continuous_del_channels` `dac_continuous_enable` `dac_continuous_disable` `dac_continuous_write` `dac_cosine_new_channel` `dac_cosine_del_channel` `dac_cosine_start` `dac_cosine_stop`

### Memory & heap
`malloc` `free` `calloc` `realloc` `memset` `memcpy` `memmove` `memcmp` `heap_caps_malloc` `heap_caps_calloc` `heap_caps_free` `heap_caps_realloc`

### String / printf / conversion
`strncpy` `strnlen` `strncmp` `strdup` `strlen` `strcmp` `strcpy` `strcat` `strncat` `strchr` `strrchr` `strstr` `strerror` `strtol` `strtoul` `printf` `snprintf` `sprintf` `vprintf` `vsnprintf` `sscanf` `puts` `putchar` `atoi` `atol` `atof` `abs`

### File I/O & filesystem
`fopen` `fclose` `fread` `fwrite` `fprintf` `fgets` `fputs` `fseek` `ftell` `rewind` `feof` `ferror` `fflush` `opendir` `readdir` `closedir` `rewinddir` `stat` `mkdir` `rmdir` `unlink` `rename`

### C runtime backend
`__errno` `__assert_func` `esp_err_to_name`

### Networking (lwip + BSD aliases)
`lwip_socket` `lwip_bind` `lwip_listen` `lwip_accept` `lwip_connect` `lwip_send` `lwip_recv` `lwip_sendto` `lwip_recvfrom` `lwip_close` `lwip_shutdown` `lwip_setsockopt` `lwip_getsockopt` `close` `socket` `bind` `listen` `accept` `connect` `send` `recv` `sendto` `recvfrom` `shutdown` `setsockopt` `getsockopt` `lwip_getaddrinfo` `lwip_freeaddrinfo` `elf_htonl` `elf_htons` `elf_ntohl` `elf_ntohs` `htonl` `htons` `ntohl` `ntohs` `elf_wifi_sta_ip4`

### libgcc — single-precision float
`__addsf3` `__subsf3` `__mulsf3` `__divsf3` `__negsf2` `__extendsfdf2` `__truncdfsf2` `__fixsfsi` `__fixunssfsi` `__floatsisf` `__floatunsisf` `__eqsf2` `__nesf2` `__ltsf2` `__lesf2` `__gtsf2` `__gesf2` `__unordsf2`

### libgcc — double-precision float
`__adddf3` `__subdf3` `__muldf3` `__divdf3` `__negdf2` `__fixdfsi` `__fixunsdfsi` `__floatsidf` `__floatunsidf` `__fixdfdi` `__fixunsdfdi` `__floatdidf` `__floatundidf` `__eqdf2` `__nedf2` `__ltdf2` `__ledf2` `__gtdf2` `__gedf2` `__unorddf2`

### libgcc — 64-bit integer
`__divdi3` `__udivdi3` `__moddi3` `__umoddi3` `__muldi3` `__negdi2` `__ashldi3` `__ashrdi3` `__lshrdi3` `__cmpdi2` `__ucmpdi2`

### USB (app-facing)
`usb_enable` `usb_request_reboot` `usb_hid_register` `usb_hid_ready` `usb_hid_send_report` `usb_uac_register` `usb_uac_ready` `usb_uac_write` `usb_cdc_write`

### Zigbee — app wrappers
`zigbee_enable` `zigbee_request_reboot` `zigbee_ready` `zigbee_set_app_join` `zigbee_permit_join` `zigbee_get_devices` `zigbee_zcl_command` `zigbee_zcl_read_attr` `zigbee_register_report_cb`

### Zigbee — raw stack hooks
`zigbee_register_setup_cb` `zigbee_register_signal_cb` `zigbee_register_action_cb` `zigbee_stack_started`

### Zigbee — raw esp_zb_* stack
`esp_zb_lock_acquire` `esp_zb_lock_release` `esp_zb_get_pan_id` `esp_zb_get_current_channel` `esp_zb_get_short_address` `esp_zb_get_long_address` `esp_zb_get_extended_pan_id` `esp_zb_set_primary_network_channel_set` `esp_zb_set_secondary_network_channel_set` `esp_zb_scheduler_alarm` `esp_zb_scheduler_alarm_cancel` `esp_zb_app_signal_get_params` `esp_zb_zdo_signal_to_string` `esp_zb_bdb_start_top_level_commissioning` `esp_zb_bdb_is_factory_new` `esp_zb_bdb_open_network` `esp_zb_factory_reset` `esp_zb_nvram_erase_at_start` `esp_zb_enable_joining_to_distributed` `esp_zb_secur_TC_standard_distributed_key_set` `esp_zb_secur_TC_standard_preconfigure_key_set` `esp_zb_secur_network_key_set` `esp_zb_ep_list_create` `esp_zb_ep_list_add_ep` `esp_zb_zcl_cluster_list_create` `esp_zb_cluster_list_add_basic_cluster` `esp_zb_cluster_list_add_identify_cluster` `esp_zb_cluster_list_add_groups_cluster` `esp_zb_cluster_list_add_scenes_cluster` `esp_zb_cluster_list_add_on_off_cluster` `esp_zb_cluster_list_add_level_cluster` `esp_zb_cluster_list_add_color_control_cluster` `esp_zb_cluster_list_add_custom_cluster` `esp_zb_cluster_list_get_cluster` `esp_zb_basic_cluster_create` `esp_zb_identify_cluster_create` `esp_zb_groups_cluster_create` `esp_zb_scenes_cluster_create` `esp_zb_on_off_cluster_create` `esp_zb_level_cluster_create` `esp_zb_color_control_cluster_create` `esp_zb_zcl_attr_list_create` `esp_zb_basic_cluster_add_attr` `esp_zb_on_off_cluster_add_attr` `esp_zb_level_cluster_add_attr` `esp_zb_color_control_cluster_add_attr` `esp_zb_custom_cluster_add_custom_attr` `esp_zb_cluster_update_attr` `esp_zb_on_off_light_clusters_create` `esp_zb_color_dimmable_light_clusters_create` `esp_zb_on_off_switch_clusters_create` `esp_zb_zcl_get_attribute` `esp_zb_zcl_set_attribute_val` `esp_zb_zcl_on_off_cmd_req` `esp_zb_zcl_level_move_to_level_cmd_req` `esp_zb_zcl_color_move_to_color_cmd_req` `esp_zb_zcl_read_attr_cmd_req` `esp_zb_zcl_write_attr_cmd_req` `esp_zb_zcl_config_report_cmd_req` `esp_zb_zcl_report_attr_cmd_req` `esp_zb_zdo_active_ep_req` `esp_zb_zdo_simple_desc_req` `esp_zb_zdo_ieee_addr_req` `esp_zb_zdo_device_bind_req` `esp_zb_zdo_device_unbind_req` `esp_zb_zdo_device_leave_req` `esp_zb_zdo_permit_joining_req`

### Plugin message bus
`app_emit` `app_request` `app_bus_register`

### HTTP client
`esp_http_client_init` `esp_http_client_set_url` `esp_http_client_set_method` `esp_http_client_set_header` `esp_http_client_set_post_field` `esp_http_client_set_timeout_ms` `esp_http_client_perform` `esp_http_client_open` `esp_http_client_write` `esp_http_client_fetch_headers` `esp_http_client_read` `esp_http_client_read_response` `esp_http_client_get_status_code` `esp_http_client_get_content_length` `esp_http_client_close` `esp_http_client_cleanup`

### cJSON
`cJSON_Parse` `cJSON_Delete` `cJSON_GetObjectItem` `cJSON_GetObjectItemCaseSensitive` `cJSON_IsString` `cJSON_IsNumber` `cJSON_IsBool` `cJSON_IsTrue` `cJSON_IsObject` `cJSON_IsArray` `cJSON_GetArraySize` `cJSON_GetArrayItem` `cJSON_GetStringValue` `cJSON_GetNumberValue` `cJSON_CreateObject` `cJSON_CreateArray` `cJSON_AddItemToArray` `cJSON_AddItemToObject` `cJSON_AddStringToObject` `cJSON_AddNumberToObject` `cJSON_PrintUnformatted` `cJSON_free`
> `cJSON_ArrayForEach` is a macro — no symbol needed.

---

## 8. Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `E ELF: Can't find symbol X` | `X` not exported | add `ESP_ELFSYM_EXPORT(X)` in `elf_customer_symbols.c`, reflash base |
| `undefined reference to logf/powf/…` at build | no libm | avoid transcendentals or add & export a base helper |
| `StoreProhibited` during load | `IRAM_ATTR` code in the `.so` | disable the driver's IRAM option in `sdkconfig.defaults` |
| "dangerous relocation" at build | linked a non-PIC `.a` | add the lib's `.c` sources to `ELF_LIBS` instead |
| Crash after uninstall / config-save | callback left registered | detach every callback in `plugin_stop` |
| Flow port shows wrong connector / can't wire | port `type` inverted | emit=INPUT, receive=OUTPUT (§2) |
| Zigbee endpoints don't appear on the bridge | interview cached | delete on the bridge + re-pair; erase Zigbee NVRAM |
| Truncated JSON reply | `resp_max` overflow | clamp the `snprintf` accumulator to `resp_max` |

**Find missing symbols before flashing:**
```bash
xtensa-esp32s3-elf-nm -D -u build/<app>.so   # unresolved imports
```
Compare against §7 / `elf_customer_symbols.c`.
