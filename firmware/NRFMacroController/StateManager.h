#ifndef STATE_MANAGER_H
#define STATE_MANAGER_H

#include "Config.h"
#include <Adafruit_TinyUSB.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <vector>

using namespace Adafruit_LittleFS_Namespace;

enum EcoMode { ECO_OFF, ECO_BASIC, ECO_AGGR };
enum EcoTime { TIME_1M, TIME_3M, TIME_5M };

struct ProfileMeta {
  String filename;
  String displayName;
  uint8_t iconId;
};

class StateManager {
private:
  Profile  currentProfile;
  float    batterySmoothed = 0.0f;
  int8_t   batteryDisplayedPct = -1;
  String   serialBuffer    = "";
  std::vector<ProfileMeta> profileList;

  uint8_t  iconCache[32][128];
  bool     iconCacheValid[32] = {};

  const float lipoTable[11][2] = {
    {4.10,100},{4.00,90},{3.90,80},{3.80,70},{3.75,60},{3.70,50},
    {3.60,30}, {3.50,15},{3.40,5}, {3.30,0}, {3.00,0}
  };

public:
  // ---- settings.json helpers ----
  void saveSettings() {
    JsonDocument doc;
    doc["forceBT"]   = forceBluetooth;
    doc["bright"]    = ledBrightness;
    doc["ecoMode"]   = (int)ecoMode;
    doc["ecoTime"]   = (int)ecoTime;
    doc["showBat"]   = showBatteryPct;
    doc["wake"]      = wakeOnly;
    doc["osMode"]    = (int)osMode;
    doc["haptic"]    = hapticEnabled;
    doc["hapticStrength"] = hapticStrength;
    doc["btSlot"]    = btSlot;
    doc["bootBT"]    = bootIntoBT;
    File f(InternalFS);
    InternalFS.remove("/settings.json"); // Force delete to prevent COW rollback on reset
    if (f.open("/settings.json", FILE_O_WRITE)) {
      String buffer;
      serializeJson(doc, buffer);
      f.print(buffer);
      f.flush(); // Ensure data is pushed to flash
      f.close();
    }
  }

  void loadSettingsFromFS() {
    File f(InternalFS);
    if (!f.open("/settings.json", FILE_O_READ)) return;
    JsonDocument doc;
    if (!deserializeJson(doc, f)) {
      forceBluetooth = doc["forceBT"]  | false;
      ledBrightness  = doc["bright"]   | (uint8_t)40;
      ecoMode        = (EcoMode)(doc["ecoMode"] | 0);
      ecoTime        = (EcoTime)(doc["ecoTime"] | 0);
      showBatteryPct = doc["showBat"]  | false;
      wakeOnly       = doc["wake"]     | true;
      osMode         = (OsType)(doc["osMode"]   | 0);
      hapticEnabled  = doc["haptic"]   | true;
      hapticStrength = constrain((int)(doc["hapticStrength"] | 1), 0, 2);
      btSlot         = doc["btSlot"]   | 0;
      bootIntoBT     = doc["bootBT"]   | false;
    }
    f.close();
  }

  uint8_t  currentProfileIndex = 0;
  bool     showBatteryPct      = false;
  EcoMode  ecoMode             = ECO_OFF;
  EcoTime  ecoTime             = TIME_1M;
  bool     wakeOnly            = true;
  bool     forceBluetooth      = false;
  uint8_t  ledBrightness       = 40;
  OsType   osMode              = OS_WIN;
  bool     needsRedraw         = false;
  bool     isCharging          = false;
  ConnType connectionType      = CONN_USB;
  bool     hapticEnabled       = true;
  uint8_t  hapticStrength      = 1;  // 0 = soft, 1 = medium, 2 = strong
  uint8_t  btSlot              = 0;
  bool     bootIntoBT          = false;

  void setBtSlot(uint8_t slot) {
    if (slot >= 3) return; // Only 3 slots (0, 1, 2)
    if (btSlot != slot) {
      btSlot = slot;
      bootIntoBT = true;

      // CRITICAL: Disconnect active Bluetooth link to stop SoftDevice interrupts!
      // If we try to write to LittleFS while the Mac is actively pinging the 
      // SoftDevice every 11ms, the flash erase operation will be interrupted, 
      // causing LittleFS to rollback the change (Copy-On-Write fail) or HardFault.
      uint16_t conn_hdl = Bluefruit.connHandle();
      if (conn_hdl != BLE_CONN_HANDLE_INVALID) {
        Bluefruit.disconnect(conn_hdl);
        delay(150); // Wait for disconnect to finalize
      }

      saveSettings();
      delay(500); // Wait for the flash erase/write callbacks to finish
      NVIC_SystemReset();
    }
  }

  void begin() {
    pinMode(VBUS_SENSE_PIN, INPUT);
    serialBuffer.reserve(8192);

    extern Adafruit_NeoPixel pixels;
    pixels.setPixelColor(5, 255, 0, 0); // Red - Before InternalFS.begin
    pixels.show();

    if (!InternalFS.begin()) {
      LOG_INFO("FS", "InternalFS mount failed — formatting");
      InternalFS.format();
      InternalFS.begin();
    }

    pixels.setPixelColor(5, 255, 128, 0); // Orange - After InternalFS.begin
    pixels.show();

    loadSettingsFromFS();

    pixels.setPixelColor(5, 255, 255, 0); // Yellow - After loadSettings
    pixels.show();

    loadIconCache();

    pixels.setPixelColor(5, 0, 255, 0); // Green - After icon cache
    pixels.show();

    scanProfiles();

    pixels.setPixelColor(5, 0, 0, 255); // Blue - After scan
    pixels.show();

    // SETTINGS is always appended by scanProfiles, so empty() is never true.
    // Check size <= 1 meaning only SETTINGS exists (no real profiles).
    if (profileList.size() <= 1) {
      pixels.setPixelColor(6, 255, 0, 0); // Red - entering createDefaults
      pixels.show();
      createDefaults();
      pixels.setPixelColor(6, 0, 255, 0); // Green - exited createDefaults
      pixels.show();
    } else {
      pixels.setPixelColor(6, 0, 0, 255); // Blue - entering loadProfile
      pixels.show();
      loadProfile(0);
      pixels.setPixelColor(6, 255, 255, 0); // Yellow - exited loadProfile
      pixels.show();
    }

    pixels.setPixelColor(5, 255, 0, 255); // Purple - Done
    pixels.show();
  }

  void saveSetting(const char* key, uint8_t val) {
    // Individual setting saves re-write the whole settings.json
    // (small file, no wear concern at this frequency)
    saveSettings();
  }
  void saveSettingBool(const char* key, bool val) { saveSettings(); }

  // ---- Icon cache ----
  void loadIconCache() {
    for (int i = 4; i <= 30; i++) {
      iconCacheValid[i] = false;
      String path = "/icon_" + String(i) + ".bin";
      File f(InternalFS);
      if (f.open(path.c_str(), FILE_O_READ)) {
        if (f.size() == 128 && f.read(iconCache[i], 128) == 128) iconCacheValid[i] = true;
        f.close();
      }
    }
  }
  const uint8_t* getIconData(int id) {
    if (id < 4 || id > 30 || !iconCacheValid[id]) return nullptr;
    return iconCache[id];
  }

  // ---- Profile scanning ----
  void scanProfiles() {
    profileList.clear();
    File root(InternalFS);
    if (root.open("/", FILE_O_READ)) {
      File f(InternalFS);
      while (f.openNextFile(root)) {
        String name = f.name();
        if (name.endsWith(".json") && name.indexOf("profile") >= 0) {
          if (!name.startsWith("/")) name = "/" + name;
          ProfileMeta meta;
          meta.filename = name;
          File jf(InternalFS);
          if (jf.open(name.c_str(), FILE_O_READ)) {
            JsonDocument doc;
            if (!deserializeJson(doc, jf)) {
              meta.displayName = doc["name"].as<String>();
              meta.iconId      = doc["icon"] | 0;
              profileList.push_back(meta);
            }
            jf.close();
          }
        }
        f.close();
      }
      root.close();
    }
    // Insertion sort — avoids std::sort / <algorithm> dependency on stripped nRF52 libstdc++
    for (int i = 1; i < (int)profileList.size(); i++) {
      ProfileMeta key = profileList[i];
      int j = i - 1;
      while (j >= 0 && profileList[j].filename > key.filename) {
        profileList[j + 1] = profileList[j];
        j--;
      }
      profileList[j + 1] = key;
    }

    ProfileMeta settings;
    settings.filename    = "";
    settings.displayName = "SETTINGS";
    settings.iconId      = 3;
    profileList.push_back(settings);
  }

  int     getProfileCount()          { return (int)profileList.size(); }
  uint8_t getProfileIconId(int idx)  {
    if (idx < 0 || idx >= (int)profileList.size()) return 0;
    return profileList[idx].iconId;
  }

  // ---- JSON helpers ----
  bool saveJson(const char* path, JsonDocument& doc) {
    // LittleFS FILE_O_WRITE appends on this nRF52 core. Remove first so every
    // profile contains exactly one JSON document.
    InternalFS.remove(path);
    File f(InternalFS);
    if (!f.open(path, FILE_O_WRITE)) {
      Serial.print("{\"type\":\"error\", \"msg\":\"saveJson failed to open: ");
      Serial.print(path);
      Serial.println("\"}");
      return false;
    }

    // Serialize to RAM first, then bulk write.
    // ArduinoJson writes byte-by-byte if passed a File directly, which
    // triggers a known HardFault bug in Adafruit_LittleFS on nRF52.
    String buffer;
    serializeJson(doc, buffer);

    f.print(buffer);
    f.close();
    return true;
  }

  void addKey(JsonArray& arr, int code, int mod, uint32_t color, uint8_t type = 1) {
    JsonObject k  = arr.add<JsonObject>();
    k["color"]    = color;
    JsonArray  pa = k["primary"].to<JsonArray>();
    JsonObject ps = pa.add<JsonObject>();
    ps["type"] = type; ps["code"] = code; ps["mod"] = mod;
    JsonArray  sa = k["secondary"].to<JsonArray>();
    JsonObject ss = sa.add<JsonObject>();
    ss["type"] = 0; ss["code"] = 0; ss["mod"] = 0;
  }

  void addEnc(JsonArray& arr, String name, int cw, int cwM, int ccw, int ccwM,
              bool accel, uint8_t cwT = 1, uint8_t ccwT = 1) {
    JsonObject m = arr.add<JsonObject>();
    m["name"]     = name;
    JsonObject cS = m["cw"].to<JsonObject>();
    cS["type"] = cwT; cS["code"] = cw; cS["mod"] = cwM;
    JsonObject ccS = m["ccw"].to<JsonObject>();
    ccS["type"] = ccwT; ccS["code"] = ccw; ccS["mod"] = ccwM;
    JsonObject click = m["click"].to<JsonObject>();
    click["type"] = ACT_NONE; click["code"] = 0; click["mod"] = 0;
    m["accel"]    = accel;
    m["accelMax"] = 15;
  }

  void parseMacro(JsonVariant src, Macro& dest, uint8_t defType = 0) {
    dest.numSteps = 0;
    if (src.is<JsonArray>()) {
      JsonArray a = src.as<JsonArray>();
      for (size_t i = 0; i < a.size() && i < MAX_MACRO_STEPS; i++) {
        dest.steps[i].type      = a[i]["type"] | defType;
        dest.steps[i].code      = a[i]["code"] | 0;
        dest.steps[i].modifiers = a[i]["mod"]  | 0;
        dest.steps[i].value     = a[i]["mod"]  | 0;
        dest.numSteps++;
      }
    } else if (src.is<JsonObject>()) {
      dest.steps[0].type      = src["type"] | defType;
      dest.steps[0].code      = src["code"] | 0;
      dest.steps[0].modifiers = src["mod"]  | 0;
      dest.steps[0].value     = src["mod"]  | 0;
      dest.numSteps = 1;
    } else {
      dest.steps[0] = {defType, 0, 0, 0};
      dest.numSteps = 1;
    }
  }

  void applyJsonToProfile(JsonVariant doc) {
    strlcpy(currentProfile.name, doc["name"] | "UNKNOWN", sizeof(currentProfile.name));
    currentProfile.iconId            = doc["icon"]      | 0;
    currentProfile.activeEncModeIndex = 0;
    currentProfile.modeCount         = doc["modeCount"] | 1;
    if (currentProfile.modeCount < 1) currentProfile.modeCount = 1;
    if (currentProfile.modeCount > NUM_ENC_MODES) currentProfile.modeCount = NUM_ENC_MODES;

    JsonArray keys = doc["keys"];
    for (int i = 0; i < 8; i++) {
      if (i < (int)keys.size()) {
        currentProfile.keys[i].ledColor = keys[i]["color"] | (uint32_t)0x00FF00;
        if (keys[i]["primary"].is<JsonVariant>())
          parseMacro(keys[i]["primary"],   currentProfile.keys[i].primary,   1);
        else
          parseMacro(keys[i],              currentProfile.keys[i].primary,   1);
        if (keys[i]["secondary"].is<JsonVariant>())
          parseMacro(keys[i]["secondary"], currentProfile.keys[i].secondary, 0);
        else {
          currentProfile.keys[i].secondary.numSteps    = 1;
          currentProfile.keys[i].secondary.steps[0]    = {0,0,0,0};
        }
      } else {
        currentProfile.keys[i].primary.numSteps   = 0;
        currentProfile.keys[i].secondary.numSteps = 0;
      }
    }

    JsonArray modes = doc["encModes"];
    for (int i = 0; i < NUM_ENC_MODES; i++) {
      if (i < (int)modes.size()) {
        strlcpy(currentProfile.encModes[i].name, modes[i]["name"] | "Mode", MODE_NAME_LEN);
        parseMacro(modes[i]["cw"],  currentProfile.encModes[i].cw,  1);
        parseMacro(modes[i]["ccw"], currentProfile.encModes[i].ccw, 1);
        parseMacro(modes[i]["click"], currentProfile.encModes[i].click, 0);
        currentProfile.encModes[i].acceleration = modes[i]["accel"]    | false;
        currentProfile.encModes[i].accelMax     = modes[i]["accelMax"] | (uint8_t)15;
      } else {
        currentProfile.encModes[i].cw.numSteps = 0;
        currentProfile.encModes[i].ccw.numSteps = 0;
        currentProfile.encModes[i].click.numSteps = 0;
      }
    }
  }

  bool loadProfile(int index) {
    if (index < 0 || index >= (int)profileList.size()) return false;
    String path = profileList[index].filename;
    if (path.length() == 0) {
      strlcpy(currentProfile.name, "SETTINGS", sizeof(currentProfile.name));
      currentProfile.iconId = 3;
      for (int i = 0; i < 8; i++) {
        currentProfile.keys[i].ledColor = 0x222222;
        currentProfile.keys[i].primary.numSteps = 0;
        currentProfile.keys[i].secondary.numSteps = 0;
      }
      currentProfile.activeEncModeIndex = 0;
      currentProfile.modeCount = 1;
      currentProfile.encModes[0].cw.numSteps = 0;
      currentProfile.encModes[0].ccw.numSteps = 0;
      currentProfile.encModes[0].click.numSteps = 0;
      currentProfileIndex = index;
      needsRedraw = true;
      return true;
    }

    File f(InternalFS);
    if (!f.open(path.c_str(), FILE_O_READ)) return false;

    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, f);
    f.close();

    if (error) {
      return false;
    }

    applyJsonToProfile(doc.as<JsonVariant>());

    currentProfileIndex = index;
    needsRedraw = true;
    return true;
  }

  void nextProfile() {
    if (profileList.empty()) return;
    currentProfileIndex = (currentProfileIndex + 1) % profileList.size();
    loadProfile(currentProfileIndex);
  }
  void prevProfile() {
    if (profileList.empty()) return;
    currentProfileIndex = (currentProfileIndex == 0)
      ? (uint8_t)(profileList.size() - 1) : currentProfileIndex - 1;
    loadProfile(currentProfileIndex);
  }

  Profile*      getActiveProfile()      { return &currentProfile; }
  EncoderMode*  getCurrentEncoderMode() {
    return &currentProfile.encModes[currentProfile.activeEncModeIndex];
  }
  void cycleEncoderMode() {
    if (currentProfile.modeCount < 1) currentProfile.modeCount = 1;
    currentProfile.activeEncModeIndex =
      (currentProfile.activeEncModeIndex + 1) % currentProfile.modeCount;
  }

  // ---- Battery / Power ----
  void updateBattery(float voltage) {
    // Charging: VBUS sense pin HIGH = USB 5V present (data OR charge-only cable)
    isCharging = (digitalRead(VBUS_SENSE_PIN) == HIGH);

    // Connection type logic:
    //   CONN_USB  = TinyUSB HID stack is mounted (data cable, host enumerated us)
    //   CONN_BLE  = everything else (charge-only cable, battery, BLE)
    // NOTE: isCharging is HIGH for BOTH data cables and charge-only cables,
    // so we can NOT use !isCharging as a gate for USB — use mounted() alone.
    if (forceBluetooth) {
      connectionType = CONN_BLE;
    } else if (TinyUSBDevice.mounted()) {
      connectionType = CONN_USB;
    } else {
      connectionType = CONN_BLE;
    }

    // Reject impossible samples, initialize from the first real reading, then
    // use a moderate low-pass filter. The old 3.7 V seed plus a 2% filter took
    // several minutes to converge and made every reboot show a misleading 50%.
    if (voltage < 2.5f || voltage > 4.5f) return;
    if (batterySmoothed == 0.0f) {
      batterySmoothed = voltage;
    } else {
      const float alpha = isCharging ? 0.06f : 0.12f;
      batterySmoothed += alpha * (voltage - batterySmoothed);
    }
  }

  int getBatteryPercentage() {
    float v = batterySmoothed;
    if (v >= lipoTable[0][0])  { batteryDisplayedPct = 100; return 100; }
    if (v <= lipoTable[10][0]) { batteryDisplayedPct = 0; return 0; }
    for (int i = 0; i < 10; i++) {
      if (v <= lipoTable[i][0] && v >= lipoTable[i+1][0]) {
        float pct = lipoTable[i+1][1] + (v - lipoTable[i+1][0])
          * (lipoTable[i][1] - lipoTable[i+1][1])
          / (lipoTable[i][0]  - lipoTable[i+1][0]);
        int candidate = constrain((int)(pct + 0.5f), 0, 100);
        // Two-point hysteresis prevents the OLED from flickering between
        // adjacent percentages when ADC noise lands on a table boundary.
        if (batteryDisplayedPct < 0 || abs(candidate - batteryDisplayedPct) >= 2)
          batteryDisplayedPct = candidate;
        return batteryDisplayedPct;
      }
    }
    return 0;
  }

  void changeBrightness(int delta) {
    int nb = (int)ledBrightness + delta;
    ledBrightness = (uint8_t)constrain(nb, 5, 255);
  }
  void saveBrightness()        { saveSettings(); }
  void toggleBatteryPct()      { showBatteryPct  = !showBatteryPct;  saveSettings(); }
  void toggleWakeOnly()        { wakeOnly         = !wakeOnly;         saveSettings(); }
  void toggleForceBluetooth()  { forceBluetooth   = !forceBluetooth;   saveSettings(); }
  void toggleHaptic()          { hapticEnabled    = !hapticEnabled;    saveSettings(); }
  void cycleHapticStrength()   { hapticStrength = (hapticStrength + 1) % 3; saveSettings(); }

  void cycleEcoMode() {
    ecoMode = (ecoMode == ECO_OFF)   ? ECO_BASIC :
              (ecoMode == ECO_BASIC) ? ECO_AGGR  : ECO_OFF;
    saveSettings();
  }
  void cycleEcoTime() {
    ecoTime = (ecoTime == TIME_1M) ? TIME_3M :
              (ecoTime == TIME_3M) ? TIME_5M : TIME_1M;
    saveSettings();
  }
  unsigned long getTimeoutMs() {
    if (ecoTime == TIME_1M) return 60000;
    if (ecoTime == TIME_3M) return 180000;
    return 300000;
  }

  // ---- Factory reset ----
  void factoryReset() {
    InternalFS.format();
    InternalFS.begin();
    // Re-apply defaults in RAM
    forceBluetooth = false; ledBrightness = 40; ecoMode = ECO_OFF;
    ecoTime = TIME_1M; showBatteryPct = false; wakeOnly = true;
    hapticEnabled = true; hapticStrength = 1;
    saveSettings();
    createDefaults();
    JsonDocument res;
    res["type"] = "settings"; res["forceBT"] = forceBluetooth;
    res["brightness"] = ledBrightness; res["ecoMode"] = (int)ecoMode;
    res["ecoTime"] = (int)ecoTime; res["osMode"] = (int)osMode;
    serializeJson(res, Serial); Serial.println();
    Serial.println("{\"type\":\"success\", \"msg\":\"Factory Reset Complete\"}");
  }

  // ---- Default profiles ----
  void createDefaults() {
    JsonDocument ps;
    ps["name"] = "PHOTOSHOP"; ps["icon"] = 2; ps["modeCount"] = 2;
    JsonArray pk = ps["keys"].to<JsonArray>();
    addKey(pk,'z',128,0x0099FF); addKey(pk,'Z',192,0x0055FF);
    addKey(pk,'s',128,0x00FF00); addKey(pk,32,0,0xFFFFFF);
    addKey(pk,'b',0,0x0099FF);   addKey(pk,'e',0,0xFF0055);
    addKey(pk,'[',0,0x00FFFF);   addKey(pk,']',0,0x00FFFF);
    JsonArray pe = ps["encModes"].to<JsonArray>();
    addEnc(pe,"Zoom/Pan",'-',128,'=',128,false);
    addEnc(pe,"Brush Sz",'[',0,']',0,true);
    saveJson("/profile0.json", ps);

    JsonDocument bl;
    bl["name"] = "BLENDER"; bl["icon"] = 1; bl["modeCount"] = 2;
    JsonArray bk = bl["keys"].to<JsonArray>();
    addKey(bk,'g',0,0xFF8800); addKey(bk,'r',0,0xFF8800);
    addKey(bk,'s',0,0xFF8800); addKey(bk,'e',0,0xFF8800);
    addKey(bk,'.',0,0xFFFF00); addKey(bk,130,0,0x00FFFF);
    addKey(bk,'7',0,0x888888); addKey(bk,139,0,0xFF0000);
    JsonArray be = bl["encModes"].to<JsonArray>();
    addEnc(be,"Timeline",141,0,140,0,true);
    addEnc(be,"Undo/Redo",'z',128,'Z',192,false);
    saveJson("/profile1.json", bl);

    JsonDocument pt;
    pt["name"] = "PAINT"; pt["icon"] = 0; pt["modeCount"] = 1;
    JsonArray ptk = pt["keys"].to<JsonArray>();
    addKey(ptk,'c',128,0xFF00CC); addKey(ptk,'v',128,0xFF00CC);
    addKey(ptk,'x',128,0xFF00CC); addKey(ptk,'a',128,0xFF00CC);
    addKey(ptk,'z',128,0xFFFFFF); addKey(ptk,'y',128,0xFFFFFF);
    addKey(ptk,150,0,0xFF0000);   addKey(ptk,13,0,0x00FF00);
    JsonArray pte = pt["encModes"].to<JsonArray>();
    addEnc(pte,"Scroll",143,0,142,0,true);
    saveJson("/profile2.json", pt);

    loadIconCache();

    // Build profileList directly — do NOT call scanProfiles() here.
    // LittleFS directory listing is unreliable immediately after writes.
    profileList.clear();
    auto addMeta = [&](const char* file, const char* name, uint8_t icon) {
      ProfileMeta m; m.filename = file; m.displayName = name; m.iconId = icon;
      profileList.push_back(m);
    };
    addMeta("/profile0.json", "PHOTOSHOP", 2);
    addMeta("/profile1.json", "BLENDER",   1);
    addMeta("/profile2.json", "PAINT",     0);
    // Append SETTINGS sentinel
    ProfileMeta settings;
    settings.filename = ""; settings.displayName = "SETTINGS"; settings.iconId = 3;
    profileList.push_back(settings);

    loadProfile(0);
    // NOTE: do NOT print any success here — factoryReset() sends the final ACK
  }

  // ---- Web serial handler ----
  void handleWebSerial() {
    while (Serial.available()) {
      char c = Serial.read();
      if (c == '\n') {
        serialBuffer.trim();
        if (serialBuffer.length() > 2) processJSONLine(serialBuffer);
        serialBuffer = "";
      } else if (serialBuffer.length() < 16384) {
        serialBuffer += c;
      }
    }
  }

  void saveIconName(int id, String name) {
    File f(InternalFS);
    JsonDocument doc;
    if (f.open("/icons.json", FILE_O_READ)) { deserializeJson(doc, f); f.close(); }
    doc[String(id)] = name;
    String json;
    serializeJson(doc, json);
    InternalFS.remove("/icons.json");
    if (f.open("/icons.json", FILE_O_WRITE)) { f.print(json); f.flush(); f.close(); }
  }

  void processJSONLine(String& jsonStr) {
    JsonDocument doc;
    if (deserializeJson(doc, jsonStr)) {
      Serial.println("{\"type\":\"error\", \"msg\":\"JSON parse error\"}");
      return;
    }
    String cmd = doc["cmd"].as<String>();

    if (cmd == "save_profile") {
      String filename = doc["filename"].as<String>();
      if (!filename.startsWith("/")) filename = "/" + filename;
      filename.trim();
      if (filename == profileList[currentProfileIndex].filename) {
        applyJsonToProfile(doc["data"]); needsRedraw = true;
      }
      String profileJson;
      serializeJson(doc["data"], profileJson);
      InternalFS.remove(filename.c_str());
      File f(InternalFS);
      if (f.open(filename.c_str(), FILE_O_WRITE)) {
        f.print(profileJson); f.flush(); f.close();
        String newName = doc["data"]["name"] | "UNKNOWN";
        int    newIcon = doc["data"]["icon"] | 0;
        bool   found   = false;
        for (auto& m : profileList) {
          if (m.filename == filename) { m.displayName = newName; m.iconId = newIcon; found = true; break; }
        }
        if (!found) {
          ProfileMeta nm;
          nm.filename = filename; nm.displayName = newName; nm.iconId = newIcon;
          if (!profileList.empty()) profileList.insert(profileList.end()-1, nm);
        }
        Serial.println("{\"type\":\"success\", \"msg\":\"Saved\"}");
      } else {
        Serial.println("{\"type\":\"error\", \"msg\":\"Could not save profile\"}");
      }

    } else if (cmd == "get_settings") {
      JsonDocument res;
      res["type"] = "settings"; res["forceBT"] = forceBluetooth;
      res["brightness"] = ledBrightness; res["ecoMode"] = (int)ecoMode;
      res["ecoTime"] = (int)ecoTime; res["osMode"] = (int)osMode;
      res["hapticEnable"] = hapticEnabled;
      res["hapticStrength"] = hapticStrength;
      serializeJson(res, Serial); Serial.println();

    } else if (cmd == "save_setting") {
      if (doc["brightness"].is<int>()) { ledBrightness = constrain(doc["brightness"].as<int>(), 5, 255); }
      if (doc["ecoMode"].is<int>())    { ecoMode = (EcoMode)constrain(doc["ecoMode"].as<int>(), 0, 2); }
      if (doc["ecoTime"].is<int>())    { ecoTime = (EcoTime)constrain(doc["ecoTime"].as<int>(), 0, 2); }
      if (doc["forceBT"].is<bool>())   { forceBluetooth = doc["forceBT"]; }
      if (doc["osMode"].is<int>())     { osMode = (OsType)constrain(doc["osMode"].as<int>(), 0, 1); }
      if (doc["hapticEnable"].isNull() == false) { hapticEnabled = doc["hapticEnable"].as<int>() != 0; }
      if (doc["hapticStrength"].is<int>()) { hapticStrength = constrain(doc["hapticStrength"].as<int>(), 0, 2); }
      saveSettings();
      Serial.println("{\"type\":\"success\", \"msg\":\"Setting Saved\"}");

    } else if (cmd == "save_icon") {
      int id = doc["id"]; String name = doc["name"] | "";
      JsonArray data = doc["data"];
      if (id < 4 || id > 30 || data.size() != 128) {
        Serial.println("{\"type\":\"error\", \"msg\":\"Invalid icon slot or data\"}");
        return;
      }
      uint8_t iconData[128];
      for (size_t i = 0; i < 128; i++) iconData[i] = data[i].as<uint8_t>();
      String path = "/icon_" + String(id) + ".bin";
      InternalFS.remove(path.c_str());
      File f(InternalFS);
      if (f.open(path.c_str(), FILE_O_WRITE)) {
        size_t written = f.write(iconData, sizeof(iconData));
        f.flush();
        f.close();
        if (written != sizeof(iconData)) {
          InternalFS.remove(path.c_str());
          Serial.println("{\"type\":\"error\", \"msg\":\"Icon write failed\"}");
          return;
        }
        if (name.length() > 0) saveIconName(id, name);
        memcpy(iconCache[id], iconData, sizeof(iconData));
        iconCacheValid[id] = true;
        needsRedraw = true;
        JsonDocument response;
        response["type"] = "success";
        response["msg"] = "Icon Uploaded";
        response["id"] = id;
        response["name"] = name.length() ? name : "Custom " + String(id);
        serializeJson(response, Serial);
        Serial.println();
      } else {
        Serial.println("{\"type\":\"error\", \"msg\":\"Could not open icon storage\"}");
      }

    } else if (cmd == "delete_icon") {
      int id = doc["id"];
      String path = "/icon_" + String(id) + ".bin";
      InternalFS.remove(path.c_str());
      if (id >= 4 && id <= 30) iconCacheValid[id] = false;
      Serial.println("{\"type\":\"success\", \"msg\":\"Icon Deleted\"}");

    } else if (cmd == "list_icons") {
      File fj(InternalFS);
      JsonDocument nameDoc;
      if (fj.open("/icons.json", FILE_O_READ)) { deserializeJson(nameDoc, fj); fj.close(); }
      Serial.print("{\"type\":\"icon_list\", \"icons\":[");
      bool first = true;
      // Directory iteration can return a stale/empty result immediately after a
      // LittleFS write. Icon slots are fixed, so probe each known path instead.
      for (int id = 4; id <= 30; id++) {
        String path = "/icon_" + String(id) + ".bin";
        File ff(InternalFS);
        if (ff.open(path.c_str(), FILE_O_READ)) {
          bool valid = ff.size() == 128;
          ff.close();
          if (!valid) continue;
          String idStr = String(id);
          String nv = nameDoc[idStr].as<String>();
          if (!nv.length()) nv = "Custom " + idStr;
          nv.replace("\"","");
          if (!first) Serial.print(",");
          Serial.print("{\"id\":" + idStr + ",\"name\":\"" + nv + "\"}");
          first = false;
        }
      }
      Serial.println("]}");

    } else if (cmd == "read_profile") {
      String filename = doc["filename"].as<String>();
      if (!filename.startsWith("/")) filename = "/" + filename;
      File f(InternalFS);
      if (f.open(filename.c_str(), FILE_O_READ)) {
        JsonDocument profileDoc;
        DeserializationError error = deserializeJson(profileDoc, f);
        f.close();
        if (!error) {
          Serial.print("{\"type\":\"profile_data\", \"data\":");
          serializeJson(profileDoc, Serial);
          Serial.println("}");
        } else {
          Serial.println("{\"type\":\"error\", \"msg\":\"Profile JSON is invalid\"}");
        }
      }

    } else if (cmd == "list_profiles") {
      Serial.print("{\"type\":\"list\", \"files\":[");
      bool firstSent = false;
      for (size_t i = 0; i < profileList.size(); i++) {
        if (profileList[i].filename == "") continue;  // skip SETTINGS sentinel
        if (firstSent) Serial.print(",");
        Serial.print("{\"file\":\"" + profileList[i].filename +
                     "\",\"name\":\"" + profileList[i].displayName +
                     "\",\"icon\":" + profileList[i].iconId + "}");
        firstSent = true;
      }
      Serial.println("]}");

    } else if (cmd == "create_profile") {
      String filename = doc["filename"].as<String>();
      if (!filename.startsWith("/")) filename = "/" + filename;
      String name = doc["name"] | "New Profile";
      JsonDocument nd;
      nd["name"] = name; nd["icon"] = 0; nd["modeCount"] = 1;
      JsonArray nk = nd["keys"].to<JsonArray>();
      for (int i = 0; i < 8; i++) addKey(nk, 0, 0, 0x222222);
      JsonArray ne = nd["encModes"].to<JsonArray>();
      addEnc(ne, "Mode 1", 0, 0, 0, 0, false);
      if (!saveJson(filename.c_str(), nd)) return;
      // Do NOT call scanProfiles() — LittleFS dir listing is unreliable
      // immediately after a write. Update profileList in-memory directly.
      ProfileMeta nm;
      nm.filename    = filename;
      nm.displayName = name;
      nm.iconId      = 0;
      // Insert before the SETTINGS sentinel (always the last entry)
      profileList.insert(profileList.end() - 1, nm);
      Serial.println("{\"type\":\"success\", \"msg\":\"Profile Created\"}");

    } else if (cmd == "delete_profile") {
      String filename = doc["filename"].as<String>();
      if (!filename.startsWith("/")) filename = "/" + filename;
      InternalFS.remove(filename.c_str());
      // Remove directly from profileList without rescanning
      for (size_t i = 0; i < profileList.size(); i++) {
        if (profileList[i].filename == filename) { profileList.erase(profileList.begin() + i); break; }
      }
      if (profileList.size() <= 1) createDefaults();  // deleted last profile
      else loadProfile(0);
      Serial.println("{\"type\":\"success\", \"msg\":\"Profile Deleted\"}");

    } else if (cmd == "factory_reset") {
      factoryReset();
    }
  }
};

#endif // STATE_MANAGER_H
