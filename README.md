# Botano — Piano Plante Interactif & Lumineux (ESP32-WROOM-32)

Dépôt officiel du firmware et des mises à jour OTA GitHub pour **Botano** (`v6`).

## Contenu du dépôt
- `botano_complet-v6.ino` — Firmware ESP32 (audio, portail captif Wi-Fi, support courriel, OTA GitHub).
- `version.txt` — Numéro de version actuel utilisé par l'ESP32 pour détecter une mise à jour sur la branche `main`.
- `firmware.bin` — Binaire compilé pour les mises à jour OTA *(à ajouter lors de la publication d'une version compilée)*.

## Publier une mise à jour OTA
1. Mettre à jour `#define CURRENT_VERSION "X.Y.Z"` dans `botano_complet-v6.ino`.
2. Compiler / exporter le binaire depuis Arduino IDE (**Croquis → Exporter les binaires compilés**) et placer le `.bin` résultant sous le nom `firmware.bin` à la racine du dépôt.
3. Mettre à jour `version.txt` avec le même numéro `X.Y.Z`.
4. Commit et push sur la branche `main`.

## Brochage Matériel (ESP32-WROOM-32)
- **Haut-parleur (+)** : 5V / VIN
- **Haut-parleur (-)** : Collecteur NPN 2N2222 (Base → Résistance 1 kΩ → `GPIO 25`)
- **DEL RGB (cathode commune)** : `R → GPIO 16`, `G → GPIO 17`, `B → GPIO 18` (résistances 220 Ω)
- **Bouton ON/OFF** : `GPIO 19` (`INPUT_PULLUP` vers GND)
- **Capteurs Végétaux (Touch)** : Feuille 1 → `GPIO 4` (T0), Feuille 2 → `GPIO 13` (T4), Feuille 3 → `GPIO 14` (T6), Feuille 4 → `GPIO 27` (T7)
