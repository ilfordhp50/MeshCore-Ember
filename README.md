# Ember Mono

**Ember for 128×64 mono OLED devices: clocks, a drifting standby screen and graphical pages, built on MeshCore.**

This branch is Ember for boards built on the **Seeed Wio Tracker L1** (nRF52840 with an SH1106 128×64 one-color OLED). Builds are named by board, not by the product it's sold in:

| Board (build) | Sold as, for example |
| --- | --- |
| **Wio Tracker L1** | Meshnology N37, Seeed Wio Tracker L1, Wio Tracker L1 Pro |
| **Wio Tracker L1 1W** | Seeed Wio Tracker L1 Pro 1W |

There are no color themes on a one-color screen, so this version has the clock and page features. The color version for the **Heltec T114** board (sold as the Muzi H2T, among others) is on the [`h2t-color-themes`](../../tree/h2t-color-themes) branch.

It's an unofficial firmware built on the MeshCore 1.19.0 companion (Bluetooth) firmware. The radio, Bluetooth, contacts and messaging are stock MeshCore, and it works with the official MeshCore apps.

> **Status: test build (0.1-test).** Use it if you're comfortable flashing and going back to stock.

<img src="docs/ember-mono/ember-mono-screens.png" width="720" alt="Ember Mono boot screen, classic and flip standby clocks, Radio, GPS and Recently heard pages">

## Download and flash

Get the files from the [releases page](../../releases) (look for **Ember Mono**):

| File | Board |
| --- | --- |
| `Ember-Mono-0.1-WioTrackerL1.zip` / `.uf2` | Wio Tracker L1 (N37, L1, L1 Pro) |
| `Ember-Mono-0.1-WioTrackerL1-1W.zip` / `.uf2` | Wio Tracker L1 1W |

1. In the MeshCore app, use **Export Config** first and keep the file safe.
2. Open [flasher.meshcore.io](https://flasher.meshcore.io), choose **Custom Firmware**, pick the `.zip` for your board and leave **Erase** off.
3. Or put the device in update mode and drag the `.uf2` onto the USB drive that appears.

To go back, flash the official Wio Tracker L1 companion firmware from flasher.meshcore.io the same way.

## What it adds

**Standby clock (screensaver).** When the screen times out, it dims to a clock instead of switching off.
- **Classic** (large digits) or **Flip** (outlined flip cards that flip over each minute).
- The whole clock, with battery, envelope and date, **glides slowly around the screen** and bounces off the edges (**Clock drift speed** 1-5). It looks like a screensaver and spreads wear across the OLED to avoid burn-in.
- Runs at low contrast, and lower from 10 PM to 7 AM.
- **On USB only** by default. Turn on **Clock on battery** to show it on battery too (uses more battery than switching the screen off).
- **Envelope with unread count**: an outline when there's nothing new, filled when you have messages. A new message also makes the screen gently pulse (on battery, for 2 minutes).

**Graphical pages**
- **Radio:** frequency, TX power, BW/SF/CR chips, a noise-floor gauge and a 10-minute noise graph.
- **GPS:** fix status, satellite count with bars, latitude, longitude and altitude.
- **Recently heard:** one row per node, newest first, with a type icon (repeater, companion, room, sensor), signal bars for nodes heard directly or hop count for relayed ones, and age (newest highlighted).

**Also included**
- Animated 1-bit Ember boot screen
- 12-hour or 24-hour clock with US/Canada daylight saving, and a **Time zone** page
- **Time from repeaters** (optional, off by default): sets the clock from two agreeing repeaters when the phone hasn't connected
- **LED on USB:** the LED breathes slowly while on USB, faster with unread messages, and stays dark at night
- Contrast fades between screens
- **Screen:** rotate 180°

## Settings

The new pages come after the stock ones. Move with the joystick and **press it in** to change the setting shown.

| Page | Options | Default |
| --- | --- | --- |
| Clock | 12h + DST, 12h, 24h + DST, 24h | 12h + DST |
| Time zone | US zones first, then all offsets | UTC |
| Time from repeaters | Off, On | Off |
| LED on USB | Breathe, Normal | Breathe |
| Standby clock | Classic, Flip, Off | Classic |
| Clock on battery | Off, On | Off |
| Clock drift speed | 1 (slowest, 1 px / 30 s) to 5 (fastest, 1 px / s) | 3 (1 px / 5 s) |
| Screen | Normal, Upside down | Normal |

Set your **Time zone** first, or the clock will show UTC.

## For developers

- Enabled with `-D UI_MONO=1` on the `WioTrackerL1_companion_radio_ble/_usb` and `WioTrackerL1-1W_companion_radio_ble` builds. Shared Ember code is used by both the color (`UI_THEMES`) and mono builds; other boards are unchanged.
- `SH1106Display` gains contrast-as-brightness, 180° rotation and access to Adafruit GFX drawing. Clock digits and the wordmark are generated from Liberation Sans (SIL OFL).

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
