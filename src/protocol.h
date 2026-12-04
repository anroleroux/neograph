#ifndef PROTOCOL_H_INCLUDED
#define PROTOCOL_H_INCLUDED

/*
 * Protocol constants. PROTOCOL.md describes how they are used.
 *
 * The PKT_, MSG_, FIELD_, DEV_OPT_, DEV_SYNC_, NET_OPT_, NET_LEASE_, PWM_, SLIDER_, BUTTON_, VALUE_, PIN_, ADC_, GPI_,
 * KEYBOARD_, MOUSE_, CORE_, LOGIC_, COMPARE_, DELAY_, SCALE_, COUNTER_, STEPPER_, SERVO_, NEOPIXEL_, DS18B20_,
 * ENCODER_, ULTRASONIC_, LIGHT_, SINE_, CLOCK_ and SUB_ constants are mirrored in
 * ui/content/protocol.js; `make test` fails if the two disagree.
 * The FIFO_ constants and helpers are firmware-only (core 0 <-> core 1).
 */

#include <stdint.h>
#include <string.h>

/* ── Packets (UI <-> HW, one per WebSocket binary frame) ─────────────── */

#define PKT_HEADER_LEN          3       /* type (1), payload length (2, big endian) */

#define PKT_COMMAND             0x01    /* UI -> HW */
#define PKT_DATA_VALUE          0x02    /* reserved, not implemented */
#define PKT_CONFIG              0x0A    /* UI <-> HW, also the flash format */
#define PKT_UPDATE_CONFIG       0x0B    /* UI -> HW */
#define PKT_UPDATE_SECRET       0x0C    /* UI -> HW */
#define PKT_DEVICE_ID           0x0D    /* HW -> UI */

#define PKT_CONFIG_MAX          4096    /* largest 0A packet, header included: the flash config region */

/* ── Messages (the body of a packet) ──────────────────────────────────── */

#define MSG_HEADER_LEN          5       /* type (1), flags (1), element ID (2, BE), payload length (1) */

/* Message header byte 1, bit 0: each source reference in the payload is 3 bytes, the
   element ID then the index of its output (MSG_FLAG_OUTPUT). Without it, a reference
   is the 2-byte element ID, and means the element's output 0: messages saved before
   sources had several outputs. */
#define MSG_FLAG_OUTPUT         0x01

/* Message header byte 1, bit 1: a hardware input (core temperature, ADC, GPIO input, DS18B20,
   rotary encoder, clock, ultrasonic ranger, light sensor) or
   a logic element shows a tile in the Command view (MSG_FLAG_SHOWN). The device ignores it. */
#define MSG_FLAG_SHOWN          0x02

/* Message header byte 1, bit 2: a part of a block (MSG_FLAG_PART): logic the UI wrote
   for one copy of a block (MSG_SUB). The device runs it as any logic; the UI skips it
   when it restores the graph, and builds the block's parts again from its definition. */
#define MSG_FLAG_PART           0x04

/* Control element types (0x00-0x7F): bit 6 set = logic (below); otherwise bit 5 set =
   HW, bit 4 set = input. */
#define MSG_HW_BIT              0x20
#define MSG_INPUT_BIT           0x10

#define MSG_UI_GAUGE            0x00    /* reserved */
#define MSG_UI_INDICATOR        0x01    /* a light, drawn in the browser */
#define MSG_UI_GRAPH            0x02    /* a plot, drawn in the browser */
#define MSG_UI_BUTTON           0x10
#define MSG_UI_SWITCH           0x11    /* reserved */
#define MSG_UI_SLIDER           0x12
#define MSG_UI_SLIDER_2D        0x13    /* two outputs: X (0) and Y (1) */
#define MSG_UI_MULTI_SLIDER     0x14    /* reserved */
#define MSG_UI_DIAL             0x15    /* reserved */
#define MSG_UI_TIMER            0x16    /* reserved */
#define MSG_HW_LED              0x20
#define MSG_HW_GPO              0x21
#define MSG_HW_PWM              0x22
#define MSG_HW_KEYBOARD         0x23    /* a keystroke typed to the PC over USB */
#define MSG_HW_STEPPER          0x24    /* a stepper motor on four pins, through a ULN2003 */
#define MSG_HW_SERVO            0x25    /* a hobby servo, such as an SG90, on a PWM pin */
#define MSG_HW_NEOPIXEL         0x26    /* NeoPixels (WS2812): an array, circle or doughnut, showing a graphic */
#define MSG_HW_MOUSE            0x27    /* the USB mouse, driven by its pad in the Command view */
#define MSG_HW_CORE             0x30    /* the chip's temperature */
#define MSG_HW_GPI              0x31    /* a GPIO input pin */
#define MSG_HW_ADC              0x32    /* an analog input pin */
#define MSG_HW_DS18B20          0x33    /* a DS18B20 temperature sensor on a 1-Wire pin; two outputs */
#define MSG_HW_ENCODER          0x34    /* a rotary encoder and its push switch; two outputs */
#define MSG_HW_CLOCK            0x35    /* the device's clock, a time of day: hour, minute, second */
#define MSG_HW_ULTRASONIC       0x36    /* an ultrasonic ranger on one pin: a distance; two outputs */
#define MSG_HW_LIGHT            0x37    /* a phototransistor on an ADC pin with switched load resistors; eight outputs */

/* Logic element types (0x40-0x7F): run on the device. Each reads sources and is a
   source itself, with one output, 0: boolean, or floating for a scale, min, max or sine. A
   counter has two: done (0, boolean) and its count (1, floating). */
#define MSG_LOGIC_BIT           0x40
#define MSG_LOGIC_COMPARE       0x40    /* a floating input above or below a threshold */
#define MSG_LOGIC_AND           0x41    /* on while every input is on */
#define MSG_LOGIC_OR            0x42    /* on while any input is on */
#define MSG_LOGIC_NOT           0x43    /* on while its input is off */
#define MSG_LOGIC_DELAY         0x44    /* its input, after an on delay and an off delay */
#define MSG_LOGIC_SCALE         0x45    /* floating: its input mapped from one range onto another */
#define MSG_LOGIC_MIN           0x46    /* floating: the least of its inputs */
#define MSG_LOGIC_MAX           0x47    /* floating: the greatest of its inputs */
#define MSG_LOGIC_PULSE         0x48    /* on for a time after its input goes on */
#define MSG_LOGIC_BLINK         0x49    /* on and off in turn while its input is on */
#define MSG_LOGIC_TOGGLE        0x4A    /* turns over each time its input goes on */
#define MSG_LOGIC_LATCH         0x4B    /* on once set, off once reset; reset wins */
#define MSG_LOGIC_COUNTER       0x4C    /* counts its input going on, up to a preset; two outputs */
#define MSG_LOGIC_SINE          0x4D    /* floating: a sine wave, while its input is on */
#define MSG_LOGIC_LAST          0x4D    /* the last logic type: MSG_LOGIC_SINE */

/* Blocks (subroutines): a graph of logic defined once (MSG_SUB_DEF, MSG_SUB_PART) and
   placed any number of times (MSG_SUB). The device runs each copy's parts
   (MSG_FLAG_PART), not the block: it only looks a reference to a block's output up in
   the block's table. A block's payload: its definition's ID, the ID of its first part,
   its number of inputs and outputs, a source reference for each input, then for each
   output the source reference it stands for (SUB_PORTS_MAX of each at most). */
#define MSG_SUB                 0x60    /* a copy of a block */
#define MSG_SUB_INPUT           0x61    /* in a definition: an input, its type then its index */
#define MSG_SUB_OUTPUT          0x62    /* in a definition: an output, its source, type and index */
#define SUB_PORTS_MAX           8       /* inputs, and outputs, of a block */
#define SUB_TYPE_BOOL           0x00    /* a port's type: on/off */
#define SUB_TYPE_FLOAT          0x01    /* a port's type: a number */

/* Supporting and networking element types. */
#define MSG_STRING              0xA0    /* a node's label, keyed by node ID */
#define MSG_LAYOUT              0xA1    /* a node's position, keyed by node ID */
#define MSG_WIRE                0xA2    /* the shape of an output's wire, keyed by output ID */
#define MSG_SUB_DEF             0xA3    /* a block's definition: its name, keyed by definition ID */
#define MSG_SUB_PART            0xA4    /* one message of a block's definition, whole, keyed by definition ID */
#define MSG_ORDER               0xA5    /* a node's order number in the Command view, keyed by node ID */
#define MSG_DEVICE              0xB0
#define MSG_DEVICE_FIELD        0xB1
#define MSG_NETWORK             0xB2
#define MSG_NETWORK_FIELD       0xB3

/* Field IDs: the first payload byte of a 0xB0-0xB3 message. */
#define FIELD_DEVICE_DID        0x00
#define FIELD_DEVICE_NAME       0x01
#define FIELD_DEVICE_NETWORK    0x02
#define FIELD_DEVICE_OPTIONS    0x03    /* 1 byte, DEV_OPT_ bits; without it, 0 */
#define FIELD_DEVICE_SYNC_PERIOD 0x04   /* 2 bytes: seconds between polyverse syncs; 0 or without it, polyverse's */
#define FIELD_DEVICE_CONFIG_NAME 0x05   /* UTF-8, up to CONFIG_NAME_MAX bytes: the name of the config it runs */
#define FIELD_NETWORK_OPTIONS   0x00
#define FIELD_NETWORK_NAME      0x01
#define FIELD_NETWORK_SSID      0x02
#define FIELD_NETWORK_PASSWORD  0x03    /* secrets store only */
#define FIELD_NETWORK_AP_ADDRESS     0x04    /* access point: its IPv4 address, 4 bytes */
#define FIELD_NETWORK_STATIC_ADDRESS 0x05    /* joining: a fixed IPv4 address, 4 bytes */
#define FIELD_NETWORK_GATEWAY        0x06    /* joining with a fixed address: the gateway, 4 bytes */

/* Device options (FIELD_DEVICE_OPTIONS) bit 0: 0 = TCP holds a small frame back while an
   earlier one is unacknowledged (Nagle's algorithm), 1 = each frame is sent at once. */
#define DEV_OPT_NODELAY         0x01
/* Bit 1: 1 = polyverse off: the device doesn't register or sync. 0 (and without the field) = on. */
#define DEV_OPT_NO_POLYVERSE    0x02

/* The polyverse sync period a device takes (FIELD_DEVICE_SYNC_PERIOD), in seconds. */
#define DEV_SYNC_MIN_S          10
#define DEV_SYNC_MAX_S          65535

/* The longest config name (FIELD_DEVICE_CONFIG_NAME), in bytes. */
#define CONFIG_NAME_MAX         127

/* The longest device name, network name, SSID or password, in bytes (the device keeps
   each in 32 bytes, with its terminating NUL); a longer one is cut short. */
#define NET_TEXT_MAX            31

/* Network options (FIELD_NETWORK_OPTIONS) bit 0: 0 = start an access point, 1 = join a network. */
#define NET_OPT_JOIN            0x01

/* IPv4 address fields: 4 bytes, most significant first; 0.0.0.0 = not set. The access
   point's network is its address's /24, and its DHCP server leases the
   NET_LEASE_COUNT addresses from host NET_LEASE_FIRST, so the access point may not
   take one of those. */
#define NET_LEASE_FIRST         16
#define NET_LEASE_COUNT         8

/* Whether an address field's value is one the device uses: a unicast address that
   isn't loopback, the network (.0) or the broadcast (.255) of its /24. */
static inline int net_address_usable(const uint8_t a[4]) {
    return a[0] != 0 && a[0] != 127 && a[0] < 224 && a[3] != 0 && a[3] != 255;
}

/* Whether an access point may take an address: usable, and not one it leases. */
static inline int net_ap_address_usable(const uint8_t a[4]) {
    return net_address_usable(a) && (a[3] < NET_LEASE_FIRST || a[3] >= NET_LEASE_FIRST + NET_LEASE_COUNT);
}

/* Command values: one byte, a fraction of full scale, 0x00 = 0 to 0xFF = 1. */
#define VALUE_FULL              0xFF    /* 1: a pressed button, a slider at its end */
#define VALUE_HALF              0x80    /* on/off outputs (LED, GPO) are on from here up */

/* Slider (MSG_UI_SLIDER) payload byte 0, bit 0: 0 = horizontal, 1 = vertical. */
#define SLIDER_VERTICAL         0x01

/* 2D slider (MSG_UI_SLIDER_2D) payload byte 0, bit 0: 0 = it stays where it is let go,
   1 = it returns to the centre (VALUE_HALF on both outputs). Bits 1-2: how it returns.
   Byte 1: its return speed, 1-255 % of its range per second. Bytes 2-3: its home, X then
   Y as values (0 to VALUE_FULL): where it starts, and where it returns to. */
#define SLIDER_RETURN           0x01
#define SLIDER_EASE_MASK        0x06
#define SLIDER_EASE_IMMEDIATE   0x00    /* at once */
#define SLIDER_EASE_LINEAR      0x02    /* at a steady speed */
#define SLIDER_EASE_SIGMOID     0x04    /* speeding up, then slowing down (smoothstep) */

/* Button (MSG_UI_BUTTON) payload byte 0, bit 0: 0 = each click toggles it, 1 = it is on
   while held. A button without the byte is a toggle. */
#define BUTTON_MOMENTARY        0x01

/* GPIO pins a GPO or PWM may use, bit n = GPIO n: GPIO 0-22 and 26-28, the ones on
   the Pico 2 W's header. GPIO 23, 24, 25 and 29 drive the WiFi chip. */
#define PIN_USABLE_MASK         0x1C7FFFFF

/* ADC input (MSG_HW_ADC) payload byte 0: the channel, 0 to ADC_CHANNELS - 1, on GPIO
   ADC_PIN_FIRST + channel. ADC3, on GPIO 29, is the WiFi chip's clock on the Pico 2 W. */
#define ADC_CHANNELS            3
#define ADC_PIN_FIRST           26
#define ADC_RAW_FULL            4095    /* a 12-bit reading at the reference voltage, 3.3 V */

/* Core temperature (MSG_HW_CORE): on the device it drives outputs with its value from
   0 °C (0) to CORE_TEMP_FULL °C (VALUE_FULL), clamped. */
#define CORE_TEMP_FULL          100

/* DS18B20 temperature sensor (MSG_HW_DS18B20) payload byte 0: its GPIO pin, the 1-Wire
   data line (DQ), a usable one (pin_usable). Byte 1: options. Bits 0-1: its resolution,
   9 to 12 bits (DS18B20_RES_); bit 2 (DS18B20_PULLUP): the pin's internal pull-up on,
   for short wires without the 4.7 kΩ resistor. Two outputs: its temperature in °C (0,
   floating), and whether the sensor answers (1, boolean). On the device it drives outputs
   with its temperature from 0 °C (0) to DS18B20_FULL °C (VALUE_FULL), clamped, as the core
   temperature does. */
#define DS18B20_RES_MASK        0x03
#define DS18B20_RES_9           0x00    /* 0.5 °C steps, a reading every 94 ms */
#define DS18B20_RES_10          0x01    /* 0.25 °C, 188 ms */
#define DS18B20_RES_11          0x02    /* 0.125 °C, 375 ms */
#define DS18B20_RES_12          0x03    /* 0.0625 °C, 750 ms */
#define DS18B20_PULLUP          0x04
#define DS18B20_FULL            100     /* °C: its full scale, for an output that takes a fraction */

/* Rotary encoder (MSG_HW_ENCODER), such as a KY-040 or an EC11, payload: byte 0 the GPIO
   of its A (CLK) pin, byte 1 of its B (DT) pin, byte 2 of its push switch (SW), or
   ENCODER_NO_BUTTON; three usable pins that differ. Byte 3: options. Bits 0-1: the
   transitions of its two pins a click (ENCODER_DETENT_), bit 2 (ENCODER_REVERSE): it
   counts the other way, bit 3 (ENCODER_WRAP): past its ends it goes on from the other.
   Bytes 4-5: its steps, big endian, 1 to ENCODER_STEPS_MAX: its position goes from 0 to
   its steps (wrapping, to its steps - 1). Two outputs: its position, in clicks (0,
   floating; its full scale is its steps), and whether its switch is pressed (1,
   boolean). */
#define ENCODER_PAYLOAD_LEN     6
#define ENCODER_NO_BUTTON       0xFF
#define ENCODER_DETENT_MASK     0x03
#define ENCODER_DETENT_4        0x00    /* a whole cycle of its pins a click: most encoders, a KY-040 */
#define ENCODER_DETENT_2        0x01    /* half a cycle a click */
#define ENCODER_DETENT_1        0x02    /* each change of a pin; or an encoder without clicks */
#define ENCODER_REVERSE         0x04
#define ENCODER_WRAP            0x08
#define ENCODER_STEPS_MAX       1000

/* Ultrasonic ranger (MSG_HW_ULTRASONIC), such as Seeed's Grove Ultrasonic Ranger, whose
   trigger and echo share one pin, payload: byte 0 the GPIO of its signal pin (SIG), a
   usable one (pin_usable). Bytes 1-2: its range in cm, big endian, ULTRASONIC_RANGE_MIN
   to ULTRASONIC_RANGE_MAX: as far as it looks. Two outputs: the distance to the nearest
   thing in cm (0, floating; its full scale is its range, which it reads with nothing
   nearer), and echo (1, boolean): on while something is within its range. */
#define ULTRASONIC_PAYLOAD_LEN  3
#define ULTRASONIC_RANGE_MIN    10      /* cm */
#define ULTRASONIC_RANGE_MAX    400     /* cm: as far as the ranger hears */

/* Light sensor (MSG_HW_LIGHT): a phototransistor, such as a BPT-BP0334, from 3.3 V to a
   sense node on an ADC pin, with load resistors from the sense node: one to GND that is
   always on (or none), and up to LIGHT_LOADS more, each to a GPIO the device drives low to
   switch it in and lets go (high impedance) to switch it out. A range is the load the
   photocurrent flows through: range 0 the always-on load alone, range k (1 to LIGHT_LOADS)
   load k in parallel with it. It reads its background light; with LIGHT_REFLECT it also
   detects an object, by the light it sends back from an LED it turns on and off through
   its LED output, two scans on and two off: each pair of readings with the LED on less the
   mean of the pairs with it off on either side, the pairs cancelling 50 Hz. With LIGHT_DIRECTION too, while the object's
   reflection is at least its minimum, it also lights a left and a right LED in turn, and
   gives the object's direction. Payload, LIGHT_PAYLOAD_LEN bytes:
     byte 0       the ADC channel of the sense node, 0 to ADC_CHANNELS - 1
     byte 1       options: LIGHT_AUTO (it picks its range), LIGHT_REFLECT (object
                  detection), LIGHT_DIRECTION (directional detection; only with LIGHT_REFLECT)
     byte 2       its range, without LIGHT_AUTO
     byte 3       the range it measures reflections on
     bytes 4-6    the GPIO of loads 1 to 3, or LIGHT_NO_PIN
     bytes 7-22   the always-on load, then loads 1 to 3, in ohms, 32-bit big endian each,
                  LIGHT_OHMS_MIN to LIGHT_OHMS_MAX; 0 for none (a load without a pin)
     bytes 23-24  µs it waits after switching range, up to LIGHT_SETTLE_MAX_US
     byte 25      ADC reads averaged into a reading, 1 to LIGHT_SAMPLES_MAX
     byte 26      LED bursts (on for a scan, between two scans off) averaged into a
                  reflection, 1 to LIGHT_BURSTS_MAX
     bytes 27-30  its minimum reflection in µA, a 32-bit big-endian float, finite and 0
                  or more: an object reflecting less is not there
     bytes 31-32  ms from the start of one reflection reading to the next, big endian, up
                  to LIGHT_EVERY_MAX_MS; its LEDs stay off in between. 0: one after another
   The pins (its ADC pin's included) differ, its range and reflection range have their
   load, and it has at least one range. Its outputs (LIGHT_OUT_): its background light, in
   µA, read with its LEDs off; the object's reflected light in µA; the left and the right
   LED's reflected light in µA; the object's direction, -1 (left) to 1 (right), 0 with no
   object; all floating. Then its LED, left LED and right LED, boolean: each on for the
   scans it reads with that LED on. Two more signals, not outputs (nothing can be wired
   to them), are for its Command view tile: its last background reading, 0 to
   ADC_RAW_FULL (LIGHT_SIG_RAW), and the load it was read through, in kΩ (LIGHT_SIG_LOAD). */
#define LIGHT_PAYLOAD_LEN       33
#define LIGHT_AUTO              0x01
#define LIGHT_REFLECT           0x02
#define LIGHT_DIRECTION         0x04
#define LIGHT_NO_PIN            0xFF
#define LIGHT_LOADS             3       /* switched loads */
#define LIGHT_RANGES            4       /* the always-on load alone, then each switched one */
#define LIGHT_OUT_BACKGROUND    0
#define LIGHT_OUT_REFLECTED     1
#define LIGHT_OUT_LEFT          2
#define LIGHT_OUT_RIGHT         3
#define LIGHT_OUT_DIRECTION     4
#define LIGHT_OUT_LED           5       /* the first boolean output */
#define LIGHT_OUT_LED_LEFT      6
#define LIGHT_OUT_LED_RIGHT     7
#define LIGHT_OUTPUTS           8
#define LIGHT_SIG_RAW           8       /* signals past its outputs, for its tile */
#define LIGHT_SIG_LOAD          9
#define LIGHT_SIGNALS           10
#define LIGHT_OHMS_MIN          10
#define LIGHT_OHMS_MAX          100000000
#define LIGHT_SETTLE_MAX_US     3000
#define LIGHT_SAMPLES_MAX       64
#define LIGHT_BURSTS_MAX        50
#define LIGHT_EVERY_MAX_MS      60000

/* Clock (MSG_HW_CLOCK): the device has one clock, a time of day, which every clock node
   reads. Three outputs, each a whole number: its hour (0, 0 to 23), its minute (1) and its
   second (2), 0 to 59; on the device they drive outputs from 0 to CLOCK_HOURS,
   CLOCK_MINUTES and CLOCK_SECONDS. Its payload, CLOCK_PAYLOAD_LEN bytes (or none, saved
   before it had settings: internet time off, UTC): byte 0 options, CLOCK_SYNC: set the
   clock from an internet time server; bytes 1-2 its time zone, minutes ahead of UTC, a
   signed 16-bit big-endian number from CLOCK_ZONE_MIN to CLOCK_ZONE_MAX, a multiple of
   CLOCK_ZONE_STEP. The first clock in a config sets the device's. A command (PKT_COMMAND)
   from a clock sets the clock: CLOCK_SET_LEN bytes, the hour, minute and second, now. */
#define CLOCK_HOURS             24
#define CLOCK_MINUTES           60
#define CLOCK_SECONDS           60
#define CLOCK_SET_LEN           3
#define CLOCK_PAYLOAD_LEN       3
#define CLOCK_SYNC              0x01    /* options bit 0: internet time */
#define CLOCK_ZONE_MIN          (-720)  /* UTC-12 */
#define CLOCK_ZONE_MAX          840     /* UTC+14 */
#define CLOCK_ZONE_STEP         15      /* minutes: zones such as UTC+5:45 */

/* Logic elements. A compare (MSG_LOGIC_COMPARE): a source reference, then its condition
   (COMPARE_ABOVE or COMPARE_BELOW), its threshold and its hysteresis, each a 32-bit
   float, big endian. An AND or OR: 1 to LOGIC_INPUTS_MAX source references. A NOT: one.
   A delay (MSG_LOGIC_DELAY): a source reference, then its on delay and its off delay,
   each a 32-bit big-endian number of milliseconds, 0 to DELAY_MAX_MS.
   A scale (MSG_LOGIC_SCALE): a source reference, its options (SCALE_CLAMP), then four
   32-bit big-endian floats: the input's from and to, the output's from and to.
   A min or max: 1 to LOGIC_INPUTS_MAX source references. A pulse: a source reference,
   then its time on, 1 to DELAY_MAX_MS. A blink: a source reference (0: it always
   blinks), then its time on and time off, each 1 to DELAY_MAX_MS. A toggle: a source
   reference. A latch: its set source reference, then its reset one. A counter: its
   count source reference, its reset one, then its preset, a 32-bit big-endian number,
   1 to COUNTER_MAX. A sine (MSG_LOGIC_SINE): a source reference (0: it always runs),
   then its period, a 32-bit big-endian number of milliseconds, SINE_PERIOD_MIN_MS to
   DELAY_MAX_MS, then its amplitude, its offset and its phase in degrees, each a finite
   32-bit big-endian float; one saved without its phase has phase 0. */
#define COMPARE_ABOVE           0x00    /* on above the threshold; off below it less the hysteresis */
#define COMPARE_BELOW           0x01    /* on below the threshold; off above it plus the hysteresis */
#define LOGIC_INPUTS_MAX        4
#define DELAY_MAX_MS            86400000    /* a day */
#define SCALE_CLAMP             0x01    /* options bit 0: keep the output within its range */
#define COUNTER_MAX             1000000 /* the highest preset */
#define SINE_PERIOD_MIN_MS      20      /* a sine's shortest period: two scans */

/* GPIO input (MSG_HW_GPI) payload byte 0: the GPIO pin, a usable one (pin_usable). Byte 1:
   options. Bits 0-1: the pin's pull (GPI_PULL_). Bit 2 (GPI_INVERT): 0 = on while the pin
   is high, 1 = on while it is low. */
#define GPI_PULL_MASK           0x03
#define GPI_PULL_NONE           0x00
#define GPI_PULL_UP             0x01
#define GPI_PULL_DOWN           0x02
#define GPI_INVERT              0x04

/* USB keyboard (MSG_HW_KEYBOARD) payload byte 2: what it types each time its input goes on. */
#define KEYBOARD_COMBO          0x00    /* one key with modifiers: byte 3 the HID modifier bits, byte 4 the HID key */
#define KEYBOARD_TEXT           0x01    /* text: bytes 3… printable ASCII, \t or \n, typed on a US layout */
#define KEYBOARD_TEXT_MAX       64      /* characters in a text keystroke */

/* USB mouse (MSG_HW_MOUSE). Its config payload is its pad's settings, for the UI (the
   device ignores it): options (MOUSE_ bits below); pointer speed, MOUSE_SPEED_MIN to
   MOUSE_SPEED_MAX tenths of a count per pixel dragged; scroll step, MOUSE_STEP_MIN to
   255 pixels a wheel click; the preset in use, from 0; its presets, 1 to
   MOUSE_PRESETS_MAX; then each preset: its name's length, 1 to MOUSE_NAME_MAX, its
   name (UTF-8), and MOUSE_GESTURES gestures, in MOUSE_GESTURE_ order, each 3 bytes:
   the keyboard modifiers it holds (HID bits, MOUSE_MODIFIERS), the mouse buttons it
   holds (MOUSE_BUTTONS) and what it does (MOUSE_ACT_). One of MOUSE_LEGACY_LEN bytes,
   saved before presets, is options, speed and step, then one preset's gestures, unnamed. */
#define MOUSE_TAP_CLICK         0x01    /* options bit 0: a one-finger tap on the pad clicks */
#define MOUSE_SCROLL_REVERSE    0x02    /* options bit 1: scrolling follows the finger, as on a phone */
#define MOUSE_HIDE_NAME         0x04    /* options bits 2-6: what its tile leaves out: its name, */
#define MOUSE_HIDE_VSTRIP       0x08    /*   the vertical scroll strip, */
#define MOUSE_HIDE_HSTRIP       0x10    /*   the horizontal one, */
#define MOUSE_HIDE_BUTTONS      0x20    /*   the buttons, */
#define MOUSE_HIDE_PRESETS      0x40    /*   the presets' buttons */
#define MOUSE_NO_THREE          0x80    /* options bit 7: the pad takes no third finger */
#define MOUSE_SPEED_MIN         1
#define MOUSE_SPEED_MAX         100
#define MOUSE_STEP_MIN          4
#define MOUSE_PRESETS_MAX       8
#define MOUSE_NAME_MAX          12      /* bytes */
#define MOUSE_LEGACY_LEN        18
#define MOUSE_GESTURES          5
#define MOUSE_GESTURE_DRAG2     0       /* two fingers dragged */
#define MOUSE_GESTURE_DRAG3     1       /* three fingers dragged */
#define MOUSE_GESTURE_PINCH     2       /* two fingers spread or pinched */
#define MOUSE_GESTURE_TAP2      3       /* a two-finger tap */
#define MOUSE_GESTURE_TAP3      4       /* a three-finger tap */
#define MOUSE_ACT_NONE          0
#define MOUSE_ACT_MOVE          1       /* a drag or pinch moves the pointer, holding its modifiers and buttons */
#define MOUSE_ACT_SCROLL        2       /* a drag or pinch turns the wheels, holding its modifiers */
#define MOUSE_ACT_CLICK         3       /* a tap clicks its buttons, holding its modifiers */
#define MOUSE_MODIFIERS         0x0F    /* left Ctrl, Shift, Alt and Win (GUI) */
#define MOUSE_BUTTONS           0x07    /* left 1, right 2, middle 4, as HID numbers them */

/* A USB mouse's command (PKT_COMMAND), MOUSE_REPORT_LEN bytes: the mouse buttons held
   (MOUSE_BUTTONS); the keyboard modifiers held (MOUSE_MODIFIERS); the pointer's move in
   counts, X (right) then Y (down), each a signed 16-bit BE number; then the wheel's
   clicks (up) and the horizontal wheel's (right), each a signed byte. Moves and clicks
   add up; what is held holds until the next command, or MOUSE_HOLD_MS without one. */
#define MOUSE_REPORT_LEN        8
#define MOUSE_HOLD_MS           1000
#define MOUSE_KEEPALIVE_MS      300     /* the UI repeats a command this often while anything is held */

/* PWM output (MSG_HW_PWM) payload limits and options. */
#define PWM_FREQ_MIN            10      /* Hz; the slowest the PWM counter can run at 150 MHz is ~9 Hz */
#define PWM_DUTY_MAX            100     /* duty cycle in percent */
#define PWM_DUTY_INPUT          0x01    /* options bit 0: 0 = constant duty, 1 = duty from its input, min to max */
#define PWM_FREQ_INPUT          0x02    /* options bit 1: 0 = constant frequency, 1 = frequency from its input, min to max */
#define PWM_FREQ_LOG            0x04    /* options bit 2: a frequency from its input goes from min to max 0 = linearly, 1 = logarithmically */

/* Stepper (MSG_HW_STEPPER) payload options and limits. Bits 0-1 of the options: how
   its coils are driven. Wave: one coil at a time, 4 steps a cycle, the least current.
   Full: two at a time, 4 steps a cycle, the most torque. Half: one then two in turn,
   8 steps a cycle, twice the steps of a revolution and the smoothest. */
#define STEPPER_DRIVE_MASK      0x03
#define STEPPER_WAVE            0x00
#define STEPPER_FULL            0x01
#define STEPPER_HALF            0x02
#define STEPPER_SPEED           0x04    /* options bit 2: 0 = its input sets where it is, in revolutions; 1 = how fast it turns, in RPM */
#define STEPPER_REVERSE         0x08    /* options bit 3: turn the other way */
#define STEPPER_RELEASE         0x10    /* options bit 4: 0 = hold its coils on when it stops; 1 = turn them off */
#define STEPPER_PINS            4       /* IN1 to IN4 of the ULN2003 */
#define STEPPER_STEPS_MIN       4       /* full steps per revolution, at least: one cycle of the coils */
#define STEPPER_RPM_MAX         300     /* the highest top speed, revolutions per minute */
#define STEPPER_RATE_MAX        2000    /* steps per second core 1 steps at most, whatever the top speed */

/* Servo (MSG_HW_SERVO) payload limits. It runs its pin's PWM slice at SERVO_FREQ, so it
   takes the slice as a PWM does; its pulse goes from its pulse at 0° to its pulse at
   SERVO_ANGLE_MAX°. */
#define SERVO_FREQ              50      /* Hz: a 20 ms frame */
#define SERVO_ANGLE_MAX         180     /* degrees */
#define SERVO_PULSE_MIN         100     /* µs, the shortest pulse it may be set to */
#define SERVO_PULSE_MAX         3000    /* µs, the longest */
#define SERVO_SPEED_MAX         3600    /* °/s, the highest speed limit; 0 = none */

/* NeoPixel (MSG_HW_NEOPIXEL) payload. A chain of WS2812 LEDs on one pin, laid out as
   an array (rows of columns), a circle (rings, one inside the other) or a doughnut (one
   ring); its graphic draws its input on them, while its on/off input is on (or not
   wired). Its data line in, a reference to another NeoPixel node (output 0, its data
   line out), chains them: it draws over what that one drew, and only the last of a
   chain, whose data line out goes nowhere, drives its pin. PROTOCOL.md, "NeoPixels",
   has the bytes. */
#define NEOPIXEL_ARRAY          0x00    /* layout: rows × columns; LED 0 at the top left, along the top row */
#define NEOPIXEL_CIRCLE         0x01    /* layout: 1 to NEOPIXEL_RINGS_MAX rings, in the order they are wired */
#define NEOPIXEL_DOUGHNUT       0x02    /* layout: one ring of LEDs */
#define NEOPIXEL_ZIGZAG         0x01    /* options bit 0, an array: every other row runs back, right to left */
#define NEOPIXEL_RINGS_MAX      8       /* a circle's rings */
#define NEOPIXEL_LEDS_MAX       256     /* LEDs on one node */
#define NEOPIXEL_GFX_BAR        0x00    /* graphic: a bar level indicator */
#define NEOPIXEL_GFX_POINT      0x01    /* graphic: one LED, moving from a start to an end as its input goes 0 to 1 */
#define NEOPIXEL_GFX_PATCH      0x02    /* graphic: every LED from a start to an end, lit; its input may set its colour */
#define NEOPIXEL_GFX_REVERSE    0x01    /* graphic options bit 0: it runs the other way */
#define NEOPIXEL_GFX_COLOUR_INPUT 0x02  /* graphic options bit 1: its colour goes from a colour at 0 to one at 1 with its input */
#define NEOPIXEL_BAR_LEN        6       /* a bar's settings: along, position, options, then its colour */
#define NEOPIXEL_POINT_LEN      8       /* a point's settings: its start and end, options, then its colour */
#define NEOPIXEL_PATCH_LEN      8       /* a patch's settings: its start and end corners, options, then its colour */
#define NEOPIXEL_COLOUR_LEN     3       /* red, green, blue; a second colour with NEOPIXEL_GFX_COLOUR_INPUT */
#define NEOPIXEL_BAR_ROW        0x00    /* a bar along an array's row; around a circle's ring; around a doughnut */
#define NEOPIXEL_BAR_COLUMN     0x01    /* a bar up an array's column; across a circle's rings, from the centre out */

static inline int pin_usable(uint8_t pin) { return pin < 32 && (PIN_USABLE_MASK >> pin & 1); }

/* Read a clock's payload: its options (CLOCK_SYNC) and its time zone, minutes ahead of
   UTC. Returns 0 if it is not one the device runs; none is internet time off, UTC. */
static inline int clock_payload_read(const uint8_t *pay, uint8_t len, uint8_t *options, int16_t *zone) {
    *options = 0;
    *zone = 0;
    if (len == 0) return 1;
    if (len != CLOCK_PAYLOAD_LEN || (pay[0] & ~CLOCK_SYNC)) return 0;
    int16_t z = (int16_t)(uint16_t)(pay[1] << 8 | pay[2]);
    if (z < CLOCK_ZONE_MIN || z > CLOCK_ZONE_MAX || z % CLOCK_ZONE_STEP) return 0;
    *options = pay[0];
    *zone = z;
    return 1;
}

/* Whether a rotary encoder payload is one the device runs: its length, its A and B on
   usable pins, its switch on one or ENCODER_NO_BUTTON, the three apart, known options
   and transitions a click, and 1 to ENCODER_STEPS_MAX steps. */
static inline int encoder_payload_valid(const uint8_t *pay, uint8_t len) {
    if (len != ENCODER_PAYLOAD_LEN || !pin_usable(pay[0]) || !pin_usable(pay[1]) || pay[0] == pay[1]) return 0;
    if (pay[2] != ENCODER_NO_BUTTON && (!pin_usable(pay[2]) || pay[2] == pay[0] || pay[2] == pay[1])) return 0;
    if (pay[3] & ~(ENCODER_DETENT_MASK | ENCODER_REVERSE | ENCODER_WRAP)) return 0;
    if ((pay[3] & ENCODER_DETENT_MASK) > ENCODER_DETENT_1) return 0;
    uint16_t steps = (uint16_t)(pay[4] << 8 | pay[5]);
    return steps >= 1 && steps <= ENCODER_STEPS_MAX;
}

/* Whether an ultrasonic ranger's payload is one the device runs: its length, a usable
   pin, and a range from ULTRASONIC_RANGE_MIN to ULTRASONIC_RANGE_MAX. */
static inline int ultrasonic_payload_valid(const uint8_t *pay, uint8_t len) {
    if (len != ULTRASONIC_PAYLOAD_LEN || !pin_usable(pay[0])) return 0;
    uint16_t range = (uint16_t)(pay[1] << 8 | pay[2]);
    return range >= ULTRASONIC_RANGE_MIN && range <= ULTRASONIC_RANGE_MAX;
}

/* A light sensor's settings (MSG_HW_LIGHT), as light_payload_read reads them. Range k
   switches in pins[k] (pins[0], the always-on load's, is LIGHT_NO_PIN). */
typedef struct {
    uint8_t channel;                        /* the ADC channel of the sense node */
    uint8_t options;                        /* LIGHT_AUTO, LIGHT_REFLECT, LIGHT_DIRECTION */
    uint8_t range;                          /* without LIGHT_AUTO */
    uint8_t reflect_range;
    uint8_t pins[LIGHT_RANGES];             /* each range's GPIO; LIGHT_NO_PIN for none */
    uint32_t ohms[LIGHT_RANGES];            /* each range's own load; 0 for none */
    uint16_t settle_us;
    uint8_t samples, bursts;
    float min_ua;                           /* the least reflection that is an object, µA */
    uint16_t every_ms;                      /* from one reflection reading's start to the next's; 0: at once */
} light_payload;

static inline uint32_t light_u32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Whether a light sensor has range k: its always-on load (0), or load k's pin (1 to 3). */
static inline int light_has_range(const light_payload *l, uint8_t k) {
    return k < LIGHT_RANGES && (k == 0 ? l->ohms[0] != 0 : l->pins[k] != LIGHT_NO_PIN);
}

/* Read a light sensor's payload (see MSG_HW_LIGHT). Returns 0 if it is not one the
   device runs. */
static inline int light_payload_read(const uint8_t *pay, uint8_t len, light_payload *out) {
    if (len != LIGHT_PAYLOAD_LEN) return 0;
    memset(out, 0, sizeof *out);
    out->channel = pay[0];
    out->options = pay[1];
    out->range = pay[2];
    out->reflect_range = pay[3];
    out->pins[0] = LIGHT_NO_PIN;
    for (uint8_t k = 0; k < LIGHT_RANGES; k++) {
        if (k) out->pins[k] = pay[3 + k];
        out->ohms[k] = light_u32(pay + 7 + 4 * k);
    }
    out->settle_us = (uint16_t)(pay[23] << 8 | pay[24]);
    out->samples = pay[25];
    out->bursts = pay[26];
    uint32_t min = light_u32(pay + 27);
    memcpy(&out->min_ua, &min, sizeof out->min_ua);
    out->every_ms = (uint16_t)(pay[31] << 8 | pay[32]);

    if (out->channel >= ADC_CHANNELS || (out->options & ~(LIGHT_AUTO | LIGHT_REFLECT | LIGHT_DIRECTION))) return 0;
    if ((out->options & LIGHT_DIRECTION) && !(out->options & LIGHT_REFLECT)) return 0;
    if ((min & 0x7F800000u) == 0x7F800000u || !(out->min_ua >= 0)) return 0;     /* not finite, or below 0 */
    uint32_t pins = 1u << (ADC_PIN_FIRST + out->channel);
    uint8_t ranges = 0;
    for (uint8_t k = 0; k < LIGHT_RANGES; k++) {
        uint8_t pin = out->pins[k];
        if (k && pin != LIGHT_NO_PIN) {
            if (!pin_usable(pin) || (pins >> pin & 1)) return 0;
            pins |= 1u << pin;
        }
        uint32_t ohms = out->ohms[k];
        int fitted = k ? pin != LIGHT_NO_PIN : ohms != 0;
        if (fitted ? ohms < LIGHT_OHMS_MIN || ohms > LIGHT_OHMS_MAX : ohms != 0) return 0;
        ranges += (uint8_t)fitted;
    }
    if (!ranges) return 0;
    if (out->range >= LIGHT_RANGES || out->reflect_range >= LIGHT_RANGES) return 0;
    if (!(out->options & LIGHT_AUTO) && !light_has_range(out, out->range)) return 0;
    if ((out->options & LIGHT_REFLECT) && !light_has_range(out, out->reflect_range)) return 0;
    return out->settle_us <= LIGHT_SETTLE_MAX_US && out->samples >= 1 && out->samples <= LIGHT_SAMPLES_MAX
        && out->bursts >= 1 && out->bursts <= LIGHT_BURSTS_MAX && out->every_ms <= LIGHT_EVERY_MAX_MS;
}

/* A 3-byte source reference's output byte, bit 7: the wire is a feedback wire, which
   closes a loop. Logic reads it as the last scan left it. Bits 0-6 are the output. */
#define MSG_REF_FEEDBACK        0x80

/* A source reference: an output of a source element. ID 0 is "not connected". */
typedef struct {
    uint16_t id;
    uint8_t output;
    uint8_t feedback;   /* MSG_REF_FEEDBACK was set: a feedback wire */
} msg_ref;

/* The length of a source reference in a message with these header flags. */
static inline uint8_t msg_ref_len(uint8_t flags) { return flags & MSG_FLAG_OUTPUT ? 3 : 2; }

/* The source reference at p, in a message with these header flags. */
static inline msg_ref msg_ref_at(const uint8_t *p, uint8_t flags) {
    msg_ref ref = { (uint16_t)(p[0] << 8 | p[1]), 0, 0 };
    if (flags & MSG_FLAG_OUTPUT) {
        ref.output = p[2] & ~MSG_REF_FEEDBACK;
        ref.feedback = !!(p[2] & MSG_REF_FEEDBACK);
    }
    return ref;
}

/* Whether a USB keyboard's payload is one the device types: a source reference, mode,
   then a key with its modifiers, or 1 to KEYBOARD_TEXT_MAX characters it can type. */
static inline int keyboard_payload_valid(const uint8_t *pay, uint8_t len, uint8_t flags) {
    uint8_t r = msg_ref_len(flags);
    if (len < r + 1) return 0;
    const uint8_t *k = pay + r;     /* the keystroke: mode, then its key or text */
    len -= r;
    if (k[0] == KEYBOARD_COMBO) return len == 3;
    if (k[0] != KEYBOARD_TEXT || len < 2 || len > 1 + KEYBOARD_TEXT_MAX) return 0;
    for (uint8_t i = 1; i < len; i++) {
        if ((k[i] < 0x20 || k[i] > 0x7E) && k[i] != '\t' && k[i] != '\n') return 0;
    }
    return 1;
}

/* Whether a USB mouse preset's gestures (MOUSE_GESTURES × 3 bytes) are ones the UI
   writes: each holding known modifiers and buttons, and doing what its kind can: a
   drag or pinch moves or scrolls, a tap clicks. */
static inline int mouse_gestures_valid(const uint8_t *q) {
    for (int g = 0; g < MOUSE_GESTURES; g++, q += 3) {
        int tap = g == MOUSE_GESTURE_TAP2 || g == MOUSE_GESTURE_TAP3;
        if ((q[0] & ~MOUSE_MODIFIERS) || (q[1] & ~MOUSE_BUTTONS)) return 0;
        if (q[2] != MOUSE_ACT_NONE && q[2] != (tap ? MOUSE_ACT_CLICK : MOUSE_ACT_MOVE)
            && !(!tap && q[2] == MOUSE_ACT_SCROLL)) return 0;
    }
    return 1;
}

/* Whether a USB mouse's config payload is one the UI writes: speeds in range, 1 to
   MOUSE_PRESETS_MAX presets, the one in use among them, each named with 1 to
   MOUSE_NAME_MAX bytes (no control characters) and with valid gestures, and nothing
   after them. */
static inline int mouse_payload_valid(const uint8_t *pay, uint8_t len) {
    if (len < 5 || pay[1] < MOUSE_SPEED_MIN || pay[1] > MOUSE_SPEED_MAX || pay[2] < MOUSE_STEP_MIN) return 0;
    if (pay[4] < 1 || pay[4] > MOUSE_PRESETS_MAX || pay[3] >= pay[4]) return 0;
    unsigned at = 5;
    for (int k = 0; k < pay[4]; k++) {
        if (at >= len) return 0;
        uint8_t n = pay[at];
        if (n < 1 || n > MOUSE_NAME_MAX || at + 1u + n + 3u * MOUSE_GESTURES > len) return 0;
        for (uint8_t i = 1; i <= n; i++) if (pay[at + i] < 0x20 || pay[at + i] == 0x7F) return 0;
        if (!mouse_gestures_valid(pay + at + 1 + n)) return 0;
        at += 1u + n + 3u * MOUSE_GESTURES;
    }
    return at == len;
}

/* Whether a USB mouse's command is one the device acts on: its length, and only known
   buttons and modifiers held. */
static inline int mouse_report_valid(const uint8_t *pay, uint8_t len) {
    return len == MOUSE_REPORT_LEN && !(pay[0] & ~MOUSE_BUTTONS) && !(pay[1] & ~MOUSE_MODIFIERS);
}

/* A 2D slider's home, X then Y as values: payload bytes 2-3, or without them the centre. */
static inline void slider_2d_home(const uint8_t *pay, uint8_t len, uint8_t home[2]) {
    home[0] = len >= 4 ? pay[2] : VALUE_HALF;
    home[1] = len >= 4 ? pay[3] : VALUE_HALF;
}

/* A PWM (MSG_HW_PWM) payload, read by pwm_payload_read. */
typedef struct {
    msg_ref duty_source;
    uint8_t pin;
    uint16_t freq;
    uint8_t options;
    uint8_t duty, duty_min, duty_max;
    msg_ref freq_source;
    uint16_t freq_min, freq_max;
} pwm_payload;

/* The payload length of a PWM message with these header flags: 15, or 17 with outputs. */
static inline uint8_t pwm_payload_len(uint8_t flags) { return 11 + 2 * msg_ref_len(flags); }

/* Read a PWM payload. Returns 0 if it is not the length a PWM's is. */
static inline int pwm_payload_read(const uint8_t *pay, uint8_t len, uint8_t flags, pwm_payload *out) {
    if (len != pwm_payload_len(flags)) return 0;
    uint8_t r = msg_ref_len(flags);
    const uint8_t *q = pay + r;     /* after the duty source */
    const uint8_t *f = q + 7 + r;   /* after the frequency source */
    out->duty_source = msg_ref_at(pay, flags);
    out->pin = q[0];
    out->freq = q[1] << 8 | q[2];
    out->options = q[3];
    out->duty = q[4];
    out->duty_min = q[5];
    out->duty_max = q[6];
    out->freq_source = msg_ref_at(q + 7, flags);
    out->freq_min = f[0] << 8 | f[1];
    out->freq_max = f[2] << 8 | f[3];
    return 1;
}

/* A stepper (MSG_HW_STEPPER) payload, read by stepper_payload_read. */
typedef struct {
    msg_ref source;
    uint8_t pins[STEPPER_PINS];     /* IN1 to IN4 */
    uint8_t options;                /* STEPPER_ options */
    uint16_t steps_rev;             /* full steps per revolution */
    float scale;                    /* revolutions (or with STEPPER_SPEED, RPM) per unit of its input */
    float rpm;                      /* its top speed */
    float accel;                    /* RPM gained or lost per second; 0 = at once */
} stepper_payload;

/* The payload length of a stepper message with these header flags: 21, or 22 with outputs. */
static inline uint8_t stepper_payload_len(uint8_t flags) { return 19 + msg_ref_len(flags); }

/* Read a stepper payload. Returns 0 if it is not one the device runs: its length, four
   usable pins that differ, known options and drive, at least STEPPER_STEPS_MIN steps a
   revolution, a finite scale, a top speed above 0 up to STEPPER_RPM_MAX, and an
   acceleration of 0 or more. */
static inline int stepper_payload_read(const uint8_t *pay, uint8_t len, uint8_t flags, stepper_payload *out) {
    if (len != stepper_payload_len(flags)) return 0;
    const uint8_t *q = pay + msg_ref_len(flags);     /* after the source */
    float f[3];
    memcpy(out->pins, q, STEPPER_PINS);
    for (int i = 0; i < STEPPER_PINS; i++) {
        if (!pin_usable(q[i])) return 0;
        for (int j = 0; j < i; j++) if (q[i] == q[j]) return 0;
    }
    for (int i = 0; i < 3; i++) {
        uint32_t u = (uint32_t)q[7 + 4 * i] << 24 | (uint32_t)q[8 + 4 * i] << 16 | (uint32_t)q[9 + 4 * i] << 8 | q[10 + 4 * i];
        memcpy(&f[i], &u, sizeof f[i]);
        if (f[i] - f[i] != 0) return 0;     /* not finite */
    }
    out->source = msg_ref_at(pay, flags);
    out->options = q[4];
    out->steps_rev = (uint16_t)(q[5] << 8 | q[6]);
    out->scale = f[0];
    out->rpm = f[1];
    out->accel = f[2];
    return !(out->options & ~(STEPPER_DRIVE_MASK | STEPPER_SPEED | STEPPER_REVERSE | STEPPER_RELEASE))
        && (out->options & STEPPER_DRIVE_MASK) <= STEPPER_HALF
        && out->steps_rev >= STEPPER_STEPS_MIN
        && out->rpm > 0 && out->rpm <= STEPPER_RPM_MAX && out->accel >= 0;
}

/* A servo (MSG_HW_SERVO) payload, read by servo_payload_read. */
typedef struct {
    msg_ref source;
    uint8_t pin;
    uint8_t angle_min, angle_max;   /* degrees at its input's 0 and full scale */
    uint16_t pulse_min, pulse_max;  /* µs at 0° and at SERVO_ANGLE_MAX° */
    uint16_t speed;                 /* °/s it turns at most; 0 = as fast as it can */
} servo_payload;

/* The payload length of a servo message with these header flags: 11, or 12 with outputs. */
static inline uint8_t servo_payload_len(uint8_t flags) { return 9 + msg_ref_len(flags); }

/* Read a servo payload. Returns 0 if it is not one the device runs: its length, a
   usable pin, angles up to SERVO_ANGLE_MAX, pulses from SERVO_PULSE_MIN to
   SERVO_PULSE_MAX (the one at 0° may be the longer, which turns it around), and a
   speed up to SERVO_SPEED_MAX. */
static inline int servo_payload_read(const uint8_t *pay, uint8_t len, uint8_t flags, servo_payload *out) {
    if (len != servo_payload_len(flags)) return 0;
    const uint8_t *q = pay + msg_ref_len(flags);     /* after the source */
    out->source = msg_ref_at(pay, flags);
    out->pin = q[0];
    out->angle_min = q[1];
    out->angle_max = q[2];
    out->pulse_min = (uint16_t)(q[3] << 8 | q[4]);
    out->pulse_max = (uint16_t)(q[5] << 8 | q[6]);
    out->speed = (uint16_t)(q[7] << 8 | q[8]);
    return pin_usable(out->pin) && out->angle_min <= SERVO_ANGLE_MAX && out->angle_max <= SERVO_ANGLE_MAX
        && out->pulse_min >= SERVO_PULSE_MIN && out->pulse_min <= SERVO_PULSE_MAX
        && out->pulse_max >= SERVO_PULSE_MIN && out->pulse_max <= SERVO_PULSE_MAX
        && out->speed <= SERVO_SPEED_MAX;
}

/* A NeoPixel (MSG_HW_NEOPIXEL) payload, read by neopixel_payload_read. */
typedef struct {
    msg_ref source;                         /* the number it shows */
    msg_ref enable;                         /* on/off: off turns its LEDs off; 0 = none, always on */
    uint8_t pin;
    uint8_t layout;                         /* NEOPIXEL_ARRAY, _CIRCLE or _DOUGHNUT */
    uint8_t options;                        /* NEOPIXEL_ZIGZAG */
    uint8_t brightness;                     /* 0 to 255: every colour is scaled by brightness / 255 */
    uint8_t size_len;                       /* the bytes of its size */
    uint8_t size[NEOPIXEL_RINGS_MAX];       /* an array: rows, columns; a circle: each ring's LEDs; a doughnut: its LEDs */
    uint16_t leds;                          /* LEDs in all */
    uint8_t graphic;                        /* NEOPIXEL_GFX_ */
    uint8_t gfx_options;                    /* NEOPIXEL_GFX_REVERSE, NEOPIXEL_GFX_COLOUR_INPUT */
    uint8_t along, position;                /* a bar: NEOPIXEL_BAR_ROW or _COLUMN; which row, column or ring */
    uint8_t from[2], to[2];                 /* a point or patch: where it starts and ends: an array's row and
                                               column; a circle's ring and its LED; a doughnut's 0 and LED */
    uint8_t colour[2][3];                   /* red, green, blue: its colour (at 0), and at 1 */
    msg_ref under;                          /* its data line in: the NeoPixel node it draws over; 0 = none */
} neopixel_payload;

/* Whether a NeoPixel's point position fits its layout: an array's row and column, a
   circle's ring and an LED of it, or a doughnut's 0 and an LED. */
static inline int neopixel_place_valid(const neopixel_payload *px, const uint8_t at[2]) {
    switch (px->layout) {
    case NEOPIXEL_ARRAY:  return at[0] < px->size[0] && at[1] < px->size[1];
    case NEOPIXEL_CIRCLE: return at[0] < px->size_len && at[1] < px->size[at[0]];
    default:              return at[0] == 0 && at[1] < px->size[0];
    }
}

/* Read a NeoPixel payload: its source and on/off source, pin, layout, options,
   brightness, then its size (a length, then that many bytes), then its graphic (a type,
   a length, then that many bytes). Returns 0 if it is not one the device runs: a
   usable pin, a known layout and options, a size the layout takes (an array 2 bytes,
   rows and columns each 1 or more; a circle 1 to NEOPIXEL_RINGS_MAX rings, each of 1
   LED or more; a doughnut 1 byte, 1 LED or more), at most NEOPIXEL_LEDS_MAX LEDs, and a
   graphic it knows with settings that fit the layout: a bar along a row or column of
   an array that it has, around a ring of a circle that it has or across its rings, or
   around a doughnut from one of its LEDs; a point or patch from one place on it to
   another. A
   graphic with NEOPIXEL_GFX_COLOUR_INPUT has a second colour. After its graphic, a
   third source reference may follow: its data line in (see `under`). */
static inline int neopixel_payload_read(const uint8_t *pay, uint8_t len, uint8_t flags, neopixel_payload *out) {
    uint8_t r = msg_ref_len(flags);
    if (len < 2 * r + 5) return 0;
    const uint8_t *q = pay + 2 * r;         /* after the sources */
    uint8_t k = q[4];                       /* the bytes of its size */
    if (k < 1 || k > NEOPIXEL_RINGS_MAX || len < 2 * r + 5 + k + 2) return 0;
    const uint8_t *g = q + 5 + k;           /* its graphic */
    unsigned end = 2u * r + 5 + k + 2 + g[1];  /* past its graphic */
    if (len != end && len != end + r) return 0;
    memset(out, 0, sizeof *out);
    if (len == end + r) out->under = msg_ref_at(pay + end, flags);
    out->source = msg_ref_at(pay, flags);
    out->enable = msg_ref_at(pay + r, flags);
    out->pin = q[0];
    out->layout = q[1];
    out->options = q[2];
    out->brightness = q[3];
    out->size_len = k;
    memcpy(out->size, q + 5, k);
    if (!pin_usable(out->pin) || (out->options & ~NEOPIXEL_ZIGZAG)) return 0;

    uint16_t leds = 0;
    for (uint8_t i = 0; i < k; i++) {
        if (out->size[i] == 0) return 0;
        leds += out->size[i];
    }
    switch (out->layout) {
    case NEOPIXEL_ARRAY:    if (k != 2) return 0; leds = (uint16_t)(out->size[0] * out->size[1]); break;
    case NEOPIXEL_CIRCLE:   break;
    case NEOPIXEL_DOUGHNUT: if (k != 1) return 0; break;
    default: return 0;
    }
    if (leds > NEOPIXEL_LEDS_MAX) return 0;
    out->leds = leds;

    /* Its graphic: its settings, then its colours: one, or two with NEOPIXEL_GFX_COLOUR_INPUT. */
    out->graphic = g[0];
    const uint8_t *set = g + 2;
    uint8_t base = out->graphic == NEOPIXEL_GFX_BAR ? NEOPIXEL_BAR_LEN
                 : out->graphic == NEOPIXEL_GFX_POINT ? NEOPIXEL_POINT_LEN
                 : out->graphic == NEOPIXEL_GFX_PATCH ? NEOPIXEL_PATCH_LEN : 0;
    if (!base) return 0;
    out->gfx_options = set[base - NEOPIXEL_COLOUR_LEN - 1];
    if (out->gfx_options & ~(NEOPIXEL_GFX_REVERSE | NEOPIXEL_GFX_COLOUR_INPUT)) return 0;
    uint8_t colours = out->gfx_options & NEOPIXEL_GFX_COLOUR_INPUT ? 2 : 1;
    if (g[1] != base + (colours - 1) * NEOPIXEL_COLOUR_LEN) return 0;
    memcpy(out->colour[0], set + base - NEOPIXEL_COLOUR_LEN, NEOPIXEL_COLOUR_LEN);
    memcpy(out->colour[1], set + base - NEOPIXEL_COLOUR_LEN * (2 - colours), NEOPIXEL_COLOUR_LEN);

    if (out->graphic == NEOPIXEL_GFX_POINT || out->graphic == NEOPIXEL_GFX_PATCH) {
        out->from[0] = set[0];
        out->from[1] = set[1];
        out->to[0] = set[2];
        out->to[1] = set[3];
        return neopixel_place_valid(out, out->from) && neopixel_place_valid(out, out->to);
    }
    out->along = set[0];
    out->position = set[1];
    if (out->along > NEOPIXEL_BAR_COLUMN) return 0;
    switch (out->layout) {
    case NEOPIXEL_ARRAY:    return out->position < out->size[out->along == NEOPIXEL_BAR_ROW ? 0 : 1];
    case NEOPIXEL_CIRCLE:   return out->along == NEOPIXEL_BAR_COLUMN ? out->position == 0 : out->position < k;
    default:                return out->along == NEOPIXEL_BAR_ROW && out->position < out->size[0];
    }
}

/* Whether a block's (MSG_SUB) payload is well formed: written with outputs, its
   counts within SUB_PORTS_MAX, and a reference for each input and output. */
static inline int sub_payload_valid(const uint8_t *pay, uint8_t len, uint8_t flags) {
    if (!(flags & MSG_FLAG_OUTPUT) || len < 5 || pay[3] > SUB_PORTS_MAX || pay[4] > SUB_PORTS_MAX) return 0;
    return len == 5 + 3 * (pay[3] + pay[4]);
}

/* A 32-bit big-endian number at p. */
static inline uint32_t msg_u32_at(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* A 32-bit big-endian IEEE 754 float at p. */
static inline float msg_float_at(const uint8_t *p) {
    uint32_t u = msg_u32_at(p);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

/* Whether a logic element's payload is one the device runs: its source references
   (one; for an AND, OR, min or max 1 to LOGIC_INPUTS_MAX; a latch's or counter's two),
   then a compare's condition, threshold and hysteresis (finite, the hysteresis 0 or
   more), a delay's, pulse's or blink's times, a scale's options and ranges (finite,
   its input's from and to apart), or a counter's preset. */
static inline int logic_payload_valid(uint8_t type, const uint8_t *pay, uint8_t len, uint8_t flags) {
    uint8_t r = msg_ref_len(flags);
    switch (type) {
    case MSG_LOGIC_COMPARE: {
        if (len != r + 9 || pay[r] > COMPARE_BELOW) return 0;
        float threshold = msg_float_at(pay + r + 1), hysteresis = msg_float_at(pay + r + 5);
        /* finite: x - x is 0 for a number, NaN for an infinity or NaN */
        return threshold - threshold == 0 && hysteresis - hysteresis == 0 && hysteresis >= 0;
    }
    case MSG_LOGIC_AND:
    case MSG_LOGIC_OR:
    case MSG_LOGIC_MIN:
    case MSG_LOGIC_MAX:
        return len >= r && len <= r * LOGIC_INPUTS_MAX && len % r == 0;
    case MSG_LOGIC_NOT:
    case MSG_LOGIC_TOGGLE:
        return len == r;
    case MSG_LOGIC_LATCH:
        return len == 2 * r;
    case MSG_LOGIC_COUNTER:
        return len == 2 * r + 4 && msg_u32_at(pay + 2 * r) >= 1 && msg_u32_at(pay + 2 * r) <= COUNTER_MAX;
    case MSG_LOGIC_DELAY:
        return len == r + 8 && msg_u32_at(pay + r) <= DELAY_MAX_MS && msg_u32_at(pay + r + 4) <= DELAY_MAX_MS;
    case MSG_LOGIC_PULSE:
        return len == r + 4 && msg_u32_at(pay + r) >= 1 && msg_u32_at(pay + r) <= DELAY_MAX_MS;
    case MSG_LOGIC_BLINK:
        return len == r + 8 && msg_u32_at(pay + r) >= 1 && msg_u32_at(pay + r) <= DELAY_MAX_MS
            && msg_u32_at(pay + r + 4) >= 1 && msg_u32_at(pay + r + 4) <= DELAY_MAX_MS;
    case MSG_LOGIC_SINE: {
        if ((len != r + 12 && len != r + 16) || msg_u32_at(pay + r) < SINE_PERIOD_MIN_MS
            || msg_u32_at(pay + r) > DELAY_MAX_MS) return 0;
        float amplitude = msg_float_at(pay + r + 4), offset = msg_float_at(pay + r + 8);
        float phase = len == r + 16 ? msg_float_at(pay + r + 12) : 0;
        return amplitude - amplitude == 0 && offset - offset == 0 && phase - phase == 0;     /* finite */
    }
    case MSG_LOGIC_SCALE: {
        if (len != r + 17 || (pay[r] & ~SCALE_CLAMP)) return 0;
        float k[4];
        for (int i = 0; i < 4; i++) {
            k[i] = msg_float_at(pay + r + 1 + 4 * i);
            if (k[i] - k[i] != 0) return 0;     /* not finite */
        }
        return k[0] != k[1];                    /* an input range to map from */
    }
    default:
        return 0;
    }
}

/* ── Inter-core FIFO (core 0 <-> core 1) ──────────────────────────────── */

/* Core 0 -> core 1: operation word, bits 31-30. Core 0 sends only action words: the
   config reaches core 1 as a program in shared RAM (src/program.h). */
#define FIFO_OP_CONTROL_ACTION  1

/* Core 1 -> core 0: tag word, followed by one value word. Tags 1, 3 and 5 are
   retired: the temperature, ADC and GPIO input readings are signals, which core 0
   reads from the program. */
#define FIFO_TAG_UPTIME         0       /* value: uptime in 1.2 s ticks */
#define FIFO_TAG_LED            2       /* value: onboard LED state, 0 or 1 */
#define FIFO_TAG_KEYBOARD       4       /* value: the ID of a USB keyboard whose input went on */

/* An action word names one of an element's first FIFO_OUTPUTS_MAX outputs. */
#define FIFO_OUTPUTS_MAX        32

/*
 * Action word: the new value of one output of a source, from a command.
 * [31:30] op · [29] unused · [28:24] output index · [23:8] element ID · [7:0] value
 */
static inline uint32_t fifo_action_word(uint16_t id, uint8_t output, uint8_t value) {
    return (uint32_t)FIFO_OP_CONTROL_ACTION << 30
        | (uint32_t)(output & 0x1F) << 24
        | (uint32_t)id << 8
        | value;
}

static inline uint8_t fifo_op(uint32_t word) { return (word >> 30) & 0x03; }
static inline uint8_t fifo_op_output(uint32_t word) { return (word >> 24) & 0x1F; }
static inline uint16_t fifo_op_id(uint32_t word) { return (word >> 8) & 0xFFFF; }
static inline uint8_t fifo_op_value(uint32_t word) { return word & 0xFF; }

#endif
