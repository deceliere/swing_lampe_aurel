#include <Arduino.h>
#include <Preferences.h>
#if defined(PIN_NEOPIXEL)
#include <Adafruit_NeoPixel.h>
#endif
#include <WiFi.h>
#include <WebServer.h>
#define PIN_NEOPIXEL 38


// MOSFET control pins (adjust for your ESP32-S3 wiring)
constexpr uint8_t MOSFET1_PIN = 4;
constexpr uint8_t MOSFET2_PIN = 5;
constexpr uint8_t LED_DIMMER_PIN = 6;
constexpr uint8_t COIL_CHECK_LED_PIN = 8;
constexpr uint8_t WIFI_ENABLE_PIN = 7;

// ESP32 PWM configuration
constexpr uint8_t PWM_CH1 = 0;
constexpr uint8_t PWM_CH2 = 1;
constexpr uint8_t PWM_CH_DIMMER = 2;
constexpr uint32_t PWM_FREQ_HZ = 31000;
constexpr uint32_t PWM_FREQ_DIMMER_HZ = 1000;
constexpr uint8_t PWM_RES_BITS = 8; // 0-255 duty cycle

// Pulse parameters (modifiable via Serial)
unsigned long pulsePeriodMs = 4630;   // frequency: one cycle every X ms
unsigned long pulse1DurationMs = 1000;
unsigned long pulse1FadeMs = 200;
uint8_t pulse1Pwm = 120;
unsigned long pulse2DurationMs = 1200; 
unsigned long pulse2FadeMs = 200;
uint8_t pulse2Pwm = 220;
uint8_t ledDimmer = 125;              // 0-255 brightness for the dimmer LED
unsigned long n1Nominal = 25;          // number of active cycles on MOSFET1 (nominal)
unsigned long n1Jitter = 6;           // +/- variation on MOSFET1 active cycles
unsigned long n1Mute = 6;             // number of mute cycles after MOSFET1 block
unsigned long n1MuteJitter = 3;       // +/- variation on MOSFET1 mute cycles
bool n1Off = false;                   // disable MOSFET1 phase
unsigned long n2Nominal = 30;          // number of active cycles on MOSFET2 (nominal)
unsigned long n2Jitter = 10;          // +/- variation on MOSFET2 active cycles
unsigned long n2Mute = 5;             // number of mute cycles after MOSFET2 block
unsigned long n2MuteJitter = 4;       // +/- variation on MOSFET2 mute cycles
bool n2Off = false;                   // disable MOSFET2 phase
bool outputsEnabled = true;           // master on/off
bool wifiEnabled = false;
bool coilCheckLed = false;

unsigned long cycleStartMs = 0;
enum Phase {
  PHASE_COIL1_ACTIVE,
  PHASE_COIL1_MUTE,
  PHASE_COIL2_ACTIVE,
  PHASE_COIL2_MUTE
};
Phase phase = PHASE_COIL1_ACTIVE;
unsigned long remainingInPhase = 0;
char serialLine[64];
uint8_t serialPos = 0;
Preferences prefs;
bool paramsDirty = false;
unsigned long lastParamChangeMs = 0;
constexpr unsigned long PARAM_SAVE_DELAY_MS = 2000;
constexpr unsigned long RGB_BLINK_MS = 150;
constexpr unsigned long RGB_BLINK_TOTAL_MS = 1200;
unsigned long rgbBlinkUntilMs = 0;
unsigned long rgbLastToggleMs = 0;
bool rgbLedOn = false;
constexpr const char *PREFS_NAMESPACE = "lampe";
constexpr const char *AP_SSID = "Lampe-ESP32";
constexpr const char *AP_PASS = "lampe1234";
WebServer server(80);
#if defined(PIN_NEOPIXEL)
Adafruit_NeoPixel statusPixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
#endif

void printParams();
void loadParams();
void saveParams();
void markParamsDirty();
void handleRoot();
void handleSet();
void turnOffRgbLed();
void updateStatusLed();

void setup() {
  pinMode(MOSFET1_PIN, OUTPUT);
  pinMode(MOSFET2_PIN, OUTPUT);
  pinMode(LED_DIMMER_PIN, OUTPUT);
  pinMode(COIL_CHECK_LED_PIN, OUTPUT);
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(WIFI_ENABLE_PIN, INPUT_PULLDOWN);

  ledcSetup(PWM_CH1, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcSetup(PWM_CH2, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcSetup(PWM_CH_DIMMER, PWM_FREQ_DIMMER_HZ, PWM_RES_BITS);
  ledcAttachPin(MOSFET1_PIN, PWM_CH1);
  ledcAttachPin(MOSFET2_PIN, PWM_CH2);
  ledcAttachPin(LED_DIMMER_PIN, PWM_CH_DIMMER);
  ledcWrite(PWM_CH1, 0);
  ledcWrite(PWM_CH2, 0);
  ledcWrite(PWM_CH_DIMMER, ledDimmer);

#if defined(PIN_NEOPIXEL)
  statusPixel.begin();
#endif
  turnOffRgbLed();
  randomSeed(micros());
  cycleStartMs = millis();
  Serial.begin(115200);
  loadParams();
  wifiEnabled = (digitalRead(WIFI_ENABLE_PIN) == HIGH);
  if (wifiEnabled) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    server.on("/", handleRoot);
    server.on("/set", handleSet);
    server.begin();
  }
  Serial.println("Ready. Commands: period=, d1=, f1=, p1=, d2=, f2=, p2=, n1=, n1_var=, n1_mute=, n1_mute_var=, n1_off=, n2=, n2_var=, n2_mute=, n2_mute_var=, n2_off=, off=, show, help");
  printParams();
}

void printParams() {
  Serial.print("period=");
  Serial.print(pulsePeriodMs);
  Serial.print("\nd1=");
  Serial.print(pulse1DurationMs);
  Serial.print("\tf1=");
  Serial.print(pulse1FadeMs);
  Serial.print("\tp1=");
  Serial.print(pulse1Pwm);
  Serial.print("\nd2=");
  Serial.print(pulse2DurationMs);
  Serial.print("\tf2=");
  Serial.print(pulse2FadeMs);
  Serial.print("\tp2=");
  Serial.println(pulse2Pwm);
  Serial.print("\nled=");
  Serial.println(ledDimmer);
  Serial.print("n1=");
  Serial.print(n1Nominal);
  Serial.print("\tn1_var=");
  Serial.print(n1Jitter);
  Serial.print("\tn1_mute=");
  Serial.print(n1Mute);
  Serial.print("\tn1_mute_var=");
  Serial.print(n1MuteJitter);
  Serial.print("\tn1_off=");
  Serial.println(n1Off ? 1 : 0);
  Serial.print("n2=");
  Serial.print(n2Nominal);
  Serial.print("\tn2_var=");
  Serial.print(n2Jitter);
  Serial.print("\tn2_mute=");
  Serial.print(n2Mute);
  Serial.print("\tn2_mute_var=");
  Serial.print(n2MuteJitter);
  Serial.print("\tn2_off=");
  Serial.println(n2Off ? 1 : 0);
  Serial.print("coil_led=");
  Serial.println(coilCheckLed ? 1 : 0);
  Serial.print("\noff=");
  Serial.print(outputsEnabled ? 0 : 1);
  Serial.print(" (n1_off=");
  Serial.print(n1Off ? 1 : 0);
  Serial.print(" n2_off=");
  Serial.print(n2Off ? 1 : 0);
  Serial.println(")");
}

void applyParam(const char *key, long value) {
  if (strcmp(key, "period") == 0) {
    if (value > 0) {
      pulsePeriodMs = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "d1") == 0) {
    if (value >= 0) {
      pulse1DurationMs = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "f1") == 0) {
    if (value >= 0) {
      pulse1FadeMs = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "p1") == 0) {
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    pulse1Pwm = (uint8_t)value;
    markParamsDirty();
  } else if (strcmp(key, "d2") == 0) {
    if (value >= 0) {
      pulse2DurationMs = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "f2") == 0) {
    if (value >= 0) {
      pulse2FadeMs = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "p2") == 0) {
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    pulse2Pwm = (uint8_t)value;
    markParamsDirty();
  } else if (strcmp(key, "led") == 0) {
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    ledDimmer = (uint8_t)value;
    markParamsDirty();
  } else if (strcmp(key, "coil_led") == 0) {
    coilCheckLed = (value != 0);
    markParamsDirty();
  } else if (strcmp(key, "n1") == 0) {
    if (value >= 0) {
      n1Nominal = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n1_var") == 0) {
    if (value >= 0) {
      n1Jitter = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n1_mute") == 0) {
    if (value >= 0) {
      n1Mute = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n1_mute_var") == 0) {
    if (value >= 0) {
      n1MuteJitter = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n1_off") == 0) {
    n1Off = (value != 0);
    markParamsDirty();
  } else if (strcmp(key, "n2") == 0) {
    if (value >= 0) {
      n2Nominal = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n2_var") == 0) {
    if (value >= 0) {
      n2Jitter = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n2_mute") == 0) {
    if (value >= 0) {
      n2Mute = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n2_mute_var") == 0) {
    if (value >= 0) {
      n2MuteJitter = (unsigned long)value;
      markParamsDirty();
    }
  } else if (strcmp(key, "n2_off") == 0) {
    n2Off = (value != 0);
    markParamsDirty();
  } else if (strcmp(key, "off") == 0) {
    outputsEnabled = (value == 0);
    if (!outputsEnabled) {
      n1Off = true;
      n2Off = true;
    } else {
      n1Off = false;
      n2Off = false;
    }
    markParamsDirty();
  }
}

void markParamsDirty() {
  paramsDirty = true;
  lastParamChangeMs = millis();
  rgbBlinkUntilMs = lastParamChangeMs + RGB_BLINK_TOTAL_MS;
  rgbLastToggleMs = 0;
  rgbLedOn = false;
}

void loadParams() {
  prefs.begin(PREFS_NAMESPACE, true);
  pulsePeriodMs = prefs.getULong("period", pulsePeriodMs);
  pulse1DurationMs = prefs.getULong("d1", pulse1DurationMs);
  pulse1FadeMs = prefs.getULong("f1", pulse1FadeMs);
  pulse1Pwm = prefs.getUChar("p1", pulse1Pwm);
  pulse2DurationMs = prefs.getULong("d2", pulse2DurationMs);
  pulse2FadeMs = prefs.getULong("f2", pulse2FadeMs);
  pulse2Pwm = prefs.getUChar("p2", pulse2Pwm);
  ledDimmer = prefs.getUChar("led", ledDimmer);
  n1Nominal = prefs.getULong("n1", n1Nominal);
  n1Jitter = prefs.getULong("n1_var", n1Jitter);
  n1Mute = prefs.getULong("n1_mute", n1Mute);
  n1MuteJitter = prefs.getULong("n1_mute_var", n1MuteJitter);
  n2Nominal = prefs.getULong("n2", n2Nominal);
  n2Jitter = prefs.getULong("n2_var", n2Jitter);
  n2Mute = prefs.getULong("n2_mute", n2Mute);
  n2MuteJitter = prefs.getULong("n2_mute_var", n2MuteJitter);
  outputsEnabled = prefs.getBool("out_en", outputsEnabled);
  coilCheckLed = prefs.getBool("coil_led", coilCheckLed);
  if (!outputsEnabled) {
    n1Off = true;
    n2Off = true;
  }
  prefs.end();
}

void saveParams() {
  prefs.begin(PREFS_NAMESPACE, false);
  prefs.putULong("period", pulsePeriodMs);
  prefs.putULong("d1", pulse1DurationMs);
  prefs.putULong("f1", pulse1FadeMs);
  prefs.putUChar("p1", pulse1Pwm);
  prefs.putULong("d2", pulse2DurationMs);
  prefs.putULong("f2", pulse2FadeMs);
  prefs.putUChar("p2", pulse2Pwm);
  prefs.putUChar("led", ledDimmer);
  prefs.putULong("n1", n1Nominal);
  prefs.putULong("n1_var", n1Jitter);
  prefs.putULong("n1_mute", n1Mute);
  prefs.putULong("n1_mute_var", n1MuteJitter);
  prefs.putULong("n2", n2Nominal);
  prefs.putULong("n2_var", n2Jitter);
  prefs.putULong("n2_mute", n2Mute);
  prefs.putULong("n2_mute_var", n2MuteJitter);
  prefs.putBool("out_en", outputsEnabled);
  prefs.putBool("coil_led", coilCheckLed);
  prefs.end();
  paramsDirty = false;
}

void handleRoot() {
  String page;
  page += "<!doctype html><html><head><meta charset='utf-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>Lampe ESP32</title>";
  page += "<style>body{font-family:Arial,Helvetica,sans-serif;margin:20px}label{display:block;margin:10px 0}input{width:100%;max-width:240px}</style>";
  page += "</head><body><h1>Parametres</h1>";
  page += "<form action='/set' method='get'>";
  page += "<label>period <input name='period' type='number' value='" + String(pulsePeriodMs) + "'></label>";
  page += "<label>d1 <input name='d1' type='number' value='" + String(pulse1DurationMs) + "'></label>";
  page += "<label>f1 <input name='f1' type='number' value='" + String(pulse1FadeMs) + "'></label>";
  page += "<label>p1 <input name='p1' type='number' min='0' max='255' value='" + String(pulse1Pwm) + "'></label>";
  page += "<label>d2 <input name='d2' type='number' value='" + String(pulse2DurationMs) + "'></label>";
  page += "<label>f2 <input name='f2' type='number' value='" + String(pulse2FadeMs) + "'></label>";
  page += "<label>p2 <input name='p2' type='number' min='0' max='255' value='" + String(pulse2Pwm) + "'></label>";
  page += "<label>led <input name='led' type='range' min='0' max='255' value='" + String(ledDimmer) + "' oninput='led_val.textContent=this.value'> <span id='led_val'>" + String(ledDimmer) + "</span></label>";
  page += "<label>n1 <input name='n1' type='number' value='" + String(n1Nominal) + "'></label>";
  page += "<label>n1_var <input name='n1_var' type='number' value='" + String(n1Jitter) + "'></label>";
  page += "<label>n1_mute <input name='n1_mute' type='number' value='" + String(n1Mute) + "'></label>";
  page += "<label>n1_mute_var <input name='n1_mute_var' type='number' value='" + String(n1MuteJitter) + "'></label>";
  page += "<label><input name='n1_off' type='checkbox' value='1'";
  page += (n1Off ? " checked" : "");
  page += "> n1_off</label>";
  page += "<label>n2 <input name='n2' type='number' value='" + String(n2Nominal) + "'></label>";
  page += "<label>n2_var <input name='n2_var' type='number' value='" + String(n2Jitter) + "'></label>";
  page += "<label>n2_mute <input name='n2_mute' type='number' value='" + String(n2Mute) + "'></label>";
  page += "<label>n2_mute_var <input name='n2_mute_var' type='number' value='" + String(n2MuteJitter) + "'></label>";
  page += "<label><input name='n2_off' type='checkbox' value='1'";
  page += (n2Off ? " checked" : "");
  page += "> n2_off</label>";
  page += "<label><input name='coil_led' type='checkbox' value='1'";
  page += (coilCheckLed ? " checked" : "");
  page += "> coil check led</label>";
  page += "<div style='margin:10px 0'>";
  page += "<button type='submit' name='all_on' value='1'>ON</button> ";
  page += "<button type='submit' name='all_off' value='1'>OFF</button>";
  page += "</div>";
  page += "<button type='submit'>Enregistrer</button>";
  page += "</form></body></html>";
  server.send(200, "text/html", page);
}

void handleSet() {
  bool hasN1Off = server.hasArg("n1_off");
  bool hasN2Off = server.hasArg("n2_off");
  bool hasAllOn = server.hasArg("all_on");
  bool hasAllOff = server.hasArg("all_off");
  bool hasCoilLed = server.hasArg("coil_led");
  for (uint8_t i = 0; i < server.args(); i++) {
    const String key = server.argName(i);
    const String val = server.arg(i);
    if (val.length() == 0) {
      continue;
    }
    long value = val.toInt();
    applyParam(key.c_str(), value);
  }
  outputsEnabled = true;
  if (hasAllOff) {
    applyParam("n1_off", 1);
    applyParam("n2_off", 1);
  } else if (hasAllOn) {
    applyParam("n1_off", 0);
    applyParam("n2_off", 0);
  } else {
    applyParam("n1_off", hasN1Off ? 1 : 0);
    applyParam("n2_off", hasN2Off ? 1 : 0);
  }
  applyParam("coil_led", hasCoilLed ? 1 : 0);
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      serialLine[serialPos] = '\0';
      serialPos = 0;
      if (serialLine[0] == '\0') {
        return;
      }
      if (strcmp(serialLine, "help") == 0) {
        Serial.println("Use: period=100 d1=1000 f1=200 p1=160 d2=1000 f2=200 p2=160 led=0..255 coil_led=0|1 n1=5 n1_var=2 n1_mute=5 n1_mute_var=2 n1_off=0|1 n2=1 n2_var=1 n2_mute=2 n2_mute_var=1 n2_off=0|1 off=0|1");
        Serial.println("Other: show");
        return;
      }
      if (strcmp(serialLine, "show") == 0) {
        printParams();
        return;
      }
      char *eq = strchr(serialLine, '=');
      if (eq != nullptr) {
        *eq = '\0';
        long value = atol(eq + 1);
        applyParam(serialLine, value);
        printParams();
      } else {
        Serial.println("Unknown command. Type 'help'.");
      }
      return;
    }
    if (serialPos < sizeof(serialLine) - 1) {
      serialLine[serialPos++] = c;
    }
  }
}

unsigned long drawActiveLength(unsigned long nominal, unsigned long jitter) {
  long minVal = (long)nominal - (long)jitter;
  long maxVal = (long)nominal + (long)jitter;
  if (minVal < 1) minVal = 1;
  if (maxVal < 1) maxVal = 1;
  return (unsigned long)random(minVal, maxVal + 1);
}

unsigned long drawMuteLength(unsigned long nominal, unsigned long jitter) {
  long minVal = (long)nominal - (long)jitter;
  long maxVal = (long)nominal + (long)jitter;
  if (minVal < 0) minVal = 0;
  if (maxVal < 0) maxVal = 0;
  return (unsigned long)random(minVal, maxVal + 1);
}

unsigned long phaseLength(Phase p) {
  switch (p) {
    case PHASE_COIL1_ACTIVE:
      if (n1Off) return 0;
      return drawActiveLength(n1Nominal, n1Jitter);
    case PHASE_COIL1_MUTE:
      if (n1Off) return 0;
      return drawMuteLength(n1Mute, n1MuteJitter);
    case PHASE_COIL2_ACTIVE:
      if (n2Off) return 0;
      return drawActiveLength(n2Nominal, n2Jitter);
    case PHASE_COIL2_MUTE:
      if (n2Off) return 0;
      return drawMuteLength(n2Mute, n2MuteJitter);
  }
  return 0;
}

Phase nextPhase(Phase p) {
  switch (p) {
    case PHASE_COIL1_ACTIVE:
      return PHASE_COIL1_MUTE;
    case PHASE_COIL1_MUTE:
      return PHASE_COIL2_ACTIVE;
    case PHASE_COIL2_ACTIVE:
      return PHASE_COIL2_MUTE;
    case PHASE_COIL2_MUTE:
      return PHASE_COIL1_ACTIVE;
  }
  return PHASE_COIL1_ACTIVE;
}

void startPhaseIfNeeded() {
  while (remainingInPhase == 0) {
    remainingInPhase = phaseLength(phase);
    if (remainingInPhase == 0) {
      phase = nextPhase(phase);
    }
  }
}

void advanceCycles(unsigned long cycles) {
  while (cycles > 0) {
    startPhaseIfNeeded();
    if (remainingInPhase > 0) {
      remainingInPhase--;
    }
    if (remainingInPhase == 0) {
      phase = nextPhase(phase);
    }
    cycles--;
  }
  startPhaseIfNeeded();
}

uint8_t pulsePwmAt(unsigned long elapsedMs,
                   unsigned long startMs,
                   unsigned long durationMs,
                   unsigned long periodMs,
                   unsigned long fadeMs,
                   uint8_t maxPwm) {
  if (durationMs == 0 || maxPwm == 0) {
    return 0;
  }
  unsigned long relMs = 0;
  if (elapsedMs >= startMs) {
    relMs = elapsedMs - startMs;
  } else {
    relMs = periodMs - (startMs - elapsedMs);
  }
  if (relMs >= durationMs) {
    return 0;
  }
  unsigned long effectiveFadeMs = fadeMs;
  if (effectiveFadeMs * 2 > durationMs) {
    effectiveFadeMs = durationMs / 2;
  }
  if (effectiveFadeMs == 0) {
    return maxPwm;
  }
  if (relMs < effectiveFadeMs) {
    return (uint8_t)((maxPwm * relMs) / effectiveFadeMs);
  }
  if (relMs >= (durationMs - effectiveFadeMs)) {
    return (uint8_t)((maxPwm * (durationMs - relMs)) / effectiveFadeMs);
  }
  return maxPwm;
}

void turnOffRgbLed() {
#if defined(PIN_NEOPIXEL)
  statusPixel.clear();
  statusPixel.show();
#endif
}

void updateStatusLed() {
#if defined(PIN_NEOPIXEL)
  unsigned long nowMs = millis();
  if (nowMs < rgbBlinkUntilMs) {
    if (rgbLastToggleMs == 0 || (nowMs - rgbLastToggleMs) >= RGB_BLINK_MS) {
      rgbLastToggleMs = nowMs;
      rgbLedOn = !rgbLedOn;
      if (rgbLedOn) {
        statusPixel.setPixelColor(0, statusPixel.Color(0, 255, 0));
      } else {
        statusPixel.clear();
      }
      statusPixel.show();
    }
  } else if (wifiEnabled) {
    if (!rgbLedOn) {
      statusPixel.setPixelColor(0, statusPixel.Color(0, 0, 255));
      statusPixel.show();
      rgbLedOn = true;
    }
  } else if (rgbLedOn) {
    rgbLedOn = false;
    statusPixel.clear();
    statusPixel.show();
  }
#endif
}

void loop() {
  handleSerial();
  server.handleClient();
  if (paramsDirty && (millis() - lastParamChangeMs) >= PARAM_SAVE_DELAY_MS) {
    saveParams();
  }
  updateStatusLed();
  digitalWrite(COIL_CHECK_LED_PIN, coilCheckLed ? HIGH : LOW);
  unsigned long nowMs = millis();
  if (pulsePeriodMs == 0) {
    pulsePeriodMs = 1;
  }
  unsigned long elapsedMs = nowMs - cycleStartMs;
  if (elapsedMs >= pulsePeriodMs) {
    unsigned long cyclesAdvanced = elapsedMs / pulsePeriodMs;
    cycleStartMs += cyclesAdvanced * pulsePeriodMs;
    elapsedMs = nowMs - cycleStartMs;
    advanceCycles(cyclesAdvanced);
  }

  uint8_t mosfet1Pwm = 0;
  uint8_t mosfet2Pwm = 0;
  if (outputsEnabled) {
    startPhaseIfNeeded();
    if (phase == PHASE_COIL1_ACTIVE && !n1Off) {
      mosfet1Pwm = pulsePwmAt(elapsedMs, 0, pulse1DurationMs, pulsePeriodMs, pulse1FadeMs, pulse1Pwm);
    }
    if (phase == PHASE_COIL2_ACTIVE && !n2Off) {
      unsigned long start2Ms = pulsePeriodMs / 2;
      mosfet2Pwm = pulsePwmAt(elapsedMs, start2Ms, pulse2DurationMs, pulsePeriodMs, pulse2FadeMs, pulse2Pwm);
    }
  }

  ledcWrite(PWM_CH1, mosfet1Pwm);
  ledcWrite(PWM_CH2, mosfet2Pwm);
  ledcWrite(PWM_CH_DIMMER, ledDimmer);
}
