# סקירת כיוון הפרויקט — 5 בדצמבר 2026

> **הערה (6 בדצמבר 2026):** רשימת "מה הושג" להלן נכונה ל־5 בדצמבר. מאז עברו אימות גם מחזור חיי Activity, חלון וקלט, שמירת נתונים, Markor, רשת וספריית NDK במסלול A. המצב הנוכחי: [README](../README.md).

הסקירה בודקת אם הדרך שנבחרה ב־1 בדצמבר מובילה ליעד המוצר: הרצת אפליקציות
Android רגילות על Windows x64, כולל ממשק, קלט, אחסון, רשת ושירותי Google.
זו המלצה הנדסית. ההחלטה על שינוי כיוון היא של בעל הפרויקט.

**החלטת בעל הפרויקט (5 בדצמבר 2026): שני מסלולים במקביל.** קונטיינר Android מעל WSL2
כמסלול המוצר (הועבר לריפו נפרד: [4pdara/androdos-ver.wsl2](https://github.com/4pdara/androdos-ver.wsl2), תוכנית ב־docs/PLAN.md), והפורט הישיר כמסלול מחקר ([RELEASE-X64.md](RELEASE-X64.md)).

## הדרך הנוכחית

[ENGINE-DESIGN.md](ENGINE-DESIGN.md) קובע: בלי מכונה וירטואלית, בלי WSL ובלי
אמולטור. רכיבי AOSP המקוריים (ART, Framework, Skia/HWUI, Minikin) מוסבים לרוץ
כתהליך Windows רגיל בתוך AppContainer. טוען ELF שלנו מריץ קוד NDK.

### מה הושג (מאומת ב־Windows 2022/2025)

- ART המקורי יוצר VM ומריץ Java מ־APK חתום בתוך AppContainer, כולל JNI, GC וחריגות.
- Framework: בניית Activity (בלי מחזור חיים), Looper, משאבים בעברית/RTL, Skia CPU,
  Bitmap/Canvas/Paint, פענוח PNG, גופנים וטקסט בעברית.
- שני APKs מסוג NativeActivity עם קוד NDK בלבד.
- משמעת הנדסית גבוהה: הצמדת מקורות ב־hash, ראיות לכל טענה, בדיקות שלילה לבידוד.

## הבעיה המרכזית

הדרך הזו מחייבת לספק בעצמנו את כל מה שליבת Linux ומערכת Android מספקות לאפליקציה.
בתוכנית אין כרגע מענה לרוב הרכיבים האלה:

| רכיב חסר | למה זה קשה בדרך הנוכחית |
| --- | --- |
| system_server, Binder, ActivityManager, WindowManager, PackageManager | ActivityThread מנוהל דרך Binder על ידי עשרות שירותי מערכת. צריך להסב את system_server ואת Binder ל־Windows, או לממש אותם מחדש (כמו ATL, שעדיין מוגבל אחרי חמש שנים). אין לכך תוכנית בריפו. |
| קוד NDK של אפליקציות | ספריות .so קוראות ישירות ל־syscalls של Linux דרך bionic (futex, epoll, mmap, signals, /proc). זה דורש שכבת תרגום syscalls בסגנון WSL1. Microsoft עצמה עברה מ־WSL1 לליבה אמיתית ב־WSL2 בגלל תאימות וביצועים. |
| GPU | אפליקציות אמיתיות צריכות GLES/Vulkan. כרגע רק ציור CPU. |
| ביצועים | רק המתורגמן של ART, בלי JIT ובלי AOT. |
| WebView, מדיה, רשת | Chromium ו־codecs על המנוע הזה הם פרויקטים בפני עצמם. |
| ספריות ARM בלבד | רוב המשחקים והאפליקציות המסחריות מגיעים עם arm64 בלבד, ואין מתרגם. |
| שירותי Google | GMS דורש רישיון והסמכה מ־Google, בכל דרך. |

קצב: 145 commits בארבעה ימים, וההתקדמות היא ברמת רכיב JNI בודד (עכשיו: טעינת
`fonts.xml`). כל רכיב דורש בנייה מלאה ובדיקת Windows. עד ממשק Activity אמיתי
יש עוד מאות רכיבים כאלה, והם עוד לפני system_server. מועד 9 בדצמבר לאפליקציות
רגילות אינו בר השגה בדרך הזו. הערכה סבירה היא שנים של עבודה, ובסוף תאימות חלקית.

## מה עושים אחרים

- **Google Play Games for PC**: מריץ Android במכונה וירטואלית ודורש Windows
  Hypervisor Platform. [מקור](https://support.google.com/googleplay/answer/11913190?hl=en)
- **Windows Subsystem for Android**: מכונה וירטואלית ב־Hyper-V. התמיכה הופסקה ב־5 במרץ 2025.
  [מקור](https://www.theregister.com/2024/03/05/windows_subsystem_android/)
- **Valve Lepton** (ספטמבר 2026): קונטיינר Android מלא, מבוסס Waydroid, מעל ליבת Linux.
  [מקור](https://mixed-news.com/en/valve-open-sources-lepton-android-container-steam-frame/)
- **Android Translation Layer**: מימוש מחדש של ממשקי Android, עדיין "בשלב מוקדם מאוד".
  [מקור](https://hackaday.com/2025/09/10/a-look-at-not-an-android-emulator)

כל מי שהגיע לתאימות רחבה מריץ מערכת Android אמיתית מעל ליבת Linux אמיתית.

## המלצה

**לשנות את מסלול המוצר**: להריץ AOSP x86_64 שנבנה מהמקור בעצמנו, בתוך מכונה וירטואלית
קלה על Windows Hypervisor Platform. אפשרות אחת היא VMM בקוד פתוח (crosvm או QEMU
עם WHPX). אפשרות אחרת היא ליבת WSL2 עם Binder ותצורה בסגנון Waydroid. בשתי
האפשרויות המנהל שלנו מציג כל אפליקציה כחלון Windows נפרד.

- **עצמאות נשמרת:** אין תלות במנוע Android חיצוני (אמולטור, מכונה וירטואלית או סביבת הרצה של צד שלישי). המערכת נבנית מ־AOSP.
- **מתקבל מיד:** Binder, system_server, מחזור חיים, הרשאות, אחסון, רשת, WebView, JIT/AOT וקוד NDK x86_64.
- **GPU:** virtio-gpu עם gfxstream או ANGLE, הטכנולוגיה של Android Emulator.
- **נשאר פתוח בכל דרך:** תרגום ARM (רכיבי Google קנייניים בתנאי רישיון, או פתרון אחר)
  ושירותי Google (רישיון, או microG כהחלטת מוצר נפרדת).
- **מה נשמר מהעבודה הקיימת:** המנהל ב־C#, קליטת APK ואימות חתימות, הניסיון ב־AppContainer
  (לבידוד תהליך ה־VMM), תשתית CI והוכחות, ובדיקות עברית ו־RTL.
- **מה מוקפא:** פורט ART/Framework ל־Windows עובר לענף מחקר. הוא לא נמחק.

### חלופה: להמשיך בדרך הנוכחית בהיקף מצומצם

לתמוך רק באפליקציות Java/Kotlin בלי NDK ובלי GMS, עם שכבת שירותי מערכת מינימלית
בתוך התהליך. זה אפשרי, אבל זה בדיוק המסלול של ATL: תאימות חלקית, ותחזוקה מול כל
גרסת Android ואפליקציה.

## אם מחליטים לעבור

1. החלטה בכתב: האם VM מותר. ההחלטה הקודמת אסרה VM.
2. אב־טיפוס: AOSP x86_64 (תצורת cuttlefish/virtual device) עולה ב־VM על Windows
   עם WHPX, ומציג את Settings.
3. התקנת APK והרצה של Markor מתוך מטריצת התאימות, כולל קלט עברי ושמירה אחרי
   הפעלה מחדש. זה בדיוק שער M2.
4. חלון לכל אפליקציה, שיתוף קבצים, מתקין ל־Windows 11 נקי.
5. החלטות נפרדות על תרגום ARM ועל שירותי Google.

הפרק "אם מחליטים לעבור" נשמר לתיעוד בלבד.
