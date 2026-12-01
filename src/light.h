#ifndef LIGHT_H_INCLUDED
#define LIGHT_H_INCLUDED

#include <stdbool.h>
#include <stdint.h>

#include "protocol.h"

/*
 * A light sensor (MSG_HW_LIGHT) as core 1 reads it: a phototransistor into a sense node
 * on an ADC pin, with load resistors switched in by GPIOs. This is its arithmetic, with
 * no hardware here, so the tests run it too: each range's load, auto-ranging, a reading
 * as a photocurrent, its LEDs' on and off scans for reflections, and an object's
 * direction. hwman.c switches the loads and reads the ADC; its LEDs are whatever its LED
 * outputs are wired to.
 * PROTOCOL.md, "Light sensors", describes it.
 */

// The phototransistor needs a few hundred mV across it, so a saturated one, in bright
// light on a high load, leaves the sense node at 2.9-3.1 V: a reading of about 3600-3850,
// never 4095. LIGHT_RAW_HIGH is well under that, about 2.4 V, leaving the transistor about
// 0.9 V, so it moves before it saturates, not after.
#define LIGHT_RAW_HIGH          3000    /* a reading above this is near the top: a less sensitive range */
#define LIGHT_RAW_LOW           200     /* below this, a more sensitive range, if the reading there ... */
#define LIGHT_RAW_TARGET        2400    /* ... would be under this: the gap keeps it from flapping */
#define LIGHT_NO_RANGE          0xFF

// The load range k puts on the sense node, in ohms: its own load in parallel with the
// always-on one (range 0 is the always-on load alone). 0 if it has no range k.
float light_load_ohms(const light_payload *l, uint8_t k);

// Its ranges, most sensitive (the highest load) first, into `order`. Returns how many.
uint8_t light_ranges(const light_payload *l, uint8_t order[LIGHT_RANGES]);

// The range it reads next, auto-ranging, after a reading of `raw` on range `k`: the next
// less sensitive one when `raw` is above LIGHT_RAW_HIGH; the next more sensitive one when
// `raw` is below LIGHT_RAW_LOW and would read under LIGHT_RAW_TARGET there; otherwise `k`.
// A range it doesn't have gives its most sensitive one.
uint8_t light_autorange(const light_payload *l, uint8_t k, uint16_t raw);

// The photocurrent a reading of `raw` (0 to ADC_RAW_FULL, 3.3 V) through `ohms` stands
// for, in µA: I = V / R.
float light_microamps(float raw, float ohms);

// The full scale of its output k, for an output that takes a fraction (a PWM): its
// background µA, the most its least sensitive range reads; a reflected µA (the object's,
// left or right), the most its reflection range reads; its direction, and its LEDs, 1.
float light_full(const light_payload *l, uint8_t k);

// Its LEDs: the object's, then the left and right ones, each a channel of reflections.
#define LIGHT_LED_OBJECT        0
#define LIGHT_LED_LEFT          1
#define LIGHT_LED_RIGHT         2
#define LIGHT_LEDS              3
#define LIGHT_DARK              0xFF    /* no LED lit */

// Readings in pairs: two readings an odd number of scans (10 ms) apart, added. Mains
// light and hum at 50 Hz is half a cycle on from one to the other, so it cancels in the
// pair; flicker at 100 Hz is a whole cycle on, at the same point each time, so the pairs
// are alike and it drops out of the difference of two.
typedef struct {
    bool half;              // it holds the first of a pair
    uint16_t first;
} light_pair;

// Take a reading. With the second of a pair, *sum is the two added, and it returns true.
bool light_pair_take(light_pair *p, uint16_t raw, uint32_t *sum);

// Reflections: one LED on for a phase of two scans, between phases with them all off, the
// LEDs in turn. Each scan reads the reflection range with the LEDs as the scan before set
// them (its outputs run after it, so they have been that way for about a scan); a phase's
// two readings make a pair (light_pair). A burst is an off pair, an on pair and the next
// off pair, which also starts the next burst: a burst every 4 scans.
typedef struct {
    uint8_t lit;            // the LED it lit for this phase, or LIGHT_DARK
    uint8_t next;           // the LED it lights next
    light_pair pair;        // this phase's readings
    bool have_off, have_on; // `off` holds a pair with them off; `on` one with `on_led` lit, after `off`
    uint8_t on_led;
    uint32_t off, on;
    int32_t sum[LIGHT_LEDS];    // 4 × each burst's reflection, since its last result
    uint8_t count[LIGHT_LEDS];
} light_reflect;

// Take this scan's reading on the reflection range, made with r->lit lit. The second of a
// phase ends it: an off pair after an off and an on pair ends that LED's burst, the on
// pair less the mean of the two off pairs. Once an LED has `bursts` of them, counts[led]
// is their mean, a reading's worth, in ADC counts, and its bit is set in the result.
// After a phase r->lit is the LED to light for the next: after an on phase none; after
// an off one the next of the first `leds` LEDs (1: the object's only; LIGHT_LEDS: the
// object's, left, right). The bursts of an LED past `leds` are dropped.
uint8_t light_reflect_take(light_reflect *r, uint16_t raw, uint8_t leds, uint8_t bursts, float counts[LIGHT_LEDS]);

// Its pace: from the start of one reflection reading to the next, `every` scans (0: one
// after another), resting in between with its LEDs off.
typedef struct {
    bool resting;
    uint32_t since;         // scans done since its reflection reading began
} light_pace;

// At the start of a scan: whether it measures reflections this scan, or rests.
bool light_pace_measure(light_pace *p, uint32_t every);

// After a scan it measured reflections in, `done` if its reading is in (its last LED's).
// Returns true if it now rests until the next is due (the caller puts its LEDs out with
// light_reflect_rest).
bool light_pace_rest(light_pace *p, uint32_t every, bool done);

// Rest between reflection readings: its LEDs off, and the next reading starts afresh, from
// an off reading and its first LED.
void light_reflect_rest(light_reflect *r);

// An object's direction from its left and right reflections, in µA: (right - left) /
// (right + left), -1 (left) to 1 (right), each taken as 0 if below 0. 0 if neither
// reaches `min_ua`: nothing there.
float light_direction(float left, float right, float min_ua);

#endif
