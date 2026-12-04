# NeoGraph

This project provides a **web-based control interface** for WiFi-enabled microcontrollers such as the **Raspberry Pi Pico W 2**.  
It allows you to interact with the controller through a browser — defining control setups, sending and receiving data, and monitoring or automating connected hardware.

---

## 🚀 Features

- **Web-based UI:**  
  Serve a responsive web interface directly from the controller.  
- **Hardware Control:**  
  Send commands to control the controller’s I/O pins and peripherals.  
- **Data Feedback:**  
  Receive live data from the controller and visualize it on the web interface.  
- **Export and Import:**  
  Download the graph as a JSON file and load it back, to keep it across reflashes or move it to another controller.  
- **Standalone Operation:**  
  Configure the controller to continue running independently after setup.  
- **USB Keyboard:**  
  Plugged into a PC, the controller is also a USB keyboard: a keyboard node types a key combo or a line of text each time the button wired to it is pressed.  
- **USB Mouse:**  
  It is also a USB mouse: a mouse node is a touch pad in the browser, with buttons, scroll strips and multi-finger gestures you can set up for programs like Blender (Shift+middle-drag to pan).  
- **polyverse:**  
  On a WiFi network, the controller registers with [polyverse](https://anroleroux.co.za/polyverse/) and shows a claim code. Claim it there to back its graph up and send it new ones from anywhere. Its identity comes from the chip, so a claimed controller rejoins by itself after any reflash. Syncing can be turned off, or its period set, in the Network view. It is also on the network by name, `http://neograph-xxxx.local`.  
  polyverse edits configs with this same UI: the browser-only build, opened framed as `index.html?embed`, edits a graph polyverse hands it and hands it back on Save (`ui/content/graph.js`, "Embedded").  
- **Built-in WiFi Access Point:**  
  Connect directly to the controller’s WiFi network — no external router required.

---

## 🧰 Build Instructions

Make sure you have the **Raspberry Pi Pico SDK** and toolchain installed.  

### Build the firmware

```bash
make build
```

This compiles the firmware and web interface into a single binary ready to flash.

The firmware talks to polyverse's staging environment by default. Make variables choose otherwise:

```bash
make build POLYVERSE_ENV=1     # production polyverse
make build POLYVERSE_URL=      # no polyverse
```

`POLYVERSE_URL` is the Supabase project polyverse's `pv-device` function runs in. [PROTOCOL.md](PROTOCOL.md), "polyverse", describes what the device sends and when.

---

## 💾 Flashing the Controller

1. Put the controller in **file storage (BOOTSEL)** mode by holding the **BOOTSEL** button while plugging it in.  
2. Then flash the firmware:

```bash
make flash
```

3. Once flashing completes, the controller reboots and joins the network it is set to. A new or erased board joins the default network built into `src/config.c`.
4. Open `http://neograph-xxxx.local`, where `xxxx` is the board ID's last 4 hex digits (also the device's default name), or its IP address.
5. To have it provide its own WiFi instead, pick the access point button in the Network view and restart it. Its network is then named after the device (for example `794D`), with the password `neoGraph794D`, and its address is `192.168.4.1` unless you set another.

---

## 🧪 Development and Testing

### Build targets

| Target | What it builds |
|---|---|
| `make uidev` | Browser-only UI in `ui/dist/index.html`, with canned controller data. This is the GitHub Pages demo. |
| `make hwdev` | Firmware with the debug UI (console logging kept). |
| `make build` | Release firmware. |
| `make uihw` | The page the release firmware serves, in `ui/dist/index.html`, without building the firmware. |
| `make test` | Runs the C unit tests (polyverse's JSON, HTTP and graph files among them) and checks `PROTOCOL.md`'s examples and the C/JS protocol constants. |
| `make ca-bundle` | Refreshes the root certificates the firmware trusts for polyverse (`src/polyverse/pv_ca.h`) from this computer's store. |
| `make embed-test` | Frames the `uidev` page as polyverse does (`?embed`), hands it a graph and checks it comes back the same, from Save and when asked. Needs Node and Playwright. |
| `make ui-test` | Drives the `uihw` page in a headless browser against a fake device and checks every packet it sends with the firmware's own parsing code. Needs Node and Playwright. |

The UI source is shared; the targets differ only in which marked code they strip from the JS:

| Marker | Wraps | Stripped by |
|---|---|---|
| `//online-start … //online-end`, `//online` | Talking to the controller (WebSocket) | `uidev` |
| `//offline-start … //offline-end`, `//offline` | Stand-ins for the controller (canned data) | `hwdev`, `build` |
| `//debug` | Console logging | `build` |

Markers must end their line: a block marker sits on its own line, and a single-line marker is a trailing comment.

### Test Web Interface Locally

You can test the web interface in your browser without flashing:

```bash
make uidev
```

If you have a hot reload server you can use `entr` to rebuild whenever a file changes and get that reloaded.

```bash
ls ui/content/*.* ui/content/components/* ui/layout.* | entr make uidev
```

---

## 📡 Protocol

[NODES.md](NODES.md) explains every node in the graph: where it is in the add menu, its settings and what it does.

[PROTOCOL.md](PROTOCOL.md) describes the packets between the browser and the device, the config and graph format, and the messages between the two cores. Protocol numbers live in `src/protocol.h` and `ui/content/protocol.js`; use those constants rather than literal values.

---

## 🧩 Typical Workflow

1. **Build and flash** using `make build && make flash`.  
2. **Connect** to the controller’s WiFi network.  
3. **Open** the IP address in your browser.  
4. **Configure** your control setup in the UI.  
5. **Interact** with your hardware — manually or in autonomous mode.

---

## 📄 License

This project is open-source and available under the [MIT License](LICENSE).

## 😀 Credits

Icons used on [svgrepo.com](https://www.svgrepo.com)
- [solar-line-duotone](https://www.svgrepo.com/collection/solar-line-duotone-icons)
- [dazzle-line](https://www.svgrepo.com/collection/dazzle-line-icons)