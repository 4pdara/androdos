# ART: ספריות בסיס מקושרות וחיבור ראשון לבדיקת המנוע

> **הערה (6 בדצמבר 2026):** מסמך זה מתאר שלב מוקדם, ונשמר כתיעוד. מאז, ART וה־Framework המקוריים רצים ב־Windows בתוך AppContainer, כולל מחזור חיי Activity, חלון וקלט, שמירת נתונים, רשת, ספריית NDK והאפליקציה Markor. המצב הנוכחי: [README](../README.md).

**שלב המשך:** [libdexfile/libprofile מקוריות, טעינת DEX ובדיקות התנהגות](ART-DEX-STATUS.md). הדוח להלן נשמר כתיעוד השלב הקודם.

1 בדצמבר 2026. קוד שנבדק: [`3c5e19761fce92856c802b299bb41784fbc57b26`](https://github.com/4pdara/androdos/tree/3c5e19761fce92856c802b299bb41784fbc57b26).
[הרצת הבנייה והבדיקות](https://github.com/4pdara/androdos/actions/runs/46708863782).

**נוצרו ספריות משותפות מקושרות של תלויות ART. עדיין לא נבנה libart,
לא נוצרה Java VM ולא הורץ APK במנוע העצמאי.**

## מה עבר

| תצורה | תוצר | תוצאה |
| --- | --- | --- |
| Linux host x64 | libartbase, libbase, liblog, libziparchive, libartpalette | קישור חמש ספריות ובדיקות שימוש עברו |
| Android ELF x64 / API 35 | libartpalette.so | קישור מול NDK עבר; לא הורצה |
| Android ELF ARM64 / API 35 | libartpalette.so | קישור מול NDK עבר; לא הורצה |
| Windows 2025 x64 | AndroDos.Engine מול ספריית Android מאותה הרצה | בדיקת מבנה ELF עברה; ללא טעינה והרצה |
| Windows 11 ARM64 | AndroDos.Engine מול ספריית Android מאותה הרצה | בדיקת מבנה ELF עברה; ללא טעינה והרצה |

זהו מעבר מקומפילציית קבצים בודדים לתוצרי ספרייה מקושרים. חמש ספריות
ה־host נבנו ממקורות אמיתיים ותלויות אמיתיות, עם `--no-undefined`.
fmt המקורי ו־tinyxml2 נבנו גם כתלויות סטטיות. libc++, zlib ו־libcap
של מארח הבנייה משמשות לבדיקות Linux; הן אינן שכבת תאימות ל־Windows.

גרף המקורות מפורש ומבוסס על Android.bp המוצמד: כל 30 קובצי הייצור
המשותפים ו־Linux של libartbase, 18 קובצי libbase, שמונה קובצי liblog
וחמישה של libziparchive. נוספו פלט מחולל enum operators המקורי וה־flags
המקוריים שנוצרו בשלב הקודם. לא שוחזר כל גרף Soong או כל דגל בנייה שלו.

## מה נבדק בפועל

תוכנית Linux מקושרת לספריות שבנינו ובדקה:
- פענוח מסנן קומפילציה תקין ודחיית ערך לא מוכר.
- כתיבה וקריאה מיושרות דרך MemoryRegion.
- הקצאת MemMap, שינוי להגנת קריאה, איפוס ושחרור.
- קריאה וכתיבה לקובץ ומיפוי קובץ דרך MemMap.
- פענוח רשומה דחוסה ב־ZIP ודחיית קובץ ZIP פגום.

ב־Windows נבנה המנוע הקיים לכל ארכיטקטורה. SHA-256 של ספריית Android
הושווה לדוח הקישור מאותה הרצה, ואז הופעל `inspect-elf`.
התקבלו ELF64, מזהה מכונה 62 ל־x64 או 183 ל־ARM64 ועשרה segments.
הפקודה הזו קוראת ומאמתת מבנה; היא אינה מבצעת טעינה, relocation,
קשירת סמלים, TLS או קריאה לפונקציות Android.

בדיקות קומפילציית מדגם ART הקודמות נשארות נפרדות. כישלון Windows Native
על ממשקי POSIX/מערכת חסרים עדיין קיים, ולכן ה־workflow הכולל עשוי להיות
אדום גם כאשר כל חמש בדיקות הקישור והאינטגרציה החדשות עברו.

## התאמות ותצורה

- קלטי המקור נבדקים מול מלאי הסכומים של העותק המאומת.
- libbase מקבלת `_POSIX_C_SOURCE=200809L`, כדי לחשוף את strerror_r
  לאחר שהמקור המקורי מסיר במכוון את `_GNU_SOURCE`.
- בניית ה־host משתמשת ב־libc++, כמו משפחת ספריית C++ של AOSP.
- יעדי ספריות ART מכבים exceptions ו־RTTI לפי ברירת המחדל של Soong
  ו־art_defaults. תוכנית הבדיקה נפרדת ויכולה לדווח כישלון באמצעות exception.
- נמצא תיקון טיפוסים בכותרת MemoryRegion: המרה מפורשת של PointerSize
  ל־size_t בפרמטר template של בדיקת יישור. התיקון מוחל רק על עותק
  הבנייה של ה־host. מקור וסכום הכותרת המקוריים נשמרים, ולכותרת
  המתקמפלת נמדד סכום נפרד. העותק המאומת נשאר ללא שינוי.
- דגלי aconfig נשארים במצב test המפורש מהשלב הקודם. זו אינה תצורת ייצור.

אין שימוש ב־palette_fake. ספריית palette היא לקוח ה־APEX המקורי גם
בניסוי ה־host. שירות `libartpalette-system.so`, שאליו היא פונה בזמן
קריאה לפונקציה, טרם סופק. בדיקות ה־host אינן מפעילות שירותי palette.

## חוזה המערכת שנמדד בבינארים של Android

לאחר דגלי ART, בשתי הארכיטקטורות נמצאו שבע כניסות מיובאות:

| סמלים | תחום |
| --- | --- |
| dlopen, dlsym, dlerror | טעינת ספריות וחיפוש סמלים |
| __cxa_guard_acquire, __cxa_guard_release | אתחול C++ מסונכרן |
| __cxa_finalize | טיפול במסיימי C++ |
| __android_log_assert | דיווח כישלון קטלני |

הדוחות שומרים גם את גרסאות הסמלים ואת DT_NEEDED. קישור מול NDK אינו
מממש את השירותים האלה ב־Windows. נדרשות גם התלויות שנרשמו: liblog,
libdl, libm, libc++_shared ו־libc, וכן backend של palette שנפתח דינמית.

הצעד המדיד הבא לחיבור המנוע הוא קריאה לפונקציית palette מקורית דרך
טוען ה־ELF המבודד שלנו, עם מימושי Windows אמיתיים לחוזים הדרושים.
בנוסף יש להשלים את libartbase במסלול Android, את libdexfile/libprofile
ואת גרף runtime/compiler המלא, לפני קישור libart ואתחול VM.

## עדויות ושחזור

- [סיכום והיקף האימות](evidence/art-foundation/verified-results.json)
- [ספריות ה־host ובדיקות השימוש](evidence/art-foundation/linux-host.json)
- [Android x64](evidence/art-foundation/android-x64.json)
- [Android ARM64](evidence/art-foundation/android-arm64.json)
- [בדיקת המנוע ב־Windows x64](evidence/art-foundation/windows-x64-inspection.json)
- [בדיקת המנוע ב־Windows ARM64](evidence/art-foundation/windows-arm64-inspection.json)
- [מקורות, פרופיל והוראות שחזור](../art/link/README.md)
- [תיקון הכותרת המפורש](../art/link/host-patches.json)
- [שלב קומפילציית ART ו־APEX הקודם](ART-BRINGUP-STATUS.md)

האימות, ההורדות, הקישור והרצות הבדיקות בוצעו ב־CI. לא נטען לאימות מקומי
עצמאי לאחר ניתוק סביבת המחשב. דוחות JSON נשמרים כאן; קובצי הבינארי,
פקודות המהדר והמקשר, סכומי ELF, פלט המחולל והכותרת המקורית נשמרים
בארטיפקטים של ההרצה למשך 30 יום. הכלים וספריות המארח אינם כולם מוצמדים
בסכומים, ולכן אין הבטחה לתוצר זהה ביט־לביט בכל מחשב.
