# HiMYM active state — SCP/1.2

G:HDR color-fidelity regression fixed across editor preview, standalone, and packed runtime.
S:`rendering_precision` controls only RGBA8/RGBA16F storage. Independent `final_tone_mapping` offers None(default), Reinhard, and ACES; None is an identity copy for 0-1 RGB and preserves alpha. Final mapping is suppressed when an active scene/global HDR or ACES post effect already tone-mapped the frame. `GL_FRAMEBUFFER_SRGB` is explicitly disabled to retain the established display-space asset path and prevent implicit/double gamma conversion. Ordinary assets and shaders are unchanged.
V:PASS `cmake --build build --config Release --target editor_app minimal_intro minimal_intro_packed editor_pipeline_cli pack_cli`; PASS `.\tools\test_editor_pipeline.ps1` with legacy None defaults, HDR+ACES JSON/`cues.txt` round trips, HDR+ACES packed manifest generation, and packed runtime build; PASS `git diff --check`. No interactive GPU visual comparison recorded.
N:Optional manual LDR versus HDR+None pixel/color comparison on the target GPU.
