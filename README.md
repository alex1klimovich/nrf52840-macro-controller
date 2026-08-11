# nRF52840 Macro Controller

Custom wireless macro controller developed across PCB design, firmware, bring-up, and mechanical CAD. The current prototype combines an nRF52840 module, eight hot-swap keys, a rotary encoder, OLED UI, per-key RGB, haptic feedback, battery monitoring, and USB/Bluetooth HID.

![Working exposed prototype with illuminated keys and OLED UI](docs/images/working-prototype.png)

## What it demonstrates

- A two-layer embedded system: custom electronics plus event-driven C++ firmware
- USB and BLE HID routing with three remembered Bluetooth slots
- A 2×4 key matrix, dual-role tap/hold actions, macros, media keys, mouse actions, and MIDI actions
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

## Repository map

| Path | Contents |
|---|---|
| [`firmware/`](firmware/) | nRF52840 Arduino firmware and browser configurator |
| [`hardware/kicad/`](hardware/kicad/) | KiCad schematic, PCB, local footprints, and board STEP export |
| [`hardware/production/`](hardware/production/) | Fabrication Gerbers, BOM, and component placement file |
| [`mechanical/`](mechanical/) | Blender enclosure model and STEP assembly |
| [`docs/images/`](docs/images/) | Prototype photos and board renders |

## Firmware build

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

## Hardware

The PCB is built around a Raytac MDBT50Q nRF52840 module and includes:

- Eight Kailh hot-swap switch sockets and SK6812-compatible LEDs
- EC11 rotary encoder and two side buttons
- USB-C, battery connector, charging/power circuitry, and test points
- OLED and haptic-driver connections on I²C
- Production-ready Gerber, BOM, and placement outputs

![Populated custom PCB](docs/images/assembled-pcb.png)

| Top render | Bottom render |
|---|---|
| ![Top PCB render](docs/images/pcb-top-render.jpg) | ![Bottom PCB render](docs/images/pcb-bottom-render.jpg) |

## Engineering status

The photographed board is a functional exposed prototype: input scanning, OLED UI, LEDs, USB/BLE routing, persistent profiles, and device switching are implemented in the published firmware. Enclosure CAD is included, but the pictured prototype is not a finished enclosed product.

Before ordering a new hardware revision, rerun KiCad ERC/DRC and review the generated manufacturing files against the selected component revisions. A historical DRC report was intentionally omitted because it predates the latest board edit and is not evidence of the current design state.

![Bluetooth device-selection screen](docs/images/bluetooth-menu.png)

## Notes

This repository is a portfolio snapshot of a personal hardware project. No license is granted for commercial manufacture or redistribution.
