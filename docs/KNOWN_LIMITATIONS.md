# Known Limitations

Current limits, stated plainly. Everything here is either a deliberate design decision or something that has not been verified yet — the distinction is marked.

## Third-person custom animations are paused

First-person grips ship for Open Animation Replacer. Third person uses the vanilla staff animation. Every phone function works in third person; only the custom pose is missing. This is a deliberate hold, not a defect.

Without OAR, first person falls back to the vanilla staff animation as well.

## First-person animation distribution

The six first-person HKX files are modified from Skyrim's own `Skyrim - Animations.bsa`: the original motion and timing are retained and only the `Weapon` / `Shield` tracks are rewritten for the grip.

They ship in the binary release. Their redistribution status is **pending confirmation from the host platform**, and that is why they are not in the public source repository. Nothing about this should be read as an approval that has already been obtained.

## The dual-attack input is consumed

While the phone is drawn and equipped, or while a probe hand exists, the `Dual Attack` action is swallowed and never triggers a probe. This is a side effect of protecting the phone hand. If you bind dual attack to a key you use for something else, that key will appear to stop working.

## HUD input when nothing is equipped

With no phone equipped but the HUD still open, the last valid hand is reused; if there is no valid record, the right hand is assumed. The HUD is not tied to the equipped state, and that is intentional — the phone can be stowed while the HUD stays usable.

## Targeting precision is unverified in several situations

No playtest evidence yet covers:

- very large or very small characters
- overlapping targets
- wall and obstacle edges
- third-person aiming under camera mods
- outdoor shots across a cell boundary
- probe latency in dense crowds

The current Havok ray plus visual-bounding-sphere fallback is unchanged and is not known to be defective — it is simply not proven in those cases.

## Runtime verification boundary

| Runtime | Compile support | Static audit | In-game |
| --- | --- | --- | --- |
| SE 1.5.97 | yes | verified against the real executable and Address Library | author playtest only |
| AE 1.6.1170 | yes | not re-run in the release environment | not tested |
| AE 1.6.640 | disabled by design | — | — |

The per-item SE/AE acceptance matrix has not been signed off item by item.

## Uninstall and save compatibility

Removing the mod from an in-progress save is untested. Test on a copy of the save. The handset FormID, the co-save record format and the INI config version are unchanged since 0.6.x, so upgrading in place is supported; removing is a different question and has not been exercised.

## Other

- No automatic handset grant in this version — obtain it through the console.
- Equipping two phones at once is blocked, and the HUD disables itself if a double equip slips through.
- The 4K PBR case overlay is a separate optional download; its in-game look is not signed off.
- Third-person crosshair alignment under SmoothCam or custom FOV has not been tested.
- Build-environment paths are embedded in the shipped DLL and PDB. Removing them requires a rebuild and is deferred to a future version.
