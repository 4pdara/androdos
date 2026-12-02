# AndroDos — אנדרודוס

אפליקציות אנדרואיד על Windows. יעד הפיתוח הראשון הוא Windows x64; התאמת ARM64 מלאה תגיע בהמשך.

**כיוון הפיתוח הנוכחי: מנוע עצמאי של AndroDos.** בתיקיית [`engine`](engine) יש טוען ELF, תהליך AppContainer, אחסון TLS וממשק משאבים ל־Windows. נוספו בנייה והרצה של חמישה רכיבי סנכרון ותהליכונים מקוריים מתוך AOSP, עם שכבת התאמה שלנו, ב־Windows x64 וב־ARM64. **המנוע העצמאי מריץ כעת שני APKs חתומים מסוג NativeActivity עם קוד NDK בלבד, ב־Windows x64 וב־ARM64, עם אימות התמונה שצוירה ובידוד AppContainer. זו הדגמת פיתוח מוגבלת; הרצת Java/Kotlin ו־Activity רגילה במנוע Windows עדיין אינה נתמכת.** [הדגמה, הורדה והוכחות הרצה](docs/NATIVE-APK-VALIDATION.md) · [בדיקת אבטחת השרשרת](docs/NATIVE-APK-SECURITY-REVIEW.md). [תוצאות בניית ART והחסמים](docs/ART-BRINGUP-STATUS.md) · [התצורה ואבני הדרך](docs/ENGINE-DESIGN.md) · [תוצאות AOSP האחרונות](docs/ENGINE-THREADS-VALIDATION.md) · [מיפוי הדרישות](docs/AOSP-BRINGUP.md) · [הרצות אוטומטיות](https://github.com/4pdara/androdos/actions/workflows/native-engine.yml).

**שלב ART חדש:** נבנו `libart` המקורית ושבע ספריות Java של Android מקוד מקור מאומת. ב־Linux x64 נוצרה VM אמיתית והורץ קוד Java מתוך APK בדיקה חתום, כולל JNI, תהליכון Java, הקצאות ואיסוף זיכרון. נוספו תיקוני אבטחה, שלוש בדיקות JNI והקשחת 23 ספריות. זהו בסיס ייחוס ל־Linux; החיבור למנוע Windows ולמחזור חיי Activity עדיין נדרש. [תוצאות, היקף האימות ועדויות](docs/ART-VM-STATUS.md).

**התאמת שירותי ART ל־Windows:** נוסף לקוח Palette מקורי של AOSP עם מתאם Windows לתזמון תהליכונים ולמדידת זמנים, וגשר ניסיוני שמאפשר לקוד ELF במנוע לקרוא לשירותים האלה בתוך AppContainer. עדיין אין VM של ART ב־Windows. [מצב ההתאמה](docs/ART-WINDOWS-STATUS.md) · [הגשר ובדיקת ההרצה המבודדת](docs/ART-PALETTE-ENGINE.md).

**רכיב הזיכרון המקורי של ART ב־Windows x64:** המחלקה המקורית `MemMap` נבנית עם התאמות Windows מפורשות וספק זיכרון אמיתי. היא מחוברת למסלול הבדיקה בתוך AppContainer; עדיין אין מכונת Java ב־Windows. [היקף התמיכה והאימות](docs/ART-MEMMAP-WINDOWS.md).

**מצב החיבור ל־Windows:** נטענים ומאומתים קובצי DEX מתוך APK, ונבנים קובצי התהליכונים, המתורגמן, JNI, הערימה ומנהל החריגות המקוריים של ART. שירותי המערכת נבדקים ב־Windows. מסלול המנוע נבדק גם בתוך AppContainer. מכונת ART מלאה והרצת Java/Kotlin במנוע Windows עדיין חסרות. [מצב ופקודות הבנייה](art/windows/vm/README.md) · [בדיקות DEX](docs/ART-DEX-WINDOWS.md) · [חסמי קישור ה־runtime](docs/ART-WINDOWS-RUNTIME-PORT.md).

האלפא הקודמת עם מנועים חיצוניים הוצאה ממסלול הפיתוח הפעיל. ההורדות והוראות השימוש שלה עברו ל[תיעוד היסטורי](docs/LEGACY-ALPHA.md). בדיקותיה ופרסומה זמינים להפעלה ידנית בלבד.

## בניית המנוע העצמאי

על Windows, נדרשים CMake וכלי C++ של Visual Studio עבור x64.

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release --parallel 2
```

[הוראות ובדיקות APK מקוריות](docs/NATIVE-APK-VALIDATION.md) · [בדיקות Windows האוטומטיות](https://github.com/4pdara/androdos/actions/workflows/art-dex-windows.yml) · [יעדי ההפצה והיכולות החסרות](docs/RELEASE-X64.md).
