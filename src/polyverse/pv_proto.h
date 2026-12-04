#ifndef PV_PROTO_H_INCLUDED
#define PV_PROTO_H_INCLUDED

/*
 * The polyverse device API, as data: the JSON the device sends to pv-device and
 * reads back, the HTTP response around it, and graph files (PROTOCOL.md, "Graph
 * files") built from and turned back into config messages. No networking here, so
 * it is unit tested on the host (tests/test_pv_proto.c); src/polyverse.c does the
 * talking. PROTOCOL.md, "polyverse", describes the exchange.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol.h"

#define PV_GRAPH_FORMAT     "neograph-graph"
#define PV_GRAPH_VERSION    1

/* ── Writing text ─────────────────────────────────────────────────────────── */

// A text buffer that is always NUL-terminated; a write that doesn't fit sets
// overflow and is dropped, so the caller checks once at the end.
typedef struct {
    char *buf;
    size_t size;
    size_t len;
    bool overflow;
} pv_out;

void pv_out_init(pv_out *o, char *buf, size_t size);
void pv_puts(pv_out *o, const char *s);
void pv_putn(pv_out *o, const char *s, size_t n);
void pv_printf(pv_out *o, const char *fmt, ...);
// s (n bytes) as a JSON string, quotes included.
void pv_put_json_string(pv_out *o, const char *s, size_t n);

/* ── Requests ─────────────────────────────────────────────────────────────── */

// What the device says about itself with every call.
typedef struct {
    int env;                    // 0 staging, 1 production
    const char *board_id;       // upper-case hex
    const char *token;          // "" until registered
    const char *firmware;
    const char *lan_ip;         // "" if none
    const char *hostname;       // "" if none
    const char *device_name;    // the name it calls itself (its settings' device name); "" if none
} pv_identity;

// Start a request body: {"action":…, and the identity. The caller may add more
// members (each starting with ',') and then closes it with '}'.
void pv_request_begin(pv_out *o, const char *action, const pv_identity *id);

/* ── Graph files ──────────────────────────────────────────────────────────── */

// The UI's name for a node type (graph.js NODE_CLASSES), or NULL if it isn't one.
const char *pv_node_type(uint8_t type);

// A config's messages (a PKT_CONFIG payload) as a graph file: the config's name (if
// name is not NULL or ""), the graph's messages, each as lower-case hex, and its
// nodes, as the Graph view's Export writes them. The device's networking (B0-B3) is
// left out. Returns false if a message is cut short.
bool pv_graph_json(pv_out *o, const uint8_t *msgs, size_t len, const char *name);

// A graph file's messages, as bytes, into out: the graph a config from polyverse
// holds, checked as the Graph view's Import checks a file, its networking dropped.
// Returns the number of bytes, or -1 with *why saying what is wrong with it.
int pv_graph_messages(const char *file, const char *end, uint8_t *out, size_t size, const char **why);

// A config packet (header included) of the stored config's networking messages
// (B0-B3) followed by a graph's messages; graph NULL: the stored config's own. With
// a name (not NULL), the config's name (FIELD_DEVICE_CONFIG_NAME) becomes it: the
// stored one is dropped and, unless name is "" or device_id is -1, the device's
// (element device_id) is set to it. Returns the packet's length, or 0 if it doesn't
// fit size or the name is longer than CONFIG_NAME_MAX.
size_t pv_config_with_graph(const uint8_t *stored, size_t stored_len,
                            const uint8_t *graph, size_t graph_len,
                            const char *name, int device_id,
                            uint8_t *out, size_t size);

/* ── Reading JSON ─────────────────────────────────────────────────────────── */

// Past whitespace and one JSON value starting at p; NULL if it isn't one.
const char *pv_json_skip(const char *p, const char *end);
// The value of key in the object at obj ('{' after any whitespace); NULL if absent.
const char *pv_json_get(const char *obj, const char *end, const char *key);
// A string value, unescaped, into out (NUL-terminated). False if it isn't a
// string or doesn't fit; \u escapes outside ASCII become '?'.
bool pv_json_string(const char *v, const char *end, char *out, size_t size);
bool pv_json_int(const char *v, const char *end, long long *out);
bool pv_json_bool(const char *v, const char *end, bool *out);

/* ── Responses ────────────────────────────────────────────────────────────── */

// An HTTP/1.x response in buf: its status code, or -1 if it isn't a whole one. The
// body is found and, if it is chunked, joined in place; *body points into buf.
int pv_http_parse(char *buf, size_t len, char **body, size_t *body_len);

#define PV_TOKEN_MAX    80
#define PV_NAME_MAX     64
#define PV_CODE_MAX     16
#define PV_ERROR_MAX    96

// What pv-device answered (register or sync). Absent members keep these defaults:
// no token, unclaimed, no code, no config, poll_seconds 0.
typedef struct {
    char error[PV_ERROR_MAX];           // "" unless it answered { "error": … }
    char token[PV_TOKEN_MAX];           // a new device token: keep it
    bool claimed;
    char name[PV_NAME_MAX];
    char claim_code[PV_CODE_MAX];
    int poll_seconds;
    bool backed_up;
    char config_name[CONFIG_NAME_MAX + 1];  // the name the config it runs has in polyverse
    bool has_config_name;               // config_name was sent
    long long config_id;                // 0: no config queued
    const char *config;                 // the queued graph file, a JSON object in the body
    const char *config_end;
} pv_reply;

// Read a reply body. False if it isn't a JSON object.
bool pv_parse_reply(const char *body, size_t len, pv_reply *r);

#endif
