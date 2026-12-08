# Handset meshes and textures

`meshes/ScalerPhone/Handset.nif` and `Handset1stPerson.nif` are produced by this project's own generator. Both have 1,600 triangles and the body plus modern display use an overall 1.20× scale. A separate `ScalerPhoneScreen` mesh uses `textures/ScalerPhone/Screen.dds` with a neutral grey-white emissive `(0.24, 0.24, 0.24)`, `specularStrength=0.0`, `sf1=0x80400000`, `sf2=0x00000001`. That is the same slot the GPU dynamic screen uploads into.

Both NIFs carry a `BSInvMarker` (`INV`) on the root node. `WEAP.WNAM` loads `Handset1stPerson.nif` as the inventory preview with `rotX=1431`, `rotY=220`, `rotZ=3142`, `zoom=1.15` so the screen faces forward, the body stands upright, and the phone tilts back by about 8°. `Handset.nif` uses the same X, Y and zoom with `rotZ=0` to compensate the half turn applied by `FitThirdPersonGrip`. Only the preview marker is adjusted; grip geometry and the ESP records are untouched.

`textures/ScalerPhone/Case.dds` and `Case_n.dds` are 4096×4096 BC7 with a full mip chain, generated procedurally. `Screen.dds` is 512×1024 with 11 mips. `Flat_n.dds` is an 8×8 neutral normal map.

Asset provenance, licensing and the open questions about it are documented in `THIRD_PARTY_NOTICES.md` at the archive root. The 4K TruePBR case overlay is a separate download and is not part of this archive.
