#include <Arduino.h>
#include <TinyGPSPlus.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

// Network credentials.
const char *WIFI_SSID = "simon";
const char *WIFI_PASSWORD = "SIMON1234";
constexpr uint8_t WIFI_FIXED_HOST = 210;

// Emergency message text. Location is taken from the live GPS fix.
const char *RESCUE_REQUEST_TEXT = "Please send the rescue team for immediate help.";

// Gmail SMTP configuration.
const char *EMAIL_SENDER = "beatus825@gmail.com";
const char *EMAIL_APP_PASSWORD = "uoew mame decz zysh";  // Gmail may show spaces; code removes them before login.
const char *EMAIL_RECIPIENT = "beatus825@gmail.com";
const char *SMTP_HOST = "smtp.gmail.com";
constexpr uint16_t SMTP_PORT = 465;

// Time zone for Dar es Salaam (UTC+3).
constexpr long GMT_OFFSET_SECONDS = 3L * 60L * 60L;
constexpr int DST_OFFSET_SECONDS = 0;

// Hardware pins.
// Important: the XKC-Y25-T12V sensor output must be level-shifted to 3.3 V before
// connecting it to the ESP32 input pin if the sensor is powered above 3.3 V.
constexpr uint8_t LIQUID_SENSOR_PIN = 4;
constexpr uint8_t BUZZER_PIN = 5;
constexpr uint8_t GREEN_LED_PIN = 6;
constexpr uint8_t BLUE_LED_PIN = 7;
constexpr uint8_t RED_LED_PIN = 8;
constexpr uint8_t GPS_RX_PIN = 18;
constexpr uint8_t GPS_TX_PIN = 17;
constexpr uint32_t GPS_BAUD_RATE = 9600;

// Logic levels.
constexpr uint8_t LIQUID_DETECTED_STATE = HIGH;
constexpr uint8_t BUZZER_ACTIVE_STATE = HIGH;
constexpr uint8_t LED_ACTIVE_STATE = HIGH;

// Behavior tuning.
constexpr size_t MAX_LOG_ENTRIES = 8;
constexpr uint32_t SENSOR_DEBOUNCE_MS = 40;
constexpr uint32_t GPS_FRESH_WINDOW_MS = 5000;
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

bool liquidDetected = false;
bool rawLiquidState = false;
bool gpsLocked = false;
bool lastLoggedGpsLock = false;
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

const char INDEX_HTML[] PROGMEM = R"====(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>GPS TRACKING AND ALET SYSEM</title>
  <link rel="preconnect" href="https://fonts.googleapis.com">
  <link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
  <link href="https://fonts.googleapis.com/css2?family=Manrope:wght@500;700;800&display=swap" rel="stylesheet">
  <link rel="stylesheet" href="https://unpkg.com/leaflet@1.9.4/dist/leaflet.css" />
  <style>
    :root {
      --bg: #eef4fb;
      --card: rgba(255, 255, 255, 0.92);
      --stroke: rgba(169, 184, 212, 0.35);
      --ink: #202733;
      --muted: #68758b;
      --primary: #1868ff;
      --primary-soft: #dbe8ff;
      --safe: #14a44d;
      --safe-soft: #def7e8;
      --danger: #8f0014;
      --danger-soft: #ffd4db;
      --shadow: 0 28px 70px rgba(17, 31, 64, 0.10);
      --tank-gradient: linear-gradient(180deg, #71cdfd 0%, #1a6cff 100%);
      --danger-gradient: linear-gradient(180deg, #d10f2f 0%, #5f000d 100%);
    }

    * {
      box-sizing: border-box;
    }

    body {
      margin: 0;
      min-height: 100vh;
      font-family: "Manrope", sans-serif;
      color: var(--ink);
      background:
        radial-gradient(circle at top left, rgba(117, 180, 255, 0.20), transparent 32%),
        radial-gradient(circle at top right, rgba(255, 128, 138, 0.12), transparent 22%),
        linear-gradient(180deg, #f3f7fc 0%, #eaf1f9 100%);
    }

    body::before,
    body::after {
      content: "";
      position: fixed;
      inset: auto;
      width: 280px;
      height: 280px;
      border-radius: 50%;
      filter: blur(60px);
      pointer-events: none;
      opacity: 0.25;
      z-index: 0;
    }

    body::before {
      top: 0;
      left: -80px;
      background: #95beff;
    }

    body::after {
      right: -80px;
      bottom: 0;
      background: #ffd1d7;
    }

    body.alert-mode {
      background:
        radial-gradient(circle at top left, rgba(117, 180, 255, 0.15), transparent 32%),
        radial-gradient(circle at top right, rgba(255, 115, 126, 0.18), transparent 24%),
        linear-gradient(180deg, #f9f3f4 0%, #f3f1f4 100%);
    }

    .shell {
      position: relative;
      z-index: 1;
      max-width: 1240px;
      margin: 0 auto;
      padding: 28px 20px 36px;
    }

    .topbar {
      display: flex;
      justify-content: space-between;
      gap: 18px;
      align-items: flex-start;
      flex-wrap: wrap;
    }

    .brand h1 {
      margin: 0;
      font-size: clamp(2.2rem, 4vw, 3.4rem);
      line-height: 0.98;
      font-weight: 800;
      letter-spacing: -0.06em;
    }

    .brand h1 span {
      color: var(--primary);
    }

    .brand p {
      margin: 8px 0 0;
      color: var(--muted);
      font-size: 0.98rem;
    }

    .chips {
      display: flex;
      gap: 10px;
      flex-wrap: wrap;
      margin-top: 18px;
    }

    .chip {
      display: inline-flex;
      align-items: center;
      gap: 9px;
      padding: 11px 15px;
      border-radius: 999px;
      background: rgba(255, 255, 255, 0.78);
      border: 1px solid rgba(180, 194, 220, 0.52);
      color: var(--ink);
      box-shadow: 0 14px 35px rgba(20, 30, 52, 0.06);
      font-size: 0.93rem;
      font-weight: 700;
    }

    .chip .dot {
      width: 10px;
      height: 10px;
      border-radius: 50%;
      background: var(--primary);
      box-shadow: 0 0 0 6px rgba(24, 104, 255, 0.12);
    }

    .chip.danger .dot {
      background: var(--danger);
      box-shadow: 0 0 0 6px rgba(231, 75, 87, 0.14);
    }

    .chip.safe .dot {
      background: var(--safe);
      box-shadow: 0 0 0 6px rgba(20, 164, 77, 0.14);
    }

    .signal {
      padding: 12px 18px;
      border-radius: 22px;
      background: rgba(255, 255, 255, 0.68);
      border: 1px solid rgba(180, 194, 220, 0.48);
      box-shadow: var(--shadow);
      color: var(--muted);
      font-weight: 800;
      letter-spacing: 0.28em;
      font-size: 0.96rem;
    }

    .dashboard {
      display: grid;
      grid-template-columns: 1.02fr 1.48fr;
      gap: 18px;
      margin-top: 22px;
    }

    .card {
      background: var(--card);
      border: 1px solid var(--stroke);
      border-radius: 30px;
      box-shadow: var(--shadow);
      backdrop-filter: blur(14px);
    }

    .tank-card {
      padding: 28px 24px;
      min-height: 430px;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      text-align: center;
    }

    .tank-shell {
      width: 146px;
      height: 272px;
      padding: 12px;
      border-radius: 38px;
      border: 4px solid #d9deeb;
      background: linear-gradient(180deg, rgba(255, 255, 255, 0.95), rgba(242, 246, 252, 0.92));
      box-shadow: inset 0 8px 16px rgba(255, 255, 255, 0.75);
    }

    .tank-shell.alert .tank-fill {
      background: var(--danger-gradient);
      box-shadow: inset 0 12px 24px rgba(255, 255, 255, 0.16);
    }

    .tank-inner {
      width: 100%;
      height: 100%;
      border-radius: 24px;
      overflow: hidden;
      display: flex;
      align-items: flex-end;
      background: linear-gradient(180deg, rgba(237, 242, 250, 0.82), rgba(227, 233, 244, 0.86));
    }

    .tank-fill {
      width: 100%;
      height: 0%;
      border-radius: 18px 18px 24px 24px;
      background: var(--tank-gradient);
      box-shadow: inset 0 12px 24px rgba(255, 255, 255, 0.18);
      transition: height 0.12s linear, background 0.12s linear;
    }

    .tank-percent {
      margin-top: 22px;
      font-size: clamp(3rem, 6vw, 4.4rem);
      line-height: 1;
      font-weight: 800;
      letter-spacing: -0.06em;
    }

    .tank-label {
      margin-top: 8px;
      font-size: 0.98rem;
      letter-spacing: 0.05em;
      color: var(--muted);
      font-weight: 800;
    }

    .tank-note {
      margin-top: 10px;
      max-width: 280px;
      color: var(--muted);
      font-size: 0.92rem;
      line-height: 1.5;
    }

    .panel {
      display: flex;
      flex-direction: column;
      gap: 18px;
    }

    .info-grid {
      display: grid;
      grid-template-columns: repeat(2, minmax(0, 1fr));
      gap: 18px;
    }

    .info-card {
      padding: 24px 22px;
      min-height: 132px;
    }

    .info-card.wide {
      grid-column: 1 / -1;
      min-height: 152px;
      display: flex;
      justify-content: space-between;
      gap: 14px;
      align-items: flex-start;
      flex-wrap: wrap;
    }

    .eyebrow {
      display: block;
      color: var(--muted);
      font-size: 0.85rem;
      font-weight: 800;
      letter-spacing: 0.08em;
    }

    .info-value {
      margin: 12px 0 8px;
      font-size: 1.75rem;
      font-weight: 800;
      letter-spacing: -0.04em;
    }

    .info-detail,
    .mini-value,
    .map-link {
      color: var(--muted);
      font-size: 0.95rem;
      line-height: 1.55;
    }

    .mini-stack {
      display: grid;
      gap: 12px;
      min-width: 190px;
    }

    .mini-stack strong {
      display: block;
      margin-top: 4px;
      font-size: 1rem;
      color: var(--ink);
    }

    .map-card {
      padding: 18px;
      overflow: hidden;
    }

    .map-head {
      display: flex;
      justify-content: space-between;
      gap: 14px;
      align-items: flex-start;
      padding: 8px 8px 18px;
      flex-wrap: wrap;
    }

    .map-title {
      margin: 0;
      font-size: 1.18rem;
      font-weight: 800;
    }

    .map-link {
      display: inline-flex;
      align-items: center;
      justify-content: center;
      min-height: 44px;
      padding: 11px 16px;
      border-radius: 999px;
      background: #eef4ff;
      color: var(--primary);
      font-weight: 800;
      text-decoration: none;
      transition: transform 0.2s ease, box-shadow 0.2s ease;
    }

    .map-link:hover {
      transform: translateY(-1px);
      box-shadow: 0 12px 28px rgba(24, 104, 255, 0.18);
    }

    .map-wrap {
      position: relative;
      min-height: 330px;
      border-radius: 26px;
      overflow: hidden;
      background:
        radial-gradient(circle at top left, rgba(113, 205, 253, 0.45), transparent 26%),
        linear-gradient(180deg, #f4f8ff 0%, #e6eefb 100%);
      border: 1px solid rgba(179, 193, 220, 0.46);
    }

    #map {
      width: 100%;
      height: 330px;
    }

    .map-notice {
      position: absolute;
      top: 16px;
      left: 16px;
      z-index: 500;
      padding: 10px 14px;
      border-radius: 999px;
      background: rgba(255, 255, 255, 0.92);
      color: var(--ink);
      box-shadow: 0 14px 30px rgba(20, 30, 52, 0.12);
      font-size: 0.92rem;
      font-weight: 800;
    }

    .map-notice.warning {
      background: rgba(255, 239, 219, 0.96);
      color: #9a5a00;
    }

    .log-card {
      margin-top: 20px;
      padding: 22px 24px 18px;
    }

    .log-head {
      display: flex;
      justify-content: space-between;
      align-items: center;
      gap: 14px;
      flex-wrap: wrap;
      margin-bottom: 10px;
    }

    .log-head h2 {
      margin: 0;
      font-size: 1.22rem;
      font-weight: 800;
    }

    .refresh-pill {
      padding: 10px 14px;
      border-radius: 999px;
      background: #f4f7fb;
      border: 1px solid rgba(180, 194, 220, 0.56);
      font-size: 0.9rem;
      font-weight: 800;
      color: var(--muted);
    }

    table {
      width: 100%;
      border-collapse: separate;
      border-spacing: 0 10px;
    }

    thead th {
      text-align: left;
      color: var(--muted);
      font-size: 0.84rem;
      letter-spacing: 0.08em;
      padding: 0 16px;
    }

    tbody td {
      background: #f8fbff;
      padding: 15px 16px;
      font-size: 0.96rem;
      color: var(--ink);
      border-top: 1px solid rgba(212, 223, 240, 0.72);
      border-bottom: 1px solid rgba(212, 223, 240, 0.72);
    }

    tbody td:first-child {
      width: 180px;
      border-left: 1px solid rgba(212, 223, 240, 0.72);
      border-radius: 16px 0 0 16px;
      font-weight: 800;
    }

    tbody td:last-child {
      border-right: 1px solid rgba(212, 223, 240, 0.72);
      border-radius: 0 16px 16px 0;
    }

    .muted {
      color: var(--muted);
    }

    @media (max-width: 1040px) {
      .dashboard {
        grid-template-columns: 1fr;
      }
    }

    @media (max-width: 760px) {
      .info-grid {
        grid-template-columns: 1fr;
      }

      .info-card.wide {
        grid-column: auto;
      }

      .shell {
        padding-inline: 14px;
      }

      .tank-card {
        min-height: 380px;
      }

      tbody td:first-child {
        width: 112px;
      }
    }
  </style>
</head>
<body>
  <div class="shell">
    <header class="topbar">
      <div class="brand">
        <h1>GPS TRACKING AND <span>ALET SYSEM</span></h1>
        <p>Fast liquid detection, fast web updates, GPS tracking, and instant emergency email alerts.</p>
        <div class="chips">
          <div class="chip safe" id="syncBadge">
            <span class="dot"></span>
            <span id="syncText">Connecting fixed web IP...</span>
          </div>
          <div class="chip" id="gpsBadge">
            <span class="dot"></span>
            <span id="gpsChipText">Waiting for GPS lock</span>
          </div>
        </div>
      </div>
      <div class="signal" id="signalText">TRACKING..</div>
    </header>

    <main class="dashboard">
      <section class="card tank-card">
        <div class="tank-shell" id="tankShell">
          <div class="tank-inner">
            <div class="tank-fill" id="tankFill"></div>
          </div>
        </div>
        <div class="tank-percent" id="tankPercent">0%</div>
        <div class="tank-label">LIVE CAPACITY</div>
        <div class="tank-note" id="tankNote">The dashboard uses one liquid-level switch, so it reads as empty or full at the sensor point.</div>
      </section>

      <section class="panel">
        <div class="info-grid">
          <article class="card info-card">
            <span class="eyebrow">STATUS</span>
            <div class="info-value" id="statusValue">Loading...</div>
            <div class="info-detail" id="statusDetail">Checking hardware state</div>
          </article>

          <article class="card info-card">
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
        <div class="refresh-pill" id="activityText">Auto-refreshing...</div>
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
    let targetPercent = 0;
    let shownPercent = 0;
    let map;
    let marker = null;
    let ring = null;

    function initMap() {
      if (!window.L) {
        document.getElementById("mapNotice").textContent = "Map library failed to load";
        return;
      }

      map = L.map("map", {
        zoomControl: false,
        attributionControl: false
      }).setView([0, 0], 2);

      L.tileLayer("https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png", {
        maxZoom: 19
      }).addTo(map);
    }

    function animateTank() {
      shownPercent += (targetPercent - shownPercent) * 0.38;

      if (Math.abs(targetPercent - shownPercent) < 0.2) {
        shownPercent = targetPercent;
      }

      const rounded = Math.round(shownPercent);
      document.getElementById("tankPercent").textContent = `${rounded}%`;
      document.getElementById("tankFill").style.height = `${rounded}%`;

      requestAnimationFrame(animateTank);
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

      syncBadge.className = `chip ${data.liquidDetected ? "danger" : (data.wifiConnected ? "safe" : "")}`;
      gpsBadge.className = `chip ${data.gpsLocked ? "safe" : ""}`;

      document.getElementById("syncText").textContent = data.wifiConnected
        ? `Web: ${data.dashboardUrl}`
        : "Connecting fixed web IP...";

      document.getElementById("gpsChipText").textContent = data.gpsLocked
        ? "GPS locked and live"
        : (data.hasLocation ? "Showing last known GPS position" : "Waiting for GPS lock");

      document.getElementById("signalText").textContent = data.liquidDetected ? "DANGER" : "TRACKING";
      document.getElementById("activityText").textContent = data.lastActivity;
    }

    function updateCards(data) {
      document.body.classList.toggle("alert-mode", data.liquidDetected);
      document.getElementById("tankShell").classList.toggle("alert", data.liquidDetected);

      targetPercent = data.tankPercent;

      document.getElementById("tankNote").textContent = data.liquidDetected
        ? "Liquid reached the sensor point. Tank is shown as full and the alarm is active."
        : "No liquid is touching the sensor point. Tank is shown as not full.";

      document.getElementById("statusValue").textContent = data.statusText;
      document.getElementById("statusDetail").textContent = data.statusDetail;
      document.getElementById("alarmValue").textContent = data.alarmText;
      document.getElementById("alarmDetail").textContent = data.alarmDetail;
      document.getElementById("trackingValue").textContent = data.trackingText;
      document.getElementById("trackingDetail").textContent = data.trackingDetail;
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
            color: "#1868ff",
            weight: 1,
            fillColor: "#1868ff",
            fillOpacity: 0.16
          }).addTo(map);
        }

        marker.setLatLng(position);
        ring.setLatLng(position);
        map.setView(position, 16, { animate: true });

        notice.classList.toggle("warning", !data.gpsLocked);
        notice.textContent = data.gpsLocked
          ? "GPS locked. Map is showing the live rescue location."
          : "Showing last known GPS position while waiting for a fresh lock.";
      } else {
        notice.classList.add("warning");
        notice.textContent = "Waiting for GPS lock before showing the rescue location.";
      }
    }

    async function refreshDashboard() {
      try {
        const response = await fetch(`/api/status?ts=${Date.now()}`, { cache: "no-store" });
        const data = await response.json();
        updateBadges(data);
        updateCards(data);
        updateMap(data);
        renderLogs(data.logs || []);
      } catch (error) {
        document.getElementById("activityText").textContent = "Dashboard refresh failed";
      }
    }

    initMap();
    animateTank();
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
    Serial.println("Problem: ESP32 is not receiving GPS data. Check GPS power, GND, TX->GPIO18, RX->GPIO17, and baud rate.");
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

bool sendDangerEmail() {
  if (WiFi.status() != WL_CONNECTED) {
    return false;
  }

  lastEmailAttemptMs = millis();

  if (!gpsLocked || !hasLocation()) {
    emailState = "Waiting for GPS lock";
    return false;
  }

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

  if (!sendSmtpCommand(client, "EHLO smarttank-pro", "250") ||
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

  const String subject = "Emergency Alert - GPS TRACKING AND ALLAT SYSEM";
  const String body = String("Emergency alert from GPS TRACKING AND ALLAT SYSEM.\r\n\r\n") +
                      String("Liquid has been detected by the safety sensor.\r\n") +
                      String("A person may be in danger. Go and secure immediately.\r\n") +
                      String(RESCUE_REQUEST_TEXT) + "\r\n\r\n" +
                      String("Location source: Live GPS lock\r\n") +
                      String("Time: ") + currentTimeLong() + "\r\n" +
                      String("Status: Tank full / danger\r\n") +
                      String("Location link: ") + mapLink() + "\r\n" +
                      String("Coordinates: ") + coordinateText() + "\r\n";

  client.print("From: GPS TRACKING AND ALLAT SYSEM <");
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
  addLog("Emergency email sent with live GPS link");
  emailSentForCurrentAlert = true;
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
        addLog(String("Web fixed IP ready: ") + dashboardUrl());
        Serial.print("Web fixed IP ready: ");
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
      Serial.print("Switching web view to fixed IP: http://");
      Serial.println(fixedWifiIp);
      WiFi.disconnect();
      beginWifi();
      return;
    }

    addLog(String("Web fixed IP ready: ") + dashboardUrl());
    Serial.print("Web fixed IP ready: ");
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

  if (gps.location.isUpdated() && gps.location.isValid()) {
    lastLatitude = gps.location.lat();
    lastLongitude = gps.location.lng();
    lastGpsFixMs = millis();
  }

  gpsLocked = hasLocation() && gps.location.isValid() && gps.location.age() < GPS_FRESH_WINDOW_MS &&
              millis() - lastGpsFixMs < GPS_FRESH_WINDOW_MS;

  if (gpsLocked != lastLoggedGpsLock) {
    lastLoggedGpsLock = gpsLocked;
    if (gpsLocked) {
      addLog(String("GPS lock acquired: ") + coordinateText());
    } else {
      addLog("GPS signal lost");
    }
  }

  if (millis() - lastGpsDebugMs >= GPS_DEBUG_INTERVAL_MS) {
    lastGpsDebugMs = millis();
    printGpsDebug();
  }
}

void updateLiquidState() {
  const bool currentRaw = digitalRead(LIQUID_SENSOR_PIN) == LIQUID_DETECTED_STATE;

  if (currentRaw != rawLiquidState) {
    rawLiquidState = currentRaw;
    lastSensorEdgeMs = millis();
  }

  if (millis() - lastSensorEdgeMs < SENSOR_DEBOUNCE_MS || liquidDetected == rawLiquidState) {
    return;
  }

  liquidDetected = rawLiquidState;

  if (liquidDetected) {
    lastAlertTime = currentTimeLong();
    emailSentForCurrentAlert = false;
    lastEmailAttemptMs = 0;
    emailState = "Sending emergency email...";
    addLog("Liquid detected - alarm active");
  } else {
    emailSentForCurrentAlert = false;
    lastEmailAttemptMs = 0;
    emailState = "Standby";
    addLog("Liquid cleared - system safe");
  }
}

void updateOutputs() {
  drivePin(BUZZER_PIN, liquidDetected, BUZZER_ACTIVE_STATE);
  drivePin(RED_LED_PIN, liquidDetected, LED_ACTIVE_STATE);
  drivePin(GREEN_LED_PIN, !liquidDetected, LED_ACTIVE_STATE);
  drivePin(BLUE_LED_PIN, gpsLocked, LED_ACTIVE_STATE);
}

String buildStatusJson() {
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const String statusText = liquidDetected ? "DANGER" : "SAFE";
  const String statusDetail = liquidDetected
                                  ? "Liquid reached the sensor point. Tank is treated as full."
                                  : "No liquid is touching the sensor point.";
  const String alarmText = liquidDetected ? "BUZZER ON" : "STANDBY";
  const String alarmDetail = liquidDetected
                                 ? "Red LED is active and the buzzer is ringing continuously."
                                 : "Green LED is active. System is waiting for liquid detection.";
  const String trackingText = gpsLocked ? "GPS LOCKED" : (hasLocation() ? "LAST GPS POSITION" : "WAITING FOR GPS");
  const String trackingDetail = gpsLocked
                                    ? String("Live GPS location: ") + coordinateText()
                                    : (hasLocation()
                                           ? String("Using last known GPS location: ") + coordinateText()
                                           : "Connect GPS antenna/module and wait for satellite lock.");
  const String mapSubtitle = gpsLocked
                                 ? String("Live rescue map follows GPS coordinates ") + coordinateText() + "."
                                 : (hasLocation()
                                        ? "Map is showing the last known GPS position until a fresh lock returns."
                                        : "Emergency map will appear after GPS lock.");

  String json = "{";
  json += "\"tankPercent\":";
  json += (liquidDetected ? "100" : "0");
  json += ",\"liquidDetected\":";
  json += (liquidDetected ? "true" : "false");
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

void setupPins() {
  pinMode(LIQUID_SENSOR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);

  rawLiquidState = digitalRead(LIQUID_SENSOR_PIN) == LIQUID_DETECTED_STATE;
  liquidDetected = rawLiquidState;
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
  addLog("GPS serial started");

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatusApi);
  server.on("/favicon.ico", HTTP_GET, []() { server.send(204, "text/plain", ""); });
  server.begin();
  addLog("Web dashboard started");

  Serial.println();
  Serial.println("Connecting to Wi-Fi and preparing fixed web IP...");

  if (liquidDetected) {
    lastAlertTime = currentTimeLong();
    lastEmailAttemptMs = 0;
    emailState = "Sending emergency email...";
    addLog("Booted while liquid alarm was already active");
  }
}

void loop() {
  maintainWifi();
  updateGps();
  updateLiquidState();

  if (liquidDetected && !emailSentForCurrentAlert && WiFi.status() == WL_CONNECTED &&
      (lastEmailAttemptMs == 0 || millis() - lastEmailAttemptMs >= EMAIL_RETRY_MS)) {
    sendDangerEmail();
  }

  updateOutputs();
  server.handleClient();
}
