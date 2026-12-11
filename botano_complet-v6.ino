/*
 * Botano - Piano Plante Interactif & Lumineux (ESP32-WROOM-32)
 * Version : COMPLÈTE v7 (Avec Audio, Portail Captif, OTA GitHub, Support AgentMail, Onglets & Recherche Internet)
 * Compatible ESP32 Arduino Core 3.x (ledcAttach / ledcWriteTone)
 *
 * Brochage Matériel :
 * - Haut-parleur (+) -> 5V/VIN
 * - Haut-parleur (-) -> Collecteur NPN 2N2222 (Base -> Résistance 1k -> GPIO 25)
 * - DEL RGB (Cathode commune) : R -> GPIO 16, G -> GPIO 17, B -> GPIO 18 (résistances 220 Ohm)
 * - Bouton ON/OFF : GPIO 19 (Mode INPUT_PULLUP vers GND)
 * - Capteurs Végétaux : Feuille 1 -> GPIO 4 (T0), Feuille 2 -> GPIO 13 (T4),
 *                       Feuille 3 -> GPIO 14 (T6), Feuille 4 -> GPIO 27 (T7)
 */

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <HTTPUpdate.h>

#define CURRENT_VERSION "1.3.7"

// --- Broches Matérielles ---
#define AUDIO_PIN 25
#define PIN_R 16
#define PIN_G 17
#define PIN_B 18
#define BTN_PIN 19

const int touchPins[4] = {4, 13, 14, 27};

// --- Configuration PWM ---
#define AUDIO_RES 8
#define LED_FREQ 5000
#define LED_RES 8

struct NoteDef {
  const char* name;
  int freq;
};

const NoteDef availableNotes[] = {
  {"Do4", 262},
  {"Ré4", 294},
  {"Mi4", 330},
  {"Fa4", 349},
  {"Sol4", 392},
  {"La4", 440},
  {"Si4", 494},
  {"Do5", 523}
};
const int NUM_NOTES = 8;

#define MAX_CUSTOM_SONGS 16

struct SavedSong {
  String title;
  String notesSpec;
  uint32_t color;
};

SavedSong customRepertoire[MAX_CUSTOM_SONGS];
int customSongCount = 0;

bool builtinSongEnabled[4] = {true, true, true, true};

Preferences prefs;
WebServer server(80);
DNSServer dnsServer;

bool systemActive = true;
bool isConfigured = false;
int leafNoteIdx[4] = {0, 1, 2, 4};
int sensitivityPct = 78;
uint32_t ledColors[4] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00};

float baseline[4] = {0, 0, 0, 0};
int activeLeaf = -1;

// --- Config Wi-Fi, OTA & Support ---
bool updateAvailable = false;
String newVersionStr = "";
String updateStatusMessage = "";
String savedSSID = "";
String savedPass = "";
const String githubRepo = "gnof-the-shark/botano";
const String agentMailInbox = "botano-gnof@agentmail.to";
String agentMailApiKey = "am_us_7f1c0fe57726282f470a9f13065f130671f3573da867d55a4a8b21fbf9cc9c6a";
const String destinationEmail = "christophewhite14@gmail.com";

// --- Historique des Messages de Support ---
String lastUserMessage = "";
String lastCreatorReply = "Aucune réponse pour le moment.";
String lastReplyMessageId = "";
String supportStatusMsg = "";
String repertoireStatusMsg = "";

unsigned long lastReplyCheckTime = 0;
const unsigned long REPLY_CHECK_INTERVAL = 30000; // 30 secondes

bool ensureWiFiConnected(unsigned long timeoutMs = 10000) {
  if (savedSSID.length() == 0) {
    Serial.println("[Wi-Fi] Aucun SSID enregistré.");
    return false;
  }

  WiFi.mode(WIFI_AP_STA);
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }

  Serial.print("[Wi-Fi] Connexion à ");
  Serial.println(savedSSID);
  WiFi.begin(savedSSID.c_str(), savedPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[Wi-Fi] Connecté ! IP : ");
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println("[Wi-Fi] Échec de connexion.");
  return false;
}

void setRGB(uint8_t r, uint8_t g, uint8_t b) {
  if (!systemActive) {
    ledcWrite(PIN_R, 0);
    ledcWrite(PIN_G, 0);
    ledcWrite(PIN_B, 0);
    return;
  }
  ledcWrite(PIN_R, r);
  ledcWrite(PIN_G, g);
  ledcWrite(PIN_B, b);
}

void setRGBHex(uint32_t hex) {
  setRGB((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF);
}

void playTone(int freq, int durationMs = 0) {
  if (!systemActive || freq <= 0) {
    ledcWriteTone(AUDIO_PIN, 0);
    return;
  }
  ledcWriteTone(AUDIO_PIN, freq);
  if (durationMs > 0) {
    delay(durationMs);
    ledcWriteTone(AUDIO_PIN, 0);
  }
}

int noteNameToFreq(String name) {
  name.trim();
  for (int i = 0; i < NUM_NOTES; i++) {
    if (name.equalsIgnoreCase(availableNotes[i].name)) {
      return availableNotes[i].freq;
    }
  }
  if (name.equalsIgnoreCase("Re4")) return 294;
  int directFreq = name.toInt();
  if (directFreq >= 80 && directFreq <= 2500) return directFreq;
  return 0;
}

void playNoteSequence(const String& notesSpec, uint32_t baseColor = 0x76FF03) {
  if (!systemActive || notesSpec.length() == 0) return;

  int start = 0;
  int stepIndex = 0;
  while (start < (int)notesSpec.length()) {
    if (!systemActive) break;
    int commaIdx = notesSpec.indexOf(',', start);
    String token = (commaIdx == -1) ? notesSpec.substring(start) : notesSpec.substring(start, commaIdx);
    token.trim();

    if (token.length() > 0) {
      int colonIdx = token.indexOf(':');
      String notePart = (colonIdx == -1) ? token : token.substring(0, colonIdx);
      int dur = (colonIdx == -1) ? 240 : token.substring(colonIdx + 1).toInt();
      if (dur < 50) dur = 240;
      if (dur > 2000) dur = 2000;

      int freq = noteNameToFreq(notePart);
      uint32_t stepColor = (stepIndex % 2 == 0) ? baseColor : ledColors[stepIndex % 4];
      setRGBHex(stepColor);
      playTone(freq, dur);
      setRGB(0, 0, 0);
      delay(35);
      stepIndex++;
    }

    if (commaIdx == -1) break;
    start = commaIdx + 1;
  }
  ledcWriteTone(AUDIO_PIN, 0);
  setRGB(0, 0, 0);
}

void playStartupFanfare() {
  int notes[] = {392, 523, 392, 523, 659, 784};
  int durs[]  = {120, 120, 120, 120, 180, 350};
  uint32_t cols[] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0x00FFFF, 0xFF00FF};

  for (int i = 0; i < 6; i++) {
    setRGBHex(cols[i]);
    playTone(notes[i], durs[i]);
    setRGB(0, 0, 0);
    delay(40);
  }
}

void playSong(int songId) {
  if (!systemActive) return;

  if (songId == 1) {
    int notes[] = {262, 330, 392, 523, 392, 330, 294, 349, 440, 392};
    int durs[]  = {180, 180, 180, 300, 180, 180, 180, 180, 250, 400};
    for (int i = 0; i < 10; i++) {
      setRGBHex(ledColors[i % 4]);
      playTone(notes[i], durs[i]);
      delay(40);
    }
  } else if (songId == 2) {
    int notes[] = {262, 349, 349, 349, 392, 349, 349, 392, 440, 392, 349};
    int durs[]  = {300, 300, 300, 300, 300, 450, 150, 300, 300, 300, 500};
    for (int i = 0; i < 11; i++) {
      setRGBHex(0xFF0000);
      playTone(notes[i], durs[i]);
      setRGBHex(0x00FF00);
      delay(50);
    }
  } else if (songId == 3) {
    int notes[] = {330, 330, 330, 330, 330, 330, 330, 392, 262, 294, 330};
    int durs[]  = {200, 200, 400, 200, 200, 400, 200, 200, 300, 150, 600};
    for (int i = 0; i < 11; i++) {
      setRGBHex(0x00FFFF);
      playTone(notes[i], durs[i]);
      setRGBHex(0xFFFFFF);
      delay(50);
    }
  } else if (songId == 4) {
    // Mon beau sapin
    int notes[] = {262, 349, 349, 349, 392, 440, 440, 440, 440, 392, 440, 466, 330, 392, 349};
    int durs[]  = {250, 250, 150, 450, 250, 250, 150, 450, 200, 200, 200, 400, 350, 350, 600};
    for (int i = 0; i < 15; i++) {
      setRGBHex(i % 2 == 0 ? 0x00FF00 : 0xFFAA00);
      playTone(notes[i], durs[i]);
      delay(45);
    }
  }
  setRGB(0, 0, 0);
}

void calibrateLeaves() {
  for (int i = 0; i < 4; i++) {
    long sum = 0;
    for (int s = 0; s < 20; s++) {
      sum += touchRead(touchPins[i]);
      delay(5);
    }
    baseline[i] = sum / 20.0;
  }
}

void loadSettings() {
  prefs.begin("botano", true);
  isConfigured = prefs.getBool("configured", false);
  sensitivityPct = prefs.getInt("sens", 78);
  savedSSID = prefs.getString("ssid", "");
  savedPass = prefs.getString("pass", "");
  String savedAmKey = prefs.getString("am_key", "");
  if (savedAmKey.length() > 0) agentMailApiKey = savedAmKey;
  lastUserMessage = prefs.getString("last_msg", "");
  lastCreatorReply = prefs.getString("last_reply", "Aucune réponse pour le moment.");
  lastReplyMessageId = prefs.getString("last_reply_id", "");
  for (int i = 0; i < 4; i++) {
    leafNoteIdx[i] = prefs.getInt(("note" + String(i)).c_str(), leafNoteIdx[i]);
    ledColors[i] = prefs.getUInt(("col" + String(i)).c_str(), ledColors[i]);
  }
  builtinSongEnabled[0] = prefs.getBool("bs_0", true);
  builtinSongEnabled[1] = prefs.getBool("bs_1", true);
  builtinSongEnabled[2] = prefs.getBool("bs_2", true);
  builtinSongEnabled[3] = prefs.getBool("bs_3", true);

  customSongCount = prefs.getInt("cs_cnt", 0);
  if (customSongCount < 0) customSongCount = 0;
  if (customSongCount > MAX_CUSTOM_SONGS) customSongCount = MAX_CUSTOM_SONGS;
  for (int i = 0; i < customSongCount; i++) {
    customRepertoire[i].title = prefs.getString(("cs_t" + String(i)).c_str(), "");
    customRepertoire[i].notesSpec = prefs.getString(("cs_n" + String(i)).c_str(), "");
    customRepertoire[i].color = prefs.getUInt(("cs_c" + String(i)).c_str(), 0x76FF03);
  }
  prefs.end();
}

void saveSettings() {
  prefs.begin("botano", false);
  prefs.putBool("configured", true);
  prefs.putInt("sens", sensitivityPct);
  prefs.putString("ssid", savedSSID);
  prefs.putString("pass", savedPass);
  prefs.putString("am_key", agentMailApiKey);
  prefs.putString("last_msg", lastUserMessage);
  prefs.putString("last_reply", lastCreatorReply);
  prefs.putString("last_reply_id", lastReplyMessageId);
  for (int i = 0; i < 4; i++) {
    prefs.putInt(("note" + String(i)).c_str(), leafNoteIdx[i]);
    prefs.putUInt(("col" + String(i)).c_str(), ledColors[i]);
  }
  prefs.putBool("bs_0", builtinSongEnabled[0]);
  prefs.putBool("bs_1", builtinSongEnabled[1]);
  prefs.putBool("bs_2", builtinSongEnabled[2]);
  prefs.putBool("bs_3", builtinSongEnabled[3]);

  prefs.putInt("cs_cnt", customSongCount);
  for (int i = 0; i < customSongCount; i++) {
    prefs.putString(("cs_t" + String(i)).c_str(), customRepertoire[i].title);
    prefs.putString(("cs_n" + String(i)).c_str(), customRepertoire[i].notesSpec);
    prefs.putUInt(("cs_c" + String(i)).c_str(), customRepertoire[i].color);
  }
  prefs.end();
  isConfigured = true;
}

void addSongToRepertoire(String title, String notesSpec, uint32_t color) {
  title.trim();
  notesSpec.trim();
  if (title.length() == 0) title = "Chanson Internet";
  if (notesSpec.length() == 0) notesSpec = "Do4:220,Mi4:220,Sol4:220,Do5:400";

  for (int i = 0; i < customSongCount; i++) {
    if (customRepertoire[i].title.equalsIgnoreCase(title)) {
      customRepertoire[i].notesSpec = notesSpec;
      customRepertoire[i].color = color;
      saveSettings();
      repertoireStatusMsg = "Mis à jour dans le répertoire : " + title;
      return;
    }
  }

  if (customSongCount < MAX_CUSTOM_SONGS) {
    customRepertoire[customSongCount].title = title;
    customRepertoire[customSongCount].notesSpec = notesSpec;
    customRepertoire[customSongCount].color = color;
    customSongCount++;
  } else {
    for (int i = 0; i < MAX_CUSTOM_SONGS - 1; i++) {
      customRepertoire[i] = customRepertoire[i + 1];
    }
    customRepertoire[MAX_CUSTOM_SONGS - 1].title = title;
    customRepertoire[MAX_CUSTOM_SONGS - 1].notesSpec = notesSpec;
    customRepertoire[MAX_CUSTOM_SONGS - 1].color = color;
  }

  saveSettings();
  repertoireStatusMsg = "Ajouté au répertoire : " + title;
}

void removeCustomSong(int idx) {
  if (idx < 0 || idx >= customSongCount) return;
  String removedTitle = customRepertoire[idx].title;
  for (int i = idx; i < customSongCount - 1; i++) {
    customRepertoire[i] = customRepertoire[i + 1];
  }
  customSongCount--;
  saveSettings();
  repertoireStatusMsg = "Retiré du répertoire : " + removedTitle;
}

void removeBuiltinSong(int builtinIdx) {
  if (builtinIdx < 0 || builtinIdx >= 4) return;
  builtinSongEnabled[builtinIdx] = false;
  saveSettings();
  repertoireStatusMsg = "Chanson retirée du répertoire.";
}

String escapeHtml(String input) {
  input.replace("&", "&amp;");
  input.replace("<", "&lt;");
  input.replace(">", "&gt;");
  input.replace("\"", "&quot;");
  input.replace("'", "&#39;");
  return input;
}

String escapeJsonString(String input) {
  String out = "";
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '\\') out += "\\\\";
    else if (c == '\"') out += "\\\"";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else out += c;
  }
  return out;
}

String extractJsonField(const String& json, const String& key, int startPos = 0) {
  String pattern = "\"" + key + "\":";
  int idx = json.indexOf(pattern, startPos);
  if (idx == -1) return "";
  idx += pattern.length();
  while (idx < (int)json.length() && (json[idx] == ' ' || json[idx] == '\t')) idx++;
  if (idx >= (int)json.length() || json[idx] != '\"') return "";
  idx++;

  String result = "";
  bool escaped = false;
  for (int i = idx; i < (int)json.length(); i++) {
    char c = json[i];
    if (escaped) {
      if (c == 'n') result += '\n';
      else if (c == 'r') result += '\r';
      else if (c == 't') result += '\t';
      else result += c;
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == '\"') {
      break;
    } else {
      result += c;
    }
  }
  return result;
}

void checkAgentMailReplies() {
  if (agentMailApiKey.length() == 0) return;
  if (!ensureWiFiConnected(6000)) return;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(6000);
  String url = "https://api.agentmail.to/v0/inboxes/" + agentMailInbox + "/messages?limit=5";
  if (!http.begin(client, url)) return;

  http.addHeader("Authorization", "Bearer " + agentMailApiKey);
  int httpCode = http.GET();

  if (httpCode >= 200 && httpCode < 300) {
    String body = http.getString();
    int searchPos = 0;

    while (true) {
      int msgIdPos = body.indexOf("\"message_id\":", searchPos);
      if (msgIdPos == -1) break;

      int nextMsgPos = body.indexOf("\"message_id\":", msgIdPos + 13);
      String chunk = (nextMsgPos == -1) ? body.substring(msgIdPos) : body.substring(msgIdPos, nextMsgPos);

      String msgId = extractJsonField(chunk, "message_id");
      String fromAddr = extractJsonField(chunk, "from");

      if (fromAddr.indexOf(agentMailInbox) == -1 && msgId.length() > 0) {
        if (msgId != lastReplyMessageId) {
          String replyText = extractJsonField(chunk, "text");
          if (replyText.length() == 0) {
            replyText = extractJsonField(chunk, "preview");
          }
          if (replyText.length() > 0) {
            int nlIdx = replyText.indexOf('\n');
            if (nlIdx != -1) {
              replyText = replyText.substring(0, nlIdx);
            }
            int crIdx = replyText.indexOf('\r');
            if (crIdx != -1) {
              replyText = replyText.substring(0, crIdx);
            }
            replyText.trim();

            lastReplyMessageId = msgId;
            lastCreatorReply = replyText;
            saveSettings();
          }
        }
        break;
      }

      if (nextMsgPos == -1) break;
      searchPos = nextMsgPos;
    }
  }

  http.end();
}

bool sendSupportEmail(String userMsg) {
  if (savedSSID.length() == 0) {
    supportStatusMsg = "⚠️ Connectez d'abord Botano à votre réseau Wi-Fi domestique pour envoyer un message.";
    return false;
  }
  if (agentMailApiKey.length() == 0) {
    supportStatusMsg = "⚠️ Ajoutez votre clé API AgentMail dans l'onglet ⚙️ Réglages.";
    return false;
  }

  if (!ensureWiFiConnected(8000)) {
    supportStatusMsg = "❌ Impossible de se connecter au Wi-Fi. Vérifiez le mot de passe.";
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(10000);
  String url = "https://api.agentmail.to/v0/inboxes/" + agentMailInbox + "/messages/send";
  if (!http.begin(client, url)) {
    supportStatusMsg = "Échec de l'envoi du message.";
    return false;
  }

  http.addHeader("Authorization", "Bearer " + agentMailApiKey);
  http.addHeader("Content-Type", "application/json");

  String plainText = "Message envoyé depuis Botano (v" + String(CURRENT_VERSION) + ", Wi-Fi: " + savedSSID + "):\n\n" + userMsg;
  String payload = "{\"to\":[\"" + escapeJsonString(destinationEmail) + "\"],";
  payload += "\"subject\":\"Support Botano - Nouveau message\",";
  payload += "\"text\":\"" + escapeJsonString(plainText) + "\"}";

  int httpCode = http.POST(payload);
  http.end();

  if (httpCode >= 200 && httpCode < 300) {
    supportStatusMsg = "Message envoyé !";
    return true;
  }

  supportStatusMsg = "Échec de l'envoi du message.";
  return false;
}

void checkGitHubVersionAuto() {
  if (!ensureWiFiConnected(8000)) {
    updateStatusMessage = "⚠️ OTA : Wi-Fi non connecté.";
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();

  String versionUrl = "https://raw.githubusercontent.com/" + githubRepo + "/main/version.txt";
  Serial.print("[OTA] Vérification version : ");
  Serial.println(versionUrl);

  HTTPClient http;
  http.setTimeout(8000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.begin(client, versionUrl);
  int httpCode = http.GET();

  Serial.print("[OTA] Code HTTP version.txt : ");
  Serial.println(httpCode);

  if (httpCode == HTTP_CODE_OK) {
    String remoteVersion = http.getString();
    remoteVersion.trim();
    Serial.print("[OTA] Version distante : ");
    Serial.println(remoteVersion);
    if (remoteVersion.length() > 0 && remoteVersion != CURRENT_VERSION) {
      updateAvailable = true;
      newVersionStr = remoteVersion;
      updateStatusMessage = "🚀 <b>Mise à jour disponible (v" + remoteVersion + ") !</b>";
    }
  } else {
    updateStatusMessage = "⚠️ Erreur vérification OTA (HTTP " + String(httpCode) + ")";
  }
  http.end();
}

void performOTAUpdate() {
  Serial.println("[OTA] Démarrage de la mise à jour OTA...");
  if (!ensureWiFiConnected(12000)) {
    String errMsg = "Impossible de se connecter au Wi-Fi pour l'OTA.";
    Serial.println("[OTA] " + errMsg);
    updateStatusMessage = "❌ Erreur OTA : " + errMsg;
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(15);

  httpUpdate.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  httpUpdate.rebootOnUpdate(false);

  String binUrl = "https://raw.githubusercontent.com/" + githubRepo + "/main/firmware.bin";
  Serial.print("[OTA] Téléchargement depuis : ");
  Serial.println(binUrl);

  t_httpUpdate_return ret = httpUpdate.update(client, binUrl);
  switch (ret) {
    case HTTP_UPDATE_FAILED: {
      int errCode = httpUpdate.getLastError();
      String errStr = httpUpdate.getLastErrorString();
      Serial.printf("[OTA] ÉCHEC (%d) : %s\n", errCode, errStr.c_str());
      updateStatusMessage = "❌ Erreur OTA (" + String(errCode) + ") : " + escapeHtml(errStr);
      break;
    }
    case HTTP_UPDATE_NO_UPDATES:
      Serial.println("[OTA] Aucune mise à jour disponible.");
      updateStatusMessage = "ℹ️ Aucune mise à jour disponible.";
      break;
    case HTTP_UPDATE_OK:
      Serial.println("[OTA] Mise à jour réussie ! Redémarrage...");
      updateStatusMessage = "✅ Mise à jour réussie ! Redémarrage...";
      delay(1000);
      ESP.restart();
      break;
  }
}

String getHTML(String activeTab = "songs", bool editMode = false) {
  String html = "<!DOCTYPE html><html lang='fr'><head><meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Botano - Piano Plante</title><style>";
  html += "body{font-family:sans-serif;background:#102a1c;color:#e8f5e9;padding:20px;max-width:520px;margin:auto;}";
  html += "h1{color:#76ff03;text-align:center;} .card{background:#1b4332;padding:15px;border-radius:12px;margin-bottom:15px;}";
  html += ".card-header{display:flex;align-items:center;justify-content:space-between;gap:10px;} .card-header h3{margin:0;}";
  html += ".edit-btn{width:auto;margin-top:0;padding:6px 12px;font-size:13px;background:#2e7d32;color:#e8f5e9;border-radius:8px;}";
  html += ".edit-btn.active{background:#ff9100;color:#102a1c;}";
  html += ".minus-btn{width:28px;height:28px;padding:0;margin-top:0;border-radius:999px;background:#d32f2f;color:#fff;font-size:16px;line-height:28px;text-align:center;flex-shrink:0;display:none;}";
  html += "body.editing .minus-btn{display:inline-block;}";
  html += "button,select,input,textarea{width:100%;padding:10px;margin-top:8px;border-radius:8px;border:none;font-size:15px;box-sizing:border-box;}";
  html += "textarea{height:75px;font-family:sans-serif;}";
  html += "button{background:#76ff03;color:#102a1c;font-weight:bold;cursor:pointer;}";
  html += ".row-inline{display:flex;gap:8px;align-items:center;} .row-inline input{flex:1;margin-top:0;} .row-inline button{width:auto;margin-top:0;}";
  html += ".tabs{display:flex;gap:8px;margin-bottom:15px;}";
  html += ".tab-btn{flex:1;margin-top:0;background:#1b4332;color:#a5d6a7;border:1px solid #2e7d32;}";
  html += ".tab-btn.active{background:#76ff03;color:#102a1c;border-color:#76ff03;}";
  html += ".tab-panel{display:none;} .tab-panel.active{display:block;}";
  html += ".song-row{background:#102a1c;padding:10px;border-radius:10px;margin-top:10px;display:flex;align-items:center;justify-content:space-between;gap:8px;}";
  html += ".song-info{flex:1;min-width:0;} .song-title{font-weight:bold;color:#fff;} .song-sub{font-size:12px;color:#a5d6a7;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}";
  html += ".song-actions{display:flex;gap:6px;align-items:center;} .mini-btn{width:auto;margin-top:0;padding:8px 10px;font-size:13px;}";
  html += ".add-btn{background:#00e676;color:#102a1c;}";
  html += ".banner-update{background:#ff6f00;color:#ffffff;padding:15px;border-radius:12px;margin-bottom:15px;text-align:center;}";
  html += ".banner-update button{background:#ffffff;color:#d84315;font-size:16px;margin-top:10px;}";
  html += ".alert{background:#2e7d32;padding:10px;border-radius:8px;border-left:5px solid #76ff03;margin-bottom:15px;}";
  html += ".msg-box{background:#0e2216;padding:10px;border-radius:8px;margin-top:8px;}";
  html += ".badge{background:#00e676;color:#102a1c;padding:3px 8px;border-radius:5px;font-size:12px;}";
  html += ".step{display:none;} .step.active{display:block;}";
  html += ".footer-copy{text-align:center;margin-top:25px;font-size:12px;color:#81c784;cursor:pointer;user-select:none;}";
  html += "</style></head><body" + String(editMode ? " class='editing'" : "") + "><h1>🌿 Botano <span class='badge'>v" CURRENT_VERSION "</span></h1>";

  if (!isConfigured) {
    html += "<div class='card' style='border:2px solid #76ff03;'>";
    html += "<h2 style='color:#76ff03;margin-top:0;'>✨ Bienvenue sur Botano !</h2>";
    html += "<p>Suivez les 3 étapes faciles pour configurer votre piano-plante.</p></div>";

    html += "<form action='/wizard_save' method='POST'>";

    html += "<div id='step1' class='step active card'>";
    html += "<h3>1️⃣ Étape 1 : Essai Tactile</h3>";
    html += "<p>Touchez les feuilles de votre plante pour tester le son et les couleurs DEL.</p>";
    html += "<button type='button' onclick=\"fetch('/play?s=1')\">▶️ Tester le Son d'Accueil</button>";
    html += "<button type='button' onclick='nextStep(2)' style='margin-top:15px;'>Continuer vers l'Étape 2 ➡️</button></div>";

    html += "<div id='step2' class='step card'>";
    html += "<h3>2️⃣ Étape 2 : Notes & Sensibilité</h3>";
    for (int i = 0; i < 4; i++) {
      html += "<label>Feuille " + String(i + 1) + " :</label><select name='n" + String(i) + "'>";
      for (int n = 0; n < NUM_NOTES; n++) {
        html += "<option value='" + String(n) + "'" + (leafNoteIdx[i] == n ? " selected" : "") + ">" + String(availableNotes[n].name) + "</option>";
      }
      html += "</select>";
    }
    html += "<br/><br/><label>Sensibilité tactile (" + String(sensitivityPct) + "%) :</label>";
    html += "<input type='range' name='sens' min='50' max='95' value='" + String(sensitivityPct) + "' oninput=\"this.previousElementSibling.textContent='Sensibilité tactile ('+this.value+'%) :'\">";
    html += "<button type='button' onclick='nextStep(3)' style='margin-top:15px;'>Continuer vers l'Étape 3 ➡️</button></div>";

    html += "<div id='step3' class='step card'>";
    html += "<h3>3️⃣ Étape 3 : Connexion Wi-Fi & Fin</h3>";
    html += "<label>Nom du Wi-Fi domestique (SSID) :</label>";
    html += "<input type='text' name='wifi_ssid' value='" + escapeHtml(savedSSID) + "' placeholder='Ex: MonReseauWiFi'>";
    html += "<label>Mot de passe Wi-Fi :</label>";
    html += "<input type='password' name='wifi_pass' value='" + escapeHtml(savedPass) + "' placeholder='Mot de passe'>";
    html += "<button type='submit' style='background:#00e676;margin-top:15px;'>🎉 Terminer la Configuration</button></div>";

    html += "</form>";
    html += "<script>function nextStep(s){document.querySelectorAll('.step').forEach(e=>e.classList.remove('active'));document.getElementById('step'+s).classList.add('active');}</script>";
  } else {
    if (updateAvailable) {
      html += "<div class='banner-update'>";
      html += "<h2>🚀 Mise à jour disponible !</h2>";
      html += "<p>Une nouvelle version <b>v" + newVersionStr + "</b> est disponible sur GitHub.</p>";
      html += "<form action='/install_update' method='POST'>";
      html += "<button type='submit'>⚡ Installer v" + newVersionStr + " Maintenant</button>";
      html += "</form></div>";
    } else if (updateStatusMessage.length() > 0) {
      html += "<div class='alert'>" + updateStatusMessage + "</div>";
    }

    bool isSongs = (activeTab == "songs");
    bool isSupport = (activeTab == "support");
    bool isSettings = (activeTab == "settings");

    html += "<div class='tabs'>";
    html += "<button type='button' id='btn-tab-songs' class='tab-btn" + String(isSongs ? " active" : "") + "' onclick=\"openTab('songs')\">🎵 Chansons</button>";
    html += "<button type='button' id='btn-tab-support' class='tab-btn" + String(isSupport ? " active" : "") + "' onclick=\"openTab('support')\">💬 Support</button>";
    html += "<button type='button' id='btn-tab-settings' class='tab-btn" + String(isSettings ? " active" : "") + "' onclick=\"openTab('settings')\">⚙️ Réglages</button>";
    html += "</div>";

    // --- ONGLET 1 : RECHERCHE INTERNET & RÉPERTOIRE ---
    html += "<div id='tab-songs' class='tab-panel" + String(isSongs ? " active" : "") + "'>";
    if (repertoireStatusMsg.length() > 0) {
      html += "<div class='alert'>" + escapeHtml(repertoireStatusMsg) + "</div>";
    }

    html += "<div class='card'><h3>🌐 Rechercher une chanson sur Internet</h3>";
    html += "<div class='row-inline'>";
    html += "<input type='text' id='webQuery' placeholder='Titre ou artiste (ex: Billie Jean, Yesterday...)' onkeydown=\"if(event.key==='Enter'){event.preventDefault();searchWebSongs();}\">";
    html += "<button type='button' onclick='searchWebSongs()'>Chercher</button>";
    html += "</div>";
    html += "<div id='webSearchStatus' class='song-sub' style='margin-top:8px;'>Recherche en direct sur le web.</div>";
    html += "<div id='webSearchResults'></div>";
    html += "</div>";

    html += "<div class='card'>";
    html += "<div class='card-header'><h3>📚 Répertoire Botano</h3>";
    html += "<button type='button' id='editRepertoireBtn' class='edit-btn" + String(editMode ? " active" : "") + "' onclick='toggleEditRepertoire()'>" + String(editMode ? "Terminé" : "Modifier") + "</button></div>";

    const char* builtinNames[4] = {"Thème Botano", "Petit Papa Noël", "Vive le vent", "Mon beau sapin"};
    for (int b = 0; b < 4; b++) {
      if (builtinSongEnabled[b]) {
        html += "<div class='song-row'>";
        html += "<div class='song-info'><div class='song-title'>" + String(builtinNames[b]) + "</div></div>";
        html += "<div class='song-actions'>";
        html += "<button type='button' class='mini-btn' onclick=\"fetch('/play?s=" + String(b + 1) + "')\">▶️</button>";
        html += "<form action='/remove_builtin' method='POST' style='margin:0;'>";
        html += "<input type='hidden' name='idx' value='" + String(b) + "'>";
        html += "<button type='submit' class='minus-btn' title='Retirer'>−</button>";
        html += "</form></div></div>";
      }
    }

    for (int i = 0; i < customSongCount; i++) {
      String t = customRepertoire[i].title;
      String n = customRepertoire[i].notesSpec;
      uint32_t col = customRepertoire[i].color;
      html += "<div class='song-row'>";
      html += "<div class='song-info'><div class='song-title'>" + escapeHtml(t) + "</div>";
      html += "<div class='song-sub'>" + escapeHtml(n) + "</div></div>";
      html += "<div class='song-actions'>";
      html += "<button type='button' class='mini-btn' onclick=\"playCustom('" + escapeHtml(n) + "'," + String(col) + ")\">▶️</button>";
      html += "<form action='/remove_song' method='POST' style='margin:0;'>";
      html += "<input type='hidden' name='idx' value='" + String(i) + "'>";
      html += "<button type='submit' class='minus-btn' title='Retirer'>−</button>";
      html += "</form></div></div>";
    }
    html += "</div></div>";

    // --- ONGLET 2 : SUPPORT & COURRIEL ---
    html += "<div id='tab-support' class='tab-panel" + String(isSupport ? " active" : "") + "'>";
    html += "<div class='card'><h3>💬 Support & Assistance</h3>";
    if (supportStatusMsg.length() > 0) {
      html += "<div class='alert'>" + escapeHtml(supportStatusMsg) + "</div>";
    }
    html += "<form action='/send_support' method='POST'>";
    html += "<label>Posez une question à Christophe :</label>";
    html += "<textarea name='user_msg' placeholder='Votre message...' required></textarea>";
    html += "<button type='submit' style='background:#0288d1;color:#fff;'>✉️ Envoyer le message</button>";
    html += "</form>";

    if (lastUserMessage.length() > 0) {
      html += "<div class='msg-box'><b>📤 Dernier message envoyé :</b><br/><i>" + escapeHtml(lastUserMessage) + "</i></div>";
    }
    html += "<div class='msg-box'><b>📩 Réponse de Christophe :</b><br/><span style='color:#76ff03;'>" + escapeHtml(lastCreatorReply) + "</span></div>";
    html += "</div></div>";

    // --- ONGLET 3 : RÉGLAGES ---
    html += "<div id='tab-settings' class='tab-panel" + String(isSettings ? " active" : "") + "'>";
    html += "<form class='card' action='/update_check' method='POST'><h3>⚙️ Connexion Wi-Fi domestique</h3>";
    html += "<label>Nom du Wi-Fi (SSID) :</label>";
    html += "<input type='text' name='wifi_ssid' value='" + escapeHtml(savedSSID) + "' placeholder='Ex: MonReseauWiFi' required>";
    html += "<label>Mot de passe Wi-Fi :</label>";
    html += "<input type='password' name='wifi_pass' value='" + escapeHtml(savedPass) + "' placeholder='Mot de passe' required>";
    html += "<label>Clé API AgentMail (courriel) :</label>";
    html += "<input type='password' name='am_key' value='" + escapeHtml(agentMailApiKey) + "' placeholder='am_... (optionnel)'>";
    html += "<button type='submit' style='background:#00e676;'>💾 Enregistrer & Connexion</button></form>";

    html += "<form class='card' action='/save' method='POST'><h3>🍃 Configuration des Feuilles</h3>";
    for (int i = 0; i < 4; i++) {
      html += "<label>Feuille " + String(i + 1) + " :</label><select name='n" + String(i) + "'>";
      for (int n = 0; n < NUM_NOTES; n++) {
        html += "<option value='" + String(n) + "'" + (leafNoteIdx[i] == n ? " selected" : "") + ">";
        html += String(availableNotes[n].name) + "</option>";
      }
      html += "</select>";
    }
    html += "<br/><br/><label>Sensibilité tactile (" + String(sensitivityPct) + "%) :</label>";
    html += "<input type='range' name='sens' min='50' max='95' value='" + String(sensitivityPct) + "' oninput=\"this.previousElementSibling.textContent='Sensibilité tactile ('+this.value+'%) :'\">";
    html += "<button type='submit'>💾 Enregistrer la Configuration</button></form>";

    html += "<div class='card'><button onclick=\"fetch('/cal').then(()=>alert('Feuilles recalibrées !'))\">🔄 Recalibrer les Feuilles</button></div>";
    html += "</div>";
  }

  html += "<div class='footer-copy' id='copyBtn' onclick='handleCopyClick()'>";
  html += "© 2026 Projet Botano — Édition Spéciale Cadeau de Noël";
  html += "</div>";

  html += "<script>";
  html += "const SCALE = ['Do4','Ré4','Mi4','Fa4','Sol4','La4','Si4','Do5'];";
  html += "const PALETTE = [7798531, 16711680, 65535, 14702843, 16776960, 65408];";
  html += "function openTab(tabName) {";
  html += "  document.querySelectorAll('.tab-panel').forEach(p => p.classList.remove('active'));";
  html += "  document.querySelectorAll('.tab-btn').forEach(b => b.classList.remove('active'));";
  html += "  const panel = document.getElementById('tab-' + tabName);";
  html += "  const btn = document.getElementById('btn-tab-' + tabName);";
  html += "  if (panel) panel.classList.add('active');";
  html += "  if (btn) btn.classList.add('active');";
  html += "}";
  html += "function toggleEditRepertoire() {";
  html += "  const editing = document.body.classList.toggle('editing');";
  html += "  const btn = document.getElementById('editRepertoireBtn');";
  html += "  if (btn) { btn.textContent = editing ? 'Terminé' : 'Modifier'; btn.classList.toggle('active', editing); }";
  html += "}";
  html += "function buildMelodyFromText(text, bpm) {";
  html += "  let h = 2166136261;";
  html += "  for (let i = 0; i < text.length; i++) { h ^= text.charCodeAt(i); h = Math.imul(h, 16777619); }";
  html += "  const baseStep = Math.max(110, Math.min(420, Math.round(60000 / Math.max(60, Math.min(180, bpm || 110)) / 2)));";
  html += "  const parts = [];";
  html += "  for (let i = 0; i < 10; i++) {";
  html += "    const idx = Math.abs((h >>> (i * 3)) + i * 2) % SCALE.length;";
  html += "    const dur = (i % 3 === 2) ? Math.round(baseStep * 1.6) : baseStep;";
  html += "    parts.push(SCALE[idx] + ':' + dur);";
  html += "  }";
  html += "  return { notes: parts.join(','), color: PALETTE[Math.abs(h) % PALETTE.length] };";
  html += "}";
  html += "function escAttr(s) { return String(s).replace(/&/g,'&amp;').replace(/\"/g,'&quot;').replace(/'/g,'&#39;').replace(/</g,'&lt;').replace(/>/g,'&gt;'); }";
  html += "async function searchWebSongs() {";
  html += "  const q = (document.getElementById('webQuery')?.value || '').trim();";
  html += "  const status = document.getElementById('webSearchStatus');";
  html += "  const box = document.getElementById('webSearchResults');";
  html += "  if (!q) { if (status) status.textContent = 'Entrez un titre ou un artiste.'; return; }";
  html += "  if (status) status.textContent = 'Recherche sur Internet...';";
  html += "  if (box) box.innerHTML = '';";
  html += "  try {";
  html += "    const res = await fetch('https://itunes.apple.com/search?entity=song&limit=6&term=' + encodeURIComponent(q));";
  html += "    const data = await res.json();";
  html += "    const items = Array.isArray(data.results) ? data.results : [];";
  html += "    if (!items.length) { if (status) status.textContent = 'Aucun résultat trouvé sur Internet.'; return; }";
  html += "    if (status) status.textContent = items.length + ' résultat(s) trouvé(s) :';";
  html += "    box.innerHTML = items.map(it => {";
  html += "      const title = (it.trackName || q) + (it.artistName ? ' - ' + it.artistName : '');";
  html += "      const bpm = it.trackTimeMillis ? Math.max(75, Math.min(165, Math.round(60000 / ((it.trackTimeMillis % 900) + 350)))) : 115;";
  html += "      const mel = buildMelodyFromText(title, bpm);";
  html += "      return '<div class=\"song-row\">' +";
  html += "        '<div class=\"song-info\"><div class=\"song-title\">' + escAttr(title) + '</div><div class=\"song-sub\">' + escAttr(mel.notes) + '</div></div>' +";
  html += "        '<div class=\"song-actions\">' +";
  html += "        '<button type=\"button\" class=\"mini-btn\" onclick=\"playCustom(\\'' + escAttr(mel.notes) + '\\',' + mel.color + ')\">▶️</button>' +";
  html += "        '<form action=\"/add_repertoire\" method=\"POST\" style=\"margin:0;\">' +";
  html += "        '<input type=\"hidden\" name=\"title\" value=\"' + escAttr(title) + '\">' +";
  html += "        '<input type=\"hidden\" name=\"notes\" value=\"' + escAttr(mel.notes) + '\">' +";
  html += "        '<input type=\"hidden\" name=\"color\" value=\"' + mel.color + '\">' +";
  html += "        '<button type=\"submit\" class=\"mini-btn add-btn\">+ Répertoire</button>' +";
  html += "        '</form></div></div>';";
  html += "    }).join('');";
  html += "  } catch (e) {";
  html += "    if (status) status.textContent = 'Connexion Internet requise sur cet appareil pour chercher.';";
  html += "  }";
  html += "}";
  html += "function playCustom(notes, color) {";
  html += "  const body = 'notes=' + encodeURIComponent(notes) + '&color=' + encodeURIComponent(color);";
  html += "  fetch('/play_custom', { method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body });";
  html += "}";
  html += "let clickCount = 0;";
  html += "function handleCopyClick() {";
  html += "  clickCount++;";
  html += "  if (clickCount >= 8) {";
  html += "    if (confirm('⚠️ RÉINITIALISATION D\\'USINE\\n\\nVoulez-vous vraiment effacer tous les réglages et remettre Botano en mode configuration d\\'usine ?')) {";
  html += "      fetch('/factory_reset', {method: 'POST'}).then(r => {";
  html += "        alert('Réinitialisation en cours... L\\'ESP32 redémarre.');";
  html += "        setTimeout(() => { window.location.href = '/'; }, 3000);";
  html += "      });";
  html += "    }";
  html += "    clickCount = 0;";
  html += "  }";
  html += "}";
  html += "</script>";

  html += "</body></html>";
  return html;
}

void setupWebServer() {
  server.on("/", []() { server.send(200, "text/html", getHTML("songs", false)); });
  server.onNotFound([]() { server.send(200, "text/html", getHTML("songs", false)); });

  server.on("/play", []() {
    int s = server.arg("s").toInt();
    server.send(200, "text/plain", "OK");
    playSong(s);
  });

  server.on("/play_custom", HTTP_POST, []() {
    String notes = server.hasArg("notes") ? server.arg("notes") : "Do4:220,Mi4:220,Sol4:400";
    uint32_t col = server.hasArg("color") ? (uint32_t)server.arg("color").toInt() : 0x76FF03;
    server.send(200, "text/plain", "OK");
    playNoteSequence(notes, col);
  });

  server.on("/add_repertoire", HTTP_POST, []() {
    String title = server.hasArg("title") ? server.arg("title") : "Chanson Internet";
    String notes = server.hasArg("notes") ? server.arg("notes") : "Do4:220,Mi4:220,Sol4:400";
    uint32_t col = server.hasArg("color") ? (uint32_t)server.arg("color").toInt() : 0x76FF03;
    addSongToRepertoire(title, notes, col);
    server.send(200, "text/html", getHTML("songs", false));
  });

  server.on("/remove_song", HTTP_POST, []() {
    if (server.hasArg("idx")) {
      removeCustomSong(server.arg("idx").toInt());
    }
    server.send(200, "text/html", getHTML("songs", true));
  });

  server.on("/remove_builtin", HTTP_POST, []() {
    if (server.hasArg("idx")) {
      removeBuiltinSong(server.arg("idx").toInt());
    }
    server.send(200, "text/html", getHTML("songs", true));
  });

  server.on("/cal", []() {
    calibrateLeaves();
    server.send(200, "text/plain", "Calibré");
  });

  server.on("/send_support", HTTP_POST, []() {
    if (server.hasArg("user_msg")) {
      lastUserMessage = server.arg("user_msg");
      sendSupportEmail(lastUserMessage);
      saveSettings();
    }
    server.send(200, "text/html", getHTML("support", false));
  });

  server.on("/set_creator_reply", HTTP_POST, []() {
    if (server.hasArg("reply")) {
      lastCreatorReply = server.arg("reply");
      saveSettings();
      server.send(200, "text/plain", "Réponse enregistrée");
    } else {
      server.send(400, "text/plain", "Erreur");
    }
  });

  server.on("/factory_reset", HTTP_POST, []() {
    server.send(200, "text/plain", "OK");
    delay(500);
    prefs.begin("botano", false);
    prefs.clear();
    prefs.end();
    delay(500);
    ESP.restart();
  });

  server.on("/wizard_save", HTTP_POST, []() {
    for (int i = 0; i < 4; i++) {
      if (server.hasArg("n" + String(i))) leafNoteIdx[i] = constrain(server.arg("n" + String(i)).toInt(), 0, NUM_NOTES - 1);
    }
    if (server.hasArg("sens")) sensitivityPct = constrain(server.arg("sens").toInt(), 50, 95);
    if (server.hasArg("wifi_ssid")) savedSSID = server.arg("wifi_ssid");
    if (server.hasArg("wifi_pass")) savedPass = server.arg("wifi_pass");

    saveSettings();
    server.send(200, "text/html", getHTML("songs", false));
  });

  server.on("/install_update", HTTP_POST, []() {
    performOTAUpdate();
    server.send(200, "text/html", getHTML("songs", false));
  });

  server.on("/update_check", HTTP_POST, []() {
    if (server.hasArg("wifi_ssid")) savedSSID = server.arg("wifi_ssid");
    if (server.hasArg("wifi_pass")) savedPass = server.arg("wifi_pass");
    if (server.hasArg("am_key") && server.arg("am_key").length() > 0) agentMailApiKey = server.arg("am_key");

    saveSettings();
    updateAvailable = false;
    checkGitHubVersionAuto();
    checkAgentMailReplies();
    server.send(200, "text/html", getHTML("settings", false));
  });

  server.on("/save", HTTP_POST, []() {
    for (int i = 0; i < 4; i++) {
      if (server.hasArg("n" + String(i))) leafNoteIdx[i] = constrain(server.arg("n" + String(i)).toInt(), 0, NUM_NOTES - 1);
    }
    if (server.hasArg("sens")) sensitivityPct = constrain(server.arg("sens").toInt(), 50, 95);
    saveSettings();
    server.send(200, "text/html", getHTML("settings", false));
  });

  server.begin();
}

void setup() {
  Serial.begin(115200);
  pinMode(BTN_PIN, INPUT_PULLUP);

  ledcAttach(AUDIO_PIN, 2000, AUDIO_RES);
  ledcAttach(PIN_R, LED_FREQ, LED_RES);
  ledcAttach(PIN_G, LED_FREQ, LED_RES);
  ledcAttach(PIN_B, LED_FREQ, LED_RES);

  loadSettings();

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("Botano");
  dnsServer.start(53, "*", WiFi.softAPIP());

  if (savedSSID.length() > 0) {
    checkGitHubVersionAuto();
    checkAgentMailReplies();
  }

  MDNS.begin("botano");
  setupWebServer();

  calibrateLeaves();
  playStartupFanfare();
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();

  if (savedSSID.length() > 0 && millis() - lastReplyCheckTime >= REPLY_CHECK_INTERVAL) {
    lastReplyCheckTime = millis();
    checkAgentMailReplies();
  }

  static bool lastBtn = HIGH;
  bool currBtn = digitalRead(BTN_PIN);
  if (lastBtn == HIGH && currBtn == LOW) {
    delay(50);
    if (digitalRead(BTN_PIN) == LOW) {
      systemActive = !systemActive;
      if (!systemActive) {
        ledcWriteTone(AUDIO_PIN, 0);
        setRGB(0, 0, 0);
        activeLeaf = -1;
      } else {
        calibrateLeaves();
        playStartupFanfare();
      }
    }
  }
  lastBtn = currBtn;

  if (!systemActive) return;

  float threshold = sensitivityPct / 100.0;
  int bestLeaf = -1;
  float lowestRatio = 1.0;

  for (int i = 0; i < 4; i++) {
    uint16_t val = touchRead(touchPins[i]);
    if (baseline[i] > 0) {
      float ratio = (float)val / baseline[i];
      if (ratio < threshold && ratio < lowestRatio) {
        lowestRatio = ratio;
        bestLeaf = i;
      }
    }
  }

  if (bestLeaf != -1) {
    if (activeLeaf != bestLeaf) {
      activeLeaf = bestLeaf;
      setRGBHex(ledColors[bestLeaf]);
      playTone(availableNotes[leafNoteIdx[bestLeaf]].freq);
    }
  } else {
    if (activeLeaf != -1) {
      activeLeaf = -1;
      ledcWriteTone(AUDIO_PIN, 0);
      setRGB(0, 0, 0);
    }
    for (int i = 0; i < 4; i++) {
      uint16_t val = touchRead(touchPins[i]);
      baseline[i] = baseline[i] * 0.995 + val * 0.005;
    }
  }

  delay(15);
}