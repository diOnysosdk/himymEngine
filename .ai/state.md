# HiMYM active state — SCP/1.2

G:Optional project-level HDR rendering implemented across editor preview, standalone, and packed runtime.
S:`rendering_precision` defaults to LDR/RGBA8 and selects HDR/RGBA16F render targets; scene/layer/post/history/shader-pipeline and Asset FX intermediate rendering preserve HDR; ordinary asset textures are unchanged; Reinhard tone mapping is final-presentation-only; project selector recreates preview resources; framebuffer failures include explicit diagnostics.
V:PASS `cmake --build build --config Release --target editor_app minimal_intro minimal_intro_packed editor_pipeline_cli pack_cli`; PASS `.\tools\test_editor_pipeline.ps1`; PASS `.\tools\test_editor_pipeline.ps1 -KeepArtifacts`; PASS HDR `pack_cli` regeneration plus `cmake --build .\build\editor_pipeline_test\cmake --config Release --target minimal_intro_packed`. No interactive visual smoke test recorded.
N:Optional manual visual comparison of LDR and HDR preview/runtime on the target GPU.
