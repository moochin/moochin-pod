// Pod Hub firmware: wiring only. See src/ui/DialUi.* for the on-Dial UI,
// src/engine for drills, src/pods for the pod drivers.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>

#include "board/Board.h"
#include "engine/DrillEngine.h"
#include "engine/BeepTest.h"
#include "engine/Drills.h"
#include "pods/BlazePodDriver.h"
#include "pods/MockPodDriver.h"
#include "settings/Settings.h"
#include "storage/PersonalBests.h"
#include "storage/Players.h"
#include "storage/Results.h"
#include "ui/DialUi.h"
#include "web/PhoneServer.h"

static const char* TAG = "hub";

// Each pod's identity colour, flashed when it (re)connects (pod 1 = red, ...).
static const Rgb kPodColours[6] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255},
                                   {255, 180, 0}, {200, 0, 255}, {0, 220, 255}};
static const char* kPodHex[6] = {"#ff3b30", "#34c759", "#0a84ff", "#ffb400", "#c800ff", "#00dcff"};

static Board board;
static Settings settings;
static BlazePodDriver blePods;
static MockPodDriver mockPods(esp_random());
static PodDriver* pods = &blePods;  // chosen in setup()
static DrillEngine* engine = nullptr;
static DialUi* ui = nullptr;
static PhoneServer phone;

static PodStatus lastStatus[6];
static uint32_t identOffAt[6];

static bool usingBle() { return pods == &blePods; }
static void applySetting(const char* key, int value);
static void factoryReset();

// ------------------------------------------------------------------ status JSON
// Milestone 2 status page; replaced by the full phone UI in milestone 4.

static void buildStatus(String& out) {
  char buf[200];
  snprintf(buf, sizeof(buf),
           "{\"up\":%lu,\"heap\":%u,\"minHeap\":%u,\"largest\":%u,\"allConnMs\":%lu,\"phones\":%u,"
           "\"soak\":{\"on\":false,\"lit\":0,\"hit\":0,\"miss\":0},\"pods\":[",
           (unsigned long)millis(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
           (unsigned long)(usingBle() ? blePods.allConnectedAfterMs() : 0), phone.clients());
  out += buf;
  for (uint8_t i = 0; i < pods->maxPods(); i++) {
    BlazePodDriver::PodStats st{};
    if (usingBle()) st = blePods.stats(i);
    const PodStatus s = pods->status(i);
    const char* name = s == PodStatus::Connected       ? "connected"
                       : s == PodStatus::Connecting    ? "connecting"
                       : s == PodStatus::Lost          ? "reconnecting"
                       : s == PodStatus::NotResponding ? "not responding"
                                                       : "searching";
    snprintf(buf, sizeof(buf),
             "%s{\"n\":%u,\"st\":\"%s\",\"c\":\"%s\",\"rssi\":%d,\"bat\":%d,\"connects\":%u,\"drops\":%u,"
             "\"gap\":%lu,\"worst\":%lu}",
             i ? "," : "", i + 1, name, kPodHex[i % 6], st.rssi, pods->battery(i), st.connects, st.drops,
             (unsigned long)st.lastGapMs, (unsigned long)st.longestGapMs);
    out += buf;
  }
  out += "]}";
}

// ------------------------------------------------------------------ phone page

// Territory: both teams' points and steals.
static void addTeams(JsonObject o) {
  o["red"] = engine->teamPoints(0);
  o["blue"] = engine->teamPoints(1);
  o["redSteals"] = engine->steals(0);
  o["blueSteals"] = engine->steals(1);
}

// Feet then hit: each shoulder's hits and average, and the footwork.
static void addTackle(JsonObject o) {
  const DrillResult& r = engine->result();
  o["leftHits"] = r.podHits[0];
  o["rightHits"] = r.podHits[1];
  o["leftMs"] = r.podAverageMs(0);
  o["rightMs"] = r.podAverageMs(1);
  o["feetMs"] = r.feetAverageMs();
}

// Everything the phone page shows, sent over the WebSocket.
static void buildState(String& out) {
  const uint32_t now = millis();
  JsonDocument doc;
  doc["t"] = "state";
  const DrillPhase ph = engine->phase();
  doc["phase"] = ph == DrillPhase::Countdown ? "countdown"
                 : ph == DrillPhase::Running ? "running"
                 : ph == DrillPhase::Finished ? "finished"
                                              : "idle";
  doc["countdown"] = engine->countdown();
  doc["drill"] = ui->selectedDrill();
  JsonArray dl = doc["drills"].to<JsonArray>();
  for (uint8_t i = 0; i < drills::kCount; i++) {
    JsonObject d = dl.add<JsonObject>();
    d["name"] = drills::byIndex(i, 0).name;
    d["desc"] = drills::description(i);
    const DrillConfig cfg = drills::byIndex(i, 0);
    d["minPods"] = cfg.minPods;
    d["metric"] = cfg.mode == RoundMode::BeepTest    ? "beep"
                  : cfg.mode == RoundMode::Territory ? "territory"
                  : cfg.mode == RoundMode::LastPod   ? "lasted"
                  : cfg.mode == RoundMode::Tackle    ? "tackle"
                  : cfg.pb == PbMetric::MostHits ? "hits" : "avg";
    d["decoys"] = drills::hasDecoys(cfg);
  }
  doc["leftMask"] = ui->leftMask();
  doc["beepTaps"] = settings.beepTaps;
  const bool territory = ui->selectedDrill() == drills::kTerritoryIndex;  // has its own lengths
  doc["seconds"] = territory ? settings.territorySeconds : settings.drillSeconds;
  JsonArray so = doc["secondsOptions"].to<JsonArray>();
  if (territory)
    for (uint8_t s : Settings::kTerritorySecondsOptions) so.add(s);
  else
    for (uint8_t s : Settings::kDrillSecondsOptions) so.add(s);
  doc["player"] = settings.player;
  JsonArray pl = doc["players"].to<JsonArray>();
  char name[players::kNameLen];
  for (uint8_t i = 0; i < Settings::kPlayers; i++) {
    players::name(i, name, sizeof(name));
    pl.add(name);
  }
  JsonArray pa = doc["pods"].to<JsonArray>();
  for (uint8_t i = 0; i < pods->maxPods(); i++) {
    JsonObject p = pa.add<JsonObject>();
    p["n"] = i + 1;
    p["st"] = pods->status(i) == PodStatus::Connected ? "connected" : "searching";
    p["c"] = kPodHex[i % 6];
  }
  doc["demo"] = settings.demoPods;
  doc["version"] = PODHUB_VERSION;
  JsonObject set = doc["settings"].to<JsonObject>();
  set["sound"] = settings.sound;
  set["bright"] = settings.brightness;
  set["autoOff"] = settings.autoOffMin;
  JsonArray ao = set["autoOffOptions"].to<JsonArray>();
  for (uint8_t m : Settings::kAutoOffOptions) ao.add(m);
  set["pods"] = settings.expectedPods;
  set["demo"] = settings.demoPods;
  const DrillResult& r = engine->result();
  if (ph == DrillPhase::Countdown || ph == DrillPhase::Running) {
    JsonObject run = doc["run"].to<JsonObject>();
    run["hits"] = r.hits;
    run["misses"] = r.misses;
    run["mistakes"] = r.mistakes;
    run["lastMs"] = engine->lastHitMs();
    run["avgMs"] = r.averageMs();
    run["remainingMs"] = engine->remainingMs(now);
    run["durationMs"] = engine->config().durationMs;
    run["lit"] = engine->litPod();
    if (engine->isBeepTest()) {
      run["beep"] = true;
      run["taps"] = engine->config().beepTaps;
      run["level"] = engine->beepLevel();
      run["shuttle"] = engine->beepShuttle();
      run["shuttles"] = beeptest::shuttlesInLevel(engine->beepLevel());
      run["kmh10"] = beeptest::speedTenths(engine->beepLevel());
      run["shuttleLeftMs"] = engine->shuttleRemainingMs(now);
      run["shuttleMs"] = engine->shuttleDurationMs();
      run["reached"] = engine->shuttleReached();
      run["metres"] = engine->beepRun() * beeptest::kShuttleMetres;
    } else if (engine->isTerritory()) {
      run["game"] = "territory";
      addTeams(run);
      run["redPods"] = engine->redMask();
      run["inPlay"] = engine->gameMask();
    } else if (engine->isLastPod()) {
      run["game"] = "lastpod";
      run["elapsedMs"] = engine->elapsedMs(now);
      run["podsLeft"] = engine->podsLeft();
      run["inPlay"] = engine->gameMask();
      run["callLeftMs"] = engine->callRemainingMs(now);
      run["limitMs"] = engine->callLimitMs();
    } else if (engine->isTackle()) {
      static const char* const kSteps[] = {"ready", "set", "feet", "call", "hit"};
      run["game"] = "tackle";
      addTackle(run);
      run["step"] = kSteps[(uint8_t)engine->tackleStep()];
      run["side"] = engine->tackleSide();
      run["startPod"] = engine->startPod() + 1;
      run["reps"] = engine->config().reps;
    }
  } else if (ph == DrillPhase::Finished) {
    JsonObject res = doc["result"].to<JsonObject>();
    res["hits"] = r.hits;
    res["misses"] = r.misses;
    res["mistakes"] = r.mistakes;
    res["avgMs"] = r.averageMs();
    res["bestMs"] = r.bestMs;
    res["worstMs"] = r.worstMs;
    res["aborted"] = r.aborted;
    res["pb"] = ui->lastResultWasPb();
    if (engine->isBeepTest()) {
      const beeptest::Score sc = beeptest::scoreFor(r.hits);
      res["beep"] = true;
      res["taps"] = engine->config().beepTaps;
      res["level"] = sc.level;
      res["shuttle"] = sc.shuttle;
      res["metres"] = r.hits * beeptest::kShuttleMetres;
    } else if (engine->isTerritory()) {
      res["game"] = "territory";
      addTeams(res);
    } else if (engine->isLastPod()) {
      res["game"] = "lastpod";
      res["lastedMs"] = r.durationMs;
    } else if (engine->isTackle()) {
      res["game"] = "tackle";
      addTackle(res);
    }
    JsonArray rp = res["pods"].to<JsonArray>();
    for (uint8_t i = 0; i < pods->maxPods() && i < DrillResult::kMaxPods; i++) {
      JsonObject p = rp.add<JsonObject>();
      p["hits"] = r.podHits[i];
      p["misses"] = r.podMisses[i];
      p["mistakes"] = r.podMistakes[i];
      p["avgMs"] = r.podAverageMs(i);
      p["bestMs"] = r.podBestMs[i];
    }
  }
  serializeJson(doc, out);
}

static void flashPod(uint8_t i, uint32_t now) {
  if (i >= pods->maxPods() || i >= 6 || ui->podsInUse()) return;
  if (pods->setColour(i, kPodColours[i])) identOffAt[i] = now + 1500;
}

// The phone's clock sets the Dial's RTC (used to timestamp sessions).
static void setClockFromPhone(const uint16_t t[6]) {
  if (t[0] < 2024 || t[1] < 1 || t[1] > 12 || t[2] < 1 || t[2] > 31) return;
  m5::rtc_datetime_t dt;
  dt.date.year = t[0];
  dt.date.month = t[1];
  dt.date.date = t[2];
  dt.time.hours = t[3];
  dt.time.minutes = t[4];
  dt.time.seconds = t[5];
  M5.Rtc.setDateTime(dt);
  ESP_LOGI(TAG, "clock set from phone: %04u-%02u-%02u %02u:%02u:%02u", t[0], t[1], t[2], t[3], t[4], t[5]);
}

static void handlePhoneCommands(uint32_t now) {
  WebCmd c;
  bool changed = false;
  while (phone.pollCommand(c)) {
    changed = true;
    ui->noteActivity(now);
    switch (c.type) {
      case WebCmd::Hello: setClockFromPhone(c.time); break;
      case WebCmd::Start: ui->startSelected(now, c.value); break;
      case WebCmd::Stop: ui->stopDrill(now); break;
      case WebCmd::Done: ui->closeResults(); break;
      case WebCmd::Repeat: ui->startSelected(now, settings.beepTaps ? 1 : 0); break;
      case WebCmd::Drill: if (c.value >= 0) ui->selectDrill((uint8_t)c.value); break;
      case WebCmd::Seconds: if (c.value > 0) ui->setDrillSeconds((uint8_t)c.value); break;
      case WebCmd::Player: if (c.value >= 0) ui->selectPlayer((uint8_t)c.value); break;
      case WebCmd::Flash: if (c.value >= 0) flashPod((uint8_t)c.value, now); break;
      case WebCmd::Groups: ui->startGroupSetup(); break;
      case WebCmd::Set: applySetting(c.text, c.value); break;
      case WebCmd::Rescan: pods->rescan(); break;
      case WebCmd::EraseHistory:
        if (!ui->drillActive()) {
          results::eraseAll();
          pb::clearAll();
        }
        break;
      case WebCmd::FactoryReset:
        if (!ui->drillActive()) factoryReset();
        break;
      case WebCmd::Rename:
        if (c.value >= 0 && c.value < Settings::kPlayers) {
          players::rename((uint8_t)c.value, c.text);
          ESP_LOGI(TAG, "player %d renamed to '%s'", c.value + 1, c.text);
          if (c.value == settings.player) ui->reloadPlayerName();
        }
        break;
    }
  }
  // Push state: right away after a command or a new page, fast while a
  // drill runs, otherwise every second.
  static uint32_t lastPush = 0;
  static DrillPhase lastPhase = DrillPhase::Idle;
  static uint16_t lastHits = 0, lastMisses = 0;
  if (phone.pageClients() == 0) {
    phone.takeNewClient();
    return;
  }
  const DrillPhase ph = engine->phase();
  const bool active = ph == DrillPhase::Countdown || ph == DrillPhase::Running;
  const DrillResult& r = engine->result();
  static uint16_t lastRun = 0;
  static bool lastReached = false;
  static uint16_t lastShots = 0;
  static int8_t lastCalled = -1;
  const int8_t called = engine->isLastPod() || engine->isTackle() ? engine->litPod() : -1;
  const bool eventChange = ph != lastPhase || r.hits != lastHits || r.misses != lastMisses ||
                           engine->beepRun() != lastRun || engine->shuttleReached() != lastReached ||
                           r.shotCount != lastShots || called != lastCalled ||
                           (ph == DrillPhase::Countdown && now - lastPush > 300);
  lastRun = engine->beepRun();
  lastReached = engine->shuttleReached();
  lastShots = r.shotCount;
  lastCalled = called;
  if (phone.takeNewClient() || changed || eventChange || now - lastPush > (active ? 1000u : 2000u)) {
    lastPush = now;
    lastPhase = ph;
    lastHits = r.hits;
    lastMisses = r.misses;
    String json;
    json.reserve(1200);
    buildState(json);
    phone.broadcast(json);
  }
}

// Lights off, then restart (after changing pods/demo, an update or a reset).
static void restartHub(const char* why) {
  ESP_LOGI(TAG, "restarting: %s", why);
  for (uint8_t i = 0; i < pods->maxPods(); i++) pods->setColour(i, {0, 0, 0});
  delay(300);
  ESP.restart();
}

// Everything back to how it came: settings, pods, players, PBs, history.
static void factoryReset() {
  ESP_LOGW(TAG, "factory reset");
  for (const char* ns : {"settings", "pods", "players", "pb"}) {
    Preferences p;
    if (p.begin(ns, false)) {
      p.clear();
      p.end();
    }
  }
  results::format();
  restartHub("factory reset");
}

// A setting changed on the phone. Some need a restart to take effect.
static void applySetting(const char* key, int value) {
  bool restart = false;
  if (!strcmp(key, "sound")) {
    settings.sound = value != 0;
  } else if (!strcmp(key, "bright") && value >= 0 && value <= 3) {
    settings.brightness = (uint8_t)value;
  } else if (!strcmp(key, "autoOff")) {
    for (uint8_t m : Settings::kAutoOffOptions)
      if (m == value) settings.autoOffMin = m;
  } else if (!strcmp(key, "pods") && value >= 1 && value <= 6 && value != settings.expectedPods) {
    settings.expectedPods = (uint8_t)value;
    restart = true;
  } else if (!strcmp(key, "demo") && (value != 0) != settings.demoPods) {
    settings.demoPods = value != 0;
    restart = true;
  } else {
    return;
  }
  settings.save();
  ESP_LOGI(TAG, "setting %s = %d from phone", key, value);
  if (restart) restartHub("pod setting changed");
  ui->applySettings();
}

// A drill ended: append it to the history, stamped with the Dial's clock.
static void saveSession(const DrillConfig& cfg, const DrillResult& r, bool pb) {
  results::SessionInfo info{};
  const m5::rtc_datetime_t dt = M5.Rtc.getDateTime();
  if (dt.date.year >= 2024) {  // the clock is set once a phone has connected
    info.when.year = dt.date.year;
    info.when.month = dt.date.month;
    info.when.day = dt.date.date;
    info.when.hour = dt.time.hours;
    info.when.minute = dt.time.minutes;
  }
  char name[players::kNameLen];
  players::name(settings.player, name, sizeof(name));
  info.player = settings.player;
  info.playerName = name;
  info.drillIndex = ui->selectedDrill();
  info.seconds = engine->isGame() || engine->isTackle() ? (uint8_t)(cfg.durationMs / 1000) : settings.drillSeconds;
  info.pb = pb;
  info.demo = settings.demoPods;
  if (!results::save(info, cfg, r)) ESP_LOGW(TAG, "session not saved");
}

static void setPhoneMode(bool on) {
  settings.phoneMode = on;
  if (on)
    phone.start(buildStatus);
  else
    phone.stop();
}

static void logStatus() {
  ESP_LOGI(TAG, "[%lus] heap free=%u min=%u largest=%u | pods %u/%u | phones %u", (unsigned long)(millis() / 1000),
           (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), pods->connectedCount(), pods->maxPods(),
           phone.clients());
}

// ------------------------------------------------------------------ main

void setup() {
  board.begin();
  delay(300);  // let USB serial enumerate so the first lines aren't lost
  settings.load();
  results::begin();
  ESP_LOGI(TAG, "Pod Hub starting. %s pods, expecting %u, phone mode %s", settings.demoPods ? "DEMO" : "real",
           settings.expectedPods, settings.phoneMode ? "on" : "off");

  pods = settings.demoPods ? static_cast<PodDriver*>(&mockPods) : static_cast<PodDriver*>(&blePods);
  mockPods.tick(millis());
  pods->begin(settings.expectedPods);
  for (auto& s : lastStatus) s = PodStatus::Empty;

  engine = new DrillEngine(*pods, esp_random());
  DialUi::Hooks hooks;
  hooks.setPhoneMode = setPhoneMode;
  hooks.phoneOn = [] { return phone.running(); };
  hooks.phoneClients = [] { return phone.clients(); };  // Wi-Fi joined counts as "in use"
  hooks.restart = [] { ESP.restart(); };
  hooks.devicesHeard = [] { return usingBle() ? blePods.devicesHeard() : (uint16_t)0; };
  hooks.sessionFinished = saveSession;
  ui = new DialUi(board, *pods, *engine, settings, hooks);
  ui->begin();

  if (settings.phoneMode) phone.start(buildStatus);
  logStatus();
}

void loop() {
  board.update();
  phone.loop();
  const uint32_t now = millis();

  mockPods.setRetap(engine->isGame() && ui->drillActive());
  mockPods.setMissPercent(engine->isTackle() ? 0 : 10);  // it waits for each tap
  pods->tick(now);
  PodTap tap;
  while (pods->pollTap(tap)) {
    engine->onTap(tap, now);
    ui->onTap(tap);
  }
  engine->tick(now);

  // A pod (re)connected while no drill is running: flash its number colour
  // so you know which is which. During a drill this would confuse the player.
  for (uint8_t i = 0; i < pods->maxPods() && i < 6; i++) {
    const PodStatus st = pods->status(i);
    if (st == lastStatus[i]) continue;
    lastStatus[i] = st;
    if (st == PodStatus::Connected && !ui->podsInUse()) {
      pods->setColour(i, kPodColours[i]);
      identOffAt[i] = now + 1500;
      board.beep(1800, 60);
    }
  }
  for (uint8_t i = 0; i < pods->maxPods() && i < 6; i++) {
    if (identOffAt[i] && (int32_t)(now - identOffAt[i]) >= 0) {
      identOffAt[i] = 0;
      if (engine->litPod() != (int8_t)i) pods->setColour(i, {0, 0, 0});
    }
  }

  handlePhoneCommands(now);

  // Firmware update over Wi-Fi: show progress, restart once it's written.
  phone.setUpdateAllowed(!ui->drillActive());
  const int8_t updatePct = phone.updateProgress();
  static uint32_t updatedAt = 0;
  if (updatePct >= 0) {
    ui->showUpdate(updatePct);
    if (phone.updateSucceeded()) {
      if (!updatedAt) updatedAt = now;
      if (now - updatedAt > 1500) restartHub("firmware updated");  // let the phone get its reply first
    }
  } else {
    ui->loop(now);
  }

  static uint32_t lastLog = 0;
  if (now - lastLog > 30000) {
    lastLog = now;
    logStatus();
  }
  delay(2);  // yield; drill timing uses pod-measured ms, not this loop
}
