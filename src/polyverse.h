#ifndef POLYVERSE_H_INCLUDED
#define POLYVERSE_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

/*
 * polyverse (anroleroux.co.za/polyverse): a device that has joined a network
 * registers with polyverse's pv-device API over HTTPS, shows the claim code it is
 * given, and from then on syncs every poll_seconds: it backs its graph up and
 * applies a config its owner sends it. PROTOCOL.md, "polyverse", describes it.
 *
 * Built in when POLYVERSE_URL is set (the Makefile's POLYVERSE_URL and
 * POLYVERSE_ENV). Core 0 runs it, from its main loop.
 */

// Once the network is up: announce the device on the LAN (mDNS, neograph-xxxx.local)
// and, if it joined a network, start talking to polyverse.
void polyverse_start(void);

// Take the device's polyverse settings from the stored config at once: on or off
// (DEV_OPT_NO_POLYVERSE), the sync period (FIELD_DEVICE_SYNC_PERIOD) and the name it
// reports (FIELD_DEVICE_NAME). Called at
// start, and when a browser changes them or saves a config.
void polyverse_settings(void);

// Core 0's main loop: make the next request when it is due, and act on an answer.
void polyverse_task(void);

// What it is doing, for the browser ("polyverse <status>" telemetry): "off",
// "offline", "disabled", "connecting", "unclaimed <code>", "claimed <name>" or "error <why>".
const char *polyverse_status(void);

// Called with a config packet (header included) polyverse sent and the device has
// just stored and run, so connected browsers can be sent it. main.c sets it.
extern void (*polyverse_on_config)(const uint8_t *packet, size_t len);

#endif
