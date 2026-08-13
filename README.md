# nRF52840 Productivity Controller for Digital Artists

A custom wireless/wired productivity controller designed for digital artists who repeatedly use keyboard shortcuts, brush controls, tool switching, and other workflow actions.

I designed the PCB, wrote the firmware, brought up the first board, and modeled the enclosure. The current prototype combines an nRF52840 module, eight hot-swap mechanical keys, a rotary encoder, OLED interface, per-key RGB, haptic feedback, battery monitoring, and USB/Bluetooth HID.

The goal is to make frequently used creative controls accessible through a compact physical interface that can be customized for different applications and workflows.

![Working exposed prototype with illuminated keys and OLED UI](docs/images/working-prototype.png)

## Design goal

The controller was designed around the workflow of digital artists rather than as a generic macro pad.

Creative applications often require repeated keyboard shortcuts and parameter adjustments while the user's other hand remains focused on a mouse, stylus, or drawing tablet. The controller provides a compact set of tactile, programmable inputs intended to reduce those repetitive interactions.

The rotary encoder is suited to continuously adjusted parameters such as brush size, zoom, timeline position, or other application-specific controls. The mechanical keys can be assigned to frequently used tools, shortcuts, and multi-step actions.

Multiple profiles and three remembered Bluetooth hosts allow the same hardware to adapt to different applications and devices without rebuilding the firmware for each workflow.

## Prototype user testing

The current prototype is being evaluated by an animation student at San José State University as an early real-world user.

Testing is focused on:

- Control placement and ergonomics
- Which actions are most useful on physical keys versus the rotary encoder
- Workflow interruption when moving between a keyboard, drawing tablet, and controller
- Profile and shortcut organization
- Enclosure size and physical accessibility
- Feedback from the OLED, RGB indicators, and haptics

Feedback from this testing is being used to guide revisions to the control layout, enclosure, and software configuration experience. This is an ongoing prototype rather than a finished commercial product; the purpose of the testing stage is to identify usability problems before another hardware revision.

## What is in the prototype

- Product requirements translated into custom electronics, firmware behavior, and mechanical constraints
- A two-layer embedded system: custom hardware plus event-driven C++ firmware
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

## Hardware

The PCB is built around a Raytac MDBT50Q nRF52840 module and includes:

- Eight Kailh hot-swap switch sockets and SK6812-compatible LEDs
- EC11 rotary encoder and two side buttons
- USB-C, battery connector, charging and power circuitry, and test points
- OLED and haptic-driver connections on I²C
- Battery-level and VBUS-sense inputs for power-aware UI behavior

![Populated custom PCB](docs/images/assembled-pcb.png)

### Current nRF52840 schematic

The schematic below is exported from the checked-in KiCad source. It shows the Raytac MDBT50Q nRF52840 module, USB interface, battery charging and protection, haptic driver, key matrix, RGB LEDs, OLED I²C interface, rotary encoder, and side buttons.

[![nRF52840 controller schematic](docs/images/nrf52840-schematic.png)](docs/schematics/nrf52840-controller-schematic.pdf)

The original project directory retained an older `ESP32_MCU-KEYBOARD_1.0` filename, but the current electrical design is the nRF52840 board shown above. The repository uses the clearer `MacroController` filenames for the editable KiCad sources.

## Firmware

The firmware separates input scanning, persistent state, output routing, and UI work. Input events move through an RTOS queue, while the state manager owns profiles and settings and the output engine handles HID, BLE, and haptic behavior.

Implemented behavior includes:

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

The repository includes editable KiCad schematic and board sources as well as the fabrication package used for the prototype: Gerbers, BOM, and component placement data.

| Current nRF52840 top assembly | Current nRF52840 bottom assembly |
|---|---|
| ![Top assembly view with encoder, OLED, and eight switches](docs/images/pcb-assembly-top.png) | ![Bottom assembly view with Raytac module, USB-C, power circuitry, RGB LEDs, and hot-swap sockets](docs/images/pcb-assembly-bottom.png) |

| Front copper and placement | Back copper and placement |
|---|---|
| ![Front routing view](docs/images/pcb-routing-front.png) | ![Back routing view](docs/images/pcb-routing-back.png) |

Before ordering another revision, KiCad ERC/DRC should be rerun and the generated manufacturing files reviewed against the selected component revisions. A historical DRC report was intentionally omitted because it predates the latest board edit and is not evidence of the current design state.

## Mechanical design

The mechanical folder contains the Blender enclosure model and STEP assembly developed around the PCB, switches, encoder, display, and connector access. The photographed unit is an exposed functional prototype; the current enclosure CAD has not yet been integrated into the pictured test unit.

![Enclosure CAD around the current nRF52840 PCB assembly](docs/images/enclosure-cad.png)

## Hardware bring-up and debugging

The custom board did not initially produce the expected MCU response during bring-up. Debugging required revisiting both the programming assumptions and the boundary between the board design and its firmware/toolchain configuration.

The recovery process included:

1. Checking the programming and firmware assumptions rather than treating the board as a known-good development kit.
2. Using a Raspberry Pi Zero as a temporary programming/debugging tool for the custom hardware.
3. Correcting the board/toolchain configuration used for the nRF52840 target.
4. Verifying the physical-to-firmware pin mapping for the key matrix and peripherals.
5. Bringing subsystems up incrementally before exercising the complete interface.

That process led to successful firmware execution on the custom board and informed the explicit pin map and build configuration now documented in the repository.

## Engineering status

The photographed board is a functional exposed prototype. Input scanning, OLED UI, LEDs, haptics, USB/BLE routing, persistent profiles, and device switching are implemented in the published firmware.

Current work is focused on findings from digital-art workflow testing, enclosure integration, and a simpler configuration experience. I have not recorded a workflow video yet, so the repository shows the hardware, source, and verified build without presenting a staged demo as completed testing.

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
