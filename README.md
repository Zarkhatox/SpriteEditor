# SpriteEditor

SpriteEditor est un éditeur de pixel art pour Windows, destiné à la création de sprites et de petites animations. Cette version **alpha** peut encore contenir des défauts.

## Télécharger et démarrer

La [v0.2.0-alpha](https://github.com/Zarkhatox/SpriteEditor/releases/tag/v0.2.0-alpha) est disponible en deux éditions pour Windows 64 bits.

- **[Installateur Windows](https://github.com/Zarkhatox/SpriteEditor/releases/download/v0.2.0-alpha/SpriteEditor-v0.2.0-alpha-setup.exe)** — Lancez le fichier téléchargé et suivez les étapes. L’installation concerne l’utilisateur courant et ne demande pas les droits administrateur. La désinstallation est accessible dans les paramètres Windows.
- **[Version portable](https://github.com/Zarkhatox/SpriteEditor/releases/download/v0.2.0-alpha/SpriteEditor-v0.2.0-alpha-portable-win64.zip)** — Extrayez l’archive et lancez `SpriteEditor.exe`. Aucune installation n’est nécessaire.

L’éditeur enregistre les sprites au format PNG. Conservez le dossier `.spriteeditor` avec les PNG pour retrouver les calques et les sommets des polygones à la réouverture.

**Avant de mettre à jour**, gardez une copie de vos projets si vous prévoyez de revenir à la v0.1.1-alpha. La v0.2.0-alpha lit les anciens calques, mais la v0.1.1-alpha ne lit pas le nouveau format de calques. [Voir les nouveautés](CHANGELOG.md).

## Fonctions principales

- Dessin et sélection sur un canvas avec zoom de 10 % à 6 400 %.
- Les aperçus s’ajustent pour afficher le sprite entier et indiquent leur échelle réelle. La molette zoome et le clic central déplace le canvas, y compris pendant une sélection.
- Le bouton à flèche dans le panneau du dossier de travail permet d’ajouter, d’ouvrir et de retirer des dossiers favoris. La liste est conservée entre les sessions.
- Ouvrez un ou plusieurs fichiers PNG, JPEG (`.jpeg`, `.jpg`) ou WebP avec le bouton **Ouvrir** (`Ctrl+O`) ou par glisser-déposer depuis l’Explorateur Windows. Les modifications des JPEG et WebP s’enregistrent en PNG pour préserver les originaux. Pour les WebP, seule la première image est importée avec le codec WebP de Windows.
- Jusqu’à cinq calques par image, avec visibilité, opacité, renommage et réorganisation.
- Avec **Géométrie** (`P`), placez au moins trois sommets et cliquez sur le premier pour fermer le polygone rempli. Maintenez Maj pour contraindre le segment en cours à huit directions. Sélectionnez le calque créé avec l’outil Géométrie pour déplacer les sommets, y compris ceux des copies miroir. Échap annule le tracé en cours.
- Activez les miroirs horizontal et vertical pour dessiner, déplacer ou transformer une sélection et coller des motifs symétriques. Utilisez les flèches du clavier pour déplacer la sélection d’un pixel.
- Avec l’outil Ligne (`L`), maintenez Maj pour tracer à l’horizontale, à la verticale ou en diagonale à 45°.
- Sélection multiple avec Ctrl + clic ou Maj + clic ; clic droit pour fusionner la sélection ou tous les calques. Ctrl + Z annule la fusion et Ctrl + Y la rétablit.
- Images d’animation, outils de dessin et export en PNG.

La fusion utilise l’apparence visible des calques sélectionnés et place le résultat à la position du calque sélectionné le plus bas. Les calques masqués ne contribuent pas au résultat. Si les calques sélectionnés ne sont pas adjacents, leur fusion peut modifier leur ordre visuel par rapport aux calques intermédiaires.

## Compiler

Le projet utilise C++20, l’API Windows et MinGW-w64. Avec l’environnement UCRT64 de MSYS2 installé dans `C:\msys64`, exécutez depuis PowerShell :

```powershell
.\build.ps1
```

Pour choisir un autre dossier contenant `g++.exe` et `windres.exe` :

```powershell
.\build.ps1 -CompilerBin 'C:\chemin\vers\bin' -OutputPath 'SpriteEditor.exe'
```

Pour produire l’installateur et l’archive portable, installez aussi [Inno Setup](https://jrsoftware.org/inno-setup/downloads), puis lancez `./build-release.ps1` dans PowerShell. Le paramètre `-IsccPath` permet de choisir le compilateur Inno Setup. Les fichiers sont créés dans `dist/`.

Les tests C++ se trouvent dans `tests/`. Les conditions de licence des icônes tierces sont indiquées dans [icons-license.txt](icons-license.txt).
