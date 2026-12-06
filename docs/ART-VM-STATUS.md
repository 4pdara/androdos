# ART: הרצת Java אמיתית מתוך APK

> **הערה (6 בדצמבר 2026):** מסמך זה מתאר שלב מוקדם, ונשמר כתיעוד. מאז, ART וה־Framework המקוריים רצים ב־Windows בתוך AppContainer, כולל מחזור חיי Activity, חלון וקלט, שמירת נתונים, רשת, ספריית NDK והאפליקציה Markor. המצב הנוכחי: [README](../README.md).

2 בדצמבר 2026. הושלמו בנייה וקישור של ART המקורי ויצירת VM דרך `JNI_CreateJavaVM` ב־Linux x64. ה־VM טוענת קוד Java מתוך APK בדיקה חתום ומפעילה אותו בפועל במפענח המקורי.

זהו בסיס ייחוס להעברת ART למנוע העצמאי. המנוע ב־Windows כבר הריץ שני APKs מצומצמים מסוג NativeActivity בקוד NDK בלבד; הרצת Java, מחזור חיים של Activity רגילה וממשק Android ב־Windows עדיין דורשים עבודה. ההישג כאן אינו תמיכה ב־APK כללי או בטא ציבורית.

## מה נבנה

- ART מתוך commit `ed6c006bd06ae060bd9698fd2cb25c4865512ec3`, נקודת ייחוס Android 16 r1: 237 יחידות runtime מקוריות, קוד mterp ומחוללים מקוריים.
- 85 יחידות compiler מקוריות וסגירת התלויות של x86/x86_64, אף שההרצה הנבדקת היא עם JIT כבוי. אין החלפת קומפיילר מדומה כדי לעקוף סמלים.
- שבע ספריות Java: core-oj, core-libart, okhttp, bouncycastle, apache-xml, core-icu4j ו־conscrypt. נשמרו כל 8,392 מחלקות javac; לאחר D8 יש 9,169 הגדרות מחלקה, כולל מחלקות סינתטיות.
- ספריות JNI מקוריות ונתוני ICU המקוריים. ספריות הליבה של JDK שולחני אינן משמשות boot classpath בזמן ההרצה.
- 15 ספריות runtime ושמונה ספריות foundation. קישור עם `--no-undefined`, RELRO, NOW ומחסנית שאינה ניתנת להרצה.

קלטי המקור מוצמדים ל־commits וסכומי תוכן. דרייבר הבנייה מאמת אותם, יוצר עותק עצמאי, מקפיא את התצורה ושומר סכומים של הכלים, הספריות, הדגלים והלוגים. ששת תיקוני התאימות ל־Linux מופיעים בנפרד מתיקוני האבטחה, עם סכומי המקור והפלט.

## מה נבדק בפועל

| תרחיש | תנאי קבלה |
| --- | --- |
| טעינת ART | כתובת `JNI_CreateJavaVM` שייכת ל־libart שנבנתה; התוכנית מקושרת אליה דינמית |
| Java מתוך APK | `Bootstrap.answer()` מחזירה 42 וארבע פעולות חיבור מחזירות תוצאות מחושבות |
| JNI ומערכים | העברת מערך ואימות hash שהוחזר מקוד Java |
| חריגות | חריגת Java אמיתית מזוהה ומנוקה דרך JNI |
| תהליכון מנוהל | Thread.start/join ותוצאת ManagedWorker מאומתת בחישוב נפרד |
| זיכרון | הקצאות בסך 64 MiB ובקשת System.gc, ולאחריה סגירה תקינה של VM |
| JNI למחלקה מופשטת | AllocObject, NewObjectV ו־NewObjectA מחזירות null ו־InstantiationException |
| יישום חסר | לאחר יצירת VM, FindClass נכשל וקוד היציאה הוא בדיוק 2 |
| DEX פגום | לאחר יצירת VM, FindClass נכשל וקוד היציאה הוא בדיוק 2 |
| palette למארח | tracing מתוזמן ו־getpriority/setpriority אמיתיים, עם בדיקות קלט ותוצאה |
| הקשחת ELF | כל 23 הספריות: מחסנית RW ללא E, RELRO ו־NOW, ללא TEXTREL או LOAD עם W+E |

קוד יציאה שרירותי, קריסה או timeout אינם נחשבים להצלחה בבדיקות השליליות. דוח ההרצה מתחיל במצב כישלון ומסומן כהצלחה רק אחרי כל השערים. הלוגים מוגבלים בגודל ובזמן ונשמרים עם SHA-256.

הקוד הנוסף ManagedWorker נארז בנפרד ומכיל רק את מחלקת הבדיקה. ה־APK החתום נשאר ללא שינוי. החתימה נבדקת בכלים הרשמיים בעת הפקת הקלט; ART אינו מתקין APK או מאמת חתימות כללי.

## תיקוני אבטחה והנחות בנייה

[מדיניות התיקונים](../art/vm/security-backports.json) כוללת שני backports נבחרים מהמקור הרשמי:

1. [CVE-2025-48543, תיקון JNI](https://android.googlesource.com/platform/art/+/3eb64751e5a7e69b06a0979edbdfe9c4d503ea57): שלוש בדיקות ההקצאה נבדקות מול ה־VM בפועל, גם עם CheckJNI.
2. [CVE-2026-28664, הרשאות runtime app-image](https://android.googlesource.com/platform/art/+/70be2043e6dbcd080b82022a3dee030de7caad80): אימות hunks וסכומי מקור/פלט וקומפילציה. **מסלול יצירת app-image אינו מופעל בבדיקה הנוכחית.**

הבחירה בשני התיקונים אינה ביקורת מלאה של כל עלוני Android ואינה קביעה של רמת patch מלאה. בנוסף תוקנה מחסנית ניתנת להרצה שנמצאה ב־libart וב־libunwindstack בתוצר קודם. בודק ELF נפרד נכשל על המטא־דאטה הישנה, וכולל בדיקות קבלה ודחייה.

נשמרת הנחת הבנייה המקורית של Soong: `-ftrivial-auto-var-init=zero`. חסרונה שיבש בפועל בניית טבלת מתודות בגלל זיכרון alloca שלא אותחל. הדגל נאכף על פקודות C/C++; לא שונה layout של String ולא נחלש verifier. מסד הקומפילציה כולל גם יעדים שאינם נבנים, ולכן מספר רשומותיו אינו ספירת האובייקטים שבוצעו.

ה־flags נוצרים במחולל aconfig המקורי במצב production עם read_only וברירות מחדל כבויות. זו אינה תצורת flags של release רשמי של Android. מימוש palette הוא מתאם Linux מפורש שלנו; API שלא מומש מקבל NOT_SUPPORTED מהלקוח המקורי.

## היקף ומגבלות

ההרצה היא Linux x64, `-Xint`, JIT כבוי, ללא boot image ועם שבע ספריות Android שנבנו מאותו קלט מאומת. CMC עשוי ליפול למסלול stop-the-world כש־userfaultfd אינו זמין. לא נבדקו ביצועים, כלל מסלולי JIT/AOT או תאימות רחבה לאפליקציות.

אין כאן Android Framework מלא, PackageManager, ActivityManager, Binder מלא, שירותי Google או חיבור Java לממשק הגרפי של Windows. אין בידוד AppContainer של ה־VM הזו. נבדק קלט אמין מצומצם; אין להריץ על סמך הדוח APK לא מהימן.

## שחזור ועדויות

- קוד הבנייה: [`9c6e89b`](https://github.com/4pdara/androdos/tree/9c6e89bfcbfc99a2aca3944d4235d3c19eb7e2c4).
- [הבנייה הנקייה והרצת ה־VM](https://github.com/4pdara/androdos/actions/runs/46855893612): 40 פקודות בקודי היציאה הצפויים; [דוח מלא](../art/vm/evidence/security-ci-build-report.json).
- [הורדה, אימות והרצה חוזרת ללא קומפילציה](https://github.com/4pdara/androdos/actions/runs/46861141955): אימות 30 ספריות וקובצי Java ו־80 לוגים, 23 בדיקות ELF חוזרות והרצות בקודים 0/0/2/2; [דוח מלא](../art/vm/evidence/security-ci-artifact-replay.json).
- ZIP המקור: ארטיפקט `15593183034`, בגודל 42,875,038 בתים, SHA-256 `e37accc33f1f38790bddab6077876e35696be505c74df452b11c2df727b9fff0`.
- דוח המקור: SHA-256 `ad5ed239e8edffe12751a4e2568514d0afe320f253cd2e777e03a92a9f557fbf`; גם ההורדה העצמאית וגם בדיקת ההרצה החוזרת התאימו לסכום.
- [סיכום האימות](../art/vm/validation.json) · [בדיקת אבטחה עצמאית](ART-VM-SECURITY-REVIEW.md).

הפקודות המלאות, גרסאות הכלים, קלטי Java ושלבי הבנייה נמצאים ב־[workflow](../.github/workflows/art-vm.yml), ב־[הוראות הבנייה](../art/vm/BUILD.md) וב־[הוראות ספריות Java](../art/vm/JAVA-BUILD.md). התוצרים נשמרים זמנית ב־Actions; דוחות האימות נשמרים גם בריפו.
