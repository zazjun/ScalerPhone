# Known Limitations

Current limits, stated plainly. Everything here is either a deliberate design decision or something that has not been verified yet — the distinction is marked.

## Third-person custom animations are paused

v1.0.0 includes first-person dagger grips for Open Animation Replacer. Third person uses the vanilla dagger animation. This is a deliberate hold, not a defect.

Without OAR, first person falls back to the vanilla dagger animation as well.

## First-person animation distribution

The installer and this repository include 56 modified first-person HKX files. They are Bethesda derivatives, not Apache-licensed originals. The repository excludes unmodified game content and reference rigs. See [First-person coverage](First_Person.md) and [Third-party notices](../THIRD_PARTY_NOTICES.md).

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

v1.0.0 targets Steam SE 1.5.97 / SKSE 2.0.20 and Steam AE 1.6.1170 / SKSE 2.2.6. [Offline evidence](Compatibility.md) does not validate live equipment, handoffs, sheathing, camera, other animation packs or the optional GTS backend. A higher-priority replacement or an OAR user override can still change the pose.

## Uninstall and save compatibility

Removing the mod from an in-progress save is untested. Test on a copy of the save. The handset FormID, the co-save record format and the INI config version are unchanged since 0.6.x, but make a backup before upgrading; removing is a different question and has not been exercised.

## Other

- No automatic handset grant in this version — obtain it through the console.
- Equipping two phones at once is blocked, and the HUD disables itself if a double equip slips through.

- Third-person crosshair alignment under SmoothCam or custom FOV has not been tested.
