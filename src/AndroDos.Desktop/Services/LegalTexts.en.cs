namespace AndroDos.Desktop.Services;

/// <summary>The English translation of LegalTexts.cs, paragraph by paragraph.</summary>
internal static class EnglishLegalTexts
{
    public const string Banner =
        "This is a translation. The binding text is the Hebrew one.";

    public const string AccessibilityTitle = "Accessibility statement";
    public const string AccessibilityBody = """
        Last updated: 23 December 2026

        We work to make the AndroDos program accessible to people with disabilities, in line with the Israeli Equal Rights for Persons with Disabilities (Service Accessibility Adjustments) Regulations, 2013, and with the principles of Israeli Standard SI 5568 part 1 at level AA (WCAG 2.2 AA).

        What is accessible in the program:
        • A full right-to-left interface in Hebrew, with technical identifiers, paths and code kept left to right.
        • Full keyboard navigation on every screen and in every window, a logical Tab order, keyboard shortcuts for the main actions (Ctrl+O, Ctrl+F, Ctrl+,, Ctrl+R, Esc, Alt+Right [in English: Alt+Left]) and a clear, prominent focus ring.
        • Support for a light theme, a dark theme and Windows high contrast (the system’s colours are followed automatically).
        • No information is given by colour alone: every compatibility state combines a distinct icon shape and an explicit word in Hebrew.
        • Accessible labels (AutomationProperties) on all buttons, icons, input fields and alerts, for screen readers (Narrator and NVDA).
        • A flexible layout that adapts to magnification of up to 200% (DPI scaling).

        What is still in development, and what the alternative is:
        • The accessibility of the content inside the third-party Android apps that the user installs depends on the developers of those apps and on how far the engine has been developed.
        • A full manual check with the keyboard and with screen readers has not been completed yet. If you run into a problem, contact us and we will offer an alternative.
        • TalkBack and Android’s accessibility services inside apps are not supported yet.
        • The command line interface (AndroDos.Cli) is available as a text alternative for installing, opening and removing apps and for exporting reports.

        To report an accessibility problem or ask for an adjustment:
        • Accessibility enquiries: the contact form in the program (the “Report a problem” screen). We will handle a written enquiry within 60 days, and offer an alternative in the meantime.
        • After we receive a written enquiry about an accessibility problem, we will reply and act to fix it within 60 days, and provide an accessible alternative where needed.
        """;

    public const string PrivacyTitle = "Privacy policy";
    public const string PrivacyBody = """
        Last updated: 24 December 2026 (under the Israeli Privacy Protection Law, including Amendment 13)

        1. The database owner and how to contact us
        • The database owner and operator: AndroDos. Enquiries: the contact form in the program (the “Report a problem” screen).

        2. Collecting as little as possible — everything is kept on your own computer
        • AndroDos works on your computer only. The program does not collect analytics, contains no tracking cookies or advertising pixels, and does not send a list of apps or personal data to an outside server. What can be sent is described in sections 3, 5 and 6.
        • The APK files, the list of apps, the settings and the data of every app are kept only in the local profile folder on your computer (except for copies of files that an app saved in a public folder, see section 12).
        • To put the list of apps in order, AndroDos keeps on your computer when you installed each app and when you last opened it. This is not sent to us, and is deleted when the app is removed.

        3. Problem reports and diagnostic reports (entirely voluntary)
        • You do not have to give us a problem report or a diagnostic report; not giving one does not affect your use of the program.
        • A problem report is created only when you explicitly ask for it, after you have seen the preview, where you can clear any item or save to a local file (.zip) instead of sending.
        • The report contains the details of the app, the version of Windows and the version of AndroDos, the kind of problem that was detected, a shortened log of the last run and of the last run that failed, and the description you wrote.
        • Before the report is created, the program automatically replaces your user name, your computer’s name and personal paths with markers (<user>, <machine>, <UserProfile>, <AndroDos>). The APK file and the app’s data are not in the report.
        • Please note: run logs may contain text that the app itself printed, so we recommend going over the preview before you send it.
        • When you press “Send report”, the report is sent to the AndroDos team and is used only to fix the problem. It is kept at Cloudflare (outside Israel) and deleted after 90 days; a summary of it (the details of the app and the description you wrote) is opened as an issue in a private repository on GitHub (USA). Your IP address is not kept.

        4. Transfer of information and your rights
        • Information goes to servers outside Israel only in a problem report that you sent yourself (section 3), in marks that you agreed to send (section 5), and in the requests for the compatibility list and for updates, which contain nothing about you or your apps. A change of this policy will be published in advance.
        • As on an Android device, an app that you installed sees the computer’s language, time zone, battery level and screen size without asking. Downloads through Android’s download manager are made directly from the address the app asked for, and are recorded only in the app’s own data on the computer.
        • You can look at all the local data through the data and log folders in the settings, export a diagnostic report, and delete an app’s data or remove the program and its data at any time. To ask to see, correct or delete information (we reply within 30 days): the contact form in the program (the “Report a problem” screen).

        5. Marks of apps and the compatibility list (updated on 23 December 2026)
        • Sending your marks (optional, and only after you agreed): the first time you mark an app “Works well”, “Partly works” or “Doesn’t work”, the program asks whether to send us your marks. If you agree, every mark is sent automatically from then on, and so are marks you already made. If you do not agree, your marks are kept only on your computer, and nothing else in the program changes.
        • What is sent with each mark: the app’s name as it is in your library (if you changed it when you installed the app, the name you chose is sent), the package ID, the version number and the version name, the fingerprint (SHA-256) of the signer’s certificate, your mark, the code of the app’s last failure if you marked that it does not work or partly works (a short code only, for example NATIVE-C0000005 and the name of the library in which it failed), the version of Windows, the version of the AndroDos manager and the version of the engine. No logs, files, app data, user name, computer name or any identifier of you or of the computer are sent.
        • How to stop: Settings → “Compatibility list” → “Send my marks to AndroDos”. From that moment no marks are sent. You can also send a single mark, by a click, from the app’s details.
        • Why: to know which apps work, to fix what does not and to update the compatibility list, and for no other purpose.
        • Where to and for how long: through an AndroDos server at Cloudflare (outside Israel) to an issue in our private repository on GitHub (USA). Identical reports are added to the same issue; for that, the server keeps only the number of the issue, with no detail about you. The reports are deleted after 12 months at the latest. Your IP address is not kept (it is used only to limit the rate, after hashing).
        • The compatibility list: at most once a day the program downloads from an AndroDos server at Cloudflare a list of apps that were tested, to show “Tested, works” or “Partly works”. The request contains no information about your apps and no identifier of yours, and the comparison is made on your computer only. The server receives the IP address in order to reply, and does not keep it. Your own mark always takes precedence over the list.
        • How to turn it off: Settings → “Compatibility list” → “Download the compatibility list”. While it is off no request is sent, and the list that was downloaded is deleted from the computer.

        6. Program updates (added on 21 December 2026)
        • At most once a day, when the program opens, it asks the AndroDos server at Cloudflare (outside Israel) whether there is a new version. The download and the installation start only after you press a button.
        • Only the version number of AndroDos is sent. No information about your apps, and no name or identifier of you or of the computer, is sent. The server receives the IP address in order to reply, and does not keep it.
        • How to turn it off: Settings → “Language and updates” → “Automatic updates”. A request is then sent only if you press “Check for updates now”.

        7. microG, only if you turn it on (added on 22 December 2026, updated on 24 December 2026)
        • microG is an open source replacement for some of Google’s services, from an independent project. It is off by default, and then nothing of it is downloaded.
        • When you turn it on, the program downloads it from microG’s website (or from GitHub), and the website receives your IP address, as with any download.
        • While it is on, an app can make it contact Google’s servers. Google then receives the IP address and the details of the request, under its own privacy policy.
        • Google account and notifications (from 24 December 2026): off, until you agree separately. microG then registers the computer with Google and sends the type of device (AndroDos), the Android version, the language, the time zone, the screen size and the device’s capabilities, and phone details that it makes up and that are not yours (a device number, a Wi‑Fi address and an operator). If you sign in to an account, Google also knows which account it is and which apps use it. You type the password on Google’s own page, and the account is kept on your computer only. We receive none of this.
        • Notifications of closed apps (from 24 December 2026): off, until you turn it on separately. microG then runs in the background and starts with Windows, its connection to Google stays open as long as the computer is on, and a closed app that a message comes for starts without a window. No other kind of information is sent, and we receive none of this.
        • How to turn it off: Settings → “Google services”. Turning the account off deletes the accounts and the registration from the computer; turning microG off deletes its files too. Data that microG kept inside an app before 24 December 2026 is deleted with the app.

        8. The store (added on 22 December 2026, updated on 24 December 2026)
        • The store shows apps from F-Droid, an independent repository of free software. Only after you have pressed “Open the store”, and when you enter it, the program downloads from f-droid.org the list (at most once a day), the icons that are shown and the apps that you install.
        • F-Droid sees your IP address, the version of AndroDos and the files you downloaded, like any website. We do not receive this information.
        • From 24 December 2026 the store also shows apps from IzzyOnDroid, another independent repository of open source apps, and downloads from apt.izzysoft.de in the same way. It too sees your IP address, the version of AndroDos and the files you downloaded. We do not receive this information.
        • Searching and filtering are done on your computer only. If you do not enter the store, no request is sent.

        9. Microphone, location, camera and Bluetooth (only if you allow it; added on 22 December 2026, updated on 23 December 2026)
        • Only with your permission, for each app separately. An app gets access to the computer’s microphone, location or camera only after you have allowed it for that app in an AndroDos window. You do not have to allow it. Without permission, features that depend on them will not work, and the rest of the app will go on working as far as it supports that.
        • Changing your decision. The decision is kept on your computer only, and you can change it at any time in the app’s details in AndroDos.
        • What AndroDos does with the information. It passes the sound, the location or the picture only to the app you allowed. It does not keep them and does not send them to us.
        • When the microphone is open. Only while an app you allowed is recording. It closes when the recording stops or when the app closes. If you withdraw the permission during a recording, the microphone closes within about a second and the app receives silence.
        • When the camera is open. Only when an app you allowed asks for pictures or records video. It closes about two seconds after the app has stopped asking, or when the app closes. If you withdraw the permission while the camera is open, it closes within about a second.
        • Bluetooth. Only after you have allowed it for an app can that app look for nearby Bluetooth devices, see the devices paired with the computer and which paired headphones are connected, connect to them and exchange data with them. Nearby devices may reveal your location, and health devices may provide medical data. AndroDos does not keep the devices' names, addresses or data and does not send them to us. Withdrawing the permission closes the connections within about a second.
        • An app in the background. If you chose that an app goes on running after its window is closed, it goes on running, using the internet, showing notifications and using the Bluetooth you allowed, until you close it from its icon beside the clock or in AndroDos. While the window is closed or minimised the camera is off, and the microphone and the location go on only if they were in use when you closed or minimised it. The choice is kept on your computer only.
        • Recording video. Recording video with sound needs permission for both the camera and the microphone. The video is kept by the app and, if the app saved it in a public folder, also in your Downloads folder.
        • A picture instead of the camera (added on 24 December 2026). If you chose a picture from your computer for an app instead of the webcam, a copy of it is kept on your computer, only for that app, and the app gets it when it uses the camera. The camera is not opened. The picture is not sent to us, and it is deleted when you go back to the webcam or delete the app’s data.
        • Wi-Fi networks and your home network (added on 24 December 2026). The names of the Wi-Fi networks around you can tell where you are, so an app gets them only if you allowed it the location. An app that sets up a smart device can ask to connect this computer to the device’s network. AndroDos shows you the network’s name and connects only if you agree, each time anew. When the app is done or closes, the computer goes back to its previous network. AndroDos does not keep names of networks or passwords and does not send them to us. An app with internet access can also reach devices on your home network, as on a phone.
        • Filtered internet (added on 24 December 2026). If a security certificate of an internet filter, an antivirus program or a workplace was installed on this computer, or a proxy server is set in Windows, apps with internet access trust the certificate and use the proxy, as browsers on the computer do. Whoever runs the filter may see the apps’ traffic, under their own privacy policy. AndroDos installs no certificates and sends us nothing about them or about the proxy.
        • Blocking ads and sites (added on 24 December 2026). Off, until you choose it. What to block is decided on your computer, by lists that come with the program. AndroDos does not collect the sites you visit, and does not log the names of sites blocked by their kind, only how many requests were blocked. If you turn on the kinds “Adults” or “Fraud and malware” and agree to it, the name of every site that apps turn to, and your IP address, are sent to a service of Cloudflare (servers outside Israel too), which answers whether the site is of that kind. The content of pages is not sent. Cloudflare’s privacy policy applies to this. We do not receive the names. You do not have to agree, and without your agreement these two kinds are simply not blocked. You can turn this off at any time in the settings. If an administrator of the computer locked the blocking, your choice, with your own lists of sites and apps, is also kept in the Windows registry, where other accounts of this computer can read it.
        • What the app does with the information. The app itself may keep it or send it, under its own privacy policy. If you turned on microG, it may keep the last location in the app’s data on the computer.
        • The Windows location service. The location is determined by Windows. According to Microsoft, while the service is on, location data without identifying details (such as Wi-Fi access points, cell towers and IP address) is sent to it, and it may share it with location providers. Microsoft’s privacy policy applies to this. You can turn the service off in the Windows settings.
        • Problem report. The report contains what the app wrote in its log, so a location may appear in it. The report is shown to you before it is sent, and you can take the logs out of it.

        10. Notifications (added on 22 December 2026)
        • A new app (for Android 13 and later) shows notifications only after you have allowed it to. You can turn off the notifications of any app in the app’s details in AndroDos, and also in the Windows settings.
        • The notifications are shown by Windows on your computer. AndroDos does not log what they say and does not send it.

        11. Copy and paste (added on 22 December 2026)
        • An app can read text that you copied in Windows only when it asks for it and its window is in front. What it does with the text is subject to its own privacy policy.
        • Text that the app marked as sensitive (such as a password) is passed to Windows with a mark that asks not to keep it in the clipboard history and not to sync it to the cloud.
        • AndroDos does not log the copied text and does not send it.

        12. Files that apps save (added on 23 December 2026)
        • When an app saves a file in a public folder, such as “Downloads” or “Pictures”, AndroDos keeps a copy of it on your computer, in the folder Downloads\AndroDos\<app name>, so that you can open it from Windows. This happens without asking each time.
        • The copies stay on your computer and are not sent to us. The app cannot read this folder.
        • Other programs on your computer, and a cloud backup service if you turned one on for your Downloads folder, can access these files like any other file in Downloads.
        • Removing an app or removing AndroDos does not delete the copies. You can delete them yourself at any time.

        13. Reading text aloud (added on 23 December 2026)
        • When an app asks to read text aloud, AndroDos passes it to the Windows voices on this computer. AndroDos does not keep the text, does not log it and does not send it anywhere.
        """;

    public const string TermsTitle = "Terms of use and open source licences";
    public const string TermsBody = """
        Last updated: 23 December 2026

        1. What the service is, and the beta version
        • AndroDos is a desktop program that runs Android APK files in Windows windows, inside isolated AppContainer profiles.
        • This version is a public beta. Google services (Google Play, signing in with Google and push notifications) are not included, and we do not promise that every Android app will work in full.

        2. Where the APK files come from, and safety
        • The program checks the cryptographic signature of the APK file before it is installed, to make sure that the file was not changed after it was signed.
        • A valid signature does not guarantee that the app is safe or legal. Getting APK files from a trustworthy and authorised source is the user’s responsibility.

        3. Liability and governing law
        • Israeli law applies to the use of the program.
        • The program is provided for use at the beta stage; nothing in these terms excludes liability that cannot be waived under Israeli law, and we will work to fix material faults that are reported, as far as possible.
        • A material change of the terms of use will be announced in advance in a clear notice in the program.

        4. Intellectual property and open source
        • AndroDos is not affiliated with Google or Microsoft and does not include their trademarks.
        • The engine and the manager use open source components (including .NET, AOSP/ART and Skia components, under their original licences). The full list of licences is part of the distribution package and opens with the “Open source licences” button.
        • The complete source code of the components under the GNU GPL, GNU LGPL, MPL and FDK AAC licences, including the changes AndroDos made to them, is in the file AndroDos-<version>-third-party-sources.tar.gz next to this version on the AndroDos releases page, free of charge.
        """;

    /// <summary>The words about the beta stage, and what a final version says there (LegalTexts.TermsOf).</summary>
    public static readonly (string, string)[] BetaStage =
    [
        ("Last updated: 23 December 2026", "Last updated: 26 December 2026"),
        ("What the service is, and the beta version", "What the service is"),
        ("This version is a public beta. ", ""),
        ("The program is provided for use at the beta stage; nothing in", "Nothing in")
    ];
}
