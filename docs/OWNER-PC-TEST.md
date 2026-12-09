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

## בדיקת ה-GPU (owner-gpu-auto.ps1)

1. לפתוח PowerShell בתיקיית החבילה ולהריץ:
   `powershell -ExecutionPolicy Bypass -File .\owner-gpu-auto.ps1`
2. שתי אפליקציות נפתחות ונסגרות לבד, פעמיים כל אחת (כ-3 דקות). לא לסגור אותן.
3. לשלוח את `owner-gpu-report.json` (ואם ריצה נכשלה, גם את קובצי `gpu-test-*.log`).

אבחון GPU בלבד (כמה שניות, בלי חלון):
`powershell -ExecutionPolicy Bypass -File .\owner-gpu-auto.ps1 -Diagnose`
ולשלוח את `owner-gpu-diagnose.json`. הוא מפרט את כרטיסי המסך כפי ש-Direct3D 11
רואה אותם, יצירת התקן D3D11 מחוץ ל-AppContainer ובתוכו, וכל בקשת תצוגה של ANGLE
עם קוד השגיאה שלה. אין בו שם משתמש, שם מחשב או נתיב.

GPU test (English): run `owner-gpu-auto.ps1` as above and send
`owner-gpu-report.json`; `-Diagnose` writes only `owner-gpu-diagnose.json`
(adapters, Direct3D 11 inside and outside the AppContainer, each ANGLE display
request with its error). Neither file holds a user name, computer name or path.
Both scripts find the app window among the windows of the engine they started
(fixed 2026-12-08: the GPU script never found it before) and are run in CI from
this bundle with Windows PowerShell 5.1 before the bundle is published.
