# AI Use Disclosure

How generative AI was used to build ScalerPhone - Character Size Control. Written to match the Nexus Mods disclosure categories and to be checkable against this repository.

## Classification

**AI-Generated Content.** AI produced the majority of the code: the C++ SKSE plugin, the Papyrus scripts, the HUD front-end, the build and verification tooling, and most of the documentation.

## Division of work

**The human author:**

- Defined the product and every behavioural requirement — which hand maps to which attack key, that the phone must never deal damage or cast, that a missed raycast keeps the previous target, the size-limit semantics, the reset modes, the GTS fallback order.
- Made all design and integration decisions, including pausing third-person custom animations.
- Reviewed AI output and rejected or redirected work that did not meet the requirements.
- Ran all in-game testing. The playtest reports in `docs/` describe symptoms observed in Skyrim and drove the fixes.
- Owns the release decision, the mod page and support.

**AI agents:**

- Wrote essentially all source under `m0/`, `m1/`, `m4/`, `m5/`, `src/` and `tools/`.
- Wrote the HUD front-end under `m1/ui/` and the localisation catalogues.
- Wrote the offline verification tooling and the CTest suites.
- Analysed the vanilla first-person staff behaviour graph and drafted the animation authoring script.
- Drafted the documentation in `docs/` and this file.

## Tools

AI coding agents were used iteratively: the author gave requirements and playtest feedback, agents wrote code, the author reviewed and redirected.

Specific tool and model names appear in the project's internal milestone records (`docs/M8.1_Regression_Report.md`, the RC delivery report). This disclosure does **not** map a particular model to a particular file, because that mapping was never recorded and reconstructing it would be guesswork.

## What is not AI-generated

- **Third-party libraries** — human-written upstream projects, listed in `THIRD_PARTY_NOTICES.md`.
- **The handset appearance** — designed to the author's specification; the mesh and textures are produced by project code from that spec. Provenance and the open licensing question are in `THIRD_PARTY_NOTICES.md`.
- **The first-person animations** — re-sampled from the vanilla animation archive, not authored from scratch. A licensing question, not an AI one.
- **In-game validation** — performed by the author. No AI has run this mod inside Skyrim.

## Caveats

- There is no pre-AI human-written baseline in this project. Describing it as "AI assisted" in the light-autocomplete sense would be wrong.
- Verification in this repository is offline: unit tests, static PE/ESP checks, packaging checks, a reproducible build. In-game behaviour rests on the author's playtests.
- Any future contribution that is itself AI-generated should be disclosed the same way.

_Last updated: 2026-12-08._
