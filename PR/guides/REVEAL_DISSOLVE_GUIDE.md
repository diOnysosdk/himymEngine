# Universal Asset FX: Reveal and Dissolve Component

## Current architecture

This is the first component of the HiMYM Universal Asset FX System, not a standalone transition subsystem. `rev::runtime::AssetFxConfig` is the reusable per-asset container and `RevealEffect` is its first GPU processor. Image, animated-sprite, pixel, text, scrolling-text, shader-text, pixel-emitter, shader, mesh, and complete-scene layers embed or own the same container rather than redefining effect state.

Asset FX processing sits between asset rendering and the established blend/composite stage. Texture-backed consumers apply processors directly in their existing fragment shader. Rendered consumers such as meshes, particles, shader cues, text, and complete render layers may apply the same processor contract to an existing intermediate target when direct integration is not possible. Adding a consumer should require one Asset FX evaluation/application hook, not a rewrite of individual effect algorithms.

Disabled processors take the legacy render path with one uniform branch and no framebuffer, texture copy, CPU pixel processing, or shader compilation. Progress and seeded masks depend only on authored parameters and cue-local curve time, so seeking and reverse playback are deterministic.

## Universal Asset FX contract

- `AssetFxConfig` owns processor configuration; cue structs only embed the container.
- `ShaderCue`, its noise settings, and its palette storage are shared runtime contracts in `rev_runtime.h`; editor and standalone playback do not redefine them.
- Processor identifiers and serialized fields remain stable across every consumer.
- Evaluation is cue-local, deterministic, and independent of frame history unless a future processor explicitly declares otherwise.
- Direct shader integration is preferred. Intermediate rendering is reserved for processors or asset types that require it.
- Processor application occurs before the cue's blend mode and final layer compositing.
- New processors extend the shared container, shader dispatch, metadata, persistence, and pack discovery once; consumers do not receive bespoke copies.
- The container is intentionally explicit and fixed-layout for packed-runtime size and compression friendliness. It is not a plugin, reflection, or runtime-discovery system.

## Implemented effect IDs

| ID | Effect | Relevant parameters |
|---:|---|---|
| 0 | None | — |
| 1 | Linear | progress, invert, angle, softness |
| 2 | Scanline | progress, invert, angle, softness, density |
| 3 | Pixel Dissolve | progress, invert, softness, density, seed |
| 4 | Luminance | progress, invert, softness |
| 5 | Noise Dissolve | progress, invert, softness, scale, seed |
| 6 | Mask Texture | progress, invert, softness, mask asset |

Stable IDs 7–28 extend the library with Venetian Blinds, Radial, Clock, Grid,
Checkerboard, Block Dissolve, Hue, Saturation, RGB Channel, Color Distance,
Alpha, FBM, Voronoi, Organic, Burn, Wave, Spiral, Expanding Rings, Digital
Glitch, Ordered Dither, Procedural, and the reserved Custom GLSL processor.
IDs 0–6 retain their original meanings for project compatibility.

The extended `|assetfx2:` record persists origin, frequency, edge appearance,
target color, color tolerance, coordinate/direction selectors, channel, and
procedural/custom registry IDs without changing the original reveal record.

The endpoint contract is explicit: ordinary progress 0 is fully hidden and progress 1 is fully visible. Invert reverses those endpoints. Source RGB is unchanged and source alpha is multiplied by visibility, preserving HiMYM's straight-alpha sprite convention.

## Shader uniforms

The sprite shader uses `u_reveal_enabled`, `u_reveal_type`, `u_reveal_progress`, `u_reveal_invert`, `u_reveal_angle`, `u_reveal_softness`, `u_reveal_scale`, `u_reveal_density`, `u_reveal_seed`, `u_reveal_pixel_size`, and `u_reveal_mask`. The initial library uses branch-selected GLSL 330 mask functions and no loops.

## Persistence and packing

Project JSON stores the shared reveal fields on every implemented consumer, including Shader Cue. Missing fields leave the effect disabled, preserving old projects.

`cues.txt` appends self-identifying `|reveal:` and `|assetfx2:` records after existing cue extensions. Old fixed columns remain unchanged. The packer discovers mask filenames for image, animated-sprite, and pixel cues, resolves them beside the owning asset, embeds them, and the packed runtime loads them by asset key.

## Editor behavior

Image, Animated Sprite, Pixel Cue, text/particle, Shader Cue, Mesh Cue, and scene-layer authoring expose the shared Asset FX section. It supports local progress curves, resets to safe defaults, and uses the same preview shader contract as standalone playback. Curve usage and deletion/reindexing include the reveal progress curve.

## Known limitations and next stage

- Image, animated-sprite, pixel, text, scrolling-text, shader-text, and pixel-emitter consumers use the shared container and deterministic progress evaluation. Shader text keeps its texture-free glyph path and evaluates the processor directly in that shader.
- `pixel_size` is reserved in the contract for block-style effects; Pixel Dissolve currently uses density-sized UV cells.
- Edge color, width, intensity, burn styling, and initial authoring presets are implemented. Edge glow currently raises the authored intensity; a separate blur pass is deferred until the shared framebuffer consumer exists.
- The Custom GLSL ID is reserved but project-level GLSL source registration and packed shader-source generation are not implemented yet; selecting it currently uses the deterministic procedural fallback.
- Preset/pipeline Shader Cues, meshes, and complete scene layers apply Asset FX through shared post-render framebuffer compositing in editor preview and standalone playback. The mesh target includes depth and restores framebuffer, VAO, depth-write, blend, and sprite flip state before the next queue item.
- External mask textures are fully packed/loaded for image, animated-sprite, and pixel cues; text, particle, shader, mesh, and complete-scene consumers currently use procedural/source-driven effects only.
- Interactive Windows/OpenGL regression has been exercised with transparent PNG/WebP inputs, Alpha/Add/Multiply/Screen blending, scrub positions near 8/50/92 percent, and 640x360, 960x540, and 1280x720 viewports. File-runtime `--start-time`, `--width`, and `--height` overrides make this matrix deterministic without changing authored playback defaults.

