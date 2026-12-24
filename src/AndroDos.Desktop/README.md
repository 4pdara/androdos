# AndroDos.Desktop

WPF desktop frontend (`net10.0-windows`) implementing the approved UI specification in [`docs/ui/DESIGN.md`](../../docs/ui/DESIGN.md) over `AndroDos.Core`.

## Screen & Resource Map

| Area / Screen | Files |
| --- | --- |
| Application shell, resource wiring, single-instance guard | `App.xaml`, `App.xaml.cs`, `app.manifest` |
| Texts in Hebrew, English and French, and the switch between them | `../AndroDos.Core/Languages/`, `Controls/UiText.cs`, `Services/FileMenus.cs`, `MainWindow.Languages.cs` (smoke check) |
| Main window, sidebar at the start of the line (right in Hebrew), "מצב המערכת" card, shortcuts, smoke capture | `MainWindow.xaml`, `MainWindow.xaml.cs` |
| Brand logo (`DrawingImage` / `Geometry` from approved SVGs + window icon) | `Assets/Logo.xaml`, `Services/ThemeManager.cs` |
| Themes (Light, Dark, Windows High Contrast via `SystemParameters.HighContrast`) | `Themes/Tokens.xaml`, `Themes/Light.xaml`, `Themes/Dark.xaml`, `Themes/HighContrast.xaml` |
| Shared control styles, 5-state controls, visible focus rings | `Themes/Controls.xaml`, `Controls/TextBoxHelper.cs`, `Controls/Converters.cs`, `Controls/StatusPill.xaml` (.cs) |
| Home / Apps, search, status filter chips with counts, drop zone, empty & zero-search states, crash recovery banner | `Views/AppsView.xaml`, `Views/AppsView.xaml.cs` |
| Order of the apps (name, installation date, last use, size) and the icon grid; the order itself is Core's `AppOrder.cs` | `Views/AppsView.Arrange.cs`, `Controls/AppIconList.cs`, `MainWindow.Arrange.cs` |
| Install APK (3-step flow, pre-install signature verification, note for apps that run translated from ARM, invalid-signature error) | `Views/InstallApkView.xaml`, `Views/InstallApkView.xaml.cs` |
| App Details (hero, compatibility status, permissions, per-app graphics, AppContainer folder, SHA-256) | `Views/AppDetailsView.xaml`, `Views/AppDetailsView.xaml.cs` |
| What the X of an app's window does, the list of what runs in the background, Open and Close; the choice itself is Core's `AppBackground.cs` | `MainWindow.Background.cs`, `Views/AppsView.xaml`, `Views/AppDetailsView.xaml` |
| Settings (engine bundle folder + inline validation, graphics, theme, storage, default permissions, language, updates, diagnostics, legal links) | `Views/SettingsView.xaml`, `Views/SettingsView.xaml.cs` |
| First Run welcome screen | `Views/FirstRunView.xaml`, `Views/FirstRunView.xaml.cs` |
| Report a Problem dialog (per-item checkboxes, live cleaned preview from Core's `ProblemReport`, privacy policy link, local ZIP save; never uploads) | `Dialogs/ReportProblemDialog.xaml`, `Dialogs/ReportProblemDialog.xaml.cs`, `Services/ProblemReportPreviewBuilder.cs` |
| Error / Confirmation dialogs (collapsible technical details, destructive confirmations) | `Dialogs/AppMessageDialog.xaml`, `Dialogs/AppMessageDialog.xaml.cs` |
| Accessibility Statement, Privacy Policy & Terms | `Dialogs/LegalDocumentDialog.xaml`, `Dialogs/LegalDocumentDialog.xaml.cs`, `Services/LegalTexts.cs`, `Services/LegalDocument.cs` (headings and bullets) |
| List of changes (once after each update; button in the settings; texts from `docs/update-notes/`) | `Dialogs/ReleaseNotesDialog.xaml`, `Dialogs/ReleaseNotesDialog.xaml.cs`, `MainWindow.ReleaseNotes.cs` |
| Open source licences (button on the terms; `THIRD-PARTY-NOTICES.txt` beside the program, from `packaging/`) | `Dialogs/OpenSourceLicencesDialog.xaml`, `Dialogs/OpenSourceLicencesDialog.xaml.cs`, `MainWindow.Licences.cs` (smoke capture) |
| Desktop preferences, APK icon extraction with letter-tile fallback, formatting | `Models/UiModels.cs`, `Services/DesktopPreferencesStore.cs`, `Services/ApkIconLoader.cs`, `Services/FormatHelper.cs` |

## Keyboard Shortcuts

- `Ctrl+O` — Install APK (opens Install view and APK file picker)
- `Ctrl+F` — Focus app search box
- `Ctrl+,` — Open Settings
- `Ctrl+1` / `Ctrl+2` / `Ctrl+3` — Switch between Apps, Install APK, and Settings
- `Ctrl+R` — Open Report a Problem dialog
- `Alt+Right` / `Esc` — Navigate back from App Details (or close modal dialogs)
- `F5` — Refresh installed library
- In the icon grid: arrows, `Home`, `End` — move; `Enter` — open the app; menu key or `Shift+F10` — its other actions
