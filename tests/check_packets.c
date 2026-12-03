/*
 * Check packets captured from the UI (tests/ui_packets.cjs) with the firmware's
 * own parsing code, so a UI change that the device would reject or misread fails
 * CI instead of failing on hardware.
 *
 *   ./check_packets ui/dist/packets.txt     (one packet per line, as hex)
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "protocol.h"
#include "program.h"
#include "config/config_iterator.h"

#define SECRETS_REGION 256      /* SECURE_FLASH_SIZE in config.h */

static int failures = 0;
static int line_no = 0;

static void fail(const char *what) {
    printf("packet %d: %s\n", line_no, what);
    failures++;
}

/* The config the device would hold: the last config the UI sent. */
static uint8_t stored[PKT_CONFIG_MAX];
static size_t stored_len = 0;

/* The first-boot secrets: network 0's password. */
static const uint8_t stored_secrets[] = {
    PKT_CONFIG, 0x00, 0x0E,
    MSG_NETWORK_FIELD, 0x00, 0x00, 0x00, 0x09, FIELD_NETWORK_PASSWORD, '1', '2', '3', '4', '5', '6', '7', '8',
};

static bool is_control(uint8_t type) { return type < 0x80; }

/* The type of the control element with an ID in a config; 0 if there is none. */
static uint8_t control_type(const uint8_t *p, size_t len, uint16_t id) {
    config_element_iterator it;
    config_element_iterator_init(&it, p + 3, len - 3);
    while (it.next(&it))
        if (is_control(it.type) && it.id == id) return it.type;
    return 0;
}

/* The NeoPixel payload of element `id`; 0 if it has none, or one the device wouldn't run. */
static int neopixel_of(const uint8_t *p, size_t len, uint16_t id, neopixel_payload *px) {
    config_element_iterator it;
    config_element_iterator_init(&it, p + 3, len - 3);
    while (it.next(&it))
        if (it.type == MSG_HW_NEOPIXEL && it.id == id) return neopixel_payload_read(it.pay, it.len, it.flags, px);
    return 0;
}

/* A NeoPixel node's data line in, as the UI writes it: another NeoPixel node's data line
   out (its output 0, not a feedback wire), with the same LEDs (layout, size and wiring),
   which feeds no other, and not leading back to this one. */
static void check_under(const uint8_t *p, size_t len, uint16_t id, const neopixel_payload *px) {
    neopixel_payload up;
    if (!neopixel_of(p, len, px->under.id, &up)) { fail("NeoPixels' data line in names no NeoPixel node"); return; }
    if (px->under.output != 0 || px->under.feedback) fail("NeoPixels' data line in is not another's output 0");
    if (up.layout != px->layout || up.options != px->options || up.size_len != px->size_len
        || memcmp(up.size, px->size, px->size_len)) fail("chained NeoPixels have different LEDs");
    config_element_iterator it;
    config_element_iterator_init(&it, p + 3, len - 3);
    int feeds = 0;
    neopixel_payload other;
    while (it.next(&it))
        if (it.type == MSG_HW_NEOPIXEL && neopixel_payload_read(it.pay, it.len, it.flags, &other)
            && other.under.id == px->under.id) feeds++;
    if (feeds > 1) fail("a NeoPixel node's data line out goes to more than one");
    uint16_t at = px->under.id;
    for (int steps = 0; at && steps < 256; steps++) {
        if (at == id) { fail("chained NeoPixels go round in a loop"); return; }
        at = neopixel_of(p, len, at, &up) ? up.under.id : 0;
    }
}

/* The outputs a source of a type has: a 2D slider's X and Y, a counter's done and
   count, a DS18B20's temperature and found, an encoder's position and pressed, an
   ultrasonic ranger's distance and echo, a light sensor's eight, one for the others. */
static uint8_t outputs_of(uint8_t type) {
    if (type == MSG_HW_CLOCK) return 3;     /* its hour, minute and second */
    if (type == MSG_HW_LIGHT) return LIGHT_OUTPUTS;     /* its four µA, direction and three LEDs */
    return type == MSG_UI_SLIDER_2D || type == MSG_LOGIC_COUNTER || type == MSG_HW_DS18B20
        || type == MSG_HW_ENCODER || type == MSG_HW_ULTRASONIC ? 2 : 1;
}

/* Whether a message holds source references, which the UI writes with their outputs. */
static bool has_refs(uint8_t type) {
    return type == MSG_HW_LED || type == MSG_HW_GPO || type == MSG_HW_PWM || type == MSG_HW_KEYBOARD || type == MSG_HW_STEPPER
        || type == MSG_HW_SERVO || type == MSG_HW_NEOPIXEL
        || type == MSG_UI_GRAPH || type == MSG_UI_INDICATOR || (type & MSG_LOGIC_BIT && type < 0x80);
}

/* A source reference must name an output of a source the output takes (PROTOCOL.md,
   "Wire types"): a button, GPIO input or logic for an LED, GPO, keyboard, light, AND, OR, NOT or
   delay, and a slider, 2D slider, ADC or the core temperature for a PWM, plot or compare. `types` lists the types it
   may be, ending in 0. */
static const uint8_t BOOLEAN[] = { MSG_UI_BUTTON, MSG_HW_GPI, MSG_LOGIC_COMPARE, MSG_LOGIC_AND, MSG_LOGIC_OR,
                                   MSG_LOGIC_NOT, MSG_LOGIC_DELAY, MSG_LOGIC_PULSE, MSG_LOGIC_BLINK,
                                   MSG_LOGIC_TOGGLE, MSG_LOGIC_LATCH, MSG_LOGIC_COUNTER, MSG_HW_DS18B20,
                                   MSG_HW_ENCODER, MSG_HW_ULTRASONIC, MSG_HW_LIGHT, 0 };
static const uint8_t FLOATING[] = { MSG_UI_SLIDER, MSG_UI_SLIDER_2D, MSG_HW_ADC, MSG_HW_CORE, MSG_HW_DS18B20, MSG_HW_ENCODER, MSG_HW_CLOCK,
                                    MSG_HW_ULTRASONIC, MSG_HW_LIGHT, MSG_LOGIC_SCALE, MSG_LOGIC_MIN, MSG_LOGIC_MAX, MSG_LOGIC_COUNTER, MSG_LOGIC_SINE, 0 };

/* What a reference to a block's output stands for, as the device reads it
   (resolve_ref in src/program.c): the reference in the block's table. */
static msg_ref through_blocks(const uint8_t *p, size_t len, msg_ref src) {
    for (int depth = 0; depth <= SUB_PORTS_MAX && src.id; depth++) {
        config_element_iterator it;
        config_element_iterator_init(&it, p + 3, len - 3);
        bool block = false;
        while (!block && it.next(&it)) block = it.type == MSG_SUB && it.id == src.id;
        if (!block) return src;
        if (!sub_payload_valid(it.pay, it.len, it.flags) || src.output >= it.pay[4]) {
            fail("a source reference names an output its block does not have");
            return (msg_ref){ 0, 0, 0 };
        }
        bool feedback = src.feedback;
        src = msg_ref_at(it.pay + 5 + 3 * (it.pay[3] + src.output), it.flags);
        src.feedback |= feedback;
    }
    if (src.id) fail("blocks are wired to blocks deeper than the device follows");
    return (msg_ref){ 0, 0, 0 };
}

/* The type (SUB_TYPE_) of a block definition's input or output port k (`kind`
   MSG_SUB_INPUT or MSG_SUB_OUTPUT), from its wrapped messages; -1 if it has none. */
static int port_type(const uint8_t *p, size_t len, uint8_t def, uint8_t kind, uint8_t k) {
    config_element_iterator it, in;
    config_element_iterator_init(&it, p + 3, len - 3);
    while (it.next(&it)) {
        if (it.type != MSG_SUB_PART || it.id != def) continue;
        config_element_iterator_init(&in, it.pay, it.len);
        if (!in.next(&in) || in.type != kind) continue;
        uint8_t r = kind == MSG_SUB_OUTPUT ? msg_ref_len(in.flags) : 0;
        if (in.len == r + 2 && in.pay[r + 1] == k) return in.pay[r];
    }
    return -1;
}

static void check_source(const uint8_t *p, size_t len, msg_ref src, const uint8_t *types, const char *what) {
    src = through_blocks(p, len, src);
    if (src.id == 0) {
        if (src.output != 0) fail("an empty source reference has an output");
        return;
    }
    uint8_t type = control_type(p, len, src.id);
    if (type == 0) { fail("a source reference names no element in the config"); return; }
    if (src.output >= outputs_of(type)) fail("a source reference names an output its source does not have");
    /* A counter's done (0) is boolean, its count (1) floating. */
    if (type == MSG_LOGIC_COUNTER && src.output != (types == BOOLEAN ? 0 : 1)) { fail(what); return; }
    /* A DS18B20's temperature (0) is floating, its found (1) boolean. */
    if (type == MSG_HW_DS18B20 && src.output != (types == BOOLEAN ? 1 : 0)) { fail(what); return; }
    /* An encoder's position (0) is floating, its pressed (1) boolean. */
    if (type == MSG_HW_ENCODER && src.output != (types == BOOLEAN ? 1 : 0)) { fail(what); return; }
    /* An ultrasonic ranger's distance (0) is floating, its echo (1) boolean. */
    if (type == MSG_HW_ULTRASONIC && src.output != (types == BOOLEAN ? 1 : 0)) { fail(what); return; }
    /* A light sensor's LEDs are boolean, its other outputs floating. */
    if (type == MSG_HW_LIGHT && (src.output >= LIGHT_OUT_LED) != (types == BOOLEAN)) { fail(what); return; }
    for (; *types; types++) if (type == *types) return;
    fail(what);
}

static void check_config(const uint8_t *p, size_t len) {
    if (len > PKT_CONFIG_MAX) fail("config is bigger than PKT_CONFIG_MAX");

    config_element_iterator it, ctl;
    config_element_iterator_init(&it, p + 3, len - 3);
    bool device = false;
    while (it.next(&it)) {
        /* The UI writes every source reference with its output. */
        uint8_t r = msg_ref_len(it.flags);
        if (has_refs(it.type) && !(it.flags & MSG_FLAG_OUTPUT)) fail("source references are written without their outputs");
        if ((it.flags & MSG_FLAG_PART) && !program_logic(it.type)) fail("a block's part is not logic");
        /* Only a wire into logic closes a loop: an output's reference is never a feedback one. */
        if (has_refs(it.type) && !(it.type & MSG_LOGIC_BIT) && it.len >= r && msg_ref_at(it.pay, it.flags).feedback)
            fail("an output's source reference is marked feedback");
        switch (it.type) {
        case MSG_DEVICE:
            device = true;
            break;
        case MSG_UI_SLIDER:
            if (it.len != 1) fail("slider message is not 1 byte");
            else if (it.pay[0] & ~SLIDER_VERTICAL) fail("slider orientation has bits other than SLIDER_VERTICAL");
            break;
        case MSG_UI_INDICATOR:
            if (it.len != r) fail("light message is not one source reference");
            else check_source(p, len, msg_ref_at(it.pay, it.flags), BOOLEAN, "a light is wired from something other than a button or a GPIO input");
            break;
        case MSG_UI_SLIDER_2D:
            if (it.len != 4) fail("2D slider message is not its options, return speed and home");
            else if (it.pay[0] & ~(SLIDER_RETURN | SLIDER_EASE_MASK)) fail("2D slider options have unknown bits");
            else if ((it.pay[0] & SLIDER_EASE_MASK) == SLIDER_EASE_MASK) fail("2D slider return has no such shape");
            else if (it.pay[1] == 0) fail("2D slider return speed is 0");
            break;
        case MSG_UI_GRAPH:
            if (it.len < r + 1 || it.len > r + 1 + 16) fail("plot message is not a source and window plus a unit of up to 16");
            else if (it.pay[r] == 0) fail("plot window is 0 seconds");
            else check_source(p, len, msg_ref_at(it.pay, it.flags), FLOATING,
                              "a plot is wired from something other than a slider, an ADC or the core temperature");
            break;
        case MSG_UI_BUTTON:
            /* The device ignores it; the UI restores the options byte. */
            if (it.len > 1) fail("button message is longer than 1 byte");
            else if (it.len == 1 && (it.pay[0] & ~BUTTON_MOMENTARY)) fail("button options set an unknown bit");
            break;
        case MSG_HW_CORE:
            if (it.len != 0) fail("core temperature message is not empty");
            break;
        case MSG_HW_GPI:
            if (it.len != 2) fail("GPIO input message is not 2 bytes; the device would skip it");
            else if (!pin_usable(it.pay[0])) fail("GPIO input pin is not in PIN_USABLE_MASK");
            else if (it.pay[1] & ~(GPI_PULL_MASK | GPI_INVERT)) fail("GPIO input options have unknown bits");
            else if ((it.pay[1] & GPI_PULL_MASK) == GPI_PULL_MASK) fail("GPIO input has no such pull");
            break;
        case MSG_HW_DS18B20:
            if (it.len != 2) fail("DS18B20 message is not 2 bytes; the device would skip it");
            else if (!pin_usable(it.pay[0])) fail("DS18B20 pin is not in PIN_USABLE_MASK");
            else if (it.pay[1] & ~(DS18B20_RES_MASK | DS18B20_PULLUP)) fail("DS18B20 options have unknown bits");
            break;
        case MSG_HW_ENCODER:
            if (!encoder_payload_valid(it.pay, it.len)) fail("encoder message is not one the device runs");
            break;
        case MSG_HW_ULTRASONIC:
            if (!ultrasonic_payload_valid(it.pay, it.len)) fail("ultrasonic ranger message is not one the device runs");
            break;
        case MSG_HW_LIGHT: {
            light_payload light;
            if (!light_payload_read(it.pay, it.len, &light)) fail("light sensor message is not one the device runs");
            break;
        }
        case MSG_HW_CLOCK: {
            uint8_t options;
            int16_t zone;
            if (it.len != CLOCK_PAYLOAD_LEN) fail("clock message is not its settings, as the UI writes it");
            else if (!clock_payload_read(it.pay, it.len, &options, &zone)) fail("clock settings the device would skip");
            break;
        }
        case MSG_HW_ADC:
            if (it.len != 1) fail("ADC message is not 1 byte; the device would skip it");
            else if (it.pay[0] >= ADC_CHANNELS) fail("ADC channel is not below ADC_CHANNELS");
            break;
        case MSG_LOGIC_COMPARE:
        case MSG_LOGIC_AND:
        case MSG_LOGIC_OR:
        case MSG_LOGIC_NOT:
        case MSG_LOGIC_DELAY:
        case MSG_LOGIC_SCALE:
        case MSG_LOGIC_MIN:
        case MSG_LOGIC_MAX:
        case MSG_LOGIC_PULSE:
        case MSG_LOGIC_BLINK:
        case MSG_LOGIC_TOGGLE:
        case MSG_LOGIC_LATCH:
        case MSG_LOGIC_COUNTER:
        case MSG_LOGIC_SINE: {
            /* program_compile runs only logic logic_payload_valid accepts */
            if (!logic_payload_valid(it.type, it.pay, it.len, it.flags)) { fail("logic payload is not one the device runs; it would skip it"); break; }
            /* A sine is floating out, but its input runs it: boolean. */
            bool floating_in = it.type == MSG_LOGIC_COMPARE || (program_logic_floating(it.type) && it.type != MSG_LOGIC_SINE);
            uint8_t refs = it.type == MSG_LOGIC_AND || it.type == MSG_LOGIC_OR || it.type == MSG_LOGIC_MIN
                || it.type == MSG_LOGIC_MAX ? it.len / r : it.type == MSG_LOGIC_LATCH || it.type == MSG_LOGIC_COUNTER ? 2 : 1;
            for (uint8_t k = 0; k < refs; k++) {
                msg_ref src = msg_ref_at(it.pay + k * r, it.flags);
                if (src.id == it.id) fail("logic is wired from itself");
                if (floating_in) check_source(p, len, src, FLOATING, "a compare, scale, min or max is wired from something not floating");
                else check_source(p, len, src, BOOLEAN, "logic is wired from something other than a button, a GPIO input or boolean logic");
            }
            break;
        }
        case MSG_SUB: {
            /* A copy of a block: its definition's ports' types decide what its wires carry. */
            if (!sub_payload_valid(it.pay, it.len, it.flags)) { fail("block payload is malformed"); break; }
            for (uint8_t k = 0; k < it.pay[3] + it.pay[4]; k++) {
                bool in = k < it.pay[3];
                int type = port_type(p, len, it.pay[0], in ? MSG_SUB_INPUT : MSG_SUB_OUTPUT, in ? k : k - it.pay[3]);
                msg_ref src = msg_ref_at(it.pay + 5 + 3 * k, it.flags);
                if (type < 0) fail("a block has a port its definition does not");
                else if (src.id == it.id) fail("a block is wired from itself");
                else check_source(p, len, src, type == SUB_TYPE_FLOAT ? FLOATING : BOOLEAN,
                                  in ? "a block's input is wired from a source of another type"
                                     : "a block's output stands for a source of another type");
            }
            break;
        }
        case MSG_SUB_DEF:
            if (it.len < 1 || it.len > 32) fail("block definition's name is not 1 to 32 bytes");
            break;
        case MSG_SUB_PART: {
            /* One message of a definition, whole: logic, a port, or a label, position or wire. */
            config_element_iterator in;
            config_element_iterator_init(&in, it.pay, it.len);
            if (!in.next(&in) || in.pos != it.len) { fail("a block definition's message is not one whole message"); break; }
            if (!program_logic(in.type) && in.type != MSG_SUB_INPUT && in.type != MSG_SUB_OUTPUT
                && in.type != MSG_STRING && in.type != MSG_LAYOUT && in.type != MSG_WIRE)
                fail("a block definition holds something other than logic, ports, labels, positions and wires");
            bool def = false;
            config_element_iterator d;
            config_element_iterator_init(&d, p + 3, len - 3);
            while (d.next(&d)) def |= d.type == MSG_SUB_DEF && d.id == it.id;
            if (!def) fail("a block definition's message without its definition");
            break;
        }
        /* unmarshal_controls only sets up outputs with exactly these lengths */
        case MSG_HW_LED:
            if (it.len != r) fail("LED message is not one source reference; the device would skip it");
            else check_source(p, len, msg_ref_at(it.pay, it.flags), BOOLEAN, "an LED is wired from something other than a button or a GPIO input");
            break;
        case MSG_HW_GPO:
            if (it.len != r + 1) fail("GPO message is not a source and a pin; the device would skip it");
            else if (!pin_usable(it.pay[r])) fail("GPO pin is not in PIN_USABLE_MASK");
            else check_source(p, len, msg_ref_at(it.pay, it.flags), BOOLEAN, "a GPO is wired from something other than a button or a GPIO input");
            break;
        case MSG_HW_KEYBOARD:
            if (!keyboard_payload_valid(it.pay, it.len, it.flags)) fail("keyboard payload is not one the device types; it would skip it");
            else check_source(p, len, msg_ref_at(it.pay, it.flags), BOOLEAN, "a keyboard is wired from something other than a button or a GPIO input");
            break;
        case MSG_HW_MOUSE:
            if (!mouse_payload_valid(it.pay, it.len)) fail("mouse payload is not a pad's settings the UI writes");
            break;
        case MSG_HW_PWM: {
            pwm_payload pwm;
            if (!pwm_payload_read(it.pay, it.len, it.flags, &pwm)) fail("PWM message is not a PWM's length; the device would skip it");
            else if (!pin_usable(pwm.pin)) fail("PWM pin is not in PIN_USABLE_MASK");
            else if (pwm.freq < PWM_FREQ_MIN || pwm.freq_min < PWM_FREQ_MIN || pwm.freq_max < PWM_FREQ_MIN)
                fail("a PWM frequency is under PWM_FREQ_MIN");
            else if (pwm.options & ~(PWM_DUTY_INPUT | PWM_FREQ_INPUT | PWM_FREQ_LOG)) fail("PWM options have unknown bits");
            else if (pwm.duty > PWM_DUTY_MAX || pwm.duty_min > PWM_DUTY_MAX || pwm.duty_max > PWM_DUTY_MAX)
                fail("a PWM duty cycle is over PWM_DUTY_MAX");
            else if (pwm.duty_source.id && !(pwm.options & PWM_DUTY_INPUT))
                fail("a PWM has a duty source but a constant duty");
            else if (pwm.freq_source.id && !(pwm.options & PWM_FREQ_INPUT))
                fail("a PWM has a frequency source but a constant frequency");
            else {
                check_source(p, len, pwm.duty_source, FLOATING, "a PWM's duty is wired from something other than a slider, an ADC or the core temperature");
                check_source(p, len, pwm.freq_source, FLOATING, "a PWM's frequency is wired from something other than a slider, an ADC or the core temperature");
            }
            break;
        }
        case MSG_HW_SERVO: {
            servo_payload sv;
            if (!servo_payload_read(it.pay, it.len, it.flags, &sv)) fail("servo payload is not one the device runs; it would skip it");
            else check_source(p, len, sv.source, FLOATING, "a servo is wired from something not floating");
            break;
        }
        case MSG_HW_NEOPIXEL: {
            neopixel_payload px;
            if (!neopixel_payload_read(it.pay, it.len, it.flags, &px)) fail("NeoPixel payload is not one the device runs; it would skip it");
            else {
                check_source(p, len, px.source, FLOATING, "NeoPixels are wired from something not floating");
                check_source(p, len, px.enable, BOOLEAN, "NeoPixels' on/off is wired from something not on/off");
                if (px.under.id) check_under(p, len, it.id, &px);
            }
            break;
        }
        case MSG_HW_STEPPER: {
            stepper_payload sp;
            if (!stepper_payload_read(it.pay, it.len, it.flags, &sp)) fail("stepper payload is not one the device runs; it would skip it");
            else check_source(p, len, sp.source, FLOATING, "a stepper is wired from something not floating");
            break;
        }
        case MSG_STRING:
        case MSG_LAYOUT:
        case MSG_WIRE: {
            /* A wire into a PWM ends with its source reference, written with its output. */
            if (it.type == MSG_STRING ? it.len == 0 : it.type == MSG_WIRE ? (it.len != 4 && it.len != 4 + 3) : it.len != 4)
                fail("label, position or wire has the wrong length");
            else if (it.type == MSG_WIRE && it.len > 4 && !(it.flags & MSG_FLAG_OUTPUT))
                fail("a wire's source reference is written without its output");
            bool found = false;
            config_element_iterator_init(&ctl, p + 3, len - 3);
            while (ctl.next(&ctl))
                if (is_control(ctl.type) && ctl.id == it.id) found = true;
            if (!found) fail("label, position or wire for a node that is not in the config");
            break;
        }
        case MSG_ORDER: {
            /* Saved only for a node that has one: 1 to 65535. */
            if (it.len != 2 || (it.pay[0] | it.pay[1]) == 0) fail("order number is not two bytes, or is 0");
            bool found = false;
            config_element_iterator_init(&ctl, p + 3, len - 3);
            while (ctl.next(&ctl))
                if (is_control(ctl.type) && ctl.id == it.id) found = true;
            if (!found) fail("order number for a node that is not in the config");
            break;
        }
        default:
            break;
        }
    }
    if (!device) fail("config has no device message; the device would lose its networking");

    memcpy(stored, p, len);
    stored_len = len;
}

static void check_command(const uint8_t *p, size_t len) {
    config_element_iterator it;
    config_element_iterator_init(&it, p + 3, len - 3);
    while (it.next(&it)) {
        /* A clock's sets the device's clock: its hour, minute and second. */
        if (it.type == MSG_HW_CLOCK) {
            if (it.len != CLOCK_SET_LEN) fail("clock command is not an hour, a minute and a second");
            else if (it.pay[0] >= CLOCK_HOURS || it.pay[1] >= CLOCK_MINUTES || it.pay[2] >= CLOCK_SECONDS)
                fail("clock command is not a time of day; the device would ignore it");
            continue;
        }
        /* The mouse's pad's: what it holds, and its moves. */
        if (it.type == MSG_HW_MOUSE) {
            if (!mouse_report_valid(it.pay, it.len)) fail("mouse command is not one the device acts on");
            continue;
        }
        if ((it.type & (MSG_HW_BIT | MSG_INPUT_BIT)) != MSG_INPUT_BIT) fail("command from an element that is not a UI input");
        /* handle_packet sends one action word per payload byte: a value for each output */
        if (it.len != outputs_of(it.type)) fail("command payload is not one byte per output of its element");
        if (it.len > FIFO_OUTPUTS_MAX) fail("command has more values than an action word can name outputs");
    }
}

static void check_update(const uint8_t *p, size_t len, bool secret) {
    config_element_iterator it;
    config_element_iterator_init(&it, p + 3, len - 3);
    int n = 0;
    while (it.next(&it)) {
        n++;
        if (it.type == MSG_DEVICE_FIELD && it.len > 0 && it.pay[0] == FIELD_DEVICE_OPTIONS) {
            if (it.len != 2) fail("device options are not 1 byte; the device would ignore them");
            else if (it.pay[1] & ~(DEV_OPT_NODELAY | DEV_OPT_NO_POLYVERSE)) fail("device options have unknown bits");
        }
        if (it.type == MSG_DEVICE_FIELD && it.len > 0 && it.pay[0] == FIELD_DEVICE_SYNC_PERIOD) {
            uint16_t s = it.len == 3 ? (uint16_t)(it.pay[1] << 8 | it.pay[2]) : 0;
            if (it.len != 3) fail("the sync period is not 2 bytes; the device would ignore it");
            else if (s != 0 && s < DEV_SYNC_MIN_S) fail("the sync period is under DEV_SYNC_MIN_S");
        }
        if (it.type == MSG_DEVICE_FIELD && it.len > 0 && it.pay[0] == FIELD_DEVICE_CONFIG_NAME) {
            if (it.len - 1 > CONFIG_NAME_MAX) fail("the config name is longer than CONFIG_NAME_MAX; the device would ignore it");
        }
        if (it.type != MSG_NETWORK_FIELD || it.len == 0) continue;
        uint8_t field = it.pay[0];
        if (field == FIELD_NETWORK_PASSWORD && !secret) fail("a password sent to the config store, which the UI reads back");
        if (field == FIELD_NETWORK_AP_ADDRESS || field == FIELD_NETWORK_STATIC_ADDRESS || field == FIELD_NETWORK_GATEWAY) {
            static const uint8_t unset[4];
            if (it.len != 5) fail("address field is not 4 bytes; the device would ignore it");
            else if (memcmp(it.pay + 1, unset, 4) == 0) continue;
            else if (field == FIELD_NETWORK_AP_ADDRESS ? !net_ap_address_usable(it.pay + 1) : !net_address_usable(it.pay + 1))
                fail("address field holds an address the device would not use");
        }
    }
    if (n != 1) fail("field update does not hold exactly one message");

    const uint8_t *target = secret ? stored_secrets : stored;
    size_t target_len = secret ? sizeof stored_secrets : stored_len;
    if (!secret && stored_len == 0) {
        fail("field update before any config was sent");
        return;
    }
    /* what update_config / update_secrets would write: the config store also adds a
       field the network doesn't have yet */
    uint8_t out[PKT_CONFIG_MAX];
    size_t region = secret ? SECRETS_REGION : PKT_CONFIG_MAX;
    size_t updated = secret ? config_replace_field(target, target_len, p + 3, len - 3, out, region)
                            : config_set_field(target, target_len, p + 3, len - 3, out, region);
    if (updated == 0) fail("field update matches no stored field or element; the device would ignore it");
    else if (!secret) {
        /* later updates and saves build on it */
        memcpy(stored, out, updated);
        stored_len = updated;
    }
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s packets.txt\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "r");
    if (!f) {
        perror(argv[1]);
        return 2;
    }

    static char line[2 * PKT_CONFIG_MAX + 64];
    int packets = 0;
    while (fgets(line, sizeof line, f)) {
        line_no++;
        static uint8_t p[PKT_CONFIG_MAX + 32];
        size_t len = 0;
        for (char *c = line; c[0] && c[1] && c[0] != '\n' && len < sizeof p; c += 2)
            sscanf(c, "%2hhx", &p[len++]);
        if (len == 0) continue;
        packets++;

        /* handle_packet's check */
        int data_length = packet_data_length(p, len);
        if (data_length < 0) {
            fail("the device rejects it: the length field is more than the packet holds");
            continue;
        }
        if ((size_t)data_length + 3 != len) fail("the length field does not match the packet");

        config_element_iterator it;
        config_element_iterator_init(&it, p + 3, data_length);
        while (it.next(&it))
            if (it.flags & ~(MSG_FLAG_OUTPUT | MSG_FLAG_SHOWN | MSG_FLAG_PART)) fail("a message's flags set an unknown bit");
            else if ((it.flags & MSG_FLAG_SHOWN) && it.type != MSG_HW_CORE && it.type != MSG_HW_ADC && it.type != MSG_HW_GPI
                     && it.type != MSG_HW_DS18B20 && it.type != MSG_HW_ENCODER && it.type != MSG_HW_CLOCK
                     && it.type != MSG_HW_ULTRASONIC && it.type != MSG_HW_LIGHT
                     && !(it.type >= MSG_LOGIC_COMPARE && it.type <= MSG_LOGIC_LAST))
                fail("MSG_FLAG_SHOWN on a message that is not a hardware input's or logic's");
        if (it.pos != (size_t)data_length) fail("the messages do not fill the payload");

        switch (p[0]) {
        case PKT_CONFIG:        check_config(p, len); break;
        case PKT_COMMAND:       check_command(p, len); break;
        case PKT_UPDATE_CONFIG: check_update(p, len, false); break;
        case PKT_UPDATE_SECRET: check_update(p, len, true); break;
        default:                fail("not a packet type the UI should send"); break;
        }
    }
    fclose(f);

    if (packets == 0) {
        printf("no packets in %s\n", argv[1]);
        return 1;
    }
    printf("check_packets: %d packets, %d problems\n", packets, failures);
    return failures != 0;
}
