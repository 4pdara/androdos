# AndroDos — אנדרודוס

[English version](README.en.md)

AndroDos מריץ אפליקציות Android (קובצי APK) ישירות ב־Windows 11 x64: כל אפליקציה בחלון Windows משלה, בבידוד של Windows (AppContainer), בלי מכונה וירטואלית ובלי אמולטור.

> מצב נכון ל־21 בדצמבר 2026. גרסת בדיקה (beta) זמינה ב־[Releases](https://github.com/4pdara/androdos/releases). היא לא מיועדת עדיין להפצה רחבה. יומן ההתקדמות המלא: [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md). שערי ההפצה: [RELEASE-X64.md](docs/RELEASE-X64.md). הראיות: [docs/validation](docs/validation).

## הורדה והתקנה

1. מורידים מ־[Releases](https://github.com/4pdara/androdos/releases) את הקובץ `AndroDos-Setup-…-x64.exe`. הקובץ הזה מתקין גם את התוכנה וגם את המנוע, למשתמש הנוכחי ובלי הרשאות מנהל.
2. Windows יציג אזהרת SmartScreen, כי עדיין אין תעודת חתימה מסחרית. לוחצים "More info" ואז "Run anyway".
3. פותחים את AndroDos מתפריט התחל, גוררים לחלון קובץ APK או באנדל (‎.apkm‏, ‏‎.apks‏, ‏‎.xapk‏) ולוחצים "פתח".

הסרה של AndroDos (בהגדרות Windows, תחת "אפליקציות") מסירה גם את המנוע. הנתונים של האפליקציות נשמרים. הסרה של אפליקציה אחת מתוך AndroDos מוחקת את הנתונים שלה.

## מה עובד

כל הסעיפים האלה נבדקים אוטומטית על Windows Server 2022 ו־2025 ב־GitHub Actions:

- **ציור וקלט:** חלון Win32, עכבר, מקלדת, עברית דרך שיטת הקלט של Windows, גלגלת, שינוי גודל וסגירה.
- **שמירת נתונים:** קבצים, SharedPreferences ו־SQLite נשמרים בין הפעלות, וגם אחרי הפעלה מחדש של Windows (נבדק על מחשב אמיתי).
- **רשת:** DNS, ‏TCP ו־HTTPS (Conscrypt), רק לאפליקציות שמבקשות הרשאת רשת. גם WebView (דרך WebView2 של Windows) ונגינת שמע. נגן המדיה (MediaPlayer) עובד, אבל עדיין לא יציב לגמרי בשרתי הבדיקה.
- **ספריות native:** קובצי `.so` של אפליקציות (x86_64), כולל C++‎, ‏OpenGL ES ו־libc המקורי של Android.
- **GPU:** ציור ב־GPU דרך ANGLE ו־Direct3D 11, עם מעבר אוטומטי לציור במעבד כשצריך.
- **ביצועים:** JIT ו־boot image מקומפל של ART.
- **התאמה ל־Windows:** כל אפליקציה מקבלת שם וסמל משלה בחלון ובשורת המשימות, גודל וחדות לפי הגדרת התצוגה של Windows, והשפה וכיוון הכתיבה (עברית מימין לשמאל) לפי Windows.
- **התקנה:** APK בודד או באנדל (‎.apks‏, ‏‎.apkm‏ ‏מ־APKMirror, ‏‎.xapk‏ מ־APKPure). כל חלק נבדק: חתימה, אותו מפתח ואותה גרסה.
- **תאימות:** 48 מתוך 50 אפליקציות בדיקה מ־F-Droid עוברות את כל הבדיקות בשני השרתים ([רשימה](docs/APP-COMPATIBILITY.md)).
- **בתוכנה:** מצב בהיר, כהה ולפי Windows; דיווח תקלה; וסימון "עובד טוב", "עובד חלקית" או "לא עובד" לכל אפליקציה, עם דיווח "עובד" למפתחים. בשניהם רואים בדיוק מה נשלח לפני השליחה.

- **חדש בבטא 10:**
  - מדיניות הפרטיות והצהרת הנגישות מעודכנות, וקוד המקור של רכיבי הקוד הפתוח מצורף לכל גרסה.
- **מבטא 9:**
  - אפליקציות שהספריות שלהן נבנו רק ל־ARM (64 סיביות) רצות דרך תרגום ([פרטים](docs/ARM-TRANSLATION.md)).
  - אפליקציות נפתחות מהר יותר: עותק אחד של סביבת ההרצה משרת את כולן.
- **מבטא 8:**
  - צילום וידאו עם קול מהמצלמה של המחשב.
  - הקראת טקסט בקולות של Windows, למשל הוראות ניווט.
  - התוכנה כולה עובדת במקלדת ועם קורא מסך.
- **מבטא 7:**
  - מיקרופון, מצלמה ומיקום לאפליקציות, אחרי ש־AndroDos שואל ומאשרים. משנים בפרטי האפליקציה.
  - התראות של אפליקציות כהתראות של Windows, והעתקה והדבקה לשני הכיוונים.
  - אפליקציות ישנות שחתומות רק בשיטה הישנה (v1), מסמכי PDF ואפליקציות native מלאות.
- **מבטא 6:**
  - שמירת קבצים מאפליקציות למחשב, בחלון השמירה של Windows.
  - קישורים מאפליקציות נפתחים בדפדפן של Windows, אחרי אישור.
  - העתקת קבצים מהמחשב לאפליקציה.
  - אפליקציות נפתחות בחלון בגודל טלפון.
  - אימוג'י, סמלים וערבית.
- **מבטא 5:**
  - חנות אפליקציות חופשיות מ־F-Droid ([פרטים](docs/STORE.md)).
  - עדכון AndroDos מתוך התוכנה, רק באישור ורק מקובץ חתום.
  - פתיחת קבצים מהמחשב בחלון הבחירה של Windows.
  - גודל חלון לכל אפליקציה: טלפון, טאבלט, רגיל, מסך מלא או אוטומטי.
  - microG לבחירה, כבוי כברירת מחדל ([פרטים](art/framework/MICROG-HOST.md)).

## מה עוד לא

- **שירותי Google** (Play, כניסה עם Google, התראות) לא כלולים. אפליקציות שתלויות בהם, ובהן רוב אפליקציות הבנקים, לא יעבדו או יעבדו חלקית. אימות המכשיר של Google (Play Integrity) לא מזויף ולא נעקף.
- **אפליקציות ARM של 32 סיביות בלבד** לא רצות. מ־11 אפליקציות ARM שנבדקו, שמונה עברו בשני השרתים; Flauth ו־Helio לא עובדות, ו־MuPDF לא יציבה בציור ב־GPU.
- **התראות** כשהאפליקציה סגורה.
- **חתימת קוד מסחרית** ל־Windows עדיין אין.
- **Windows ARM64** תבוא אחרי x64.

## פרטיות, תנאים ונגישות

- [מדיניות פרטיות](docs/legal/PRIVACY-POLICY.he.md), [תנאי שימוש](docs/legal/EULA.he.md) ו־[הצהרת נגישות](docs/legal/ACCESSIBILITY-STATEMENT.he.md). כולם אושרו על ידי עורך דין (לפי הבעלים) ומוצגים גם בתוכנה.
- התוכנה לא שולחת טלמטריה. דיווח תקלה ודיווח "עובד" נשלחים רק בלחיצה. רשימת התאימות ובדיקת הגרסה החדשה יורדות פעם ביום, ואפשר לכבות אותן בהגדרות. החנות מתחברת ל־F-Droid רק אחרי שפותחים אותה ומאשרים.
- רשימת הבדיקות לפני השקה: [LAUNCH-CHECKLIST.md](docs/legal/LAUNCH-CHECKLIST.md).

## איך זה עובד

- **ART המקורי של Android** (נקודת הייחוס: Android 16, `android-16.0.0_r1`) נבנה מהמקור כקוד Windows ומריץ את קוד ה־Java/Kotlin של האפליקציה.
- **ה־Framework המקורי של Android 16** (‏ActivityThread, ‏ViewRootImpl, ‏Resources, ‏HWUI, ‏Minikin, ‏SQLite) רץ בתוך תהליך האפליקציה.
- **שירותי המערכת** ש־Android מספקת דרך system_server ממומשים כשירותים מקומיים ב־Java ([`art/framework/host/java`](art/framework/host/java)).
- **כל אפליקציה היא תהליך Windows נפרד בתוך AppContainer**, עם פרופיל ותיקיית נתונים קבועים משלה. גישה לקובצי המשתמש ולאפליקציות אחרות נחסמת, וזה נבדק בכל הרצה.
- **ספריות NDK** נטענות בטוען ELF של AndroDos ([`art/windows/NDK-HOST.md`](art/windows/NDK-HOST.md)).
- **מנהל האפליקציות** (C#‏, WPF) מתקין, מאמת ומריץ אפליקציות דרך מצב המוצר של המנוע, `run-app`.

## איך CI מוכיח כל שלב

- השער המלא, [`art-dex-windows.yml`](.github/workflows/art-dex-windows.yml), בונה את ART, ה־Framework והמנוע, ומריץ אותם על `windows-2022` ועל `windows-2025`. הבדיקות מפעילות אפליקציות מבחוץ, כמו משתמש: לוחצות, מקלידות (גם בעברית), מצלמות את החלון וסוגרות אותו.
- מטריצת האפליקציות ([`app-matrix-windows.yml`](.github/workflows/app-matrix-windows.yml)) מריצה 50 אפליקציות מ־F-Droid, נעולות לפי SHA-256 ולפי החותם, ב־CPU וב־GPU.
- [`installer-windows.yml`](.github/workflows/installer-windows.yml) בונה וחותם את מתקין המנוע ובודק התקנה נקייה, שדרוג, חזרה לאחור והסרה.
- [`windows.yml`](.github/workflows/windows.yml) בונה את המנהל ואת קובץ ההתקנה האחד, ובודק על שרת נקי: התקנה, מציאת המנוע, הרצת אפליקציה ובאנדל דרך המנהל, והסרה.
- [`release-alpha.yml`](.github/workflows/release-alpha.yml) מפרסם גרסת בדיקה רק מקבצים שעברו את כל אלה ותואמים ל־SHA-256 נעול.
- כל שלב שעבר נרשם ב־[`docs/validation`](docs/validation) עם מספר ההרצה, ה־commit והתוצאה בכל שרת.

## מבנה הריפו

| נתיב | תוכן |
| --- | --- |
| [`engine`](engine) | המנוע ב־C++20: טוען ELF, ‏AppContainer, ‏Job, ‏TLS ומצב המוצר `run-app` |
| [`art/windows`](art/windows) | ההסבה של ART ל־Windows: ‏VM, ‏libcore, קבצים, סוקטים, ‏JNI של ה־Framework וחלונות Win32 |
| [`art/framework`](art/framework) | ה־Framework ב־Windows: שירותי מערכת מקומיים, קובצי נעילה ומסמכי תכנון |
| [`src`](src), [`tests`](tests), [`packaging`](packaging) | מנהל האפליקציות (‏WPF ו־CLI), הבדיקות שלו וסקריפטי ההתקנה |
| [`services/report-relay`](services/report-relay) | שרת הדיווחים (Cloudflare Worker): דיווחי תקלה, דיווחי "עובד" ורשימת התאימות |
| [`scripts`](scripts) | בנייה, בדיקות והרצות Windows |
| [`samples`](samples) | אפליקציות בדיקה חתומות |
| [`docs`](docs) | תיעוד, החלטות, מסמכים משפטיים, עיצוב ([`docs/ui`](docs/ui)) וראיות |

## תיעוד נוסף

- [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md): יומן ההתקדמות וההחלטות (באנגלית).
- [RELEASE-X64.md](docs/RELEASE-X64.md): שערי ההפצה (M0 עד M7).
- [INSTALLER.md](docs/INSTALLER.md), [BUNDLES.md](docs/BUNDLES.md): המתקין והתקנת באנדלים.
- [APP-COMPATIBILITY.md](docs/APP-COMPATIBILITY.md): מטריצת התאימות.
- [GOOGLE-SERVICES.md](docs/GOOGLE-SERVICES.md): שירותי Google.
- [ARCHITECTURE.md](docs/ARCHITECTURE.md), [ENGINE-DESIGN.md](docs/ENGINE-DESIGN.md): ארכיטקטורה ותכנון. חלקים מהם מתארים שלבים מוקדמים.

© 2026 AndroDos. כל הזכויות שמורות. רכיבי קוד פתוח כפופים לרישיונות שלהם.
