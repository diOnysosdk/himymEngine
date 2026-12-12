# HiMYM semantic context — SCP/1.2

REF:index=Git `fdb1d63b9bc1a1b3ca9935e1da656ece4cd79d33`; indexed 2026-12-10; working tree was dirty, so entries describe inspected worktree files, not a clean HEAD snapshot.
REF:authority=current source/CMake > `AGENTS.md` > Current docs in `PR/DOCUMENTATION_STATUS.md`; Mixed/Historical docs require code verification.
C:Windows-only C++17; deterministic explicit flow; competition reliability/size; no speculative runtime layers; shared cue contracts live in `revision_libs/rev_runtime/include/rev_runtime.h`.
C:Cache invalidation: before using an entry, check relevant `F:` changes with Git and verify named `SYM:` in source; refresh only affected entries.
REF:maintenance=route verified `NEW|CHANGED|INVALID` deltas here; replace obsolete facts, merge overlap, avoid broad rescans/rewrites, and review density above 16 KiB without losing correctness, exact references, or critical constraints; route `TEMP` to `.ai/state.md` and `NONE` nowhere.

M:platform_core
F:`revision_libs/rev_platform/include/rev_platform.h`, `revision_libs/rev_platform/src/platform_win32.cpp`, `platform_gl_loader.cpp`, `platform_timing.cpp`
SYM:`rev::platform::Window`, `CreateIntroWindow`, `PollEvents`, `SwapBuffers`, `LoadGLFunctions`, `GetTime`
D:Win32,WGL,OpenGL
I:window/input/message loop, GL context/function loading, monotonic timing
C:post-OpenGL-1.1 functions use `wglGetProcAddress`; WGL-loaded pointers require `APIENTRY`; ESC/Alt+F4 terminate promptly.

M:editor_authoring
F:`examples/editor_app/main.cpp`, `revision_libs/rev_editor/include/rev_editor.h`, `revision_libs/rev_editor/src/editor_context.cpp`, `editor_panels.cpp`, `editor_modals.cpp`, `editor_internal.h`
SYM:`EditorContext`, `ProjectData`, `SceneBlock`, `LoadProject`, `SaveProject`, `ImportFromCues`, `ExportProject`, `RenderPreviewFrame`, `PackProject`
D:rev_platform,rev_runtime,rev_shader,rev_sequence,rev_curve,rev_pack,visual/audio libraries,ImGui
I:ImGui authoring; project JSON and `cues.txt` round trips; preview; pack/build/launch
C:editor ownership/defaults/export/preview must match runtime consumers; same-type paste preserves destination asset identity and deep-clones curves.

M:playback_runtime
F:`examples/minimal_intro/main.cpp`, `revision_libs/rev_runtime/include/rev_runtime.h`, `revision_libs/rev_runtime/src/rev_runtime.cpp`
SYM:`main`, `LoadAllShaderCues`, `LoadAllImageCues`, `LoadAllMusicCues`, `LoadRuntimePlaybackSettings`, `ComputeEffectOpacity`
D:rev_platform,rev_runtime,rev_shader; optional rev_xm,rev_audio_file,rev_pixel,rev_particles,rev_mesh,rev_gltf selected by packed manifest
I:file-based `cues.txt` playback or `packed_assets.h`; time/audio sync -> cues/animation -> render -> present
C:packed assets embedded-first; filesystem fallback diagnostic/development only; ordinary linear playback unchanged by interactive-menu return flow.

M:rendering_pipeline
F:`examples/minimal_intro/main.cpp`, `revision_libs/rev_editor/src/editor_context.cpp`, `revision_libs/rev_mesh/include/rev_mesh.h`, `revision_libs/rev_gltf/include/rev_gltf.h`, `revision_libs/rev_pixel/include/rev_pixel.h`, `revision_libs/rev_particles/include/rev_particles.h`
SYM:`RenderPreviewFrame`, `rev::mesh::Mesh`, `UploadToGPU`, `Render`, `rev::gltf::ImportResult`, `EvaluateAnimation`, `rev::particles::Update`
D:OpenGL,rev_runtime,rev_shader; cgltf for glTF import
I:2D/3D cue rendering, mesh/material slots, glTF animation, pixel animation, particle simulation
C:project `rendering_precision` persists in JSON and `cues.txt`; absent/invalid values select LDR `GL_RGBA8`, HDR selects `GL_RGBA16F` for scene/layer/post/history/shader-pipeline targets; ordinary asset textures retain existing formats. Independent `final_tone_mapping` persists as None(0, default), Reinhard(1), or ACES(2); None copies 0-1 RGB and alpha unchanged, optional mapping occurs only at final presentation, and active scene/global HDR or ACES post effects suppress it to prevent duplication. Editor/runtime explicitly disable `GL_FRAMEBUFFER_SRGB` and retain the established display-space color path. Precision changes recreate preview targets; incomplete FBOs report target/status/precision. Preview/runtime parity also covers VAO, depth writes, blend, opaque-before-transparent order; authored 2D canvas is 1920x1080 with min-axis scale.

M:shader_management
F:`revision_libs/rev_shader/include/rev_shader.h`, `revision_libs/rev_shader/src/shader.cpp`, `revision_libs/rev_shader/include/rev_shader_presets.h`, `revision_libs/rev_editor/src/shader_presets.cpp`, `assets/shader/`
SYM:`rev::shader::Program`, `CompileFromSource`, `Use`, `GetUniformLocation`, `SetFloat`, `SetTextureUnit`, `rev::runtime::ShaderPipeline`, `BuildShaderPassOrder`
D:OpenGL/GLSL 330,rev_platform GL loader
I:compile/link programs, preset registry, multipass/channel binding, packed project-specific shader manifests
C:packed shaders include referenced enabled presets plus preset 0 fallback; cue opacity is compositor-side fade*curve, not GLSL-side.

M:universal_asset_fx
F:`revision_libs/rev_runtime/include/rev_runtime.h`, `revision_libs/rev_runtime/src/rev_runtime.cpp`, `revision_libs/rev_editor/src/editor_context.cpp`, `revision_libs/rev_editor/src/editor_modals.cpp`, `examples/minimal_intro/main.cpp`, `revision_libs/rev_pack/src/rev_pack.cpp`
SYM:`RevealEffectType`, `RevealEffect`, `AssetFxConfig`, `InitializeAssetFxConfig`, `DrawSharedAssetFxSection`, `ParseAssetFxJsonField`, `WriteAssetFxJsonFields`, `ParseAssetFxPipeFields`, `WriteAssetFxPipe`, `ApplyPreviewAssetFx`, `ParseAssetFxPipe`, `ApplySpriteAssetFx`, `CollectAssetEffectsAndShaderIds`
D:shared cue structs,curves,editor JSON/cues.txt authoring,GLSL 330 sprite/glyph shaders,preview/runtime layer FBOs,packed mask assets
I:one shared reveal/dissolve processor across visual cues and scene layers; direct texture/glyph shader path or pre-blend intermediate-target composite for rendered consumers.
C:stable IDs 0-28; deterministic cue-local `curve_progress`; disabled legacy path; JSON plus append-only `|reveal:`/`|assetfx2:`; mask packing for image/animated-sprite/pixel ownership; editor/runtime parity; not a modifier stack or audio processor. REF:`PR/guides/REVEAL_DISSOLVE_GUIDE.md`.

M:cue_system
F:`revision_libs/rev_runtime/include/rev_runtime.h`, `revision_libs/rev_runtime/src/rev_runtime.cpp`, `revision_libs/rev_editor/include/rev_editor.h`, `revision_libs/rev_editor/src/editor_context.cpp`, `examples/minimal_intro/main.cpp`
SYM:`ShaderCue`, `ImageCue`, `AnimatedSpriteCue`, `PixelCue`, `PixelEmitterCue`, `TextCue`, `ScrollTextCue`, `ShaderTextCue`, `MusicCue`, `MeshCue`, `LoadImageCue`, `LoadCurves`, `LoadProject`, `SaveProject`, `ImportFromCues`, `ExportProject`, `LoadAll*`
D:curves,triggers,assets,editor serialization,preview/runtime consumers,packer
C:new cue path=shared struct -> parser -> editor UI/ownership -> save/load/export/import -> preview -> runtime -> packer -> validation; every unassigned `curve_*=-1`; deterministic order.

M:timeline_keyframes
F:`revision_libs/rev_curve/include/rev_curve.h`, `revision_libs/rev_curve/src/curve.cpp`, `revision_libs/rev_sequence/include/rev_sequence.h`, `revision_libs/rev_sequence/src/sequence.cpp`, `revision_libs/rev_runtime/include/rev_runtime.h`
SYM:`rev::curve::Curve`, `Evaluate`, `rev::sequence::Timeline`, `Update`, `GetActiveCues`, `GetOpacity`, `TriggerTrack`, `EvaluateTriggerPulse`
D:editor curve ownership; runtime cue indices
I:keyframe interpolation/wrap, timeline activation/fades, beat trigger evaluation
C:curve index `-1` is unassigned; mutable curves cannot be shared accidentally by pasted cues.

M:asset_management
F:`revision_libs/rev_pack/include/rev_pack.h`, `revision_libs/rev_pack/src/rev_pack.cpp`, `tools/pack_cli.cpp`, `revision_libs/rev_runtime/src/rev_runtime.cpp`
SYM:`rev::pack::PackedAsset`, `PackResult`, `PackAssets`, `GetPackedAsset`, `CRC32`, `LoadImageTextureFromMemory`
D:`cues.txt`,project assets,`packed_assets.h`,`packed_features.cmake`,optional decoders/render libraries
I:scan exported rows, resolve/copy/cache assets, emit embedded bytes and feature manifest, memory loaders
C:feature macros derive from exported rows including code-only cues; reconfigure after packing; project-specific shader/post-FX manifests; deterministic keys/order.

M:audio_spectrum
F:`revision_libs/rev_xm/include/rev_xm.h`, `revision_libs/rev_xm/src/xm_player.cpp`, `revision_libs/rev_audio_file/include/rev_audio_file.h`, `revision_libs/rev_audio_file/src/audio_file_player.cpp`, `revision_libs/rev_runtime/src/rev_runtime.cpp`, `examples/minimal_intro/main.cpp`
SYM:`rev::xm::Player`, `rev::audio_file::Player`, `Update`, `SetAudioEffects`, `BuildShaderAudioTexture`, `ShaderChannelAudioSpectrum`
D:libxm+WinMM for XM; Media Foundation for decoded audio; runtime audio effects; OpenGL texture consumers
I:cue-driven playback, seek/end/duration, PCM effects, 512x2 spectrum+waveform shader texture
C:XM remains static/cue-driven; no decoder DLL probing; audio texture generation shared by preview/runtime.

M:scene_management
F:`revision_libs/rev_editor/include/rev_editor.h`, `revision_libs/rev_editor/src/editor_context.cpp`, `revision_libs/rev_runtime/include/rev_runtime.h`, `examples/minimal_intro/main.cpp`
SYM:`SceneBlock`, `AddScene`, `DeleteScene`, `MoveScene`, `SceneNavigation`, `SceneMenu`, `MenuItem`, `RuntimeSceneMenu`
D:cue arrays,timeline,keyboard/mouse input,scene wipes
I:authored ordered scenes, local menus, destination launch/return, wipe metadata
C:menu holds/loops locally; destination returns to exact origin; sprite references scene-local; each sprite item owns selection-driven clock; mouse option defaults off, keyboard remains on.

M:build_validation
F:`CMakeLists.txt`, `examples/minimal_intro/CMakeLists.txt`, `examples/editor_app/CMakeLists.txt`, `tools/test_editor_pipeline.ps1`, `tools/test_packed_pipeline.ps1`, `tools/build_crinkler_competition.ps1`, `tests/`
SYM:CMake targets `editor_app`, `minimal_intro`, `minimal_intro_packed`, `pack_cli`, `text_animation_tests`, `gltf_import_tests`, `particle_direction_tests`, `packed_feature_manifest_tests`, `audio_file_tests`, `xm_reset_tests`, `shader_pipeline_tests`
D:CMake>=3.20,MSVC,Windows SDK; optional Crinkler tree
I:library composition, feature-conditional packed links, focused tests and pipeline scripts
C:normal x64 packed artifact first; Crinkler x86 uses non-LTCG COFF and explicit imports; validate affected targets only and report exact commands/environmental failures.

U:Exact private JSON helper symbols and every `cues.txt` field layout are intentionally not cached; inspect current serializers/parsers for affected cue families.
