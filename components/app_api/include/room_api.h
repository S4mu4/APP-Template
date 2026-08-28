/**
 * @file room_api.h
 * @brief Rooms (board grouping) exposed by the base firmware to .so apps.
 *
 * IMPORTANT: this header is a binary ABI contract between the base firmware and
 * independently-built apps. Copies of this file live in each app's
 * components/app_api/include/ and MUST stay byte-identical. All functions are
 * exported to plugins via main/elf_customer_symbols.c.
 *
 * ── What a room is ──────────────────────────────────────────────────────────
 * A room is a plain string label ("Kitchen", "Living Room"). Each board owns its
 * own — stored in its own NVS, set over POST /api/config {"room": "..."}, the
 * same path that sets the device name. There is no room registry and no id
 * allocation anywhere in the fleet: two boards are in the same room iff their
 * room strings match exactly (case-sensitive). Empty means unassigned.
 *
 * Every board broadcasts its room on the mesh announce (~every 25 s) and caches
 * what it hears from the others. These calls read that local cache, so they:
 *   - work on a leader AND on a slave, identically;
 *   - never do network or flash I/O, never block on HTTP, and are safe to call
 *     from plugin_start or a worker task;
 *   - return only boards seen recently — a peer is aged out after ~90 s of
 *     silence, so a powered-off board disappears from the list.
 *
 * ── Intended use ────────────────────────────────────────────────────────────
 * Self-configuration against the surrounding hardware. A light app can find the
 * sensors in its own room and wire itself to them without the user hand-editing
 * a flow, e.g.:
 *
 *     app_room_peer_t peers[8];
 *     int n = app_room_peers(peers, 8);
 *     for (int i = 0; i < n; i++) {
 *         // peers[i].device_id is what the bus routes on; peers[i].ip is for
 *         // direct HTTP if the app needs it.
 *         app_request(APP_ID, peers[i].device_id, "describe", NULL, buf, sizeof buf);
 *     }
 *
 * Re-query periodically rather than caching the result: boards join, leave and
 * get reassigned at runtime, and nothing pushes you a change notification.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Room name buffer size, including the NUL (longest accepted name is 23). */
#define APP_ROOM_LEN     24
/** device_id buffer size, including the NUL. Matches the mesh id length. */
#define APP_ROOM_ID_LEN  40

/**
 * @brief One board that shares a room with this one.
 *
 * Field order is part of the ABI — append only, never reorder or resize.
 */
typedef struct {
    char     device_id[APP_ROOM_ID_LEN];  /**< stable id; what the bus routes on */
    char     ip[16];                       /**< current IPv4, dotted-quad         */
    char     room[APP_ROOM_LEN];           /**< the shared room name              */
    uint16_t port;                         /**< HTTP port, normally 80            */
    uint32_t age_ms;                       /**< ms since its last announce        */
} app_room_peer_t;

/**
 * @brief Get the room THIS board belongs to.
 *
 * @param out      buffer for the name; NUL-terminated on success
 * @param out_len  size of out (APP_ROOM_LEN is always enough)
 * @return name length (0 = unassigned), or <0 if out is NULL/too small.
 */
int app_room_get(char* out, size_t out_len);

/**
 * @brief List the other boards in THIS board's room.
 *
 * Excludes this board — the announce ingest filters out self, so a board never
 * appears in its own peer table. Returns 0 when this board is unassigned.
 *
 * @param out  caller array to fill
 * @param max  capacity of out
 * @return number written (0..max), or <0 on bad arguments.
 */
int app_room_peers(app_room_peer_t* out, int max);

/**
 * @brief List the boards in an arbitrary room, for cross-room coordination.
 *
 * @param room  exact room name; "" matches nothing and returns 0
 * @param out   caller array to fill
 * @param max   capacity of out
 * @return number written (0..max), or <0 on bad arguments.
 */
int app_room_peers_in(const char* room, app_room_peer_t* out, int max);

#ifdef __cplusplus
}
#endif
