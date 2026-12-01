# ART: ניסיון בנייה ישיר ותוצאות בפועל

1 בדצמבר 2026. קוד שנבדק: [`397b6481b0e3ea539dde96c0255613f0c8e5fbed`](https://github.com/4pdara/androdos/tree/397b6481b0e3ea539dde96c0255613f0c8e5fbed). [הרצת הבנייה](https://github.com/4pdara/androdos/actions/runs/46695343906).

## מה השתנה

נוספה סביבת בנייה ניסויית שמקמפלת קוד אמיתי של ART מתוך commit
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3`, נקודת הייחוס Android 16 r1.
היא משתמשת בעץ הייצור של ART ובתלויות מקור מוצמדות: 14 ארכיונים לפי
סכומי תוכן קנוניים, ו־3,741 קבצים בעותק הבנייה. זה אינו checkout מלא של
AOSP/Soong.

מופעלת קומפילציה של 12 קובצי ליבה בכל תצורה: dalvikvm, Runtime, Thread,
קוד פלטפורמה של threads/runtime/monitor, JavaVMExt, MemMap, mutex,
sigchain, native bridge ו־palette. הפקודות, השגיאות וסכומי האובייקטים נשמרים.

**זהו ניסוי קומפילציה של קבצים נבחרים. עדיין לא בוצעו בנייה וקישור מלאים
של libart, לא נוצרה Java VM ולא הורץ APK.** מספר הקבצים שעברו אינו אחוז
השלמה של ART או מדד תאימות וביצועים לאפליקציות.

## התוצאות

| תצורה | קובצי המדגם שהתקמפלו | קבועי layout שנוצרו | מצב |
| --- | ---: | ---: | --- |
| Linux host x64 | 12/12 | 176 | עבר המדגם, ללא קישור runtime |
| Android ELF x64 / API 35 | 11/12 | 176 | חסום |
| Windows 2025 x64 / ClangCL | 0/12 | 0 | חסום |
| Windows 11 ARM64 / ClangCL | 0/12 | 0 | חסום |

ב־Linux התקמפל גם `runtime.cc`, כולל בדיקות ה־static_assert שלו מול
176 הגדרות ה־layout שנוצרו. זהו אימות קומפילציה; הקוד לא הופעל כ־VM.

ב־Android ELF הקובץ היחיד שנותר חסום במדגם הוא `runtime/runtime.cc`:
חסרה `com_android_apex.h`, תוצר גנרציה של מטא־דאטת APEX. נתיב כותרת
מקורית נוספת, odr_statslog, הושלם מתוך עץ ART ונשמר בדוח הניסיונות.

ב־Windows Native כל 12 הקבצים עדיין חסומים על ממשקי מערכת, בעיקר
`dlfcn.h`, `unistd.h`, `pthread.h`, `sys/cdefs.h` ו־`siginfo_t`.
אין כאן backend מותאם ל־Windows או הצלחת ART על Windows.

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
1. להשלים קישור libart ותלויותיה בתצורת bootstrap מוגדרת.
2. להכין boot classpath תואם, ליצור VM דרך JNI_CreateJavaVM ולטעון DEX
   שמחזיר 42. להפריד בין הצלחה על Linux לבין הרצה בתוך AndroDos ב־Windows.
3. להתקדם למחזור חיים של APK, פריים וקלט אחרי הרצת Java אמיתית.

קוד המנוע העצמאי לא השתנה במסגרת הניסוי. 50 בדיקות התשתית הקודמות
נשמרות כעדויות לשלב ההוא, ואינן בדיקות ART או אפליקציות.

## עדויות ושחזור

- [סיכום, סכומים מדווחים והיקף האימות](evidence/art-bringup/verified-results.json)
- [Linux host x64](evidence/art-bringup/linux-host.json)
- [Android ELF x64 / API 35](evidence/art-bringup/android-elf.json)
- [Windows 2025 x64 / ClangCL](evidence/art-bringup/windows-x64.json)
- [Windows 11 ARM64 / ClangCL](evidence/art-bringup/windows-arm64.json)

ה־workflow כולל גם source snapshot, לוגי קומפילציה מלאים, קובצי אובייקט,
כותרות שנוצרו ו־CMakeCache. דוחות JSON לעיל נשמרים בריפו גם לצורך עיון
לאחר תפוגת הארטיפקטים.

דוחות ההרצה האחרונה נקראו ישירות מלוגי GitHub ונשמרו עם שגיאות המהדר
וסכומי הקבצים ש־CI מדד. בדיקות מקור וגנרציה בוצעו ב־CI. אימות מקומי
עצמאי של הורדות **ההרצה הסופית** לא הושלם לאחר ניתוק סביבת העבודה;
אין לייחס להן את האימות המקומי שבוצע בהרצות קודמות.

ה־workflow מחזיר כישלון כשקומפילציית מקור חסומה. סטטוס אדום כאן אינו
הכרזה ש־ART עבר, ואינו בדיקת הרגרסיה של המנוע הקודם. מקור וכלי aconfig
מוצמדים; גרסאות הכלים האחרים מגיעות מתמונות runners ומתועדות בלוגים,
ללא הבטחת בנייה זהה ביט־לביט בכל מחשב.

[הוראות שחזור](../art/README.md) · [קלטי המקור](../art/source-inputs.lock.json)
· [כלי הגנרציה](../art/generator-tool.lock.json) · [התאמות host](../art/probe-patches.json)

מקורות ראשוניים:
- [בניית מודול ART](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/README.md)
- [גרף runtime](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/Android.bp)
- [מחולל offsets](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/tools/cpp-define-generator/Android.bp)
- [פרופיל ודגלי בנייה](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/art.go)
- [דגלי aconfig](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/build/flags/Android.bp)
