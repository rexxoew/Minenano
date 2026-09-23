# Memory plan

There is no device measurement yet. The bootstrap allocates a 32-bit RGB
back-buffer of `width * height * 4` bytes, in addition to the mapped hardware
framebuffer. At 240x240 this is 230,400 bytes. The bounded world uses 65,536
bytes for block ids; its save file stores that array and a small player-state
header. The ray caster currently has no texture or audio data.

For the game, measure available process memory on the chosen RG Nano OS first.
Store block ids compactly, keep chunk meshes sparse, cap the texture atlas and
stream chunks inside a fixed budget. Do not convert this preliminary estimate
into an asserted device RAM limit.
