# Eight keys and a dial for digital art

How much of a keyboard do you actually need when you’re drawing? I built a Bluetooth and USB controller around the nRF52840 with eight hot-swap keys, a dial and a little OLED that tells you which profile you’re using.

<img src="docs/images/working-prototype.png" alt="Working controller on my desk" width="350"> <img src="docs/images/assembled-pcb.png" alt="My assembled two-layer board" width="350">

I designed the PCB and enclosure and wrote the C++ firmware. It works over USB or Bluetooth and remembers three Bluetooth devices.

An animation student at San José State is testing it. Before I change the layout, I want to know which shortcuts they actually reach for, what feels better on the dial, and when they still go back to the keyboard.

## Getting the first board running

I used a Raspberry Pi Zero as a temporary programmer and debugger. Once I had the nRF52840 target configured correctly, I tested the peripherals one at a time.

One problem was hiding in the board configuration. The firmware was initializing P0.29 and P0.30 differently from how I’d wired I²C. I corrected the pin mapping and got the bus working.

## What it can do

- Eight keys in a 2×4 matrix with separate tap and hold actions, macros, media controls, mouse actions and MIDI
- USB and Bluetooth HID with three saved Bluetooth hosts
- Profile and settings persistence in internal flash using JSON
- Rotary-encoder acceleration and multiple encoder modes per profile
- An SSD1306 interface for profiles, settings, pairing, and battery state
- DRV2605L haptics, eight addressable LEDs, LiPo charging, and VBUS sensing
- A browser-based serial configuration interface in [`firmware/NRFMacroController/site.html`](firmware/NRFMacroController/site.html)

## System architecture

```mermaid
flowchart LR
    A["2×4 key matrix"] --> I["InputEngine"]
    B["Encoder + side buttons"] --> I
    I --> Q["RTOS event queue"]
    Q --> S["StateManager"]
    S --> F["LittleFS profiles + settings"]
    Q --> O["OutputEngine"]
    O --> U["USB HID"]
    O --> L["BLE HID"]
    O --> H["DRV2605L haptics"]
    S --> D["OLED + RGB UI"]
    C["Browser configurator"] <--> S
```

## Hardware

The PCB is built around a Raytac MDBT50Q nRF52840 module and includes:

- Eight Kailh hot-swap switch sockets and SK6812-compatible LEDs
- EC11 rotary encoder and two side buttons
- USB-C, battery connector, charging and power circuitry, and test points
- OLED and haptic-driver connections on I²C
- Battery-level and VBUS-sense inputs for power-aware UI behavior

### Current nRF52840 schematic

The schematic below is exported from the checked-in KiCad source. It shows the Raytac MDBT50Q nRF52840 module, USB interface, battery charging and protection, haptic driver, key matrix, RGB LEDs, OLED I²C interface, rotary encoder, and side buttons.

[![nRF52840 controller schematic](docs/images/nrf52840-schematic.png)](docs/schematics/nrf52840-controller-schematic.pdf)

## Firmware

The firmware separates input scanning, persistent state, output routing, and UI work. Input events move through an RTOS queue, while the state manager owns profiles and settings and the output engine handles HID, BLE, and haptic behavior.

- USB and Bluetooth keyboard, mouse, media, and MIDI actions
- Tap/hold layers and macros with up to eight steps
- Profile discovery and JSON persistence in internal flash
- Three Bluetooth device slots with pairing and bond management
- Encoder modes with pace-based acceleration
- OLED menus, profile carousel, pairing UI, and battery display
- Configurable RGB feedback, haptic strength, OS mode, and low-power behavior

### Build

The checked-in firmware was compiled with Arduino CLI, Seeed nRF52 core `1.1.12`, and the `xiaonRF52840` target used by this project. The installed variant needs the low-frequency crystal selection supplied explicitly:

```bash
arduino-cli compile \
  --fqbn Seeeduino:nrf52:xiaonRF52840 \
  --build-property 'compiler.c.extra_flags=-DUSE_LFXO' \
  --build-property 'compiler.cpp.extra_flags=-DUSE_LFXO' \
  firmware/NRFMacroController
```

Verified build: **223,536 bytes of flash (27%)** and **21,572 bytes of RAM (9%)**.

Required Arduino libraries include Adafruit TinyUSB, Adafruit Bluefruit nRF52, Adafruit GFX, Adafruit SSD1306, Adafruit NeoPixel, Adafruit DRV2605, ArduinoJson, and RotaryEncoder.

## PCB and manufacturing

I’ve included the KiCad files along with the Gerbers, BOM and placement data I used for the prototype.

| Current nRF52840 top assembly | Current nRF52840 bottom assembly |
|---|---|
| ![Top assembly view with encoder, OLED, and eight switches](docs/images/pcb-assembly-top.png) | ![Bottom assembly view with Raytac module, USB-C, power circuitry, RGB LEDs, and hot-swap sockets](docs/images/pcb-assembly-bottom.png) |

| Front copper and placement | Back copper and placement |
|---|---|
| ![Front routing view](docs/images/pcb-routing-front.png) | ![Back routing view](docs/images/pcb-routing-back.png) |

The fabrication files are from the prototype. Before ordering another board, rerun ERC and DRC in KiCad and check the outputs against the latest component choices.

## Mechanical design

I modeled the enclosure in Blender around the switches, display, dial and USB port. The [mechanical folder](mechanical/) has the Blender model and STEP assembly.

![Enclosure CAD around the current nRF52840 PCB assembly](docs/images/enclosure-cad.png)

## What’s next

The photos show the board running outside the enclosure. I’m still working on the fit and how you edit shortcuts and profiles.

![Bluetooth device-selection screen](docs/images/bluetooth-menu.png)

## Repository map

| Path | Contents |
|---|---|
| [`firmware/`](firmware/) | nRF52840 Arduino firmware and browser configurator |
| [`hardware/kicad/`](hardware/kicad/) | KiCad schematic, PCB, local footprints, and board STEP export |
| [`hardware/production/`](hardware/production/) | Fabrication Gerbers, BOM, and component placement file |
| [`mechanical/`](mechanical/) | Blender enclosure model and STEP assembly |
| [`docs/images/`](docs/images/) | Prototype photos, current nRF52840 schematic preview, PCB views, and enclosure CAD |
| [`docs/schematics/`](docs/schematics/) | Readable PDF export of the current nRF52840 schematic |

## Use

This is a personal hardware project. No license is granted for commercial manufacture or redistribution.
