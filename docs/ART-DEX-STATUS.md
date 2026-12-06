# ART: טעינת DEX וספריות פרופיל מקוריות

> **הערה (6 בדצמבר 2026):** מסמך זה מתאר שלב מוקדם, ונשמר כתיעוד. מאז, ART וה־Framework המקוריים רצים ב־Windows בתוך AppContainer, כולל מחזור חיי Activity, חלון וקלט, שמירת נתונים, רשת, ספריית NDK והאפליקציה Markor. המצב הנוכחי: [README](../README.md).

**שלב המשך שהושלם:** [יצירת ART VM והרצת Java אמיתית מתוך APK ב־Linux](ART-VM-STATUS.md). הדוח להלן נשמר כתיעוד שלב קודם.

שלב המשך לאחר הרצת שני APKs מסוג NativeActivity במנוע Windows.

הושלמו קישור ובדיקות התנהגות של **libdexfile ו־libprofile המקוריות של AOSP**, מתוך נקודת הייחוס Android 16 r1. הבדיקות קוראות DEX ואת תוכן ה־DEX מתוך APK Java חתום ומארכיון multidex. זהו שלב בסגירת התלויות של ART; הוא אינו יוצר Java VM ואינו מריץ Java.

## היקף הבנייה

נוספו כל 17 מקורות הייצור המשותפים של libdexfile והמקור external/dex_file_ext.cc לפי מסלול not_windows, שני מקורות libprofile ופלט מחולל enum operators המקורי עבור חמש הכותרות שמפורטות ב־Android.bp.

התלויות הקודמות נשמרו: libartbase, libbase, liblog, libziparchive, הלקוח המקורי של libartpalette, fmt, tinyxml2 וספריות המארח. כל הספריות והכלים מקושרים עם `--no-undefined`; לא נחלשו בדיקות checksum או verifier, ולא שונו מקורות libdexfile/libprofile.

נשמר התיקון המפורש הקודם בכותרת MemoryRegion לעותק הבנייה של Linux בלבד. המקור המאומת נשאר ללא שינוי, וסכומי המקור והעותק המותאם מתועדים.

## קלט Java אמיתי

הקוד לדוגמה מכיל:
- `Bootstrap.answer()`, שמחזירה 42.
- `Bootstrap.add(int,int)`.
- Activity רגילה שיוצרת TextView.
- מחלקה נפרדת לארכיון multidex.

javac וכלי d8 הרשמיים מפיקים DEX; aapt2 ו־zipalign אורזים APK, ו־apksigner חותם ומאמת v2. בדיקות הטעינה משוות את הקבצים לסכומי SHA-256 מאותה בנייה. מפתח החתימה חד־פעמי ונמחק.

הטוען המקורי מופעל עם `verify=true` ו־`verify_checksum=true`. הבדיקה מוצאת את המחלקה והמתודה דרך ClassAccessor ובודקת את הוראות const/16 ו־return שהפיק d8. **בדיקת ההוראות אינה הרצת המתודה או הוכחה ש־42 הוחזר מ־Java VM.**

libprofile מוסיפה רשומת מתודה, שומרת אותה, טוענת אותה מחדש ומוודאת את זהות המתודה וסימון hot. זהו קלט בדיקה ידני לפרופיל, ולא תוצאה של JIT או של הרצת Java.

## מימוש palette למארח הבנייה

לקוח ה־APEX המקורי דורש `libartpalette-system.so` בזמן קריאה. נוספה ספריית מארח מפורשת שלנו שמממשת רק:
- PaletteTraceEnabled.
- PaletteTraceBegin.
- PaletteTraceEnd.

המימוש מודד spans בשעון מונוטוני, שומר קינון תחום לכל thread וסופר קריאות ושגיאות. הוא נבדק דרך הלקוח המקורי ו־dlopen/dlsym, ללא קישור ישיר של הבדיקה לספריית המימוש. API שלא מומש מקבל את תשובת NOT_SUPPORTED של הלקוח המקורי.

זו **ספריית בדיקה למארח Linux**, לא שירות מערכת Android ולא backend ל־Windows. לא נעשה שימוש ב־palette_fake.cc. בדיקה נפרדת מאמתת גם שספריית backend חסרה עדיין גורמת לכישלון.

## תוצאות

| בדיקה | תוצאה |
|---|---|
| libdexfile המקורית | קישור מלא של 18 קובצי ייצור ופלט המחולל המקורי |
| libprofile המקורית | קישור שני קובצי הייצור |
| DEX ו־APK Java חתום | נקראו מחלקות ומתודות; קוד המתודה הצפוי נמצא |
| multidex | נקראו שני DEX, שלוש מחלקות ושבע מתודות |
| פרופילים | שלושה סבבי שמירה/טעינה ואימות זהות; פרופילים קטועים נדחו |
| קלטים שליליים | תשעה מקרים נדחו מהסיבה הצפויה, לאחר הסרת נתיבים מהודעת השגיאה הנבדקת |
| שירות tracing למארח | 64 spans מאוזנים, ארבע קריאות לא תקינות נדחו, API חסר החזיר NOT_SUPPORTED |
| backend חסר | הלקוח המקורי נכשל, כפי שנדרש |
| קריאות tracing מקוריות של ART | נמדדו 5, 6 ו־8 spans בשלושת מסלולי הטעינה |

[הרצה סופית מאומתת](https://github.com/4pdara/androdos/actions/runs/46752060454), מקור `ff8c76820728e4b05adc193d702253d4c40d5f6c`.
[עדויות, סכומי הספריות והקלטים](evidence/art-dex/verified-results.json).

נוצרו שמונה ספריות משותפות של הגרף, כולל שתי הספריות החדשות וה־backend המפורש למארח. כל הקישורים היו עם --no-undefined. בדיקות הבסיס הקודמות של libartbase, קבצים, מיפוי זיכרון ו־ZIP עברו גם הן.

בדיקות הדגלים נשארו במצב aconfig test המפורש, כפי שהיה בשלב הבסיס. תצורת הבנייה היא שחזור מפורש של רשימות המקור והדגלים הדרושים, ולא בניית Soong מלאה או תצורת ייצור.

## אבטחת הבדיקות

סוכן נפרד בדק את שרשרת המקור והקבלה. נמצא ותוקן באג שבו כישלון DEX אחרי הצלחת בדיקות הבסיס היה משאיר סימון הצלחה ישן. אחרי התיקון כל חריגה מחזירה מצב blocked וקוד יציאה שאינו אפס. ההרצה המוקדמת שסומנה ירוק למרות כשל אינה משמשת כהוכחת הצלחה.

מקרי קלט פגום שמשנים את המבנה מתקנים את SHA-1 ו־Adler32 כנדרש בפורמט DEX, כדי להגיע לבדיקה המבנית ולא להיחסם רק על checksum. בדיקה נפרדת משנה תוכנית תקינה מבנית ומוודאת שבדיקת תוכן ההוראות מזהה אותה.

האימות של APK כאן הוא חתימה בכלי הרשמי בזמן בניית הדוגמה ואימות זהות הקובץ בבדיקות. libdexfile אינה משמשת כמאמת חתימות או כמתקין APK כללי. עותק המקורות נוצר ב־CI מתוך ארכיונים מוצמדים; manifest שרירותי שסופק מבחוץ אינו הופך למקור מהימן רק מפני שהוא עקבי עם קבציו.

## מה עדיין חסר

libart המלא, יצירת VM דרך JNI_CreateJavaVM, boot classpath תואם, הרצת DEX אמיתית וחיבור חוזי המערכת ל־Windows. המנוע ב־Windows ממשיך לתמוך בהדגמת NativeActivity המצומצמת שכבר נבדקה; השלב הזה אינו מרחיב עדיין את תמיכת ה־APK שלו.

## שחזור

```sh
python3 scripts/art-source-snapshot.py --output artifacts/art-dex-snapshot
python3 scripts/art-generate-flags.py --snapshot artifacts/art-dex-snapshot
python3 scripts/art-dex-fixtures.py --output artifacts/art-dex-fixtures
python3 scripts/art-link-foundation.py --snapshot artifacts/art-dex-snapshot --output artifacts/art-dex-results --profile host-dex --fixtures artifacts/art-dex-fixtures
```

נדרש מארח Linux עם Android SDK, JDK, Clang, CMake, Ninja, libc++ ותלויות הבנייה שב־workflow. אין צורך ב־WSL או ב־VM במוצר Windows; Linux משמש כאן לבנייה ולבדיקות ייחוס בלבד.

[סקירת אבטחה עצמאית](ART-DEX-SECURITY-REVIEW.md).
