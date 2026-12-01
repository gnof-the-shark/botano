/*
 * Botano - Piano Plante Interactif & Lumineux (ESP32-WROOM-32)
 * Version : COMPLÈTE v6 (Avec Audio, Portail Captif, OTA GitHub & Onglet Support Courriel/SMTP)
 * Compatible ESP32 Arduino Core 3.x (ledcAttach / ledcWriteTone)
 * 
 * NOUVEAUTÉ v6 :
 * - Onglet "💬 Support & Assistance" sur le Portail Captif Web.
 * - Formulaire de message directement envoyé par courriel à l'adresse du créateur.
 * - Espace de discussion sur la page Web qui affiche le message envoyé et la dernière réponse du créateur.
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

#define CURRENT_VERSION "1.0.1"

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
const String destinationEmail = "christophewhite14@gmail.com";

// --- Historique des Messages de Support ---
String lastUserMessage = "";
String lastCreatorReply = "Aucune réponse pour le moment.";
String supportStatusMsg = "";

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

String escapeHtml(String s) {
  s.replace("&", "&amp;");
  s.replace("<", "&lt;");
  s.replace(">", "&gt;");
  s.replace("\"", "&quot;");
  s.replace("'", "&#39;");
  return s;
}

String escapeJson(String s) {
  s.replace("\\", "\\\\");
  s.replace("\"", "\\\"");
  s.replace("\r", "");
  s.replace("\n", "\\n");
  return s;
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
  lastUserMessage = prefs.getString("last_msg", "");
  lastCreatorReply = prefs.getString("last_reply", "Aucune réponse pour le moment.");
  for (int i = 0; i < 4; i++) {
    leafNoteIdx[i] = prefs.getInt(("note" + String(i)).c_str(), leafNoteIdx[i]);
    ledColors[i] = prefs.getUInt(("col" + String(i)).c_str(), ledColors[i]);
  }
  prefs.end();
}

void saveSettings() {
  prefs.begin("botano", false);
  prefs.putBool("configured", true);
  prefs.putInt("sens", sensitivityPct);
  prefs.putString("ssid", savedSSID);
  prefs.putString("pass", savedPass);
  prefs.putString("last_msg", lastUserMessage);
  prefs.putString("last_reply", lastCreatorReply);
  for (int i = 0; i < 4; i++) {
    prefs.putInt(("note" + String(i)).c_str(), leafNoteIdx[i]);
    prefs.putUInt(("col" + String(i)).c_str(), ledColors[i]);
  }
  prefs.end();
  isConfigured = true;
}

// --- Envoi de courriel via API HTTPS (Service Webhook / Google Script) ---
bool sendSupportEmail(String userMsg) {
  if (savedSSID.length() == 0) {
    supportStatusMsg = "⚠️ Connectez d'abord Botano à votre réseau Wi-Fi domestique pour envoyer un message.";
    return false;
  }

  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(savedSSID.c_str(), savedPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 8000) {
    delay(250);
  }

  if (WiFi.status() != WL_CONNECTED) {
    supportStatusMsg = "❌ Impossible de se connecter au Wi-Fi. Vérifiez le mot de passe.";
    return false;
  }

  // URL du service d'envoi gratuit (Google Apps Script Web App ou API Mail)
  String scriptUrl = "https://script.google.com/macros/s/YOUR_SCRIPT_ID/exec";
  if (scriptUrl.indexOf("YOUR_SCRIPT_ID") != -1) {
    supportStatusMsg = "⚠️ Webhook courriel non configuré dans le firmware (message enregistré localement).";
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.begin(client, scriptUrl);
  http.addHeader("Content-Type", "application/json");

  String jsonBody = "{\"to\":\"" + destinationEmail + "\",\"message\":\"" + escapeJson(userMsg) + "\"}";
  int httpCode = http.POST(jsonBody);
  http.end();

  if (httpCode >= 200 && httpCode < 400) {
    supportStatusMsg = "✉️ Message envoyé à Christophe ! Vous recevrez sa réponse directement ici.";
    return true;
  }
  supportStatusMsg = "❌ Échec de l'envoi (code HTTP " + String(httpCode) + ").";
  return false;
}

// --- Verification GitHub OTA ---
void checkGitHubVersionAuto(bool manualCheck = false) {
  if (savedSSID.length() == 0) {
    if (manualCheck) updateStatusMessage = "⚠️ Veuillez saisir un nom de réseau Wi-Fi.";
    return;
  }

  WiFi.mode(WIFI_AP_STA);
  WiFi.begin(savedSSID.c_str(), savedPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 7000) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {
    WiFiClientSecure client;
    client.setInsecure();

    String versionUrl = "https://raw.githubusercontent.com/" + githubRepo + "/main/version.txt";
    HTTPClient http;
    http.begin(client, versionUrl);
    int httpCode = http.GET();

    if (httpCode == HTTP_CODE_OK) {
      String remoteVersion = http.getString();
      remoteVersion.trim();
      if (remoteVersion.length() > 0 && remoteVersion != CURRENT_VERSION) {
        updateAvailable = true;
        newVersionStr = remoteVersion;
        updateStatusMessage = "🚀 <b>Mise à jour disponible (v" + remoteVersion + ") !</b>";
      } else if (manualCheck) {
        updateStatusMessage = "✅ Wi-Fi connecté ! Botano est à jour (v" CURRENT_VERSION ").";
      }
    } else if (manualCheck) {
      updateStatusMessage = "⚠️ Wi-Fi connecté, mais impossible de vérifier GitHub (code " + String(httpCode) + ").";
    }
    http.end();
  } else if (manualCheck) {
    updateStatusMessage = "❌ Impossible de se connecter au Wi-Fi. Vérifiez le SSID et le mot de passe.";
  }
}

void performOTAUpdate() {
  if (savedSSID.length() == 0) return;

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.begin(savedSSID.c_str(), savedPass.c_str());
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 8000) {
      delay(250);
    }
  }
  if (WiFi.status() != WL_CONNECTED) {
    updateStatusMessage = "❌ Wi-Fi non connecté pour la mise à jour OTA.";
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();
  String binUrl = "https://raw.githubusercontent.com/" + githubRepo + "/main/firmware.bin";

  t_httpUpdate_return ret = httpUpdate.update(client, binUrl);
  if (ret == HTTP_UPDATE_OK) {
    delay(1000);
    ESP.restart();
  } else {
    updateStatusMessage = "❌ Échec de la mise à jour OTA : " + escapeHtml(httpUpdate.getLastErrorString());
  }
}

// --- Interface Web avec Onglet Support ---
String getHTML() {
  String html = "<!DOCTYPE html><html lang='fr'><head><meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Botano - Piano Plante</title><style>";
  html += "body{font-family:sans-serif;background:#102a1c;color:#e8f5e9;padding:20px;max-width:500px;margin:auto;}";
  html += "h1{color:#76ff03;text-align:center;} .card{background:#1b4332;padding:15px;border-radius:12px;margin-bottom:15px;}";
  html += "button,select,input,textarea{width:100%;padding:10px;margin-top:8px;border-radius:8px;border:none;font-size:15px;box-sizing:border-box;}";
  html += "textarea{height:80px;font-family:sans-serif;}";
  html += "button{background:#76ff03;color:#102a1c;font-weight:bold;cursor:pointer;}";
  html += ".banner-update{background:#ff6f00;color:#ffffff;padding:15px;border-radius:12px;margin-bottom:15px;text-align:center;}";
  html += ".banner-update button{background:#ffffff;color:#d84315;font-size:16px;margin-top:10px;}";
  html += ".alert{background:#2e7d32;padding:10px;border-radius:8px;border-left:5px solid #76ff03;margin-bottom:15px;}";
  html += ".msg-box{background:#0e2216;padding:10px;border-radius:8px;margin-top:8px;}";
  html += ".badge{background:#00e676;color:#102a1c;padding:3px 8px;border-radius:5px;font-size:12px;}";
  html += ".step{display:none;} .step.active{display:block;}";
  html += ".footer-copy{text-align:center;margin-top:25px;font-size:12px;color:#81c784;cursor:pointer;user-select:none;}";
  html += "</style></head><body><h1>🌿 Botano <span class='badge'>v" CURRENT_VERSION "</span></h1>";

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
      html += "<p>Une nouvelle version <b>v" + escapeHtml(newVersionStr) + "</b> est disponible sur GitHub.</p>";
      html += "<form action='/install_update' method='POST'>";
      html += "<button type='submit'>⚡ Installer v" + escapeHtml(newVersionStr) + " Maintenant</button>";
      html += "</form></div>";
    } else if (updateStatusMessage.length() > 0) {
      html += "<div class='alert'>" + updateStatusMessage + "</div>";
    }

    html += "<div class='card'><h3>🎵 Chansons Préprogrammées</h3>";
    html += "<button onclick=\"fetch('/play?s=1')\">▶️ Thème Botano</button>";
    html += "<button onclick=\"fetch('/play?s=2')\">🎄 Petit Papa Noël</button>";
    html += "<button onclick=\"fetch('/play?s=3')\">❄️ Vive le vent</button>";
    html += "<button onclick=\"fetch('/play?s=4')\">🌲 Mon beau sapin</button></div>";

    // --- ONGLET SUPPORT & COURRIEL ---
    html += "<div class='card'><h3>💬 Support & Assistance</h3>";
    if (supportStatusMsg.length() > 0) {
      html += "<div class='alert'>" + supportStatusMsg + "</div>";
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
    html += "</div>";

    html += "<form class='card' action='/update_check' method='POST'><h3>⚙️ Connexion Wi-Fi domestique</h3>";
    html += "<label>Nom du Wi-Fi (SSID) :</label>";
    html += "<input type='text' name='wifi_ssid' value='" + escapeHtml(savedSSID) + "' placeholder='Ex: MonReseauWiFi' required>";
    html += "<label>Mot de passe Wi-Fi :</label>";
    html += "<input type='password' name='wifi_pass' value='" + escapeHtml(savedPass) + "' placeholder='Mot de passe' required>";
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
  }

  html += "<div class='footer-copy' id='copyBtn' onclick='handleCopyClick()'>";
  html += "© 2026 Projet Botano — Édition Spéciale Cadeau de Noël";
  html += "</div>";

  html += "<script>";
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
  server.on("/", []() { server.send(200, "text/html", getHTML()); });
  server.onNotFound([]() { server.send(200, "text/html", getHTML()); });

  server.on("/play", []() {
    int s = server.arg("s").toInt();
    server.send(200, "text/plain", "OK");
    playSong(s);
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
    server.sendHeader("Location", "/");
    server.send(303);
  });

  // Endpoint pour mettre à jour la réponse du créateur depuis un Script / Webhook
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
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.on("/install_update", HTTP_POST, []() {
    server.send(200, "text/html", "<h2>Téléchargement de la mise à jour...</h2>");
    performOTAUpdate();
  });

  server.on("/update_check", HTTP_POST, []() {
    if (server.hasArg("wifi_ssid")) savedSSID = server.arg("wifi_ssid");
    if (server.hasArg("wifi_pass")) savedPass = server.arg("wifi_pass");

    saveSettings();
    updateAvailable = false;
    updateStatusMessage = "";
    checkGitHubVersionAuto(true);
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.on("/save", HTTP_POST, []() {
    for (int i = 0; i < 4; i++) {
      if (server.hasArg("n" + String(i))) leafNoteIdx[i] = constrain(server.arg("n" + String(i)).toInt(), 0, NUM_NOTES - 1);
    }
    if (server.hasArg("sens")) sensitivityPct = constrain(server.arg("sens").toInt(), 50, 95);
    saveSettings();
    server.sendHeader("Location", "/");
    server.send(303);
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
  }

  MDNS.begin("botano");
  setupWebServer();

  calibrateLeaves();
  playStartupFanfare();
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();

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
