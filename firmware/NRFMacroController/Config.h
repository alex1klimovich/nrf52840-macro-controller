#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <stdint.h>

// ============================================================
// DEBUG
// ============================================================
#define DEBUG_ENABLED 1
#if DEBUG_ENABLED
  #define LOG_INFO(tag, msg)       Serial.printf("[%s] %s\n", tag, msg)
  #define LOG_VAL(tag, msg, val)   Serial.printf("[%s] %s: %d\n", tag, msg, (int)(val))
#else
  #define LOG_INFO(tag, msg)
  #define LOG_VAL(tag, msg, val)
#endif

// ============================================================
// HARDWARE PIN DEFINITIONS — Raytac MDBT50Q-1MV2 (nRF52840)
// Identity mapping: Arduino pin number == Nordic physical pin
// ============================================================

// --- SWITCH MATRIX (2x4) ---
// Direction B: Row = OUTPUT LOW to scan, Col = INPUT_PULLUP
#define ROW_1_PIN   25    // P0.25
#define ROW_2_PIN   NRF_GPIO_PIN_MAP(1, 2) // P1.02

#define COL_1_PIN   21    // P0.21
#define COL_2_PIN   20    // P0.20
#define COL_3_PIN   22    // P0.22
#define COL_4_PIN   24    // P0.24

// --- ROTARY ENCODER & SIDE BUTTONS ---
#define ENC_DT      0     // P0.00  Direction track
#define ENC_CLK     1     // P0.01  Clock pulse
#define ENC_SW      8     // P0.08  Push-button
#define BTN_RIGHT   13    // P0.13  Right tactical
#define BTN_LEFT    27    // P0.27  Left tactical

// --- I2C BUS ---
// Wire.begin() will use board-variant defaults.
// If your variant maps differently, call Wire.setPins(29, 30) before begin().
#define OLED_SDA    29    // P0.29
#define OLED_SCL    30    // P0.30
#define OLED_ADDR   0x3C  // SSD1306 128x64
#define HAPTIC_ADDR 0x5A  // DRV2605L

// --- NEOPIXEL ---
#define LED_PIN     6     // P0.06  NeoPixel data
#define LED_COUNT   8

// --- POWER & BATTERY ---
// P0.31 = BATT_LEVEL via 100k/100k voltage divider → ratio 0.5
//   Battery voltage = (analogRead / 4095) * 3.3V * 2.0 * 1.00
// P0.02 = VBUS_SENSE  HIGH when USB 5V present (digital read only)
#define BATT_LEVEL_PIN  31
#define VBUS_SENSE_PIN  2
#define BAT_MULTIPLIER   2.0f   // voltage divider: 2× 100k → ratio 0.5
#define BAT_CALIBRATION  1.079f // trim if readings are off (4.1V map)

// ============================================================
// UI / FIRMWARE CONSTANTS
// ============================================================
#define MENU_ITEMS        12
#define MAX_MACRO_STEPS   8
#define NUM_KEYS          8
#define NUM_ENC_MODES     3
#define MAX_ENC_MODES     5
#define PROFILE_NAME_LEN  16
#define MODE_NAME_LEN     10

// --- MEDIA KEY BIT FLAGS (Consumer Control HID bitmap) ---
#define MEDIA_VOL_UP     0x01
#define MEDIA_VOL_DOWN   0x02
#define MEDIA_MUTE       0x04
#define MEDIA_PLAY_PAUSE 0x08
#define MEDIA_NEXT       0x10
#define MEDIA_PREV       0x20
#define MEDIA_BRIGHT_UP  0x40
#define MEDIA_BRIGHT_DN  0x80

// ============================================================
// RTOS
// ============================================================
extern SemaphoreHandle_t sysMutex;

// ============================================================
// ENUMS & STRUCTS
// ============================================================
enum ActionType {
  ACT_NONE = 0,
  ACT_KEY,
  ACT_MOUSE_CLICK,
  ACT_MOUSE_MOVE,
  ACT_MEDIA,
  ACT_LAYER_SHIFT,
  ACT_MACRO,
  ACT_DELAY,
  ACT_MIDI_NOTE,
  ACT_MIDI_CC
};

enum ConnType { CONN_USB, CONN_BLE };
enum OsType   { OS_WIN,  OS_MAC  };

struct Action {
  uint8_t  type;
  uint16_t code;
  uint8_t  modifiers;
  int8_t   value;
};

struct Macro {
  Action  steps[MAX_MACRO_STEPS];
  uint8_t numSteps;
};

struct KeyMap {
  Macro    primary;
  Macro    secondary;
  uint32_t ledColor;
};

struct EncoderMode {
  char    name[MODE_NAME_LEN];
  Macro   cw;
  Macro   ccw;
  Macro   click;
  bool    acceleration;
  uint8_t accelMax;
};

struct Profile {
  char        name[PROFILE_NAME_LEN];
  KeyMap      keys[NUM_KEYS];
  EncoderMode encModes[MAX_ENC_MODES];
  uint8_t     activeEncModeIndex;
  uint8_t     modeCount;
  uint8_t     iconId;
};

#endif // CONFIG_H
