# AndroDos

[גרסה בעברית](README.md) | [English version](README.en.md)

AndroDos exécute des applications Android (fichiers APK) directement sous Windows 11 x64. Chaque application a sa propre fenêtre Windows et reste isolée par Windows (AppContainer), sans machine virtuelle ni émulateur.

> La dernière version est la 1.0.0. Cette page est un résumé ; la description complète est en [anglais](README.en.md) et en [hébreu](README.md).

## Télécharger et installer

1. Téléchargez `AndroDos-Setup-…-x64.exe` depuis la page [Releases](https://github.com/4pdara/androdos/releases). Ce fichier installe le programme et son moteur pour l’utilisateur actuel, sans droits d’administrateur.
2. Windows affiche un avertissement SmartScreen, car il n’y a pas encore de certificat commercial de signature : choisissez « Informations complémentaires », puis « Exécuter quand même ».
3. Ouvrez AndroDos depuis le menu Démarrer, puis faites glisser un fichier APK ou un lot (.apkm, .apks, .xapk) dans la fenêtre.

AndroDos est en français, en anglais et en hébreu. La langue est celle de Windows, jusqu’à ce que vous en choisissiez une autre dans les paramètres.

La désinstallation d’AndroDos supprime aussi le moteur et conserve les données des applications.

## Limites actuelles

- Les services Google d’origine (Play Store et ce qui en dépend) ne sont pas inclus. La connexion à un compte Google et les notifications viennent avec microG, désactivé jusqu’à ce que vous l’activiez. Les applications qui en dépendent, dont la plupart des applications bancaires, ne fonctionnent pas ou seulement en partie.
- Les applications conçues uniquement pour ARM 32 bits fonctionnent à titre expérimental : les 17 applications libres essayées sous Windows s’ouvrent et affichent leur écran. Elles sont plus lentes que les autres, et d’autres applications peuvent encore s’arrêter.
- Windows ARM64 viendra après x64.

## Confidentialité, conditions et accessibilité

[Politique de confidentialité](docs/legal/PRIVACY-POLICY.fr.md), [contrat de licence](docs/legal/EULA.fr.md) et [déclaration d’accessibilité](docs/legal/ACCESSIBILITY-STATEMENT.fr.md). Ce sont des traductions : seul le texte en hébreu fait foi.

AndroDos n’envoie aucune télémétrie. Un signalement n’est envoyé que lorsque vous cliquez sur le bouton d’envoi.

© 2026 AndroDos. Tous droits réservés. Les composants open source restent sous leurs propres licences.
