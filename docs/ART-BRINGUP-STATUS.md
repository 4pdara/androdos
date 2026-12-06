# ART: ניסיון בנייה ישיר ותוצאות בפועל

> **הערה (6 בדצמבר 2026):** מסמך זה מתאר שלב מוקדם, ונשמר כתיעוד. מאז, ART וה־Framework המקוריים רצים ב־Windows בתוך AppContainer, כולל מחזור חיי Activity, חלון וקלט, שמירת נתונים, רשת, ספריית NDK והאפליקציה Markor. המצב הנוכחי: [README](../README.md).

**שלב המשך שהושלם:** [יצירת ART VM והרצת Java אמיתית מתוך APK ב־Linux](ART-VM-STATUS.md). הדוח להלן נשמר כתיעוד שלב קודם.

**שלב המשך:** [libdexfile/libprofile מקוריות, טעינת DEX ובדיקות התנהגות](ART-DEX-STATUS.md). הדוח להלן נשמר כתיעוד השלב הקודם.

**שלב נוסף הושלם:** [קישור ספריות הבסיס ובדיקת ספריות Android במנוע Windows](ART-FOUNDATION-STATUS.md).
הדוח להלן מתעד את שלב קומפילציית המדגם הקודם.

1 בדצמבר 2026. קוד שנבדק: [`d8da83d00c1933798a5c64248f2e550c2c09111a`](https://github.com/4pdara/androdos/tree/d8da83d00c1933798a5c64248f2e550c2c09111a). [הרצת הבנייה](https://github.com/4pdara/androdos/actions/runs/46704540473).

## מה השתנה

נוספה סביבת בנייה ניסויית שמקמפלת קוד אמיתי של ART מתוך commit
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3`, נקודת הייחוס Android 16 r1.
היא משתמשת בעץ הייצור של ART ובתלויות מקור מוצמדות: 14 ארכיונים לפי
סכומי תוכן קנוניים, ועוד 66 קובצי מקור מוצמדים עבור xsdc, סכמת APEX
ותלות Apache Commons CLI 1.2. בסך הכול 3,807 קובצי מקור מאומתים בעותק
הבנייה. זה אינו checkout מלא של AOSP/Soong.

מופעלת קומפילציה של 12 קובצי ליבה בכל תצורה: dalvikvm, Runtime, Thread,
קוד פלטפורמה של threads/runtime/monitor, JavaVMExt, MemMap, mutex,
sigchain, native bridge ו־palette. הפקודות, השגיאות וסכומי האובייקטים נשמרים.

**זהו ניסוי קומפילציה של קבצים נבחרים. עדיין לא בוצעו בנייה וקישור מלאים
של libart, לא נוצרה Java VM ולא הורץ APK.** מספר הקבצים שעברו אינו אחוז
השלמה של ART או מדד תאימות וביצועים לאפליקציות.

## התוצאות

| תצורה | קובצי מדגם ART | מימושי APEX שהתקמפלו | בדיקת APEX בפועל | קבועי layout |
| --- | ---: | ---: | --- | ---: |
| Linux host x64 | 12/12 | 2/2 | עברה | 176 |
| Android ELF x64 / API 35 | 12/12 | 2/2 | לא הורצה: בנייה צולבת | 176 |
| Windows 2025 x64 / ClangCL | 0/12 | 2/2 | עברה | 0 |
| Windows 11 ARM64 / ClangCL | 0/12 | 2/2 | עברה | 0 |

החסם הקודם במסלול Android ELF נפתר: המדגם עלה מ־11/12 ל־12/12.
שתי יחידות APEX נוספות נספרות בנפרד ואינן מרחיבות את מדגם ART ל־runtime מלא.

ב־Linux התקמפל גם `runtime.cc`, כולל בדיקות ה־static_assert שלו מול
176 הגדרות ה־layout שנוצרו. זהו אימות קומפילציה; הקוד לא הופעל כ־VM.

ב־Android ELF התקמפל גם `runtime/runtime.cc`, לאחר הפקת הכותרת האמיתית
`com_android_apex.h` ומימושיה באמצעות xsdc המקורי וסכמת APEX המקורית.
נתיב כותרת מקורית נוספת, odr_statslog, הושלם מתוך עץ ART ונשמר בדוח הניסיונות.

ב־Windows Native כל 12 הקבצים עדיין חסומים על ממשקי מערכת, בעיקר
`dlfcn.h`, `unistd.h`, `pthread.h`, `sys/cdefs.h` ו־`siginfo_t`.
אין כאן backend מותאם ל־Windows או הצלחת ART על Windows. הצלחת רכיב
מטא־דאטת APEX ב־Windows נבדקה בנפרד ואינה משנה את החסמים האלה.

Linux משמש מארח בנייה ובסיס השוואה. במסלול Android משתמשים ב־NDK אמיתי
עם יעד ELF x64/API 35, בדגלי ART_TARGET/ART_TARGET_ANDROID ובקובצי
הפלטפורמה של Android. אין כאן הפעלת WSL, אמולטור או Android VM במוצר.

בדיקת Windows Native היא ניסוי PE מול Windows SDK ו־ClangCL. אין בה
backend מותאם ל־Windows, והיא אינה בדיקת טעינה של ART בתוך טוען ה־ELF
שבנינו. כישלונה אינו מוכיח ש־ART אינו ניתן להעברה ל־Windows.

## תוצרי הבנייה המקוריים

הקוד המקורי `asm_defines.cc` מתקמפל ל־assembly של היעד. הסקריפט המקורי
`make_header.py` מפיק ממנו כותרת עם offsets שנגזרו מפריסת המבנים
האמיתית. ההפקה נעשית בנפרד ל־Linux ול־Android ELF, ללא הזנת offsets ידנית.

בנוסף הורד והורץ aconfig המקורי מ־prebuilts/build-tools ב־commit מוצמד,
אחרי בדיקת SHA-256. הוא יצר כותרת ומימוש C++ מתוך art-flags.aconfig
המקורי במצב **test** מפורש. לא סופקו ערכי release; זו אינה תצורת ייצור.

הפרופיל כולל כתובת בסיס 0x70000000 לפי Soong, בחירת CMC/TLAB/generational,
page-size agnostic ו־stack gaps של 8192 בתים לפי build/art.go. רשימת
הדגלים מתועדת. היא אינה משחזרת את כל תצורת Soong.

מחולל שלישי, xsdc, נבנה מקוד Java מקורי ללא שינוי. 66 קלטיו מוצמדים
ל־commits, גדלים, Git blob IDs ו־SHA-256. הוא מופעל עם package, writer,
tinyxml ו־root כפי שמוגדר במודול `apex-info-list-tinyxml` המקורי.
שני מימושי C++ שהופקו התקמפלו בכל ארבע התצורות.

בשלוש תצורות ה־host קושר רכיב APEX עם tinyxml2 המקורי והופעלו בדיקות
שקוראות שני מודולים, מאמתות שדות חובה ורשות, כותבות וקוראות מחדש,
ודוחות XML פגום ושורש שגוי. זהו parser שאינו מאמת XSD מלאה, כפי שמוגדר
במחולל המקורי; לא סופק שירות APEX. במסלול Android ELF לא הורץ התוצר.
שבע בדיקות אימות קלט עברו מקומית וב־CI, כולל שינוי תוכן בגודל זהה,
קלט קטוע, SHA-256 שגוי, מטמון ששונה ונתיב מעבר.

שתי התאמות host מפורשות מטפלות ב־glibc חדש: constexpr הפך ל־const בגודל
מחסנית האותות, ונוסף cast ל־size_t בהשמת PTHREAD_STACK_MIN. המקור המוצמד
נשמר, ונבנה עותק מותאם עם סכום נפרד. מקורות Android לא נערכו.

כותרת ART חסרה מתווספת לנתיבי החיפוש רק כשנמצא לה קובץ מקורי יחיד בעותק
המאומת, במספר ניסיונות תחום. כל שינוי נתיב וכל ניסיון נשמרים בדוח. מנגנון
זה אינו מייצר כותרות חסרות ואינו מספק שירותי מערכת.

## המשמעות להמשך

ב־Native Windows, dlfcn, unistd, pthread ו־siginfo אינם חלק מהחוזה שמספק
Windows SDK. דרושים חוזי טעינה, זיכרון, אותות ותהליכונים מתאימים. הוספת
הצהרות בלבד לא תספק את ההתנהגות. בניסוי הזה לא השתמשנו בכותרות ה־bionic
המצומצמות של מנוע הבדיקה כתחליף למימוש ART.

מסלול Android ELF עדיין מחייב השלמת גרף הבנייה וקישור אמיתי, תוצרי
גנרציה ותצורה עקבית. לאחר הפקת הספריות נוכל לבדוק את הסמלים,
relocations, TLS וממשקי המערכת שלהן מול הטוען. הצלחת קומפילציה אינה
הוכחת טעינה או הרצה ב־Windows.

סדר ההמשך הוא:
1. להשלים את גרף המקורות והגנרציה שמעבר למדגם: מודולי runtime/compiler,
   art-apex-cache-info, מפענח mterp, libartbase/libdexfile/libprofile ותלויות
   המערכת; לקשר libart בתצורת bootstrap מוגדרת ולבדוק סמלים לא פתורים.
   הפקת APEX והצלחת המדגם בשלב הנוכחי אינן משלימות את גרף Soong.
2. להכין boot classpath תואם, ליצור VM דרך JNI_CreateJavaVM ולטעון DEX
   שמחזיר 42. להפריד בין הצלחה על Linux לבין הרצה בתוך AndroDos ב־Windows.
3. להתקדם למחזור חיים של APK, פריים וקלט אחרי הרצת Java אמיתית.

קוד המנוע העצמאי לא השתנה במסגרת הניסוי. 50 בדיקות התשתית הקודמות
נשמרות כעדויות לשלב ההוא, ואינן בדיקות ART או אפליקציות.

## עדויות ושחזור

- [סיכום, סכומים מדווחים והיקף האימות](evidence/art-apex/verified-results.json)
- [Linux host x64](evidence/art-apex/linux-host.json)
- [Android ELF x64 / API 35](evidence/art-apex/android-elf.json)
- [Windows 2025 x64 / ClangCL](evidence/art-apex/windows-x64.json)
- [Windows 11 ARM64 / ClangCL](evidence/art-apex/windows-arm64.json)

ה־workflow כולל גם source snapshot, לוגי קומפילציה מלאים, קובצי אובייקט,
כותרות שנוצרו ו־CMakeCache. דוחות JSON לעיל נשמרים בריפו גם לצורך עיון
לאחר תפוגת הארטיפקטים.

דוחות ההרצה האחרונה נקראו ישירות מלוגי GitHub ונשמרו עם שגיאות המהדר,
תוצאות הקישור וההרצה של רכיב APEX וסכומי הקבצים ש־CI מדד. הורדות,
גנרציה, קומפילציה ובדיקות ה־C++ בוצעו ב־CI. מקומית הורצו שבע בדיקות
אימות הקלט ובדיקת תחביר Python; לא בוצע אימות מקומי עצמאי של הורדות
המקור או הרצת התוצרים מה־CI.

[דוח גנרציית APEX המלא](evidence/art-apex/apex-generation.json) כולל את
כל 66 קלטי המקור, פקודות javac/xsdc וסכומי ארבעת קובצי הפלט.

ה־workflow מחזיר כישלון כשקומפילציית מקור חסומה. סטטוס אדום כאן אינו
הכרזה ש־ART עבר, ואינו בדיקת הרגרסיה של המנוע הקודם. מקור וכלי aconfig
מוצמדים; גרסאות הכלים האחרים מגיעות מתמונות runners ומתועדות בלוגים,
ללא הבטחת בנייה זהה ביט־לביט בכל מחשב.

[הוראות שחזור](../art/README.md) · [קלטי המקור](../art/source-inputs.lock.json)
· [כלי גנרציית flags](../art/generator-tool.lock.json)
· [קלטי גנרציית APEX](../art/apex-inputs.lock.json) · [התאמות host](../art/probe-patches.json)

מקורות ראשוניים:
- [בניית מודול ART](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/README.md)
- [גרף runtime](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/Android.bp)
- [מחולל offsets](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/tools/cpp-define-generator/Android.bp)
- [פרופיל ודגלי בנייה](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/art.go)
- [דגלי aconfig](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/flags/Android.bp)

- [סכמת APEX והגדרת המודול](https://android.googlesource.com/platform/system/apex/+/9921a73777f97def1d8851dd0a1529f1c45bcc72/apexd/Android.bp)
- [מחולל xsdc המקורי](https://android.googlesource.com/platform/system/tools/xsdc/+/f82ca22dbac1cdc77ddcb9753db4900047f5d08b/Android.bp)
