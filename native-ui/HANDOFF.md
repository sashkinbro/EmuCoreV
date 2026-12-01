# Native Vita shell — handoff (2026-11-21)

The native PS Vita shell (`native-ui/`) now replaces the 3D carousel library mode.
Everything below is pushed to `main`.

## Architecture
- `native-ui/shell` = `:native-ui-shell` library (C++ `shell.cpp`, `app_screen.h`,
  `at9_decode.cpp`; Kotlin `NativeShellActivity`, `ShellApps.kt`, `TrophyCollectionApp`,
  `SettingsApp`, `QuickSavesApp`, `ShellThemes`). Always included; it bundles NO
  firmware-derived data: the resource pack is extracted on the device from the installed
  firmware (`FirmwarePack`, `native-ui/extract`, README "Resource pack"), and the app only
  offers the mode when firmware is installed (`NativeLibraryMode.available(context)`),
  otherwise the Compose carousel stays (`app/src/nativeShellStub` is now only a
  fallback source set for builds without the module).
- `native-ui/preview` = thin fixture host (`-PnativeUiPreview=true`).
- App host: `app/src/nativeShell/.../NativeShellHostActivity.kt`, process `:native_shell`.
  `NativeLibraryMode.intent()` points to it; games launch via `VitaLaunchBridge`
  (marker `NativeLibraryMode.ReturnTarget`), the Emulator returns to the shell, the
  shell session (unlocked, open LiveAreas, focus) survives surface loss.
- Main app screens (achievements, settings) are NOT changed; Trophies only reads
  `TrophyRepository`, Quick Saves reads save files directly (core never loaded in shell).
- All `native_ui_*` strings live in the app's 18 `strings.xml`; the shell module
  mirrors them at build time (missing translation = build error).

## Done (verified on Lenovo HA28QVYS, partly OnePlus)
- Title labels matched to SceShell (ltn0 19px + 0.5px embolden, 23px pitch, last
  baseline 92px below bubble, stay on slot — no sway shimmer).
- Adaptive full-screen canvas (544 rows / 960 cols), cutout + rounded-corner safe
  area, orb flush in the corner and enlarged on rounded panels, lock bezel bleed.
- Notification orb balloon (firmware geometry/string).
- Animations no longer freeze during touch (frame clock fix); hold-to-edit works.
- Trophy Collection, Settings (themes, Home/Start backgrounds, System Music,
  System Sounds, Display Area page, time format, System Info + "3.74 EmuCore
  Edition" easter egg, return to library), Quick Saves (own icon/LiveArea).
- Themes: Default + 16 standard wave colour themes (localized), custom Vita theme
  ZIP install (theme.xml backgrounds, start screen, date/bar colours, m_waveType,
  BGM .at9 via LibAtrac9), delete with confirmation, photo backgrounds,
  edit-mode wallpaper tool opens the image picker.
- LiveArea: per-<lang> live items, origin="image" text, own translations when the
  firmware template lacks the language; Start capsule widens for long labels.
- Build: compileSdk 37.1 for the user's dependency bump; FeedbackScreen imports
  the material3 1.5 `ExposedDropdownMenu` extension.

## 2026-11-28
- B159: extractor revision 2 also takes the images of vs0:app/NPXS10008 and NPXS10015 RCOs
  (trophy_plugin, trophy_local_plugin, system_settings_main, system_settings_plugin); revision 1
  dropped them, so app pages had no background and the LiveArea showed through. An opened app now
  owns the display (shell below is drawn only while it opens/closes); a page without its
  background image gets an opaque (provisional colour) fill.
- B160: the open application is part of the session (native: carried over surface loss; host:
  `app <id> <state>` line in the stored session). Quick Saves returns onto the loaded save.
- Package Installer (ECVS00002, own art): host app `ShellInstallerApp` drives the app's
  `SetupInstallViewModel` (pkg + zRIF / license, DLC, VPK/ZIP/7z/RAR, repair); progress/result
  use `VitaLoadingDialogRenderer` (pack) or a plain panel. Installs run in the :native_shell process.
- Title launch from the shell: provisional 300 ms fade to black with the PAF busy indicator.

## 2026-11-30 PKGj downloads / installs in the shell
- Host polls `GuestDownloads.snapshot` every 500 ms while resumed (`NativeShellHostActivity`) and calls
  `NativeShellActivity.setTransfers(List<ShellTransfer>)`; cancel / dismiss come back through
  `onTransferCancel` / `onTransferDismiss` (GuestDownloads.cancel / dismiss).
- Notification list (indicator_plugin template 7b4f51c1): entries on the e1e2f764 plates inside the
  fec9dfd8 balloon, 64x64 icons bb2891ac / 7fe74d8e (installed: the title's icon), firmware status
  strings, the indicator progressbar (style db7e2ecd, paf common 53e25bfa / 3315b17b / 301ef5d2 /
  a9315c75); a download asks "Do you want to cancel this download?" (Yes / No), finished entries
  leave on selection, an installed one opens its LiveArea. Lit orb e062c41f while an entry has news.
- Home: titles in progress get a bubble (firmware download icon until installed) with the progress
  bar; an install seen finishing rescans the catalog, so the real bubble appears without a restart.
- Sources and every PROVISIONAL value (entry layout, bar default div ratio / draw order / signal
  period, bubble bar placement, confirmation layout, text colour) are listed in
  `shell/src/main/cpp/shell_transfers.h`; host test `tests/shell_transfers_test.cpp`. The preview
  runs a transfer fixture (`PreviewActivity`).
- Follow-up: entries and bubbles in progress use the title's icon0 (`GuestTransfer.iconPath`) once known;
  downloads show "done / total" (provisional format, no firmware string) and the firmware's
  "%1 Minutes Left" / "%1 Seconds Left" (1f2827c8 / 95954687); no speed (no firmware string formats
  one). A failed install with its package kept installs again when selected (firmware: install "by
  selecting the notification") -> `GuestDownloads.retryInstall`.

## 2026-12-01 Home title options, Delete, LiveArea language
- Edit-mode '...' options follow shell.elf FUN_810d4948 (applauncher "DispInfomationDialogJob",
  shown by FUN_810d52dc): Create Folder (on a Home page), Delete (app.db deletable bit: titles the
  user installed in ux0:app, never system apps), Update History (patch changeinfo.xml), Information
  (always). Intellectual Property Notices (app.db attribute faea72ad) has no source here. Folders
  have no options; in edit mode a tapped folder opens and its applications are dragged out of it (an
  empty folder disappears). New folders are named "Folders" (applauncher ec7f98d1, FUN_810d2c58).
  Option list = PAF popup list type 3 (FUN_810d52dc -> FUN_81346758 "page_popup_list_view" ->
  FUN_813451da, template 81ec253a): 60 px items, width 200..760 with 20 px side margins, plates
  FUN_8134513e table 8151ee6c (single/top/middle/bottom + glow), label style a41017d6. Balloon with
  pointer: tables 8151eda4 (|y| < 100: left/right) / 8151ecfc (by atan2 angle), each row = align,
  edge offset, pointer texture (8d37c3f6 / 4eb6e6dc / 97764502 / a4e24c7b / 581892ba), flip.
- Delete dialog: common_gui_dialog.suprx (decrypted; imports mapped via shell NIDs) with applauncher
  content fea43112 + paf common 808d0901 (message) + 85e95feb (310x46 buttons, 40 apart, style
  41b7f005). Buttons = cgd button set 8100d484: Cancel (paf common adcd9adf) left, OK (805beca6)
  right; paf common strings (artifacts/paf-common-resource.rco locales) give OK/Cancel/Delete in
  all firmware languages. Information = applauncher dialog e3650494 (760, min 440) with rows
  0c3f5ebd (label 28 px right-aligned 370 wide, value 28 px left 390 wide); Update History =
  template 8ff899e7 (rich_text 700x290 on 0.2 grey). Frame: the cgd default page template
  3a918c2c (paf common) and the applauncher ones share dialog style 5515d341 (no own planes) with
  frame 60501e4b then fill 65fe4933 (style bdb0eaff) in that draw order. Open/close (cgd 81005c86 /
  81005676 + libpaf effects 6CF3A3C8 / B48C9BDC, durations C85E4F3A / DE5322EB): dim (0,0,0,0.3)
  effect 5 (350 ms curve 0x1e in, 250 ms linear out after 150 ms), dialog effect 1 (z -0.16 d ->
  0 in 450 ms back-out + alpha 225 ms; out z -> -0.18 d in 250 ms quad-in, alpha 175 ms), content
  box 918215f3 alpha (360 ms quartic in; out 175 ms sqrt after 75 ms).
- Delete: the firmware text for ux0:app titles (applauncher bd0dd6f9, FUN_810d644e), OK / Cancel
  in the applauncher dialog planes (60501e4b / 65fe4933); one path for both UIs:
  `InstalledGameRepository.deleteByTitleId` (app, patch, addcont, license, appmeta, savedata of all
  users, quick saves, per-game config, cache/shaders/<id>, shader logs; trophies stay). The bubble
  shrinks to 0.1 and fades in 250 ms quad-out (applauncher icon release FUN_810bc560; that delete
  takes the animated release is inferred), then the catalog reloads; the app library reloads when the user
  returns from the native library.
- Text emboss (textobj `emboss`, e.g. popup labels a41017d6): libpaf TextStyle attribute 0xd ->
  draw mode 3 -> GXP paf/cg/drawobj/basic_emboss.fp (paf.elf file 0x2fc304, disassembled with
  tools/oracles/shader-corpus corpus_translate --dsm-dir): rgb = C + (top row - bottom row of
  premultiplied neighbours) / 6, alpha = C.a (`BundledImages.emboss`); the offset uniform is
  provisional. basic_shadow.fp (0x2fc05c) is the `shadow` mode 2.
- Information / Update History dialogs: Information rows provisional (`ShellTitleDialogs.kt`).
  Update History text follows shell FUN_810ca930 ("<h1>" version "</h1>" text, "<br>" between)
  and libpaf RichText (sizes 8129e5a0: default 24 px, h1 36 px, no inner margin); line pitch and
  the flattened <changes> markup stay provisional.
- LiveArea item choice per frame as livespace_db.suprx (decrypted with ecv_install --self2elf,
  relocated, FUN_81019ae2 / FUN_8101c116 / FUN_810197ec) and shell.elf FUN_811a364c:
  `LiveAreaItemSelection` (one item per frame; non-default items passing <lang>/<exclude-lang>,
  else the default="on" ones; >5 drops the frame; multi o/r; exact codes from the firmware table).
  Background and gate images: first non-default passing image, else the default one. Several <str>
  of one <text> are one line of runs. Language = `VitaLanguage` (UI language when the Vita has it,
  else English); bubble titles use param.sfo TITLE_xx of it. autoflip cycling is not done yet.

## Open / provisional
- Exact timings (notification fade 200 ms, app open 300 ms zoom, page slide 250 ms)
  are estimates; reference capture needs the emulated SceShell (Anbernic RG556
  has a debug build with firmware — ask the user before using it; Lenovo has a
  release-signed build, never uninstall it: it would wipe games/firmware).
- m_waveType -> effect: traced (libpaf table 0x813012e8 via ScePafGraphics 2E30F1B5;
  out of range = default). Type 31 (waveparam.bin custom wave) uses the bundled preset.
- Theme BGM audio quality not listened to; Quick Saves resume not tested (no saves
  on the device). Monthly Default wave colour: shell.self/libpaf contain no month
  logic (all RTC callers and wave-type writers checked); if it exists it is data in
  vs0:data/internal/theme (only in the installed firmware, check on a device).
- Vita "Hidden trophy" name string and grade names are our translations.

## How to build / test
- `JAVA_HOME="C:\Program Files\Android\Android Studio1\jbr" ./gradlew :app:assembleRelease`
  (release-signed, installs over the Lenovo app), preview:
  `./gradlew -PnativeUiPreview=true :native-ui-preview:assembleDebug`.
- Firmware references: `artifacts/vs0-apps`, `artifacts/rco-dump` (RCO JSON/strings),
  emulated SceShell screenshots in `tools/shell-research/*.png`.
- Bash tool mangles backslashes in heredocs: write Python edit scripts to files.

## 2026-12-01 Quick menu (impose_plugin)
- Opened by holding the PS button: KEYCODE_BUTTON_MODE on gamepads (short press = Home: the
  LiveArea deck slides to Home), holding the information bar on touch screens (its Home chip is the
  touch way to Home). Hold time 0.55 s and the 150 ms fade are provisional.
- Sections as shell.elf FUN_8114c460 adds them on a handheld (ScePafMisc 7ED8F03C / AF4FC3F4 /
  B7CFFF5C flags decompiled in paf.elf): Power (Standby -> shell lock screen, Power Off -> leave
  the native library), Brightness (window brightness), Network (Flight Mode / Wi-Fi / Mobile
  Network / Bluetooth shown unavailable), Music (slider = shell BGM volume; "There are no songs."
  and disabled transport as with no Music app songs), Disable Microphone and Prioritize Chat Audio
  for [Party] check boxes (state only). Master Volume (84e0f33a) is the PS TV alternative to
  Brightness in the firmware, so it is not shown. Layout/textures from impose templates
  eadff4f2, fae265f7, abc42164, 950bfa5a, 8b23313d, 1b8f1fe1, d2f5bb83; strings from
  impose_plugin in every firmware language (native_ui_qm_*).

## 2026-12-01 Settings tree, system language, per-page Home backgrounds
- Source of the tree: vs0:app/NPXS10015/eboot.bin (decrypt with `ecv_install --self2elf`) carries the
  system_settings XML of every page as plain text (52 documents; system_settings_core.suprx only
  interprets them). Root, retail order: Flight Mode, System Update, Network, PSN, Devices,
  Notifications, Sound & Display, Theme & Background, Location Data, Security, Date & Time,
  Language, Accessibility, System, Format, Power Save Settings (sandbox / framework test / IDU /
  debug items are development only). Strings: the *_plugin RCO string tables (id = SHA-1 of the
  msg_ name), firmware translations in every firmware language (native_ui_set_*, native_ui_lang_*).
- Implemented: System Update (Update by Connecting to a PC = the app's firmware installer, shown in
  the Package Installer pages), Notifications (Enable Notification Alerts + Download Status > Show
  on Screen gate the lit orb; Play Sound stored, no notification sound mapped yet), Sound & Display
  (Brightness = window brightness, the quick menu's value; Display Area; Start Screensaver = dim
  after the interval without input, dim level PROVISIONAL; System Music; System Sounds as an
  EmuCoreV item last), Theme & Background (Theme -> preview page template 0cf82630 with "Select",
  Information, Delete; Start Screen; Home Screen Backgrounds = firmware text + Enter Edit Mode),
  Date & Time (Date/Time Format = core sys-date-format / sys-time-format; clock and zone read-only
  from Android), Language > System Language (20 firmware languages), System (System Information:
  installed firmware version, memory card free/capacity; Error History = launch errors;
  Intellectual Property Notices = the APK's licence texts), Format > Restore Settings.
  Greyed (firmware items with nothing to act on): Flight Mode, Network, PSN, Devices, Location
  Data, Security, Power Save, notification categories except downloads, Light Up PS Button, AVLS,
  Mute Automatically, Set Manually, Auto-Start Settings, all Accessibility items (no per-button
  remap in the core; Larger/Bold text not done), Clear Learning Dictionary, Format Memory Card,
  Restore This System. PROVISIONAL: firmware popup lists are check-box pages, theme options are
  rows, greyed opacity 40 %, brightness bar with 10 steps.
- One system language: `VitaCoreConfigRepository.systemSettings()` (sys-lang, sys-date-format,
  sys-time-format in config.yml) is the one source; taken once from the Android language /
  formats (non-Vita languages -> English). The shell sets `VitaLanguage.system` from it; a change
  reloads bubble titles and open LiveAreas without a restart (after the firmware's "close all
  applications" confirmation).
- Home backgrounds per page: the edit-mode wallpaper tool reports its page ("wallpaper:<n>"); the
  image is stored as a `B <page> <file>` line of home-layout.txt (native ignores it). A page without
  one shows the theme's page image or the wave (native draws the wave under image pages and
  cross-fades). The former global home-photo.img became every page's background once. Applying a
  theme clears the page backgrounds (firmware behaviour as remembered, not traced).
- Follow-up (same day): firmware lists open the PAF popup list (the Home options popup reused over
  applications, anchored at the row's value end - anchor PROVISIONAL), theme Information / Delete
  are the options corner button's (paf common d7220c5c) popup, disabled items use the libpaf
  0x810e203a look (0.3 alpha, text 2/3 of it at 0xe6/0x100), Brightness is a PAF slidebar (quick
  menu style 30396cea). Theme apply resetting page backgrounds is traced (theme_apply
  FUN_810a8590 -> FUN_810af256 -> FUN_810b1302 -> FUN_810d274c per page). The wallpaper tool asks
  "Choose the background for the page." (applauncher e1a6c0f1) with Default / Select. Larger /
  Bold Text act on the shell applications' text (scale PROVISIONAL). The lock date follows Date
  Format (day first for DD/MM/YYYY, PROVISIONAL). Not found in shell.elf: the notification sound
  (notify_sound registry id 0x3b and the "sys-notify" notificationPush path FUN_811497da have no
  sound id) and the screensaver dim level (dimming_interval id 0x1ae is only registered in
  FUN_810f4b78): Play Sound stays stored only, the dim level stays PROVISIONAL.
