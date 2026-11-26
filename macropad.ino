/*
  XIAO ESP32-C6 BLE Macropad - 3 Preset Edition
  ---------------------------
  - 3 presets, each with its own name, target OS, and 9 key bindings
  - Long-press the encoder button (hold ~0.6s) to cycle presets
    (short press = Mute, now triggered on release)
  - Each key can: Launch App, Type Text, or send a Media Key
    (Play/Pause, Next, Previous, Stop, Mute) directly - no Run dialog needed
  - Wi-Fi Access Point -> Web GUI to rename presets, set OS, remap keys
  - Everything (incl. the active preset) is saved to flash (Preferences)
  - Rotary encoder -> Volume Up / Down
  - SSD1306 128x64 OLED (I2C) -> UI + Game of Life screensaver
*/

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <BleKeyboard.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>

// ================== PRESET / OS CONFIGURATION ==================
enum OperatingSystem { OS_WINDOWS = 0, OS_MACOS = 1, OS_LINUX = 2 };

#define NUM_PRESETS 3
#define NAME_MAX_LEN 16

int currentPreset = 0;                         // loaded from flash
String presetNames[NUM_PRESETS];
OperatingSystem presetOS[NUM_PRESETS];
String btnCmds[NUM_PRESETS][9];
uint8_t btnType[NUM_PRESETS][9];               // 0 = Launch App, 1 = Type Text, 2 = Media Key

inline OperatingSystem currentOS() { return presetOS[currentPreset]; }
// ===============================================================

// ---------------- OLED CONFIG ----------------
#define SCREEN_WIDTH   128
#define SCREEN_HEIGHT  64
#define OLED_RESET     -1
#define OLED_SDA       D6
#define OLED_SCL       D7
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ---------------- BLE CONFIG ----------------
BleKeyboard bleKeyboard("XIAO Launcher", "DIY", 100);

// ---------------- WIFI & WEB SERVER ----------------
const char* AP_SSID = "XIAO_Macropad";
const char* AP_PASS = "12345678";
WebServer server(80);
Preferences prefs;

// Default configuration (used on first boot)
const char* defNames[NUM_PRESETS] = {"Windows", "macOS", "Linux"};
const OperatingSystem defOS[NUM_PRESETS] = {OS_WINDOWS, OS_MACOS, OS_LINUX};
const char* defCmds[NUM_PRESETS][9] = {
  {"notepad", "calc", "msedge", "mspaint", "cmd", "explorer", "taskmgr", "spotify", "LOCK"},
  {"Notes", "Calculator", "Safari", "Terminal", "Finder", "Activity Monitor", "Spotify", "System Settings", "LOCK"},
  {"gedit", "gnome-calculator", "firefox", "gnome-terminal", "nautilus", "gnome-system-monitor", "spotify", "gnome-control-center", "LOCK"}
};

// ---------------- ROTARY ENCODER CONFIG ----------------
#define ENC_CLK  D8
#define ENC_DT   D9
#define ENC_SW   D10

int lastClkState;
unsigned long lastEncTurnMs = 0;
unsigned long lastEncBtnMs  = 0;
const unsigned long ENC_DEBOUNCE_MS = 5;
const unsigned long BTN_DEBOUNCE_MS = 30;
const unsigned long LONG_PRESS_MS   = 600;

// ---------------- MATRIX CONFIG ----------------
const int ROW_PINS[3] = {D3, D4, D5};
const int COL_PINS[3] = {D0, D1, D2};

const int BUTTON_ID[3][3] = {
  {1, 4, 7},
  {2, 5, 8},
  {3, 6, 9}
};

bool keyState[3][3]      = {false};
bool lastKeyState[3][3]  = {false};
unsigned long lastKeyDebounce[3][3] = {0};
const unsigned long KEY_DEBOUNCE_MS = 10;

// Key presses are detected by a background task and queued here,
// so a slow macro / OLED refresh in loop() can no longer miss a tap.
QueueHandle_t keyQueue;

// ---------------- STATUS / DISPLAY STATE ----------------
String statusLine  = "Booting...";
String actionLine  = "";
unsigned long actionShownAt = 0;
const unsigned long ACTION_DISPLAY_MS = 1000;

// ---------------- SCREENSAVER CONFIG ----------------
#define GOL_WIDTH      64
#define GOL_HEIGHT     32
#define IDLE_TIMEOUT   15000
#define GOL_FRAME_TIME 75

unsigned long lastActivityMs = 0;
bool isScreenSaverMode = false;
uint8_t golGrid[GOL_WIDTH][GOL_HEIGHT];
uint8_t golNext[GOL_WIDTH][GOL_HEIGHT];
int golGenerations = 0;

// ---------------- HTML/JS WEB GUI ----------------
const char* index_html = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8"><meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Macropad Setup</title>
<style>
  :root { --bg: #0f172a; --panel: #1e293b; --text: #f8fafc; --accent: #3b82f6; --accent-hover: #2563eb; }
  body { background: var(--bg); color: var(--text); font-family: system-ui, sans-serif; padding: 20px; margin: 0; display: flex; justify-content: center; }
  .container { max-width: 500px; width: 100%; }
  h1 { text-align: center; margin-bottom: 24px; font-weight: 600; }
  .row { background: var(--panel); padding: 16px; border-radius: 12px; margin-bottom: 12px; display: grid; gap: 10px; }
  .row-header { font-weight: 600; font-size: 1.1rem; color: #94a3b8; }
  .input-group { display: flex; gap: 8px; }
  input, select { box-sizing: border-box; background: var(--bg); border: 1px solid #334155; color: var(--text); padding: 10px; border-radius: 8px; font-size: 1rem; }
  input { flex: 2; width: 100%; }
  select { flex: 1; min-width: 120px; cursor: pointer; }
  select.media { flex: 2; }
  input:focus, select:focus { outline: none; border-color: var(--accent); }
  button { width: 100%; background: var(--accent); color: #fff; padding: 14px; border: none; border-radius: 8px; font-size: 1.1rem; font-weight: 600; cursor: pointer; margin-top: 10px; transition: 0.2s; }
  button:hover { background: var(--accent-hover); }
  .tabs { display: flex; gap: 8px; margin-bottom: 12px; }
  .tab { flex: 1; width: auto; margin-top: 0; padding: 10px 6px; font-size: 0.95rem; background: var(--panel); color: #94a3b8; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .tab:hover { background: #334155; }
  .tab.active { background: var(--accent); color: #fff; }
  #status { text-align: center; margin-top: 16px; min-height: 24px; color: #10b981; font-weight:bold; }
  .note { text-align: center; color: #64748b; font-size: 0.9rem; margin-top: 20px; }
</style>
</head>
<body>
<div class="container">
  <h1>Macropad Config</h1>
  <div class="tabs" id="tabs"></div>

  <div class="row">
    <div class="row-header">Preset Name</div>
    <input type="text" id="pname" maxlength="16" placeholder="Preset name">
  </div>

  <div class="row">
    <div class="row-header">Target Operating System</div>
    <select id="osSelect" style="width: 100%;">
      <option value="0">Windows</option>
      <option value="1">macOS</option>
      <option value="2">Linux</option>
    </select>
  </div>

  <div id="forms">Loading binds from pad...</div>
  <button onclick="save()">Save All Presets</button>
  <div id="status"></div>
  <div class="note">Note: Type "LOCK" as a Launch App command to lock the OS screen.<br>Hold the encoder button on the pad to switch presets.</div>
</div>
<script>
  let data = null, active = 0;
  const $ = id => document.getElementById(id);

  function stash() {
    if (!data) return;
    const p = data.presets[active];
    p.name = $('pname').value;
    p.os = parseInt($('osSelect').value);
    p.binds.forEach((b, i) => {
      b.type = parseInt($('t' + i).value);
      b.cmd = (b.type === 2) ? $('m' + i).value : $('c' + i).value;
    });
  }

  function renderTabs() {
    $('tabs').innerHTML = '';
    data.presets.forEach((p, i) => {
      const t = document.createElement('button');
      t.className = 'tab' + (i === active ? ' active' : '');
      t.textContent = p.name || ('Preset ' + (i + 1));
      t.onclick = () => { stash(); active = i; render(); };
      $('tabs').appendChild(t);
    });
  }

  function render() {
    const p = data.presets[active];
    renderTabs();
    $('pname').value = p.name;
    $('osSelect').value = p.os;
    let html = '';
    for (let i = 0; i < 9; i++) {
      html += `<div class="row">
        <div class="row-header">Button ${i + 1}</div>
        <div class="input-group">
          <input type="text" id="c${i}" placeholder="Command or Text">
          <select id="m${i}" class="media" style="display:none">
            <option value="PLAYPAUSE">Play / Pause</option>
            <option value="NEXT">Next Track</option>
            <option value="PREV">Previous / Rewind</option>
            <option value="STOP">Stop</option>
            <option value="MUTE">Mute</option>
          </select>
          <select id="t${i}" onchange="syncRow(${i})">
            <option value="0">Launch App</option>
            <option value="1">Type Text</option>
            <option value="2">Media Key</option>
          </select>
        </div>
      </div>`;
    }
    $('forms').innerHTML = html;
    p.binds.forEach((b, i) => {
      $('c' + i).value = b.cmd;
      $('t' + i).value = String(b.type);
      if (b.type === 2) {
        $('m' + i).value = b.cmd;
        if (!$('m' + i).value) $('m' + i).value = 'PLAYPAUSE';
      }
      syncRow(i);
    });
  }

  function syncRow(i) {
    const isMedia = $('t' + i).value === '2';
    $('c' + i).style.display = isMedia ? 'none' : '';
    $('m' + i).style.display = isMedia ? '' : 'none';
  }

  $('pname').addEventListener('input', () => {
    const t = $('tabs').children[active];
    if (t) t.textContent = $('pname').value || ('Preset ' + (active + 1));
  });

  fetch('/api/get').then(r => r.json()).then(d => {
    data = d;
    active = d.cur;
    render();
  });

  function save() {
    stash();
    const fd = new URLSearchParams();
    data.presets.forEach((p, n) => {
      fd.append('n' + n, p.name);
      fd.append('o' + n, p.os);
      p.binds.forEach((b, i) => {
        fd.append('c' + n + '_' + i, b.cmd);
        fd.append('t' + n + '_' + i, b.type);
      });
    });
    $('status').innerText = "Saving to hardware...";
    fetch('/api/save', {method: 'POST', body: fd})
      .then(() => $('status').innerText = "Saved successfully!")
      .catch(() => $('status').innerText = "Save failed - check connection");
  }
</script>
</body>
</html>
)rawliteral";

// ---------------- FUNCTION DECLARATIONS ----------------
void loadConfig();
void setupWebServer();
void updateDisplay();
void showAction(const String &text);
void scanMatrix();
void scanTask(void* arg);
void handleEncoder();
void cyclePreset();
void executeMacro(int btnId);
void sendMediaKey(const String &cmd);
void launchApp(const char* appCommand);
void lockOS();
void resetActivity();
void initGameOfLife();
void updateGameOfLife();

// ---------------- PREFERENCES KEY HELPERS (max 15 chars) ----------------
String keyName(int p)         { return "n" + String(p); }
String keyOS(int p)           { return "o" + String(p); }
String keyCmd(int p, int i)   { return "c" + String(p) + "_" + String(i); }
String keyText(int p, int i)  { return "t" + String(p) + "_" + String(i); }

String jsonEscape(const String &s) {
  String out;
  for (unsigned int i = 0; i < s.length(); i++) {
    char ch = s[i];
    if (ch == '"' || ch == '\\') { out += '\\'; out += ch; }
    else if (ch == '\n') out += "\\n";
    else if (ch == '\r') out += "\\r";
    else if (ch == '\t') out += "\\t";
    else if ((uint8_t)ch < 0x20) { /* skip other control chars */ }
    else out += ch;
  }
  return out;
}

void setup() {
  Serial.begin(115200);

  // Display Init
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(400000);   // 400 kHz: OLED refresh ~4x faster than the 100 kHz default
  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.setRotation(0);
  display.setTextColor(SSD1306_WHITE);
  display.clearDisplay();

  // Show boot screen with Wi-Fi info
  display.setTextSize(2);
  display.setCursor(0, 0);
  display.println("Wi-Fi AP:");
  display.setTextSize(1);
  display.setCursor(0, 24);
  display.println(AP_SSID);
  display.println("Pass: 12345678");
  display.println("IP: 192.168.4.1");
  display.display();

  // Load configs from flash memory
  loadConfig();

  // Hardware init
  for (int r = 0; r < 3; r++) { pinMode(ROW_PINS[r], OUTPUT); digitalWrite(ROW_PINS[r], HIGH); }
  for (int c = 0; c < 3; c++) { pinMode(COL_PINS[c], INPUT_PULLUP); }
  pinMode(ENC_CLK, INPUT_PULLUP); pinMode(ENC_DT, INPUT_PULLUP); pinMode(ENC_SW, INPUT_PULLUP);
  lastClkState = digitalRead(ENC_CLK);

  // Background key scanner (runs independently of loop())
  keyQueue = xQueueCreate(8, sizeof(uint8_t));
  xTaskCreate(scanTask, "keyscan", 3072, NULL, 2, NULL);

  // Networking Init
  WiFi.softAP(AP_SSID, AP_PASS);
  setupWebServer();
  bleKeyboard.begin();

  // Serial Monitor Info
  Serial.println("\n==================================");
  Serial.println("   XIAO Macropad - Web Config");
  Serial.println("==================================");
  Serial.println("Wi-Fi Access Point Active!");
  Serial.print("SSID: "); Serial.println(AP_SSID);
  Serial.print("PASS: "); Serial.println(AP_PASS);
  Serial.print("Web GUI IP: "); Serial.println(WiFi.softAPIP());
  Serial.println("----------------------------------");
  Serial.println("BLE Keyboard Started.");
  Serial.println("Waiting for Bluetooth pairing...");
  Serial.println("==================================\n");

  delay(3000);
  statusLine = "Waiting\nfor BLE...";
  updateDisplay();
  lastActivityMs = millis();
}

void loop() {
  server.handleClient();

  bool connected = bleKeyboard.isConnected();
  static bool prevConnected = false;

  if (connected != prevConnected) {
    statusLine = connected ? "Connected\n& Ready" : "Waiting\nfor BLE...";
    prevConnected = connected;
    resetActivity();
    updateDisplay();
  }

  // Run queued key presses (discard them if BLE isn't connected)
  uint8_t keyId;
  while (xQueueReceive(keyQueue, &keyId, 0) == pdTRUE) {
    if (connected) {
      resetActivity();
      executeMacro(keyId);
    }
  }

  if (connected) {
    handleEncoder();
  }

  // Screensaver Logic
  if (millis() - lastActivityMs > IDLE_TIMEOUT) {
    if (!isScreenSaverMode) {
      isScreenSaverMode = true;
      initGameOfLife();
    }
    static unsigned long lastFrame = 0;
    if (millis() - lastFrame > GOL_FRAME_TIME) {
      lastFrame = millis();
      updateGameOfLife();
    }
  } else {
    if (actionLine != "" && millis() - actionShownAt > ACTION_DISPLAY_MS) {
      actionLine = "";
      updateDisplay();
    }
  }
  delay(2);
}

// ================= PREFERENCES & WEB SERVER =================
void loadConfig() {
  prefs.begin("macropad", false);

  currentPreset = prefs.getInt("cur", 0);
  if (currentPreset < 0 || currentPreset >= NUM_PRESETS) currentPreset = 0;

  for (int p = 0; p < NUM_PRESETS; p++) {
    presetNames[p] = prefs.getString(keyName(p).c_str(), defNames[p]);
    int osVal = prefs.getInt(keyOS(p).c_str(), (int)defOS[p]);
    if (osVal < 0 || osVal > 2) osVal = (int)defOS[p];
    presetOS[p] = (OperatingSystem)osVal;

    for (int i = 0; i < 9; i++) {
      btnCmds[p][i]   = prefs.getString(keyCmd(p, i).c_str(), defCmds[p][i]);
      btnType[p][i]   = prefs.getUChar(keyText(p, i).c_str(), 0);
      if (btnType[p][i] > 2) btnType[p][i] = 0;
    }
  }
}

void setupWebServer() {
  server.on("/", HTTP_GET, []() {
    server.send(200, "text/html", index_html);
  });

  server.on("/api/get", HTTP_GET, []() {
    String json = "{\"cur\":" + String(currentPreset) + ",\"presets\":[";
    for (int p = 0; p < NUM_PRESETS; p++) {
      json += "{\"name\":\"" + jsonEscape(presetNames[p]) + "\",\"os\":" + String((int)presetOS[p]) + ",\"binds\":[";
      for (int i = 0; i < 9; i++) {
        json += "{\"cmd\":\"" + jsonEscape(btnCmds[p][i]) + "\",\"type\":" + String(btnType[p][i]) + "}";
        if (i < 8) json += ",";
      }
      json += "]}";
      if (p < NUM_PRESETS - 1) json += ",";
    }
    json += "]}";
    server.send(200, "application/json", json);
  });

  server.on("/api/save", HTTP_POST, []() {
    for (int p = 0; p < NUM_PRESETS; p++) {
      if (server.hasArg(keyName(p))) {
        String name = server.arg(keyName(p));
        name.trim();
        if (name.length() > NAME_MAX_LEN) name = name.substring(0, NAME_MAX_LEN);
        if (name.length() == 0) name = "Preset " + String(p + 1);
        presetNames[p] = name;
        prefs.putString(keyName(p).c_str(), name);
      }

      if (server.hasArg(keyOS(p))) {
        int osVal = server.arg(keyOS(p)).toInt();
        if (osVal >= 0 && osVal <= 2) {
          presetOS[p] = (OperatingSystem)osVal;
          prefs.putInt(keyOS(p).c_str(), osVal);
        }
      }

      for (int i = 0; i < 9; i++) {
        if (server.hasArg(keyCmd(p, i))) {
          String c = server.arg(keyCmd(p, i));
          btnCmds[p][i] = c;
          prefs.putString(keyCmd(p, i).c_str(), c);
        }
        if (server.hasArg(keyText(p, i))) {
          int t = server.arg(keyText(p, i)).toInt();
          if (t < 0 || t > 2) t = 0;
          btnType[p][i] = (uint8_t)t;
          prefs.putUChar(keyText(p, i).c_str(), (uint8_t)t);
        }
      }
    }
    server.send(200, "text/plain", "OK");

    resetActivity();
    showAction("Settings\nSaved!");
  });

  server.begin();
}

// ================= ACTIVITY TRACKER =================
void resetActivity() {
  lastActivityMs = millis();
  if (isScreenSaverMode) {
    isScreenSaverMode = false;
    updateDisplay();
  }
}

// ================= PRESET SWITCHING =================
void cyclePreset() {
  currentPreset = (currentPreset + 1) % NUM_PRESETS;
  prefs.putInt("cur", currentPreset);
  resetActivity();
  showAction(presetNames[currentPreset]);
}

// ================= MACRO EXECUTION =================
void launchApp(const char* appCommand) {
  showAction(appCommand);
  OperatingSystem os = currentOS();

  if (os == OS_WINDOWS) {
    bleKeyboard.press(KEY_LEFT_GUI); bleKeyboard.press('r');
  } else if (os == OS_MACOS) {
    bleKeyboard.press(KEY_LEFT_GUI); bleKeyboard.press(' ');
  } else if (os == OS_LINUX) {
    bleKeyboard.press(KEY_LEFT_ALT); bleKeyboard.press(KEY_F2);
  }

  delay(100);
  bleKeyboard.releaseAll();
  delay(500);
  bleKeyboard.print(appCommand);
  delay(300);
  bleKeyboard.write(KEY_RETURN);
}

void lockOS() {
  showAction("Lock Screen");
  OperatingSystem os = currentOS();
  if (os == OS_WINDOWS || os == OS_LINUX) {
    bleKeyboard.press(KEY_LEFT_GUI); bleKeyboard.press('l');
  } else if (os == OS_MACOS) {
    bleKeyboard.press(KEY_LEFT_CTRL); bleKeyboard.press(KEY_LEFT_GUI); bleKeyboard.press('q');
  }
  delay(100);
  bleKeyboard.releaseAll();
}

void sendMediaKey(const String &cmd) {
  const uint8_t* key = nullptr;
  const char* label = "";

  if (cmd == "PLAYPAUSE")      { key = KEY_MEDIA_PLAY_PAUSE;     label = "Play/Pause"; }
  else if (cmd == "NEXT")      { key = KEY_MEDIA_NEXT_TRACK;     label = "Next >>"; }
  else if (cmd == "PREV")      { key = KEY_MEDIA_PREVIOUS_TRACK; label = "<< Prev"; }
  else if (cmd == "STOP")      { key = KEY_MEDIA_STOP;           label = "Stop"; }
  else if (cmd == "MUTE")      { key = KEY_MEDIA_MUTE;           label = "Mute"; }

  if (key == nullptr) { showAction("Bad media\nkey"); return; }
  bleKeyboard.write(key);
  showAction(label);
}

void executeMacro(int btnId) {
  int index = btnId - 1; // Array is 0-8, IDs are 1-9
  int p = currentPreset;

  if (btnType[p][index] == 1) {
    // Behavior 1: Type the string as text
    bleKeyboard.print(btnCmds[p][index]);
    showAction(btnCmds[p][index]);
  } else if (btnType[p][index] == 2) {
    // Behavior 3: Send a media key straight to the OS (no Run dialog)
    sendMediaKey(btnCmds[p][index]);
  } else {
    // Behavior 2: Launch application via OS shortcut
    if (btnCmds[p][index] == "LOCK") {
      lockOS();
    } else {
      launchApp(btnCmds[p][index].c_str());
    }
  }
}

// ================= MATRIX SCANNING =================
void scanTask(void* arg) {
  for (;;) {
    scanMatrix();
    vTaskDelay(1);   // ~1 ms between scans
  }
}

void scanMatrix() {
  for (int r = 0; r < 3; r++) {
    digitalWrite(ROW_PINS[r], LOW);
    delayMicroseconds(20);

    for (int c = 0; c < 3; c++) {
      bool pressed = (digitalRead(COL_PINS[c]) == LOW);
      if (pressed != lastKeyState[r][c]) {
        lastKeyDebounce[r][c] = millis();
        lastKeyState[r][c] = pressed;
      }
      if (millis() - lastKeyDebounce[r][c] > KEY_DEBOUNCE_MS) {
        if (pressed != keyState[r][c]) {
          keyState[r][c] = pressed;
          if (pressed) {
            uint8_t id = BUTTON_ID[r][c];
            xQueueSend(keyQueue, &id, 0);
          }
        }
      }
    }
    digitalWrite(ROW_PINS[r], HIGH);
  }
}

// ================= ROTARY ENCODER =================
void handleEncoder() {
  int clkState = digitalRead(ENC_CLK);
  if (clkState != lastClkState && millis() - lastEncTurnMs > ENC_DEBOUNCE_MS) {
    lastEncTurnMs = millis();
    if (clkState == LOW) {
      resetActivity();
      if (digitalRead(ENC_DT) != clkState) {
        bleKeyboard.write(KEY_MEDIA_VOLUME_UP); showAction("Volume +");
      } else {
        bleKeyboard.write(KEY_MEDIA_VOLUME_DOWN); showAction("Volume -");
      }
    }
  }
  lastClkState = clkState;

  // Encoder button: short press = Mute (on release), long press = next preset
  static bool swHeld = false;
  static bool longHandled = false;
  static unsigned long swPressedAt = 0;
  bool swDown = (digitalRead(ENC_SW) == LOW);

  if (swDown && !swHeld && millis() - lastEncBtnMs > BTN_DEBOUNCE_MS) {
    swHeld = true;
    longHandled = false;
    swPressedAt = millis();
  } else if (swDown && swHeld && !longHandled && millis() - swPressedAt >= LONG_PRESS_MS) {
    longHandled = true;
    cyclePreset();
  } else if (!swDown && swHeld) {
    swHeld = false;
    lastEncBtnMs = millis();
    if (!longHandled) {
      resetActivity();
      bleKeyboard.write(KEY_MEDIA_MUTE);
      showAction("Mute");
    }
  }
}

// ================= GAME OF LIFE ANIMATION =================
void initGameOfLife() {
  for (int x = 0; x < GOL_WIDTH; x++) {
    for (int y = 0; y < GOL_HEIGHT; y++) { golGrid[x][y] = random(2); }
  }
  golGenerations = 0;
}

void updateGameOfLife() {
  display.clearDisplay();
  bool changed = false;

  for (int x = 0; x < GOL_WIDTH; x++) {
    for (int y = 0; y < GOL_HEIGHT; y++) {
      int neighbors = 0;
      for (int i = -1; i <= 1; i++) {
        for (int j = -1; j <= 1; j++) {
          if (i == 0 && j == 0) continue;
          neighbors += golGrid[(x + i + GOL_WIDTH) % GOL_WIDTH][(y + j + GOL_HEIGHT) % GOL_HEIGHT];
        }
      }

      golNext[x][y] = (golGrid[x][y] == 1) ? ((neighbors == 2 || neighbors == 3) ? 1 : 0) : ((neighbors == 3) ? 1 : 0);
      if (golGrid[x][y] != golNext[x][y]) changed = true;
      if (golNext[x][y] == 1) display.fillRect(x * 2, y * 2, 2, 2, SSD1306_WHITE);
    }
  }

  for (int x = 0; x < GOL_WIDTH; x++) {
    for (int y = 0; y < GOL_HEIGHT; y++) { golGrid[x][y] = golNext[x][y]; }
  }

  display.display();
  golGenerations++;

  if (!changed || golGenerations > 250) initGameOfLife();
}

// ================= DISPLAY HELPERS =================
void showAction(const String &text) {
  actionLine = text;
  actionShownAt = millis();
  updateDisplay();
}

void updateDisplay() {
  if (isScreenSaverMode) return;

  display.clearDisplay();

  // Small header: active preset name
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("[");
  display.print(currentPreset + 1);
  display.print("] ");
  display.print(presetNames[currentPreset]);

  // Main text
  display.setTextSize(2);
  display.setCursor(0, 16);

  if (actionLine != "") {
    display.println(actionLine);
  } else {
    display.println(statusLine);
  }

  display.display();
}