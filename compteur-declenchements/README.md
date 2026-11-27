# Compteur de déclenchements, Canon EOS (Windows)

Petit programme Windows qui lit le nombre de déclenchements d'un boîtier Canon EOS
branché en USB. Il est prévu en priorité pour l'**EOS 80D**.

Il n'y a rien à installer, aucun pilote à changer, et il ne fait que lire.

## Utilisation

1. Téléchargez `CompteurDeclenchements.exe`.
2. Préparez l'appareil :
   * allumez-le et laissez une carte mémoire dedans ;
   * **désactivez le Wi-Fi/NFC** (menu Configuration ▸ Paramètres de communication sans fil). Tant qu'il est actif, l'USB est coupé ;
   * branchez le câble USB directement sur le PC, sans passer par un hub.
3. Fermez EOS Utility, l'application Photos et toute fenêtre d'import qui s'ouvre au branchement.
4. Double-cliquez sur `CompteurDeclenchements.exe`.
   Si Windows affiche « Windows a protégé votre ordinateur », cliquez sur **Informations complémentaires** puis **Exécuter quand même**. Ce message apparaît parce que l'exécutable n'est pas signé.
5. Le résultat s'affiche :

```
==============================================================
  Canon EOS 80D
==============================================================
  Déclenchements obturateur   :    12 345
  Déclenchements miroir       :    12 001
  Compteur total              :    12 410
==============================================================
  Méthode : canal usine Canon, mémoire MPU 0x1001
```

Deux fichiers sont créés à côté de l'exécutable, ou dans *Documents* si ce dossier n'est pas accessible en écriture :

| Fichier | Contenu |
|---|---|
| `historique-compteur.csv` | une ligne par lecture (date, modèle, n° de série, compteurs) |
| `journal-compteur.txt` | le détail technique de la dernière lecture, utile pour un diagnostic |

## Vérifier la valeur (recommandé sur le 80D)

```
 Lecture 1 ──▶ prenez exactement 5 photos ──▶ Lecture 2
   12 345                                       12 350   écart affiché : +5  ✔
```

Le programme compare automatiquement chaque lecture à la précédente du même boîtier.
Si l'écart vaut exactement le nombre de photos prises, la lecture est confirmée.

## Fonctionnement

```
PC Windows                                              Canon EOS
CompteurDeclenchements.exe
   │  API Windows « Portable Devices » (pilote MTP/PTP d'origine)
   │
   ├─ GetDeviceInfo (0x1001) ─────────────────────────▶ modèle, firmware, n° série
   │
   ├─ Méthode 1 : GetDevicePropValue(0xD1AC) ─────────▶ boîtiers jusqu'au DIGIC 5
   │                                                    (absente sur le 80D)
   └─ Méthode 2 : canal « usine » Canon (DIGIC 6 et plus)
        0x9052  MonOpen
        0x9052  MonReadAndGetData(0x1001) ─▶ 0x9053 ◀── obturateur
        0x9052  MonReadAndGetData(0x100B) ─▶ 0x9053 ◀── miroir
        0x9052  MonReadAndGetData(0x1015) ─▶ 0x9053 ◀── compteur total
        0x9052  MonClose
```

À partir du DIGIC 6 (80D, 5D Mark IV, etc.), Canon ne place plus le compteur ni dans les
fichiers photo ni dans la propriété PTP habituelle. Le compteur est stocké dans la mémoire du
MPU (le microcontrôleur qui pilote l'obturateur et le miroir). On le lit par un canal de
commandes que Canon fait passer par les opcodes PTP `0x9052` et `0x9053`.

## Limites

* **80D non confirmé.** Le canal et la carte d'adresses (`0x1001`, `0x100B`, `0x1015`) ont été
  relevés sur un EOS 5D Mark IV. Le 80D est de la même génération, mais aucune lecture publique
  sur un 80D n'a encore été confirmée. Faites le test +5 ci-dessus.
* **Plafond de 65 535.** Le format de réponse observé est décodé sur 16 bits. Si l'octet de poids
  fort n'est pas nul, le programme affiche un avertissement avec l'autre valeur possible.
* **Non testé sur Windows avec un vrai boîtier.** Le dialogue USB passe par les commandes
  « MTP vendor extension » documentées par Microsoft. Si la lecture échoue, envoyez le fichier
  `journal-compteur.txt`.

## Sécurité

* Le programme n'envoie que trois commandes du canal usine, toutes en lecture : `MonOpen`,
  `MonReadAndGetData` et `MonClose`. Toute autre commande (`MonWrite`, `FA_SetProperty`…) est
  refusée dans le code.
* Ces trames sont comparées octet par octet, dans les tests, à des trames capturées sur un vrai
  boîtier. Une trame mal formée peut provoquer un « Err 70 ». D'après la documentation du
  protocole, cette erreur disparaît en retirant puis en remettant la batterie.
* La méthode 2 n'est utilisée que sur un appareil Canon qui annonce les opcodes `0x9052` et `0x9053`.

## Compiler soi-même

```bash
# Ubuntu / Debian / WSL
sudo apt install g++ g++-mingw-w64-x86-64-posix
./build.sh        # lance les tests puis produit CompteurDeclenchements.exe
```

| Fichier | Rôle |
|---|---|
| `src/canon_protocol.h` | construction des trames Canon, décodage, lecture du DeviceInfo (code portable) |
| `src/main.cpp` | dialogue USB via l'API Windows Portable Devices, affichage, historique |
| `tests/test_protocol.cpp` | tests : trames identiques aux captures réelles, décodage, refus des écritures |

## Sources

* [openshuttercounter](https://github.com/mvisonneau/openshuttercounter) (M. Visonneau, MIT),
  `docs/PROTOCOL.md` : canal usine Canon, format des trames, carte d'adresses du MPU.
* [Open Shutter Count](https://github.com/DigitalN/Open-Shutter-Count) : version macOS qui
  s'appuie sur le même protocole.
* [MediaDevices](https://github.com/Bassman2/MediaDevices) : identifiants des commandes WPD
  « MTP vendor extension ».
