# נעילות והמתנות AOSP במנוע AndroDos

1 בדצמבר 2026. קוד שנבדק: [`63465e1e0f3f98d91d4f701acdf9a2af6eab95ca`](https://github.com/4pdara/androdos/tree/63465e1e0f3f98d91d4f701acdf9a2af6eab95ca). [הרצת הבדיקות](https://github.com/4pdara/androdos/actions/runs/46676592673) עברה בכל שלוש סביבות Windows.

> [שלב ההמשך: מפתחות pthread וניקוי בסיום תהליכון](ENGINE-THREADS-VALIDATION.md). התוצאות להלן מתייחסות ל־commit הנקוב בראש דוח זה.

## מה נבנה

נוספו `pthread_mutex.cpp` ו־`pthread_cond.cpp` מתוך bionic commit
`09a271af557444c9a6b3f3146d6d474156fd6cdb`, לצד pthread_once ו־C++ guard
מהשלב הקודם. ארבעת קובצי האלגוריתם נשמרים ללא עריכת המקור ונבנים ליעד
Android API 35 ב־x64 וב־ARM64. הספרייה נקראת כעת `libandrodos_aosp_sync.so`.

הטיפוסים pthread_mutex_t, pthread_cond_t ו־timespec מגיעים מכותרות AOSP
מוצמדות. שמות הכניסה הפנימיים של mutex/condition שונו באמצעות דגלי מהדר
והוסתרו ב־export script. העטיפות שלנו בודקות אחסון ומצבים נתמכים לפני
כניסה לאלגוריתם המקורי. זהו port מוגדר של רכיבים נבחרים; bionic ו־ART
המלאים אינם נבנים, ו־APK עדיין אינו פועל במנוע העצמאי.

## החוזה שמומש

| תחום | מימוש וגבול |
| --- | --- |
| נעילות | mutex רגיל, רקורסיבי ו־errorcheck, כולל trylock, בעלות והמתנה עם deadline |
| תנאים | wait/timedwait, signal/broadcast ושחרור/רכישה מחדש של mutex בידי קוד AOSP |
| שעון מונוטוני | QueryPerformanceCounter; אינו מתחייב לאותה נקודת אפס של Linux |
| זמן־אמת | GetSystemTimePreciseAsFileTime והמרה מ־1601 ל־Unix epoch |
| deadline | זמן מוחלט, עיגול המתנה כלפי מעלה ובדיקה מחדש אחרי timeout; מקטעי זמן־אמת עד 20ms ומונוטוני עד 5 שניות |
| אחסון אובייקט | נתוני ELF ניתנים לכתיבה מחוץ ל־RELRO, או הקצאה מנוהלת RW; stack/TLS עדיין נדחים |
| מצב נתמך | פרטי לתהליך וללא priority inheritance; מצבים משותפים ו־PI נדחים גם כשהם מקודדים ישירות במצב האובייקט |
| בעל נעילה | זהות עובד ייחודית מהמנוע; אינה Linux kernel TID |
| errno | משתנה TLS פרטי לכל עובד; אינו פריסת TCB מלאה של bionic |
| מדיניות שימוש אחרי destroy | target SDK קבוע 35; מסלול fatal המקורי מסיים את תהליך האורח |

מבני attr ו־timespec יכולים להימצא במחסנית; ההגבלה נוגעת לאחסון ה־mutex
וה־condition עצמם. טעינת ELF ובדיקות כתובות אינן גבול אבטחה בתוך אותו תהליך.
AppContainer הוא גבול מערכת ההפעלה, וכל העובדים נאספים לפני פריקת הספריות.

ללא deadline, ההמתנה הפנימית מבוצעת במקטעים של עד חמש שניות והאלגוריתם
ממשיך לבדוק את המצב. אין כאן הבטחה שהפעולה הלא־מתוזמנת מסתיימת בתוך חמש
שניות. תקיעת התהליך תחומה בידי בקר חיצוני שמסיים את ה־job אחרי כ־15 שניות.

השכבה אינה מממשת tracing או PI. כותרות ריקות למסלולים שאינם בשימוש אינן
מימוש כללי של unistd/mmap/stdlib. מזהה שעון שגוי, nanoseconds לא תקינים
והצפת deadline מחזירים שגיאה. שינוי שעון המערכת בפועל לא נבדק בהרצה זו.

## תרחישי ההוכחה

- שלושה עובדים מבצעים יחד 3,000 הגדלות של מונה תחת mutex מקורי של AOSP.
  העובד הראשי מחזיק תחילה את הנעילה עד שכל השלושה מגיעים למסלול ההמתנה.
- נעילה רקורסיבית ננעלת פעמיים ומשתחררת פעמיים. errorcheck בודק EDEADLK,
  trylock כשהנעילה מוחזקת ושחרור בידי עובד שאינו הבעלים.
- שלושה עובדים מגיעים לתפוגת נעילה, לפי שעון מונוטוני ולפי זמן־אמת.
- broadcast משחרר שלושה עובדים ו־signal משחרר עובד נוסף. בדיקת predicate
  מבוצעת בלולאה תחת mutex; נבדקת החזקת הנעילה מחדש אחרי חזרה מ־wait.
- condition מתוזמן נבדק בשני השעונים, כולל רכישה מחדש אחרי ETIMEDOUT,
  deadline לא תקין ושעון שגוי. נבדק גם זוג אובייקטים בהקצאה מנוהלת.
- errno ומשתנה TLS של כל עובד נבדקים בתחילה ובסוף, ונבדק שהראשי לא השתנה.
- תהליך נפרד משתמש בנעילה אחרי destroy וחייב להיכשל. תהליך אחר משאיר
  נעילה מוחזקת ועובדים ממתינים; הבקר חייב לזהות timeout ולהמשיך לבדיקה הבאה.

ממשק wake מחזיר סטטוס ולא מספר מתעוררים, כפי שמתועד ב־port; האלגוריתמים
הנבחרים אינם משתמשים בספירה. חמש בדיקות הדחייה של שלב once/guard הורחבו:
כעת נדחים shared wait, nanoseconds לא תקינים, deadline גולש, shared wake
ומספר wake שאינו 1 או INT_MAX. בחירת שעון ו־deadline תקין כבר נתמכים.

## תוצאות שנמדדו

| סביבה | תרחישי שילוב שעברו | טווח משך שש ההמתנות המתוזמנות | סיום תקיעת נעילה בידי הבקר |
| --- | ---: | --- | --- |
| Windows Server 2022 x64 | 45 | 28.00–31.40 ms | 15.69 s |
| Windows Server 2025 x64 | 45 | 25.63–40.09 ms | 15.12 s |
| Windows 11 ARM64 | 45 | 31.55–40.68 ms | 15.11 s |

כל 42 התרחישים הקודמים נשמרו ונוספו שלושה: בדיקת הסנכרון החיובית,
שימוש בנעילה שנהרסה ותקיעה בנעילה מוחזקת. גם שלושת בודקי C++ הניידים
עברו ב־Ubuntu עם ASan/UBSan, וארבעת בודקי C++ של Windows עברו בכל סביבה.

| מדד אורח בתרחיש הסנכרון | תוצאה בכל שלוש הסביבות |
| --- | ---: |
| הגדלות מונה תחת mutex | 3,000 |
| סכום predicate אחרי signal/broadcast | 308 |
| תפוגות זמן שנבדקו | 6 |
| בדיקות בעלות/נעילה עצמית | 5 |
| בקשות שגויות או מצבים לא נתמכים שנדחו | 16 |
| עובדים שנוצרו, נאספו ועברו בדיקת TLS | 10 |
| שיא עובדים בו־זמנית | 3 |
| הקצאה מנוהלת שנוצרה ושוחררה | 1 |
| עובדים, הקצאות ובתים מנוהלים שנותרו | 0 |

ה־deadline בכל שש ההמתנות הוא כ־25ms מתחילת המדידה. הטווחים כוללים
תזמון עובדים ותקורת Windows בסביבות CI; הם אינם benchmark לאפליקציות או
הבטחה לדיוק של 25ms. ההרצה אינה בודקת שינוי שעון מערכת במהלך ההמתנה.

השימוש בנעילה שנהרסה סיים את הילד בקוד `3221225501` (`0xC000001D`),
בהתאם ל־trap במימוש fatal של ה־port. תקיעת הנעילה נשארה חסומה מעבר
למקטע ההמתנה הפנימי של חמש שניות וסוימה בידי הבקר. בשני המקרים הבקר
המשיך, ופקודת doctor בהפעלה חדשה הצליחה.

בדיקת הסנכרון החיובית רצה בתוך AppContainer. קריאות הקובץ הפרטי הצליחו,
קריאת קובץ המארח וקובץ הפרופיל האחר נדחו (`host_read = peer_read = -5`),
SID אומת בידי המארח, וה־handle ומשתנה הסביבה הסינתטיים לא נחשפו. בסוף
נוקו הקשרי TLS, הפרופילים ותיקיית העבודה. אלה תוצאות על קוד הבדיקה
הזה, ולא הוכחת אבטחה או תאימות לאפליקציות Android.

## אימות תוצרים ומקורות

ארבעת ארכיוני הבנייה הורדו ונבדקו מול digest של GitHub. נבדקו חתימות
וארכיטקטורות PE/ELF, כל סכומי manifest, 11 קובצי מקור/כותרות AOSP שנארזו
ללא שינוי ו־14 אובייקטי רכיב/port בשתי הארכיטקטורות. אימות המקורות
המוצמדים כולל 18 קבצים בסך הכול, ולא את כל עץ AOSP.

נבדקה רשימת imports מדויקת של חמישה ממשקי מנוע וב־x64 גם resolver של TLS,
היעדר הכניסות הפנימיות מטבלת הסמלים הדינמית והיעדר תגי symbol versions.
תיקיית עדויות AOSP הושוותה בין כל ארטיפקטי Windows לארטיפקט האורחים.

ניסוי קומפילציה ללא כותרות ה־port וללא sysroot מלא נכשל בשתי הארכיטקטורות;
האבחון נשמר בדוח. זהו כישלון תצורת baseline, ולא פגם במקור bionic.
דוח הבנייה כולל גרסת Clang 18.1.3, פקודות, דגלי שינוי השמות וסכומי אובייקטים.
מקור האלגוריתם לא נערך, אך ממשקי הבנייה והסמלים הותאמו במפורש.

- [תוצרים, סכומים ומדידות](evidence/aosp-sync/verified-binaries.json)
- [דוח קומפילציה וקישור](evidence/aosp-sync/component-build-report.json)
- [manifest של קובצי האורח](evidence/aosp-sync/fixture-manifest.json)
- [אימות המקורות המוצמדים](evidence/aosp-sync/aosp-source-audit.json)
- [Windows 2022: סיכום](evidence/aosp-sync/windows-2022-summary.json) · [תרחישים](evidence/aosp-sync/windows-2022-cases.json)
- [Windows 2025: סיכום](evidence/aosp-sync/windows-2025-summary.json) · [תרחישים](evidence/aosp-sync/windows-2025-cases.json)
- [Windows ARM64: סיכום](evidence/aosp-sync/windows-11-arm-summary.json) · [תרחישים](evidence/aosp-sync/windows-11-arm-cases.json)

## שחזור וגבולות

בארטיפקט Windows, כשהספרייה נמצאת לצד קובץ האורח:

```powershell
.\build-engine\Release\AndroDos.Engine.exe self-test .\artifacts\engine-fixtures\x64\probe-sync.so
```

ב־ARM64 השתמש בתיקיית arm64. בניית האורחים נעשית ב־Ubuntu עם Clang/LLD 18:

```sh
python3 scripts/audit-engine-aosp.py --output artifacts/engine-fixtures/aosp-source-audit.json --checkout-dir artifacts/aosp-source-cache
python3 scripts/build-engine-fixtures.py
python3 scripts/build-engine-aosp.py
```

זהו שלב פיתוח של המנוע, ללא מתקין חדש למנהל האפליקציות. עדיין חסרים
pthread_create ו־TCB מלאים, robust/PI/process-shared mutexes, ביטול תהליכון,
fork, TLS סטטי, C++ exception unwinding, ART ומחזור חיי APK. אין להסיק
מביצועי המיקרו־בדיקות מהירות או תאימות של אפליקציות Android.

הערות מקור לפלטפורמה: [QPC](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps),
[שעון זמן־אמת מדויק](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemtimepreciseasfiletime),
[יחידות FILETIME ו־epoch](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times).

[פירוט ה־port](../engine/aosp/README.md) · [השלב הקודם](ENGINE-AOSP-VALIDATION.md)
