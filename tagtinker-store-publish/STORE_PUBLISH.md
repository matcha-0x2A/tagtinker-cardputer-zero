# Publier TagTinker sur le Store officiel CardputerZero

Ce guide résume les étapes et prérequis pour soumettre `tagtinker` au catalogue officiel (`CardputerZero/packages`).

## 1. Ce qui est déjà prêt dans le repo

- Paquet Debian `arm64` généré par [build-deb.sh](../tagtinker-cardputer-zero/scripts/build-deb.sh) (`tagtinker_<version>_arm64.deb`) contenant :
  - `/usr/bin/tagtinker`
  - `/usr/share/APPLaunch/applications/tagtinker.desktop` (lance `/usr/bin/tagtinker ui` sans `sudo`, conforme aux règles de chemins du Store)
  - `/usr/share/APPLaunch/share/images/tagtinker.png` (icône 100x100 RGBA)

> Note : `/etc/sudoers.d/tagtinker` n'est pas inclus dans le `.deb` Store (la politique du Store n'autorise pas `etc/sudoers.d/`). Sans droits `root`, l'UI s'ouvre normalement (navigation, saisie code-barres, aperçu BMP) et indique clairement que l'émission IR nécessite `sudo` (ou `sudo make install-sudoers` en installation locale).
- CI/CD GitHub Actions ([release.yml](../tagtinker-cardputer-zero/.github/workflows/release.yml)) :
  - Compile et teste en `--dry-run` (`make test`).
  - Cross-compile en `arm64` et produit l'artifact `.deb` sur chaque push sur `main`.
  - Publie automatiquement une GitHub Release avec le `.deb` attaché sur chaque tag `v*`.

## 2. Préparer avant soumission

1. **Récupérer le `.deb`** :
   - Soit depuis l'onglet **Releases** / **Actions** de `matcha-0x2A/tagtinker-cardputer-zero`.
   - Soit directement sur le Cardputer Zero :
     ```bash
     cd ~/tagtinker-cardputer-zero
     ./scripts/build-deb.sh 0.3.3
     ```
2. **Tester le paquet sur un Cardputer Zero physique** :
   ```bash
   sudo dpkg -i tagtinker_0.3.3_arm64.deb
   ```
   Vérifier que l'icône **TagTinker** apparaît dans le launcher et que l'app se lance sans mot de passe (`sudo -n`, ou via `sudo make install-sudoers` en local pour l'IR).
3. **Enregistrer une courte vidéo démo sur l'appareil physique** (obligatoire pour la validation par les mainteneurs du Store) montrant :
   - Le lancement de **TagTinker** depuis le launcher `M5CardputerZero-APPLaunch`.
   - Les fonctionnalités principales (navigation `F/X/Z/C`, mémorisation/sélection code-barres, envoi IR sur une étiquette, ex. LED ou image BMP).
   - La sortie propre de l'application (`Quit` / `Esc`) avec retour au launcher.

## 3. Soumettre au Store (`CardputerZero/packages`)

Deux options officielles (cf. `CardputerZero/cardputerzero.github.io/docs/en/CP0_submit.md`) :

### Option A - Via le Developer Center (Web)
1. Ouvrir **https://dev.cardputer.cc/** et se connecter avec GitHub.
2. Uploader `tagtinker_0.3.3_arm64.deb`.
3. Vérifier/compléter les métadonnées (catégorie, description, screenshots si demandés) et soumettre : le portail crée automatiquement une PR sur `CardputerZero/packages`.
4. Poster la **vidéo démo** dans les commentaires de la PR créée.

### Option B - Via `czdev` (CLI)
```bash
git clone https://github.com/CardputerZero/AppBuilder.git
cd AppBuilder
./czdev login
# Depuis un dossier contenant app-builder.json :
./czdev publish --deb /chemin/vers/tagtinker_0.3.3_arm64.deb
```
Puis poster la **vidéo démo** dans les commentaires de la PR ouverte sur `CardputerZero/packages`.

## 4. Mettre à jour une nouvelle version

1. Créer et pousser un nouveau tag :
   ```bash
   git tag v0.3.1
   git push origin main --tags
   ```
2. Télécharger le nouveau `.deb` depuis la Release GitHub et le publier via `dev.cardputer.cc` ou `czdev publish --deb`.
