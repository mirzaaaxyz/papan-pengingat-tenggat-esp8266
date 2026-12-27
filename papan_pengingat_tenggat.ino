#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <LittleFS.h>
#include <time.h>

const char* WIFI_SSID = "nama_wifi";
const char* WIFI_PASS = "pass_wifi";

// Komponen bawaan (on-board) NodeMCU ESP8266 V3
constexpr uint8_t PIN_LED = LED_BUILTIN; // D4 (GPIO2), aktif LOW
constexpr uint8_t PIN_BTN = 0;           // D3 (GPIO0) tombol FLASH

constexpr int MAX_TASKS = 30;
constexpr int MAX_LOGS = 50;
constexpr int WARN_DAYS = 3;
constexpr int WORK_HOUR_START = 9;       // 09.00 WITA
constexpr int WORK_HOUR_END = 12;        // 12.00 WITA

ESP8266WebServer server(80);

struct TaskItem {
  String date; // YYYY-MM-DD
  bool done;
  String title;
};

TaskItem tasks[MAX_TASKS];
int taskCount = 0;

String logs[MAX_LOGS];
int logCount = 0;

String mutedDate = "";
unsigned long btnDownMs = 0;
unsigned long lastTickMs = 0;
bool ledState = false;

String nowWitaStr() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "Sinkronisasi waktu...";
  struct tm t;
  localtime_r(&now, &t);
  char buf[20];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &t);
  return String(buf);
}

String todayWitaStr() {
  time_t now = time(nullptr);
  if (now < 1700000000) return "";
  struct tm t;
  localtime_r(&now, &t);
  char buf[12];
  strftime(buf, sizeof(buf), "%Y-%m-%d", &t);
  return String(buf);
}

int currentHourWita() {
  time_t now = time(nullptr);
  if (now < 1700000000) return -1;
  struct tm t;
  localtime_r(&now, &t);
  return t.tm_hour;
}

long dateToEpochDay(const String& ymd) {
  int y, m, d;
  if (sscanf(ymd.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return 0;
  struct tm t = {};
  t.tm_year = y - 1900;
  t.tm_mon = m - 1;
  t.tm_mday = d;
  t.tm_hour = 12;
  return mktime(&t) / 86400;
}

int daysLeftFromNow(const String& ymd) {
  String today = todayWitaStr();
  if (today == "") return 9999;
  return (int)(dateToEpochDay(ymd) - dateToEpochDay(today));
}

void addLog(const String& msg) {
  String entry = nowWitaStr() + " - " + msg;
  if (logCount < MAX_LOGS) {
    logs[logCount++] = entry;
  } else {
    for (int i = 1; i < MAX_LOGS; i++) logs[i - 1] = logs[i];
    logs[MAX_LOGS - 1] = entry;
  }
  File f = LittleFS.open("/logs.txt", "w");
  if (f) {
    for (int i = 0; i < logCount; i++) f.println(logs[i]);
    f.close();
  }
}

void saveTasks() {
  File f = LittleFS.open("/tasks.txt", "w");
  if (!f) return;
  for (int i = 0; i < taskCount; i++) {
    f.print(tasks[i].date);
    f.print("|");
    f.print(tasks[i].done ? "1" : "0");
    f.print("|");
    f.println(tasks[i].title);
  }
  f.close();
}

void loadStorage() {
  taskCount = 0;
  if (LittleFS.exists("/tasks.txt")) {
    File f = LittleFS.open("/tasks.txt", "r");
    while (f && f.available() && taskCount < MAX_TASKS) {
      String line = f.readStringUntil('\n');
      line.trim();
      int p1 = line.indexOf('|');
      int p2 = line.indexOf('|', p1 + 1);
      if (p1 > 0 && p2 > p1) {
        tasks[taskCount].date = line.substring(0, p1);
        tasks[taskCount].done = line.substring(p1 + 1, p2) == "1";
        tasks[taskCount].title = line.substring(p2 + 1);
        taskCount++;
      }
    }
    if (f) f.close();
  }

  logCount = 0;
  if (LittleFS.exists("/logs.txt")) {
    File f = LittleFS.open("/logs.txt", "r");
    while (f && f.available() && logCount < MAX_LOGS) {
      String line = f.readStringUntil('\n');
      line.trim();
      if (line.length() > 0) logs[logCount++] = line;
    }
    if (f) f.close();
  }
}

int findNearestTaskIndex() {
  int bestIdx = -1;
  long bestDay = 999999999L;
  for (int i = 0; i < taskCount; i++) {
    if (tasks[i].done) continue;
    long d = dateToEpochDay(tasks[i].date);
    if (d < bestDay) {
      bestDay = d;
      bestIdx = i;
    }
  }
  return bestIdx;
}

String htmlEscape(const String& s) {
  String out = s;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  return out;
}

void handleRoot() {
  int idx = findNearestTaskIndex();
  String badgeText = "AMAN";
  String badgeBg = "#dcfce7";
  String badgeFg = "#166534";
  String cardBg = "#f0fdf4";
  String cardBorder = "#86efac";
  String statusDesc = "Tidak ada tenggat tugas aktif saat ini.";
  bool shouldBeep = false;

  if (idx >= 0) {
    int sisa = daysLeftFromNow(tasks[idx].date);
    int hr = currentHourWita();
    bool workHours = (hr >= WORK_HOUR_START && hr < WORK_HOUR_END);
    bool mutedToday = (mutedDate != "" && mutedDate == todayWitaStr());

    String titleEsc = htmlEscape(tasks[idx].title);
    if (sisa <= 0) {
      badgeText = "JATUH TEMPO";
      badgeBg = "#fee2e2";
      badgeFg = "#991b1b";
      cardBg = "#fef2f2";
      cardBorder = "#fca5a5";
      statusDesc = "<b>" + titleEsc + "</b> &mdash; " + tasks[idx].date + " (sisa " + String(sisa) + " hari)";
      if (workHours && !mutedToday) shouldBeep = true;
    } else if (sisa <= WARN_DAYS) {
      badgeText = "MENDEKAT";
      badgeBg = "#fef3c7";
      badgeFg = "#92400e";
      cardBg = "#fffbeb";
      cardBorder = "#fcd34d";
      statusDesc = "<b>" + titleEsc + "</b> &mdash; " + tasks[idx].date + " (sisa " + String(sisa) + " hari)";
    } else {
      badgeText = "TERDEKAT";
      badgeBg = "#e0f2fe";
      badgeFg = "#075985";
      cardBg = "#f0f9ff";
      cardBorder = "#7dd3fc";
      statusDesc = "<b>" + titleEsc + "</b> &mdash; " + tasks[idx].date + " (sisa " + String(sisa) + " hari)";
    }
  }

  String html = "<!doctype html><html lang='id'><head>"
                "<meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>Papan Pengingat Tenggat</title>"
                "<style>"
                ":root{--bg:#f1f5f9;--surface:#ffffff;--text:#0f172a;--muted:#475569;--primary:#0f766e;--primary-hover:#115e59;--border:#cbd5e1}"
                "*{box-sizing:border-box}"
                "body{font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--text);max-width:740px;margin:24px auto;padding:0 16px}"
                ".topbar{background:linear-gradient(135deg,#0f172a,#1e3a5f);color:#fff;padding:18px 20px;border-radius:14px;margin-bottom:16px}"
                ".topbar h1{margin:0 0 6px;font-size:1.3rem}"
                ".meta{font-size:0.88rem;color:#cbd5e1;display:flex;flex-wrap:wrap;gap:12px}"
                ".card{background:" + cardBg + ";border:1px solid " + cardBorder + ";border-radius:14px;padding:16px 18px;margin-bottom:16px}"
                ".card-head{display:flex;align-items:center;justify-content:space-between;gap:10px;margin-bottom:8px}"
                ".badge{background:" + badgeBg + ";color:" + badgeFg + ";padding:4px 10px;border-radius:999px;font-size:0.78rem;font-weight:700;letter-spacing:0.03em}"
                ".panel{background:var(--surface);border:1px solid var(--border);border-radius:14px;padding:16px 18px;margin-bottom:16px}"
                ".form-row{display:flex;flex-wrap:wrap;gap:10px}"
                "input[type=date],input[type=text]{padding:10px 12px;border:1px solid var(--border);border-radius:10px;font-size:0.95rem;background:#fff;color:var(--text)}"
                "input[type=text]{flex:1;min-width:190px}"
                "button,.btn{display:inline-block;padding:10px 14px;border-radius:10px;border:none;font-size:0.9rem;font-weight:600;cursor:pointer;text-decoration:none}"
                ".btn-primary{background:var(--primary);color:#fff}"
                ".btn-primary:hover{background:var(--primary-hover)}"
                ".btn-mute{background:#334155;color:#fff}"
                ".btn-mute:hover{background:#1e293b}"
                ".btn-audio{background:#0284c7;color:#fff}"
                "table{width:100%;border-collapse:collapse;font-size:0.92rem}"
                "th,td{padding:10px;border-bottom:1px solid #e2e8f0;text-align:left}"
                "th{background:#f8fafc;color:var(--muted);font-weight:700}"
                ".pill{padding:3px 8px;border-radius:999px;font-size:0.78rem;font-weight:600}"
                ".pill-ok{background:#dcfce7;color:#166534}"
                ".pill-wait{background:#fef3c7;color:#92400e}"
                ".link-done{color:#0f766e;font-weight:600;text-decoration:none;margin-right:8px}"
                ".link-del{color:#dc2626;font-weight:600;text-decoration:none}"
                "ul{margin:0;padding-left:18px;color:var(--muted);font-size:0.88rem}"
                "li{margin-bottom:6px}"
                "</style></head><body>";

  html += "<div class='topbar'><h1>Papan Pengingat Tenggat Kepala Sekolah</h1>"
          "<div class='meta'><span>WITA: <b id='clock'>" + nowWitaStr() + "</b></span>"
          "<span>IP: " + WiFi.localIP().toString() + "</span>"
          "<span>Jam Aktif: <b>09.00-12.00 WITA</b></span>"
          "<span>Kuota: <b id='quota'>" + String(taskCount) + "/" + String(MAX_TASKS) + "</b></span></div></div>";

  html += "<div class='card' id='status-card'><div class='card-head'><strong>Tampilan Utama</strong>"
          "<span class='badge' id='badge'>" + badgeText + "</span></div>"
          "<div id='status-desc'>" + statusDesc + "</div>"
          "<div style='margin-top:12px;display:flex;flex-wrap:wrap;gap:8px'>"
          "<a class='btn btn-mute' href='/mute'>Hentikan Bunyi Hari Ini (Mute)</a>"
          "<button type='button' class='btn btn-audio' onclick='playBeep()'>Tes Bunyi</button></div></div>";

  html += "<div class='panel'><form class='form-row' action='/add' method='POST'>"
          "<input type='date' name='date' required>"
          "<input type='text' name='title' placeholder='Judul tugas kepala sekolah' required>"
          "<button type='submit' class='btn btn-primary'>Tambah</button></form></div>";

  html += "<div class='panel'><h3 style='margin:0 0 12px;font-size:1.05rem'>Daftar Tenggat</h3>"
          "<div id='tasks-wrap'><table><thead><tr><th>Tanggal</th><th>Tugas</th><th>Status</th><th>Aksi</th></tr></thead><tbody>";

  for (int i = 0; i < taskCount; i++) {
    String pill = tasks[i].done ? "<span class='pill pill-ok'>Selesai</span>" : "<span class='pill pill-wait'>Aktif</span>";
    html += "<tr><td>" + tasks[i].date + "</td><td>" + htmlEscape(tasks[i].title) + "</td><td>" + pill + "</td><td>";
    if (!tasks[i].done) html += "<a class='link-done' href='/done?i=" + String(i) + "'>Selesai</a>";
    html += "<a class='link-del' href='/del?i=" + String(i) + "'>Hapus</a></td></tr>";
  }
  if (taskCount == 0) {
    html += "<tr><td colspan='4' style='color:#64748b'>Belum ada tenggat tersimpan.</td></tr>";
  }
  html += "</tbody></table></div></div>";

  html += "<div class='panel'><h3 style='margin:0 0 10px;font-size:1.05rem'>Catatan Kejadian</h3><ul id='logs-list'>";
  for (int i = logCount - 1; i >= 0; i--) {
    html += "<li>" + htmlEscape(logs[i]) + "</li>";
  }
  html += "</ul></div>";

  html += "<script>"
          "function playBeep(){try{const c=new(window.AudioContext||window.webkitAudioContext)();const o=c.createOscillator();"
          "o.type='sine';o.frequency.value=880;o.connect(c.destination);o.start();setTimeout(()=>o.stop(),300);}catch(e){}}"
          "function isEditing(){const a=document.activeElement;if(!a)return false;const t=a.tagName;"
          "return t==='INPUT'||t==='TEXTAREA'||t==='SELECT';}"
          "setInterval(()=>{"
          "if(isEditing())return;"
          "fetch('/').then(r=>r.text()).then(t=>{"
          "const d=new DOMParser().parseFromString(t,'text/html');"
          "for(const id of['clock','quota','status-card','tasks-wrap','logs-list']){"
          "const n=d.getElementById(id);const o=document.getElementById(id);if(n&&o)o.outerHTML=n.outerHTML;}"
          "}).catch(()=>{});"
          "},15000);";

  if (shouldBeep) {
    html += "setTimeout(playBeep,400);";
  }
  html += "</script></body></html>";

  server.send(200, "text/html; charset=utf-8", html);
}

void handleAdd() {
  if (taskCount < MAX_TASKS && server.hasArg("date") && server.hasArg("title")) {
    String title = server.arg("title");
    title.replace("|", "/");
    tasks[taskCount++] = {server.arg("date"), false, title};
    saveTasks();
    addLog("Tambah: " + title + " (" + server.arg("date") + ")");
  }
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleDone() {
  int i = server.arg("i").toInt();
  if (i >= 0 && i < taskCount) {
    tasks[i].done = true;
    saveTasks();
    addLog("Selesai: " + tasks[i].title);
  }
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleDel() {
  int i = server.arg("i").toInt();
  if (i >= 0 && i < taskCount) {
    String title = tasks[i].title;
    for (int j = i; j < taskCount - 1; j++) tasks[j] = tasks[j + 1];
    taskCount--;
    saveTasks();
    addLog("Hapus: " + title);
  }
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleMute() {
  mutedDate = todayWitaStr();
  addLog("Mute pengingat hingga besok");
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BTN, INPUT_PULLUP);
  digitalWrite(PIN_LED, HIGH);

  LittleFS.begin();
  loadStorage();

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Menghubungkan WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nTerhubung! Buka IP: " + WiFi.localIP().toString());

  configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");

  server.on("/", handleRoot);
  server.on("/add", HTTP_POST, handleAdd);
  server.on("/done", handleDone);
  server.on("/del", handleDel);
  server.on("/mute", handleMute);
  server.begin();

  addLog("Boot OK IP " + WiFi.localIP().toString());
}

void loop() {
  server.handleClient();

  if (digitalRead(PIN_BTN) == LOW) {
    if (btnDownMs == 0) btnDownMs = millis();
  } else if (btnDownMs > 0) {
    if (millis() - btnDownMs >= 100) {
      mutedDate = todayWitaStr();
      addLog("Tombol FLASH ditekan: Mute hingga besok");
      Serial.println("Tombol FLASH ditekan -> Mute!");
    }
    btnDownMs = 0;
  }

  unsigned long nowMs = millis();
  if (nowMs - lastTickMs < 500) return;
  lastTickMs = nowMs;

  int idx = findNearestTaskIndex();
  if (idx < 0) {
    digitalWrite(PIN_LED, HIGH);
    return;
  }

  int sisa = daysLeftFromNow(tasks[idx].date);
  int hr = currentHourWita();
  bool workHours = (hr >= WORK_HOUR_START && hr < WORK_HOUR_END);
  bool mutedToday = (mutedDate != "" && mutedDate == todayWitaStr());

  if (sisa <= 0) {
    if (workHours && !mutedToday) {
      ledState = !ledState;
      digitalWrite(PIN_LED, ledState ? LOW : HIGH);
    } else {
      digitalWrite(PIN_LED, HIGH);
    }
  } else if (sisa <= WARN_DAYS) {
    digitalWrite(PIN_LED, LOW);
  } else {
    digitalWrite(PIN_LED, HIGH);
  }
}
