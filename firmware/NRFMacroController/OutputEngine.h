#ifndef OUTPUT_ENGINE_H
#define OUTPUT_ENGINE_H

// ============================================================
// OutputEngine — nRF52840 (Raytac MDBT50Q-1MV2)
//
// USB HID : Adafruit TinyUSB  (Adafruit_USBD_HID)
// BLE HID : Adafruit Bluefruit nRF52 SDK  (BLEHidAdafruit)
// BLE MIDI: Custom BLE service (Apple BLE MIDI spec)
// Haptics : DRV2605L via I2C  (LRA — Vybronics)
// ============================================================

#include "Config.h"
#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>
#include <Adafruit_DRV2605.h>

// ============================================================
// HID REPORT DESCRIPTOR
// Report 1 : Standard keyboard  (8 bytes)
// Report 2 : Consumer control   (1 byte bitmap, same as ESP32 version)
// ============================================================
static const uint8_t hid_report_descriptor[] = {
  // ---- Report 1: Keyboard ----
  0x05,0x01, 0x09,0x06, 0xA1,0x01, 0x85,0x01,
  0x05,0x07, 0x19,0xE0, 0x29,0xE7, 0x15,0x00,
  0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02,
  0x95,0x01, 0x75,0x08, 0x81,0x01,
  0x95,0x05, 0x75,0x01, 0x05,0x08, 0x19,0x01,
  0x29,0x05, 0x91,0x02, 0x95,0x01, 0x75,0x03, 0x91,0x01,
  0x95,0x06, 0x75,0x08, 0x15,0x00, 0x25,0x65,
  0x05,0x07, 0x19,0x00, 0x29,0x65, 0x81,0x00, 0xC0,
  // ---- Report 2: Consumer Control (8-bit bitmap) ----
  0x05,0x0C, 0x09,0x01, 0xA1,0x01, 0x85,0x02,
  0x15,0x00, 0x25,0x01,
  0x09,0xE9, 0x09,0xEA, 0x09,0xE2, 0x09,0xCD,
  0x09,0xB5, 0x09,0xB6, 0x09,0x6F, 0x09,0x70,
  0x75,0x01, 0x95,0x08, 0x81,0x02, 0xC0
};

// ============================================================
// ASCII → HID scancode table
// ============================================================
static const uint8_t ASCII_TO_HID[128] = {
  0,0,0,0,0,0,0,0,0x2A,0x2B,0x28,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0x29,0,0,0,0,
  0x2C,0x1E,0x34,0x20,0x21,0x22,0x24,0x34,0x26,0x27,0x25,0x2E,0x36,0x2D,0x37,0x38,
  0x27,0x1E,0x1F,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x33,0x33,0x36,0x2E,0x37,0x38,
  0x1F,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,
  0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x2F,0x31,0x30,0x23,0x2D,
  0x35,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,
  0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x2F,0x31,0x30,0x23,0x4C
};

static uint8_t getExtendedHidCode(uint16_t c) {
  switch (c) {
    case 128: return 0x3A; case 129: return 0x3B; case 130: return 0x3C;
    case 131: return 0x3D; case 132: return 0x3E; case 133: return 0x3F;
    case 134: return 0x40; case 135: return 0x41; case 136: return 0x42;
    case 137: return 0x43; case 138: return 0x44; case 139: return 0x45;
    case 140: return 0x4F; case 141: return 0x50; case 142: return 0x51;
    case 143: return 0x52; case 144: return 0x49; case 145: return 0x4A;
    case 146: return 0x4B; case 147: return 0x4E; case 148: return 0x4D;
    case 149: return 0x39; case 150: return 0x29;
    default:  return 0;
  }
}

// Map our media bitmap to BLE HID Consumer usage codes
static uint16_t mediaFlagToUsage(uint8_t flag) {
  switch (flag) {
    case MEDIA_VOL_UP:     return 0x00E9;
    case MEDIA_VOL_DOWN:   return 0x00EA;
    case MEDIA_MUTE:       return 0x00E2;
    case MEDIA_PLAY_PAUSE: return 0x00CD;
    case MEDIA_NEXT:       return 0x00B5;
    case MEDIA_PREV:       return 0x00B6;
    case MEDIA_BRIGHT_UP:  return 0x006F;
    case MEDIA_BRIGHT_DN:  return 0x0070;
    default: return 0;
  }
}

// ============================================================
// BLE MIDI — Apple BLE MIDI spec (UUIDs)
// ============================================================
static BLEService     bleMidiSvc("03B80E5A-EDE8-4B33-A751-6CE34EC4C700");
static BLECharacteristic bleMidiChar("7772E5DB-3868-4112-A1A9-F2669D106BF3",
                                      BLERead | BLENotify | BLEWrite | BLEWriteWithoutResponse);

// ============================================================
// BLE callbacks (static, bound below)
// ============================================================
static bool _bleConnected = false;
static uint16_t _bleConnHandle = BLE_CONN_HANDLE_INVALID;

static void bleConnectCb(uint16_t hdl) {
  Serial.println("[BLE] Connect callback entered...");
  _bleConnected  = true;
  _bleConnHandle = hdl;
  Serial.println("[BLE] Connection state updated.");
}

static void bleDisconnectCb(uint16_t hdl, uint8_t reason) {
  Serial.printf("[BLE] Disconnected, reason = 0x%02X\n", reason);
  (void)reason;
  _bleConnected  = false;
  _bleConnHandle = BLE_CONN_HANDLE_INVALID;
  Bluefruit.Advertising.start(0);  // auto-restart advertising
}

// ============================================================
// OUTPUT ENGINE CLASS
// ============================================================
class OutputEngine {
private:
  // --- USB HID ---
  Adafruit_USBD_HID usbHid;

  // --- BLE HID ---
  BLEDis       bledis;
  BLEBas       blebas;
  BLEHidAdafruit blehid;

  // --- DRV2605L Haptics ---
  Adafruit_DRV2605 drv;
  bool hapticOk = false;

  static uint8_t strengthEffect(uint8_t strength, uint8_t soft,
                                uint8_t medium, uint8_t strong) {
    return strength == 0 ? soft : (strength >= 2 ? strong : medium);
  }

  // --- BLE stateful keyboard state ---
  uint8_t bleMods        = 0;
  uint8_t bleKeys[6]     = {0};
  uint16_t bleConsumer   = 0;

  // --- USB stateful keyboard state ---
  uint8_t usbMods        = 0;
  uint8_t usbKeys[6]     = {0};

  bool bleInitialized = false;

  // ---- Modifier processing (Win/Mac Ctrl↔Cmd swap) ----
  uint8_t processMods(uint8_t m, OsType os) {
    if (os == OS_MAC) {
      // Swap bit7 (Left GUI) ↔ bit4 (Right GUI used as Ctrl on Mac)
      // Convention in original code: bit7=Ctrl, bit4=Win/Cmd
      uint8_t n = m & ~(0x80 | 0x10);
      if (m & 0x80) n |= 0x10;
      if (m & 0x10) n |= 0x80;
      return n;
    }
    return m;
  }

  // ---- Send BLE keyboard report ----
  void sendBleKeyboard() {
    if (!_bleConnected) return;
    blehid.keyboardReport(bleMods, bleKeys);
  }

  // ---- Send USB keyboard report ----
  void sendUsbKeyboard() {
    if (!TinyUSBDevice.mounted()) return;
    hid_keyboard_report_t rpt = {};
    rpt.modifier = usbMods;
    memcpy(rpt.keycode, usbKeys, 6);
    usbHid.sendReport(1, &rpt, sizeof(rpt));
  }

  // ---- Add/remove scancode from 6-key rollover array ----
  static void addKey(uint8_t* arr, uint8_t sc) {
    for (int i = 0; i < 6; i++) {
      if (arr[i] == sc) return;
      if (arr[i] == 0) { arr[i] = sc; return; }
    }
  }
  static void remKey(uint8_t* arr, uint8_t sc) {
    for (int i = 0; i < 6; i++) {
      if (arr[i] == sc) { arr[i] = 0; return; }
    }
  }

public:
  OutputEngine() :
    usbHid(hid_report_descriptor, sizeof(hid_report_descriptor),
           HID_ITF_PROTOCOL_NONE, 2, false) {}

  // ============================================================
  // ============================================================
  // beginUsb() — MUST be called FIRST in setup()
  // ============================================================
  void beginUsb() {
    // --- USB HID ---
    // On nRF52 BSP the USB stack is started by the BSP before setup() runs.
    // Just register the HID interface — do NOT call TinyUSBDevice.begin(0)
    // which would reset TinyUSB after it already enumerated.
    TinyUSBDevice.setManufacturerDescriptor("Macro Controller");
    TinyUSBDevice.setProductDescriptor("Macro Controller Pad");
    usbHid.setStringDescriptor("Macro Controller Pad");
    usbHid.begin();
  }

  // ============================================================
  // beginBleCore() — Call BEFORE stateManager to enable SoftDevice
  // ============================================================
  void beginBleCore() {
    // Enables the SoftDevice. This is CRITICAL before any InternalFS writes
    // so that flash operations don't block the CPU and crash TinyUSB.
    Bluefruit.begin();
  }

  // ============================================================
  // beginBleServices() — Call AFTER stateManager
  // ============================================================
  void beginBleServices(uint8_t btSlot) {

    // --- BLE MAC SPOOFING (Multi-Device Support) ---
    // Must be called AFTER Bluefruit.begin() so the SoftDevice is enabled,
    // but BEFORE advertising starts.
    if (btSlot > 0 && btSlot <= 2) {
      ble_gap_addr_t gap_addr;
      // Get the current factory MAC
      if (sd_ble_gap_addr_get(&gap_addr) == NRF_SUCCESS) {
        // Offset the MAC address slightly to create a new identity
        gap_addr.addr[0] += btSlot;
        // Apply the new MAC address
        Bluefruit.setAddr(&gap_addr);
      }
    }
    Bluefruit.setTxPower(4);          // +4 dBm — good range for desk use
    Bluefruit.setName("Macro Controller Pad");
    Bluefruit.Periph.setConnectCallback(bleConnectCb);
    Bluefruit.Periph.setDisconnectCallback(bleDisconnectCb);

    // Device Information Service
    bledis.setManufacturer("Macro Controller");
    bledis.setModel("Macro Controller Pad");
    bledis.begin();

    // Battery Service
    blebas.begin();
    blebas.write(100);

    // HID Service (keyboard + consumer built-in)
    blehid.begin();

    // BLE MIDI Service
    bleMidiSvc.begin();
    bleMidiChar.setProperties(CHR_PROPS_READ | CHR_PROPS_NOTIFY |
                               CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP);
    bleMidiChar.setPermission(SECMODE_OPEN, SECMODE_OPEN);
    bleMidiChar.begin();

    // Advertising
    Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
    Bluefruit.Advertising.addTxPower();
    Bluefruit.Advertising.addAppearance(BLE_APPEARANCE_HID_KEYBOARD);
    Bluefruit.Advertising.addService(blehid);
    Bluefruit.Advertising.addService(bleMidiSvc);
    Bluefruit.ScanResponse.addName();
    Bluefruit.Advertising.restartOnDisconnect(true);
    Bluefruit.Advertising.setInterval(32, 244);  // 20ms fast / 152.5ms slow
    Bluefruit.Advertising.setFastTimeout(30);
    Bluefruit.Advertising.start(0);
    bleInitialized = true;
  }

  // ============================================================
  // initHaptics() — call AFTER Wire + Serial are ready
  // ============================================================
  void initHaptics(bool enabled = true, uint8_t strength = 1) {
    // Wire must be up before DRV2605 I2C probe.
    // Safe to call even if Wire was already initialized (no-op on nRF52).
    Wire.setPins(OLED_SDA, OLED_SCL);
    Wire.begin();
    Wire.setClock(400000);

    // I2C bus scan — printed to serial AND stored for OLED display
    Serial.println("HAPTIC: Scanning I2C bus...");
    bool anyFound = false;
    for (uint8_t addr = 1; addr < 127; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        Serial.print("HAPTIC: Found device at 0x");
        Serial.println(addr, HEX);
        anyFound = true;
      }
    }
    if (!anyFound) {
      Serial.println("HAPTIC: No I2C devices found! Check SDA/SCL wiring.");
      return;
    }

    if (!drv.begin(&Wire)) {
      Serial.println("HAPTIC: drv.begin() failed — DRV2605L not at 0x5A");
      return;
    }

    // LRA initialization sequence:
    // 1. Select LRA library (6)
    // 2. Mark as LRA (sets LRADRV bit in register 0x1A)
    // 3. Set mode to internal trigger
    drv.selectLibrary(6);             // Library 6 = LRA
    drv.useLRA();                     // Set LRADRV bit
    drv.setMode(DRV2605_MODE_INTTRIG);

    hapticOk = true;
    Serial.println("HAPTIC: DRV2605L OK — LRA ready");

    // Boot confirmation pulse — audible proof haptics work
    hapticBleConnect(enabled, strength);
  }

  bool isHapticOk() { return hapticOk; }

  // ============================================================
  // Haptic helpers
  // ============================================================

  // Immediately abort any currently-playing waveform.
  // DRV2605 register 0x0C bit 0 = GO. Writing 0 stops playback instantly.
  void hapticStop() {
    if (!hapticOk) return;
    drv.writeRegister8(0x0C, 0);
  }

  // Play an effect. Stops any current effect first so rapid calls never queue.
  void hapticPlay(uint8_t effect, bool enabled = true) {
    if (!hapticOk || !enabled) {
      // One-shot debug so it doesn't flood serial
      static bool warned = false;
      if (!warned) {
        warned = true;
        Serial.print("{\"type\":\"debug\", \"msg\":\"hapticPlay BLOCKED: hapticOk=");
        Serial.print(hapticOk ? "true" : "false");
        Serial.print(", enabled=");
        Serial.print(enabled ? "true" : "false");
        Serial.println("\"}");
      }
      return;
    }
    drv.writeRegister8(0x0C, 0);   // abort ongoing waveform immediately
    drv.setWaveform(0, effect);
    drv.setWaveform(1, 0);
    drv.go();
  }

  // Premium haptic signatures — curated from DRV2605 waveform library
  void hapticKeyPress(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 6, 5, 4), en);
  }
  void hapticProfileChange(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 29, 28, 27), en);
  }
  void hapticEncClick(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 6, 5, 4), en);
  }
  void hapticEncoderTurn(bool en = true, uint8_t strength = 1) {
    if (!hapticOk || !en) return;
    drv.writeRegister8(0x0C, 0);
    drv.setWaveform(0, strengthEffect(strength, 26, 25, 24));
    drv.setWaveform(1, 0);
    drv.go();
  }
  void hapticMenuOpen(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 11, 11, 10), en);
  }
  void hapticMenuClose(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 9, 8, 7), en);
  }
  void hapticError(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 13, 13, 14), en);
  }
  void hapticBleConnect(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 58, 57, 56), en);
  }
  void hapticBleDisconnect(bool en = true, uint8_t strength = 1) {
    hapticPlay(strengthEffect(strength, 72, 71, 70), en);
  }

  // ============================================================
  // BLE pairing control
  // ============================================================
  void startPairing() {
    if (!bleInitialized) return;
    if (_bleConnected) {
      Bluefruit.disconnect(_bleConnHandle);
      delay(300);
    }
    // Delete all bonds for a clean slate — BSP v1.1.x uses bond_clear_all()
    bond_clear_all();
    Bluefruit.Advertising.start(0);
  }

  void stopPairing() {
    if (Bluefruit.Advertising.isRunning())
      Bluefruit.Advertising.stop();
  }

  void clearBonds() {
    if (_bleConnected) {
      Bluefruit.disconnect(_bleConnHandle);
      delay(300);
    }
    bond_clear_all();
  }

  void disconnectBle() {
    if (_bleConnected) {
      Bluefruit.disconnect(_bleConnHandle);
    }
  }

  bool isBleConnected() { return _bleConnected; }

  // ============================================================
  // Update BLE battery level
  // ============================================================
  void updateBleBattery(uint8_t pct) {
    if (bleInitialized) blebas.write(pct);
  }

  // ============================================================
  // pressAction / releaseAction
  // ============================================================
  void pressAction(Action* act, ConnType type, OsType os, bool isEncoder = false) {
    if (!act) return;
    if (act->code == 0 && act->modifiers == 0
        && act->type != ACT_MIDI_CC && act->type != ACT_MIDI_NOTE
        && act->type != ACT_MEDIA) return;

    // ---- MEDIA ----
    if (act->type == ACT_MEDIA) {
      uint8_t flag = (uint8_t)act->code;
      if (type == CONN_BLE) {
        uint16_t usage = mediaFlagToUsage(flag);
        if (usage) {
          blehid.consumerKeyPress(usage);
          if (isEncoder) { delay(30); blehid.consumerKeyRelease(); }
        }
      } else {
        if (TinyUSBDevice.mounted()) {
          usbHid.sendReport(2, &flag, 1);
          if (isEncoder) {
            delay(30);
            uint8_t rel = 0;
            usbHid.sendReport(2, &rel, 1);
          }
        }
      }
      return;
    }

    // ---- MIDI NOTE ----
    if (act->type == ACT_MIDI_NOTE) {
      uint8_t note = (uint8_t)act->code;
      uint8_t vel  = (act->value > 0) ? (uint8_t)act->value : 127;
      if (type == CONN_BLE && _bleConnected) {
        uint32_t t = millis();
        uint8_t hdr = 0x80 | ((t >> 7) & 0x3F);
        uint8_t ts  = 0x80 | (t & 0x7F);
        uint8_t msg[5] = {hdr, ts, 0x90, note, vel};
        bleMidiChar.notify(msg, 5);
        if (isEncoder) {
          delay(5);
          t = millis(); hdr = 0x80 | ((t >> 7) & 0x3F); ts = 0x80 | (t & 0x7F);
          uint8_t off[5] = {hdr, ts, 0x80, note, 0};
          bleMidiChar.notify(off, 5);
        }
      }
      return;
    }

    // ---- MIDI CC ----
    if (act->type == ACT_MIDI_CC) {
      if (type == CONN_BLE && _bleConnected) {
        uint32_t t = millis();
        uint8_t hdr = 0x80 | ((t >> 7) & 0x3F);
        uint8_t ts  = 0x80 | (t & 0x7F);
        uint8_t msg[5] = {hdr, ts, 0xB0, (uint8_t)act->code, (uint8_t)act->modifiers};
        bleMidiChar.notify(msg, 5);
      }
      return;
    }

    // ---- KEYBOARD ----
    uint8_t mods = processMods(act->modifiers, os);
    uint8_t sc   = (act->code < 128) ? ASCII_TO_HID[act->code]
                                      : getExtendedHidCode(act->code);

    if (type == CONN_BLE) {
      // Build modifier byte from our bit-field convention
      uint8_t blm = 0;
      if (mods & 0x80) blm |= 0x01;  // Left Ctrl
      if (mods & 0x40) blm |= 0x02;  // Left Shift
      if (mods & 0x20) blm |= 0x04;  // Left Alt
      if (mods & 0x10) blm |= 0x08;  // Left GUI
      bleMods |= blm;
      if (sc) addKey(bleKeys, sc);
      sendBleKeyboard();
      if (isEncoder) { delay(10); releaseAction(act, type, os, true); }
    } else {
      uint8_t usm = 0;
      if (mods & 0x80) usm |= 0x01;
      if (mods & 0x40) usm |= 0x02;
      if (mods & 0x20) usm |= 0x04;
      if (mods & 0x10) usm |= 0x08;
      usbMods |= usm;
      if (sc) addKey(usbKeys, sc);
      sendUsbKeyboard();
      if (isEncoder) { delay(10); releaseAction(act, type, os, true); }
    }
  }

  void releaseAction(Action* act, ConnType type, OsType os, bool isEncoder = false) {
    if (!act) return;
    if (act->code == 0 && act->modifiers == 0
        && act->type != ACT_MIDI_CC && act->type != ACT_MIDI_NOTE
        && act->type != ACT_MEDIA) return;

    if (act->type == ACT_MEDIA) {
      if (isEncoder) return;
      if (type == CONN_BLE) {
        blehid.consumerKeyRelease();
      } else if (TinyUSBDevice.mounted()) {
        uint8_t rel = 0;
        usbHid.sendReport(2, &rel, 1);
      }
      return;
    }

    if (act->type == ACT_MIDI_NOTE) {
      if (isEncoder) return;
      uint8_t note = (uint8_t)act->code;
      if (type == CONN_BLE && _bleConnected) {
        uint32_t t = millis();
        uint8_t hdr = 0x80 | ((t >> 7) & 0x3F);
        uint8_t ts  = 0x80 | (t & 0x7F);
        uint8_t off[5] = {hdr, ts, 0x80, note, 0};
        bleMidiChar.notify(off, 5);
      }
      return;
    }
    if (act->type == ACT_MIDI_CC) return;  // stateless trigger

    uint8_t mods = processMods(act->modifiers, os);
    uint8_t sc   = (act->code < 128) ? ASCII_TO_HID[act->code]
                                      : getExtendedHidCode(act->code);

    if (type == CONN_BLE) {
      uint8_t blm = 0;
      if (mods & 0x80) blm |= 0x01;
      if (mods & 0x40) blm |= 0x02;
      if (mods & 0x20) blm |= 0x04;
      if (mods & 0x10) blm |= 0x08;
      bleMods &= ~blm;
      if (sc) remKey(bleKeys, sc);
      sendBleKeyboard();
    } else {
      uint8_t usm = 0;
      if (mods & 0x80) usm |= 0x01;
      if (mods & 0x40) usm |= 0x02;
      if (mods & 0x20) usm |= 0x04;
      if (mods & 0x10) usm |= 0x08;
      usbMods &= ~usm;
      if (sc) remKey(usbKeys, sc);
      sendUsbKeyboard();
    }
  }

  // Emergency all-keys-up (call on mode switch, interrupt, etc.)
  void releaseAll(ConnType type) {
    if (type == CONN_BLE) {
      memset(bleKeys, 0, 6);
      bleMods = 0;
      blehid.keyboardReport(0, bleKeys);
      blehid.consumerKeyRelease();
    } else {
      memset(usbKeys, 0, 6);
      usbMods = 0;
      sendUsbKeyboard();
      uint8_t rel = 0;
      usbHid.sendReport(2, &rel, 1);
    }
  }
};

#endif // OUTPUT_ENGINE_H
