# חיבור AOSP למנוע AndroDos: מקור קבוע ודרישות ראשונות

נקודת הייחוס היא התג `android-16.0.0_r1`, שנפתר לשני commits קבועים:

| רכיב | commit |
| --- | --- |
| bionic | `09a271af557444c9a6b3f3146d6d474156fd6cdb` |
| ART | `ed6c006bd06ae060bd9698fd2cb25c4865512ec3` |

[קובץ הנעילה](../engine/aosp-sources.lock.json) שומר שבעה נתיבי מקור וסכומי SHA-256. הסקריפט `scripts/audit-engine-aosp.py` מוריד את הקבצים מה־commit הקבוע ב־Gitiles ומשווה את הבתים והסכומים. CI מפעיל את האימות ומפרסם דוח בתוך `engine-elf-fixtures`. קוד AOSP עצמו לא הועתק לקוד המנוע בשלב הזה.

זהו מיפוי ראשון של דרישות, ולא בנייה מלאה של ART או של bionic. התג משמש נקודת ייחוס לפיתוח, ולא בחירת גרסת ייצור או התחייבות לעדכוני Android. קובצי הבדיקה של TLS נבנים בנפרד ל־Android API 35 עם Clang 18 ובלי libc. הם אינם ספריות AOSP מהתג הזה.

## מה נבדק במקור ומה המשמעות

| מקור קבוע | ממצא | מה נדרש ב־AndroDos |
| --- | --- | --- |
| [bionic: docs/elf-tls.md](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/docs/elf-tls.md) | TLS כולל תמונת נתונים התחלתית לכל ספרייה, נתונים מאופסים ואחסון פרטי לכל תהליכון; קיימים כמה מודלי גישה | נבנתה תשתית לאחסון ולגישה דינמית, עם קוד מהודר אמיתי; המודלים הסטטיים עדיין אינם נתמכים |
| [bionic: libc/private/bionic_tls.h](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/private/bionic_tls.h) | יש מבנה bionic_tcb, slots ומידע פרטי של pthread נוסף על משתני ELF TLS | יש למפות גם את מבני bionic ואת הגישה אליהם; אחסון ELF TLS לבדו אינו מימוש של bionic |
| [bionic: libc/bionic/pthread_create.cpp](https://android.googlesource.com/platform/bionic/+/09a271af557444c9a6b3f3146d6d474156fd6cdb/libc/bionic/pthread_create.cpp) | יצירת תהליכון תלויה ב־mmap/mprotect, מחסנית, clone עם CLONE_SETTLS, מסכות אותות ותיאום התחלה | נדרש מימוש מחזור חיים לתהליכון מול Windows, חיבור האחסון לפני קוד אורח, המתנה, שגיאות וניקוי. האורח כבר יכול ליצור תהליכוני Windows דרך ABI המשאבים שלנו; pthread_create של bionic עדיין אינו מחובר |
| [ART: runtime/thread-current-inl.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread-current-inl.h) | המסלול של bionic קורא ל־__get_tls ומשתמש ב־TLS_SLOT_ART_THREAD_SELF; המסלול האחר משתמש ב־self_tls_ | יש לבחור ולבדוק מסלול בנייה והתאמה מפורש. עצם היכולת לקרוא משתנה TLS אינה מחברת את Thread::Current של ART |
| [ART: runtime/thread.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread.h) | Thread כולל שדות שמשמשים קוד מהודר, מצב תהליכון, GC ומצביע thread_local | נדרשות בדיקות של שיוך תהליכון, offsets, attach/detach ושל קוד ART מהודר, לצד חיבור האחסון |
| [ART: runtime/thread-inl.h](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/thread-inl.h) | גישה למצב תהליכון ונתוני הקצאה קשורה לסנכרון ול־GC | יש להשלים פרימיטיבים של המתנה, נעילה, זיכרון והקצאה; אין כאן עדיין מימוש שלהם עבור ART |
| [ART: runtime/Android.bp](https://android.googlesource.com/platform/art/+/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/runtime/Android.bp) | בחירת מקורות host כוללת monitor_linux.cc, runtime_linux.cc ו־thread_linux.cc | נדרשת עבודת port ומערכת בנייה משלנו. דגל host במקור הזה אינו מוכיח תמיכה ב־Windows |

הממצאים בטבלה מבוססים על קריאת שבעת הקבצים המוצמדים. לא נבדקו כאן כל תלויות AOSP, כל נתיבי ה־assembler או כל דרישות bionic ו־ART.

## ההתקדמות שנבחרה: אחסון לתהליכון (TLS דינמי)

המנוע תומך כעת ב־PT_TLS, בסמלי STT_TLS ובתמונת אתחול שנלקחת אחרי relocations. בכל שיוך לתהליכון נבנה עותק מיושר של הנתונים ההתחלתיים ומאופס יתר הבלוק. שיוך וניתוק מפורשים מפרידים את מחזור החיים של האורח מהאחסון של Windows.

ב־x64 נבדק מודל General Dynamic עם DTPMOD64/DTPOFF64 וקריאה ל־__tls_get_addr דרך גשר ABI שלנו. ב־ARM64 נבדק TLSDESC עם resolver משלנו שמחזיר את ההפרש ממצביע התהליכון, ושומר את הרגיסטרים לפי המסלול הנבדק. המנוע אינו משנה את מצביע התהליכון של Windows. קוד האורח ב־ARM64 נבנה עם x18 שמור ל־Windows.

[בדיקות המימוש ותוצאות Windows](ENGINE-TLS-VALIDATION.md) מתעדות מה רץ בפועל. המימוש אינו כולל Initial Exec או Local Exec, pthread API, מפתחות pthread, destructors של C++ TLS, טעינה דינמית מאוחרת או פריסת ה־TCB של bionic.

## מצב שכבת המשאבים

נוסף [מימוש משאבים שמופעל מתוך האורח](ENGINE-RESOURCES-VALIDATION.md): הקצאה, שינוי הגנות ושחרור זיכרון, יצירת עובדים עם TLS, join והמתנה/השכמה על כתובת. נבדקו הפעולות האמיתיות של Windows. זוהי תשתית שלנו, עם חוזה מפורש ומוגבל; היא עדיין אינה החוזה של mmap, clone, pthread או futex של Android.

## סדר העבודה הבא

1. להכין ניסוי בנייה של רכיב AOSP מה־commits המוצמדים ולשמור את פקודות הבנייה, תלויות חסרות ונתיבי מערכת ההפעלה שנבחרו.
2. לחבר את חוזי הזיכרון והתהליכונים הנדרשים בפועל אל שכבת המשאבים שנבדקה, כולל errno, מחסנית, TLS/TCB, מסכות אותות וסמנטיקת המתנה. שם דומה של פונקציה אינו התאמה מספקת.
3. להשלים מתוך הבנייה את מפת הסמלים, גרסאות הסמלים, TLS סטטי, סנכרון ומיפוי קבצים; לכל דרישה להוסיף בדיקת אורח שמפעילה את המסלול.
4. להריץ Java על ART בתוך AppContainer ורק לאחר מכן לחבר Android Framework ומחזור חיים של APK.

הסדר הוא תוכנית עבודה, לא דיווח שהשלבים כבר הושלמו. הצלחת קובצי הבדיקה הנוכחיים אינה הוכחה ש־ART נטען או ש־APK פועל.

## חזרה על אימות המקורות

```sh
python3 scripts/audit-engine-aosp.py --output artifacts/aosp-source-audit.json
```

הדוח מציין במפורש `built_art: false` ו־`built_bionic: false`. לצורך בדיקה ללא רשת אפשר לספק `--offline-dir` עם הקבצים שנשמרו בנתיבים `<project>/<path>`; במקרה הזה הדוח מציין שהאימות נעשה על עותק מקומי.
