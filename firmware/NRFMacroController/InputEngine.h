#ifndef INPUT_ENGINE_H
#define INPUT_ENGINE_H

#include "Config.h"

// ============================================================
// GLOBAL ENCODER STATE (written from ISR)
// ============================================================
volatile long global_encRawCount  = 0;
volatile int  global_lastEncoded  = 0;

// ============================================================
// ENCODER ISR — standard quadrature decode
// IRAM_ATTR removed: not needed on nRF52840 (Cortex-M4F).
// All flash is execute-in-place, no IRAM distinction.
// ============================================================
void globalEncoderISR() {
  int MSB = digitalRead(ENC_CLK);
  int LSB = digitalRead(ENC_DT);

  int encoded = (MSB << 1) | LSB;
  int sum      = (global_lastEncoded << 2) | encoded;

  if (sum == 0b1101 || sum == 0b0100 || sum == 0b0010 || sum == 0b1011)
    global_encRawCount++;
  if (sum == 0b1110 || sum == 0b0111 || sum == 0b0001 || sum == 0b1000)
    global_encRawCount--;

  global_lastEncoded = encoded;
}

// ============================================================
// INPUT EVENT
// ============================================================
struct InputEvent {
  uint8_t       source;    // 0-7 = key, 8 = ENC_CW, 9 = ENC_CCW,
                           // 10 = ENC_SW, 11 = BTN_LEFT, 12 = BTN_RIGHT
  bool          pressed;
  unsigned long timestamp;
};

// ============================================================
// INPUT ENGINE
// ============================================================
class InputEngine {
private:
  const int rows[2] = { ROW_1_PIN, ROW_2_PIN };
  const int cols[4] = { COL_1_PIN, COL_2_PIN, COL_3_PIN, COL_4_PIN };

  bool          keyState[2][4]         = {};
  unsigned long nextAllowedChange[2][4] = {};
  const unsigned long debounceLockout  = 25;   // ms

  long encoderLogicalPos = 0;

  // Circular event queue (power-of-2 size for fast modulo)
  static const uint8_t Q_SIZE = 32;
  InputEvent      eventQueue[Q_SIZE];
  volatile uint8_t head = 0;
  volatile uint8_t tail = 0;

public:
  void begin() {
    LOG_INFO("INPUT", "Init matrix pins");
    for (int i = 0; i < 2; i++) {
      pinMode(rows[i], OUTPUT);
      digitalWrite(rows[i], HIGH);
    }
    for (int i = 0; i < 4; i++)
      pinMode(cols[i], INPUT_PULLUP);

    LOG_INFO("INPUT", "Init encoder & button pins");
    pinMode(ENC_CLK,   INPUT_PULLUP);
    pinMode(ENC_DT,    INPUT_PULLUP);
    pinMode(ENC_SW,    INPUT_PULLUP);
    pinMode(BTN_LEFT,  INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);

    // ISR on both edges of both encoder signals for full-resolution decode
    attachInterrupt(digitalPinToInterrupt(ENC_CLK), globalEncoderISR, CHANGE);
    attachInterrupt(digitalPinToInterrupt(ENC_DT),  globalEncoderISR, CHANGE);

    LOG_INFO("INPUT", "Ready");
  }

  // Call every loop tick from TaskInput
  void update() {
    scanMatrix();
    checkEncoderLogic();
    checkSideButtons();
  }

  bool hasEvent() { return head != tail; }

  InputEvent popEvent() {
    InputEvent e = eventQueue[tail];
    tail = (tail + 1) & (Q_SIZE - 1);
    return e;
  }

  // Returns true if matrix key index (0–7) is physically held
  bool isKeyDown(int index) {
    return keyState[index / 4][index % 4];
  }

private:
  // ---- Matrix scan ----
  void scanMatrix() {
    unsigned long now = millis();
    for (int r = 0; r < 2; r++) {
      digitalWrite(rows[r], LOW);
      delayMicroseconds(5);                   // settling time on nRF52
      for (int c = 0; c < 4; c++) {
        bool reading = (digitalRead(cols[c]) == LOW);
        if (now > nextAllowedChange[r][c] && reading != keyState[r][c]) {
          keyState[r][c]          = reading;
          nextAllowedChange[r][c] = now + debounceLockout;
          queueEvent((uint8_t)(r * 4 + c), reading);
        }
      }
      digitalWrite(rows[r], HIGH);
    }
  }

  // ---- Encoder logical position ----
  void checkEncoderLogic() {
    noInterrupts();
    long raw = global_encRawCount;
    interrupts();

    long targetLogical = raw / 4;   // EC11: 4 ISR ticks per detent

    while (encoderLogicalPos != targetLogical) {
      if (((head + 1) & (Q_SIZE - 1)) == tail) break;  // queue full
      if (targetLogical > encoderLogicalPos) {
        queueEvent(8, true);   // CW
        encoderLogicalPos++;
      } else {
        queueEvent(9, true);   // CCW
        encoderLogicalPos--;
      }
    }

    // Encoder button (stateless press/release)
    static bool lastEncBtn = HIGH;
    bool current = digitalRead(ENC_SW);
    if (current != lastEncBtn) {
      queueEvent(10, (current == LOW));
      lastEncBtn = current;
    }
  }

  // ---- Side tactile buttons ----
  void checkSideButtons() {
    static bool lastL = HIGH;
    static bool lastR = HIGH;
    bool L = digitalRead(BTN_LEFT);
    bool R = digitalRead(BTN_RIGHT);

    if (L == LOW  && lastL == HIGH) queueEvent(11, true);
    if (L == HIGH && lastL == LOW)  queueEvent(11, false);
    if (R == LOW  && lastR == HIGH) queueEvent(12, true);
    if (R == HIGH && lastR == LOW)  queueEvent(12, false);

    lastL = L;
    lastR = R;
  }

  void queueEvent(uint8_t src, bool pressed) {
    uint8_t next = (head + 1) & (Q_SIZE - 1);
    if (next != tail) {
      eventQueue[head] = { src, pressed, millis() };
      head = next;
    }
  }
};

#endif // INPUT_ENGINE_H
