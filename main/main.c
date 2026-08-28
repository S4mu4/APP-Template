/*
 * Hello World — base-firmware app template
 * ----------------------------------------
 * An "app" is built as a position-independent shared object (.so) and loaded at
 * runtime by the base firmware (dlopen() / esp_elf_open()). The firmware calls
 * two entry points you MUST export:
 *
 *     void plugin_start(const char *config_json);   // app is started
 *     void plugin_stop(void);                        // app is stopped
 *
 * Anything the app calls from the firmware — FreeRTOS, libc (printf/malloc/…),
 * the manifest API, and the peripheral drivers (GPIO/LEDC/RMT/SPI/I2S/I2C/…) —
 * is resolved at load time from the firmware's exported symbol table
 * (base-firmware: main/elf_customer_symbols.c). If a function isn't in that
 * table, the app can't call it. See README.md for the full guide + constraints.
 */

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_api.h"   /* app_manifest_t + app_manifest_register/unregister */

#define APP_ID   "hello-world"   /* must be <= 15 chars (NVS namespace limit) */
#define APP_NAME "Hello World"

/* Minimal in-app UI embedded in the .so. The dashboard can also serve the
 * separate appstore/ui.html (deployed to the store and fetched on install) —
 * keep the two consistent. Scope your CSS (here under #hello-ui) so it doesn't
 * leak onto the dashboard. */
static const char *s_html =
    "<div id=\"hello-ui\" style=\"padding:16px;color:#1a1a1a;background:#fff;border-radius:8px\">"
    "<h3>Hello World</h3>"
    "<p>This app is running on the node. See the serial log for its output.</p>"
    "</div>";

static app_manifest_t s_manifest;
static TaskHandle_t    s_task = NULL;
static volatile bool   s_run  = false;

/* ── Demo background task: prints once a second while the app runs ──────────── */
static void hello_task(void *arg)
{
    (void)arg;
    uint32_t tick = 0;
    while (s_run) {
        printf("[%s] Hello, World! (tick %lu)\n", APP_ID, (unsigned long)tick++);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    s_task = NULL;
    vTaskDelete(NULL);
}

/* ── Optional command handler. Reachable via:
 *      POST /api/apps/action
 *      {"action":"command","appId":"hello-world","command":"ping"}            */
static int on_command(const char *cmd, const char *payload, char *resp, size_t resp_max)
{
    (void)payload;
    if (strcmp(cmd, "ping") == 0) {
        snprintf(resp, resp_max, "{\"reply\":\"pong\"}");
        return 0;
    }
    snprintf(resp, resp_max, "{\"error\":\"unknown command\"}");
    return -1;
}

/* Fill in the manifest and register the app so it appears in the dashboard. */
static void register_manifest(void)
{
    memset(&s_manifest, 0, sizeof(s_manifest));

    strncpy(s_manifest.name,    APP_NAME, APP_MANIFEST_MAX_NAME_LEN - 1);
    strncpy(s_manifest.id,      APP_ID,   APP_MANIFEST_MAX_NAME_LEN - 1);
    strncpy(s_manifest.version, "1.0.0",  APP_MANIFEST_MAX_VERSION_LEN - 1);
    strncpy(s_manifest.icon_svg,
        "<svg viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\">"
        "<circle cx=\"12\" cy=\"12\" r=\"10\"/><path d=\"M8 14s1.5 2 4 2 4-2 4-2\"/>"
        "<line x1=\"9\" y1=\"9\" x2=\"9.01\" y2=\"9\"/><line x1=\"15\" y1=\"9\" x2=\"15.01\" y2=\"9\"/>"
        "</svg>",
        APP_MANIFEST_MAX_ICON_LEN - 1);

    s_manifest.html_content     = (char *)s_html;
    s_manifest.html_content_len = strlen(s_html);
    s_manifest.has_ui           = true;

    /* This app stores no config. To add config: set needs_config=true and point
     * default_config at a JSON string; the firmware persists it to NVS and hands
     * it to plugin_start(config_json). See README "Configuration". */
    s_manifest.needs_config     = false;

    s_manifest.on_command       = on_command;   /* on_start/on_stop/on_config_changed are optional */

    int ret = app_manifest_register(&s_manifest);
    printf("[%s] manifest %s\n", APP_ID, ret == 0 ? "registered" : "register FAILED");
}

/* ── Plugin entry points (the firmware resolves these by name on load) ──────── */

void plugin_start(const char *config_json)
{
    (void)config_json;   /* parse this when needs_config = true */
    printf("[%s] plugin_start\n", APP_ID);

    register_manifest();

    s_run = true;
    xTaskCreate(hello_task, "hello", 3072, NULL, 5, &s_task);

    s_manifest.is_running = true;
}

void plugin_stop(void)
{
    printf("[%s] plugin_stop\n", APP_ID);

    /* Tell the task to exit and wait for it to self-delete before returning, so
     * the firmware can safely unmap the .so. */
    s_run = false;
    for (int i = 0; i < 50 && s_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    s_manifest.is_running = false;
    app_manifest_unregister(APP_ID);
}
