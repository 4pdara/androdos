# Politique de confidentialité — AndroDos

**Ceci est une traduction. Seul le texte en hébreu fait foi : [PRIVACY-POLICY.he.md](PRIVACY-POLICY.he.md).**

**Le texte en hébreu a été approuvé par un avocat le 21 décembre 2026 (selon le propriétaire).** Préparé selon AGENTS.md (loi israélienne sur la protection de la vie privée, amendement 13 compris).

Dernière mise à jour : 23 décembre 2026. Les ajouts de ce jour (copies de fichiers, lecture de texte à voix haute, date de la dernière ouverture, enregistrement vidéo et contenu du rapport) ont été approuvés par un avocat, selon le propriétaire. L’envoi automatique des avis a été ajouté plus tard le même jour, sur décision du propriétaire.

## Qui nous sommes
AndroDos est un logiciel pour Windows qui exécute des applications Android dans des fenêtres sur votre ordinateur. Propriétaire de la base de données et exploitant : AndroDos. Demandes concernant la confidentialité : le formulaire de contact du logiciel (écran « Signaler un problème »), qui parvient directement à l’équipe d’AndroDos.

## Ce que le logiciel lui-même collecte
- **Rien ne nous est envoyé tout seul.** Le logiciel ne contient ni télémétrie, ni données d’analyse, ni rapport de plantage automatique, ni identifiant d’utilisateur envoyés à l’un de nos serveurs. Ce qui nous parvient est un rapport de problème que vous choisissez d’envoyer (voir « Signaler un problème » ci-dessous), et vos avis sur les applications, si vous avez accepté leur envoi (voir « Les avis sur les applications »).
- **Les données restent sur votre ordinateur.** Chaque application installée dans AndroDos conserve ses données dans son propre dossier sur l’ordinateur (sous `%LOCALAPPDATA%`), isolé par Windows (AppContainer). Les applications ne peuvent pas lire les données des autres applications. (Sauf les copies des fichiers enregistrés dans un dossier public, voir « Fichiers enregistrés par les applications ».)
- **Un identifiant par application.** Chaque application reçoit son propre numéro aléatoire (`android_id`), comme sur Android. Il est conservé uniquement dans le dossier de l’application sur l’ordinateur, et ne nous est pas envoyé.
- **La date de la dernière ouverture.** Pour trier la liste des applications, AndroDos conserve sur votre ordinateur la date d’installation de chaque application et celle de sa dernière ouverture. Cette information ne nous est pas envoyée, et elle est supprimée quand l’application est retirée.
- **Journaux locaux.** Le logiciel écrit des fichiers journaux sur l’ordinateur pour diagnostiquer les problèmes. Ils ne sont envoyés nulle part, sauf si vous choisissez de nous les envoyer dans une demande d’assistance. (Ajouté le 24 décembre 2026 :) Un journal note ce qui s’est passé pendant l’utilisation d’une application (écrans ouverts, erreurs, et ce que l’application écrit elle-même dans son journal), afin de pouvoir trouver les problèmes. AndroDos n’enregistre pas le texte saisi. Les informations qu’une application a écrites dans son journal, comme les adresses e-mail, les mots de passe, les clés de connexion, les numéros de téléphone et de carte bancaire et les positions, sont masquées avant l’enregistrement, dans la mesure où le logiciel les reconnaît. Les journaux sont supprimés après 14 jours, à l’ouverture du logiciel, ou quand l’application est retirée.

## Signaler un problème (seulement si vous choisissez d’envoyer)
- **Ce qui est envoyé :** uniquement ce que vous voyez dans la fenêtre « Signaler un problème » avant l’envoi, et vous pouvez retirer chaque partie : les informations sur l’application (nom, paquet, version), la version de Windows et celle d’AndroDos, le type de problème détecté, un journal abrégé de la dernière exécution et de la dernière exécution en échec, et la description que vous avez écrite. Le nom d’utilisateur, le nom de l’ordinateur et les chemins sont remplacés par des repères avant l’envoi. Le rapport ne contient ni le fichier de l’application ni ses données.
- **L’envoi est facultatif.** Vous n’êtes pas obligé d’envoyer un rapport, et il ne se passe rien si vous ne le faites pas. Vous pouvez aussi enregistrer le rapport dans un fichier au lieu de l’envoyer.
- **Pourquoi :** pour diagnostiquer et corriger le problème de l’application que vous avez signalée, et pour aucun autre but.
- **Où et pour combien de temps :** le rapport est conservé chez Cloudflare (un service cloud, serveurs hors d’Israël) et supprimé automatiquement après 90 jours. Un résumé (les informations sur l’application et la description que vous avez écrite) est ouvert comme ticket dans notre dépôt privé sur GitHub (serveurs aux États-Unis), et supprimé quand le traitement est terminé, au plus tard lors de la vérification annuelle. Votre adresse IP n’est pas conservée.
- **Qui y a accès :** uniquement l’équipe d’AndroDos qui traite les problèmes.

## Les avis sur les applications et la liste de compatibilité (ajouté le 21 décembre 2026, mis à jour le 23 décembre 2026)
### L’envoi de vos avis (seulement avec votre accord)
- **L’envoi de vos avis (facultatif, et seulement après votre accord) :** la première fois que vous marquez une application « Fonctionne bien », « Fonctionne en partie » ou « Ne fonctionne pas », le logiciel demande s’il peut nous envoyer vos avis. Si vous acceptez, chaque avis est ensuite envoyé automatiquement, ainsi que ceux que vous avez déjà donnés. Si vous refusez, vos avis restent uniquement sur votre ordinateur, et rien d’autre ne change dans le logiciel.
- **Ce qui est envoyé avec chaque avis :** le nom de l’application tel qu’il figure dans votre bibliothèque (si vous l’avez modifié à l’installation, c’est le nom que vous avez choisi), l’identifiant du paquet, le numéro et le nom de version, l’empreinte (SHA-256) du certificat du signataire, votre avis, le code de la dernière panne de l’application si vous avez indiqué qu’elle ne fonctionne pas ou fonctionne en partie (un code court seulement, par exemple NATIVE-C0000005 et le nom de la bibliothèque concernée), la version de Windows, celle du gestionnaire AndroDos et celle du moteur. Aucun journal, fichier, donnée de l’application, nom d’utilisateur, nom d’ordinateur ni identifiant de vous ou de l’ordinateur n’est envoyé.
- **Pour arrêter :** Paramètres → « Liste de compatibilité » → « Envoyer mes avis à AndroDos ». Dès ce moment, aucun avis n’est envoyé. Vous pouvez aussi envoyer un seul avis, par un clic, depuis les détails de l’application.
- **Pourquoi :** pour savoir quelles applications fonctionnent dans AndroDos, corriger ce qui ne fonctionne pas et mettre à jour la liste de compatibilité (ci-dessous), et pour aucun autre but.
- **Où et pour combien de temps :** le rapport passe par un serveur d’AndroDos chez Cloudflare (serveurs hors d’Israël) et est ouvert comme ticket dans notre dépôt privé sur GitHub (serveurs aux États-Unis). Les rapports identiques (même application, même version et même avis) sont ajoutés au même ticket. Pour les réunir, le serveur conserve chez Cloudflare uniquement le numéro du ticket, sans aucune information sur vous. Les rapports sont supprimés au plus tard après 12 mois.
- **Adresse IP :** non conservée. Le serveur l’utilise uniquement pour limiter le nombre de rapports par minute, après hachage, et ne la conserve pas.
- **Qui y a accès :** uniquement l’équipe d’AndroDos.

### La liste de compatibilité (téléchargement automatique, désactivable)
- **Ce qui se passe :** au plus une fois par jour, le logiciel télécharge depuis un serveur d’AndroDos chez Cloudflare une liste d’applications testées (identifiant du paquet, plage de versions, empreinte du signataire, état et date), pour afficher « Testée, fonctionne » ou « Fonctionne en partie » à côté d’une application. La liste est conservée sur votre ordinateur. Avec la recherche de mises à jour (ci-dessous), c’est la seule demande du logiciel à notre serveur qui ne commence pas par un clic de votre part.
- **Ce qui est envoyé :** uniquement une demande de téléchargement ordinaire, sans information sur vos applications et sans identifiant. La comparaison entre la liste et vos applications se fait uniquement sur votre ordinateur. Comme pour toute connexion à internet, le serveur reçoit votre adresse IP pour répondre. Nous ne la conservons pas ; Cloudflare la traite en tant que fournisseur de notre infrastructure.
- **D’où vient la liste :** des tests automatiques d’AndroDos et des avis des utilisateurs, sans information sur leurs auteurs. Votre avis prévaut toujours sur la liste.
- **Pour la désactiver :** dans les paramètres, dans la carte « Liste de compatibilité », désactivez « Télécharger la liste de compatibilité ». Quand l’option est désactivée, aucune demande n’est envoyée et la liste déjà téléchargée est supprimée de l’ordinateur.

## Mises à jour du logiciel (ajouté le 21 décembre 2026 ; ajout approuvé à l’avance par un avocat, selon le propriétaire)
- **Ce qui se passe :** au plus une fois par jour, à son ouverture, le logiciel demande au serveur d’AndroDos chez Cloudflare (serveurs hors d’Israël) s’il existe une nouvelle version. S’il y en a une, il affiche un message. Le téléchargement et l’installation ne commencent qu’après un clic de votre part.
- **Ce qui est envoyé :** uniquement une demande ordinaire avec le numéro de la version d’AndroDos installée chez vous. Aucune information sur vos applications, aucun nom ni identifiant de vous ou de l’ordinateur n’est envoyé. Comme pour toute connexion à internet, le serveur reçoit votre adresse IP pour répondre. Nous ne la conservons pas ; Cloudflare la traite en tant que fournisseur de notre infrastructure.
- **Pourquoi :** pour vous proposer des corrections et des améliorations de sécurité, et pour aucun autre but.
- **Pour les désactiver :** dans les paramètres, dans la carte « Langue et mises à jour », désactivez « Mises à jour automatiques ». Aucune demande n’est alors envoyée, sauf si vous cliquez sur « Rechercher maintenant ».

## Les applications que vous exécutez
Les applications que vous installez, comme WhatsApp, des navigateurs ou des jeux, appartiennent à des tiers. Chacune collecte des informations selon sa propre politique de confidentialité, et n’accède à internet que si vous l’y avez autorisée. Nous ne contrôlons pas ce qu’elles collectent et ne recevons pas ces informations.

Comme sur un appareil Android, une application voit sans le demander la langue, le fuseau horaire, l’état de la batterie et la taille de l’écran de l’ordinateur. Les fichiers qu’une application télécharge par le gestionnaire de téléchargement d’Android sont enregistrés uniquement dans ses propres données sur cet ordinateur, et le téléchargement se fait directement depuis l’adresse demandée par l’application.

### Fichiers enregistrés par les applications (ajouté le 23 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- Quand une application enregistre un fichier dans un dossier public, comme « Téléchargements » ou « Images », AndroDos en garde une copie sur votre ordinateur, dans le dossier `Téléchargements\AndroDos\<nom de l’application>`, pour que vous puissiez l’ouvrir depuis Windows. Cela se fait sans vous demander à chaque fois.
- Les copies restent sur votre ordinateur et ne nous sont pas envoyées. L’application ne peut pas lire ce dossier.
- Les autres programmes de votre ordinateur, et un service de sauvegarde dans le cloud si vous en avez activé un pour le dossier Téléchargements, peuvent accéder à ces fichiers comme à tout fichier des Téléchargements.
- Retirer une application ou désinstaller AndroDos ne supprime pas les copies. Vous pouvez les supprimer vous-même à tout moment.

### Lecture de texte à voix haute (ajouté le 23 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- Quand une application demande de lire un texte à voix haute, AndroDos le transmet aux voix de Windows sur cet ordinateur. AndroDos ne conserve pas le texte, ne l’inscrit pas dans un journal et ne l’envoie nulle part.

## Services Google
Le logiciel ne comprend pas les services Google et ne leur transmet aucune information. S’ils sont ajoutés, nous mettrons cette politique à jour et l’annoncerons à l’avance.

### microG (seulement si vous l’activez ; ajouté le 22 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- microG est une alternative open source à une partie des services Google, issue d’un projet indépendant. Il est désactivé par défaut, et dans ce cas rien n’en est téléchargé.
- Quand vous l’activez dans les paramètres, le logiciel le télécharge depuis le site de microG (ou depuis GitHub, si le site n’est pas disponible). Le site reçoit votre adresse IP, comme pour tout téléchargement. Nous n’en recevons aucune information.
- Quand il est actif, une application qui l’utilise peut l’amener à contacter les serveurs de Google, par exemple pour s’inscrire aux notifications. Google reçoit alors votre adresse IP et les détails que contient la demande, selon sa propre politique de confidentialité.
- **Pour le désactiver :** dans les paramètres, dans la carte « Services Google ». Les fichiers de microG sont supprimés. Les données qu’il a conservées dans chaque application restent dans le dossier de l’application et sont supprimées avec elle.

## La boutique d’applications (ajouté le 22 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- **Ce qui se passe :** la boutique présente des applications de F-Droid, un dépôt indépendant de logiciels libres. Avant la première ouverture, le logiciel l’explique et attend votre clic. Ensuite, quand vous entrez dans la boutique, il télécharge depuis f-droid.org la liste des applications (au plus une fois par jour) et les icônes affichées, et quand vous installez une application, également son fichier.
- **Ce que voit F-Droid :** votre adresse IP, la version d’AndroDos et les fichiers que vous avez téléchargés, comme tout site web. Nous ne recevons pas ces informations.
- **IzzyOnDroid (ajouté le 24 décembre 2026) :** Depuis le 24 décembre 2026, la boutique présente aussi des applications d’IzzyOnDroid, un autre dépôt indépendant d’applications open source, et télécharge de la même façon depuis apt.izzysoft.de. Lui aussi voit votre adresse IP, la version d’AndroDos et les fichiers que vous avez téléchargés. Nous ne recevons pas ces informations.
- **Ce qui n’est pas envoyé :** la recherche et le filtrage se font sur votre ordinateur. Ni les mots recherchés, ni la liste de vos applications, ni aucun identifiant ne sont envoyés.
- **Pourquoi :** pour présenter et installer les applications que vous avez choisies. Si vous n’entrez pas dans la boutique, aucune demande n’est envoyée.

## Micro, position, caméra et Bluetooth (seulement si vous l’autorisez ; ajouté le 22 décembre 2026 ; texte en hébreu de ce jour approuvé par un avocat, selon le propriétaire ; les paragraphes sur le Bluetooth et sur les applications en arrière-plan ont été ajoutés le 23 décembre 2026)
- **Seulement avec votre autorisation, pour chaque application séparément.** Une application n’accède au micro, à la position ou à la caméra de l’ordinateur qu’après que vous l’avez autorisé pour cette application dans une fenêtre d’AndroDos. Vous n’êtes pas obligé d’accepter. Sans autorisation, les fonctions qui en dépendent ne marcheront pas, et le reste de l’application continuera de fonctionner dans la mesure où elle le permet.
- **Changer d’avis.** La décision est conservée uniquement sur votre ordinateur, et vous pouvez la modifier à tout moment dans les détails de l’application dans AndroDos.
- **Ce qu’AndroDos fait de ces informations.** Il transmet le son, la position ou l’image uniquement à l’application que vous avez autorisée. Il ne les conserve pas et ne nous les envoie pas.
- **Quand le micro est ouvert.** Uniquement pendant qu’une application autorisée enregistre. Il se ferme quand l’enregistrement s’arrête ou quand l’application se ferme. Si vous retirez l’autorisation pendant un enregistrement, le micro se ferme en une seconde environ et l’application reçoit du silence.
- **Quand la caméra est ouverte.** Uniquement quand une application autorisée demande des images ou filme. Elle se ferme environ deux secondes après que l’application a cessé d’en demander, ou quand l’application se ferme. Si vous retirez l’autorisation pendant que la caméra est ouverte, elle se ferme en une seconde environ.
- **Bluetooth.** Une application ne peut rechercher les appareils Bluetooth proches, voir ceux associés à l’ordinateur et quels écouteurs associés sont connectés, s’y connecter et échanger des données avec eux qu’après votre autorisation. Les appareils proches peuvent révéler votre position, et les appareils de santé fournir des données médicales. AndroDos ne conserve pas les noms, adresses ou données des appareils et ne nous les envoie pas. Le retrait de l’autorisation ferme les connexions en une seconde environ.
- **Application en arrière-plan.** Si vous avez choisi qu’une application continue après la fermeture de sa fenêtre, elle continue de fonctionner, d’utiliser Internet, d’afficher des notifications et d’utiliser le Bluetooth autorisé, jusqu’à ce que vous la fermiez depuis son icône près de l’horloge ou dans AndroDos. Quand la fenêtre est fermée ou réduite, la caméra est éteinte, et le micro et la position ne continuent que s’ils étaient utilisés au moment où vous l’avez fermée ou réduite. Le choix est conservé uniquement sur votre ordinateur.
- **Enregistrement vidéo.** Filmer avec le son demande l’autorisation pour la caméra et pour le micro. La vidéo est conservée par l’application et, si celle-ci l’a enregistrée dans un dossier public, également dans votre dossier Téléchargements.
- **Ce que l’application fait de ces informations.** L’application elle-même peut les conserver ou les envoyer, selon sa propre politique de confidentialité. Si vous avez activé microG, il peut conserver la dernière position dans les données de l’application sur l’ordinateur.
- **Le service de localisation de Windows.** C’est Windows qui détermine la position. Selon Microsoft, quand le service est actif, des données de localisation sans éléments d’identification (comme les points d’accès Wi-Fi, les antennes-relais et l’adresse IP) lui sont envoyées, et il peut les partager avec des fournisseurs de localisation. La politique de confidentialité de Microsoft s’y applique. Vous pouvez désactiver le service dans les paramètres de Windows.
- **Rapport de problème.** Le rapport contient ce que l’application a écrit dans son journal, et une position peut donc y figurer. Le rapport vous est montré avant l’envoi, et vous pouvez en retirer les journaux.

## Notifications (ajouté le 22 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- Une application récente (pour Android 13 et versions ultérieures) n’affiche des notifications qu’après votre autorisation. Vous pouvez désactiver les notifications de chaque application dans ses détails dans AndroDos, ainsi que dans les paramètres de Windows.
- C’est Windows qui affiche les notifications sur votre ordinateur. AndroDos n’inscrit pas leur contenu dans un journal et ne l’envoie pas.

## Copier et coller (ajouté le 22 décembre 2026 ; texte en hébreu approuvé par un avocat le même jour, selon le propriétaire)
- Une application ne peut lire un texte que vous avez copié dans Windows que lorsqu’elle le demande et que sa fenêtre est au premier plan. Ce qu’elle fait de ce texte dépend de sa propre politique de confidentialité.
- Un texte que l’application a marqué comme sensible (un mot de passe, par exemple) est transmis à Windows avec une marque qui demande de ne pas le garder dans l’historique du Presse-papiers et de ne pas le synchroniser avec le cloud.
- AndroDos n’inscrit pas le texte copié dans un journal et ne l’envoie pas.

## Vos droits
- **Accès et rectification :** comme les informations se trouvent sur votre ordinateur, vous pouvez les voir, les exporter et les supprimer vous-même. Lors de la désinstallation du logiciel, vous choisissez de supprimer ou non les données des applications.
- **Nous contacter :** si vous nous avez fourni des informations, par exemple dans une demande d’assistance, vous pouvez demander à les consulter, à les rectifier ou à les supprimer par le formulaire de contact du logiciel (écran « Signaler un problème »), qui parvient directement à l’équipe d’AndroDos. Nous répondons sous 30 jours.

## Sécurité des informations
Chaque application s’exécute dans l’isolation AppContainer de Windows, sans accès à vos fichiers personnels en dehors de son propre dossier, sauf si vous avez choisi un fichier vous-même.

## Changements de cette politique
Nous annoncerons à l’avance, dans le logiciel, tout changement important de cette politique.
