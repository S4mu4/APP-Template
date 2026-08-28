/**
 * @file usb_api.h
 * @brief App-facing USB API (resolved from the base firmware symbol table).
 *
 * The base firmware owns the single TinyUSB composite device. Apps do NOT link
 * or init TinyUSB — they call these exported wrappers. HID/UAC behavior is
 * provided by the app registering handlers; the base firmware's TinyUSB class
 * callbacks delegate to them.
 *
 * A class must be enabled (NVS flag) for its API to work — usb_enable() sets the
 * flag and the change takes effect after a reboot (the USB descriptor is
 * assembled at boot from the flags).
 *
 * IMPORTANT: keep this file byte-identical between the base firmware
 * (main/include/usb_api.h) and the app SDK (components/app_api/include/usb_api.h)
 * — it is a binary ABI contract.
 */
#ifndef USB_API_H
#define USB_API_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── HID ──────────────────────────────────────────────────────────────────── */
typedef struct {
    /* Host issued GET_REPORT (control). Fill `buffer` (<= reqlen), return the
     * number of bytes; return 0 to STALL. */
    uint16_t (*get_report)(uint8_t report_id, uint8_t report_type,
                           uint8_t *buffer, uint16_t reqlen);
    /* Host issued SET_REPORT / sent data on the OUT endpoint (e.g. keyboard LED
     * state). */
    void     (*set_report)(uint8_t report_id, uint8_t report_type,
                           const uint8_t *buffer, uint16_t bufsize);
} usb_hid_handlers_t;

/* ── UAC (audio) ──────────────────────────────────────────────────────────── */
typedef struct {
    /* Device-as-microphone: host is ready for audio. Fill `buffer` with up to
     * `reqlen` bytes of PCM, return bytes written (0 = silence). */
    uint16_t (*tx_ready)(uint8_t *buffer, uint16_t reqlen);
    /* Device-as-speaker: host sent PCM audio. */
    void     (*rx_data)(const uint8_t *buffer, uint16_t bufsize);
} usb_uac_handlers_t;

/* ── Class enable + reboot ────────────────────────────────────────────────────
 * cls: "serial" | "eth" | "hid" | "uac". Sets the NVS flag. Returns 1 if a
 * reboot is required to apply (it always is for a descriptor change), 0 if the
 * flag was already set, <0 on bad argument. */
int  usb_enable(const char *cls);
/* Persist a restart request and reboot shortly after (lets the caller finish). */
void usb_request_reboot(void);

/* ── HID ops ──────────────────────────────────────────────────────────────────
 * Register the app's HID report descriptor + handlers in plugin_start. The USB
 * composite is assembled ONCE at boot and never hot-swapped, so this call also
 * OWNS enabling the HID class:
 *   - HID already live with this exact descriptor  -> returns 0 (proceed).
 *   - HID off, or a different descriptor            -> the base persists the
 *     descriptor, enables HID, and REBOOTS the whole ESP to apply. This call
 *     does NOT return in that case (usb_manager triggers the reboot itself).
 *   - HID can't be enabled (e.g. UAC/audio is on — they share a string slot)
 *                                                   -> returns <0; degrade.
 * In plugin_stop, call with report_desc=NULL / desc_len=0 to detach handlers —
 * that never changes the USB composite and never reboots. */
int  usb_hid_register(const uint8_t *report_desc, uint16_t desc_len,
                      const usb_hid_handlers_t *handlers);
bool usb_hid_ready(void);
int  usb_hid_send_report(uint8_t report_id, const void *data, uint16_t len);

/* ── UAC ops (no-ops unless the "uac" class is enabled) ───────────────────── */
int  usb_uac_register(const usb_uac_handlers_t *handlers);
bool usb_uac_ready(void);
int  usb_uac_write(const void *pcm, size_t bytes);

/* ── CDC serial ───────────────────────────────────────────────────────────────
 * Write to the single CDC-ACM port (shared with the ESP console). */
int  usb_cdc_write(const void *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* USB_API_H */
