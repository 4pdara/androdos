# Privacy policy — AndroDos

**This is a translation. The binding text is the Hebrew one: [PRIVACY-POLICY.he.md](PRIVACY-POLICY.he.md).**

**The Hebrew text was approved by a lawyer on 21 December 2026 (according to the owner).** Prepared according to AGENTS.md (the Israeli Privacy Protection Law, including Amendment 13).

Last updated: 24 December 2026. The additions of 23 December (copies of files, reading text aloud, the time an app was last opened, recording video and what the report contains) were approved by a lawyer, according to the owner. Sending marks automatically was added later that day, by the owner’s decision.

## Who we are
AndroDos is a Windows program that runs Android apps in windows on your computer. The database owner and operator: AndroDos. Privacy enquiries: the contact form in the program (the "Report a problem" screen), which goes directly to the AndroDos team.

## What the program itself collects
- **Nothing is sent to us by itself.** The program contains no telemetry, analytics, automatic crash reporting or user identifier that is sent to a server of ours. What reaches us is a problem report that you choose to send (see "Reporting a problem" below), and your marks of apps, if you agreed that they are sent (see "Marks of apps").
- **The data stays on your computer.** Every app installed in AndroDos keeps its data in its own folder on the computer (under `%LOCALAPPDATA%`), isolated by Windows (AppContainer). Apps cannot read the data of other apps. (Except for copies of files that an app saved in a public folder, see "Files that apps save".)
- **An identifier for each app.** Every app gets a random number of its own (`android_id`), as on Android. It is kept only in the app's folder on the computer, and is not sent to us.
- **When an app was last opened.** To put the list of apps in order, AndroDos keeps on your computer when you installed each app and when you last opened it. This is not sent to us, and is deleted when the app is removed.
- **Local logs.** The program writes log files on the computer to diagnose problems. They are not sent anywhere, unless you choose to send them to us in a support enquiry. (Added on 24 December 2026:) A log records what happened while an app was used (screens that opened, faults, and what the app itself writes to its log), so that faults can be found. AndroDos does not log the text that is typed. Details that an app wrote to its log, such as email addresses, passwords, sign-in keys, phone and credit card numbers and positions, are covered before the log is saved, as far as the program recognises them. Logs are deleted after 14 days, when the program opens, or when the app is removed.

## Reporting a problem (only if you choose to send)
- **What is sent:** only what you are shown in the "Report a problem" window before it is sent, and you can leave out any part: the details of the app (name, package, version), the version of Windows and the version of AndroDos, the kind of problem that was detected, a shortened log of the last run and of the last run that failed, and the description you wrote. Your user name, the computer's name and the paths on the computer are replaced with markers before sending. The report does not contain the app file or its data.
- **Sending is optional.** You do not have to send a report, and nothing happens if you do not. You can also save the report to a file instead of sending it.
- **Why:** to diagnose and fix the problem in the app that you reported, and for no other purpose.
- **Where to and for how long:** the report is kept at Cloudflare (a cloud service, servers outside Israel) and is deleted automatically after 90 days. A summary of it (the details of the app and the description you wrote) is opened as an issue in our private repository on GitHub (servers in the USA), and is deleted when the work on it ends and at the latest at the yearly review. Your IP address is not kept.
- **Who has access:** only the AndroDos team that handles problems.

## Marks of apps and the compatibility list (added on 21 December 2026, updated on 23 December 2026)
### Sending your marks (only if you agreed)
- **Sending your marks (optional, and only after you agreed):** the first time you mark an app “Works well”, “Partly works” or “Doesn’t work”, the program asks whether to send us your marks. If you agree, every mark is sent automatically from then on, and so are marks you already made. If you do not agree, your marks are kept only on your computer, and nothing else in the program changes.
- **What is sent with each mark:** the app’s name as it is in your library (if you changed it when you installed the app, the name you chose is sent), the package ID, the version number and the version name, the fingerprint (SHA-256) of the signer’s certificate, your mark, the code of the app’s last failure if you marked that it does not work or partly works (a short code only, for example NATIVE-C0000005 and the name of the library in which it failed), the version of Windows, the version of the AndroDos manager and the version of the engine. No logs, files, app data, user name, computer name or any identifier of you or of the computer are sent.
- **How to stop:** Settings → “Compatibility list” → “Send my marks to AndroDos”. From that moment no marks are sent. You can also send a single mark, by a click, from the app’s details.
- **Why:** to know which apps work in AndroDos, to fix what does not and to update the compatibility list (below), and for no other purpose.
- **Where to and for how long:** the report goes through an AndroDos server at Cloudflare (servers outside Israel) and is opened as an issue in our private repository on GitHub (servers in the USA). Identical reports (the same app, the same version and the same mark) are added to the same issue. To join them, the server keeps at Cloudflare only the number of the issue, with no detail about you. The reports are deleted after 12 months at the latest.
- **IP address:** not kept. The server uses it only to limit the number of reports per minute, after hashing, and does not keep it.
- **Who has access:** only the AndroDos team.

### The compatibility list (downloaded automatically, can be turned off)
- **What happens:** at most once a day the program downloads from an AndroDos server at Cloudflare a list of apps that were tested (package ID, range of versions, fingerprint of the signer, state and date), to show "Tested, works" or "Partly works" beside an app. The list is kept on your computer. This and the check for updates (below) are the only requests of the program to our server that do not start with a press of yours.
- **What is sent:** only an ordinary download request, with no information about your apps and no identifier of yours. The list is compared with your apps on your computer only. As with any connection to the internet, the server receives your IP address in order to reply. We do not keep it; Cloudflare processes it as our infrastructure provider.
- **Where the list comes from:** from automatic tests of AndroDos and from users' marks, with no details of who reported. Your own mark always takes precedence over the list.
- **How to turn it off:** in the settings, on the "Compatibility list" card, turn off "Download the compatibility list". While it is off no request is sent, and the list that was already downloaded is deleted from the computer.

## Program updates (added on 21 December 2026; the addition was approved in advance by a lawyer, according to the owner)
- **What happens:** at most once a day, when the program opens, it asks the AndroDos server at Cloudflare (servers outside Israel) whether there is a new version. If there is, it shows a message. The download and the installation start only after you press a button.
- **What is sent:** only an ordinary request with the version number of the AndroDos that you have installed. No information about your apps, and no name or identifier of you or of the computer, is sent. As with any connection to the internet, the server receives your IP address in order to reply. We do not keep it; Cloudflare processes it as our infrastructure provider.
- **Why:** to offer you fixes and security improvements, and for no other purpose.
- **How to turn it off:** in the settings, on the "Language and updates" card, turn off "Automatic updates". No request is then sent, unless you press "Check for updates now".

## Apps that you run
The apps that you install, such as WhatsApp, browsers or games, belong to third parties. Each one collects information under its own privacy policy, and can access the internet only if you allowed it to. We do not control what they collect and do not receive that information.

As on an Android device, an app sees the computer's language, time zone, battery level and screen size without asking. Files that an app downloads through Android's download manager are recorded only in its own data on this computer, and the download is made directly from the address the app asked for.

### Files that apps save (added on 23 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- When an app saves a file in a public folder, such as "Downloads" or "Pictures", AndroDos keeps a copy of it on your computer, in the folder `Downloads\AndroDos\<app name>`, so that you can open it from Windows. This happens without asking each time.
- The copies stay on your computer and are not sent to us. The app cannot read this folder.
- Other programs on your computer, and a cloud backup service if you turned one on for your Downloads folder, can access these files like any other file in Downloads.
- Removing an app or removing AndroDos does not delete the copies. You can delete them yourself at any time.

### Reading text aloud (added on 23 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- When an app asks to read text aloud, AndroDos passes it to the Windows voices on this computer. AndroDos does not keep the text, does not log it and does not send it anywhere.

## Google services
The program does not include Google services and passes no information to them. If they are added, we will update this policy and give notice in advance.

### microG (only if you turn it on; added on 22 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- microG is an open source replacement for some of Google's services, from an independent project. It is off by default, and then nothing of it is downloaded.
- When you turn it on in the settings, the program downloads it from microG's website (or from GitHub, if the website is not available). The website receives your IP address, as with any download. We receive no information about this.
- While it is on, an app that uses it can make it contact Google's servers. Google then receives your IP address and the details that the request contains, under its own privacy policy.
- **Google account and notifications (added on 24 December 2026):** off, until you agree to it separately.
  - What is sent to Google: microG registers the computer with it, and sends the type of device (AndroDos), the Android version, the language, the time zone, the screen size, the device's capabilities and the IP address. microG adds phone details that it makes up and that are not yours: a device number, a Wi-Fi address and a mobile operator.
  - If you sign in to an account, Google also knows which account it is and which apps use it. You type the password on Google's own page. Google acts under its own privacy policy, and the information goes to its servers, outside Israel too.
  - What is kept and where: the account, the registration and the notifications are kept on your computer, shared by the apps that use microG. We receive none of this.
- **Notifications of closed apps (added on 24 December 2026):** off, until you turn it on separately. microG then runs in the background and starts with Windows, its connection to Google stays open as long as the computer is on, and a closed app that a message comes for starts without a window. No other kind of information is sent, and we receive none of this.
- **How to turn it off:** in the settings, on the "Google services" card. Turning off "Google account and notifications" deletes the accounts and the registration from the computer. Turning off microG deletes its files too. Data that microG kept inside an app before 24 December 2026 stays in the app's folder and is deleted with it.

## The app store (added on 22 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- **What happens:** the store shows apps from F-Droid, an independent repository of free software. Before it is opened for the first time, the program explains this and waits for you to press a button. After that, when you enter the store, it downloads from f-droid.org the list of apps (at most once a day) and the icons that are shown, and when you install an app, its file too.
- **Checking for app updates (added on 24 December 2026):** after you have opened the store once, AndroDos downloads the same lists once a day also when you are not in the store, to tell you about updates of apps. The comparison with your apps is done on your computer, and your list of apps is not sent. When Windows marks the connection as metered, the check waits until you enter the store. An update is downloaded and installed only after you press a button. To turn it off: “Automatic updates” in the settings.
- **What F-Droid sees:** your IP address, the version of AndroDos and which files you downloaded, like any website. We do not receive this information.
- **IzzyOnDroid (added on 24 December 2026):** From 24 December 2026 the store also shows apps from IzzyOnDroid, another independent repository of open source apps, and downloads from apt.izzysoft.de in the same way. It too sees your IP address, the version of AndroDos and the files you downloaded. We do not receive this information.
- **Sites inside the store: APKPure (apkpure.com) (added on 24 December 2026):** After the results in the store you can open the site of APKPure, which does not belong to AndroDos. The page is shown inside AndroDos by the browser component of Windows (Microsoft Edge WebView2). Nothing is sent to the site before you press its button. This is an exception to what is written here about what is not sent. After you press it, the site receives the search words you typed, and sees your IP address, the pages you open and the files you download, as in any browser. Its own cookies, ads and trackers, and those of its partners, apply there, under its privacy policy. Its servers may be outside Israel. The site’s data is kept on your computer, in a folder apart from your own browser, and you can delete it with the button “Clear the site’s data”. The browser component can send Microsoft addresses and details of downloaded files, to check whether they are dangerous (SmartScreen). AndroDos does not read the pages, and we receive no information about your use of the site.
- **What is not sent:** searching and filtering are done on your computer. Your search words, your list of apps or any identifier are not sent.
- **Why:** to show and install apps that you chose. If you have never opened the store, no request is sent.

## Microphone, location, camera and Bluetooth (only if you allow it; added on 22 December 2026; the Hebrew text of that day was approved by a lawyer, according to the owner; the paragraphs on Bluetooth and on an app in the background were added on 23 December 2026)
- **Only with your permission, for each app separately.** An app gets access to the computer's microphone, location or camera only after you have allowed it for that app in an AndroDos window. You do not have to allow it. Without permission, features that depend on them will not work, and the rest of the app will go on working as far as it supports that.
- **Changing your decision.** The decision is kept on your computer only, and you can change it at any time in the app's details in AndroDos.
- **What AndroDos does with the information.** It passes the sound, the location or the picture only to the app you allowed. It does not keep them and does not send them to us.
- **When the microphone is open.** Only while an app you allowed is recording. It closes when the recording stops or when the app closes. If you withdraw the permission during a recording, the microphone closes within about a second and the app receives silence.
- **When the camera is open.** Only when an app you allowed asks for pictures or records video. It closes about two seconds after the app has stopped asking, or when the app closes. If you withdraw the permission while the camera is open, it closes within about a second.
- **Bluetooth.** Only after you have allowed it for an app can that app look for nearby Bluetooth devices, see the devices paired with the computer and which paired headphones are connected, connect to them and exchange data with them. Nearby devices may reveal your location, and health devices may provide medical data. AndroDos does not keep the devices' names, addresses or data and does not send them to us. Withdrawing the permission closes the connections within about a second.
- **An app in the background.** If you chose that an app goes on running after its window is closed, it goes on running, using the internet, showing notifications and using the Bluetooth you allowed, until you close it from its icon beside the clock or in AndroDos. While the window is closed or minimised the camera is off, and the microphone and the location go on only if they were in use when you closed or minimised it. The choice is kept on your computer only.
- **Recording video.** Recording video with sound needs permission for both the camera and the microphone. The video is kept by the app and, if the app saved it in a public folder, also in your Downloads folder.
- **A picture instead of the camera (added on 24 December 2026).** If you chose a picture from your computer for an app instead of the webcam, a copy of it is kept on your computer, only for that app, and the app gets it when it uses the camera. The camera is not opened. The picture is not sent to us, and it is deleted when you go back to the webcam or delete the app’s data.
- **Wi-Fi networks and your home network (added on 24 December 2026).** The names of the Wi-Fi networks around you can tell where you are, so an app gets them only if you allowed it the location. An app that sets up a smart device can ask to connect this computer to the device’s network. AndroDos shows you the network’s name and connects only if you agree, each time anew. When the app is done or closes, the computer goes back to its previous network. AndroDos does not keep names of networks or passwords and does not send them to us. An app with internet access can also reach devices on your home network, as on a phone.
- **Filtered internet (added on 24 December 2026).** If a security certificate of an internet filter, an antivirus program or a workplace was installed on this computer, or a proxy server is set in Windows, apps with internet access trust the certificate and use the proxy, as browsers on the computer do. Whoever runs the filter may see the apps’ traffic, under their own privacy policy. AndroDos installs no certificates and sends us nothing about them or about the proxy.
- **Blocking ads and sites (added on 24 December 2026).** Off, until you choose it. What to block is decided on your computer, by lists that come with the program. AndroDos does not collect the sites you visit, and does not log the names of sites blocked by their kind, only how many requests were blocked. If you turn on the kinds “Adults” or “Fraud and malware” and agree to it, the name of every site that apps turn to, and your IP address, are sent to a service of Cloudflare (servers outside Israel too), which answers whether the site is of that kind. The content of pages is not sent. Cloudflare’s privacy policy applies to this. We do not receive the names. You do not have to agree, and without your agreement these two kinds are simply not blocked. You can turn this off at any time in the settings. If an administrator of the computer locked the blocking, your choice, with your own lists of sites and apps, is also kept in the Windows registry, where other accounts of this computer can read it.
- **What the app does with the information.** The app itself may keep it or send it, under its own privacy policy. If you turned on microG, it may keep the last location in the app's data on the computer.
- **The Windows location service.** The location is determined by Windows. According to Microsoft, while the service is on, location data without identifying details (such as Wi-Fi access points, cell towers and IP address) is sent to it, and it may share it with location providers. Microsoft's privacy policy applies to this. You can turn the service off in the Windows settings.
- **Problem report.** The report contains what the app wrote in its log, so a location may appear in it. The report is shown to you before it is sent, and you can take the logs out of it.

## Notifications (added on 22 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- A new app (for Android 13 and later) shows notifications only after you have allowed it to. You can turn off the notifications of any app in the app's details in AndroDos, and also in the Windows settings.
- The notifications are shown by Windows on your computer. AndroDos does not log what they say and does not send it.

## What is playing (added on 24 December 2026)
- When an app plays, AndroDos gives Windows the title and the artist, so that the buttons of headphones and keyboards reach the app. Windows shows them beside the volume and on the lock screen, and other programs on the computer can read them, as with any player. AndroDos does not log them and does not send them.

## Copy and paste (added on 22 December 2026; the Hebrew text was approved by a lawyer on the same day, according to the owner)
- An app can read text that you copied in Windows only when it asks for it and its window is in front. What it does with the text is subject to its own privacy policy.
- Text that the app marked as sensitive (such as a password) is passed to Windows with a mark that asks not to keep it in the clipboard history and not to sync it to the cloud.
- AndroDos does not log the copied text and does not send it.

## Your rights
- **Seeing and correcting:** since the information is on your own computer, you can see, export and delete it yourself. When you remove the program, you choose whether to delete the data of the apps.
- **Contacting us:** if you gave us information, for example in a support enquiry, you can ask to see it, correct it or delete it through the contact form in the program (the "Report a problem" screen), which goes directly to the AndroDos team. We will reply within 30 days.

## Information security
Every app runs in the AppContainer isolation of Windows, with no access to your personal files outside its own folder, unless you chose a file yourself.

## Changes of this policy
We will give notice in advance, inside the program, of a material change of this policy.
