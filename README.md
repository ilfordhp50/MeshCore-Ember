# Ember

**Ember: a graphical firmware for MeshCore, with themes, clocks and more.**

Ember is an unofficial firmware built on the MeshCore 1.19.0 companion (Bluetooth) firmware, for boards built on the **Heltec T114** (nRF52840 with a 240×135 ST7789 color screen). It gives the screen full color and adds clocks, fades and other extras. The radio, Bluetooth, contacts and messaging are stock MeshCore, and it works with the official MeshCore apps.

Builds are named by board, not by the product it's sold in:

| Board (build) | Sold as, for example |
| --- | --- |
| **Heltec T114** (with the color screen) | Heltec Mesh Node T114, Muzi H2T |

For boards with a one-color 128×64 OLED (Wio Tracker L1: Meshnology N37, L1 Pro, L1 1W), see **Ember Mono** on the [`ember-mono`](../../tree/ember-mono) branch.

<img src="docs/ember/ember-boot.gif" width="480" alt="Ember boot screen with an animated flame">

| Version | Status | What it adds |
| --- | --- | --- |
| **0.3** | Pre-release | Flip and nixie clock styles, envelope message counter, Nixie theme, animated Ember boot screen |
| 0.2 | Folded into 0.3 | Charging clock, 12-hour clock with daylight saving, time zone page, holiday themes, breathing backlight and LED, smooth fades, upside-down screen, time from repeaters |
| 0.1 | Released as "H2T color themes" | Full-color screen, 9 themes, Theme page |

All settings are changed on the device itself: **short-press** to move between pages, **long-press** to change the setting shown. Every setting is saved and survives a reboot.

## Download and flash

Get the files from the [releases page](../../releases):

| File | Use it for |
| --- | --- |
| `Ember-0.3.0-T114.zip` | Web flasher (Custom Firmware) or the nRF Device Firmware Update phone app |
| `Ember-0.3.0-T114.uf2` | Drag-and-drop onto the device's USB drive |

**Before you flash:** in the MeshCore app, use **Export Config** with everything checked and keep the file somewhere safe. It includes your private key, so don't share it.

**Web flasher (easiest)**
1. Plug the device into your computer and open [flasher.meshcore.io](https://flasher.meshcore.io) in Chrome or Edge.
2. Click **Custom Firmware** and choose `Ember-0.3.0-T114.zip`.
3. Pick the device's serial port. Leave **Erase** off.
4. Wait for it to finish. The device reboots by itself.

If it fails with "Read timeout", put the device into update mode first (**Enter DFU** on the device, or double-tap reset), click **Retry**, and pick the port that just appeared.

**Drag and drop (.uf2)**
1. Use **Enter DFU** on the device, or double-tap the reset button.
2. A USB drive appears (something like `HT-n5262`).
3. Drag `Ember-0.3.0-T114.uf2` onto it. The device reboots when it's done.

**Going back to stock:** flash the official Heltec T114 companion firmware from flasher.meshcore.io the same way. Nothing else needs undoing.

## Color themes

The screen draws in real color, and 15 themes recolor every page: header, text, alerts, pop-ups, icons and page dots.

| Theme | Look |
| --- | --- |
| Default | Black background, navy header, white text, yellow alerts |
| Bluesky | Light blue background, dark blue text |
| eInk | Off-white background, black text |
| Pager | Olive LCD green with dark text |
| Orange | Orange on black |
| Night | Dim red on black, easy on the eyes after dark |
| Phosphor | Green on black, like an old terminal |
| Space | Deep purple with lavender and pink |
| Magenta | Magenta on black |
| Christmas | Pine green background, red header, gold accents |
| Candy Cane | White background, red and green |
| Frost | Icy blues |
| Hanukkah | Deep blue with gold and silver |
| New Year | Black and gold |
| Nixie | Warm nixie-tube orange on near-black |

<img src="docs/h2t/themes-preview.png" width="600" alt="Themes on the H2T home screen">

**To change:** short-press to the **Theme** page, then long-press to step to the next theme. Battery use is the same for every theme: the backlight draws the same power whatever colors are shown.

## Charging clock

While the device is on USB power, the screen fades to a clock instead of switching off when it times out. It also appears when you plug in with the screen off.

<img src="docs/ember/ember-clocks.png" width="720" alt="Classic, flip and nixie clock styles, wide and tall">

It shows:
- Charge level with a lightning bolt, or "Full" with a plug icon at about 95%
- The time, with AM/PM, and the day and date
- An **envelope with the unread message count** at the top right: dim at 0, lit in the theme's alert color when you have messages
- Nodes heard in the last hour and the last one heard with its signal (classic styles)
- A charge bar along the bottom edge

**Styles** (long-press on the **Charging clock** page to cycle):

| Style | What it is |
| --- | --- |
| Wide / Tall | Large digits; Tall is for the device standing on its end |
| Flip / Tall flip | Split-flap cards that flip over when the minute changes |
| Nixie / Tall nixie | Glowing nixie tubes with honeycomb mesh and faint unlit digits; the new digit flickers on each minute |
| Off | Stock behavior: the screen switches off |

In 12-hour mode the flip and nixie styles leave the first card or tube blank before 10:00, like the real thing. If a Tall clock reads sideways the wrong way, turn on **Upside down** on the Screen page.

**Brightness:** low during the day and much lower from 10 PM to 7 AM. Press any button to return to the normal screens at full brightness; unplugging also returns to normal.

## New messages while charging

A message that arrives while the clock is showing makes the backlight breathe, slowly brightening and dimming. At night the peak stays low so it doesn't light up a dark room.

- **Phone connected:** the clock stays up and breathes for about a minute, then clears by itself, since your phone has the message.
- **Phone not connected:** the message preview opens as usual. Back on the clock, it keeps breathing until you press a button.

## Breathing red LED

On USB power the small red transmit LED fades in and out instead of only flashing: a slow breathe normally, faster and brighter with unread messages, and dark at night unless there are unread messages. On battery it flashes as stock. Turn it off with **LED on USB → Normal**. (The steady red charging light is hardware and can't be changed.)

## Clock, time zone and daylight saving

The home page and the clock show local time, 12-hour by default. The device gets the time from the MeshCore app whenever your phone connects.

- **Clock page:** 12h + DST, 12h, 24h + DST, 24h.
- **Daylight saving** follows the US/Canada rules and only applies to North American zones (Newfoundland through Alaska). Choose a setting without DST in Arizona.
- **Time zone page:** US zones first (Pacific, Mountain, Central, Eastern, Alaska, Hawaii), then every other offset. Pick your standard-time zone (Pacific = UTC-8) and leave daylight saving to the Clock page.

## Smooth fades

Screens fade instead of snapping: into and out of the charging clock, waking up, flipping pages, the boot screen, and the screen switching off on battery. A button press or a new message during a fade-out cancels it.

## Upside-down screen

The **Screen** page rotates everything 180 degrees, for left-handed use or a device mounted the other way up.

## Time from repeaters (optional, off by default)

Lets the device set its clock from nearby repeaters when your phone hasn't connected since it restarted. Because many repeaters have wrong clocks, it is strictly limited: two different repeaters must agree within 2 minutes, it only moves the clock forward and never past 2035, it runs at most once per restart, and never after the app has connected.

## Settings reference

The new pages come after the stock ones, just before Hibernate.

| Page | Options | Default | Console command |
| --- | --- | --- | --- |
| Theme | 15 themes | Default | `set ui.theme 0`-`14` |
| Clock | 12h + DST, 12h, 24h + DST, 24h | 12h + DST | `set ui.clock24 0/1`, `set ui.dst 0/1` |
| Time zone | US zones, then all offsets | UTC | `set tz.offset -8` |
| Time from repeaters | Off, On | Off | `set ui.rpt_time 0/1` |
| LED on USB | Breathe, Normal | Breathe | `set ui.led_breathe 0/1` |
| Charging clock | Wide, Tall, Flip, Tall flip, Nixie, Tall nixie, Off | Wide | `set ui.charge_clock 0`-`6` |
| Screen | Normal, Upside down | Normal | `set ui.flip 0/1` |

Console commands only work in MeshCore's rescue mode or from an app's CLI; the pages are the easy way.

## FAQ

**The clock is hours off.** The time zone is still UTC. Set it on the Time zone page.

**The clock shows "--:--" and "Waiting for time".** Connect the MeshCore app once, or turn on Time from repeaters.

**The clock is an hour off in summer.** Check the Clock page shows "+ DST" and the Time zone page shows your standard-time zone.

**The charging clock never appears.** Check the Charging clock page isn't Off and that the cable delivers power. It appears when the screen times out.

**Does any of this use more battery?** On battery, no: the extras only run on USB power.

**Will my contacts, channels and settings survive?** Yes, as long as Erase is left off. Export your config first anyway.

**Can this brick my device?** Very unlikely. Flashing replaces the firmware, not the bootloader. If the screen stays blank, double-tap reset to get back to update mode.

**Is this official MeshCore?** No. It's an unofficial fork of MeshCore 1.19.0, built with Claude, with every change checked by independent review passes. The radio and messaging code is unchanged.

## For developers

- `ST7789Display` gets an optional 4-bit indexed color framebuffer (`-D ST7789_COLOR_FB=1`) with a canvas API (text, bitmaps, ellipses, polygons, glyph effects, portrait mode). Only changed rows are sent to the panel.
- `companion-new/Themes.h` maps themes onto the existing `UIColor` roles (`-D UI_THEMES=1`). Settings are saved in the node prefs.
- Enabled for `Heltec_t114_companion_radio_ble` and `_usb`; other boards are unchanged.

Build it yourself: `pio run -e Heltec_t114_companion_radio_ble`

---

## About MeshCore

MeshCore is a lightweight, portable C++ library that enables multi-hop packet routing for embedded projects using LoRa and other packet radios. It is designed for developers who want to create resilient, decentralized communication networks that work without the internet.

## 🔍 What is MeshCore?

MeshCore now supports a range of LoRa devices, allowing for easy flashing without the need to compile firmware manually. Users can flash a pre-built binary using tools like Adafruit ESPTool and interact with the network through a serial console.
MeshCore provides the ability to create wireless mesh networks, similar to Meshtastic and Reticulum but with a focus on lightweight multi-hop packet routing for embedded projects. Unlike Meshtastic, which is tailored for casual LoRa communication, or Reticulum, which offers advanced networking, MeshCore balances simplicity with scalability, making it ideal for custom embedded solutions, where devices (nodes) can communicate over long distances by relaying messages through intermediate nodes. This is especially useful in off-grid, emergency, or tactical situations where traditional communication infrastructure is unavailable.

## ⚡ Key Features

* Multi-Hop Packet Routing
  * Devices can forward messages across multiple nodes, extending range beyond a single radio's reach.
  * Supports up to a configurable number of hops to balance network efficiency and prevent excessive traffic.
  * Nodes use fixed roles where "Companion" nodes are not repeating messages at all to prevent adverse routing paths from being used.
* Supports LoRa Radios – Works with Heltec, RAK Wireless, and other LoRa-based hardware.
* Decentralized & Resilient – No central server or internet required; the network is self-healing.
* Low Power Consumption – Ideal for battery-powered or solar-powered devices.
* Simple to Deploy – Pre-built example applications make it easy to get started.

## 🎯 What Can You Use MeshCore For?

* Off-Grid Communication: Stay connected even in remote areas.
* Emergency Response & Disaster Recovery: Set up instant networks where infrastructure is down.
* Outdoor Activities: Hiking, camping, and adventure racing communication.
* Tactical & Security Applications: Military, law enforcement, and private security use cases.
* IoT & Sensor Networks: Collect data from remote sensors and relay it back to a central location.

## 🚀 How to Get Started

- Watch the [MeshCore QuickStart Playlist](https://www.youtube.com/watch?v=iaFltojJrAc&list=PLshzThxhw4O4WU_iZo3NmNZOv6KMrUuF9) by The Comms Channel
- Watch the [MeshCore Technical Presentation](https://www.youtube.com/watch?v=OwmkVkZQTf4) by Liam Cottle.
- Read through our [Frequently Asked Questions](./docs/faq.md) and [Documentation](https://docs.meshcore.io).
- Flash the MeshCore firmware on a supported device.
- Connect with a supported client.

For developers:

- Install [PlatformIO](https://docs.platformio.org) in [Visual Studio Code](https://code.visualstudio.com).
- Clone and open the MeshCore repository in Visual Studio Code.
- For the LilyGO T3 STM32, see the [board build and flashing guide](./variants/lilygo_t3_stm32/README.md).
- See the example applications you can modify and run:
  - [Companion Radio](./examples/companion_radio) - For use with an external chat app, over BLE, USB or Wi-Fi.
  - [KISS Modem](./examples/kiss_modem) - Serial KISS protocol bridge for host applications. ([protocol docs](./docs/kiss_modem_protocol.md))
  - [Simple Repeater](./examples/simple_repeater) - Extends network coverage by relaying messages.
  - [Simple Room Server](./examples/simple_room_server) - A simple BBS server for shared Posts.
  - [Simple Secure Chat](./examples/simple_secure_chat) - Secure terminal based text communication between devices.
  - [Simple Sensor](./examples/simple_sensor) - Remote sensor node with telemetry and alerting.

The Simple Secure Chat example can be interacted with through the Serial Monitor in Visual Studio Code, or with a Serial USB Terminal on Android.

## ⚡️ MeshCore Flasher

We have prebuilt firmware ready to flash on supported devices.

- Launch https://meshcore.io/flasher
- Select a supported device
- Flash one of the firmware types:
  - Companion, Repeater or Room Server
- Once flashing is complete, you can connect with one of the MeshCore clients below.

## 📱 MeshCore Clients

**Companion Firmware**

The companion firmware can be connected to via BLE, USB or Wi-Fi depending on the firmware type you flashed.

- Web: https://app.meshcore.nz
- Android: https://play.google.com/store/apps/details?id=com.liamcottle.meshcore.android
- iOS: https://apps.apple.com/us/app/meshcore/id6742354151?platform=iphone
- NodeJS: https://github.com/liamcottle/meshcore.js
- Python: https://github.com/fdlamotte/meshcore-cli

**Repeater and Room Server Firmware**

The repeater and room server firmware can be set up via USB in the web config tool.

- https://config.meshcore.io

They can also be managed via LoRa in the mobile app by using the Remote Management feature.

## 🛠 Hardware Compatibility

MeshCore is designed for devices listed in the [MeshCore Flasher](https://meshcore.io/flasher)

## 📜 License

MeshCore is open-source software released under the MIT License. You are free to use, modify, and distribute it for personal and commercial projects.

## Contributing

Please submit PR's using 'dev' as the base branch!
For minor changes just submit your PR and we'll try to review it, but for anything more 'impactful' please open an Issue first and start a discussion. It is better to sound out what it is you want to achieve first, and try to come to a consensus on what the best approach is, especially when it impacts the structure or architecture of this codebase.

Here are some general principles you should try to adhere to:
* Keep it simple. Please, don't think like a high-level lang programmer. Think embedded, and keep code concise, without any unnecessary layers.
* No dynamic memory allocation, except during setup/begin functions.
* Use the same brace and indenting style that's in the core source modules. (A .clang-format is probably going to be added soon, but please do NOT retroactively re-format existing code. This just creates unnecessary diffs that make finding problems harder)

Help us prioritize! Please react with thumbs-up to issues/PRs you care about most. We look at reaction counts when planning work.

### Running unit tests

To run unit tests, run the following command:

```bash
pio test --environment native --verbose
```

## Road-Map / To-Do

There are a number of fairly major features in the pipeline, with no particular time-frames attached yet. In very rough chronological order:
- [X] Companion radio: UI redesign
- [X] Repeater + Room Server: add ACL's (like Sensor Node has)
- [X] Standardise Bridge mode for repeaters
- [ ] Repeater/Bridge: Standardise the Transport Codes for zoning/filtering
- [X] Core + Repeater: enhanced zero-hop neighbour discovery
- [ ] Core: round-trip manual path support
- [ ] Companion + Apps: support for multiple sub-meshes (and 'off-grid' client repeat mode)
- [ ] Core + Apps: support for LZW message compression
- [ ] Core: dynamic CR (Coding Rate) for weak vs strong hops
- [ ] Core: new framework for hosting multiple virtual nodes on one physical device
- [ ] V2 protocol spec: discussion and consensus around V2 packet protocol, including path hashes, new encryption specs, etc

## 📞 Get Support

- Report bugs and request features on the [GitHub Issues](https://github.com/meshcore-dev/meshcore/issues) page.
- Find additional guides and components on [my site](https://buymeacoffee.com/ripplebiz).
- Join [MeshCore Discord](https://meshcore.gg) to chat with the developers and get help from the community.
