# AndroDos Desktop UI Design Specification

**Target application:** `src/AndroDos.Desktop` (.NET 10 WPF, Windows 10/11 x64)  
**Audience:** Ordinary Israeli PC users (Hebrew, `FlowDirection="RightToLeft"`, `lang="he"`); also in English and French, left to right (6.1)  
**Release stage:** Public Beta (`בטא ציבורית`)  
**Accessibility target:** Israeli Standard IS 5568 Part 1 (WCAG 2.2 AA), Windows High Contrast, Narrator & NVDA screen readers, 200% DPI scaling  
**Mockups directory:** [`docs/ui/mockups/index.html`](mockups/index.html)  
**Logo assets directory:** [`docs/ui/logo/preview.html`](logo/preview.html)

---

## 1. Design Philosophy & Brand Identity

### 1.1 Visual Direction & Product Tone
AndroDos runs ordinary Android apps (APK files) directly in native Windows windows inside isolated Windows AppContainer sandboxes—without a virtual machine or emulator.

Following the owner's chosen visual direction, the application adopts a **bright, calm Windows 11-native desktop aesthetic**:

- **Light, crisp window with Royal Blue accent:** A clean cool-tinted canvas (`#F6F8FC`), a softly separated right-hand navigation rail (`#EDF1F7`), crisp white app cards (`#FFFFFF`), a welcoming sky-blue dashed APK drop zone (`#EEF4FD` / `#3B76E8`), and a clear **Royal Blue** interactive accent (`#2563EB`) for primary actions (`+ התקנת APK`, `פתח`), active navigation pills, and active filter chips.
- **Warm brand signature (Dark Navy & Orange Arch-A):** The chosen AndroDos brand mark—an origami-folded warm orange **"A"** with a sweeping arch on a deep midnight navy rounded square (`#141E30`)—anchors the title bar, sidebar header, onboarding, and desktop/taskbar icon. Dark mode draws directly from the logo's midnight navy (`#0E1523` / `#141E30`) paired with luminous blue (`#5B96FF`) for effortless visual harmony.
- **Honest and transparent:** Most user-supplied APKs have never been tested by us and are always labeled **לא נבדק עדיין** (Not tested yet)—never "works". Missing Google services (`ללא שירותי גוגל`: Google Play, Sign-in with Google, Push notifications) and AppContainer sandboxing (`ארגז חול פעיל`) stay visibly documented right in the sidebar and in install/settings flows.
- **Pure WPF buildability:** Every surface, border, icon, state, and focus ring maps directly to native `.NET 10` WPF primitives (`Grid`, `DockPanel`, `StackPanel`, `WrapPanel`, `Border`, `Path`, `ResourceDictionary`, `DynamicResource`, `FocusVisualStyle`, `SystemColors`). No web-only effects (no CSS backdrop blur / glassmorphism, no mesh gradients).

### 1.2 Chosen Logo & SVG Asset System (`docs/ui/logo/`)
No third-party trademarks or logos (no Google, Android robot, Microsoft, or Windows logos) are used anywhere in the product or mockups.

- **Mark geometry — "The Orange Arch-A":**
  - Two clean geometric diagonal ribbons meeting at a flat apex with a subtle diagonal fold, crossed by a sweeping semicircular arch ribbon rising from both feet.
  - **Colours:** Warm golden-orange (`#FFA02A`) through core tangerine (`#FB7D1C`) to deep vermilion (`#DC401B`) for dimensional folded facets; set on a rounded dark navy square (`#192438` → `#111A2B`, `rx="58"` on a `256×256` grid) with matching dark navy wordmark typography (`#141E30`, `Segoe UI Variable Display` / `Segoe UI` SemiBold).
- **SVG deliverables in `docs/ui/logo/`:**

| File | Description | Primary Usage |
| --- | --- | --- |
| [`app-icon.svg`](logo/app-icon.svg) | Full-colour orange Arch-A on the dark navy rounded square (`256×256`) | Windows taskbar / `.ico` source, window title bar (`20×20`), sidebar lockup (`38×38`), First Run hero (`64×64`) |
| [`mark-transparent.svg`](logo/mark-transparent.svg) | Full-colour orange Arch-A alone on a transparent background (`256×256`) | Dark surfaces, splash screens, documentation headers, flexible lockups |
| [`mark-mono-dark.svg`](logo/mark-mono-dark.svg) | Single-colour dark navy (`#141E30`) unified `evenodd` path (`256×256`) | Light print, monochrome badges, subtle watermarks |
| [`mark-mono-light.svg`](logo/mark-mono-light.svg) | Single-colour white (`#FFFFFF`) unified `evenodd` path (`256×256`) | Dark monochrome contexts, Windows High Contrast, tray templates |
| [`wordmark.svg`](logo/wordmark.svg) | App icon tile paired with `AndroDos` wordmark (`600×144`, `#141E30`) | Light-background headers, website/download banners, installer banners |
| [`preview.html`](logo/preview.html) | Interactive verification sheet on light & dark surfaces at `16`, `24`, `32`, `48`, and `256 px` | Design QA & sharpness check |

- **Dark & High Contrast logo framing:** On dark backgrounds (`#0E1523` / `#141E30`), apply a `1px` subtle ring (`#33486B`) around `app-icon.svg` so the dark navy tile edges stay crisp; in Windows High Contrast, frame with `2px` `WindowTextBrushKey` (`#FFFFFF`).
- **App icons in the real app vs. mockups:** The real app extracts and displays each installed APK's own icon (with a geometric fallback monogram tile if none exists). Mockups use generic geometric vector icons (`נגן מוזיקה`, `מתכונים`, `עורך תמונות`, `קורא ספרים`, `תזכורות`, `רדיו מקומי`) and fictional package IDs (`org.example.*`).

### 1.3 Tone of Voice (Hebrew UI Copy Rules)
- Friendly, direct everyday Israeli Hebrew; gender-neutral phrasing wherever natural (`גררו קובץ APK לכאן או בחרו קובץ מהמחשב`, `אפשר להסיר סימון מכל פריט`).
- Always isolate Latin identifiers, package names, version numbers, sizes (`18 MB`), file paths, SHA-256 digests, and log snippets with `FlowDirection="LeftToRight"` (`dir="ltr"` / `unicode-bidi: isolate`).

---

## 2. Design Tokens

### 2.1 Colour System (Light, Dark & Windows High Contrast)

All text contrast ratios meet or exceed **4.5:1** (WCAG 2.2 AA normal text), and all interactive control boundaries, icons, drop-zone dashes, and focus indicators meet or exceed **3.0:1** (WCAG 2.2 AA non-text contrast).

#### Light Theme (`Themes/Light.xaml` — "בהיר")

| Token Key (WPF Brush) | Hex | Usage | Verified Contrast |
| --- | --- | --- | --- |
| `BgCanvasBrush` | `#F6F8FC` | Main window content canvas | Base surface ($L = 0.938$) |
| `BgNavBrush` | `#EDF1F7` | Right navigation sidebar | Base nav ($L = 0.878$) |
| `BgTitleBarBrush` | `#F8FAFD` | Window title bar strip | Clean light header |
| `BgSurfaceBrush` | `#FFFFFF` | App cards, settings cards, dialogs, inputs | Base card ($L = 1.000$) |
| `BgSubtleBrush` | `#EFF3F8` | Code wells, subtle fills, neutral pills | Subtle well ($L = 0.896$) |
| `BgHoverBrush` | `#E4ECF6` | Hover fill for subtle/secondary controls & nav items | Clear hover delta |
| `BgHoverSoftBrush`, `BgPressedSoftBrush` | `#E4ECF6`, `#D5E1F0` | The same under parts that hold more than one text colour (rows, drop zone, expanders) | In high contrast: the window colour |
| `BgPressedBrush` | `#D5E1F0` | Pressed fill for subtle/secondary controls | Clear pressed delta |
| `BgDropZoneBrush` | `#EEF4FD` | Soft blue APK drop-zone fill | Subtle sky tint ($L = 0.903$) |
| `BorderDropZoneBrush` | `#3B76E8` | Dashed border on APK drop zone | **3.9:1** on `#EEF4FD` (≥ 3:1) |
| `BgScrimBrush` | `#6B141E30` | Modal dialog backdrop (42% brand navy) | Clean modal separation |
| `TextPrimaryBrush` | `#141E30` | Headings, body text, primary labels (matches logo navy) | **16.7:1** on `#FFFFFF`, **14.7:1** on `#EDF1F7` |
| `TextSecondaryBrush` | `#42526B` | Subtitles, descriptions, sidebar notice text | **8.0:1** on `#FFFFFF`, **7.0:1** on `#EDF1F7` |
| `TextMutedBrush` | `#52627A` | Version/size metadata, placeholders, captions | **6.2:1** on `#FFFFFF`, **5.5:1** on `#EDF1F7` |
| `TextDisabledBrush` | `#7A889E` | Disabled labels and icons | Visually muted (~3.5:1) |
| `TextOnAccentBrush` | `#FFFFFF` | Text/icons on `AccentPrimaryBrush` and `DangerPrimaryBrush` | **5.2:1** on `#2563EB`, **6.3:1** on `#C4252D` |
| `BorderSubtleBrush` | `#D5DFEC` | Card outlines, sidebar divider, section rules | Soft structural border |
| `BorderControlBrush` | `#68788E` | Inputs, checkboxes, radios, chips, secondary buttons | **4.5:1** on `#FFFFFF`, **4.2:1** on `#F6F8FC` (≥ 3:1) |
| `BorderControlHoverBrush` | `#42526B` | Hovered control borders | **8.0:1** on `#FFFFFF` |
| `BorderDisabledBrush` | `#C3CEDD` | Disabled control borders | Distinct disabled outline |
| `AccentPrimaryBrush` | `#2563EB` | Primary buttons (`פתח`, `+ התקנת APK`), active nav pill, active chip, toggles | **5.2:1** vs `#FFFFFF`, **4.9:1** vs `#F6F8FC` |
| `AccentHoverBrush` | `#1D4ED8` | Primary button / active nav hover | **6.7:1** vs `#FFFFFF` |
| `AccentPressedBrush` | `#1E40AF` | Primary button pressed | **8.6:1** vs `#FFFFFF` |
| `AccentSoftBgBrush` | `#E8F0FE` | Pinned toggle fill, beta badge, running pill, placeholder highlights | Soft blue tint ($L = 0.875$) |
| `AccentSoftFgBrush` | `#1A46B8` | Text/icons inside `AccentSoftBgBrush` and inline links | **6.7:1** on `#E8F0FE` |
| `FocusRingBrush` | `#1D4ED8` | Keyboard focus ring (`2px` outer stroke) | **6.7:1** on `#FFFFFF`, **6.3:1** on `#F6F8FC` |
| `FocusHaloBrush` | `#FFFFFF` | `2px` inner separation gap between control and focus ring | Guarantees visibility on filled buttons |
| `DangerPrimaryBrush` | `#C4252D` | Destructive confirm button (`כן, הסר`) | **6.3:1** vs `#FFFFFF` |
| `DangerHoverBrush` | `#A31C23` | Destructive hover | **8.1:1** vs `#FFFFFF` |
| `DangerPressedBrush` | `#82141A` | Destructive pressed | **10.2:1** vs `#FFFFFF` |
| `DangerSubtleBgBrush` | `#FEECEC` | Destructive subtle button & error banner fill | Soft red tint ($L = 0.858$) |
| `DangerSubtleFgBrush` | `#9E1C22` | Destructive subtle text & inline validation error | **6.9:1** on `#FEECEC` |

#### Dark Theme (`Themes/Dark.xaml` — "כהה")

| Token Key (WPF Brush) | Hex | Usage | Verified Contrast |
| --- | --- | --- | --- |
| `BgCanvasBrush` | `#0E1523` | Main window content canvas (deep brand navy) | Base surface ($L = 0.008$) |
| `BgNavBrush` | `#141E30` | Right navigation sidebar (matches logo tile navy) | Base nav ($L = 0.013$) |
| `BgTitleBarBrush` | `#121B2B` | Window title bar strip | Clean dark header |
| `BgSurfaceBrush` | `#19253B` | App cards, settings cards, panels | Base card ($L = 0.019$) |
| `BgElevatedBrush` | `#202E47` | Modal dialogs, dropdowns | Elevated layer ($L = 0.028$) |
| `BgSubtleBrush` | `#22314C` | Inputs, code wells, neutral pills | Subtle well ($L = 0.032$) |
| `BgHoverBrush` | `#283958` | Hover fill for subtle/secondary controls | Clear hover delta |
| `BgHoverSoftBrush`, `BgPressedSoftBrush` | `#283958`, `#314569` | The same under parts that hold more than one text colour (rows, drop zone, expanders) | In high contrast: the window colour |
| `BgPressedBrush` | `#314569` | Pressed fill for subtle/secondary controls | Clear pressed delta |
| `BgDropZoneBrush` | `#16243D` | APK drop-zone fill | Subtle navy-blue tint |
| `BorderDropZoneBrush` | `#5B94FA` | Dashed border on APK drop zone | **5.1:1** on `#16243D` (≥ 3:1) |
| `BgScrimBrush` | `#AD04080F` | Modal dialog backdrop (68% near-black) | Separates modal cleanly |
| `TextPrimaryBrush` | `#F2F6FC` | Headings, body text, primary labels | **14.1:1** on `#19253B`, **12.0:1** on `#22314C` |
| `TextSecondaryBrush` | `#B8C7DF` | Subtitles, descriptions, helper copy | **8.9:1** on `#19253B`, **7.5:1** on `#22314C` |
| `TextMutedBrush` | `#96AAC7` | Version/size metadata, placeholders, captions | **6.4:1** on `#19253B`, **5.4:1** on `#22314C` |
| `TextDisabledBrush` | `#60728E` | Disabled labels and icons | Visually muted (~3.0:1) |
| `TextOnAccentBrush` | `#091426` | Dark navy ink on bright blue `AccentPrimaryBrush` | **6.3:1** on `#5B96FF` |
| `TextOnDangerBrush` | `#FFFFFF` | Text/icons on `DangerPrimaryBrush` | **5.3:1** on `#D4343D` |
| `BorderSubtleBrush` | `#2B3C59` | Card outlines, section dividers | Soft dark structural border |
| `BorderControlBrush` | `#6D82A3` | Inputs, checkboxes, radios, chips, secondary buttons | **3.8:1** on `#19253B`, **3.2:1** on `#22314C` (≥ 3:1) |
| `BorderControlHoverBrush` | `#96AAC7` | Hovered control borders | **6.4:1** on `#19253B` |
| `BorderDisabledBrush` | `#3A4C6B` | Disabled control borders | Distinct disabled outline |
| `AccentPrimaryBrush` | `#5B96FF` | Primary buttons, active nav pill, active chip, toggles | **5.2:1** vs `#19253B`, **6.3:1** vs `#091426` |
| `AccentHoverBrush` | `#79AAFF` | Primary button hover | **8.2:1** vs `#091426` |
| `AccentPressedBrush` | `#4683F5` | Primary button pressed | **5.1:1** vs `#091426` |
| `AccentSoftBgBrush` | `#1B3157` | Pinned toggle fill, beta pill, running badge | Deep blue tint |
| `AccentSoftFgBrush` | `#A5C6FF` | Text/icons inside `AccentSoftBgBrush` and inline links | **7.4:1** on `#1B3157` |
| `FocusRingBrush` | `#8BB8FF` | Keyboard focus ring (`2px` outer stroke) | **9.1:1** on `#0E1523`, **7.6:1** on `#19253B` |
| `FocusHaloBrush` | `#0E1523` | `2px` inner separation gap | Separates ring cleanly on bright controls |
| `DangerPrimaryBrush` | `#D4343D` | Destructive confirm button | **5.3:1** vs `#FFFFFF` |
| `DangerHoverBrush` | `#BA262F` | Destructive hover | **6.5:1** vs `#FFFFFF` |
| `DangerPressedBrush` | `#9B1C24` | Destructive pressed | **8.1:1** vs `#FFFFFF` |
| `DangerSubtleBgBrush` | `#3A171D` | Destructive subtle button & error banner fill | Soft dark crimson tint |
| `DangerSubtleFgBrush` | `#FDA7AE` | Destructive subtle text & inline validation error | **7.9:1** on `#3A171D` |

#### Semantic & Compatibility Status Tokens (5 App Statuses + Info — Icon + Word Always)

Every status badge pairs a **unique geometric icon shape**, an **explicit Hebrew word**, and a **high-contrast pill fill + border**. Never rely on colour alone:

| Status | Hebrew Label | Unique Icon Shape (`24×24` Path) | Light (`Bg` / `Border` / `Fg`) | Light Contrast | Dark (`Bg` / `Border` / `Fg`) | Dark Contrast |
| --- | --- | --- | --- | --- | --- | --- |
| **1. Works** | `עובד` | Circle with checkmark (`✓`) | `#E4F6EC` / `#237B4E` / `#155736` | **7.1:1** text / **4.8:1** border | `#122F23` / `#3FBF7F` / `#84E8B6` | **8.9:1** text / **6.4:1** border |
| **2. Works partially** | `עובד חלקית` | Equilateral triangle with `!` | `#FEF4DC` / `#9A5D00` / `#754400` | **7.5:1** text / **5.3:1** border | `#33250B` / `#E2A634` / `#FAD075` | **9.6:1** text / **7.1:1** border |
| **3. Does not work** | `לא עובד` | Stop octagon with `×` | `#FEECEC` / `#C4252D` / `#9E1C22` | **6.9:1** text / **6.2:1** border | `#3A171D` / `#EA626D` / `#FDA7AE` | **7.9:1** text / **4.4:1** border |
| **4. Not tested yet** | `לא נבדק עדיין` | Dashed circle with `?` | `#EEF2F7` / `#56667D` / `#364459` | **8.6:1** text / **5.8:1** border | `#22314C` / `#8398B8` / `#D2DFEE` | **8.8:1** text / **4.6:1** border |
| **5. Running now** | `פועל כעת` | Solid play triangle (`▶`) | `#E8F0FE` / `#2563EB` / `#1A46B8` | **6.7:1** text / **5.2:1** border | `#1B3157` / `#5B96FF` / `#A5C6FF` | **7.4:1** text / **5.2:1** border |
| **Info / Notice** | `מידע` | Circle with `i` | `#EAF2FD` / `#2563EB` / `#1A46B8` | **6.8:1** text / **5.2:1** border | `#192D4D` / `#5B96FF` / `#A5C6FF` | **7.7:1** text / **5.2:1** border |

#### Windows High Contrast Theme (`Themes/HighContrast.xaml`)
When `SystemParameters.HighContrast == true`, the app swaps its dictionary to bind exclusively to WPF `SystemColors`:

| Semantic Token | WPF SystemColors Binding |
| --- | --- |
| `BgCanvasBrush`, `BgSurfaceBrush`, `BgNavBrush`, `BgDropZoneBrush`, `BgSubtleBrush`, `BgHoverSoftBrush` | `{DynamicResource {x:Static SystemColors.WindowBrushKey}}` |
| `TextPrimaryBrush`, `TextSecondaryBrush`, `TextMutedBrush` | `{DynamicResource {x:Static SystemColors.WindowTextBrushKey}}` |
| `TextDisabledBrush`, `BorderDisabledBrush` | `{DynamicResource {x:Static SystemColors.GrayTextBrushKey}}` |
| `BorderSubtleBrush`, `BorderControlBrush`, `BorderDropZoneBrush` | `{DynamicResource {x:Static SystemColors.WindowTextBrushKey}}` (`2px` borders; cards and drop zones never vanish into background) |
| `AccentPrimaryBrush`, `AccentHoverBrush`, `DangerHoverBrush`, `BgHoverBrush` | `{DynamicResource {x:Static SystemColors.HighlightBrushKey}}` |
| `TextOnAccentBrush`, `TextOnHoverBrush` | `{DynamicResource {x:Static SystemColors.HighlightTextBrushKey}}` (only on `Highlight`: it is the only pair Windows promises) |
| `FocusRingBrush` | `{DynamicResource {x:Static SystemColors.HighlightBrushKey}}` (outside `2px` `WindowBrushKey` halo) |
| All 5 Status Badges | `WindowBrushKey` fill + `2px` `WindowTextBrushKey` border + unique geometric icon shape + Hebrew status word |

---

### 2.2 Typography Scale

- **Primary UI Font:** `Segoe UI Variable Text, Segoe UI, Tahoma`
- **Display Font (`H1` / Wordmark):** `Segoe UI Variable Display, Segoe UI`
- **Monospace Font:** `Cascadia Mono, Consolas, Courier New` (always `FlowDirection="LeftToRight"`)
- **Minimum font size:** `12px` everywhere.

| Style Name | WPF Size (DIP) | Weight | Line Height | Heading Level / Usage |
| --- | --- | --- | --- | --- |
| `TitlePage` | `24` | `Bold` (700) | `31` | `H1` — Page titles (`התקנת APK`, `הגדרות`, App Name on Details, First Run) |
| `BrandWordmark` | `21` | `Bold` (700) | `26` | Sidebar `AndroDos` lockup |
| `TitleSection` | `17.5` | `SemiBold` (600) | `24` | `H2` — Card/section headings, modal dialog titles |
| `TitleCard` | `16` | `Bold` (700) | `21` | `H3` — App title on home cards, sub-card headings |
| `Body` | `14` | `Regular` (400) | `21` | Default prose, descriptions, form inputs |
| `BodyStrong` | `14` | `SemiBold` (600) | `21` | Buttons, nav items, field labels |
| `Caption` | `12.5` | `Regular` (400) | `18` | Version & size metadata, helper text, `מצב המערכת` rows |
| `Badge` | `12` | `SemiBold` (600) | `16.5` | Status pills, `בטא` badge |
| `Mono` | `12.5` | `Regular` (400) | `19` | Package IDs, file paths, SHA-256 hashes, cleaned log lines (LTR) |

---

### 2.3 Spacing, Layout Grid & Window Dimensions

- **Base spacing unit:** `4px` (`4, 8, 12, 16, 20, 24, 32`).
- **Default window size:** `1180 × 760` DIP (`MinWidth="760"`, `MinHeight="560"` so it reflows comfortably at 200% scaling on a 1920×1080 monitor).
- **Primary shell layout (RTL):**
  - **Top Title Bar (`38px`):** Light surface with `app-icon.svg` (`20×20`) + `AndroDos` on the right (RTL start), native Windows minimize/maximize/close controls on the left (RTL end).
  - **Right Sidebar (`246px` fixed, `206px` at 200% zoom):**
    - Top: `app-icon.svg` (`38×38`) + `AndroDos` + `בטא` pill.
    - Navigation (`4` items, `42px` height, `10px` radius): `אפליקציות`, `התקנת APK`, `הגדרות`, `דיווח תקלה`. Active item uses solid `AccentPrimaryBrush` fill with `TextOnAccentBrush`.
    - Bottom utility stack:
      1. Compact **`מצב המערכת`** card: `בידוד` (`AppContainer`), `גרפיקה` (`GPU אוטומטי` / `ציור תוכנה`), `עדכונים` (`אוטומטיים`), `שירותי גוגל` (`לא כלולים`).
      2. Green notice pill: shield-check icon + **`ארגז חול פעיל`**.
      3. Neutral notice pill: info-circle icon + **`ללא שירותי גוגל`**.
      4. Compact accessible links: `הצהרת נגישות` • `מדיניות פרטיות` (IS 5568 Reg. 35e & Privacy Law Amendment 13).
  - **Left Main Pane (`*`):** Scrollable content area (`Padding="20,24"`). Home cards sit in a responsive **3-column grid** (`2` columns at ≤ 980px / 150% scale, `1` column at ≤ 820px / 200% scale). Form screens (Install, Details, Settings) constrain prose width to `MaxWidth="840"`.
- **Corner radii:** Buttons & inputs `9px`; sidebar nav items & notices `10px`; cards, drop zone & dialogs `14px`; app icons `12px` (`48×48`) / `14px` (`58×58`); filter chips & status badges `999px` (pill).
- **Minimum interactive target size:** `34×34`–`38×38` px minimum on buttons and icon actions (well above WCAG 2.2 SC 2.5.8 24×24 minimum).

---

## 3. Control States Specification

Every interactive control implements all **5 states**: **Normal**, **Hover**, **Pressed**, **Keyboard Focus** (`2px` `FocusRingBrush` outside `2px` `FocusHaloBrush`), and **Disabled**. Live interactive specimens appear in [`09-control-states.html`](mockups/09-control-states.html).

| Control | Normal | Hover | Pressed / Active | Keyboard Focus | Disabled |
| --- | --- | --- | --- | --- | --- |
| **Primary CTA** (`פתח`, `+ התקנת APK`, `שלח דוח תקלה`) | `AccentPrimary` fill, `TextOnAccent` | `AccentHover` | `AccentPressed`, `Y=+0.5px` | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |
| **Secondary** (`שמור לקובץ`, `בחר קובץ APK אחר...`) | `BgSurface`, `1px BorderControl`, `TextPrimary` | `BgHover`, `BorderControlHover` | `BgPressed` | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |
| **Subtle / Card Icon Action** (Pin, `דווח`, Delete, `ביטול`) | Transparent (`1px` border in HC) | `BgHover` (`DangerSubtleBg` for Delete) | `BgPressed` (or `AccentSoftBg` when Pinned) | `2px FocusRing` + `2px FocusHalo` | Transparent, `TextDisabled` |
| **Destructive Subtle / Solid** (`הסר התקנה`, `כן, הסר`) | `DangerSubtleBg`/`DangerSubtleFg` or `DangerPrimary`/`#FFF` | `DangerPrimary`/`#FFF` or `DangerHover` | `DangerPressed` | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |
| **Filter Chip** (`הכל`, `עובד`, `חלקי`, `לא עובד`, `לא נבדק עדיין`) | `BgSurface`, `1px BorderControl` | `BgHover`, `BorderControlHover` | Active (`aria-pressed="true"`): `AccentPrimary` + `TextOnAccent` | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |
| **Sidebar Nav Item** | Transparent, `TextPrimary` | `BgHover` | Active: `AccentPrimary` + `TextOnAccent` | `2px FocusRing` + `2px FocusHalo` | `TextDisabled` |
| **TextBox / Search / ComboBox** | `BgSurface` (Dark: `BgSubtle`), `1px BorderControl` | `BorderControlHover` | `2px AccentPrimary` (`2px StatusBrokenBorder` on validation error) | `2px AccentPrimary` + outer `FocusRing` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |
| **CheckBox / RadioButton** | `20×20`, `2px BorderControl` | `BorderControlHover` + `BgHover` | Checked: `AccentPrimary` + `TextOnAccent` check / inner dot | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled` |
| **ToggleSwitch** (always paired with `מופעל` / `כבוי`) | `44×24` pill, `2px BorderControl`, thumb `TextSecondary` | `BorderControlHover` | On: `AccentPrimary` track + `TextOnAccent` thumb | `2px FocusRing` + `2px FocusHalo` | `BgSubtle`, `BorderDisabled`, `TextDisabled` |

---

## 4. Screen-by-Screen Specifications

All 9 screens are built as standalone RTL Hebrew HTML mockups in `docs/ui/mockups/` with a shared live theme switcher (`בהיר` / `כהה` / `ניגודיות גבוהה`) and DPI scale simulator (`100%` / `150%` / `200%`).

### 4.1 Home / Apps (`01-home-apps.html`)
Matches the owner's chosen home screen layout closely:
1. **Top Action & Filter Bar (RTL right-to-left):**
   - Search box (`חיפוש אפליקציות...`) with accessible label and magnifying-glass icon.
   - 5 status filter chips: `הכל` (active blue pill), `עובד`, `חלקי`, `לא עובד`, and **`לא נבדק עדיין`** (each status chip displays its matching geometric icon alongside the word).
   - Primary blue CTA at RTL end (left): **`+ התקנת APK`**.
   - Order and look, one group after the search box (since beta 9, not in the mockup). One button says the order (`מיון: שם`) and opens a menu: name, installation date (an update keeps the first one), last use, size (APK, splits and data), then the two directions. Pinned apps stay first, ordered among themselves; an unknown value is last in both directions. Any order but the one by name writes its value on each card. Beside it, `תצוגת כרטיסים` / `תצוגת סמלים`. Both choices are kept in `desktop-ui.json`; the default is cards by name.
2. **APK Drop Zone:** Full-width soft blue dashed container (`#EEF4FD` light / `#16243D` dark) with upload-tray icon and `גררו קובץ APK לכאן או בחרו קובץ מהמחשב` plus reassuring sub-line on signature check & sandbox isolation.
3. **3-Column App Card Grid:**
   - Displays 6 sample apps (`נגן מוזיקה`, `מתכונים`, `עורך תמונות`, `קורא ספרים`, `תזכורות`, `רדיו מקומי`), showcasing all 5 statuses (`עובד`, `עובד חלקית`, `לא עובד`, `לא נבדק עדיין`, and `פועל כעת` on `נגן מוזיקה`).
   - Each card contains: generic vector icon (`48×48`), clickable App Name (navigates to App Details), status pill(s) with unique icon + Hebrew word, version and size (`גרסה 2.1.4 • 18 MB`), and the 4 actions from the chosen design: **`פתח`** (blue primary button), **Pin** toggle icon button, **`דווח`** (warning-triangle icon + label), and **Delete** trash icon button.
   - **As icons:** the same apps, search, filters and order as a grid of `56×56` icons without a frame, the name under each (two lines, then an ellipsis; the full name in the tooltip), the pin on the icon's corner and `פועל כעת` over its edge. A click or `Enter` opens the app. The right mouse button, the menu key and `Shift+F10` open a menu with everything a card has buttons for. One Tab stop; the arrows, `Home` and `End` move inside, and typing goes to a name.
4. **Right Sidebar:** New logo + `AndroDos` + `בטא`, 4 nav items (`אפליקציות`, `התקנת APK`, `הגדרות`, `דיווח תקלה`), compact **`מצב המערכת`** card (isolation, graphics GPU/software, auto updates, no Google services), **`ארגז חול פעיל`** notice, **`ללא שירותי גוגל`** notice, and accessibility/privacy links.

### 4.2 Install APK (`02-install-apk.html`)
- 3-step indicator (`1. בחירת קובץ APK` → `2. בדיקת חתימה והרשאות` → `3. התקנה`), compact file-replace bar, selected APK summary (`תזכורות`, `9 MB`, `x86_64`, badge **`לא נבדק עדיין`**).
- **Mandatory Pre-Install Signature Verification Card:** Verified badge (`Scheme v3`), honest warning (`חתימה תקינה מאשרת שהקובץ לא שונה לאחר שנחתם, אך אינה מבטיחה שהאפליקציה בטוחה`), expandable LTR `SHA-256` signer digest + Copy button.
- **Honest Compatibility & Google Services Card:** Explains `לא נבדק עדיין` status and detects Google Push / Sign-in references.
- **Permissions & AppContainer Sandbox Card:** Upfront toggles (`גישה לרשת`, `אחסון מקומי מבודד`) with `מופעל`/`כבוי` text + Install / Cancel footer.

### 4.3 App Details (`03-app-details.html`)
- Back button (`→ חזרה לאפליקציות`), Hero Card (`עורך תמונות`, `עובד חלקית`, `3.2.0`, `45 MB`) with `פתח`, `הצמד לתפריט התחלה` toggle, `דווח על תקלה`, and `הסר התקנה`.
- Plain-Hebrew compatibility breakdown, 4 per-app permission toggles (`אחסון`, `רשת`, `מצלמה`, `מיקרופון`), per-app graphics override (`GPU אוטומטי` / `ציור תוכנה`), and AppContainer storage path (`פתח תיקיית נתונים`, `נקה נתוני אפליקציה`) + ABI / SDK / `SHA-256` signature metadata.

### 4.4 Report a Problem Dialog (`04-report-problem.html`)
- Modal dialog (`role="dialog" aria-modal="true"`, Escape closes, focus trapped) showing **exact transparency before anything leaves the PC**:
  - Optional description textarea (reminding users not to type passwords or personal details).
  - **Untickable checkboxes** for every section (`פרטי האפליקציה`, `גרסת Windows ומנוע AndroDos`, `יומן מנוקה מ־3 ההרצות האחרונות`), with exact byte sizes and explicit statement of what is *never* included (APK file, app data, user files).
  - **Privacy & Redaction Notice + Privacy Policy Link:** States that user name, computer name, and personal paths are already replaced with `<USER>`, `<HOST>`, `<USER_PROFILE>`, confirms voluntary submission per Privacy Law Amendment 13, and links directly to **`מדיניות הפרטיות`** (`05-settings.html#privacy`).
  - **Live Cleaned Log & Payload Preview (`Expander`, open by default):** Dynamically shows/hides sections as checkboxes change, with placeholder tokens visually tagged.
  - **Footer Actions:** `שלח דוח תקלה` (Primary), **`שמור לקובץ (.zip) במקום לשלוח`** (Secondary — zero network traffic), and `ביטול`.

### 4.5 Settings (`05-settings.html`)
- **Graphics & Theme:** Radio cards (`GPU אוטומטי (מומלץ)` vs `ציור תוכנה (CPU)`), segmented theme selector (`לפי Windows` / `בהיר` / `כהה`).
- **App Data Storage:** Read-only LTR path, usage summary, `שנה תיקיית אחסון...`, `פתח בסייר הקבצים`.
- **Default App Permissions:** 4 toggles (`אחסון מבודד`, `רשת`, `מצלמה`, `מיקרופון`).
- **Language & Automatic Updates:** Interface language selector (`עברית`, `English`, `Français`), automatic updates toggle + `בדוק עדכונים עכשיו`.
- **Google Services Disclosure** and **Accessibility, Privacy & Legal (`#legal`, `#a11y`, `#privacy`, `#terms`)** with local diagnostic export.

### 4.6 First Run (`06-first-run.html`)
- Focused centered welcome screen with `app-icon.svg` (`64×64`), `בטא ציבורית` pill, 3 honest pillars (normal Windows windows + Hebrew typing, AppContainer isolation & APK signature check, honest beta with `לא נבדק עדיין` & no Google services), quick preferences (language, theme, auto updates checkbox), `בחר קובץ APK ראשון` / `המשך למסך הראשי`, and footer legal links.

### 4.7 Empty State (`07-empty-state.html`)
- Main shell with centered large dashed blue APK drop zone, custom geometric window+upload vector illustration, `עדיין אין אפליקציות מותקנות`, primary file-picker CTA, 3 reassurance badges, honest Google services note, and a secondary specimen showing the zero-search-results empty state (`לא נמצאו אפליקציות התואמות...` + `נקה חיפוש וסינון`).

### 4.8 Error States (`08-errors.html`)
- 4 calm, actionable Hebrew recovery patterns:
  1. App crash recovery banner (`האפליקציה "רדיו מקומי" נסגרה באופן לא צפוי`) with `דווח על תקלה` and `נסה בציור תוכנה (CPU)`.
  2. Blocking invalid/corrupt APK signature dialog (`חתימת ה־APK אינה תקינה`) with collapsed technical details (`ERR_APK_SIG_MISMATCH`).
  3. Unsupported ARM-only APK card (`arm64-v8a` explanation).
  4. Inline storage permission/disk-space validation error linked via `aria-describedby`.

### 4.9 Control States & Token Specimen (`09-control-states.html`)
- Displays all 5 status badges + info badge, every button/chip/nav/input/checkbox/radio/toggle in all 5 states side-by-side, and live theme colour swatches.

---

## 5. Accessibility (IS 5568 / WCAG 2.2 AA) & Legal Compliance

- **Keyboard & Focus:** Logical RTL Tab order (Sidebar → Top Toolbar → Drop Zone → App Cards → Card Actions); modal dialogs trap focus and close on `Esc`; `FocusVisualStyle` renders a `2px` high-contrast ring with a `2px` halo; text boxes and list items draw the focus on their own border. A scrolled area leaves `3px` for the ring. The focus never falls to the window: `Controls/FocusKeeper.cs` returns it to the same control, the same card or the nearest part that is left, and every dialog opens with the focus inside (`FocusKeeper.ForDialog`; on the way back when the action deletes). Shortcuts: `Ctrl+O` (Install APK), `Ctrl+F` (Search), `Ctrl+,` (Settings), `Alt+Right` (RTL Back), `Esc` (close, back).
- **Screen Readers (Narrator & NVDA):** Proper `AutomationProperties.HeadingLevel` (`H1 → H2 → H3`), explicit `Label`/`LabeledBy` on every input, `AutomationProperties.Name` on all icon-only card buttons (Pin, Delete, Dialog Close), a name that contains the visible text, and what a card shows besides in `HelpText`. Changes are said with `controls:Announcer.Live="Polite"` on the `TextBlock` itself (`Assertive` for crash and validation alerts; `LiveSetting` alone, or on a panel, does nothing in WPF) and progress with `Announcer.Progress` (each quarter). Status badges are read once (`עובד`, `עובד חלקית`, `לא עובד`, `לא נבדק עדיין`, `פועל כעת`).
- **200% DPI Scaling & Text Size:** Every window calls `WindowFit.Apply`: it follows the "Text size" of Windows and is never larger than the screen. Per-Monitor DPI V2; no fixed pixel heights on text/cards; responsive 3 → 2 → 1 card grid and wrapping toolbars/action groups so nothing clips horizontally at 200%.
- **Checked in CI:** `Services/AccessibilityAudit.cs` with the scenario of `MainWindow.Accessibility.cs` (`AndroDos.exe --accessibility-output FILE.json`) walks through every screen and dialog, `scripts/uia-audit.cs` reads the window from outside (both in `scripts/windows-smoke.py`), Microsoft's Axe.Windows goes over the same screens from its own process (`tests/AndroDos.Axe`, not shipped; every finding fails the run except the size of the page part of WPF's own scroll bar, which the log names with its size), and the unit tests compute the contrast of the theme files. What only a person can hear: [`ACCESSIBILITY-MANUAL-PASS.he.md`](ACCESSIBILITY-MANUAL-PASS.he.md).
- **Legal & Pre-Launch (`AGENTS.md`):** Prominent links to `הצהרת נגישות` (IS 5568 Reg. 35e) and `מדיניות פרטיות` (Privacy Law Amendment 13) in every sidebar, Settings, First Run, and the Report a Problem dialog. No tracking pixels, analytics, or bundled marketing consent. Draft legal texts require review by Israeli legal counsel before public release.

---

## 6. WPF Implementation Notes (`src/AndroDos.Desktop`)

1. **Theme Dictionaries:** `Themes/Tokens.xaml` (shared radii, type sizes, icon `StreamGeometry` paths, logo `DrawingImage`/`Geometry`), `Themes/Light.xaml`, `Themes/Dark.xaml`, `Themes/HighContrast.xaml`, and `Themes/Controls.xaml` referenced exclusively via `{DynamicResource ...}` for instant live theme and Windows High Contrast switching.
2. **RTL & BiDi:** `FlowDirection` and `Language` of `MainWindow` and all dialog windows follow the chosen language (6.1): `RightToLeft` and `he-IL` in Hebrew; set `FlowDirection="LeftToRight"` on package IDs, paths, sizes, versions, SHA-256 digests, and log previews.
3. **Pure Stock WPF:** Compiles cleanly on stock `net10.0-windows` WPF with zero web-only effects or external UI framework dependencies.

### 6.1 Languages
The mockups and this document show Hebrew. English and French have the same screens, turned around.

- **Texts:** every text is in `AndroDos.Core/Languages/Strings*.cs`, the three languages side by side: `T("עברית", "English", "Français")`. XAML takes it by name (`{l:Text Close}`), code as `Strings.Close`, and a text with a value is a method. No text stands in XAML or in other code; `LanguageTests.cs` fails otherwise. French is written with ordinary spaces before `: ; ? !` and inside `« »`; they become non-breaking by themselves.
- **Choice:** Windows' language until the user chooses in Settings or on the first-run screen; it changes at once, without a restart. Settings from before the choice say `he` and stay in Hebrew.
- **Direction:** windows take `FlowDirection` and `Language` from the resources `UiFlow` and `UiLanguage`, never a fixed value. Technical text (package IDs, paths, hashes) stays left to right and is aligned to the side of the language (`UiTechnicalAlignment`). An arrow that means "forward" is `Strings.ForwardArrow`; pictures that show a direction are turned, a logo and a check mark are not.
- **Length:** French is up to a third longer. A label beside an icon stands in a `DockPanel`, so that it wraps; the compact sidebar is `232px` wide in English and French (`206px` in Hebrew).
- **Values:** sizes, percents, dates and counts only through `UiFormat`.
- **Checks:** `--language he|en|fr` shows a language without saving it. `scripts/windows-smoke.py` makes the screenshots and the accessibility checks in all three, and looks for text that is cut or left in another language.

---

## 7. Asset & Mockup Inventory

- **Logo SVGs (`docs/ui/logo/`):** [`app-icon.svg`](logo/app-icon.svg), [`mark-transparent.svg`](logo/mark-transparent.svg), [`mark-mono-dark.svg`](logo/mark-mono-dark.svg), [`mark-mono-light.svg`](logo/mark-mono-light.svg), [`wordmark.svg`](logo/wordmark.svg), [`preview.html`](logo/preview.html)
- **Screen Mockups (`docs/ui/mockups/`):** [`index.html`](mockups/index.html), [`01-home-apps.html`](mockups/01-home-apps.html), [`02-install-apk.html`](mockups/02-install-apk.html), [`03-app-details.html`](mockups/03-app-details.html), [`04-report-problem.html`](mockups/04-report-problem.html), [`05-settings.html`](mockups/05-settings.html), [`06-first-run.html`](mockups/06-first-run.html), [`07-empty-state.html`](mockups/07-empty-state.html), [`08-errors.html`](mockups/08-errors.html), [`09-control-states.html`](mockups/09-control-states.html), [`styles.css`](mockups/styles.css), [`preview.js`](mockups/preview.js)
