# AndroDos — אנדרודוס

[English version](README.en.md)

AndroDos מריץ אפליקציות Android ישירות על Windows x64, בלי מכונה וירטואלית ובלי אמולטור. הריפו הזה הוא **המנוע העצמאי ל־Windows**, ונקרא גם "מסלול מחקר A". זה פרויקט בפיתוח. עדיין אין גרסה להפצה.

> מצב נכון ל־6 בדצמבר 2026. המקור המעודכן ביותר הוא [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md) ו־[RELEASE-X64.md](docs/RELEASE-X64.md). הראיות נשמרות ב־[docs/validation](docs/validation).

## מה זה AndroDos ובמה הוא שונה מאמולטור

אמולטורים ומערכות כמו Windows Subsystem for Android או Google Play Games מריצים מערכת Android שלמה בתוך מכונה וירטואלית. AndroDos עובד אחרת:

- **ART המקורי של Android** (נקודת הייחוס היא Android 16, `android-16.0.0_r1`) נבנה מהמקור כקוד Windows רגיל, ומריץ את קוד ה־Java/Kotlin של האפליקציה.
- **ה־Framework המקורי של Android 16** (‏ActivityThread, ‏ViewRootImpl, ‏Resources, ‏Skia/HWUI במצב CPU, ‏Minikin ו־SQLite) רץ בתוך אותו תהליך.
- **כל אפליקציה רצה כתהליך Windows נפרד בתוך AppContainer**, מנגנון הבידוד של Windows. לכל אפליקציה יש פרופיל ותיקיית נתונים קבועים משלה.
- **שירותי המערכת** ש־Android מספקת בדרך כלל דרך system_server ממומשים כשירותים מקומיים ב־Java, בתוך תהליך האפליקציה ([`art/framework/host/java`](art/framework/host/java)).
- **חלונות וקלט** הם חלונות Win32 רגילים. עכבר, מקלדת ושיטת הקלט של Windows (כולל עברית) מתורגמים לאירועי Android ([`art/windows/java`](art/windows/java), הקבצים `framework_*.cpp`).
- **ספריות NDK** של אפליקציות (קובצי `.so`) נטענות בטוען ELF של AndroDos ([`art/windows/NDK-HOST.md`](art/windows/NDK-HOST.md)).

המנוע אינו משתמש במנוע Android חיצוני (אמולטור, מכונה וירטואלית או סביבת הרצה של צד שלישי). [התכנון המקורי](docs/ENGINE-DESIGN.md).

## שני מסלולים

ב־5 בדצמבר 2026 החליט בעל הפרויקט להריץ שני מסלולים במקביל ([ההחלטה](docs/CODEX-HANDOFF.md#owner-decision--5-december-2026-two-tracks-in-parallel), [הסקירה שקדמה לה](docs/STRATEGY-REVIEW-2026-12-05.md)):

| מסלול | מה הוא | איפה |
| --- | --- | --- |
| A: מנוע Windows עצמאי | ART וה־Framework המקוריים כקוד Windows, בלי VM | הריפו הזה |
| C: קונטיינר | קונטיינר Android (בסגנון Waydroid/Lepton) מעל ליבת WSL2 של Windows | [4pdara/androdos-ver.wsl2](https://github.com/4pdara/androdos-ver.wsl2) |

שני המסלולים פעילים. עד עכשיו רוב ההתקדמות הייתה במסלול A.

## מצב נוכחי: שלבים שעברו אימות

כל שלב בטבלה עבר על Windows Server 2022 ועל Windows Server 2025 x64 בשרתי GitHub Actions. ההרצות לא היו על מחשב פיזי של משתמש.

| שלב | מה הוכח | הרצה | ראיה |
| --- | --- | --- | --- |
| M1: ‏Java ב־Windows | ‏ART המקורי יוצר VM בתוך AppContainer ומריץ Java מ־APK חתום, כולל JNI, חריגות ו־GC | [47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654) | [מסמך](docs/ART-JAVA-WINDOWS-VALIDATION.md), [JSON](docs/validation/windows-art-java-2026-12-03.json) |
| A1: מחזור חיים | ‏Activity חתומה עוברת onCreate עד onDestroy דרך ActivityThread המקורי ושירותי המערכת המקומיים | [47616003163](https://github.com/4pdara/androdos/actions/runs/47616003163) | [JSON](docs/validation/windows-activity-lifecycle-2026-12-06.json), [תכנון](art/framework/ACTIVITY-HOST.md) |
| A2: חלון וקלט | ציור בחלון Win32, לחיצה, טקסט עברי דרך שיטת הקלט, מקשים, שינוי גודל, ריחוף, גלגלת וסגירה (`ui_verified`) | [47641126560](https://github.com/4pdara/androdos/actions/runs/47641126560) | [JSON](docs/validation/windows-window-ui-2026-12-06.json), [תכנון](art/framework/WINDOW-HOST.md) |
| A3: שמירת נתונים | קבצים, SharedPreferences ו־SQLite נשמרים לאורך שלוש הרצות בפרופיל קבוע | [47642767683](https://github.com/4pdara/androdos/actions/runs/47642767683), [47646381429](https://github.com/4pdara/androdos/actions/runs/47646381429) | [JSON](docs/validation/windows-product-run-2026-12-06.json), [JSON של SQLite](docs/validation/windows-sqlite-product-run-2026-12-06.json) |
| M2: אפליקציה אמיתית | ‏Markor 2026.10.0 מ־F-Droid יוצר פתקית עם טקסט עברי, שומר אותה ופותח אותה מחדש בהרצה נוספת. הבדיקה מפעילה את האפליקציה מבחוץ, כמו משתמש | [47676078972](https://github.com/4pdara/androdos/actions/runs/47676078972), אימות חוזר [47697993980](https://github.com/4pdara/androdos/actions/runs/47697993980) | [JSON](docs/validation/windows-markor-m2-acceptance-2026-12-06.json), [JSON של האימות החוזר](docs/validation/windows-markor-m2-requalified-2026-12-06.json) |
| A7 (חלק ראשון): רשת | ‏DNS, ‏TCP ו־HTTPS מ־Java דרך Conscrypt ותעודות ה־CA של Android. בלי הרשאת רשת, Windows חוסם את הבקשה | [47689106264](https://github.com/4pdara/androdos/actions/runs/47689106264) | [JSON](docs/validation/windows-network-https-2026-12-06.json) |
| אבטחה | שמות קצרים בפורמט 8.3 ו־`CanonicalPath` של ART לא חושפים נתיבי Windows אמיתיים | [47689106264](https://github.com/4pdara/androdos/actions/runs/47689106264) | [JSON](docs/validation/windows-network-https-2026-12-06.json) |
| A4 (קבלה ראשונה): קוד NDK | ספריית NDK נטענת ב־`System.loadLibrary` ומריצה pthreads, ‏mmap וקבצים בתוך AppContainer | [47710512928](https://github.com/4pdara/androdos/actions/runs/47710512928) | [JSON](docs/validation/windows-ndk-library-2026-12-06.json), [תכנון](art/windows/NDK-HOST.md) |

כמה הגבלות על הטבלה:
- **הפעלה מחדש של Windows** הודמתה בלבד: הבדיקה מוחקת את רישום פרופיל ה־AppContainer ומריצה שוב. בשרתי CI אי אפשר לאתחל את המחשב, ואתחול אמיתי עדיין לא הוצג.
- ההרצה של SQLite (‏47646381429) הסתיימה בסטטוס "cancelled" רק מפני ששלב Markor חרג ממגבלת הזמן של העבודה. שלב ה־Framework עבר בשני השרתים.
- מלבד Markor, כל השלבים נבדקו על אפליקציית בדיקה חתומה של הפרויקט ([`samples/art-resource`](samples/art-resource)), ולא על אפליקציות מסחריות.

## בעבודה

- **ספריות C++ מעל `libc++_shared.so`**: רוב האפליקציות האמיתיות משתמשות בהן. נוספו חלקים מ־bionic (‏stdio, ‏locale, ‏wchar ועוד). פונקציה שעדיין חסרה עוצרת את התהליך ומדפיסה את שמה. ספריית C++ של הבדיקה מעל `libc++_shared.so` (‏threads, חריגות C++ עם הודעה בעברית, streams) עברה בהרצה [47715847819](https://github.com/4pdara/androdos/actions/runs/47715847819) על Windows 2022 ו־2025 ([ראיה](docs/validation/windows-ndk-cpp-library-2026-12-07.json)); ספריות של אפליקציות אמיתיות (בנקים, WhatsApp) עוד לא נבדקו.
- **מחקר על bionic המקורי** כבסיס לקוד native של אפליקציות.
- **מדידת משאבים**: כל הרצה רושמת זיכרון שיא, זמן CPU וזמן ריצה של תהליך האפליקציה. אלו מדידות בלבד, עדיין בלי ספים.

## מה עוד לא עובד

- WebView ומדיה (שאר A7).
- ‏A5: ‏GPU. הציור כרגע ב־CPU בלבד.
- ‏A6: ביצועים. אין JIT ואין AOT, רק המתורגמן של ART.
- שירותי Google, חנות אפליקציות, מתקין חתום והפצה. הפצה תהיה רק באישור בעל הפרויקט.
- אפליקציות עם קוד ARM בלבד. אין עדיין מתרגם ARM ל־x64.
- תמיכה ב־Windows ARM64 תבוא אחרי x64.
- התאמה מלאה של קובץ ה־Framework הבינארי לבנייה מהמקור לא הוכחה. לפני הפצה נדרשת בנייה מחדש מהמקור ([פרטים](art/framework/README.md)).
- גופן CJK (לא נדרש כרגע).

## החלטות בעל הפרויקט (6 בדצמבר 2026)

הפירוט ב־[CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md):
- **סדר עדיפויות:** אפליקציות בנקים, אחר כך WhatsApp, ‏Waze, ‏Chrome, ושאר האפליקציות. משחקים אחרונים.
- **שפות:** עברית, אנגלית וצרפתית.
- **הפצה:** הפצה ציבורית, בלי חתימת קוד בתשלום של Windows.
- **שירותי Google:** שירותי Google המקוריים, לא microG. המשתמש מתקין אותם בעצמו. הם לא ייכללו במוצר בלי רישיון מ־Google.
- **חנות:** חנות של AndroDos שמקבלת את האפליקציות מ־APKMirror. חוויית שימוש בסגנון Google Play, עם שם וסימנים של AndroDos.
- **Play Integrity:** אימות המכשיר לא מזויף ולא נעקף.

## איך CI מוכיח כל שלב

- השער המלא רץ ב־workflow ‏[`art-dex-windows.yml`](.github/workflows/art-dex-windows.yml) ("Original ART DEX on Windows x64"). הוא בונה את המנוע ואת ART ב־Linux, ואז מריץ אותם על `windows-2022` ועל `windows-2025`. מפעילים אותו ידנית עם קלטי ה־probe (‏`framework_probe`, ‏`resource_probe`, ‏`app_probe` ועוד).
- [`scripts/framework-windows-tests.py`](scripts/framework-windows-tests.py) מריץ את אפליקציית הבדיקה החתומה בשלבי `ANDRODOS_ACTIVITY_HOST` ובמצב המוצר `run-app`, ובודק את התוצאות מבחוץ.
- [`scripts/app-windows-run.py`](scripts/app-windows-run.py) מוריד APKs אמיתיים שנעולים לפי SHA-256 ב־[`art/framework/app-probes.lock.json`](art/framework/app-probes.lock.json). הוא מפעיל אותם מבחוץ, כמו משתמש: לוחץ, מקליד, מצלם את החלון וסוגר אותו.
- התהליך המפעיל מאמת את ה־SID של ה־AppContainer. בדיקות שליליות מוודאות שגישה לקובצי המארח ולאפליקציות אחרות נחסמת.
- כל שלב שעבר נרשם ב־[`docs/validation`](docs/validation) עם מספר ההרצה, ה־commit והתוצאות של כל שרת. הפעלה של הרצה אינה הוכחה. רק הרצה שהסתיימה ונבדקה נחשבת.
- workflows נוספים: [`native-engine.yml`](.github/workflows/native-engine.yml) (בדיקות המנוע ובידוד AppContainer), [`native-apk.yml`](.github/workflows/native-apk.yml) (‏NativeActivity), ‏[`art-vm.yml`](.github/workflows/art-vm.yml) (ART כבסיס ייחוס ב־Linux). ‏[`windows.yml`](.github/workflows/windows.yml) ו־[`release-alpha.yml`](.github/workflows/release-alpha.yml) שייכים לאלפא הישנה ומופעלים ידנית בלבד.

## מבנה הריפו

| נתיב | תוכן |
| --- | --- |
| [`engine`](engine) | המנוע ב־C++20: טוען ELF, ‏AppContainer, ‏Job, ‏TLS, ומצב המוצר `run-app` |
| [`art/windows`](art/windows) | ההסבה של ART ל־Windows: ‏VM, ‏libcore, קבצים, סוקטים, ‏JNI של ה־Framework וחלונות Win32 |
| [`art/framework`](art/framework) | ה־Framework ב־Windows: שירותי מערכת מקומיים, טלאי JNI, קובצי נעילה ומסמכי תכנון (A1, ‏A2) |
| [`art/vm`](art/vm), ‏[`art/link`](art/link) | ‏ART כבסיס ייחוס ב־Linux וקישור ספריות היסוד |
| [`scripts`](scripts) | בנייה, בדיקות והרצות Windows |
| [`samples`](samples) | אפליקציות בדיקה חתומות (‏Java, ‏NDK, ‏NativeActivity) |
| [`docs`](docs) | תיעוד, החלטות וראיות ([`docs/validation`](docs/validation)) |
| [`src`](src), ‏[`tests`](tests), ‏[`packaging`](packaging) | מנהל האפליקציות ב־C# (‏WPF ו־CLI) ובדיקותיו. המנהל מריץ אפליקציות במנוע העצמאי דרך `run-app` (ראו "בנייה והרצה"). ([תיעוד האלפא 0.1](docs/LEGACY-ALPHA.md)) |

## בנייה והרצה

אין עדיין מתקין או גרסה למשתמשים. הפקודות הבאות קיימות בריפו:

בניית המנוע על Windows (נדרשים CMake וכלי C++ של Visual Studio ל־x64):

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release --parallel 2
```

`AndroDos.Engine.exe` בלי פרמטרים מדפיס את הפקודות שלו. מצב המוצר מריץ APK בפרופיל AppContainer קבוע:

```text
AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK.jar FRAMEWORK_SHA256 DATA_ROOT APP_ID [--internet]
```

‏`RUNTIME` ו־`FRAMEWORK.jar` הם תוצרים של בניית ART וה־Framework ב־Linux (cross-build). את התוצרים בונה workflow ‏`art-dex-windows.yml`. הוראות הבנייה נמצאות ב־[`art/windows/vm/README.md`](art/windows/vm/README.md), ‏[`art/windows/java/README.md`](art/windows/java/README.md) ו־[`art/framework/README.md`](art/framework/README.md). ‏`--internet` נותן לאפליקציה הרשאת רשת (`internetClient`).

מנהל האפליקציות (`src/`) מריץ אפליקציות באותה פקודה. בהגדרות (״מנועי הרצה״) בוחרים תיקיית חבילת מנוע שמכילה את `AndroDos.Engine.exe`, את התיקייה `runtime`, את `framework.jar` ואת `framework.jar.sha256` (‏SHA-256 של ה־Framework, ‏64 ספרות הקסדצימליות). ב־CLI: ‏`AndroDos.Cli configure-engine FOLDER`. המנהל מעביר את ה־APK השמור אחרי בדיקת ה־SHA-256 שלו, ‏`DATA_ROOT` הוא התיקייה `data` בפרופיל המנהל ו־`APP_ID` הוא מזהה האפליקציה בספרייה. ‏`--internet` ניתן רק כשה־manifest מבקש `android.permission.INTERNET`. הפלט של המנוע (stdout ו־stderr) נשמר ביומני המנהל ונכלל בדוח התקלה. אריזת החבילה עם המתקין היא חלק מ־M6; עד אז המנהל מודיע שהמנוע לא הוגדר.

## תיעוד נוסף

- [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md): יומן ההתקדמות וההחלטות (באנגלית).
- [RELEASE-X64.md](docs/RELEASE-X64.md): שערי ההפצה ותוכנית A1 עד A8.
- [ARCHITECTURE.md](docs/ARCHITECTURE.md), ‏[ENGINE-DESIGN.md](docs/ENGINE-DESIGN.md): ארכיטקטורה ותכנון. חלקים מהם מתארים שלבים מוקדמים.
- [APP-COMPATIBILITY.md](docs/APP-COMPATIBILITY.md): מטריצת התאימות ושאלות ARM ו־Google.
- [LEGACY-ALPHA.md](docs/LEGACY-ALPHA.md): האלפא 0.1 עם מנועים חיצוניים. האלפא הזו הוצאה מהפיתוח הפעיל ב־2 בדצמבר 2026.
