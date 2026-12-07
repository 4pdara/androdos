# בדיקה על המחשב שלך: נתונים שורדים הפעלה מחדש של Windows

זו חבילת בדיקה, לא גרסה להפצה. היא מכילה את המנוע, ה-runtime, ה-Framework
ואפליקציית הבדיקה החתומה, בדיוק כפי שנבדקו ב-CI באותה ריצה
(`bundle-manifest.json` מפרט כל קובץ עם SHA-256).

## מה צריך
- Windows 10/11 x64. לא צריך הרשאות מנהל.
- אם Windows מבקש Microsoft Visual C++ Redistributable, להתקין את הגרסה
  הרשמית של Microsoft (x64).

## שלבים
1. לחלץ את ה-zip לתיקייה רגילה, למשל `C:\AndroDosTest`.
2. לפתוח PowerShell בתיקייה ולהריץ:
   `powershell -ExecutionPolicy Bypass -File .\owner-reboot-test.ps1 before`
3. האפליקציה נפתחת בחלון. ללחוץ פעם אחת על הכפתור העליון (המונה), ולסגור את החלון.
4. להפעיל מחדש את Windows (הפעלה מחדש מלאה).
5. לפתוח PowerShell באותה תיקייה ולהריץ:
   `powershell -ExecutionPolicy Bypass -File .\owner-reboot-test.ps1 after`
6. האפליקציה צריכה להיפתח ולהציג את המונה השמור. ללחוץ שוב פעם אחת ולסגור.
7. לשלוח את `owner-reboot-report.json` (ואם נכשל, גם את קובצי `engine-*.log`).

## מה הדוח מוכיח
- `restarted`: זמן העלייה של Windows אחרי השלב השני מאוחר מזה של הראשון.
- `before.run.proof` ו-`after_run.proof`: ההוכחה של המנוע לכל ריצה: AppContainer,
  ה-SID של האפליקציה (זהה לפני ואחרי), ומצב הנתונים.
- `clicks_after_restart` שווה למה שנשמר לפני ההפעלה מחדש, והמונה עלה ב-1.

הנתונים נשמרים ב-`%LOCALAPPDATA%\AndroDos owner test`. אפשר למחוק את התיקייה בסוף.
