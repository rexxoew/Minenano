# Legal and provenance

Minenano's current C files, icon and procedural pixel-art atlas are original
work created for this repository. The project uses its MIT license and
contains no Minecraft assets, audio, Java archives, or Mojang binaries.

SwedenMC is a useful technical reference for the breadth of a C Beta 1.7.3
client. Its upstream README says it is translated from decompiled Java source
and says the project is shared for educational/preservation purposes, but the
repository page does not provide a redistribution license. The project will
not copy or bundle SwedenMC source or data. A code review would need competent
rights clearance before reuse.

ClassiCube describes itself as a clean-room C implementation of Minecraft
Classic, and its main license is a 3-Clause BSD-style grant. Its `license.txt`
also includes third-party notices and provenance notes for individual
algorithms; review those file-level details before reuse. It targets Classic
rather than Beta survival mechanics and is not part of this project.

TinyGL Evolved is MIT-licensed and may be considered for a later fixed-function
renderer, subject to rechecking upstream license notices at the time of
vendoring. No third-party library is bundled yet.

The `minecraftoss` crates vendored in `chasmlol/2010-rust-rewrite-mashup`
(`third_party/minecraftoss`, five crates, ~5.6 MB of Rust) were audited at
commit `0875efd` and are **reference-only**. The subtree carries no `LICENSE`,
`NOTICE` or `COPYING` file of its own; the hosting repository's Apache-2.0 grant
and its `NOTICE` cover its IW4L base only, and that `NOTICE` states that no
third-party source code is vendored there, which the subtree contradicts. The
crates describe themselves as an engine that "aims to match Minecraft Java
Edition 26.3 exactly", and their module headers call the behaviour
"source-informed from the pinned 26.3" `Mob`, `LightEngine`,
`SerializableChunkData` and `NoiseBasedChunkGenerator` classes, so no upstream
project with a reviewable licence can be identified for them. The project will
not copy, translate or bundle that source. Its observable behaviour may inform
an original, clean-room C implementation of a feature, and any such
specification must name this audit and its limits. A local read-only checkout
for that work lives in the gitignored `build/ref-2010-rust-rewrite-mashup`.

## BETA173 palette pass — provenance

The palette pass (`docs/BETA173_PALETTE_PASS.md`) changed only
`scripts/generate_texture_atlas.py`, and every texel it produces is still
generated from that file's own deterministic hash helpers. No external asset was
downloaded, converted, sampled or bundled; no JAR was opened or extracted; no
third-party source was read or translated for it. The Beta 1.7.3 references were
used as an **art-direction target only** — saturation, luminance and the
contrast *relationships* between grass, soil, stone, foliage and water — and
each of those relationships was then re-derived as a number inside this
project's own texture space (`mean albedo` per tile, tabulated in the report).

The one number that is quoted from the era rather than invented is the average
luminance of its `grass_top` texture (about 0.57 of white), and it is quoted as a
*measurement of a look*, not as data: the palette's detail layer sits at 0.65,
which is this project's own choice for a 240×240 transflective panel.

Consequence for review: nothing in this pass adds a licensing question. If a
future pass ever does use an external reference asset, this file must record its
origin and licence before it is committed.

The leaves sub-change of this pass was **reverted by art-direction decision**
(`docs/BETA173_PALETTE_PASS.md` §7.2): the new leaf RGB, mottle and cutout were
rejected and the pre-pass leaf art restored, so the shipping leaf tiles are
byte-identical to the ones that predate the pass. This is a reversal *within*
this project's own generated art and introduces no new asset, third-party source
or provenance question; it is recorded here only so the record is complete.

## Beta-era visual catalog — provenance

`scripts/generate_visual_catalog.py` creates the separate item, UI, particle,
environment, font, painting, creature and armor sheets from deterministic
pixel recipes in that file. The manifest binds each record to an original
sheet region and records whether it is connected to the optional renderer or
catalog-only. It does not read or copy Minecraft files, a JAR, third-party
source, or external images. The existing block atlas remains project-generated
and is not resized. The historical art direction is a reference for proportions
and palette relationships only.

Minenano is an independent voxel game and is not affiliated with Mojang or
Microsoft. “Minecraft” is used only to describe the requested genre and the
research candidates in these notes.
