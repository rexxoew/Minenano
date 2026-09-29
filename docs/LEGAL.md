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

Minenano is an independent voxel game and is not affiliated with Mojang or
Microsoft. “Minecraft” is used only to describe the requested genre and the
research candidates in these notes.
