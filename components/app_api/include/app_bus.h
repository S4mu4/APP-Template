/**
 * @file app_bus.h
 * @brief Inter-plugin message bus exposed by the base firmware to .so apps.
 *
 * IMPORTANT: this header is a binary ABI contract between the base firmware
 * and independently-built apps. Copies of this file live in each app's
 * components/app_api/include/ and MUST stay byte-identical. All functions are
 * exported to plugins via main/elf_customer_symbols.c.
 *
 * Plugins are separate .so images and cannot call each other directly; this
 * bus lets them pass data/commands. A plugin emits on a named OUTPUT port and
 * the base firmware routes the message to whatever INPUT ports the user wired
 * to it in the Flow editor — locally, or to another board over the mesh. The
 * emitter never names a concrete target; the flow graph decides.
 *
 * Everything fails soft: with no graph deployed, app_emit/app_request are
 * no-ops returning 0/negative, so an app binary always loads and runs.
 *
 * Threading: app_bus_cb_t fires on the bus dispatcher task — copy the data out
 * and return quickly; never block. Apps MUST detach their callback (register
 * NULL) in plugin_stop, or the firmware calls into unmapped code after dlclose.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Emit a message on one of this app's named output ports.
 *
 * Fire-and-forget, asynchronous, 1:N. The bus copies the payload and delivers
 * it to every destination the flow graph wired to (app_id, out_port) — local
 * plugins and/or other boards. The emitter never blocks.
 *
 * @param app_id    this app's own manifest id (the src of the routes)
 * @param out_port  this app's output port name (a flow component of type
 *                  OUTPUT/INPUT declared in the manifest)
 * @param payload   opaque bytes (may be NULL when len is 0); copied by the bus
 * @param len       payload length (cap ~1 KB; larger is dropped + logged)
 * @return number of destinations queued (>=0), or <0 on error.
 */
int app_emit(const char *app_id, const char *out_port,
             const void *payload, size_t len);

/**
 * @brief Send a command to another app and get a synchronous reply.
 *
 * 1:1 request/response. `target` is resolved through the flow first: if it
 * matches one of THIS app's output ports wired to exactly one destination, the
 * request is redirected there; otherwise `target` is treated as a literal
 * app id. The destination's on_command() produces the reply. Blocks the caller
 * until the reply arrives or times out (remote targets: ~5 s).
 *
 * @param app_id        this app's own manifest id (for flow redirect resolution)
 * @param target        an output-port name (flow-redirected) or a literal app id
 * @param command       command string passed to the target's on_command
 * @param payload       command payload (may be NULL)
 * @param response      caller buffer for the reply (may be NULL if response_max 0)
 * @param response_max  size of `response`
 * @return the target's on_command return value (>=0), or <0 on
 *         no-route / unreachable / timeout.
 */
int app_request(const char *app_id, const char *target, const char *command,
                const char *payload, char *response, size_t response_max);

/**
 * @brief Inbound message callback: one message routed to one of this app's
 *        input ports.
 *
 * @param src_app  the app that emitted it (its id)
 * @param in_port  which of THIS app's input ports received it
 * @param payload  opaque bytes, valid only during the call — copy it
 * @param len      payload length
 */
typedef void (*app_bus_cb_t)(const char *src_app, const char *in_port,
                             const void *payload, size_t len);

/**
 * @brief Register (or detach with NULL) this app's single inbound handler.
 *        The bus calls it for every message routed to any of the app's input
 *        ports. MUST be detached (register NULL) in plugin_stop.
 *
 * @param app_id  this app's own manifest id (the dst the routes resolve to)
 * @param cb      handler, or NULL to detach
 */
void app_bus_register(const char *app_id, app_bus_cb_t cb);

// ── Send options (Fabrix Phase 4) ───────────────────────────────────────────
//
// PURELY ADDITIVE. app_emit, app_request and app_bus_register above keep their
// exact signatures forever. An app is a separate ELF image that resolves those
// three symbols BY NAME at load time, with no type information on either side.
// Changing a parameter list would therefore not produce a link error — it would
// produce a plugin that loads successfully and then reads arguments nobody
// pushed. So the richer call is a NEW symbol, and in the firmware
//
//     app_emit(a, p, pl, n)   IS   app_emit_ex(a, p, pl, n, NULL)
//
// one body, one code path, so the plain and extended forms cannot drift apart.
//
// Nothing in these options names a destination, and nothing ever will. That is
// invariant #5: an app says WHAT it is sending and HOW it has to arrive; the
// flow graph the user drew says WHERE. Options describe the contract, never the
// target. It is also why the firmware exports no routing function to apps — an
// app that could name a board could route around the graph, and then the graph
// would no longer describe the system.

/**
 * @brief How hard the firmware works to make the message arrive.
 *
 * This says what the SENDER needs. It is NOT permission for a relay to discard
 * anything: APP_RELIABILITY_FIRE means "I will not wait for an acknowledgement",
 * not "this is unimportant". See the class mapping under app_emit_ex — FIRE at
 * normal priority still maps to a class annotated "never dropped", because a
 * command that vanishes is a light that does not turn on, and no amount of
 * fire-and-forget in the caller's head changes that.
 */
typedef enum {
    APP_RELIABILITY_FIRE   = 0,  /* no ack; returns as soon as the bus has it */
    APP_RELIABILITY_ACKED  = 1,  /* acknowledged, unordered — today's app_emit */
    APP_RELIABILITY_STRICT = 2,  /* acknowledged AND delivered in order */
} app_reliability_t;

/**
 * @brief Whether the payload is sealed as well as authenticated.
 *
 * Invariant #3: authentication is ALWAYS on and no value here can turn it off.
 * Encryption is the optional half, because encryption is the half that costs
 * something on a frame whose timing is its content.
 *
 * APP_ENCRYPT_DEFAULT resolves to ENCRYPTED, with exactly one exception: the
 * STREAM class is authenticated only. A stream is continuous, high rate and
 * worth nothing a few tens of milliseconds late; paying per-frame
 * confidentiality for samples whose envelope is already visible from their
 * timing is the one place the trade genuinely runs the other way. Commands,
 * events, telemetry and management traffic are all encrypted under DEFAULT.
 *
 * APP_ENCRYPT_OFF is a request, not an override. The seal a frame actually
 * receives comes from the route entry the leader pushed, which BOTH endpoints
 * hold (invariant #9, one table). A sender cannot unilaterally downgrade a
 * route the fleet provisioned as encrypted, because the receiver would simply
 * fail to open it — so asking for OFF on such a flow gets the route's answer,
 * not yours.
 */
typedef enum {
    APP_ENCRYPT_DEFAULT = 0,  /* encrypted, except STREAM (authenticated only) */
    APP_ENCRYPT_ON      = 1,
    APP_ENCRYPT_OFF     = 2,  /* authenticated only — never unauthenticated */
} app_encrypt_t;

/**
 * @brief Which carrier the message is allowed to take.
 *
 * The values mirror the firmware's internal transport preference one for one on
 * purpose: the firmware casts instead of translating, so there is no mapping
 * table that can rot.
 *
 * APP_TRANSPORT_MESH is a REFUSAL, not a preference. With no mesh path the
 * message is dropped and logged rather than quietly taking the HTTP fallback,
 * because a transport claim you cannot verify is worth nothing — the whole
 * reason the option exists is to make "this really went over the mesh"
 * provable. APP_TRANSPORT_IP is the mirror image: it does not attempt a Fabrix
 * send at all, so an app that needs the associated-STA path (a large blob, a
 * peer reachable only on IP) does not pay for a failed radio attempt first.
 */
typedef enum {
    APP_TRANSPORT_AUTO = 0,  /* mesh if a path exists, HTTP otherwise */
    APP_TRANSPORT_MESH = 1,  /* Fabrix only; no mesh path -> dropped */
    APP_TRANSPORT_IP   = 2,  /* HTTP only; the mesh is not attempted */
} app_transport_t;

/**
 * Priority, 0 (bulk) .. 7 (realtime). Three points on the scale have names
 * because three points on the scale change the decision the firmware makes;
 * everything between them is the same normal traffic.
 */
#define APP_PRIO_BULK           0
#define APP_PRIO_NORMAL         4
#define APP_PRIO_REALTIME       7
#define APP_PRIO_MAX            7

/** With FIRE, priority at or below this asks for droppable telemetry. */
#define APP_PRIO_BULK_MAX       1
/** With FIRE, priority at or above this asks for a never-delayed stream. */
#define APP_PRIO_REALTIME_MIN   6
/** With FIRE, a stated deadline at or below this is the same request as
 *  realtime priority, expressed in the unit the app actually knows: "delaying
 *  this destroys it". Set comfortably above the 20 ms the stream class asks of
 *  a path, so stating an honest deadline never accidentally selects a class the
 *  link cannot serve. */
#define APP_LATENCY_REALTIME_MS 50

/**
 * @brief The contract for one send: how it must arrive, not where.
 *
 * Eight bytes, no pointers, no allocation. It is copied into the bus queue and
 * travels with the message to the dispatcher, so the options that were true
 * when the app called are still the options in force when the frame is built —
 * a pointer would have dangled the moment the app's stack frame returned.
 *
 * FIELDS
 *   reliability      app_reliability_t.
 *   encrypt          app_encrypt_t.
 *   transport        app_transport_t.
 *   priority         0..7; see the APP_PRIO_* constants.
 *   timeout_ms       How long the firmware may spend getting this message out
 *                    of the door. 0 = the firmware's own default. Today it
 *                    bounds the HTTP fallback POST, which runs INLINE on the
 *                    single bus dispatcher task — so it is literally the
 *                    head-of-line blocking cost that one unreachable peer can
 *                    impose on every message queued behind it. Keep it small
 *                    unless you know exactly why you are not.
 *   max_latency_ms   The deadline past which this message is worthless rather
 *                    than merely late. 0 = no deadline stated. It is not a
 *                    promise the firmware will meet it; it is how an app says
 *                    that delaying, batching or queueing this frame destroys
 *                    the thing the frame exists to carry (invariant #7).
 *
 * WARNING — A ZEROED STRUCT IS NOT THE DEFAULT PROFILE.
 *
 *     app_send_opts_t o = {0};      // FIRE + priority 0 -> droppable telemetry
 *     app_emit_ex(app, port, p, n, &o);
 *
 * is an explicit request for the cheapest, most droppable delivery the bus
 * offers. That is a legitimate thing to ask for and it is exactly what those
 * two field values mean, so the firmware honours it rather than second-guessing
 * it. If what you wanted was "the same as app_emit", pass NULL or initialise
 * from APP_SEND_OPTS_DEFAULT. This is spelled out because it is the one way to
 * use this API and quietly get something other than what you meant.
 */
typedef struct {
    uint8_t  reliability;    // FIRE / ACKED / STRICT
    uint8_t  encrypt;        // DEFAULT / ON / OFF
    uint8_t  transport;      // AUTO / MESH / IP
    uint8_t  priority;       // 0 bulk .. 7 realtime
    uint16_t timeout_ms;
    uint16_t max_latency_ms;
} app_send_opts_t;

/** Exactly what a NULL opts pointer means, and exactly what app_emit has always
 *  done. Use it as an initialiser when you want the defaults in a struct:
 *
 *      app_send_opts_t o = APP_SEND_OPTS_DEFAULT;
 *      o.transport = APP_TRANSPORT_MESH;
 */
#define APP_SEND_OPTS_DEFAULT                                             \
    { APP_RELIABILITY_ACKED, APP_ENCRYPT_DEFAULT, APP_TRANSPORT_AUTO,     \
      APP_PRIO_NORMAL, 0, 0 }

/**
 * @brief Emit with an explicit delivery contract.
 *
 * Identical to app_emit in every respect except that the caller states how the
 * message must arrive. Same ports, same 1:N flow fan-out, same fail-soft
 * behaviour with no graph deployed, same payload cap (~1 KB), same non-blocking
 * return. `o == NULL` is APP_SEND_OPTS_DEFAULT, and app_emit is implemented as
 * this call with NULL.
 *
 * ── How the options become a traffic class ──────────────────────────────────
 *
 * The mesh does not carry these fields on the wire; it carries a traffic class,
 * and the class is what a relay's drop hint and the admission check act on. The
 * mapping is total and deterministic:
 *
 *   STRICT, any priority                  -> MGMT       reliable, ordered, unicast
 *   ACKED,  any priority                  -> CONTROL    reliable, unordered, unicast
 *   FIRE,   priority >= 6, or a stated
 *           deadline at or below 50 ms    -> STREAM     never delayed, drop newest
 *   FIRE,   priority <= 1                 -> TELEMETRY  unreliable, drop oldest
 *   FIRE,   anything else                 -> CONTROL    never dropped
 *
 * Four of the eight classes are deliberately NOT reachable from an app, and the
 * reasons are structural rather than cautious:
 *
 *   EVENT is a MULTICAST class. This bus fans a 1:N emit into N unicast sends,
 *   one per destination the graph names, so every send it makes is unicast by
 *   construction. Group routes are a leader push; when they exist, the mapping
 *   function in the firmware is the single place that changes.
 *
 *   BULK is unreachable by arithmetic: anything over 8 KB is forced onto HTTP
 *   before a class is chosen at all, and this call caps a payload at ~1 KB.
 *
 *   TIME is clock synchronisation. It is the canonical case of invariant #7 and
 *   it belongs to the firmware; an app that could emit it could move the
 *   fleet's time base, which is not an app-level decision.
 *
 *   ROUTING is never forwarded and belongs to the routing layer alone.
 *
 * @param app   this app's own manifest id (the src of the routes)
 * @param port  this app's output port name
 * @param p     opaque bytes (may be NULL when n is 0); copied by the bus
 * @param n     payload length (cap ~1 KB; larger is dropped + logged)
 * @param o     delivery contract, or NULL for APP_SEND_OPTS_DEFAULT
 * @return number of destinations queued (>=0), or <0 on error — including a
 *         malformed `o`. An out-of-range enum is rejected, never clamped: a
 *         garbage option struct is a bug in the app, and silently repairing it
 *         would hide the bug and deliver something nobody asked for.
 */
int app_emit_ex(const char *app, const char *port, const void *p, size_t n,
                const app_send_opts_t *o);

/**
 * @brief Send an acknowledged command out of a port. No response body.
 *
 * The middle ground the API was missing. app_emit is fire-and-forget and tells
 * you nothing about arrival; app_request blocks the caller for a full round
 * trip because it needs a reply. A command — "close the blind", "set the
 * scene" — needs neither: nobody is waiting to read an answer, but it must not
 * be the frame a relay drops under pressure.
 *
 * So this is exactly app_emit_ex with reliability raised to at least ACKED. A
 * FIRE in `o` is upgraded rather than rejected, because "unacknowledged
 * command" is a contradiction and this function exists precisely to say that
 * this message is not an emit. Everything else in `o` is honoured as passed.
 *
 * It does NOT block for the acknowledgement. Reliability lives at the queue,
 * not at the radio (invariant #8): blocking the calling app until a frame is
 * acknowledged would put a radio round trip inside a plugin callback, and the
 * ack that matters is the one the retransmission queue consumes, not one an app
 * spins on. The return value says the message was accepted for delivery under
 * an acknowledged contract — not that it has landed.
 *
 * Because it routes through the same ports and the same flow graph, it obeys
 * invariant #5 like everything else here: the command goes wherever the user
 * wired that port, and the app still never learns the destination.
 *
 * @param app   this app's own manifest id
 * @param port  this app's output port name
 * @param p     command payload (may be NULL when n is 0); copied by the bus
 * @param n     payload length (cap ~1 KB)
 * @param o     delivery contract, or NULL for APP_SEND_OPTS_DEFAULT
 * @return number of destinations queued (>=0), or <0 on error.
 */
int app_command(const char *app, const char *port, const void *p, size_t n,
                const app_send_opts_t *o);

#ifdef __cplusplus
}
#endif
