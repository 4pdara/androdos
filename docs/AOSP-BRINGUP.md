# חיבור AOSP למנוע AndroDos: מקור קבוע ודרישות ראשונות

> **הערה (6 בדצמבר 2026):** מסמך זה מתאר שלב מוקדם, ונשמר כתיעוד. מאז, ART וה־Framework המקוריים רצים ב־Windows בתוך AppContainer, כולל מחזור חיי Activity, חלון וקלט, שמירת נתונים, רשת, ספריית NDK והאפליקציה Markor. המצב הנוכחי: [README](../README.md).

נקודת הייחוס היא התג `android-16.0.0_r1`, שנפתר לשני commits קבועים:

| רכיב | commit |
| --- | --- |
| bionic | `09a271af557444c9a6b3f3146d6d474156fd6cdb` |
| ART | `ed6c006bd06ae060bd9698fd2cb25c4865512ec3` |

[קובץ הנעילה](../engine/aosp-sources.lock.json) שומר 24 נתיבי מקור וסכומי SHA-256. הסקריפט `scripts/audit-engine-aosp.py` מוריד את הקבצים מה־commit הקבוע ב־Gitiles ומשווה את הבתים והסכומים. CI מפעיל את האימות ומפרסם דוח בתוך `engine-elf-fixtures`. חמישה קובצי מימוש של bionic נבנים כעת ללא שינוי עם שכבת התאמה נפרדת שלנו, ומקורותיהם נשמרים בתוצרי הבנייה.

זהו מיפוי דרישות עם ניסוי בנייה והרצה של רכיבים נבחרים; ART ו־bionic המלאים עדיין אינם נבנים. התג משמש נקודת ייחוס לפיתוח, ולא בחירת גרסת ייצור או התחייבות לעדכוני Android. קובצי הבדיקה של TLS נבנים בנפרד ל־Android API 35 עם Clang 18 ובלי libc. הם אינם ספריות AOSP מהתג הזה.

## מה נבדק במקור ומה המשמעות

| מקור קבוע | ממצא | מה נדרש ב־AndroDos |
| --- | --- | --- |
| [bionic: docs/elf-tls.md](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/docs/elf-tls.md) | TLS כולל תמונת נתונים התחלתית לכל ספרייה, נתונים מאופסים ואחסון פרטי לכל תהליכון; קיימים כמה מודלי גישה | נבנתה תשתית לאחסון ולגישה דינמית, עם קוד מהודר אמיתי; המודלים הסטטיים עדיין אינם נתמכים |
| [bionic: libc/private/bionic_tls.h](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/private/bionic_tls.h) | יש מבנה bionic_tcb, slots ומידע פרטי של pthread נוסף על משתני ELF TLS | יש למפות גם את מבני bionic ואת הגישה אליהם; אחסון ELF TLS לבדו אינו מימוש של bionic |
| [bionic: libc/bionic/pthread_create.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_create.cpp) | יצירת תהליכון תלויה ב־mmap/mprotect, מחסנית, clone עם CLONE_SETTLS, מסכות אותות ותיאום התחלה | נדרש מימוש מחזור חיים לתהליכון מול Windows, חיבור האחסון לפני קוד אורח, המתנה, שגיאות וניקוי. האורח כבר יכול ליצור תהליכוני Windows דרך ABI המשאבים שלנו; pthread_create של bionic עדיין אינו מחובר |
| [bionic: pthread_once.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_once.cpp) | אתחול חד־פעמי משתמש באטומיקה ובהמתנה פרטית על מילה של 32 ביט | נבנה ללא שינוי ונבדק תחת התנגשות ב־Windows עם port של ממשק ההמתנה |
| [bionic: __cxa_guard.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/__cxa_guard.cpp) | ABI לאתחול משתנה static מקומי כולל acquire, release ו־abort | נבנה ללא שינוי; נבדקו קריאות שהמהדר יצר, המתנה, פרסום נתונים וביטול/ניסיון חוזר |
| [bionic: pthread_mutex.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_mutex.cpp) | LP64 מפריד מצב אטומי ובעלים; המסלולים הרגיל, הרקורסיבי ו־errorcheck משתמשים בהמתנה פרטית | נבנה מקורית עם עטיפות למצב פרטי ללא PI, זהות בעלים, errno ו־deadline בשני שעונים |
| [bionic: pthread_cond.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_cond.cpp) | המתנה משחררת mutex ורוכשת אותו מחדש; signal/broadcast משתמשים במונה אטומי ובהשכמה | נבנה מקורית; נבדקים predicate בלולאה, תפוגה ורכישת הנעילה מחדש |
| [bionic: pthread_key.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_key.cpp) | seq מונע החזרת ערך ממפתח שנמחק והוקצה מחדש; cleanup מאפס ערך וקורא destructors עד ארבעה סבבים | נבנה ללא שינוי עם אחסון key data פרטי ב־ELF TLS שלנו |
| [bionic: pthread_exit.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_exit.cpp) | ניקוי מפתחות קודם לשחרור TLS וסיום התהליכון; קוד היציאה מטפל גם ב־C++ destructors ואותות | המימוש המקורי אינו נבנה. hook שלנו מפעיל רק ניקוי מפתחות בחזרה רגילה, לפני done; שאר חוזי היציאה עדיין חסרים |
| [ART: runtime/thread-current-inl.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread-current-inl.h) | המסלול של bionic קורא ל־__get_tls ומשתמש ב־TLS_SLOT_ART_THREAD_SELF; המסלול האחר משתמש ב־self_tls_ | יש לבחור ולבדוק מסלול בנייה והתאמה מפורש. עצם היכולת לקרוא משתנה TLS אינה מחברת את Thread::Current של ART |
| [ART: runtime/thread.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread.h) | Thread כולל שדות שמשמשים קוד מהודר, מצב תהליכון, GC ומצביע thread_local | נדרשות בדיקות של שיוך תהליכון, offsets, attach/detach ושל קוד ART מהודר, לצד חיבור האחסון |
| [ART: runtime/thread-inl.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread-inl.h) | גישה למצב תהליכון ונתוני הקצאה קשורה לסנכרון ול־GC | יש להשלים פרימיטיבים של המתנה, נעילה, זיכרון והקצאה; אין כאן עדיין מימוש שלהם עבור ART |
| [ART: runtime/Android.bp](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/Android.bp) | בחירת מקורות host כוללת monitor_linux.cc, runtime_linux.cc ו־thread_linux.cc | נדרשת עבודת port ומערכת בנייה משלנו. דגל host במקור הזה אינו מוכיח תמיכה ב־Windows |

המיפוי הראשוני הורחב עם המקור והכותרות של רכיבי האתחול והסנכרון; 24 הקבצים נבדקים מול ההצמדה. לא נבדקו כאן כל תלויות AOSP, כל נתיבי ה־assembler או כל דרישות bionic ו־ART.

## ההתקדמות שנבחרה: אחסון לתהליכון (TLS דינמי)

המנוע תומך כעת ב־PT_TLS, בסמלי STT_TLS ובתמונת אתחול שנלקחת אחרי relocations. בכל שיוך לתהליכון נבנה עותק מיושר של הנתונים ההתחלתיים ומאופס יתר הבלוק. שיוך וניתוק מפורשים מפרידים את מחזור החיים של האורח מהאחסון של Windows.

ב־x64 נבדק מודל General Dynamic עם DTPMOD64/DTPOFF64 וקריאה ל־__tls_get_addr דרך גשר ABI שלנו. ב־ARM64 נבדק TLSDESC עם resolver משלנו שמחזיר את ההפרש ממצביע התהליכון, ושומר את הרגיסטרים לפי המסלול הנבדק. המנוע אינו משנה את מצביע התהליכון של Windows. קוד האורח ב־ARM64 נבנה עם x18 שמור ל־Windows.

[בדיקות המימוש ותוצאות Windows](ENGINE-TLS-VALIDATION.md) מתעדות מה רץ בפועל. המימוש אינו כולל Initial Exec או Local Exec, runtime מלא של pthread, destructors של C++ TLS, טעינה דינמית מאוחרת או פריסת ה־TCB של bionic.

## מצב שכבת המשאבים

נוסף [מימוש משאבים שמופעל מתוך האורח](ENGINE-RESOURCES-VALIDATION.md): הקצאה, שינוי הגנות ושחרור זיכרון, יצירת עובדים עם TLS, join והמתנה/השכמה על כתובת. נבדקו הפעולות האמיתיות של Windows. זוהי תשתית שלנו, עם חוזה מפורש ומוגבל; היא עדיין אינה החוזה של mmap, clone, pthread או futex של Android.

## רכיבי AOSP שנבנו והורצו

[בדיקות התהליכונים](ENGINE-THREADS-VALIDATION.md) כוללות pthread_once, C++ guard,
pthread_mutex, pthread_cond ו־pthread_key מאותו commit. חמשת קובצי האלגוריתם לא נערכו;
שמות כניסה פנימיים של mutex/condition שונו בדגלי מהדר והוסתרו, והעטיפות
מגבילות אחסון ומצבים. נוסף port להמתנה פרטית עם deadline מוחלט לפי שעון
מונוטוני או זמן־אמת, זהות בעל נעילה, errno ו־clock_gettime. זו אינה בנייה
מלאה של bionic או מימוש של TCB ו־Linux TID. create/join נבחרים מחוברים לעובדי Windows דרך port שלנו, וניקוי מפתחות רץ לפני ניתוק TLS. קוד create/exit המקורי אינו נבנה.

הספרייה משתמשת בשבעה imports מפורשים של המנוע, וב־x64 גם ב־__tls_get_addr.
הבנייה בודקת את הרשימה ואת היעדר חשיפת הכניסות הפנימיות. הקוד המקורי,
האובייקטים, פקודות הבנייה, ניסוי baseline ללא sysroot מלא והסכומים נשמרים
בארטיפקט. [עדויות האתחול הקודמות](ENGINE-AOSP-VALIDATION.md) נשמרו כהיסטוריה.

## ניסיון בנייה ישיר של ART

[ניסוי ART](ART-BRINGUP-STATUS.md) הוסיף קומפילציה של קובצי ליבה אמיתיים,
מחוללי layout ודגלים מקוריים, ותצורות Linux/Android ELF/Windows Native.
המדגם עבר ב־Linux; במסלול Android ELF נותר תוצר APEX חסר. לא בוצעו
עדיין קישור libart או הרצת Java. קוד המנוע לא השתנה בניסוי הזה.

## סדר העבודה הבא

1. לחבר את חוזי הזיכרון והתהליכונים הנדרשים בפועל אל שכבת המשאבים שנבדקה, כולל errno, מחסנית, TLS/TCB, מסכות אותות וסמנטיקת המתנה. שם דומה של פונקציה אינו התאמה מספקת.
2. להשלים מתוך הבנייה את מפת הסמלים, גרסאות הסמלים, TLS סטטי, סנכרון ומיפוי קבצים; לכל דרישה להוסיף בדיקת אורח שמפעילה את המסלול.
3. להריץ Java על ART בתוך AppContainer ורק לאחר מכן לחבר Android Framework ומחזור חיים של APK.

הסדר הוא תוכנית עבודה, לא דיווח שהשלבים כבר הושלמו. הצלחת קובצי הבדיקה הנוכחיים אינה הוכחה ש־ART נטען או ש־APK פועל.

## חזרה על אימות המקורות

```sh
python3 scripts/audit-engine-aosp.py --output artifacts/aosp-source-audit.json
```

דוח אימות המקור מציין `built_art: false` ו־`built_bionic: false`; הוא אינו דוח בנייה. [דוח בניית הרכיבים](evidence/aosp-threads/component-build-report.json) מתעד בנפרד את חמשת הקבצים שהודרו ואת היעדר הבנייה של runtime מלא. לצורך בדיקה ללא רשת אפשר לספק `--offline-dir` עם הקבצים שנשמרו בנתיבים `<project>/<path>`; במקרה הזה הדוח מציין שהאימות נעשה על עותק מקומי.
