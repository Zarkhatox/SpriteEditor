# SpriteEditor

SpriteEditor est un éditeur de pixel art pour Windows, destiné à la création de sprites et de petites animations. Cette première version est une **alpha** : elle peut encore contenir des défauts.

## Télécharger et démarrer

Téléchargez la [dernière préversion](https://github.com/Zarkhatox/SpriteEditor/releases/tag/v0.1.1-alpha) pour Windows 64 bits :

- **Installateur** : lancez `SpriteEditor-v0.1.1-alpha-setup.exe` et suivez les étapes. L’installation concerne l’utilisateur courant et ne demande pas les droits administrateur. La désinstallation est accessible dans les paramètres Windows.
- **Version portable** : extrayez `SpriteEditor-v0.1.1-alpha-portable-win64.zip` et lancez `SpriteEditor.exe`. Aucune installation n’est nécessaire.

L’éditeur enregistre les sprites au format PNG. Les informations de calques sont stockées dans un dossier `.spriteeditor` à côté des images : conservez ce dossier avec les PNG pour retrouver les calques à la réouverture.

## Fonctions principales

- Dessin et sélection sur un canvas avec zoom de 10 % à 6 400 %.
- Jusqu’à cinq calques par image, avec visibilité, opacité, renommage et réorganisation.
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
