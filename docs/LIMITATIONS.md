# Current limitations

* This is an early software prototype, not a feature-complete game.
* The framebuffer has not been opened on an RG Nano.
* Controller input mapping and launcher startup have not been tested on the
  target firmware.
* Movement has simple terrain collision but no gravity, jumping or full AABB
  player physics. There is no menu, chunk streaming or larger-world save.
* Inventory is limited to six block types and one crafting recipe. There are no
  entities, audio or multiplayer.
* The original atlas uses simple opaque pixel patterns and nearest sampling;
  it has no transparency or texture animation. It has only been viewed in a
  host preview.
* Host benchmark numbers do not establish RG Nano FPS. Peak application RAM
  and compatibility across OS variants are unknown.
* The SwedenMC codebase is reference-only because its repository has no
  redistribution license and describes a decompiled-source origin.
