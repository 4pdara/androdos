# AndroDos — אנדרודוס

אפליקציות אנדרואיד על Windows. יעד הפיתוח הראשון הוא Windows x64; התאמת ARM64 מלאה תגיע בהמשך.

**כיוון הפיתוח הנוכחי: מנוע עצמאי של AndroDos.** בתיקיית [`engine`](engine) יש טוען ELF, בידוד AppContainer, זיכרון, תהליכונים ו־TLS. שני APKs חתומים מסוג NativeActivity עם קוד NDK נבדקו ב־Windows x64 וב־ARM64. **ב־3 בדצמבר 2026 אומתה גם הרצת Java מתוך APK בדיקה חתום דרך ART המקורי בתוך ה־AppContainer של המנוע העצמאי, ב־Windows 2022 ו־2025 x64, כולל JNI, חריגה, GC וכיבוי תקין של ה־VM.** [הוכחת הרצת Java והיקף התמיכה](docs/ART-JAVA-WINDOWS-VALIDATION.md) · [בדיקות APK עם קוד native](docs/NATIVE-APK-VALIDATION.md).

**היקף האימות:** זהו מסלול בדיקה מוגבל לחבילה מהימנה. תמיכה כללית באפליקציות Java/Kotlin, במחזור חיי Activity, בממשק Android ובשירותי Google עדיין חסרה. הצלחת בדיקת Java אינה מוכנות להפצה של אפליקציות רגילות. [יעדי ההפצה והחסרים](docs/RELEASE-X64.md).

**רכיבי ART ב־Windows:** נבנו המתורגמן המקורי, ספריות JNI/ICU ושבע ספריות Java מקוריות. Palette ושירותי התהליכונים מחוברים למתאמי Windows שלנו. [מצב ופקודות הבנייה](art/windows/vm/README.md) · [פרופיל ספריות Java](art/windows/java/README.md).

**זיכרון ו־DEX:** ספק Windows אמיתי מחובר ל־`MemMap` המקורי, וטוען DEX/ZIP מקורי מאמת חבילות בתוך AppContainer. בדיקות קריאה ואימות אלה נשארות נפרדות מהוכחת הרצת Java. [בדיקות MemMap](docs/ART-MEMMAP-WINDOWS.md) · [בדיקות DEX](docs/ART-DEX-WINDOWS.md).

[בסיס הייחוס של ART ב־Linux](docs/ART-VM-STATUS.md) · [תכנון המנוע](docs/ENGINE-DESIGN.md) · [בדיקת אבטחת שרשרת APK](docs/NATIVE-APK-SECURITY-REVIEW.md) · [בדיקות Windows האוטומטיות](https://github.com/4pdara/androdos/actions/workflows/art-dex-windows.yml).

האלפא הקודמת עם מנועים חיצוניים הוצאה ממסלול הפיתוח הפעיל. ההורדות והוראות השימוש שלה עברו ל[תיעוד היסטורי](docs/LEGACY-ALPHA.md). בדיקותיה ופרסומה זמינים להפעלה ידנית בלבד.

## בניית המנוע העצמאי

על Windows, נדרשים CMake וכלי C++ של Visual Studio עבור x64.

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release --parallel 2
```

[הוראות ובדיקות APK מקוריות](docs/NATIVE-APK-VALIDATION.md) · [בדיקות Windows האוטומטיות](https://github.com/4pdara/androdos/actions/workflows/art-dex-windows.yml) · [יעדי ההפצה והיכולות החסרות](docs/RELEASE-X64.md).
