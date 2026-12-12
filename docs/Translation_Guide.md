# ScalerPhone v1.0.0-RC6 translation guide

## Files and selection

- The official source files are in `ScalerPhone/Languages/`. In an MO2 mod directory use the same path relative to the mod root. Skyrim sees it as `Data/ScalerPhone/Languages/`.
- The shipped English (`en.ini`) and Simplified Chinese (`zh-CN.ini`) catalogs each contain **279 keys**. English (`en`) is the default.
- The writable settings file is `Data/SKSE/Plugins/ScalerPhone/ScalerPhone.ini`. Its `[Display] Language` setting stores the language ID, which is the filename stem. For example, `Language=ja-JP` selects `ja-JP.ini`. MO2 normally creates the user file at `Overwrite/SKSE/Plugins/ScalerPhone/ScalerPhone.ini`. The packaged `Data/ScalerPhone.defaults.ini` is the read-only defaults template. Legacy numeric IDs 0 and 1 migrate to `zh-CN` and `en` respectively.
- The game’s `Data/ScalerPhone/Languages/` directory takes precedence. ScalerPhone can also find `../../ScalerPhone/Languages/` relative to its DLL directory. The selected directory supplies the whole catalog.
- The menu lists external files by `[Language] Name`, with English first and other entries in deterministic filename order. Use distinct filenames even when they differ only in case. ScalerPhone keeps the first valid file for an ID when duplicates occur.

## INI format

```ini
[Language]
Name=日本語

[Strings]
; The HUD displays these as plain text.
hud_target=現在の対象
hud_goal={0} が目標
hud_grow=拡大
```

Use UTF-8. The official files use CRLF and carry no BOM. ScalerPhone accepts UTF-8 with or without a BOM and accepts CRLF or LF. Keys are case-sensitive. Each value is a single line, and the first `=` separates the key from the value. Additional equals signs and spaces in the value are kept. A line beginning with `;` or `#` after optional indentation is a comment. Blank grouping lines are allowed. Use plain text for values and keep `Size Scaler` in messages that contain the brand.

A missing key inherits the value from the external English catalog, then from the DLL’s compiled English. An empty value (`key=`) explicitly overrides the fallback with empty text. Malformed files are skipped. Duplicate keys keep their first value and generate a warning in `ScalerPhone.log`. A file can be up to 1 MiB and each value up to 16 KiB.

## Inventory and magic-menu language

Use only the matching Chinese overlay for this Full archive. The main mod ships the English plugin and static screen. Install the optional Chinese archive below it in MO2 so both `ScalerPhone.esp` and `textures/ScalerPhone/Screen.dds` win. The two ESPs differ only in two localized FULL/DESC values; the item stays ScalerPhone with the same English tagline in both. The language selected in settings independently controls the HUD, settings, and dynamic handset screens, including the generated initialization and pause screens. Optional `hud_am` and `hud_pm` keys localize the dynamic 12-hour clock markers. Both shipped static DDS previews use the fixed time `9:00 AM`.

## Placeholders

Keep every numbered placeholder supplied by English, including repetitions. You can move placeholders to match the grammar of your language. In `hud_goal` the `{0}` is the already formatted scale. In `hud_feet_inches` `{0}` is feet and `{1}` is inches. Text from the game, including actor names, is inserted as a value. Unrecognized or unavailable placeholders remain readable as literal characters. HTML and JavaScript syntax displays as text in the HUD. Keep `##` out of menu captions and `/` out of sidebar captions because the settings framework uses them as delimiters.

## Add and check a translation

1. Copy `en.ini` to a new file such as `ja-JP.ini` in `ScalerPhone/Languages/`. Set `Name` to the display name and translate the values.
2. Run `python -B tools/verification/check_languages.py path/to/ja-JP.ini` from the ScalerPhone source directory. Run `python -B tools/verification/check_languages.py` with no arguments to validate both official catalogs. The checker uses `src/settings/LocalizationKeys.inc` to verify UTF-8, key coverage, placeholders and duplicate keys in the official catalogs and any supplied translation. Use `--allow-partial` for a work in progress that relies on English fallback.
3. Start or restart Skyrim to discover newly added or edited files. In Scaler Phone → Settings, select the language by its display name; the selection applies immediately to settings content, notifications, HUD, and dynamic handset screen during the current session. With auto-save enabled, closing the settings menu persists the choice; with auto-save disabled, click the persistent **Save Settings** button to persist it to `ScalerPhone.ini`.
4. Restart Skyrim to refresh the sidebar names. SKSE Menu Framework registers them at startup.

The dynamic screen fits long labels into bounded text slots with ellipsis or clipping. Keep phone labels short enough to read at the in-game screen size. Glyph coverage and shaping depend on the installed fonts and each UI layer. Full right-to-left layout and universal script support have not been verified. Static inventory and magic-menu strings stored in the ESP follow the ESP’s language. The desktop HUD preview can load the official catalogs when served from the ScalerPhone source directory, for example with `python -m http.server` and the page `src/ui/hud/SizeScalerPreview.html`.
