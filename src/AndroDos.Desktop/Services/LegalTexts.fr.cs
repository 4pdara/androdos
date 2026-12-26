namespace AndroDos.Desktop.Services;

/// <summary>The French translation of LegalTexts.cs, paragraph by paragraph.</summary>
internal static class FrenchLegalTexts
{
    public const string Banner =
        "Ceci est une traduction. Seul le texte en hébreu fait foi.";

    public const string AccessibilityTitle = "Déclaration d’accessibilité";
    public const string AccessibilityBody = """
        Dernière mise à jour : 23 décembre 2026

        Nous veillons à rendre le logiciel AndroDos accessible aux personnes handicapées, conformément au règlement israélien sur l’égalité des droits des personnes handicapées (adaptations d’accessibilité des services) de 2013 et aux principes de la norme israélienne SI 5568 partie 1 au niveau AA (WCAG 2.2 AA).

        Ce qui est accessible dans le logiciel :
        • Une interface complète en hébreu, de droite à gauche, où les identifiants techniques, les chemins et le code restent de gauche à droite.
        • Une navigation entièrement au clavier dans tous les écrans et toutes les fenêtres, un ordre de tabulation logique, des raccourcis clavier pour les actions principales (Ctrl+O, Ctrl+F, Ctrl+,, Ctrl+R, Échap, Alt+Droite [en français : Alt+Gauche]) et un indicateur de focus net et bien visible.
        • La prise en charge d’un thème clair, d’un thème sombre et du contraste élevé de Windows (les couleurs du système sont suivies automatiquement).
        • Aucune information donnée par la couleur seule : chaque état de compatibilité associe une forme d’icône distincte et un mot explicite en hébreu.
        • Des étiquettes accessibles (AutomationProperties) pour tous les boutons, icônes, champs de saisie et alertes, destinées aux lecteurs d’écran (Narrateur et NVDA).
        • Une mise en page souple, adaptée à un agrandissement jusqu’à 200 % (mise à l’échelle DPI).

        Ce qui est encore en développement, et la solution de remplacement :
        • L’accessibilité du contenu des applications Android tierces que l’utilisateur installe dépend des développeurs de ces applications et de l’avancement du moteur.
        • Une vérification manuelle complète au clavier et avec des lecteurs d’écran n’est pas encore terminée. Si vous rencontrez un problème, contactez-nous et nous vous proposerons une solution de remplacement.
        • TalkBack et les services d’accessibilité d’Android ne sont pas encore pris en charge dans les applications.
        • L’interface en ligne de commande (AndroDos.Cli) est disponible comme solution textuelle pour installer, ouvrir et supprimer des applications et pour exporter des rapports.

        Pour signaler un problème d’accessibilité ou demander une adaptation :
        • Demandes concernant l’accessibilité : le formulaire de contact du logiciel (écran « Signaler un problème »). Nous traitons une demande écrite sous 60 jours et proposons entre-temps une solution de remplacement.
        • Après réception d’une demande écrite concernant un problème d’accessibilité, nous répondons et agissons pour le corriger sous 60 jours, et fournissons si nécessaire une solution accessible.
        """;

    public const string PrivacyTitle = "Politique de confidentialité";
    public const string PrivacyBody = """
        Dernière mise à jour : 24 décembre 2026 (selon la loi israélienne sur la protection de la vie privée, amendement 13 compris)

        1. Le propriétaire de la base de données et comment nous contacter
        • Propriétaire de la base de données et exploitant : AndroDos. Demandes : le formulaire de contact du logiciel (écran « Signaler un problème »).

        2. Collecter le moins possible — tout reste sur votre ordinateur
        • AndroDos fonctionne uniquement sur votre ordinateur. Le logiciel ne collecte pas de données d’analyse, ne contient ni cookies de suivi ni pixels publicitaires, et n’envoie ni liste d’applications ni données personnelles à un serveur externe. Ce qui peut être envoyé est décrit aux sections 3, 5 et 6.
        • Les fichiers APK, la liste des applications, les paramètres et les données de chaque application sont conservés uniquement dans le dossier de profil local de votre ordinateur (sauf les copies des fichiers qu’une application a enregistrés dans un dossier public, voir la section 12).
        • Pour trier la liste des applications, AndroDos conserve sur votre ordinateur la date d’installation de chaque application et celle de sa dernière ouverture. Cette information ne nous est pas envoyée, et elle est supprimée quand l’application est retirée.

        3. Rapports de problème et rapports de diagnostic (uniquement si vous le voulez)
        • Vous n’êtes pas obligé de fournir un rapport de problème ou de diagnostic ; ne pas en fournir ne change rien à votre utilisation du logiciel.
        • Un rapport de problème n’est créé qu’à votre demande explicite, après que vous avez vu l’aperçu, où vous pouvez décocher chaque élément ou enregistrer dans un fichier local (.zip) au lieu d’envoyer.
        • Le rapport contient les informations sur l’application, la version de Windows et celle d’AndroDos, le type de problème détecté, un journal abrégé de la dernière exécution et de la dernière exécution en échec, et la description que vous avez écrite.
        • Avant de créer le rapport, le logiciel remplace automatiquement le nom d’utilisateur, le nom de l’ordinateur et les chemins personnels par des repères (<user>, <machine>, <UserProfile>, <AndroDos>). Le fichier APK et les données de l’application ne font pas partie du rapport.
        • Attention : les journaux d’exécution peuvent contenir du texte écrit par l’application elle-même ; nous vous conseillons donc de parcourir l’aperçu avant tout envoi.
        • Quand vous cliquez sur « Envoyer le rapport », le rapport est envoyé à l’équipe d’AndroDos et sert uniquement à corriger le problème. Il est conservé chez Cloudflare (hors d’Israël) et supprimé après 90 jours ; un résumé (les informations sur l’application et la description que vous avez écrite) est ouvert comme ticket dans un dépôt privé sur GitHub (États-Unis). Votre adresse IP n’est pas conservée.

        4. Transfert d’informations et vos droits
        • Des informations ne sont transmises à des serveurs hors d’Israël que dans un rapport de problème que vous avez envoyé vous-même (section 3), dans les avis que vous avez accepté d’envoyer (section 5), et dans les demandes de la liste de compatibilité et de mise à jour, qui ne contiennent rien sur vous ni sur vos applications. Tout changement de cette politique sera publié à l’avance.
        • Comme sur un appareil Android, une application que vous avez installée voit sans le demander la langue, le fuseau horaire, l’état de la batterie et la taille de l’écran de l’ordinateur. Les téléchargements qui passent par le gestionnaire de téléchargement d’Android se font directement depuis l’adresse demandée par l’application, et ne sont enregistrés que dans ses propres données sur l’ordinateur.
        • Vous pouvez consulter toutes les données locales par les dossiers de données et de journaux dans les paramètres, exporter un rapport de diagnostic, et supprimer à tout moment les données d’une application ou désinstaller le logiciel et ses données. Pour une demande d’accès, de rectification ou de suppression (réponse sous 30 jours) : le formulaire de contact du logiciel (écran « Signaler un problème »).

        5. Les avis sur les applications et la liste de compatibilité (mis à jour le 23 décembre 2026)
        • L’envoi de vos avis (facultatif, et seulement après votre accord) : la première fois que vous marquez une application « Fonctionne bien », « Fonctionne en partie » ou « Ne fonctionne pas », le logiciel demande s’il peut nous envoyer vos avis. Si vous acceptez, chaque avis est ensuite envoyé automatiquement, ainsi que ceux que vous avez déjà donnés. Si vous refusez, vos avis restent uniquement sur votre ordinateur, et rien d’autre ne change dans le logiciel.
        • Ce qui est envoyé avec chaque avis : le nom de l’application tel qu’il figure dans votre bibliothèque (si vous l’avez modifié à l’installation, c’est le nom que vous avez choisi), l’identifiant du paquet, le numéro et le nom de version, l’empreinte (SHA-256) du certificat du signataire, votre avis, le code de la dernière panne de l’application si vous avez indiqué qu’elle ne fonctionne pas ou fonctionne en partie (un code court seulement, par exemple NATIVE-C0000005 et le nom de la bibliothèque concernée), la version de Windows, celle du gestionnaire AndroDos et celle du moteur. Aucun journal, fichier, donnée de l’application, nom d’utilisateur, nom d’ordinateur ni identifiant de vous ou de l’ordinateur n’est envoyé.
        • Pour arrêter : Paramètres → « Liste de compatibilité » → « Envoyer mes avis à AndroDos ». Dès ce moment, aucun avis n’est envoyé. Vous pouvez aussi envoyer un seul avis, par un clic, depuis les détails de l’application.
        • Pourquoi : pour savoir quelles applications fonctionnent, corriger ce qui ne fonctionne pas et mettre à jour la liste de compatibilité, et pour aucun autre but.
        • Où et pour combien de temps : par un serveur d’AndroDos chez Cloudflare (hors d’Israël) vers un ticket dans notre dépôt privé sur GitHub (États-Unis). Les rapports identiques sont ajoutés au même ticket ; pour cela, le serveur conserve uniquement le numéro du ticket, sans aucune information sur vous. Les rapports sont supprimés au plus tard après 12 mois. Votre adresse IP n’est pas conservée (elle sert uniquement à limiter la fréquence, après hachage).
        • La liste de compatibilité : au plus une fois par jour, le logiciel télécharge depuis un serveur d’AndroDos chez Cloudflare une liste d’applications testées, pour afficher « Testée, fonctionne » ou « Fonctionne en partie ». La demande ne contient ni information sur vos applications ni identifiant, et la comparaison se fait uniquement sur votre ordinateur. Le serveur reçoit l’adresse IP pour répondre et ne la conserve pas. Votre avis prévaut toujours sur la liste.
        • Pour la désactiver : Paramètres → « Liste de compatibilité » → « Télécharger la liste de compatibilité ». Quand l’option est désactivée, aucune demande n’est envoyée et la liste téléchargée est supprimée de l’ordinateur.

        6. Mises à jour du logiciel (ajouté le 21 décembre 2026)
        • Au plus une fois par jour, à son ouverture, le logiciel demande au serveur d’AndroDos chez Cloudflare (hors d’Israël) s’il existe une nouvelle version. Le téléchargement et l’installation ne commencent qu’après un clic de votre part.
        • Seul le numéro de version d’AndroDos est envoyé. Aucune information sur vos applications, aucun nom ni identifiant de vous ou de l’ordinateur n’est envoyé. Le serveur reçoit l’adresse IP pour répondre et ne la conserve pas.
        • Pour les désactiver : Paramètres → « Langue et mises à jour » → « Mises à jour automatiques ». Une demande n’est alors envoyée que si vous cliquez sur « Rechercher maintenant ».

        7. microG, seulement si vous l’activez (ajouté le 22 décembre 2026, mis à jour le 24 décembre 2026)
        • microG est une alternative open source à une partie des services Google, issue d’un projet indépendant. Il est désactivé par défaut, et dans ce cas rien n’en est téléchargé.
        • Quand vous l’activez, le logiciel le télécharge depuis le site de microG (ou depuis GitHub), et le site reçoit votre adresse IP, comme pour tout téléchargement.
        • Quand il est actif, une application peut l’amener à contacter les serveurs de Google. Google reçoit alors l’adresse IP et les détails de la demande, selon sa propre politique de confidentialité.
        • Compte Google et notifications (depuis le 24 décembre 2026) : désactivé, jusqu’à votre accord séparé. microG enregistre alors l’ordinateur auprès de Google et envoie le type d’appareil (AndroDos), la version d’Android, la langue, le fuseau horaire, la taille de l’écran et les capacités de l’appareil, ainsi que des informations de téléphone qu’il invente et qui ne sont pas les vôtres (un numéro d’appareil, une adresse Wi‑Fi et un opérateur). Si vous vous connectez à un compte, Google sait aussi quel compte et quelles applications l’utilisent. Le mot de passe se saisit sur la page de Google, et le compte est conservé uniquement sur votre ordinateur. Nous ne recevons rien de tout cela.
        • Notifications des applications fermées (à partir du 24 décembre 2026) : désactivé, jusqu’à ce que vous l’activiez séparément. microG fonctionne alors en arrière-plan et démarre avec Windows, sa connexion à Google reste ouverte tant que l’ordinateur est allumé, et une application fermée qui reçoit un message démarre sans fenêtre. Aucun autre type d’information n’est envoyé, et nous ne recevons rien de tout cela.
        • Pour le désactiver : Paramètres → « Services Google ». Désactiver le compte supprime de l’ordinateur les comptes et l’enregistrement ; désactiver microG supprime aussi ses fichiers. Les données que microG a conservées dans une application avant le 24 décembre 2026 sont supprimées avec l’application.

        8. La boutique (ajouté le 22 décembre 2026, mis à jour le 24 décembre 2026)
        • La boutique présente des applications de F-Droid, un dépôt indépendant de logiciels libres. Seulement après que vous avez cliqué sur « Ouvrir la boutique », et quand vous y entrez, le logiciel télécharge depuis f-droid.org la liste (au plus une fois par jour), les icônes affichées et les applications que vous installez.
        • F-Droid voit votre adresse IP, la version d’AndroDos et les fichiers que vous avez téléchargés, comme tout site web. Nous ne recevons pas ces informations.
        • Depuis le 24 décembre 2026, la boutique présente aussi des applications d’IzzyOnDroid, un autre dépôt indépendant d’applications open source, et télécharge de la même façon depuis apt.izzysoft.de. Lui aussi voit votre adresse IP, la version d’AndroDos et les fichiers que vous avez téléchargés. Nous ne recevons pas ces informations.
        • La recherche et le filtrage se font uniquement sur votre ordinateur. Si vous n’entrez pas dans la boutique, aucune demande n’est envoyée.

        9. Micro, position, caméra et Bluetooth (seulement si vous l’autorisez ; ajouté le 22 décembre 2026, mis à jour le 23 décembre 2026)
        • Seulement avec votre autorisation, pour chaque application séparément. Une application n’accède au micro, à la position ou à la caméra de l’ordinateur qu’après que vous l’avez autorisé pour cette application dans une fenêtre d’AndroDos. Vous n’êtes pas obligé d’accepter. Sans autorisation, les fonctions qui en dépendent ne marcheront pas, et le reste de l’application continuera de fonctionner dans la mesure où elle le permet.
        • Changer d’avis. La décision est conservée uniquement sur votre ordinateur, et vous pouvez la modifier à tout moment dans les détails de l’application dans AndroDos.
        • Ce qu’AndroDos fait de ces informations. Il transmet le son, la position ou l’image uniquement à l’application que vous avez autorisée. Il ne les conserve pas et ne nous les envoie pas.
        • Quand le micro est ouvert. Uniquement pendant qu’une application autorisée enregistre. Il se ferme quand l’enregistrement s’arrête ou quand l’application se ferme. Si vous retirez l’autorisation pendant un enregistrement, le micro se ferme en une seconde environ et l’application reçoit du silence.
        • Quand la caméra est ouverte. Uniquement quand une application autorisée demande des images ou filme. Elle se ferme environ deux secondes après que l’application a cessé d’en demander, ou quand l’application se ferme. Si vous retirez l’autorisation pendant que la caméra est ouverte, elle se ferme en une seconde environ.
        • Bluetooth. Une application ne peut rechercher les appareils Bluetooth proches, voir ceux associés à l’ordinateur et quels écouteurs associés sont connectés, s’y connecter et échanger des données avec eux qu’après votre autorisation. Les appareils proches peuvent révéler votre position, et les appareils de santé fournir des données médicales. AndroDos ne conserve pas les noms, adresses ou données des appareils et ne nous les envoie pas. Le retrait de l’autorisation ferme les connexions en une seconde environ.
        • Application en arrière-plan. Si vous avez choisi qu’une application continue après la fermeture de sa fenêtre, elle continue de fonctionner, d’utiliser Internet, d’afficher des notifications et d’utiliser le Bluetooth autorisé, jusqu’à ce que vous la fermiez depuis son icône près de l’horloge ou dans AndroDos. Quand la fenêtre est fermée ou réduite, la caméra est éteinte, et le micro et la position ne continuent que s’ils étaient utilisés au moment où vous l’avez fermée ou réduite. Le choix est conservé uniquement sur votre ordinateur.
        • Enregistrement vidéo. Filmer avec le son demande l’autorisation pour la caméra et pour le micro. La vidéo est conservée par l’application et, si celle-ci l’a enregistrée dans un dossier public, également dans votre dossier Téléchargements.
        • Une image à la place de la caméra (ajouté le 24 décembre 2026). Si vous avez choisi pour une application une image de votre ordinateur à la place de la webcam, une copie en est conservée sur votre ordinateur, uniquement pour cette application, qui la reçoit quand elle utilise la caméra. La caméra n’est pas ouverte. L’image ne nous est pas envoyée, et elle est supprimée quand vous revenez à la webcam ou supprimez les données de l’application.
        • Réseaux Wi-Fi et réseau domestique (ajouté le 24 décembre 2026). Les noms des réseaux Wi-Fi autour de vous peuvent révéler où vous êtes ; une application ne les reçoit donc que si vous lui avez autorisé la position. Une application qui configure un appareil connecté peut demander à connecter cet ordinateur au réseau de l’appareil. AndroDos vous montre le nom du réseau et ne se connecte que si vous acceptez, à chaque fois. Quand l’application a fini ou se ferme, l’ordinateur revient à son réseau précédent. AndroDos ne conserve ni ne nous envoie les noms de réseaux ou les mots de passe. Une application qui a accès à Internet peut aussi atteindre les appareils de votre réseau domestique, comme sur un téléphone.
        • Internet filtré (ajouté le 24 décembre 2026). Si un certificat de sécurité d’un filtre Internet, d’un antivirus ou d’un lieu de travail a été installé sur cet ordinateur, ou si un serveur proxy est réglé dans Windows, les applications qui ont accès à Internet font confiance à ce certificat et utilisent ce proxy, comme les navigateurs de l’ordinateur. L’exploitant du filtre peut voir le trafic des applications, selon sa propre politique de confidentialité. AndroDos n’installe aucun certificat et ne nous envoie rien à leur sujet ni au sujet du proxy.
        • Blocage des publicités et des sites (ajouté le 24 décembre 2026). Désactivé, jusqu’à ce que vous le choisissiez. Ce qui est bloqué est décidé sur votre ordinateur, d’après des listes fournies avec le logiciel. AndroDos ne collecte pas les sites que vous visitez et n’inscrit pas dans le journal les noms des sites bloqués selon leur type, mais seulement le nombre de demandes bloquées. Si vous activez les types « Adultes » ou « Fraude et logiciels malveillants » et donnez votre accord, le nom de chaque site auquel les applications s’adressent et votre adresse IP sont envoyés à un service de Cloudflare (serveurs également hors d’Israël), qui répond si le site est de ce type. Le contenu des pages n’est pas envoyé. La politique de confidentialité de Cloudflare s’applique. Nous ne recevons pas ces noms. Vous n’êtes pas obligé d’accepter, et sans votre accord ces deux types ne sont simplement pas bloqués. Vous pouvez désactiver cela à tout moment dans les paramètres. Si un administrateur de l’ordinateur a verrouillé le blocage, votre choix, avec vos propres listes de sites et d’applications, est aussi conservé dans le registre de Windows, où les autres comptes de cet ordinateur peuvent le lire.
        • Ce que l’application fait de ces informations. L’application elle-même peut les conserver ou les envoyer, selon sa propre politique de confidentialité. Si vous avez activé microG, il peut conserver la dernière position dans les données de l’application sur l’ordinateur.
        • Le service de localisation de Windows. C’est Windows qui détermine la position. Selon Microsoft, quand le service est actif, des données de localisation sans éléments d’identification (comme les points d’accès Wi-Fi, les antennes-relais et l’adresse IP) lui sont envoyées, et il peut les partager avec des fournisseurs de localisation. La politique de confidentialité de Microsoft s’y applique. Vous pouvez désactiver le service dans les paramètres de Windows.
        • Rapport de problème. Le rapport contient ce que l’application a écrit dans son journal, et une position peut donc y figurer. Le rapport vous est montré avant l’envoi, et vous pouvez en retirer les journaux.

        10. Notifications (ajouté le 22 décembre 2026)
        • Une application récente (pour Android 13 et versions ultérieures) n’affiche des notifications qu’après votre autorisation. Vous pouvez désactiver les notifications de chaque application dans ses détails dans AndroDos, ainsi que dans les paramètres de Windows.
        • C’est Windows qui affiche les notifications sur votre ordinateur. AndroDos n’inscrit pas leur contenu dans un journal et ne l’envoie pas.

        11. Copier et coller (ajouté le 22 décembre 2026)
        • Une application ne peut lire un texte que vous avez copié dans Windows que lorsqu’elle le demande et que sa fenêtre est au premier plan. Ce qu’elle fait de ce texte dépend de sa propre politique de confidentialité.
        • Un texte que l’application a marqué comme sensible (un mot de passe, par exemple) est transmis à Windows avec une marque qui demande de ne pas le garder dans l’historique du Presse-papiers et de ne pas le synchroniser avec le cloud.
        • AndroDos n’inscrit pas le texte copié dans un journal et ne l’envoie pas.

        12. Fichiers enregistrés par les applications (ajouté le 23 décembre 2026)
        • Quand une application enregistre un fichier dans un dossier public, comme « Téléchargements » ou « Images », AndroDos en garde une copie sur votre ordinateur, dans le dossier Téléchargements\AndroDos\<nom de l’application>, pour que vous puissiez l’ouvrir depuis Windows. Cela se fait sans vous demander à chaque fois.
        • Les copies restent sur votre ordinateur et ne nous sont pas envoyées. L’application ne peut pas lire ce dossier.
        • Les autres programmes de votre ordinateur, et un service de sauvegarde dans le cloud si vous en avez activé un pour le dossier Téléchargements, peuvent accéder à ces fichiers comme à tout fichier des Téléchargements.
        • Retirer une application ou désinstaller AndroDos ne supprime pas les copies. Vous pouvez les supprimer vous-même à tout moment.

        13. Lecture de texte à voix haute (ajouté le 23 décembre 2026)
        • Quand une application demande de lire un texte à voix haute, AndroDos le transmet aux voix de Windows sur cet ordinateur. AndroDos ne conserve pas le texte, ne l’inscrit pas dans un journal et ne l’envoie nulle part.
        """;

    public const string TermsTitle = "Conditions d’utilisation et licences open source";
    public const string TermsBody = """
        Dernière mise à jour : 23 décembre 2026

        1. Nature du service et version bêta
        • AndroDos est un logiciel de bureau qui exécute des fichiers APK Android dans des fenêtres Windows, à l’intérieur de profils AppContainer isolés.
        • Cette version est une bêta publique. Les services Google (Google Play, connexion avec Google et notifications Push) ne sont pas inclus, et nous ne promettons pas que toutes les applications Android fonctionneront pleinement.

        2. Origine des fichiers APK et sécurité
        • Le logiciel vérifie la signature cryptographique du fichier APK avant l’installation, pour s’assurer que le fichier n’a pas été modifié après sa signature.
        • Une signature valide ne garantit pas que l’application est sûre ou légale. Il incombe à l’utilisateur de se procurer les fichiers APK auprès d’une source fiable et autorisée.

        3. Responsabilité et droit applicable
        • L’utilisation du logiciel est régie par le droit israélien.
        • Le logiciel est fourni pour une utilisation au stade bêta ; rien dans ces conditions n’exclut une responsabilité à laquelle le droit israélien ne permet pas de déroger, et nous nous efforcerons de corriger, dans la mesure du possible, les défauts importants qui nous sont signalés.
        • Tout changement important des conditions d’utilisation sera annoncé à l’avance par un message clair dans le logiciel.

        4. Propriété intellectuelle et open source
        • AndroDos n’est lié ni à Google ni à Microsoft et ne comprend pas leurs marques.
        • Le moteur et le gestionnaire utilisent des composants open source (dont des composants .NET, AOSP/ART et Skia, selon leurs licences d’origine). La liste complète des licences fait partie du logiciel distribué et s’ouvre avec le bouton « Licences open source ».
        • Le code source complet des composants sous licence GNU GPL, GNU LGPL, MPL et FDK AAC, y compris les modifications apportées par AndroDos, se trouve dans le fichier AndroDos-<version>-third-party-sources.tar.gz à côté de cette version, sur la page des versions d’AndroDos, gratuitement.
        """;

    /// <summary>The words about the beta stage, and what a final version says there (LegalTexts.TermsOf).</summary>
    public static readonly (string, string)[] BetaStage =
    [
        ("Dernière mise à jour : 23 décembre 2026", "Dernière mise à jour : 26 décembre 2026"),
        ("Nature du service et version bêta", "Nature du service"),
        ("Cette version est une bêta publique. ", ""),
        ("Le logiciel est fourni pour une utilisation au stade bêta ; rien dans", "Rien dans")
    ];
}
