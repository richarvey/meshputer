# Meshputer

Standalone [MeshCore](https://github.com/meshcore-dev/MeshCore) messenger firmware for two M5Stack devices:

- **Cardputer-Adv** with the Cap LoRa-1262: pocket size, used with its keyboard
- **CoreS3** with a LoRa module and a Faces keyboard: a colour touch screen as well as a keyboard

Use either one on its own with its screen and keyboard, from a browser through the web app it serves over WiFi, or as a companion radio for the MeshCore apps over Bluetooth, WiFi or USB.

![Cardputer-Adv with the Cap LoRa-1262](docs/images/Imagecardp.png)

- [Features](#features)
- [Hardware](#hardware)
- [Install](#install)
- [First setup](#first-setup)
- [Using the Cardputer-Adv](#using-the-cardputer-adv)
- [Using the CoreS3](#using-the-cores3)
- [Web app](#web-app)
- [MeshCore apps and USB](#meshcore-apps-and-usb)
- [Building from source](#building-from-source)
- [Credits](#credits)

## Features

**On both devices**
- Direct messages, channels and room servers, with chat bubbles
- Favourites, and type-to-search in lists
- Radio presets and regions
- Optional sounds for direct messages, channel messages and mentions, with volume control
- QR code to share your contact
- [Web app](#web-app) for chat, device settings and remote management of repeaters, room servers and sensors
- Works with the official MeshCore apps over Bluetooth, WiFi (TCP) and USB
- In sync with MeshCore `companion-v1.19.0` (companion protocol 14): regions, multi-byte path hashes, current radio presets

**Where they differ**

| | Cardputer-Adv | CoreS3 |
|---|---|---|
| Controls | Keyboard | Touch screen and keyboard, also an on-screen keyboard |
| Look | 18 colour themes | 7 accent colours |
| Radio | SX1262 on the Cap LoRa-1262 | RAK3172 on the LoRaWAN-EU868 module |
| GPS | Yes, on the Cap | No |
| Manual radio setup | On the device or in the web app | TX power on the device, the rest in the web app |
| Add channels | In the web app or a MeshCore app | On the device too, and share them by QR code |
| Manage repeaters | In the web app | On the device too |
| Update repeater firmware | No | Over Bluetooth, from an SD card (nRF52 repeaters) |
| Reply to or privately message the sender of a channel message | Reply in the web app | On the device |
| [bitchat](#bitchat) | No | Text, photos and voice messages with the bitchat phone apps nearby |
| Light for private messages | No | LEDs on the base pulse blue |
| Clock | Set by the MeshCore app, web app or GPS | Set by the MeshCore app or web app, and over the internet when on WiFi |

## Hardware

### Cardputer-Adv

- [M5Stack Cardputer-Adv](https://shop.m5stack.com/products/m5stack-cardputer-adv-version-esp32-s3)
- [M5Stack Cap LoRa-1262](https://docs.m5stack.com/en/cap/Cap_LoRa-1262) (SX1262, 863-870 MHz, with GPS). It plugs straight on; no wiring.

### CoreS3

- M5Stack [CoreS3](https://docs.m5stack.com/en/core/CoreS3)
- [Module LoRaWAN-EU868](https://docs.m5stack.com/en/module/Module_LoRaWAN-EU868) (M148, with a RAK3172)
- [Faces Bottom3](https://docs.m5stack.com/en/faces/Faces_Bottom3) base and [Faces Keyboard3](https://docs.m5stack.com/en/faces/Faces_Keyboard3)

The CoreS3 needs some preparation. Do it before you put the stack together, because both switches end up inside it.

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

## Install

Download the firmware for your device from the [Releases page](https://github.com/richarvey/meshputer/releases). The files for one device do not work on the other. Release v1.19.0 has files for the Cardputer-Adv only.

| Device | First install, at `0x0` | Update, at `0x10000` |
|--------|-------------------------|----------------------|
| Cardputer-Adv | `meshputer-<version>-merged.bin` | `meshputer-<version>.bin` |
| CoreS3 | `meshputer-cores3-<version>-merged.bin` | `meshputer-cores3-<version>.bin` |

Connect the device by USB and flash with [esptool](https://docs.espressif.com/projects/esptool/):

```bash
# first install
esptool.py --chip esp32s3 write_flash 0x0 <file>-merged.bin

# update
esptool.py --chip esp32s3 write_flash 0x10000 <file>.bin
```

If the port is not found, start download mode:

- **Cardputer-Adv:** hold the **G0** button while plugging in the USB cable.
- **CoreS3:** hold the reset button until the green LED lights up, then let go.

Contacts, channels, your identity and radio settings are kept by both files. The merged file also resets the on-device UI settings (such as colours and sounds), so use the update file when you already have Meshputer installed.

## First setup

| Step | Cardputer-Adv | CoreS3 |
|------|---------------|--------|
| Set your name | **Settings** (the ☰ icon, top left) → **Public Info** | **Settings → Name** |
| Pick the radio preset your local mesh uses | **Settings → Radio Setup → Choose preset** | **Settings → Preset** |
| Set the region, if your mesh uses one | **Settings → Radio Setup** | **Settings → Region** |
| Send an advert so others can see you | Press **G0** (top right button) | **Settings → Advert nearby** or **Advert to whole mesh** |

That is enough to use it standalone. Optional:

- **Web app:** switch WiFi on and enter your network under **Settings → Connectivity** on the Cardputer, or directly in **Settings** on the CoreS3. The Cardputer restarts and joins the network when you leave that screen; on the CoreS3, tap **Restart to apply WiFi**. WiFi is 2.4 GHz only.
- **MeshCore phone app:** pair over Bluetooth with the PIN, which is on the Cardputer's **PIN** screen, or next to Bluetooth in the CoreS3's **Settings**.

The **region** is the default flood scope, e.g. `uk` for `#uk`. Repeaters use it to decide which flood traffic to forward, so use the name your local mesh has agreed. Leave it blank for none.

## Using the Cardputer-Adv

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

## Using the CoreS3

The CoreS3 starts with the app menu: **MeshCore**, **bitchat** and **Updater**. MeshCore keeps running whichever app is open, so messages still arrive. To return to the menu, tap the four squares at the top left, or press Esc in the chat list.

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

### Keyboard

Everything can be done by touch. These keys on the Faces keyboard work too:

| Key | Action |
|-----|--------|
| Fn + K / M | Up / down: move the selection, scroll a chat |
| Fn + N / $ | Left / right: previous / next tab. Left also goes back from a chat |
| Enter | Open / send / confirm |
| Sym + 0 (Esc) | Back |
| Any letter | Search the list |

### bitchat

Talks to the [bitchat](https://bitchat.free/) apps for iPhone and Android over Bluetooth, without internet, accounts or LoRa. Open bitchat on a phone nearby, and both find each other by themselves. Devices in between pass messages on.

- **#mesh** is for everybody nearby. Tap a person in the list to write to them privately; private messages, photos and voice messages are encrypted end to end
- **Photos:** tap the camera button, take the picture with the camera above the screen, then send it or try again. Tap a photo in a chat to see it on the whole screen
- **Voice messages:** tap the microphone, speak for up to 30 seconds, then tap send, or the cross to throw it away. Tap a voice message to play it. The volume is the one in **Settings → Alerts**
- **Delivery:** "sent" turns into "delivered" when the other phone confirms a private message. Photos and long recordings take up to about 20 seconds. Tap a message that failed to send it again
- **Settings** (the gear): your nickname, your fingerprint to compare with somebody else's, and **Erase everything**, which also gives you a new identity

Good to know:

- While bitchat is open it uses the Bluetooth connection, so the MeshCore phone app is disconnected. It can connect again when you leave bitchat. With **Keep running** on, bitchat stays connected in the background instead.
- Messages, photos and recordings are only kept in memory. They are gone after a restart, and the oldest make room for new ones.
- JPEG and PNG pictures can be shown, GIF, WebP and progressive JPEG can not. Videos and other files, groups, and the channels bitchat has over the internet are not supported.

### Updater

Puts new MeshCore firmware on a repeater over Bluetooth, without taking it down or connecting a cable. It works with **nRF52** repeaters, such as the RAK4631, Heltec T114 and T-Echo. Repeaters with an ESP32, such as the Heltec V3, are updated over their own WiFi instead and do not show up here.

1. Copy the repeater's `.zip` file from the [MeshCore releases](https://github.com/meshcore-dev/MeshCore/releases) to a microSD card (FAT32) and put it in the CoreS3.
2. Open **Updater** and choose the file. It is checked for damage first.
3. Put the repeater in update mode: under **Nodes**, log in to it as admin, then choose **Firmware update mode**. If you do this after choosing the file, you come straight back to the updater.
4. Stay within a few metres, choose the repeater in the list and tap **Update**. Keep both devices on until it is finished.

Good to know:

- The repeater's old firmware is erased first. If the update is interrupted, the repeater does not work until an update succeeds. It keeps waiting for one, so go closer and try again.
- **Make sure the file is for your board.** The updater warns when the names do not match, but it cannot always tell. The wrong firmware can only be repaired with a USB cable.
- Try it first on a repeater you can reach with a cable. MeshCore recommends the [OTAFIX bootloader](https://blog.meshcore.io/2026/04/06/otafix-bootloader) for repeaters that are hard to get to.
- A MeshCore app connected to the CoreS3 over Bluetooth is disconnected while the updater looks for repeaters and during the update.

## Web app

With WiFi connected, open `http://<device address>/` in a browser on the same network and enter the PIN. The page is served by the device itself; no internet connection or install is needed.

| | Cardputer-Adv | CoreS3 |
|---|---|---|
| Address | Settings → Connectivity, next to WiFi | Settings, next to WiFi |
| PIN | **PIN** home screen | Settings, next to Bluetooth |

The web app is the same on both devices. The screenshots below use sample data.

### Chats

![Web app: channel chat with mentions, hop counts and repeat counts](docs/images/web-chat.png)

- Direct messages, channels and room servers, with unread counts
- Click a sender's name to reply with an `@mention`, or type `@` and pick a name. Messages that mention you are highlighted
- Each received message shows how many hops it took and its SNR
- Channel messages you send show how many repeats were heard; direct messages show a delivered tick
- Channel messages typed on the device itself appear here too

### Nodes and remote management

![Web app: repeater page with status after logging in](docs/images/web-node.png)

- Every contact grouped by type, with hop count and last-heard time. Groups collapse, and favourites get their own group
- Star any contact as a favourite. This uses the same flag as the MeshCore apps and the device's own favourites
- Log in to repeaters, room servers and sensors with the guest or admin password, then view status, change settings, change the admin password, reboot, or run any CLI command from the console
- **OTA updates**: put a node into update mode (`start ota`). The firmware file cannot travel over the mesh, so you then upload it from within WiFi range of the node (ESP32: join `MeshCore-OTA`, open `http://192.168.4.1/update`) or Bluetooth range (nRF52 DFU)

### Settings

![Web app: device settings with GPS position](docs/images/web-settings.png)

- Name, position, and whether to share position in adverts
- Use GPS for position, with the live fix shown (coordinates, altitude, satellites). Cardputer only, the CoreS3 setup has no GPS
- Radio preset or manual parameters, TX power, path hash size, region
- Add and remove channels (public `#hashtag` channels, or private ones with a secret key)
- Send adverts, reboot

### Good to know

- Message history in the web app is kept in that browser, not on the device.
- Use one companion at a time (web app, MeshCore app over WiFi, Bluetooth or USB). They share one message queue, so two at once will each receive only some of the messages.
- The page is plain HTTP on your local network, so only use it on a network you trust. Private key export and import are blocked over the web app, and five wrong PINs lock the login for a minute.
- This is an independent web app for this firmware, not the official MeshCore app. It has no map, telemetry graphs, path tracing or contact import/export.

## MeshCore apps and USB

These work the same on both devices.

- **Bluetooth**: pair from the MeshCore app using the PIN shown on the device.
- **WiFi**: in the MeshCore app, connect by TCP to the device's IP address, port `5000`.
- **USB**: plug into a computer and connect with the MeshCore web app (serial connection, Chromium-based browsers) or `meshcore-cli`. Nothing needs enabling on the device. Opening the USB connection restarts the Cardputer, which is normal for this chip.

Because the USB port carries the companion protocol, debug logging over USB is off. For development on the Cardputer, see `variants/m5stack_cardputer/CardputerDebug.h` to turn it on.

## Building from source

You need [PlatformIO](https://platformio.org/).

| Device | Environment |
|--------|-------------|
| Cardputer-Adv | `M5stack_cardputer_cap_lora1262_companion` |
| CoreS3 | `M5stack_cores3_m148_companion` |

```bash
git clone https://github.com/richarvey/meshputer.git
cd meshputer
pio run -e <environment> --target upload
```

To produce the single-file image used for first installs:

```bash
pio run -e <environment> --target mergebin
```

The device-specific code is in `variants/m5stack_cardputer` and `variants/m5stack_cores3`. The web app is a single file shared by both, `variants/m5stack_cardputer/web/index.html`. It is compressed and embedded into the firmware at build time. `M5stack_cores3_m148_uitest` is a development build of the CoreS3 firmware that is driven over USB, see `variants/m5stack_cores3/ui-touch/UIRemote.h`.

Release versions follow the MeshCore firmware version they are built on. Later releases on the same MeshCore version get a number, such as `v1.19.0-2`.

Every pull request, and every push to `master`, is built for both devices by GitHub Actions (`.github/workflows/build.yml`). Pushing a tag such as `v1.19.0` also publishes a release with the firmware files for both devices.

## Credits

- Meshputer is a fork of [MeshCore-Cardputer-ADV](https://github.com/Stachugit/MeshCore-Cardputer-ADV) by **Stachu**, who created the Cardputer keyboard and screen interface this firmware is built on.
- Built on the [MeshCore](https://github.com/meshcore-dev/MeshCore) mesh networking firmware.
- The bitchat app on the CoreS3 follows the protocol of [bitchat](https://github.com/permissionlesstech/bitchat), which is in the public domain. It is not an official bitchat app.
- Cap LoRa-1262 compatibility fixes based on work by [sosprz](https://github.com/sosprz/meshcore-cardputer-adv).

## License

Same license as MeshCore. See [license.txt](license.txt).

The CoreS3 firmware also contains Espressif's audio codec, which PlatformIO downloads when building. It may only be used on Espressif chips, see [its license](variants/m5stack_cores3/media/esp_audio_codec-LICENSE.txt).

## Disclaimer

Meshputer is an independent project and is not affiliated with MeshCore. For questions about the mesh protocol itself, see the MeshCore project.
