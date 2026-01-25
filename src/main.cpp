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
constexpr unsigned long DEFAULT_PULSE_PERIOD_MS = 4630;
constexpr unsigned long DEFAULT_PULSE1_DURATION_MS = 1000;
constexpr unsigned long DEFAULT_PULSE1_FADE_MS = 200;
constexpr uint8_t DEFAULT_PULSE1_PWM = 120;
constexpr unsigned long DEFAULT_PULSE2_DURATION_MS = 1200;
constexpr unsigned long DEFAULT_PULSE2_FADE_MS = 200;
constexpr uint8_t DEFAULT_PULSE2_PWM = 220;
constexpr uint8_t DEFAULT_LED_DIMMER = 125;
constexpr unsigned long DEFAULT_N1_NOMINAL = 25;
constexpr unsigned long DEFAULT_N1_JITTER = 6;
constexpr unsigned long DEFAULT_N1_MUTE = 6;
constexpr unsigned long DEFAULT_N1_MUTE_JITTER = 3;
constexpr unsigned long DEFAULT_N2_NOMINAL = 30;
constexpr unsigned long DEFAULT_N2_JITTER = 10;
constexpr unsigned long DEFAULT_N2_MUTE = 5;
constexpr unsigned long DEFAULT_N2_MUTE_JITTER = 4;
constexpr bool DEFAULT_N1_OFF = false;
constexpr bool DEFAULT_N2_OFF = false;
constexpr bool DEFAULT_COIL_LED = true;
constexpr uint8_t DEFAULT_TEST_MODE = 0;
unsigned long pulsePeriodMs = DEFAULT_PULSE_PERIOD_MS;   // frequency: one cycle every X ms
unsigned long pulse1DurationMs = DEFAULT_PULSE1_DURATION_MS;
unsigned long pulse1FadeMs = DEFAULT_PULSE1_FADE_MS;
uint8_t pulse1Pwm = DEFAULT_PULSE1_PWM;
unsigned long pulse2DurationMs = DEFAULT_PULSE2_DURATION_MS; 
unsigned long pulse2FadeMs = DEFAULT_PULSE2_FADE_MS;
uint8_t pulse2Pwm = DEFAULT_PULSE2_PWM;
uint8_t ledDimmer = DEFAULT_LED_DIMMER;              // 0-255 brightness for the dimmer LED
unsigned long n1Nominal = DEFAULT_N1_NOMINAL;          // number of active cycles on MOSFET1 (nominal)
unsigned long n1Jitter = DEFAULT_N1_JITTER;           // +/- variation on MOSFET1 active cycles
unsigned long n1Mute = DEFAULT_N1_MUTE;             // number of mute cycles after MOSFET1 block
unsigned long n1MuteJitter = DEFAULT_N1_MUTE_JITTER;       // +/- variation on MOSFET1 mute cycles
bool n1Off = DEFAULT_N1_OFF;                   // disable MOSFET1 phase
unsigned long n2Nominal = DEFAULT_N2_NOMINAL;          // number of active cycles on MOSFET2 (nominal)
unsigned long n2Jitter = DEFAULT_N2_JITTER;          // +/- variation on MOSFET2 active cycles
unsigned long n2Mute = DEFAULT_N2_MUTE;             // number of mute cycles after MOSFET2 block
unsigned long n2MuteJitter = DEFAULT_N2_MUTE_JITTER;       // +/- variation on MOSFET2 mute cycles
bool n2Off = DEFAULT_N2_OFF;                   // disable MOSFET2 phase
bool outputsEnabled = true;           // master on/off
bool wifiEnabled = false;
bool coilCheckLed = true;
uint8_t testMode = DEFAULT_TEST_MODE; // 0=normal, 1=coil1, 2=coil2

unsigned long cycleStartMs = 0;
enum Phase {
  PHASE_COIL1_ACTIVE,
  PHASE_COIL1_MUTE,
  PHASE_COIL2_ACTIVE,
  PHASE_COIL2_MUTE
};
Phase phase = PHASE_COIL1_ACTIVE;
unsigned long remainingInPhase = 0;
unsigned long lastN1Active = 0;
unsigned long lastN1Mute = 0;
unsigned long lastN2Active = 0;
unsigned long lastN2Mute = 0;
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
void handleHelp();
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
  phase = (random(0, 2) == 0) ? PHASE_COIL1_ACTIVE : PHASE_COIL2_ACTIVE;
  remainingInPhase = 0;
  cycleStartMs = millis();
  Serial.begin(115200);
  loadParams();
  wifiEnabled = (digitalRead(WIFI_ENABLE_PIN) == HIGH);
  if (wifiEnabled) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    server.on("/", handleRoot);
    server.on("/set", handleSet);
    server.on("/help", handleHelp);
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
  Serial.print("\ntest=");
  Serial.println(testMode);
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
  } else if (strcmp(key, "test") == 0) {
    if (value < 0) value = 0;
    if (value > 2) value = 2;
    testMode = (uint8_t)value;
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
  testMode = prefs.getUChar("test", testMode);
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
  prefs.putUChar("test", testMode);
  prefs.end();
  paramsDirty = false;
}

void handleRoot() {
  String page;
  page += "<!doctype html><html><head><meta charset='utf-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>Lampe ESP32</title>";
  page += "<style>body{font-family:Arial,Helvetica,sans-serif;margin:20px}label{display:block;margin:10px 0}input[type=number]{width:120px}input[type=range]{width:180px}.def{color:#777;font-style:italic;margin-left:6px}</style>";
  page += "</head><body><h2>Parametres Lampe Aurel</h2><h5>© Rudy Deceliere 2026 <a href=mailto:rd@rudydeceliere.net>rd@rudydeceliere.net</a></h5><a href='/help'>Aide</a>";
  page += "<form action='/set' method='get'>";
  page += "<p> <label>period  <input name='period' type='number' value='" + String(pulsePeriodMs) + "'><span class='def'>(" + String(DEFAULT_PULSE_PERIOD_MS) + ")</span></label></p>";
  page += "<p><label>d1 <input name='d1' type='number' value='" + String(pulse1DurationMs) + "'><span class='def'>(" + String(DEFAULT_PULSE1_DURATION_MS) + ")</span></label>";
  page += "<label>f1 <input name='f1' type='number' value='" + String(pulse1FadeMs) + "'><span class='def'>(" + String(DEFAULT_PULSE1_FADE_MS) + ")</span></label>";
  page += "<label>p1 <input name='p1' type='number' min='0' max='255' value='" + String(pulse1Pwm) + "'><span class='def'>(" + String(DEFAULT_PULSE1_PWM) + ")</span></label>";
  page += "<label>d2  <input name='d2' type='number' value='" + String(pulse2DurationMs) + "'><span class='def'>(" + String(DEFAULT_PULSE2_DURATION_MS) + ")</span></label>";
  page += "<label>f2 <input name='f2' type='number' value='" + String(pulse2FadeMs) + "'><span class='def'>(" + String(DEFAULT_PULSE2_FADE_MS) + ")</span></label>";
  page += "<label>p2 <input name='p2' type='number' min='0' max='255' value='" + String(pulse2Pwm) + "'><span class='def'>(" + String(DEFAULT_PULSE2_PWM) + ")</span></label>";
  page += "<label>n1 <input name='n1' type='number' value='" + String(n1Nominal) + "'><span class='def'>(" + String(DEFAULT_N1_NOMINAL) + ")</span></label>";
  page += "<label>n1_var <input name='n1_var' type='number' value='" + String(n1Jitter) + "'><span class='def'>(" + String(DEFAULT_N1_JITTER) + ")</span></label>";
  page += "<label>n1_mute <input name='n1_mute' type='number' value='" + String(n1Mute) + "'><span class='def'>(" + String(DEFAULT_N1_MUTE) + ")</span></label>";
  page += "<label>n1_mute_var  <input name='n1_mute_var' type='number' value='" + String(n1MuteJitter) + "'><span class='def'>(" + String(DEFAULT_N1_MUTE_JITTER) + ")</span></label>";
  page += "<label><input name='n1_off' type='checkbox' value='1'";
  page += (n1Off ? " checked" : "");
  page += "> n1_off <span class='def'>(" + String(DEFAULT_N1_OFF ? 1 : 0) + ")</span></label>";
  page += "<label>n2 <input name='n2' type='number' value='" + String(n2Nominal) + "'></label>";
  page += "<label>n2_var <input name='n2_var' type='number' value='" + String(n2Jitter) + "'><span class='def'>(" + String(DEFAULT_N2_JITTER) + ")</span></label>";
  page += "<label>n2_mute <input name='n2_mute' type='number' value='" + String(n2Mute) + "'><span class='def'>(" + String(DEFAULT_N2_MUTE) + ")</span></label>";
  page += "<label>n2_mute_var <input name='n2_mute_var' type='number' value='" + String(n2MuteJitter) + "'><span class='def'>(" + String(DEFAULT_N2_MUTE_JITTER) + ")</span></label>";
  page += "<label><input name='n2_off' type='checkbox' value='1'";
  page += (n2Off ? " checked" : "");
  page += "> n2_off <span class='def'>(" + String(DEFAULT_N2_OFF ? 1 : 0) + ")</span></label>";
  page += "<label><input name='coil_led' type='checkbox' value='1'";
  page += (coilCheckLed ? " checked" : "");
  page += "> coil check led <span class='def'>(" + String(DEFAULT_COIL_LED ? 1 : 0) + ")</span></label>";
  page += "<label>led <input name='led' type='range' min='0' max='255' value='" + String(ledDimmer) + "' oninput='led_val.textContent=this.value'> <span id='led_val'>" + String(ledDimmer) + "</span><span class='def'>(" + String(DEFAULT_LED_DIMMER) + ")</span> </label>";
  page += "<button type='submit'>Enregistrer</button></p>";
  page += "<div style='margin:10px 0'>";
  page += "<p><body>MASTER switch:</body>";
  page += "<button type='submit' name='all_on' value='1'>ON</button> ";
  page += "<button type='submit' name='all_off' value='1'>OFF</button></p>";
  page += "</div>";
  page += "<div style='margin:10px 0'>Test: ";
  page += (testMode == 1 ? "Bobine 1" : (testMode == 2 ? "Bobine 2" : "Desactivé"));
  page += "</div>";
  page += "<div style='margin:10px 0'>";
  page += "<button type='submit' name='test' value='0'>Desactivé</button> ";
  page += "<button type='submit' name='test' value='1'>Test bobine 1</button> ";
  page += "<button type='submit' name='test' value='2'>Test bobine 2</button>";
  page += "</div>";
  page += "<h2>Valeurs actuelles</h2>";
  page += "<p>";
  page += "n1_active=" + String(lastN1Active) + " n1_mute=" + String(lastN1Mute) + "<br>";
  page += "n2_active=" + String(lastN2Active) + " n2_mute=" + String(lastN2Mute) + "";
  page += "</p>";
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
        Serial.println("Use: period=100 d1=1000 f1=200 p1=160 d2=1000 f2=200 p2=160 led=0..255 coil_led=0|1 test=0|1|2 n1=5 n1_var=2 n1_mute=5 n1_mute_var=2 n1_off=0|1 n2=1 n2_var=1 n2_mute=2 n2_mute_var=1 n2_off=0|1 off=0|1");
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

void handleHelp() {
  String page;
  page += "<!doctype html><html><head><meta charset='utf-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>Aide - Lampe ESP32</title>";
  page += "<style>body{font-family:Arial,Helvetica,sans-serif;margin:20px}h2{margin-top:20px}code{background:#f2f2f2;padding:2px 4px;border-radius:3px}</style>";
  page += "</head><body>";
  page += "<h1>Aide Parametres</h1>";
  page += "<p>Retour: <a href='/'>&larr; Parametres</a></p>";
  page += "<h2>Timing et PWM</h2>";
  page += "<p><code>period</code>: periode du cycle (ms).</p>";
  page += "<p><code>d1</code>/<code>d2</code>: duree de l'impulsion (ms).</p>";
  page += "<p><code>f1</code>/<code>f2</code>: temps de fade-in/fade-out (ms).</p>";
  page += "<p><code>p1</code>/<code>p2</code>: intensite PWM (0-255).</p>";
  page += "<h2>Cycles bobines</h2>";
  page += "<p><code>n1</code>/<code>n2</code>: nombre de cycles actifs.</p>";
  page += "<p><code>n1_var</code>/<code>n2_var</code>: jitter sur le nombre de cycles actifs.</p>";
  page += "<p><code>n1_mute</code>/<code>n2_mute</code>: cycles de mute.</p>";
  page += "<p><code>n1_mute_var</code>/<code>n2_mute_var</code>: jitter sur les cycles de mute.</p>";
  page += "<h2>Interrupteurs</h2>";
  page += "<p><code>n1_off</code>/<code>n2_off</code>: desactive la bobine correspondante.</p>";
  page += "<p><code>coil check led</code>: active la LED de verification des bobines (GPIO8).</p>";
  page += "<p><code>led</code>: dimmer du driver LED (GPIO6).</p>";
  page += "<h2>Mode test</h2>";
  page += "<p>Mode test force uniquement la bobine 1 ou 2, sans mute (rgb led= violette)</p>";
  page += "</body></html>";
  server.send(200, "text/html", page);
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
      lastN1Active = drawActiveLength(n1Nominal, n1Jitter);
      return lastN1Active;
    case PHASE_COIL1_MUTE:
      if (n1Off) return 0;
      lastN1Mute = drawMuteLength(n1Mute, n1MuteJitter);
      return lastN1Mute;
    case PHASE_COIL2_ACTIVE:
      if (n2Off) return 0;
      lastN2Active = drawActiveLength(n2Nominal, n2Jitter);
      return lastN2Active;
    case PHASE_COIL2_MUTE:
      if (n2Off) return 0;
      lastN2Mute = drawMuteLength(n2Mute, n2MuteJitter);
      return lastN2Mute;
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
  } else if (testMode != 0) {
    if (!rgbLedOn) {
      statusPixel.setPixelColor(0, statusPixel.Color(0, 255, 255));
      statusPixel.show();
      rgbLedOn = true;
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
    if (testMode == 0) {
      advanceCycles(cyclesAdvanced);
    }
  }

  uint8_t mosfet1Pwm = 0;
  uint8_t mosfet2Pwm = 0;
  if (outputsEnabled) {
    if (testMode == 1) {
      mosfet1Pwm = pulsePwmAt(elapsedMs, 0, pulse1DurationMs, pulsePeriodMs, pulse1FadeMs, pulse1Pwm);
      mosfet2Pwm = 0;
    } else if (testMode == 2) {
      unsigned long start2Ms = pulsePeriodMs / 2;
      mosfet2Pwm = pulsePwmAt(elapsedMs, start2Ms, pulse2DurationMs, pulsePeriodMs, pulse2FadeMs, pulse2Pwm);
      mosfet1Pwm = 0;
    } else {
      startPhaseIfNeeded();
      if (phase == PHASE_COIL1_ACTIVE && !n1Off) {
        mosfet1Pwm = pulsePwmAt(elapsedMs, 0, pulse1DurationMs, pulsePeriodMs, pulse1FadeMs, pulse1Pwm);
      }
      if (phase == PHASE_COIL2_ACTIVE && !n2Off) {
        unsigned long start2Ms = pulsePeriodMs / 2;
        mosfet2Pwm = pulsePwmAt(elapsedMs, start2Ms, pulse2DurationMs, pulsePeriodMs, pulse2FadeMs, pulse2Pwm);
      }
    }
  }

  ledcWrite(PWM_CH1, mosfet1Pwm);
  ledcWrite(PWM_CH2, mosfet2Pwm);
  ledcWrite(PWM_CH_DIMMER, ledDimmer);
}
