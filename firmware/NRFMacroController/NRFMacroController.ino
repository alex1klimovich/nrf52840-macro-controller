#include <Adafruit_GFX.h>
#include <Adafruit_NeoPixel.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Wire.h>

#include "Config.h"
#include "Icons.h"
#include "InputEngine.h"
#include "OutputEngine.h"
#include "StateManager.h"

// --- GLOBALS & OBJECTS ---
SemaphoreHandle_t sysMutex;
StateManager stateManager;
InputEngine inputEngine;
OutputEngine outputEngine;
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_NeoPixel pixels(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

// --- SYSTEM STATE ---
enum SystemState { STATE_CAROUSEL, STATE_MENU, STATE_POPUP, STATE_BT_SHORTCUT };
volatile SystemState sysState = STATE_CAROUSEL;

String popupTitle = "";
String popupMsg = "";
bool isPairingMode = false;
unsigned long popupStartTime = 0;

// Input tracking for Hold-to-Pair
unsigned long btSlotPressTime[3] = {0};

bool showLayerPopup = false;
unsigned long layerPopupStartTime = 0;

uint32_t ledDecayTime[8];
bool ledsDirty = true;

enum AnimState { STATIC, SLIDE_LEFT, SLIDE_RIGHT };
volatile AnimState animState = STATIC;
unsigned long animStartTime = 0;
const int ANIM_DURATION = 350;

int menuSelection = 0;
int menuScrollOffset = 0;
const int VISIBLE_MENU_ITEMS = 5;
bool isEditingBrightness = false;

// ENCODER STATE (SIMPLIFIED)
unsigned long lastEncoderEventTime = 0;
float encoderPaceAvg = 50.0;

unsigned long leftChevronTime = 0;
unsigned long rightChevronTime = 0;
unsigned long lastOledFrame = 0;
unsigned long lastBatteryUpdate = 0;

unsigned long lastActivityTime = 0;
bool isLowPowerMode = false;

// --- HOLD-TO-SHIFT (DUAL-ROLE) KEYS ---
enum KeyHoldState { IDLE, WAITING, HOLDING, NORMAL };
KeyHoldState keyStates[8] = {IDLE, IDLE, IDLE, IDLE, IDLE, IDLE, IDLE, IDLE};
unsigned long keyPressTimes[8] = {0};
#define HOLD_TIMEOUT 200

// --- MACRO PLAYER ---
struct MacroPlayer {
  bool active = false;
  Macro *currentMacro = nullptr;
  uint8_t currentStep = 0;
  unsigned long nextStepTime = 0;
} macroPlayer;

// We need a forward declaration since runMacro uses outputEngine
extern OutputEngine outputEngine;

void runMacro(Macro *m) {
  if (m == nullptr || m->numSteps == 0)
    return;
  if (m->numSteps == 1 && m->steps[0].type != ACT_DELAY) {
    outputEngine.pressAction(&m->steps[0], stateManager.connectionType,
                             stateManager.osMode);
  } else {
    macroPlayer.currentMacro = m;
    macroPlayer.currentStep = 0;
    macroPlayer.nextStepTime = millis();
    macroPlayer.active = true;
  }
}

void releaseMacro(Macro *m) {
  if (m == nullptr || m->numSteps == 0)
    return;
  if (m->numSteps == 1 && m->steps[0].type != ACT_DELAY) {
    outputEngine.releaseAction(&m->steps[0], stateManager.connectionType,
                               stateManager.osMode);
  }
}

GFXcanvas1 textCanvas(128, 16);

// --- FORWARD DECLARATIONS ---
void drawCarousel();
void drawSettingsMenu();
void drawPopup();
void drawBTShortcutMenu();
void drawLayerPopup();
void drawCompactBattery(int x, int y, int pct, bool charging);

// ==========================================
// TASK: INPUT (Core 1, High Priority)
// ==========================================
void TaskInput(void *pvParameters) {
  (void)pvParameters;

  // Encoder Button Logic Variables
  static unsigned long encBtnDownTime = 0;
  static bool encHoldTriggered = false;

  for (;;) {
    // 1. Scan Hardware
    inputEngine.update();
    unsigned long now = millis();

    // 2) Encoder Click checks
    if (encBtnDownTime > 0) {
      if (!encHoldTriggered && (now - encBtnDownTime > 600)) {
        if (xSemaphoreTake(sysMutex, portMAX_DELAY) == pdTRUE) {
          encHoldTriggered = true;
          if (sysState == STATE_CAROUSEL) {
            sysState = STATE_BT_SHORTCUT;
            ledsDirty = true;
          } else if (sysState == STATE_BT_SHORTCUT) {
            outputEngine.clearBonds();
            outputEngine.startPairing();
            sysState = STATE_POPUP;
            popupTitle = "PAIRING";
            isPairingMode = true;
            popupStartTime = millis();
            ledsDirty = true;
          } else if (sysState == STATE_POPUP) {
            // If we hold-click while in pairing popup, return to carousel
            sysState = STATE_CAROUSEL;
            outputEngine.stopPairing(); // safety to stop advertising if user bails
            isPairingMode = false;
            ledsDirty = true;
          }
          xSemaphoreGive(sysMutex);
        }
      }
    }
    // 3. Process Event Queue
    while (inputEngine.hasEvent()) {
      InputEvent e = inputEngine.popEvent();

      if (xSemaphoreTake(sysMutex, portMAX_DELAY) == pdTRUE) {

        // Wake up
        lastActivityTime = now;
        if (isLowPowerMode) {
          isLowPowerMode = false;
          display.ssd1306_command(SSD1306_DISPLAYON);
          display.dim(false);
          ledsDirty = true;
        }

        // --- GLOBAL INTERACTION ---
        if (sysState == STATE_POPUP) {
          if (e.source == 10 && e.pressed) {
            outputEngine.stopPairing();
            sysState = STATE_CAROUSEL;
            ledsDirty = true;
          }
        } else if (sysState == STATE_BT_SHORTCUT) {
          // In BT Menu, we wait for a CLICK (Press + Release)
          // If we just entered via Hold, the release will happen here.
          // We must ensure we don't accidentally trigger an action on the
          // release of the hold.

          if (e.source == 10) {
            if (!e.pressed) {
              // Release Event inside BT Menu
              if (encHoldTriggered) {
                // This release corresponds to the hold that got us here.
                // Do nothing, just reset.
              } else {
                // A fresh click inside the menu -> Exit
                sysState = STATE_CAROUSEL;
                ledsDirty = true;
              }
              // Reset flags on release
              encBtnDownTime = 0;
              encHoldTriggered = false;
            } else {
              // New Press
              encBtnDownTime = now;
              encHoldTriggered = false;
            }
          } else if (e.source == 8) {
            // Scroll down
          } else if (e.source == 9) {
            // Scroll up
          } else if (e.source == 10 && e.pressed) {
            // Button Press inside BT Menu!
            encBtnDownTime = now;
            encHoldTriggered = false;
          } else if (e.source == 10 && !e.pressed) {
            // Release inside BT Menu!
            if (encBtnDownTime > 0 && !encHoldTriggered) {
              sysState = STATE_CAROUSEL;
              ledsDirty = true;
            }
            encBtnDownTime = 0;
            encHoldTriggered = false;
          } else if (e.pressed) {
            if (e.source >= 0 && e.source <= 2) {
              btSlotPressTime[e.source] = now;
            } else if (e.source == 7) {
              // Key 7: Toggle USB Override
              stateManager.forceBluetooth = !stateManager.forceBluetooth;
              stateManager.saveSettings();
              ledsDirty = true;
            }
          } else if (!e.pressed) {
            if (e.source >= 0 && e.source <= 2) {
              if (btSlotPressTime[e.source] > 0) {
                // Short press: Switch slots
                if (now - btSlotPressTime[e.source] < 2500) {
                  stateManager.setBtSlot(e.source);
                }
                btSlotPressTime[e.source] = 0;
              }
            }
          }
        } else if (sysState == STATE_CAROUSEL) {
          // KEY PRESSES
          if (e.source <= 7) {
            ledDecayTime[e.source] = now;
            ledsDirty = true;

            Macro *primary =
                &stateManager.getActiveProfile()->keys[e.source].primary;
            Macro *secondary =
                &stateManager.getActiveProfile()->keys[e.source].secondary;
            bool hasSecondary = false;

            if (secondary->numSteps > 1) {
              hasSecondary =
                  true; // A multi-step macro is an explicit secondary action
            } else if (secondary->numSteps == 1) {
              Action *s0 = &secondary->steps[0];
              if (s0->type == ACT_KEY || s0->type == ACT_MEDIA ||
                  s0->type == ACT_MIDI_NOTE || s0->type == ACT_MIDI_CC) {
                hasSecondary = (s0->code != 0 || s0->modifiers != 0);
              } else if (s0->type != ACT_NONE) {
                hasSecondary = true;
              }
            }

            if (e.pressed) {
              macroPlayer.active = false; // Interrupted by physical input!
              Serial.printf("[MC] Key Press: %d, Conn: %d\n", e.source,
                            stateManager.connectionType);
              outputEngine.hapticKeyPress(stateManager.hapticEnabled, stateManager.hapticStrength);
              if (hasSecondary) {
                keyStates[e.source] = WAITING;
                keyPressTimes[e.source] = now;
              } else {
                keyStates[e.source] = NORMAL;
                runMacro(primary);
              }
              ledsDirty = true;
            } else {
              Serial.printf("[MC] Key Release: %d\n", e.source);
              if (keyStates[e.source] == NORMAL) {
                releaseMacro(primary);
              } else if (keyStates[e.source] == WAITING) {
                // Tapped before timeout
                runMacro(primary);
                delay(15);
                releaseMacro(primary);
              } else if (keyStates[e.source] == HOLDING) {
                // Released after being held
                releaseMacro(secondary);
              }
              keyStates[e.source] = IDLE;
              ledsDirty = true;
              ledDecayTime[e.source] = 0; // Force immediate snap back to base
                                          // color without 150ms decay
            }
          }
          // SIDE BUTTONS
          else if (e.source == 11 && e.pressed) {
            stateManager.prevProfile();
            outputEngine.hapticProfileChange(stateManager.hapticEnabled, stateManager.hapticStrength);
            animState = SLIDE_RIGHT;
            animStartTime = now;
            leftChevronTime = now;
            ledsDirty = true;
          } else if (e.source == 12 && e.pressed) {
            stateManager.nextProfile();
            outputEngine.hapticProfileChange(stateManager.hapticEnabled, stateManager.hapticStrength);
            animState = SLIDE_LEFT;
            animStartTime = now;
            rightChevronTime = now;
            ledsDirty = true;
          }
          // ENCODER ROTATION — Elite acceleration engine
          // EC11 encoder: 4 ISR ticks per detent, /4 divider in
          // checkEncoderLogic() Real detent rates: slow 2-4Hz, moderate 5-8Hz,
          // fast 10-15Hz, flick 15-20Hz
          else if (e.source == 8 || e.source == 9) {
            macroPlayer.active = false; // Interrupted by physical input!
            EncoderMode *mode = stateManager.getCurrentEncoderMode();
            Macro *act = (e.source == 8) ? &mode->cw : &mode->ccw;

            int multiplier = 1;
            // CRITICAL: We use the cached `now` from loop() exactly like
            // Backup 9. When spinning fast, queued events process in the same
            // loop iteration, resulting in diff=0. This perfectly triggers the
            // acceleration ramp!
            unsigned long diff = now - lastEncoderEventTime;
            lastEncoderEventTime = now;

            // Reset velocity on direction change
            static uint8_t lastEncDir = 0;
            if (e.source != lastEncDir) {
              encoderPaceAvg = 100.0f; // Reset to slow
              lastEncDir = e.source;
            }

            if (mode->acceleration) {
              // 1. BRAKE: If stopped for >60ms, reset acceleration INSTANTLY.
              if (diff > 60) {
                encoderPaceAvg = 100.0f;
                multiplier = 1;
              } else {
                // 2. MOMENTUM: 60% old, 40% new (matches Backup 9 perfectly)
                encoderPaceAvg = (encoderPaceAvg * 0.6f) + ((float)diff * 0.4f);

                // 3. CURVE: Accelerate if avg speed is faster than 40ms/click.
                if (encoderPaceAvg < 40.0f) {
                  multiplier = 1 + (int)((40.0f - encoderPaceAvg) / 5.0f);
                }

                // 4. CAP: Prevent lag. Use user's slider setting (default 10)
                uint8_t cap = (mode->accelMax > 0) ? mode->accelMax : 10;
                if (multiplier > cap)
                  multiplier = cap;
              }
            }

            for (int k = 0; k < multiplier; k++) {
              runMacro(act);
              delay(5);
              releaseMacro(act);
            }
          }
          // ENCODER BUTTON (STATELESS LOGIC)
          else if (e.source == 10) {
            macroPlayer.active = false; // Interrupted by physical input!
            if (e.pressed) {
              encBtnDownTime = now;
              encHoldTriggered = false;
              EncoderMode *mode = stateManager.getCurrentEncoderMode();
              runMacro(&mode->click);
            } else {
              EncoderMode *mode = stateManager.getCurrentEncoderMode();
              releaseMacro(&mode->click);
              // RELEASE EVENT
              if (encBtnDownTime > 0) { // Only process if we saw the press
                if (!encHoldTriggered) {
                  // It was a SHORT CLICK
                  if (strcmp(stateManager.getActiveProfile()->name,
                             "SETTINGS") == 0) {
                    sysState = STATE_MENU;
                    menuSelection = 0;
                    menuScrollOffset = 0;
                  } else {
                    stateManager.cycleEncoderMode();
                    showLayerPopup = true;
                    layerPopupStartTime = now;
                  }
                }
              }
              // RESET ALL FLAGS
              encBtnDownTime = 0;
              encHoldTriggered = false;
            }
          }
        } else if (sysState == STATE_MENU) {
          if (isEditingBrightness) {
            if (e.source == 8) {
              stateManager.changeBrightness(5);
              ledsDirty = true;
            } else if (e.source == 9) {
              stateManager.changeBrightness(-5);
              ledsDirty = true;
            } else if (e.source == 10 && e.pressed) {
              isEditingBrightness = false;
              stateManager.saveBrightness();
            }
          } else {
            if (e.source == 8) {
              menuSelection++;
              if (menuSelection >= MENU_ITEMS) {
                menuSelection = 0;
                menuScrollOffset = 0;
              } else if (menuSelection >= menuScrollOffset + VISIBLE_MENU_ITEMS)
                menuScrollOffset++;
            } else if (e.source == 9) {
              menuSelection--;
              if (menuSelection < 0) {
                menuSelection = MENU_ITEMS - 1;
                menuScrollOffset = MENU_ITEMS - VISIBLE_MENU_ITEMS;
              } else if (menuSelection < menuScrollOffset)
                menuScrollOffset--;
            } else if (e.source == 10 && e.pressed) {
              if (menuSelection == 0)
                stateManager.toggleBatteryPct();
              else if (menuSelection == 1)
                isEditingBrightness = true;
              else if (menuSelection == 2)
                stateManager.cycleEcoMode();
              else if (menuSelection == 3)
                stateManager.cycleEcoTime();
              else if (menuSelection == 4)
                stateManager.toggleWakeOnly();
              else if (menuSelection == 5)
                stateManager.toggleForceBluetooth();
              else if (menuSelection == 6) {
                stateManager.osMode =
                    (stateManager.osMode == OS_WIN) ? OS_MAC : OS_WIN;
                stateManager.saveSetting("osMode", stateManager.osMode);
              } else if (menuSelection == 7) {
                stateManager.toggleHaptic();
              } else if (menuSelection == 8) {
                stateManager.cycleHapticStrength();
                outputEngine.hapticKeyPress(stateManager.hapticEnabled, stateManager.hapticStrength);
              } else if (menuSelection == 9) {
                outputEngine.startPairing();
                sysState = STATE_POPUP;
                popupTitle = "PAIRING";
                isPairingMode = true;
                popupStartTime = millis();
              } else if (menuSelection == 10) {
                stateManager.factoryReset();
                NVIC_SystemReset();
              } else if (menuSelection == 11) {
                sysState = STATE_CAROUSEL;
                // Ensure we don't trigger hold/click logic on exit
                encBtnDownTime = 0;
                encHoldTriggered = false;
              }
            }
          }
        } // Ends if (sysState == STATE_MENU)

        xSemaphoreGive(sysMutex);
      } // Ends if (xSemaphoreTake)
    } // Ends while(inputEngine.hasEvent())

    // --- CHECK FOR HOLD TIMEOUTS AND MACRO TICK ---
    // Must be outside the event loop so it runs continuously!
    if (xSemaphoreTake(sysMutex, portMAX_DELAY) == pdTRUE) {
      if (sysState == STATE_CAROUSEL) {

        // 1. Dual-Role Key Hold Timeout Check
        for (int i = 0; i < 8; i++) {
          if (keyStates[i] == WAITING &&
              (now - keyPressTimes[i] > HOLD_TIMEOUT)) {
            keyStates[i] = HOLDING;
            Macro *secondary =
                &stateManager.getActiveProfile()->keys[i].secondary;
            Serial.printf("[MC] Key Hold Triggered: %d\n", i);
            runMacro(secondary);
            ledsDirty = true; // Trigger LED color change
          }
        }

        // 2. Asynchronous Macro Player Tick
        if (macroPlayer.active && now >= macroPlayer.nextStepTime) {
          if (macroPlayer.currentStep >= macroPlayer.currentMacro->numSteps) {
            macroPlayer.active = false;
          } else {
            Action *step =
                &macroPlayer.currentMacro->steps[macroPlayer.currentStep];
            if (step->type == ACT_DELAY) {
              macroPlayer.nextStepTime = now + step->code;
            } else if (step->type != ACT_NONE) {
              outputEngine.pressAction(step, stateManager.connectionType,
                                       stateManager.osMode);
              delay(15);
              outputEngine.releaseAction(step, stateManager.connectionType,
                                         stateManager.osMode);
              macroPlayer.nextStepTime = now; // Ready for next step immediately
            }
            macroPlayer.currentStep++;
          }
        }
      } else if (sysState == STATE_BT_SHORTCUT) {
        // Continuous check for Hold-to-Pair in BT menu
        for (int i = 0; i < 3; i++) {
          if (btSlotPressTime[i] > 0 && (now - btSlotPressTime[i] >= 2500)) {
            // Held for 2.5 seconds!
            if (stateManager.btSlot != i) {
              // If not on this slot, switch to it first (reboots)
              stateManager.setBtSlot(i);
            } else {
              // Already on this slot, so wipe memory and enter pairing mode
              outputEngine.clearBonds();
              outputEngine.startPairing();
              sysState = STATE_POPUP;
              popupTitle = "PAIRING";
              isPairingMode = true;
              popupStartTime = millis();
              ledsDirty = true;
            }
            btSlotPressTime[i] = 0; // Prevent re-triggering
          }
        }
      }
      xSemaphoreGive(sysMutex);
    }

    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// ==========================================
// TASK: DISPLAY (Core 0, Low Priority)
// ==========================================
void TaskDisplay(void *pvParameters) {
  (void)pvParameters;
  TickType_t startTick = xTaskGetTickCount();

  for (;;) {
    unsigned long now = millis();

    // Check Eco Mode
    if (!isLowPowerMode && stateManager.ecoMode != ECO_OFF &&
        !stateManager.isCharging) {
      if (now - lastActivityTime > stateManager.getTimeoutMs()) {
        if (xSemaphoreTake(sysMutex, portMAX_DELAY) == pdTRUE) {
          isLowPowerMode = true;
          if (stateManager.ecoMode == ECO_AGGR) {
            display.ssd1306_command(SSD1306_DISPLAYOFF);
            pixels.clear();
            pixels.show();
          } else {
            display.dim(true);
          }
          xSemaphoreGive(sysMutex);
        }
      }
    }

    if (!isLowPowerMode) {
      if (xSemaphoreTake(sysMutex, (TickType_t)10) == pdTRUE) {

        // LED Logic
        float brightScale = stateManager.ledBrightness / 255.0;
        bool activeFades = false;
        for (int i = 0; i < 8; i++)
          if (now - ledDecayTime[i] < 300)
            activeFades = true;

        if (sysState == STATE_BT_SHORTCUT) {
          if (ledsDirty) {
            pixels.clear();
            for (int i = 0; i < 3; i++) {
              if (stateManager.btSlot == i) {
                // Active slot (Blue)
                pixels.setPixelColor(i, 0, 0, (uint8_t)(255 * brightScale));
              } else {
                // Inactive slots (White)
                pixels.setPixelColor(i, (uint8_t)(100 * brightScale), (uint8_t)(100 * brightScale), (uint8_t)(100 * brightScale));
              }
            }
            pixels.show();
            ledsDirty = false;
          }
        } else if (sysState == STATE_POPUP && isPairingMode) {
          static unsigned long lastPulseUpdate = 0;
          if (now - lastPulseUpdate > 20) {
            float pulse = (sin(now / 200.0) + 1.0) / 2.0; // 0.0 to 1.0 smooth sine wave
            pixels.clear();
            pixels.setPixelColor(stateManager.btSlot, 
                                 (uint8_t)(255 * pulse * brightScale), 
                                 (uint8_t)(255 * pulse * brightScale), 
                                 (uint8_t)(255 * pulse * brightScale));
            pixels.show();
            lastPulseUpdate = now;
          }
        } else if (ledsDirty || activeFades) {
          Profile *p = stateManager.getActiveProfile();
          for (int i = 0; i < 8; i++) {
            uint32_t baseColor = p->keys[i].ledColor;
            uint8_t r = (baseColor >> 16) & 0xFF;
            uint8_t g = (baseColor >> 8) & 0xFF;
            uint8_t b = baseColor & 0xFF;
            r = (uint8_t)(r * brightScale);
            g = (uint8_t)(g * brightScale);
            b = (uint8_t)(b * brightScale);

            if (keyStates[i] == WAITING) {
              pixels.setPixelColor(i, 255 * brightScale, 255 * brightScale,
                                   255 * brightScale); // White while deciding
            } else if (keyStates[i] == HOLDING) {
              // Distinct Gold/Orange for Hold Macro active
              pixels.setPixelColor(i, 255 * brightScale, 150 * brightScale, 0);
            } else if (now - ledDecayTime[i] < 150) {
              pixels.setPixelColor(i, 255 * brightScale, 255 * brightScale,
                                   255 * brightScale);
            } else {
              pixels.setPixelColor(i, r, g, b);
            }
          }
          pixels.show();
          ledsDirty = false;
        }

        // OLED Logic
        if (sysState == STATE_POPUP) {
          drawPopup();
          if (isPairingMode) {
            if (outputEngine.isBleConnected()) {
              isPairingMode = false;
              popupTitle = "SUCCESS";
              popupMsg = "CONNECTED!";
              popupStartTime = millis();
            }
          } else {
            if (now - popupStartTime > 2000) {
              sysState = STATE_CAROUSEL;
              ledsDirty = true;
            }
          }
        } else if (sysState == STATE_BT_SHORTCUT)
          drawBTShortcutMenu();
        else if (sysState == STATE_CAROUSEL) {
          if (showLayerPopup) {
            drawLayerPopup();
            if (now - layerPopupStartTime > 1200)
              showLayerPopup = false;
          } else {
            drawCarousel();
          }
        } else if (sysState == STATE_MENU)
          drawSettingsMenu();

        xSemaphoreGive(sysMutex);
      }
    }

    unsigned long delayTime = (animState != STATIC) ? 16 : 33;
    vTaskDelayUntil(&startTick, pdMS_TO_TICKS(delayTime));
  }
}

// ==========================================
// SETUP & MAIN LOOP (Logic Task)
// ==========================================
void setup() {
  // The core starts TinyUSB before setup(). On a cable-connected cold boot,
  // detach immediately so macOS cannot enumerate while HID descriptors and
  // flash-backed state are still being initialized. Reattach at the end.
  TinyUSBDevice.detach();
  delay(20);

  analogReadResolution(12);
  Serial.begin(115200);

  // DEBUG LEDs to trace boot crash - NEW COLORS
  pixels.begin();
  pixels.setBrightness(50);
  pixels.clear();
  pixels.setPixelColor(0, 128, 0, 128); // LED 0 = PURPLE (Start)
  pixels.show();

  // CRITICAL: outputEngine.beginUsb() MUST be called first so all TinyUSB HID
  // interfaces (keyboard + consumer control) are registered before the nRF52
  // USB stack starts automatically. No explicit USB.begin() needed on nRF52.
  outputEngine.beginUsb();

  // Now enable the SoftDevice BEFORE initializing the filesystem.
  // Adafruit LittleFS requires the SoftDevice to be running for safe flash writes.
  outputEngine.beginBleCore();

  // Init State Manager to read active BT Slot from settings.json.
  stateManager.begin();

  if (stateManager.bootIntoBT) {
    sysState = STATE_BT_SHORTCUT;
    stateManager.bootIntoBT = false;
    stateManager.saveSettings(); // Clear the flag for next boot
  }

  // Now safely start BLE services with the correct slot
  outputEngine.beginBleServices(stateManager.btSlot);

  Serial.println("\n\n--- BOOT STARTING ---");
  Serial.println("STEP 1: USB Serial Initialized");

  sysMutex = xSemaphoreCreateMutex();
  Serial.println("STEP 2: Mutex Created");

  Serial.println("STEP 4: Init State Manager (FS/Prefs)...");
  // stateManager already initialized above.
  Serial.println("STEP 4: DONE");

  Serial.println("STEP 5: Init Input Engine...");
  inputEngine.begin();
  Serial.println("STEP 5: DONE");

  Serial.println("STEP 6: Init OLED...");
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("CRITICAL: OLED FAILED INITIALIZATION!");
  } else {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println("BOOTING...");
    display.println("Macro Controller Pad");
    display.println("Haptic: initializing...");
    display.display();
    Serial.println("STEP 6: DONE");
  }

  Serial.println("STEP 6b: Init Haptics...");
  outputEngine.initHaptics(stateManager.hapticEnabled, stateManager.hapticStrength);
  Serial.println("STEP 6b: DONE");

  // Show haptic result on OLED — visible even if serial output is swallowed by BLE tasks
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("BOOTING...");
  display.println("Macro Controller Pad");
  if (outputEngine.isHapticOk()) {
    display.println("Haptic: OK");
  } else {
    display.println("Haptic: unavailable");
  }
  display.display();

  Serial.println("STEP 7: Init LEDs...");
  pixels.begin();
  pixels.setBrightness(255);
  pixels.setPixelColor(0, 0, 0, 255); // Blue flash on boot
  pixels.show();
  Serial.println("STEP 7: DONE");

  lastActivityTime = millis();

  Serial.println("STEP 8: Starting Tasks...");
  // nRF52 is single-core, use standard xTaskCreate. Stack size is in words (1024 words = 4096 bytes)
  xTaskCreate(TaskInput, "InputTask", 1024, NULL, 2, NULL);
  xTaskCreate(TaskDisplay, "DispTask", 1024, NULL, 1, NULL);

  Serial.println("STEP 9: Bluetooth Stack spawning in background...");

  // All USB interfaces, state, and worker tasks are ready. The host now sees
  // one complete, stable descriptor set regardless of cable-at-boot state.
  TinyUSBDevice.attach();

  Serial.println("--- BOOT COMPLETE ---");
}

void loop() {
  unsigned long now = millis();

  if (Serial.available()) {
    if (xSemaphoreTake(sysMutex, portMAX_DELAY) == pdTRUE) {
      stateManager.handleWebSerial();
      // FIX: INSTANT UPDATE after Serial Command
      ledsDirty = true;
      if (isLowPowerMode) {
        isLowPowerMode = false;
        display.ssd1306_command(SSD1306_DISPLAYON);
        display.dim(false);
      }
      xSemaphoreGive(sysMutex);
    }
  }

  if (now - lastBatteryUpdate > 2000) {
    // Median sampling rejects short LED/radio load spikes much better than a
    // simple average and keeps the displayed percentage visually stable.
    uint16_t samples[15];
    for (int i = 0; i < 15; i++) {
      uint16_t sample = analogRead(BATT_LEVEL_PIN);
      int j = i;
      while (j > 0 && samples[j - 1] > sample) {
        samples[j] = samples[j - 1];
        j--;
      }
      samples[j] = sample;
      delayMicroseconds(80);
    }
    float voltage = (samples[7] / 4095.0f) * 3.3f * BAT_MULTIPLIER * BAT_CALIBRATION;
    stateManager.updateBattery(voltage);
    lastBatteryUpdate = now;
  }

  static unsigned long lastHeartbeat = 0;
  if (now - lastHeartbeat > 500) {
    Serial.printf("[LOOP] Heartbeat... (BLE=%d)\n", outputEngine.isBleConnected());
    lastHeartbeat = now;
  }

  delay(10);
}

// ==========================================
// GRAPHICS HELPERS
// ==========================================

void drawCompactBattery(int x, int y, int pct, bool charging) {
  display.drawRoundRect(x, y + 4, 14, 8, 1, SSD1306_WHITE);
  display.drawLine(x + 14, y + 6, x + 14, y + 9, SSD1306_WHITE);
  if (charging) {
    display.fillRect(x + 2, y + 5, 10, 6, SSD1306_BLACK);
    display.drawBitmap(x + 4, y + 4, icon_bolt_small, 8, 8, SSD1306_WHITE);
  } else {
    int fillWidth = map(pct, 0, 100, 0, 10);
    if (fillWidth > 0)
      display.fillRect(x + 2, y + 6, fillWidth, 4, SSD1306_WHITE);
  }
}

bool shouldDrawPixel(int x, int y, int fade) {
  if (fade == 3)
    return true;
  if (fade == 0)
    return false;
  if (fade == 2)
    return ((x + y) % 2 == 0);
  if (fade == 1)
    return ((x % 2 == 0) && (y % 2 == 0));
  return false;
}

void drawScaledBitmap(int cx, int cy, const unsigned char *bitmap, int iconId,
                      float scale, int fade) {
  if (scale <= 0.1 || fade == 0)
    return;
  const uint8_t *customData = NULL;
  if (iconId >= 4) {
    customData = stateManager.getIconData(iconId);
    if (customData == NULL) {
      iconId = 3;
      bitmap = profileIcons[3];
    }
  }
  int originalW = 32;
  int newW = (int)(originalW * scale);
  if (newW % 2 != 0)
    newW++;
  int newH = (int)(originalW * scale);
  if (newH % 2 != 0)
    newH++;
  int startX = cx - (newW / 2);
  int startY = cy - (newH / 2);
  float step = 32.0 / (float)newW;
  int byteWidth = 4;
  for (int j = 0; j < newH; j++) {
    int origY = (int)(j * step);
    if (origY > 31)
      origY = 31;
    for (int i = 0; i < newW; i++) {
      int origX = (int)(i * step);
      if (origX > 31)
        origX = 31;
      if (!shouldDrawPixel(startX + i, startY + j, fade))
        continue;
      uint8_t byte;
      if (customData != NULL)
        byte = customData[origY * 4 + (origX / 8)];
      else
        byte = pgm_read_byte(bitmap + origY * byteWidth + origX / 8);
      if (byte & (0x80 >> (origX & 7)))
        display.drawPixel(startX + i, startY + j, SSD1306_WHITE);
    }
  }
}

void drawCanvasToScreen(int fade) {
  if (fade == 0)
    return;
  uint8_t *buffer = textCanvas.getBuffer();
  for (int y = 0; y < 16; y++) {
    for (int x = 0; x < 128; x++) {
      if (buffer[y * 16 + x / 8] & (0x80 >> (x & 7))) {
        if (shouldDrawPixel(x, y, fade))
          display.drawPixel(x, y, SSD1306_WHITE);
      }
    }
  }
}

void drawLayerPopup() {
  display.clearDisplay();
  display.drawRoundRect(8, 14, 112, 36, 4, SSD1306_WHITE);
  display.fillRect(10, 16, 108, 32, SSD1306_BLACK);
  display.setFont(NULL);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Title: "ENCODER LAYER"
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds("ENCODER LAYER", 0, 0, &x1, &y1, &w, &h);
  display.setCursor(64 - (w / 2), 19);
  display.print("ENCODER LAYER");

  // Inverted mode name bar
  EncoderMode *m = stateManager.getCurrentEncoderMode();
  display.fillRoundRect(12, 30, 104, 12, 2, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  String label =
      String(m->name) + " (" +
      String(stateManager.getActiveProfile()->activeEncModeIndex + 1) + "/" +
      String(stateManager.getActiveProfile()->modeCount) + ")";
  display.getTextBounds(label, 0, 0, &x1, &y1, &w, &h);
  display.setCursor(64 - (w / 2), 32);
  display.print(label);

  display.display();
}

void drawBTShortcutMenu() {
  display.clearDisplay();
  display.setFont(NULL);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Title
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds("CONNECTION", 0, 0, &x1, &y1, &w, &h);
  display.setCursor(64 - (w / 2), 2);
  display.print("CONNECTION");

  // Routing Status Banner
  const char *routing = "DISCONNECTED";
  if (stateManager.forceBluetooth) {
    routing = outputEngine.isBleConnected() ? "ROUTING: BLUETOOTH" : (isPairingMode ? "STATUS: ADVERTISING" : "ROUTING: BLUETOOTH");
  } else if (TinyUSBDevice.mounted()) {
    routing = "ROUTING: USB (PC)";
  } else if (outputEngine.isBleConnected()) {
    routing = "ROUTING: BLUETOOTH";
  } else {
    routing = isPairingMode ? "STATUS: ADVERTISING" : "DISCONNECTED";
  }

  // Draw inverted banner for routing
  display.fillRoundRect(4, 14, 120, 14, 2, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.getTextBounds(routing, 0, 0, &x1, &y1, &w, &h);
  display.setCursor(64 - (w / 2), 17);
  display.print(routing);
  display.setTextColor(SSD1306_WHITE);

  // Dynamic Connection States
  char s1[30], s2[30], s3[30];
  const char* activeState = outputEngine.isBleConnected() ? "- CONNECTED" : "- SEARCHING";
  if (isPairingMode) activeState = "- PAIRING";
  
  sprintf(s1, "[K1] Slot 1 %s", stateManager.btSlot == 0 ? activeState : "");
  sprintf(s2, "[K2] Slot 2 %s", stateManager.btSlot == 1 ? activeState : "");
  sprintf(s3, "[K3] Slot 3 %s", stateManager.btSlot == 2 ? activeState : "");

  display.setCursor(4, 33);
  display.print(s1);
  display.setCursor(4, 43);
  display.print(s2);
  display.setCursor(4, 53);
  display.print(s3);

  // K8 USB Override Toggle on right side
  display.setCursor(100, 33);
  display.print("[K8]");
  display.setCursor(100, 43);
  display.print("ROUTE");
  display.setCursor(100, 53);
  display.print(stateManager.forceBluetooth ? "FORCE" : "AUTO");
  
  // Draw a dividing line
  display.drawLine(96, 31, 96, 61, SSD1306_WHITE);

  display.display();
}

void drawPopup() {
  display.clearDisplay();
  display.drawRoundRect(10, 10, 108, 44, 4, SSD1306_WHITE);
  display.fillRect(12, 12, 104, 40, SSD1306_BLACK);
  display.setFont(NULL);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds(popupTitle, 0, 0, &x1, &y1, &w, &h);
  display.setCursor(64 - (w / 2), 20);
  display.print(popupTitle);
  
  display.drawLine(20, 30, 108, 30, SSD1306_WHITE);
  
  if (isPairingMode) {
    if ((millis() / 500) % 2 == 0) {
      display.getTextBounds("Advertising...", 0, 0, &x1, &y1, &w, &h);
      display.setCursor(64 - (w / 2), 38);
      display.print("Advertising...");
    }
    display.getTextBounds("Click to Cancel", 0, 0, &x1, &y1, &w, &h);
    display.setCursor(64 - (w / 2), 52);
    display.print("Click to Cancel");
  } else {
    display.getTextBounds(popupMsg, 0, 0, &x1, &y1, &w, &h);
    display.setCursor(64 - (w / 2), 38);
    display.print(popupMsg);
  }
  display.display();
}

void drawSettingsMenu() {
  display.clearDisplay();
  display.setFont(NULL);
  display.setTextSize(1);
  display.setCursor(40, 2);
  display.print("SETTINGS");
  display.drawLine(0, 12, 128, 12, SSD1306_WHITE);

  const char *labels[12] = {
      "Show %:",   "LED Level:", "Eco Mode:", "Timeout:", "Wake Inp:",
      "Force BT:", "OS Mode:",   "Haptics:",  "Hap Str:", "Pair New:",
      "Reset:",    "Exit"};
  char val0[10];
  sprintf(val0, "%s", stateManager.showBatteryPct ? "ON" : "OFF");
  char val1[16];
  isEditingBrightness
      ? sprintf(val1, "< %d%% >",
                map(stateManager.ledBrightness, 5, 255, 2, 100))
      : sprintf(val1, "%d%%", map(stateManager.ledBrightness, 5, 255, 2, 100));
  char val2[10];
  stateManager.ecoMode == ECO_OFF
      ? sprintf(val2, "OFF")
      : (stateManager.ecoMode == ECO_BASIC ? sprintf(val2, "BASIC")
                                           : sprintf(val2, "AGGR"));
  char val3[10];
  stateManager.ecoTime == TIME_1M
      ? sprintf(val3, "1m")
      : (stateManager.ecoTime == TIME_3M ? sprintf(val3, "3m")
                                         : sprintf(val3, "5m"));
  char val4[10];
  sprintf(val4, "%s", stateManager.wakeOnly ? "WAKE" : "ACT");
  char val5[10];
  sprintf(val5, "%s", stateManager.forceBluetooth ? "ON" : "OFF");
  char val6[10];
  sprintf(val6, "%s", stateManager.osMode == OS_WIN ? "WIN" : "MAC");
  char val7[10];
  sprintf(val7, "%s", stateManager.hapticEnabled ? "ON" : "OFF");
  char val8[10] = "GO";
  const char *strengthNames[3] = {"SOFT", "MED", "STRONG"};
  sprintf(val8, "%s", strengthNames[stateManager.hapticStrength]);
  char val9[10] = "GO";
  char val10[10] = "ALL";
  char val11[10] = ">";

  const char *values[12] = {val0, val1, val2, val3, val4, val5,
                            val6, val7, val8, val9, val10, val11};
  int startY = 16;
  int rowHeight = 9;

  for (int i = 0; i < VISIBLE_MENU_ITEMS; i++) {
    int itemIndex = menuScrollOffset + i;
    if (itemIndex >= MENU_ITEMS)
      break;
    int y = startY + (i * rowHeight);
    if (itemIndex == menuSelection) {
      display.fillRect(0, y - 1, 128, 9, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    } else {
      display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
    }
    display.setCursor(5, y);
    display.print(labels[itemIndex]);
    display.setCursor(75, y);
    display.print(values[itemIndex]);
  }
  // Scroll indicators
  if (menuScrollOffset > 0) {
    // Up arrow ▲
    display.fillTriangle(123, 16, 120, 20, 126, 20, SSD1306_WHITE);
  }
  if (menuScrollOffset + VISIBLE_MENU_ITEMS < MENU_ITEMS) {
    // Down arrow ▼
    display.fillTriangle(123, 63, 120, 59, 126, 59, SSD1306_WHITE);
  }
  display.display();
}

void drawCarousel() {
  display.clearDisplay();
  int pct = stateManager.getBatteryPercentage();
  drawCompactBattery(0, 0, pct, stateManager.isCharging);
  int leftOccupiedWidth = 16;
  if (stateManager.showBatteryPct) {
    display.setFont(NULL);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(18, 4);
    display.print(pct);
    display.print("%");
    leftOccupiedWidth = 18 + ((pct == 100) ? 25 : (pct >= 10) ? 19 : 13);
  }
  int icon1_X = 120;
  int icon2_X = 110;
  const unsigned char *connIcon;
  if (stateManager.connectionType == CONN_USB)
    connIcon = icon_usb;
  else
    connIcon = (outputEngine.isBleConnected() || (millis() / 500) % 2 == 0)
                   ? icon_bt
                   : NULL;
  if (connIcon)
    display.drawBitmap(icon1_X, 2, connIcon, 8, 8, SSD1306_WHITE);
  if (stateManager.ecoMode != ECO_OFF)
    display.drawBitmap(icon2_X, 2, icon_eco, 8, 8, SSD1306_WHITE);

  textCanvas.fillScreen(0);
  textCanvas.setFont(NULL);
  textCanvas.setTextSize(1);
  const char *name = stateManager.getActiveProfile()->name;
  int len = strlen(name);
  int charW = 6;
  int nameStartX = 64 - ((len * charW) / 2);
  if (nameStartX < leftOccupiedWidth + 4)
    nameStartX = leftOccupiedWidth + 4;
  textCanvas.setCursor(nameStartX, 4);
  textCanvas.print(name);
  int textFade = 3;
  if (animState != STATIC) {
    float p = (float)(millis() - animStartTime) / ANIM_DURATION;
    if (p < 0.2)
      textFade = 1;
    else if (p < 0.4)
      textFade = 2;
    else
      textFade = 3;
  }
  drawCanvasToScreen(textFade);

  bool lAct = (millis() - leftChevronTime < 200);
  bool rAct = (millis() - rightChevronTime < 200);
  int lOff = (lAct && (millis() - leftChevronTime < 75)) ? -4 : 0;
  display.drawLine(6 + lOff + 6, 36, 6 + lOff, 44, 1);
  display.drawLine(6 + lOff, 44, 6 + lOff + 6, 52, 1);
  if (lAct) {
    display.drawLine(6 + lOff + 7, 36, 6 + lOff + 1, 44, 1);
    display.drawLine(6 + lOff + 1, 44, 6 + lOff + 7, 52, 1);
  }
  int rOff = (rAct && (millis() - rightChevronTime < 75)) ? 4 : 0;
  display.drawLine(114 + rOff, 36, 114 + rOff + 6, 44, 1);
  display.drawLine(114 + rOff + 6, 44, 114 + rOff, 52, 1);
  if (rAct) {
    display.drawLine(114 + rOff + 1, 36, 114 + rOff + 7, 44, 1);
    display.drawLine(114 + rOff + 7, 44, 114 + rOff + 1, 52, 1);
  }

  int centerY = 40;
  int centerX = 64;
  int currentIdx = stateManager.currentProfileIndex;
  int totalProfiles = stateManager.getProfileCount();
  int prevIdx = (currentIdx - 1 + totalProfiles) % totalProfiles;
  int nextIdx = (currentIdx + 1) % totalProfiles;
  int curIconId = stateManager.getProfileIconId(currentIdx);
  int prevIconId = stateManager.getProfileIconId(prevIdx);
  int nextIconId = stateManager.getProfileIconId(nextIdx);
  if (animState == STATIC) {
    drawScaledBitmap(centerX, centerY,
                     profileIcons[curIconId >= 4 ? 0 : curIconId], curIconId,
                     1.0, 3);
  } else {
    float p = (float)(millis() - animStartTime) / ANIM_DURATION;
    if (p >= 1.0) {
      animState = STATIC;
      p = 1.0;
    }

    float ease = 1 - pow(1 - p, 3);
    int travelDist = 50;
    float inScale = 0.5 + (0.5 * ease);
    int inFade = (p > 0.5) ? 3 : (p > 0.2) ? 2 : 1;
    float outScale = 1.0 - (0.5 * ease);
    int outFade = (p < 0.3) ? 2 : (p < 0.5) ? 1 : 0;
    if (animState == SLIDE_LEFT) {
      drawScaledBitmap((centerX + travelDist) - (int)(travelDist * ease),
                       centerY, profileIcons[curIconId >= 4 ? 0 : curIconId],
                       curIconId, inScale, inFade);
      drawScaledBitmap(centerX - (int)(travelDist * ease), centerY,
                       profileIcons[prevIconId >= 4 ? 0 : prevIconId],
                       prevIconId, outScale, outFade);
    } else {
      drawScaledBitmap((centerX - travelDist) + (int)(travelDist * ease),
                       centerY, profileIcons[curIconId >= 4 ? 0 : curIconId],
                       curIconId, inScale, inFade);
      drawScaledBitmap(centerX + (int)(travelDist * ease), centerY,
                       profileIcons[nextIconId >= 4 ? 0 : nextIconId],
                       nextIconId, outScale, outFade);
    }
  }
  display.display();
}
