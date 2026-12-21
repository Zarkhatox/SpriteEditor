# Historique des versions

## v0.2.0-alpha

Cette préversion ajoute les polygones modifiables, étend les outils de symétrie et permet d’ouvrir des images JPEG et WebP.

### Dessin et sélections

- **Géométrie (`P`)** — Placez au moins trois sommets et cliquez sur le premier pour remplir le polygone sur un nouveau calque. Faites glisser les sommets de la forme ou de ses copies miroir pour l’ajuster. Échap annule le tracé en cours.
- **Tracés à 45°** — Avec Ligne (`L`) ou Géométrie, maintenez Maj pour limiter le tracé à huit directions.
- **Symétrie horizontale et verticale** — Les miroirs s’appliquent désormais à la gomme, aux lignes, aux rectangles, aux ellipses, au remplissage, au remplacement de couleur et aux polygones.
- **Sélections et collages** — Faites glisser une sélection ou son reflet pour déplacer l’ensemble. Les flèches du clavier déplacent la sélection d’un pixel à la fois. Les collages conservent leur symétrie après une rotation ou un redimensionnement.

### Ouverture et gestion des fichiers

- **Import multiple** — Ouvrez des PNG, JPEG (`.jpeg`, `.jpg`) et WebP avec **Ouvrir** (`Ctrl+O`) ou déposez-les dans la fenêtre depuis l’Explorateur Windows. Le codec WebP de Windows lit la première image des WebP animés.
- **Originaux préservés** — Pour les JPEG et WebP, l’éditeur propose d’enregistrer les modifications dans un fichier PNG. Un collage en cours reste dans son onglet lors d’un glisser-déposer.
- **Dossiers favoris** — La flèche du panneau de travail permet d’ajouter, d’ouvrir ou de retirer des dossiers favoris. La liste est conservée entre les sessions.
- **Corbeille** — Les documents envoyés à la corbeille depuis le panneau de travail restent ouverts et marqués comme modifiés. Vous pouvez les enregistrer à nouveau. Si le dossier d’une animation a disparu, l’éditeur peut le recréer.

### Affichage et navigation

- Le zoom initial tient compte des dimensions réelles du sprite. Les quatre aperçus affichent l’image entière et indiquent l’échelle effective lorsqu’elle est réduite.
- Pendant le tracé d’une sélection, utilisez la molette pour zoomer et maintenez le bouton central pour déplacer le canevas. Ces commandes fonctionnent aussi au-dessus des aperçus.

### Compatibilité des projets

Conservez le dossier `.spriteeditor` avec vos PNG pour retrouver les calques et les sommets modifiables des polygones. La v0.2.0-alpha lit les anciens calques et les enregistre au format `v4`. La v0.1.1-alpha ne lit pas ce nouveau format. Gardez une copie de vos projets avant de les réenregistrer si vous souhaitez revenir à la version précédente.

## v0.1.1-alpha

- Nom du projet et du dépôt harmonisé en SpriteEditor.
- Installateur Windows par utilisateur avec désinstallation et raccourci dans le menu Démarrer.
- Archive portable Windows 64 bits distincte.

## v0.1.0-alpha

Première version alpha de SpriteEditor pour Windows 64 bits.

- Édition de sprites et d’images d’animation au format PNG.
- Calques avec visibilité, opacité, renommage et réorganisation.
- Sélection et fusion de plusieurs calques ou de tous les calques, avec annulation et rétablissement.
- Interface de renommage simplifiée et icône agrandie dans la barre des tâches.
- Zoom du canvas compris entre 10 % et 6 400 %.
