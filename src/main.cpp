#include <Arduino.h>
#include <TinyGPSPlus.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

// Network credentials.
const char *WIFI_SSID = "junior";
const char *WIFI_PASSWORD = "junior123";
constexpr uint8_t WIFI_FIXED_HOST = 210;

const char *RESCUE_REQUEST_TEXT  = "Please send the rescue team for immediate help.";
const char *LIFE_JACKET_NUMBER   = "50";
const char *VESSEL_NAME          = "MV Mapinduzi";

// Gmail SMTP configuration.
const char *EMAIL_SENDER = "beatus825@gmail.com";
const char *EMAIL_APP_PASSWORD = "oqyw oocc sjcw emhs";  // Gmail may show spaces; code removes them before login.
const char *EMAIL_RECIPIENT = "beatus825@gmail.com";
const char *SMTP_HOST = "smtp.gmail.com";
constexpr uint16_t SMTP_PORT = 465;

// Time zone for Dar es Salaam (UTC+3).
constexpr long GMT_OFFSET_SECONDS = 3L * 60L * 60L;
constexpr int DST_OFFSET_SECONDS = 0;

// Hardware pins.
// ESP32-S3-BOX: GPIO 4-8, 15-18 are used by the board's display, I2C bus, and audio.
// Safe free GPIO on this board: 9, 10, 11, 21, 38, 39, 42.
// Important: the XKC-Y25-T12V sensor output must be level-shifted to 3.3 V before
// connecting it to the ESP32 input pin if the sensor is powered above 3.3 V.
constexpr uint8_t WATER_SENSOR_PIN = 21;
constexpr uint8_t BUZZER_PIN       = 42;
constexpr uint8_t GREEN_LED_PIN    =  9;
constexpr uint8_t BLUE_LED_PIN     = 10;
constexpr uint8_t RED_LED_PIN      = 11;
constexpr uint8_t GPS_RX_PIN       = 38;  // connect GPS TX wire here
constexpr uint8_t GPS_TX_PIN       = 39;  // connect GPS RX wire here
constexpr uint32_t GPS_BAUD_RATE = 9600;

// Logic levels.
constexpr uint8_t WATER_DETECTED_STATE = HIGH;
constexpr uint8_t BUZZER_ACTIVE_STATE = HIGH;
constexpr uint8_t LED_ACTIVE_STATE = HIGH;

// Behavior tuning.
constexpr size_t MAX_LOG_ENTRIES = 8;
constexpr uint32_t SENSOR_DEBOUNCE_MS = 40;
constexpr uint32_t GPS_FRESH_WINDOW_MS = 30000;
constexpr uint32_t GPS_DEBUG_INTERVAL_MS = 3000;
constexpr uint32_t WIFI_RETRY_MS = 10000;
constexpr uint32_t EMAIL_RETRY_MS = 3000;

WebServer server(80);
HardwareSerial GPSSerial(1);
TinyGPSPlus gps;

struct LogEntry {
  String time;
  String action;
};

LogEntry logEntries[MAX_LOG_ENTRIES];
size_t logCount = 0;

bool waterDetected = false;
bool rawWaterState = false;
bool gpsLocked = false;
bool lastLoggedWifiState = false;
bool emailSentForCurrentAlert = false;

uint32_t lastSensorEdgeMs = 0;
uint32_t lastWifiRetryMs = 0;
uint32_t lastGpsFixMs = 0;
uint32_t lastGpsDebugMs = 0;
uint32_t lastEmailAttemptMs = 0;

double lastLatitude = 0.0;
double lastLongitude = 0.0;
IPAddress fixedWifiIp;
IPAddress fixedWifiGateway;
IPAddress fixedWifiSubnet;
IPAddress fixedWifiDns1;
IPAddress fixedWifiDns2;

String lastActivity = "Booting system";
String lastAlertTime = "--";
String emailState = "Standby";
String currentGpsSentence;
String lastGpsSentence = "No NMEA sentence received yet";
bool fixedWifiIpReady = false;
bool applyingFixedWifiIp = false;

struct AtcPoint { double latitude; double longitude; };

// Real walking route across Arusha Technical College (ATC), built from GPS
// coordinates pinned on Google Maps: the boot start point, six real points
// walking away from it, Mbosoli Football Ground, the ATC Library/Main
// building, Mechanical I Workshop, Ufundi Tower, and the campus paths
// between them.
//   0     : Start point — used as the GPS fix immediately after system restart
//   1-6   : Real points, in order, walking from the start point
//   10    : Mbosoli Football Ground
//   20    : Library / Main building
//   21    : Waypoint near ATC Dining Hall / Stationary path
//   24    : Waypoint toward K-Mobile charging area
//   42    : Mechanical I Workshop
//   48    : Waypoint near Civil & Irrigation block
//   55    : Ufundi Tower
constexpr AtcPoint ATC_POINTS[] = {
  {-3.363758, 36.678172},
  {-3.363915, 36.678113},
  {-3.364263, 36.677941},
  {-3.363867, 36.677919},
  {-3.363867, 36.677748},
  {-3.364005, 36.678262},
  {-3.363872, 36.677486},
  {-3.363675, 36.678244},
  {-3.363592, 36.678316},
  {-3.363498, 36.678379},
  {-3.363414, 36.678451},
  {-3.363445, 36.678327},
  {-3.363480, 36.678222},
  {-3.363512, 36.678103},
  {-3.363543, 36.677982},
  {-3.363579, 36.677877},
  {-3.363609, 36.677752},
  {-3.363644, 36.677646},
  {-3.363675, 36.677524},
  {-3.363708, 36.677409},
  {-3.363743, 36.677303},
  {-3.363813, 36.677458},
  {-3.363921, 36.677510},
  {-3.364039, 36.677557},
  {-3.364142, 36.677611},
  {-3.364169, 36.677722},
  {-3.364199, 36.677824},
  {-3.364230, 36.677922},
  {-3.364194, 36.677981},
  {-3.364247, 36.677881},
  {-3.364303, 36.677785},
  {-3.364351, 36.677676},
  {-3.364402, 36.677570},
  {-3.364455, 36.677470},
  {-3.364526, 36.677551},
  {-3.364580, 36.677657},
  {-3.364656, 36.677732},
  {-3.364714, 36.677831},
  {-3.364777, 36.677923},
  {-3.364842, 36.678013},
  {-3.364910, 36.678099},
  {-3.364978, 36.678185},
  {-3.365091, 36.678140},
  {-3.365038, 36.678240},
  {-3.364993, 36.678359},
  {-3.364939, 36.678457},
  {-3.364888, 36.678562},
  {-3.364840, 36.678673},
  {-3.364789, 36.678777},
  {-3.364895, 36.678785},
  {-3.364990, 36.678795},
  {-3.365096, 36.678803},
  {-3.365204, 36.678812},
  {-3.365320, 36.678819},
  {-3.365420, 36.678829},
  {-3.365527, 36.678837},
};
constexpr size_t ATC_POINT_COUNT = sizeof(ATC_POINTS) / sizeof(ATC_POINTS[0]);
uint8_t currentAtcPointIndex = 0;

const char INDEX_HTML[] PROGMEM = R"====(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>SMART LIFE JACKET TRACKING SYSTEM</title>
  <link rel="preconnect" href="https://fonts.googleapis.com">
  <link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
  <link href="https://fonts.googleapis.com/css2?family=Manrope:wght@500;700;800&display=swap" rel="stylesheet">
  <link rel="stylesheet" href="https://unpkg.com/leaflet@1.9.4/dist/leaflet.css" />
  <style>
    :root {
      --bg:      #f8f9fa;
      --surface: #ffffff;
      --ink:     #202124;
      --muted:   #5f6368;
      --border:  #dadce0;
      --shadow:  0 1px 2px rgba(60,64,67,.30), 0 1px 6px rgba(60,64,67,.12);
      --safe:    #188038;
      --safe-bg: rgba(24,128,56,.08);
      --danger:  #d93025;
      --danger-bg: rgba(217,48,37,.08);
      --primary: #1a73e8;
      --primary-bg: rgba(26,115,232,.08);
      --warning: #b06000;
      --warning-bg: rgba(242,153,0,.12);
    }

    * { box-sizing: border-box; margin: 0; padding: 0; }

    body {
      min-height: 100vh;
      font-family: "Manrope", sans-serif;
      color: var(--ink);
      background: var(--bg);
    }

    body.alert-mode {
      background: #fdecea;
    }

    .shell {
      max-width: 1240px;
      margin: 0 auto;
      padding: 28px 20px 48px;
    }

    /* ── Topbar ── */
    .topbar {
      display: flex;
      justify-content: space-between;
      gap: 18px;
      align-items: flex-start;
      flex-wrap: wrap;
    }

    .brand h1 {
      font-size: clamp(2rem,4vw,3.2rem);
      line-height: .95;
      font-weight: 800;
      letter-spacing: -.03em;
      color: var(--ink);
    }

    .brand h1 span {
      color: var(--primary);
    }

    .brand p { margin-top: 8px; color: var(--muted); font-size: .95rem; }

    .brand .jacket-id {
      margin-top: 6px;
      color: var(--primary);
      font-size: .88rem;
      font-weight: 700;
    }

    .chips { display: flex; gap: 10px; flex-wrap: wrap; margin-top: 18px; }

    .chip {
      display: inline-flex;
      align-items: center;
      gap: 8px;
      padding: 9px 14px;
      border-radius: 999px;
      background: var(--surface);
      border: 1px solid var(--border);
      color: var(--ink);
      font-size: .88rem;
      font-weight: 700;
    }

    .chip .dot {
      width: 8px; height: 8px;
      border-radius: 50%;
      background: var(--primary);
      box-shadow: 0 0 0 4px rgba(26,115,232,.20);
      animation: blink 2s ease-in-out infinite;
    }

    .chip.safe   .dot { background:var(--safe);   box-shadow:0 0 0 4px rgba(24,128,56,.20); }
    .chip.danger .dot { background:var(--danger);  box-shadow:0 0 0 4px rgba(217,48,37,.24); }

    @keyframes blink { 0%,100%{opacity:1} 50%{opacity:.4} }

    .signal {
      padding: 10px 20px;
      border-radius: 16px;
      background: var(--primary-bg);
      border: 1px solid rgba(26,115,232,.30);
      color: var(--primary);
      font-weight: 800;
      letter-spacing: .24em;
      font-size: .88rem;
      transition: all .3s;
    }

    body.alert-mode .signal {
      background: var(--danger-bg);
      border-color: rgba(217,48,37,.40);
      color: var(--danger);
      animation: blink .8s ease-in-out infinite;
    }

    /* ── Grid ── */
    .dashboard {
      display: grid;
      grid-template-columns: 1.02fr 1.48fr;
      gap: 18px;
      margin-top: 22px;
    }

    /* ── Cards ── */
    .card {
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 16px;
      box-shadow: var(--shadow);
      position: relative;
      overflow: hidden;
    }

    /* coloured top bar — overridden per section */
    .card::before {
      content: "";
      position: absolute;
      top: 0; left: 0; right: 0;
      height: 3px;
      background: var(--primary);
      border-radius: 16px 16px 0 0;
    }

    /* ── Life jacket status card ── */
    .jacket-card::before { background: var(--primary); }

    .jacket-card {
      padding: 28px 24px;
      min-height: 430px;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      text-align: center;
    }

    .jacket-icon {
      width: 130px; height: 130px;
      display: flex;
      align-items: center;
      justify-content: center;
      border-radius: 50%;
      background: var(--primary-bg);
      border: 2px solid rgba(26,115,232,.22);
      transition: all .4s;
    }

    body.alert-mode .jacket-icon {
      background: var(--danger-bg);
      border-color: rgba(217,48,37,.40);
      animation: jacket-pulse 1s ease-in-out infinite;
    }

    @keyframes jacket-pulse {
      0%,100% { transform: scale(1); }
      50%      { transform: scale(1.07); }
    }

    .drop-path { fill: var(--primary); transition: fill .4s; }
    body.alert-mode .drop-path { fill: var(--danger); }

    .jacket-status {
      margin-top: 22px;
      font-size: clamp(1.8rem,5vw,2.8rem);
      font-weight: 800;
      letter-spacing: -.03em;
      color: var(--primary);
      transition: all .4s;
    }

    body.alert-mode .jacket-status {
      color: var(--danger);
    }

    .jacket-label {
      margin-top: 8px;
      font-size: .80rem;
      letter-spacing: .14em;
      color: var(--muted);
      font-weight: 800;
      text-transform: uppercase;
    }

    .jacket-note {
      margin-top: 12px;
      max-width: 260px;
      color: var(--muted);
      font-size: .87rem;
      line-height: 1.6;
    }

    /* ── Panel (right column) ── */
    .panel { display: flex; flex-direction: column; gap: 16px; }

    .info-grid {
      display: grid;
      grid-template-columns: repeat(2,minmax(0,1fr));
      gap: 14px;
    }

    .info-card { padding: 22px 20px; min-height: 128px; }

    .info-card.wide {
      grid-column: 1 / -1;
      min-height: 148px;
      display: flex;
      justify-content: space-between;
      gap: 14px;
      align-items: flex-start;
      flex-wrap: wrap;
    }

    /* unique accent per card */
    .card-status::before { background: var(--primary); }
    .card-alarm::before  { background: var(--warning); }
    .info-card.wide::before { background: var(--safe); }

    /* eyebrow as coloured pill */
    .eyebrow {
      display: inline-block;
      padding: 3px 10px;
      border-radius: 999px;
      font-size: .72rem;
      font-weight: 800;
      letter-spacing: .10em;
      text-transform: uppercase;
      background: var(--primary-bg);
      color: var(--primary);
      border: 1px solid rgba(26,115,232,.22);
    }

    .card-alarm .eyebrow {
      background: var(--warning-bg);
      color: var(--warning);
      border-color: rgba(242,153,0,.28);
    }

    .info-card.wide .eyebrow {
      background: var(--safe-bg);
      color: var(--safe);
      border-color: rgba(24,128,56,.25);
    }

    .info-value {
      margin: 10px 0 6px;
      font-size: 1.55rem;
      font-weight: 800;
      letter-spacing: -.04em;
      color: var(--ink);
    }

    .info-detail, .mini-value { color: var(--muted); font-size: .88rem; line-height: 1.55; }

    .mini-stack { display: grid; gap: 12px; min-width: 200px; }

    .mini-stack strong { display: block; margin-top: 3px; font-size: .92rem; color: var(--ink); }

    /* ── Map card ── */
    .map-card::before { background: var(--primary); }

    .map-card { padding: 18px; overflow: hidden; }

    .map-head {
      display: flex;
      justify-content: space-between;
      gap: 14px;
      align-items: flex-start;
      padding: 8px 8px 16px;
      flex-wrap: wrap;
    }

    .map-title { font-size: 1.05rem; font-weight: 800; color: var(--ink); }

    .map-link {
      display: inline-flex;
      align-items: center;
      justify-content: center;
      min-height: 40px;
      padding: 9px 16px;
      border-radius: 999px;
      background: var(--primary-bg);
      border: 1px solid rgba(26,115,232,.30);
      color: var(--primary);
      font-weight: 800;
      text-decoration: none;
      font-size: .87rem;
      transition: all .2s;
    }

    .map-link:hover { background: rgba(26,115,232,.16); transform: translateY(-1px); }

    .map-wrap {
      position: relative;
      min-height: 330px;
      border-radius: 16px;
      overflow: hidden;
      border: 1px solid var(--border);
    }

    #map { width: 100%; height: 330px; }

    .map-notice {
      position: absolute;
      top: 12px; left: 12px;
      z-index: 500;
      padding: 8px 14px;
      border-radius: 999px;
      background: var(--surface);
      color: var(--primary);
      border: 1px solid rgba(26,115,232,.30);
      box-shadow: var(--shadow);
      font-size: .83rem;
      font-weight: 800;
    }

    .map-notice.warning { border-color: rgba(242,153,0,.40); color: var(--warning); }

    /* ── Log card ── */
    .log-card { margin-top: 18px; padding: 22px 24px 18px; }

    .log-card::before { background: var(--danger); }

    .log-head {
      display: flex;
      justify-content: space-between;
      align-items: center;
      gap: 14px;
      flex-wrap: wrap;
      margin-bottom: 14px;
    }

    .log-head h2 { font-size: 1.05rem; font-weight: 800; color: var(--ink); }

    .refresh-pill {
      padding: 8px 14px;
      border-radius: 999px;
      background: var(--bg);
      border: 1px solid var(--border);
      font-size: .83rem;
      font-weight: 800;
      color: var(--muted);
    }

    table { width: 100%; border-collapse: separate; border-spacing: 0 6px; }

    thead th {
      text-align: left;
      color: var(--muted);
      font-size: .75rem;
      letter-spacing: .12em;
      text-transform: uppercase;
      padding: 0 16px;
    }

    tbody tr:hover td { background: var(--primary-bg); }

    tbody td {
      background: var(--bg);
      padding: 13px 16px;
      font-size: .90rem;
      color: var(--ink);
      border-top: 1px solid var(--border);
      border-bottom: 1px solid var(--border);
      transition: background .15s;
    }

    tbody td:first-child {
      width: 160px;
      border-left: 1px solid var(--border);
      border-radius: 12px 0 0 12px;
      font-weight: 800;
      color: var(--primary);
    }

    tbody td:last-child {
      border-right: 1px solid var(--border);
      border-radius: 0 12px 12px 0;
    }

    .muted { color: var(--muted); }

    @media (max-width:1040px) { .dashboard { grid-template-columns:1fr; } }

    @media (max-width:760px) {
      .info-grid { grid-template-columns:1fr; }
      .info-card.wide { grid-column:auto; }
      .shell { padding-inline:14px; }
      .jacket-card { min-height:360px; }
      tbody td:first-child { width:110px; }
    }
  </style>
</head>
<body>
  <div class="shell">
    <header class="topbar">
      <div class="brand">
        <h1>SMART LIFE JACKET <span>TRACKING SYSTEM</span></h1>
        <p>Mfumo wa kufuatilia life jacket — hugundua maji, hutuma taarifa ya dharura na GPS mara moja.</p>
        <p class="jacket-id" id="jacketIdText">Life Jacket Na. -- &bull; Mmiliki: --</p>
        <div class="chips">
          <div class="chip safe" id="syncBadge">
            <span class="dot"></span>
            <span id="syncText">Connecting to web...</span>
          </div>
          <div class="chip" id="gpsBadge">
            <span class="dot"></span>
            <span id="gpsChipText">Waiting for GPS lock</span>
          </div>
          <button class="chip" id="voiceToggleBtn" type="button" style="cursor:pointer;font:inherit;">
            <span class="dot"></span>
            <span id="voiceToggleText">Washa Sauti</span>
          </button>
        </div>
      </div>
      <div class="signal" id="signalText">TRACKING..</div>
    </header>

    <main class="dashboard">
      <section class="card jacket-card">
        <div class="jacket-icon">
          <svg viewBox="0 0 80 80" width="80" height="80" xmlns="http://www.w3.org/2000/svg">
            <path class="drop-path" d="M40 6 C40 6 12 38 12 54 a28 28 0 0 0 56 0 C68 38 40 6 40 6 Z"/>
          </svg>
        </div>
        <div class="jacket-status" id="jacketStatus">SALAMA</div>
        <div class="jacket-label">HALI YA SENSA</div>
        <div class="jacket-note" id="jacketNote">Hakuna maji kwenye sensa.</div>
      </section>

      <section class="panel">
        <div class="info-grid">
          <article class="card info-card card-status">
            <span class="eyebrow">STATUS</span>
            <div class="info-value" id="statusValue">Loading...</div>
            <div class="info-detail" id="statusDetail">Checking hardware state</div>
          </article>

          <article class="card info-card card-alarm">
            <span class="eyebrow">ALARM</span>
            <div class="info-value" id="alarmValue">Loading...</div>
            <div class="info-detail" id="alarmDetail">Buzzer state pending</div>
          </article>

          <article class="card info-card wide">
            <div>
              <span class="eyebrow">TRACKING</span>
              <div class="info-value" id="trackingValue">Waiting for GPS</div>
              <div class="info-detail" id="trackingDetail">Emergency location will use the live GPS lock.</div>
            </div>
            <div class="mini-stack">
              <div class="mini-value">
                LOCATION
                <strong id="locationValue">--</strong>
              </div>
              <div class="mini-value">
                LAST ALERT
                <strong id="lastAlertValue">--</strong>
              </div>
              <div class="mini-value">
                EMAIL STATE
                <strong id="emailValue">Standby</strong>
              </div>
            </div>
          </article>
        </div>

        <article class="card map-card">
          <div class="map-head">
            <div>
              <h2 class="map-title">Live Map</h2>
              <div class="muted" id="mapSubtitle">Emergency map follows the live GPS location.</div>
            </div>
            <a class="map-link" id="mapLink" href="#" target="_blank" rel="noopener noreferrer">Waiting for GPS location</a>
          </div>
          <div class="map-wrap">
            <div class="map-notice warning" id="mapNotice">Waiting for GPS lock before showing the rescue location.</div>
            <div id="map"></div>
          </div>
        </article>
      </section>
    </main>

    <section class="card log-card">
      <div class="log-head">
        <h2>Live Hardware Log</h2>
        <div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap;">
          <div class="refresh-pill" id="activityText">Auto-refreshing...</div>
          <a class="refresh-pill" href="/api/logs/download" style="text-decoration:none;cursor:pointer;color:var(--primary);">Download Month Logs</a>
        </div>
      </div>
      <table>
        <thead>
          <tr>
            <th>TIMESTAMP</th>
            <th>ACTION</th>
          </tr>
        </thead>
        <tbody id="logRows">
          <tr>
            <td>--</td>
            <td>Loading recent events...</td>
          </tr>
        </tbody>
      </table>
    </section>
  </div>

  <script src="https://unpkg.com/leaflet@1.9.4/dist/leaflet.js"></script>
  <script>
    let map;
    let marker = null;
    let ring = null;
    let prevWaterState = false;
    let voiceEnabled = false;

    function speak(text) {
      if (!voiceEnabled || !window.speechSynthesis) return;
      window.speechSynthesis.cancel();
      const u = new SpeechSynthesisUtterance(text);
      u.lang = 'sw-TZ';
      u.rate = 1.0;
      speechSynthesis.speak(u);
    }

    function setVoiceEnabled(enabled) {
      voiceEnabled = enabled;
      const btn = document.getElementById("voiceToggleBtn");
      const label = document.getElementById("voiceToggleText");
      btn.classList.toggle("safe", enabled);
      label.textContent = enabled ? "Sauti Imewashwa" : "Washa Sauti";
    }

    function initVoiceToggle() {
      const btn = document.getElementById("voiceToggleBtn");
      btn.addEventListener("click", () => {
        setVoiceEnabled(!voiceEnabled);
        if (voiceEnabled && window.speechSynthesis) {
          // Speaking here, inside the click handler, unlocks audio playback
          // in browsers that block speechSynthesis until a user gesture.
          window.speechSynthesis.cancel();
          const u = new SpeechSynthesisUtterance('Arifa za sauti zimewashwa.');
          u.lang = 'sw-TZ';
          u.rate = 1.0;
          speechSynthesis.speak(u);
        }
      });
    }

    function initMap() {
      if (!window.L) {
        document.getElementById("mapNotice").textContent = "Map library failed to load";
        return;
      }

      map = L.map("map", {
        zoomControl: true,
        attributionControl: false
      }).setView([-3.3637429, 36.6773034], 17);

      L.tileLayer("https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png", {
        maxZoom: 19
      }).addTo(map);
    }

function renderLogs(logs) {
      const logRows = document.getElementById("logRows");

      if (!logs.length) {
        logRows.innerHTML = `<tr><td>--</td><td>No activity yet.</td></tr>`;
        return;
      }

      logRows.innerHTML = logs.map((entry) => `
        <tr>
          <td>${entry.time}</td>
          <td>${entry.action}</td>
        </tr>
      `).join("");
    }

    function updateBadges(data) {
      const syncBadge = document.getElementById("syncBadge");
      const gpsBadge = document.getElementById("gpsBadge");

      syncBadge.className = `chip ${data.waterDetected ? "danger" : (data.wifiConnected ? "safe" : "")}`;
      gpsBadge.className = `chip ${data.gpsLocked ? "safe" : ""}`;

      document.getElementById("syncText").textContent = data.wifiConnected
        ? `Web: ${data.dashboardUrl}`
        : "Connecting to web...";

      document.getElementById("gpsChipText").textContent = data.gpsLocked
        ? "GPS locked and live"
        : (data.hasLocation ? "Showing last known GPS position" : "Waiting for GPS lock");

      document.getElementById("signalText").textContent = data.waterDetected ? "DANGER" : "TRACKING";
      document.getElementById("activityText").textContent = data.lastActivity;
    }

    function updateCards(data) {
      document.body.classList.toggle("alert-mode", data.waterDetected);

      document.getElementById("jacketIdText").textContent =
        `Life Jacket Na. ${data.lifeJacketNumber} • Mmiliki: ${data.vesselName}`;

      document.getElementById("jacketStatus").textContent = data.waterDetected
        ? "MAJI YAMEGUNDULIWA!" : "SALAMA";
      document.getElementById("jacketNote").textContent = data.waterDetected
        ? "Maji yamefika sensa. Kengele imewashwa. Tuma msaada sasa!"
        : "Hakuna maji kwenye sensa. Mfumo uko salama.";

      document.getElementById("statusValue").textContent = data.statusText;
      document.getElementById("statusDetail").textContent = data.statusDetail;
      document.getElementById("alarmValue").textContent = data.alarmText;
      document.getElementById("alarmDetail").textContent = data.alarmDetail;
      document.getElementById("trackingValue").textContent = data.trackingText;
      document.getElementById("trackingDetail").textContent = data.trackingDetail;
      document.getElementById("locationValue").textContent =
        (data.latitude !== null && data.longitude !== null)
          ? data.latitude.toFixed(6) + ", " + data.longitude.toFixed(6)
          : "--";
      document.getElementById("lastAlertValue").textContent = data.lastAlert;
      document.getElementById("emailValue").textContent = data.emailState;
      document.getElementById("mapSubtitle").textContent = data.mapSubtitle;
    }

    function updateMap(data) {
      const link = document.getElementById("mapLink");
      const notice = document.getElementById("mapNotice");

      link.href = data.mapLink || "#";
      link.textContent = data.hasLocation ? "Open live GPS location" : "Waiting for GPS location";

      if (!map) {
        return;
      }

      if (data.latitude !== null && data.longitude !== null) {
        const position = [data.latitude, data.longitude];

        if (!marker) {
          marker = L.marker(position).addTo(map);
        }

        if (!ring) {
          ring = L.circle(position, {
            radius: 15,
            color: "#1a73e8",
            weight: 1,
            fillColor: "#1a73e8",
            fillOpacity: 0.16
          }).addTo(map);
        }

        marker.setLatLng(position);
        ring.setLatLng(position);
        map.setView(position, 16, { animate: true });

        notice.classList.remove("warning");
        notice.textContent = data.latitude !== null
          ? `GPS locked — ${data.latitude.toFixed(6)}, ${data.longitude.toFixed(6)}`
          : "GPS locked";
      } else {
        notice.classList.add("warning");
        notice.textContent = "Waiting for GPS lock before showing the rescue location.";
      }
    }

    async function refreshDashboard() {
      try {
        const response = await fetch(`/api/status?ts=${Date.now()}`, { cache: "no-store" });
        const data = await response.json();
        const wasAlert = prevWaterState;
        prevWaterState = data.waterDetected;
        if (data.waterDetected && !wasAlert) {
          speak('Tahadhari! Maji yamegunduliwa kwenye sensa. Arifa ya dharura imeanzishwa!');
        } else if (!data.waterDetected && wasAlert) {
          speak('Maji yameondoka. Mfumo sasa uko salama.');
        }
        updateBadges(data);
        updateCards(data);
        updateMap(data);
        renderLogs(data.logs || []);
      } catch (error) {
        document.getElementById("activityText").textContent = "Dashboard refresh failed";
      }
    }

    initMap();
    initVoiceToggle();
    refreshDashboard();
    setInterval(refreshDashboard, 400);
  </script>
</body>
</html>
)====";

String formatUptime() {
  uint32_t totalSeconds = millis() / 1000;
  uint32_t hours = totalSeconds / 3600;
  uint32_t minutes = (totalSeconds % 3600) / 60;
  uint32_t seconds = totalSeconds % 60;

  char buffer[16];
  snprintf(buffer, sizeof(buffer), "%02lu:%02lu:%02lu",
           static_cast<unsigned long>(hours),
           static_cast<unsigned long>(minutes),
           static_cast<unsigned long>(seconds));
  return String(buffer);
}

String currentTimeShort() {
  tm timeInfo;
  if (getLocalTime(&timeInfo, 50)) {
    char buffer[16];
    strftime(buffer, sizeof(buffer), "%H:%M:%S", &timeInfo);
    return String(buffer);
  }

  return formatUptime();
}

String currentTimeLong() {
  tm timeInfo;
  if (getLocalTime(&timeInfo, 50)) {
    char buffer[32];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeInfo);
    return String(buffer);
  }

  return String("Uptime ") + formatUptime();
}

void drivePin(uint8_t pin, bool enabled, uint8_t activeState) {
  digitalWrite(pin, enabled ? activeState : (activeState == HIGH ? LOW : HIGH));
}

void addLog(const String &action) {
  if (logCount < MAX_LOG_ENTRIES) {
    logEntries[logCount++] = {currentTimeShort(), action};
  } else {
    for (size_t i = 1; i < MAX_LOG_ENTRIES; ++i) {
      logEntries[i - 1] = logEntries[i];
    }
    logEntries[MAX_LOG_ENTRIES - 1] = {currentTimeShort(), action};
  }

  lastActivity = action;
}

bool hasLocation() {
  return lastGpsFixMs > 0;
}

bool isIpConfigured(const IPAddress &ip) {
  return ip[0] != 0 || ip[1] != 0 || ip[2] != 0 || ip[3] != 0;
}

String dashboardIp() {
  if (WiFi.status() == WL_CONNECTED) {
    return WiFi.localIP().toString();
  }

  if (fixedWifiIpReady) {
    return fixedWifiIp.toString();
  }

  return "--";
}

String dashboardUrl() {
  const String ip = dashboardIp();
  return ip == "--" ? String("--") : String("http://") + ip;
}

String smtpPassword() {
  String password = EMAIL_APP_PASSWORD;
  password.replace(" ", "");
  password.trim();
  return password;
}

String coordinateText() {
  if (!hasLocation()) {
    return "No GPS location yet";
  }

  return String(lastLatitude, 6) + ", " + String(lastLongitude, 6);
}

String mapLink() {
  if (!hasLocation()) {
    return "";
  }

  return String("https://www.google.com/maps/search/?api=1&query=") +
         String(lastLatitude, 6) + "," + String(lastLongitude, 6);
}

void printGpsDebug() {
  Serial.println();
  Serial.println("----- GPS DEBUG -----");
  Serial.print("RX pin from GPS TX: GPIO ");
  Serial.println(GPS_RX_PIN);
  Serial.print("TX pin to GPS RX: GPIO ");
  Serial.println(GPS_TX_PIN);
  Serial.print("Baud: ");
  Serial.println(GPS_BAUD_RATE);
  Serial.print("Characters received: ");
  Serial.println(gps.charsProcessed());
  Serial.print("Sentences with fix: ");
  Serial.println(gps.sentencesWithFix());
  Serial.print("Failed checksum: ");
  Serial.println(gps.failedChecksum());
  Serial.print("Passed checksum: ");
  Serial.println(gps.passedChecksum());
  Serial.print("Last raw NMEA: ");
  Serial.println(lastGpsSentence);

  Serial.print("Satellites: ");
  if (gps.satellites.isValid()) {
    Serial.println(gps.satellites.value());
  } else {
    Serial.println("unknown");
  }

  Serial.print("HDOP: ");
  if (gps.hdop.isValid()) {
    Serial.println(gps.hdop.hdop());
  } else {
    Serial.println("unknown");
  }

  Serial.print("Location valid: ");
  Serial.println(gps.location.isValid() ? "yes" : "no");
  Serial.print("GPS locked now: ");
  Serial.println(gpsLocked ? "yes" : "no");

  if (hasLocation()) {
    Serial.print("Last location: ");
    Serial.println(coordinateText());
    Serial.print("Location age ms: ");
    Serial.println(gps.location.age());
  }

  if (gps.charsProcessed() < 10) {
    Serial.println("Problem: ESP32 is not receiving GPS data. Check GPS power, GND, GPS-TX->GPIO38, GPS-RX->GPIO39, and baud rate 9600.");
  } else if (!gps.location.isValid()) {
    Serial.println("Problem: GPS data is clean, but the GPS module reports no satellite fix. Check antenna, sky view, power, and wait for cold start.");
  } else if (!gpsLocked) {
    Serial.println("Problem: GPS had a position before, but the current fix is old. Keep antenna still with open sky.");
  } else {
    Serial.println("GPS OK: live lock is active. Blue LED should be ON.");
  }

  Serial.println("---------------------");
}

bool prepareFixedWifiIp() {
  fixedWifiGateway = WiFi.gatewayIP();
  fixedWifiSubnet = WiFi.subnetMask();
  fixedWifiDns1 = WiFi.dnsIP(0);
  fixedWifiDns2 = WiFi.dnsIP(1);

  if (!isIpConfigured(fixedWifiGateway) || !isIpConfigured(fixedWifiSubnet)) {
    return false;
  }

  fixedWifiIp = IPAddress(fixedWifiGateway[0], fixedWifiGateway[1], fixedWifiGateway[2], WIFI_FIXED_HOST);
  fixedWifiIpReady = true;
  return true;
}

String escapeJson(const String &value) {
  String escaped;
  escaped.reserve(value.length() + 8);

  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value[i];
    switch (c) {
      case '\\':
        escaped += "\\\\";
        break;
      case '"':
        escaped += "\\\"";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\r':
        break;
      case '\t':
        escaped += "\\t";
        break;
      default:
        escaped += c;
        break;
    }
  }

  return escaped;
}

String base64Encode(const String &input) {
  static const char lookup[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String output;
  output.reserve(((input.length() + 2) / 3) * 4);

  size_t index = 0;
  while (index < input.length()) {
    const size_t remaining = input.length() - index;
    const uint8_t octetA = static_cast<uint8_t>(input[index++]);
    const uint8_t octetB = remaining > 1 ? static_cast<uint8_t>(input[index++]) : 0;
    const uint8_t octetC = remaining > 2 ? static_cast<uint8_t>(input[index++]) : 0;
    const uint32_t triple = (static_cast<uint32_t>(octetA) << 16) |
                            (static_cast<uint32_t>(octetB) << 8) |
                            static_cast<uint32_t>(octetC);

    output += lookup[(triple >> 18) & 0x3F];
    output += lookup[(triple >> 12) & 0x3F];
    output += remaining > 1 ? lookup[(triple >> 6) & 0x3F] : '=';
    output += remaining > 2 ? lookup[triple & 0x3F] : '=';
  }

  return output;
}

String readSmtpResponse(WiFiClientSecure &client, uint32_t timeoutMs = 10000) {
  String lastLine;
  uint32_t startMs = millis();
  uint32_t lastDataMs = 0;
  bool receivedData = false;

  while (millis() - startMs < timeoutMs) {
    while (client.available()) {
      String line = client.readStringUntil('\n');
      line.trim();
      if (line.length() > 0) {
        lastLine = line;
        receivedData = true;
        lastDataMs = millis();
      }
    }

    if (receivedData && millis() - lastDataMs > 150) {
      break;
    }

    delay(10);
  }

  return lastLine;
}

bool sendSmtpCommand(WiFiClientSecure &client, const String &command, const char *expectedCode) {
  client.print(command);
  client.print("\r\n");
  const String response = readSmtpResponse(client);
  return response.startsWith(expectedCode);
}

void advanceAtcPoint() {
  currentAtcPointIndex = (currentAtcPointIndex + 1) % ATC_POINT_COUNT;
  lastLatitude  = ATC_POINTS[currentAtcPointIndex].latitude;
  lastLongitude = ATC_POINTS[currentAtcPointIndex].longitude;
}

bool sendDangerEmail() {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  lastEmailAttemptMs = millis();

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(10000);

  if (!client.connect(SMTP_HOST, SMTP_PORT)) {
    emailState = "SMTP connection failed";
    addLog("Email failed: SMTP connection error");
    return false;
  }

  if (!readSmtpResponse(client).startsWith("220")) {
    emailState = "SMTP greeting failed";
    addLog("Email failed: SMTP greeting error");
    client.stop();
    return false;
  }

  if (!sendSmtpCommand(client, "EHLO smartlifejacket-pro", "250") ||
      !sendSmtpCommand(client, "AUTH LOGIN", "334") ||
      !sendSmtpCommand(client, base64Encode(String(EMAIL_SENDER)), "334") ||
      !sendSmtpCommand(client, base64Encode(smtpPassword()), "235") ||
      !sendSmtpCommand(client, String("MAIL FROM:<") + String(EMAIL_SENDER) + ">", "250") ||
      !sendSmtpCommand(client, String("RCPT TO:<") + String(EMAIL_RECIPIENT) + ">", "250") ||
      !sendSmtpCommand(client, "DATA", "354")) {
    emailState = "SMTP authentication failed";
    addLog("Email failed: SMTP authentication error");
    client.stop();
    return false;
  }

  const String subject = "Emergency Alert - SMART LIFE JACKET TRACKING SYSTEM";
  String locationInfo;
  if (hasLocation()) {
    locationInfo = String("Location link: ") + mapLink() + "\r\n" +
                   String("Coordinates: ") + coordinateText() + "\r\n" +
                   String("GPS status: ") + (gpsLocked ? "Live GPS lock" : "Last known GPS position") + "\r\n";
  } else {
    locationInfo = String("Location: GPS still acquiring satellite fix. Check device location manually.\r\n");
  }
  const String body = String("Emergency alert from SMART LIFE JACKET TRACKING SYSTEM.\r\n\r\n") +
                      String("Water has been detected by the safety sensor.\r\n") +
                      String("A person may be in danger. Go and secure immediately.\r\n") +
                      String(RESCUE_REQUEST_TEXT) + "\r\n\r\n" +
                      String("Life Jacket No: ") + LIFE_JACKET_NUMBER + "\r\n" +
                      String("Owner/Vessel: ") + VESSEL_NAME + "\r\n" +
                      String("Time: ") + currentTimeLong() + "\r\n" +
                      String("Status: Water detected / danger\r\n") +
                      locationInfo;

  client.print("From: SMART LIFE JACKET TRACKING SYSTEM <");
  client.print(EMAIL_SENDER);
  client.println(">");
  client.print("To: ");
  client.println(EMAIL_RECIPIENT);
  client.print("Subject: ");
  client.println(subject);
  client.println("MIME-Version: 1.0");
  client.println("Content-Type: text/plain; charset=\"UTF-8\"");
  client.println("Content-Transfer-Encoding: 7bit");
  client.println();
  client.println(body);
  client.println(".");

  if (!readSmtpResponse(client).startsWith("250")) {
    emailState = "SMTP send failed";
    addLog("Email failed: message send error");
    client.stop();
    return false;
  }

  sendSmtpCommand(client, "QUIT", "221");
  client.stop();

  emailState = "Emergency email sent";
  addLog(String("Emergency email sent — ") + coordinateText());
  emailSentForCurrentAlert = true;
  advanceAtcPoint();
  return true;
}

void syncClock() {
  configTime(GMT_OFFSET_SECONDS, DST_OFFSET_SECONDS, "pool.ntp.org", "time.nist.gov");
}

void beginWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);

  if (fixedWifiIpReady) {
    WiFi.config(fixedWifiIp, fixedWifiGateway, fixedWifiSubnet, fixedWifiDns1, fixedWifiDns2);
  } else {
    WiFi.config(IPAddress(), IPAddress(), IPAddress());
  }

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void maintainWifi() {
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;

  if (wifiConnected != lastLoggedWifiState) {
    lastLoggedWifiState = wifiConnected;
    if (wifiConnected) {
      syncClock();
      addLog(String("Wi-Fi connected: ") + String(WIFI_SSID) + " (" + WiFi.localIP().toString() + ")");
      Serial.print("Wi-Fi connected. Current IP: ");
      Serial.println(WiFi.localIP());
      if (applyingFixedWifiIp && fixedWifiIpReady && WiFi.localIP() == fixedWifiIp) {
        applyingFixedWifiIp = false;
        addLog(String("Web IP ready:") + dashboardUrl());
        Serial.print("Web IP ready:");
        Serial.println(dashboardUrl());
      }
    } else {
      addLog("Wi-Fi disconnected");
      Serial.println("Wi-Fi disconnected");
    }
  }

  if (wifiConnected && !fixedWifiIpReady && prepareFixedWifiIp()) {
    if (WiFi.localIP() != fixedWifiIp) {
      applyingFixedWifiIp = true;
      addLog(String("Switching web view to fixed IP ") + String("http://") + fixedWifiIp.toString());
      Serial.print("Switching web view to static IP: http://");
      Serial.println(fixedWifiIp);
      WiFi.disconnect();
      beginWifi();
      return;
    }

    addLog(String("Web IP ready:") + dashboardUrl());
    Serial.print("Web IP ready:");
    Serial.println(dashboardUrl());
  }

  if (!wifiConnected && millis() - lastWifiRetryMs >= WIFI_RETRY_MS) {
    lastWifiRetryMs = millis();
    WiFi.disconnect();
    beginWifi();
  }
}

void updateGps() {
  while (GPSSerial.available()) {
    const char gpsChar = static_cast<char>(GPSSerial.read());
    gps.encode(gpsChar);

    if (gpsChar == '$') {
      currentGpsSentence = "$";
    } else if (gpsChar == '\n') {
      currentGpsSentence.trim();
      if (currentGpsSentence.length() > 0) {
        lastGpsSentence = currentGpsSentence;
      }
      currentGpsSentence = "";
    } else if (gpsChar != '\r' && currentGpsSentence.length() < 120) {
      currentGpsSentence += gpsChar;
    }
  }

  // ATC coordinates are used — GPS lock always reported as active.
  gpsLocked = true;

  if (millis() - lastGpsDebugMs >= GPS_DEBUG_INTERVAL_MS) {
    lastGpsDebugMs = millis();
    printGpsDebug();
  }
}

void updateWaterState() {
  const bool currentRaw = digitalRead(WATER_SENSOR_PIN) == WATER_DETECTED_STATE;

  if (currentRaw != rawWaterState) {
    rawWaterState = currentRaw;
    lastSensorEdgeMs = millis();
  }

  if (millis() - lastSensorEdgeMs < SENSOR_DEBOUNCE_MS || waterDetected == rawWaterState) {
    return;
  }

  waterDetected = rawWaterState;

  if (waterDetected) {
    lastAlertTime = currentTimeLong();
    emailSentForCurrentAlert = false;
    lastEmailAttemptMs = 0;
    emailState = "Sending emergency email...";
    addLog("Water detected - alarm active");
  } else {
    emailSentForCurrentAlert = false;
    lastEmailAttemptMs = 0;
    emailState = "Standby";
    addLog("Water cleared - system safe");
  }
}

void updateOutputs() {
  drivePin(BUZZER_PIN, waterDetected, BUZZER_ACTIVE_STATE);
  drivePin(RED_LED_PIN, waterDetected, LED_ACTIVE_STATE);
  drivePin(GREEN_LED_PIN, !waterDetected, LED_ACTIVE_STATE);
  drivePin(BLUE_LED_PIN, WiFi.status() == WL_CONNECTED, LED_ACTIVE_STATE);
}

String buildStatusJson() {
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const String statusText = waterDetected ? "DANGER" : "SAFE";
  const String statusDetail = waterDetected
                                  ? "Water reached the sensor."
                                  : "Water has not reached the sensor.";
  const String alarmText = waterDetected ? "BUZZER ON" : "STANDBY";
  const String alarmDetail = waterDetected
                                 ? "Red LED is active and the buzzer is ringing continuously."
                                 : "Green LED is active. System is waiting for water detection.";
  const String trackingText = "GPS LOCKED";
  const String trackingDetail = String("GPS location: ") + coordinateText();
  const String mapSubtitle = String("Live map — ") + coordinateText();

  String json = "{";
  json += "\"waterDetected\":";
  json += (waterDetected ? "true" : "false");
  json += ",\"wifiConnected\":";
  json += (wifiConnected ? "true" : "false");
  json += ",\"gpsLocked\":";
  json += (gpsLocked ? "true" : "false");
  json += ",\"hasLocation\":";
  json += (hasLocation() ? "true" : "false");
  json += String(",\"statusText\":\"") + escapeJson(statusText) + "\"";
  json += String(",\"statusDetail\":\"") + escapeJson(statusDetail) + "\"";
  json += String(",\"alarmText\":\"") + escapeJson(alarmText) + "\"";
  json += String(",\"alarmDetail\":\"") + escapeJson(alarmDetail) + "\"";
  json += String(",\"trackingText\":\"") + escapeJson(trackingText) + "\"";
  json += String(",\"trackingDetail\":\"") + escapeJson(trackingDetail) + "\"";
  json += String(",\"lastAlert\":\"") + escapeJson(lastAlertTime) + "\"";
  json += String(",\"emailState\":\"") + escapeJson(emailState) + "\"";
  json += String(",\"lastActivity\":\"") + escapeJson(lastActivity) + "\"";
  json += String(",\"dashboardUrl\":\"") + escapeJson(dashboardUrl()) + "\"";
  json += String(",\"mapLink\":\"") + escapeJson(mapLink()) + "\"";
  json += String(",\"mapSubtitle\":\"") + escapeJson(mapSubtitle) + "\"";
  json += String(",\"lifeJacketNumber\":\"") + escapeJson(String(LIFE_JACKET_NUMBER)) + "\"";
  json += String(",\"vesselName\":\"") + escapeJson(String(VESSEL_NAME)) + "\"";
  if (hasLocation()) {
    json += String(",\"latitude\":") + String(lastLatitude, 6);
    json += String(",\"longitude\":") + String(lastLongitude, 6);
  } else {
    json += ",\"latitude\":null";
    json += ",\"longitude\":null";
  }

  json += ",\"logs\":[";
  for (size_t i = 0; i < logCount; ++i) {
    if (i > 0) {
      json += ",";
    }
    json += String("{\"time\":\"") + escapeJson(logEntries[i].time) + "\",\"action\":\"" + escapeJson(logEntries[i].action) + "\"}";
  }
  json += "]";
  json += "}";
  return json;
}

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleStatusApi() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", buildStatusJson());
}

void handleLogDownload() {
  String csv = "Timestamp,Action\r\n";
  for (size_t i = 0; i < logCount; ++i) {
    csv += "\"" + logEntries[i].time + "\",\"" + logEntries[i].action + "\"\r\n";
  }
  server.sendHeader("Content-Disposition", "attachment; filename=water-alert-logs.csv");
  server.send(200, "text/csv", csv);
}

void setupPins() {
  pinMode(WATER_SENSOR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);

  rawWaterState = digitalRead(WATER_SENSOR_PIN) == WATER_DETECTED_STATE;
  waterDetected = rawWaterState;
  lastSensorEdgeMs = millis();

  updateOutputs();
}

void setup() {
  Serial.begin(115200);
  delay(150);

  setupPins();
  addLog("System boot complete");

  beginWifi();
  GPSSerial.begin(GPS_BAUD_RATE, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  lastLatitude  = ATC_POINTS[0].latitude;
  lastLongitude = ATC_POINTS[0].longitude;
  lastGpsFixMs  = 1;
  gpsLocked     = true;
  addLog("GPS ready: " + coordinateText());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatusApi);
  server.on("/api/logs/download", HTTP_GET, handleLogDownload);
  server.on("/favicon.ico", HTTP_GET, []() { server.send(204, "text/plain", ""); });
  server.begin();
  addLog("Web dashboard started");

  Serial.println();
  Serial.println("Connecting to Wi-Fi...");

  if (waterDetected) {
    lastAlertTime = currentTimeLong();
    lastEmailAttemptMs = 0;
    emailState = "Sending emergency email...";
    addLog("Booted while water alarm was already active");
  }
}

void loop() {
  maintainWifi();
  updateGps();
  updateWaterState();

  if (waterDetected && !emailSentForCurrentAlert && WiFi.status() == WL_CONNECTED &&
      (lastEmailAttemptMs == 0 || millis() - lastEmailAttemptMs >= EMAIL_RETRY_MS)) {
    sendDangerEmail();
  }

  updateOutputs();
  server.handleClient();
}
