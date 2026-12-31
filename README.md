# Meshputer

Standalone [MeshCore](https://github.com/meshcore-dev/MeshCore) messenger firmware for the **M5Stack Cardputer-Adv** with the **Cap LoRa-1262**, and for the **M5Stack CoreS3** with a LoRa module and a Faces keyboard. Use it on its own with its keyboard and screen, from a browser through the web app it serves over WiFi, or as a companion radio for the MeshCore apps over Bluetooth, WiFi or USB.

![Cardputer-Adv with the Cap LoRa-1262](docs/images/Imagecardp.png)

- [Features](#features)
- [Hardware](#hardware)
- [Install](#install)
- [First setup](#first-setup)
- [Using the Cardputer](#using-the-cardputer)
- [M5Stack CoreS3](#m5stack-cores3)
- [Web app](#web-app)
- [MeshCore apps and USB](#meshcore-apps-and-usb)
- [Building from source](#building-from-source)
- [Credits](#credits)

## Features

**On the device**
- Direct messages, channels and room servers, with chat bubbles and message pop-ups
- Separate screens for Contacts, Rooms, Channels, Favourites and Repeaters, with type-to-search
- Favourites for contacts, rooms, repeaters and channels
- Optional beeps for direct messages, channel messages and mentions, with volume control
- Large pairing PIN screen and battery level in the header
- Radio presets, manual radio setup, regions, GPS, 18 colour themes

**Web app (served by the Cardputer over WiFi)**
- Chat with `@mentions`, hop counts, signal quality and a count of repeats heard for your channel messages
- Remote management of repeaters, room servers and sensors, including starting OTA updates
- Full device settings: name, position and GPS, radio, region, channels

**Mesh core**
- In sync with MeshCore `companion-v1.19.0` (companion protocol 14): regions, multi-byte path hashes, current radio presets
- Works with the official MeshCore apps over Bluetooth, WiFi (TCP) and USB

## Hardware

For the CoreS3, see [M5Stack CoreS3](#m5stack-cores3).

- [M5Stack Cardputer-Adv](https://shop.m5stack.com/products/m5stack-cardputer-adv-version-esp32-s3)
- [M5Stack Cap LoRa-1262](https://docs.m5stack.com/en/cap/Cap_LoRa-1262) (SX1262, 863-870 MHz, with GPS). It plugs straight on; no wiring.

## Install

Download the firmware from the [Releases page](https://github.com/richarvey/meshputer/releases). Each release has two files for the Cardputer (the CoreS3 files have `cores3` in their name and do not work on it, see [M5Stack CoreS3](#m5stack-cores3)):

| File | Use it for | Flash address |
|------|------------|---------------|
| `meshputer-<version>-merged.bin` | First install | `0x0` |
| `meshputer-<version>.bin` | Updating an existing install | `0x10000` |

Connect the Cardputer by USB and flash with [esptool](https://docs.espressif.com/projects/esptool/):

```bash
# first install
esptool.py --chip esp32s3 write_flash 0x0 meshputer-<version>-merged.bin

# update
esptool.py --chip esp32s3 write_flash 0x10000 meshputer-<version>.bin
```

If the port is not found, hold the **G0** button while plugging in the USB cable to enter download mode.

Contacts, channels, your identity and radio settings are kept by both files. The merged file also resets the on-device UI settings (theme, sounds, favourite channels, Bluetooth on/off), so use the update file when you already have Meshputer installed.

## First setup

1. Flash the firmware and attach the Cap LoRa-1262.
2. Open **Settings** (the ☰ icon, top left) → **Public Info** and set your name.
3. **Settings → Radio Setup → Choose preset** and pick the preset your local mesh uses. Set the **Region** too if your mesh uses one.
4. Press **G0** (top right button) to send an advert so others can see you.

That is enough to use it standalone. To use the web app, set up WiFi under **Settings → Connectivity**. To use the MeshCore phone app, pair over Bluetooth with the PIN from the PIN screen.

## Using the Cardputer

### Home screens

Left and right cycle through the home screens; the bottom bar shows which one you are on.

| Screen | Shows |
|--------|-------|
| Contacts | People |
| Rooms | Room servers |
| Channels | Group channels (a dot marks unread messages) |
| Favourites | Everything you have starred, of any type |
| Repeaters | Repeaters and sensors |
| PIN | The pairing PIN in large digits, and the web app address |

Favourites are marked with `*` and listed first. Start typing on any list to filter it.

### Keys

The arrows are the orange legends on the `;` `.` `,` `/` keys. They work with or without **Fn** on the home screens.

| Key | Action |
|-----|--------|
| ↑ ↓ | Move selection (up from the first item selects ☰ Settings) |
| ← → | Previous / next home screen |
| Enter | Open / send / select |
| Tab | Add or remove a favourite |
| Fn + Esc, or Opt | Back |
| Fn + Del | On the home screens: delete the selected contact or channel, after a question. Everywhere else: back |
| Fn + ↑ / ↓ | Scroll messages while typing |
| Backspace | Delete (hold to clear) |
| G0 | Send an advert |

### Settings

| Menu | What is in it |
|------|---------------|
| Public Info | Name, QR code of your contact, share position in adverts |
| Radio Setup | GPS on/off, radio presets, manual frequency / bandwidth / SF / CR / TX power, region |
| Connectivity | Bluetooth on/off, WiFi on/off, WiFi network and password |
| Sounds | Beeps for direct messages, channel messages and mentions (all off by default), volume |
| Theme | Brightness and 18 colour schemes |
| Other | Screen sleep timeout, factory reset |
| Device Info | Name, battery, GPS position, radio settings, uptime |

Notes:
- **Region** is the default flood scope, e.g. `uk` for `#uk`. Repeaters use it to decide which flood traffic to forward, so use the name your local mesh has agreed. Leave it blank for none.
- **WiFi** is 2.4 GHz only. Changes are applied when you leave the Connectivity screen: the device restarts and joins the network. The WiFi row then shows the address to open in a browser.
- In the WiFi name and password editors, hold **Fn** to type the characters on the arrow keys (`;` `,` `.` `/`).
- A **mention** is a message containing `@[your name]`, which is what the web app and the MeshCore apps send.

<details>
<summary>Device screenshots</summary>

These were taken before the home screens were reorganised, so the bottom bar looks different now.

| Chat | Settings | Public Info |
|------|----------|-------------|
| ![Chat](docs/images/Chat.bmp) | ![Settings](docs/images/Settings.bmp) | ![Public Info](docs/images/Publicinfo.bmp) |

| Radio Setup | Choose Preset | Manual Setup |
|-------------|---------------|--------------|
| ![Radio Setup](docs/images/RadioSetup.bmp) | ![Choose Preset](docs/images/ChoosePreset.bmp) | ![Manual Setup](docs/images/ManualSetup.bmp) |

| Theme | Device Info |
|-------|-------------|
| ![Theme](docs/images/Theme.bmp) | ![Device Info](docs/images/DeviceInfo.bmp) |

</details>

## M5Stack CoreS3

The same MeshCore companion with its own touch and colour interface. Bluetooth, WiFi, USB and the [web app](#web-app) work as described for the Cardputer. The PIN is under **Settings**, next to Bluetooth, and the web address next to WiFi.

### What you need

- M5Stack [CoreS3](https://docs.m5stack.com/en/core/CoreS3)
- [Module LoRaWAN-EU868](https://docs.m5stack.com/en/module/Module_LoRaWAN-EU868) (M148, with a RAK3172)
- [Faces Bottom3](https://docs.m5stack.com/en/faces/Faces_Bottom3) base and [Faces Keyboard3](https://docs.m5stack.com/en/faces/Faces_Keyboard3). There is an on-screen keyboard too

### Set up the hardware

Do this before you put the stack together, because both switches end up inside it.

1. **LoRa module switches:** turn 2, 7 and 12 **on** and all others **off**.
2. **LED switch on the Faces Bottom3's circuit board** (marked SELECTION): set it to **Core**. The position marked Core2/CoreS3 connects the LEDs to the pin that resets the LoRa module, and they stay dark.
3. **LoRa module firmware:** the module must run MeshCore's KISS modem firmware instead of its factory firmware, see below. Until it does, the CoreS3 reports that the radio is missing.

<details>
<summary>Putting the KISS modem firmware on the LoRa module</summary>

This replaces the factory AT firmware, so save a copy of that first if you may want to go back.

1. Build it from the [MeshCore](https://github.com/meshcore-dev/MeshCore) repository: `pio run -e RAK_3x72_kiss_modem`.
2. Start the RAK3172's built-in bootloader: connect BOOT0 to 3.3 V (pins 1 and 2 of header JP2 on the module) and reset the module.
3. Write the firmware to address `0x08000000` over the module's serial port (115200 baud, 8 data bits, even parity, 1 stop bit) with a tool for the STM32 serial bootloader, such as STM32CubeProgrammer, and a 3.3 V USB serial adapter. With the switches set as above, the module receives on the M5-Bus pin of CoreS3 GPIO 17, sends on GPIO 18, and is reset by pulling GPIO 5 low.
4. Remove the BOOT0 connection and reset the module.

</details>

### Install

| File | Use it for | Flash address |
|------|------------|---------------|
| `meshputer-cores3-<version>-merged.bin` | First install | `0x0` |
| `meshputer-cores3-<version>.bin` | Updating an existing install | `0x10000` |

Flash them with the same `esptool` commands as for the Cardputer. If the port is not found, hold the CoreS3's reset button until the green LED lights up, then let go to enter download mode.

Then open **Settings**, set your name and pick the radio preset your local mesh uses. Send an advert so others can see you.

### Using it

| Tab | Shows |
|-----|-------|
| Chats | Channels, rooms, favourites and everyone you have exchanged messages with |
| Contacts | People and room servers. People appear once their advert has been heard |
| Nodes | Repeaters and sensors. Tap one, then **Manage**, to look after it |
| Settings | Name, adverts, QR code, radio, connections, display, alerts |

- **Add a channel:** tap **+** in Chats to join a `#hashtag` channel, join a private one with its key, or create one. **Share** in a channel's ⋮ menu shows its QR code and key
- **Channel messages:** tap one to reply with a mention, or to message its sender privately if they are in your contacts
- **Hold** an entry in a list for its menu: favourite, forget path, delete
- **Search:** tap the magnifying glass, or just type on the keyboard
- **Manage a repeater, room server or sensor:** log in with its password to see its status (battery, noise, traffic). As admin you can also list its neighbours, send an advert, set its clock, change its settings, change passwords, reboot it, or type any command in the console. Passwords are not kept on the CoreS3
- **Battery:** a lightning bolt on the battery symbol shows that it is on USB power or on the base's magnetic charger. **Settings → Information** tells which, and on USB also whether it is still charging or full. The base does not report its charger, so it is recognised by the jump in battery voltage: the bolt takes a few seconds, and stays away if the CoreS3 was already on the charger when it was switched on, restarted or unplugged from USB
- **Message light:** the LEDs on the base pulse blue when a private message arrives, until you touch the screen or a key. Turn it off under **Settings → Alerts**
- **Clock:** set over the internet when WiFi is connected, and kept while the device is off as long as its clock has power

## Web app

With WiFi connected, open `http://<device address>/` in a browser on the same network and enter the PIN from the Cardputer's **PIN** screen. The page is served by the Cardputer itself; no internet connection or install is needed.

The screenshots below use sample data.

### Chats

![Web app: channel chat with mentions, hop counts and repeat counts](docs/images/web-chat.png)

- Direct messages, channels and room servers, with unread counts
- Click a sender's name to reply with an `@mention`, or type `@` and pick a name. Messages that mention you are highlighted
- Each received message shows how many hops it took and its SNR
- Channel messages you send show how many repeats were heard; direct messages show a delivered tick
- Channel messages typed on the Cardputer's own keyboard appear here too

### Nodes and remote management

![Web app: repeater page with status after logging in](docs/images/web-node.png)

- Every contact grouped by type, with hop count and last-heard time. Groups collapse, and favourites get their own group
- Star any contact as a favourite. This uses the same flag as the MeshCore apps and the Cardputer's own Favourites screen
- Log in to repeaters, room servers and sensors with the guest or admin password, then view status, change settings, change the admin password, reboot, or run any CLI command from the console
- **OTA updates**: put a node into update mode (`start ota`). The firmware file cannot travel over the mesh, so you then upload it from within WiFi range of the node (ESP32: join `MeshCore-OTA`, open `http://192.168.4.1/update`) or Bluetooth range (nRF52 DFU)

### Settings

![Web app: device settings with GPS position](docs/images/web-settings.png)

- Name, position, and whether to share position in adverts
- Use GPS for position, with the live fix shown (coordinates, altitude, satellites)
- Radio preset or manual parameters, TX power, path hash size, region
- Add and remove channels (public `#hashtag` channels, or private ones with a secret key)
- Send adverts, reboot

### Good to know

- Message history in the web app is kept in that browser, not on the device.
- Use one companion at a time (web app, MeshCore app over WiFi, Bluetooth or USB). They share one message queue, so two at once will each receive only some of the messages.
- The page is plain HTTP on your local network, so only use it on a network you trust. Private key export and import are blocked over the web app, and five wrong PINs lock the login for a minute.
- This is an independent web app for this firmware, not the official MeshCore app. It has no map, telemetry graphs, path tracing or contact import/export.

## MeshCore apps and USB

- **Bluetooth**: pair from the MeshCore app using the PIN on the PIN screen.
- **WiFi**: in the MeshCore app, connect by TCP to the device's IP address, port `5000`.
- **USB**: plug into a computer and connect with the MeshCore web app (serial connection, Chromium-based browsers) or `meshcore-cli`. Nothing needs enabling on the device. Opening the USB connection restarts the Cardputer, which is normal for this chip.

Because the USB port carries the companion protocol, debug logging over USB is off in this build. See `variants/m5stack_cardputer/CardputerDebug.h` to turn it on for development.

## Building from source

You need [PlatformIO](https://platformio.org/).

```bash
git clone https://github.com/richarvey/meshputer.git
cd meshputer
pio run -e M5stack_cardputer_cap_lora1262_companion --target upload
```

For the CoreS3, use the environment `M5stack_cores3_m148_companion` instead. `M5stack_cores3_m148_uitest` is a development build that is driven over USB, see `variants/m5stack_cores3/ui-touch/UIRemote.h`.

To produce the single-file image used for first installs:

```bash
pio run -e M5stack_cardputer_cap_lora1262_companion --target mergebin
```

The web app is a single file, `variants/m5stack_cardputer/web/index.html`. It is compressed and embedded into the firmware at build time.

Release versions follow the MeshCore firmware version they are built on.

Every push is built by GitHub Actions (`.github/workflows/build.yml`). Pushing a tag such as `v1.19.0` also publishes a release with the firmware files for both devices.

## Credits

- Meshputer is a fork of [MeshCore-Cardputer-ADV](https://github.com/Stachugit/MeshCore-Cardputer-ADV) by **Stachu**, who created the Cardputer keyboard and screen interface this firmware is built on.
- Built on the [MeshCore](https://github.com/meshcore-dev/MeshCore) mesh networking firmware.
- Cap LoRa-1262 compatibility fixes based on work by [sosprz](https://github.com/sosprz/meshcore-cardputer-adv).

## License

Same license as MeshCore. See [license.txt](license.txt).

## Disclaimer

Meshputer is an independent project and is not affiliated with MeshCore. For questions about the mesh protocol itself, see the MeshCore project.
