#pragma once
#include <cstddef>  // size_t
#include "rev_curve.h"

// ============================================================
// rev_runtime — shared cue types and rendering helpers.
// Both the editor preview and the standalone runtime link
// against this lib so every field change propagates once.
// ============================================================

namespace rev {
namespace runtime {

struct AudioEffects {
    int gain_enabled;
    float gain_db;
    int curve_gain_db;
    int compressor_enabled;
    float compressor_threshold;
    float compressor_ratio;
    float compressor_attack;
    float compressor_release;
    int curve_compressor_threshold;
    int curve_compressor_ratio;
    int curve_compressor_attack;
    int curve_compressor_release;
    int widener_enabled;
    float widener_amount;
    int curve_widener_amount;
    int eq_enabled;
    float eq_low_db;
    float eq_mid_db;
    float eq_high_db;
    int curve_eq_low_db;
    int curve_eq_mid_db;
    int curve_eq_high_db;
};

void InitializeAudioEffects(AudioEffects* effects);
void EvaluateAudioEffects(const AudioEffects* authored,
                          const rev::curve::Curve* curves, int curve_count,
                          float timeline_time, AudioEffects* evaluated);

constexpr int kMaxCurves = 128;
constexpr int kMaxLayerPostEffects = 8;
constexpr int kMaxAssetShaders = 4;
constexpr int kMaxTriggerEvents = 4096;
constexpr int kMaxTriggerTracks = 32;
constexpr int kMaxShaderPipelines = 64;
constexpr int kMaxShaderPasses = 5;
constexpr int kMaxShaderChannels = 4;
constexpr int kShaderAudioTextureWidth = 512;
constexpr int kShaderAudioSampleFrames = 1024;

// Shared ordering predicate for the editor and standalone visual queues.
// Returning false for an exact tie lets their stable sort preserve authored
// insertion order deterministically.
inline bool RenderQueueComesAfter(int layer_a, int priority_a,
                                  int layer_b, int priority_b) {
    return layer_a > layer_b ||
           (layer_a == layer_b && priority_a > priority_b);
}

enum ShaderPassKind {
    ShaderPassImage = 0,
    ShaderPassBufferA = 1,
    ShaderPassBufferB = 2,
    ShaderPassBufferC = 3,
    ShaderPassBufferD = 4
};

enum ShaderChannelKind {
    ShaderChannelNone = 0,
    ShaderChannelTexture = 1,
    ShaderChannelBufferA = 2,
    ShaderChannelBufferB = 3,
    ShaderChannelBufferC = 4,
    ShaderChannelBufferD = 5,
    ShaderChannelSelfPreviousFrame = 6,
    ShaderChannelAudioSpectrum = 7
};

struct ShaderChannel {
    int kind;
    char asset_path[512];
};

struct ShaderPass {
    int kind;
    bool enabled;
    float resolution_scale;
    char source_path[512];
    ShaderChannel channels[kMaxShaderChannels];
};

struct ShaderPipeline {
    char name[64];
    ShaderPass passes[kMaxShaderPasses];
};

void InitializeShaderPipeline(ShaderPipeline* pipeline);
// Returns the enabled pass count, or -1 when the graph is invalid. Image is
// always ordered last; buffer dependencies are ordered before their consumers.
int BuildShaderPassOrder(const ShaderPipeline* pipeline,
                         int order[kMaxShaderPasses],
                         char* error, size_t error_size);
// Builds a Shadertoy-compatible 512x2 R8 texture payload from interleaved
// stereo samples: spectrum in row 0, waveform in row 1.
void BuildShaderAudioTexture(const float* stereo_samples, int frame_count,
                             unsigned char output[kShaderAudioTextureWidth * 2]);

// Beat timing uses a quarter note as one beat. Trigger intervals are expressed
// in quarter-note beats, so an eighth note is 0.5 and an eight-beat phrase is 8.
struct TriggerTiming {
    float bpm;
    float beat_offset;
};

struct TriggerEvent {
    float beat;
    int value;
};

struct TriggerTrack {
    char name[64];
    TriggerTiming timing;
    TriggerEvent events[kMaxTriggerEvents];
    int event_count;
};

// ------------------------------------------------------------------
// Basic types
// ------------------------------------------------------------------
struct ColorRGB {
    float r, g, b;
    float& operator[](int index) { return (&r)[index]; }
    const float& operator[](int index) const { return (&r)[index]; }
};

struct NoiseSettings {
    int enabled;
    int type;
    float scale;
    float strength;
    float octaves;
    float lacunarity;
    float gain;
    float warp;
    float speed_x;
    float speed_y;
    float seed;
    float contrast;
};

struct NoiseTextureSettings { char paths[4][512]; };

struct LayerPostEffect {
    int type;
    bool enabled;
    int order;
    int blend_mode;  // 0=alpha, 1=additive, 2=multiply, 3=screen
    float intensity;
    float threshold;
    float radius;
    float color[4];
    float start_time;
    float end_time;
    int curve_intensity;
    int curve_threshold;
    int curve_radius;
    int curve_color_r;
    int curve_color_g;
    int curve_color_b;
    int curve_color_a;
    int curve_amount;
    int trigger_track;
    float trigger_pulse_beats;
};

struct AssetShader {
    int shader_id;
    bool enabled;
    int order;
    int blend_mode;  // 0=alpha, 1=additive, 2=multiply, 3=screen, 4=dst-src, 5=src-dst
    float opacity;
    float speed;
    float intensity;
    float warp;
    float exposure_base;
    float exposure_ramp;
    float fade_base;
    float fade_ramp;
    float palette_low[3];
    float palette_mid[3];
    float palette_high[3];
    float start_time;
    float end_time;
    int curve_speed;
    int curve_intensity;
    int curve_warp;
    int curve_exposure;
    int curve_fade;
    int curve_opacity;
    int curve_exposure_ramp;
    int curve_fade_ramp;
    int curve_palette_low_r;
    int curve_palette_low_g;
    int curve_palette_low_b;
    int curve_palette_mid_r;
    int curve_palette_mid_g;
    int curve_palette_mid_b;
    int curve_palette_high_r;
    int curve_palette_high_g;
    int curve_palette_high_b;
};

// ------------------------------------------------------------------
// Cue structs (single source of truth for editor + runtime)
// ------------------------------------------------------------------

enum RevealEffectType {
    RevealEffectNone = 0,
    RevealEffectLinear = 1,
    RevealEffectScanline = 2,
    RevealEffectPixelDissolve = 3,
    RevealEffectLuminance = 4,
    RevealEffectNoise = 5,
    RevealEffectMaskTexture = 6,
    RevealEffectVenetianBlinds = 7,
    RevealEffectRadial = 8,
    RevealEffectClock = 9,
    RevealEffectGrid = 10,
    RevealEffectCheckerboard = 11,
    RevealEffectBlockDissolve = 12,
    RevealEffectHue = 13,
    RevealEffectSaturation = 14,
    RevealEffectRgbChannel = 15,
    RevealEffectColorDistance = 16,
    RevealEffectAlpha = 17,
    RevealEffectFbm = 18,
    RevealEffectVoronoi = 19,
    RevealEffectOrganic = 20,
    RevealEffectBurn = 21,
    RevealEffectWave = 22,
    RevealEffectSpiral = 23,
    RevealEffectRings = 24,
    RevealEffectDigitalGlitch = 25,
    RevealEffectOrderedDither = 26,
    RevealEffectProcedural = 27,
    RevealEffectCustomGlsl = 28,
    RevealEffectCount = 29
};

// Reusable reveal/dissolve contract. Texture-backed cues can apply this in
// their existing fragment shader; future rendered cues may apply the same
// normalized mask contract to an intermediate render target.
struct RevealEffect {
    bool enabled;
    int type;
    float progress;
    bool invert;
    float angle;
    float origin[2];
    float softness;
    float scale;
    float density;
    float frequency;
    int seed;
    float pixel_size;
    float edge_width;
    float edge_color[4];
    float edge_intensity;
    bool edge_glow;
    float target_color[3];
    float color_tolerance;
    int direction;
    int coordinate_space;
    int rgb_channel;
    int procedural_id;
    int custom_glsl_id;
    char mask_asset_key[64];
    char mask_asset_path[512];
    int curve_progress;
};

// Universal per-asset FX container. Reveal/dissolve is the first processor;
// later GPU processors are added here once and consumed by participating
// render paths without changing their authored semantics.
struct AssetFxConfig {
    RevealEffect reveal;
};

struct ShaderCue {
    int shader_scene_id;
    int shader_pipeline_index;
    char shader_name[64];
    ColorRGB palette_low, palette_mid, palette_high;
    float speed, intensity, warp;
    float exposure_base, exposure_ramp, fade_base, fade_ramp;
    float position_x, position_y, position_z;
    float rotation_x, rotation_y, rotation_z;
    float motion_x, motion_y, motion_z;
    NoiseSettings noise;
    NoiseTextureSettings noise_textures;
    float cue_start, cue_end, fade_in, fade_out;
    int layer_role;
    float opacity;
    int blend_mode, layer_order;
    int curve_speed, curve_intensity, curve_warp, curve_exposure, curve_fade;
    int curve_palette_low_r, curve_palette_low_g, curve_palette_low_b;
    int curve_palette_mid_r, curve_palette_mid_g, curve_palette_mid_b;
    int curve_palette_high_r, curve_palette_high_g, curve_palette_high_b;
    int curve_opacity, curve_exposure_ramp, curve_fade_ramp;
    AssetFxConfig asset_fx;
};

void InitializeAssetFxConfig(AssetFxConfig* config);

// Image overlay cue
struct ImageCue {
    char  asset_key[64];    // Logical name (used by editor to look up path)
    char  asset_path[512];  // Full path on disk (populated by runtime loader)
    float x, y;             // Centre position [0..1] where y=0 is top
    float scale;
    float rotation;         // Rotation in degrees around the image centre
    float opacity;
    int   effect_type;      // 0=none  1=fade_in_out
    float cue_start;
    float cue_end;
    float fade_in_start;
    float fade_in_end;
    float fade_out_start;
    float fade_out_end;
    int   layer_order;      // Lower value drawn first
    int   blend_mode;       // 0=alpha, 1=additive, 2=multiply, 3=screen
    
    // Curve assignments (-1 = no curve)
    int   curve_x;
    int   curve_y;
    int   curve_scale;
    int   curve_rotation;
    int   curve_opacity;

    AssetFxConfig asset_fx;

    int post_effect_count;
    LayerPostEffect post_effects[kMaxLayerPostEffects];
    int shader_count;
    AssetShader shaders[kMaxAssetShaders];
};

// Animated sprite cue (frame-by-frame image sequence)
struct AnimatedSpriteCue {
    char  sprite_name[64];       // Friendly name used by editor/runtime UI
    char  frame_keys_csv[2048];  // Semicolon-separated frame asset keys (filenames)
    char  frame_paths_csv[4096]; // Semicolon-separated frame asset paths
    float x, y;                  // Centre position [0..1] where y=0 is top
    float scale;
    float rotation;              // Rotation in degrees around the sprite centre
    float opacity;
    int   effect_type;           // 0=none  1=fade_in_out
    float cue_start;
    float cue_end;
    float fade_in_start;
    float fade_in_end;
    float fade_out_start;
    float fade_out_end;
    int   layer_order;
    int   blend_mode;            // 0=alpha, 1=additive, 2=multiply, 3=screen
    float fps;                   // Frames per second
    int   playback_mode;         // 0=loop, 1=once, 2=pingpong
    int   start_frame;           // Initial frame offset

    // Curve assignments (-1 = no curve)
    int   curve_x;
    int   curve_y;
    int   curve_scale;
    int   curve_rotation;
    int   curve_opacity;
    int   curve_frame;

    AssetFxConfig asset_fx;

    int post_effect_count;
    LayerPostEffect post_effects[kMaxLayerPostEffects];
    int shader_count;
    AssetShader shaders[kMaxAssetShaders];
};

// Indexed pixel animation cue. The referenced .pix asset owns the palette and frames.
struct PixelCue {
    char asset_key[64];
    char asset_path[512];
    float x, y;
    float scale;
    float rotation;
    float opacity;
    float cue_start;
    float cue_end;
    int layer_order;
    int blend_mode;
    float fps;
    int playback_mode;       // 0=loop, 1=once, 2=pingpong
    int start_frame;
    int palette_offset;
    int palette_cycle_speed;
    int snap_to_pixels;

    int curve_x;
    int curve_y;
    int curve_scale;
    int curve_rotation;
    int curve_opacity;
    int curve_frame;
    int curve_palette_offset;

    AssetFxConfig asset_fx;

    int post_effect_count;
    LayerPostEffect post_effects[kMaxLayerPostEffects];
    int shader_count;
    AssetShader shaders[kMaxAssetShaders];
};

// Particle emitter cue. visual_source is 0 for an image asset and 1 for a
// built-in primitive; primitive_shape is square, circle, triangle, or diamond.
struct PixelEmitterCue {
    char asset_key[64];
    char asset_path[512];
    int visual_source;
    int primitive_shape;
    float primitive_color[4];
    float x, y;
    float scale;
    float rotation;
    float opacity;
    float cue_start;
    float cue_end;
    int layer_order;
    int blend_mode;
    int max_particles;
    float emission_rate;
    int burst_count;
    float duration;
    int loop;
    float start_delay;
    int simulation_space;
    float direction_x;       // Screen-space spray axis; +X=right, +Y=down
    float direction_y;
    float cone_angle_degrees; // Full spread centered on direction [0..360]
    float speed_min;
    float speed_max;
    float lifetime_min;
    float lifetime_max;
    float scale_min;
    float scale_max;
    float rotation_min;
    float rotation_max;
    float angular_velocity_min;
    float angular_velocity_max;
    float acceleration_x;
    float acceleration_y;
    float drag;
    unsigned int seed;
    int attachment_enabled;
    char attachment_mesh_key[64];
    char attachment_node_name[64];
    float attachment_offset[3];
    int attachment_axis; // 0=socket default, 1=+X 2=-X 3=+Y 4=-Y 5=+Z 6=-Z

    int curve_x;
    int curve_y;
    int curve_scale;
    int curve_rotation;
    int curve_opacity;
    int curve_emission_rate;
    int curve_speed_min;
    int curve_speed_max;
    int curve_lifetime_min;
    int curve_lifetime_max;
    int curve_scale_min;
    int curve_scale_max;

    AssetFxConfig asset_fx;

    int post_effect_count;
    LayerPostEffect post_effects[kMaxLayerPostEffects];
    int shader_count;
    AssetShader shaders[kMaxAssetShaders];
};

enum TextAnimationUnit {
    TextAnimationUnitObject = 0,
    TextAnimationUnitLine = 1,
    TextAnimationUnitWord = 2,
    TextAnimationUnitCharacter = 3
};

enum TextStaggerOrder {
    TextStaggerOrderForward = 0,
    TextStaggerOrderReverse = 1,
    TextStaggerOrderCenterOut = 2,
    TextStaggerOrderOutsideIn = 3,
    TextStaggerOrderRandom = 4
};

enum TextEasingType {
    TextEasingLinear = 0,
    TextEasingEaseInQuad = 1,
    TextEasingEaseOutQuad = 2,
    TextEasingEaseInOutQuad = 3,
    TextEasingEaseInCubic = 4,
    TextEasingEaseOutCubic = 5,
    TextEasingEaseInOutCubic = 6,
    TextEasingSmoothStep = 7,
    TextEasingSmootherStep = 8
};

enum TextRevealType {
    TextRevealNone = 0,
    TextRevealFade = 1,
    TextRevealTypewriter = 2,
    TextRevealLineByLine = 3,
    TextRevealWordByWord = 4,
    TextRevealCharacterByCharacter = 5,
    TextRevealScaleIn = 6,
    TextRevealSlideIn = 7,
    TextRevealRotateIn = 8
};

enum TextExitType {
    TextExitNone = 0,
    TextExitFadeOut = 1,
    TextExitReverseTypewriter = 2,
    TextExitSlideOut = 3,
    TextExitScaleOut = 4,
    TextExitRotateOut = 5
};

enum TextModifierType {
    TextModifierGlow = 0,
    TextModifierGlowPulse = 1,
    TextModifierJitter = 2,
    TextModifierWave = 3,
    TextModifierFlicker = 4,
    TextModifierRotationWave = 5,
    TextModifierScalePulse = 6
};

enum TextAlignment {
    TextAlignmentLeft = 0,
    TextAlignmentCenter = 1,
    TextAlignmentRight = 2
};

static const int kMaxTextAnimationModifiers = 8;

struct TextStaggerConfig {
    int unit;
    int order;
    float delay;
    float overlap;
    unsigned int random_seed;
    int ignore_whitespace;
};

struct TextRevealConfig {
    int type;
    float start_offset;
    float duration;
    int easing;
    TextStaggerConfig stagger;
    float distance;
    float start_scale;
    float start_rotation;
    float direction_x;
    float direction_y;
    int fade;
    unsigned int seed;
};

struct TextExitConfig {
    int type;
    float start_offset;
    float duration;
    int easing;
    TextStaggerConfig stagger;
    float distance;
    float end_scale;
    float end_rotation;
    float direction_x;
    float direction_y;
    int fade;
    unsigned int seed;
};

struct TextModifierConfig {
    int type;
    int enabled;
    float start_time;
    float end_time;
    float amount;
    float speed;
    float frequency;
    float phase;
    unsigned int seed;
};

struct TextAnimationConfig {
    int version;
    TextRevealConfig reveal;
    TextExitConfig exit;
    int modifier_count;
    TextModifierConfig modifiers[kMaxTextAnimationModifiers];
};

// Shared, texture-free color animation for all text cue families.
// Disabled by default so older projects preserve their authored base color.
enum TextColorWaveform {
    TextColorWaveLinear = 0,
    TextColorWaveSine = 1,
    TextColorWaveCosine = 2,
    TextColorWaveTriangle = 3,
    TextColorWaveSaw = 4,
};

enum TextColorDirection {
    TextColorForward = 0,
    TextColorReverse = 1,
};

enum TextColorPlaybackMode {
    TextColorClamp = 0,
    TextColorLoop = 1,
    TextColorPingPong = 2,
};

constexpr int kMaxTextColorStops = 8;

struct TextColorAnimation {
    int enabled;
    ColorRGB color_b;
    int waveform;
    int time_direction;
    int spatial_direction; // 0=left->right, 1=right->left, 2=top->bottom, 3=bottom->top
    float speed;           // Temporal cycles per second
    float spatial_cycles;  // Cycles across the complete text run
    float phase;           // Cycle offset [0..1]
    float amount;          // Blend strength [0..1]
    int playback_mode;     // TextColorPlaybackMode
    int stop_count;
    float stop_positions[kMaxTextColorStops];
    ColorRGB stop_colors[kMaxTextColorStops];
};

struct GlyphAnimationState {
    float position_offset_x;
    float position_offset_y;
    float scale_x;
    float scale_y;
    float rotation;
    float opacity;
    float glow;
    int visible;
};

struct TextGlyphTimingInfo {
    unsigned int character_index;
    unsigned int word_index;
    unsigned int line_index;
    unsigned int character_count;
    unsigned int word_count;
    unsigned int line_count;
    int whitespace;
};

// Text cue
struct TextCue {
    char     text[256];
    char     font_name[64];
    float    x, y;          // Alignment anchor [0..1] where y=0 is top
    float    size;          // Font size in pixels
    float    rotation;      // Rotation in degrees around each glyph centre
    int      alignment;     // TextAlignment; legacy/default behavior is center
    ColorRGB color;
    TextColorAnimation color_animation;
    int      effect_type;   // 0=none 1=fade_in_out 2=scroll 3=line_by_line 4=typewriter 5=sandstorm
    float    cue_start;
    float    cue_end;
    float    fade_in_start;
    float    fade_in_end;
    float    fade_out_start;
    float    fade_out_end;
    int      layer_order;
    int      blend_mode;    // 0=alpha, 1=additive, 2=multiply, 3=screen
    
    // Curve assignments (-1 = no curve)
    int      curve_x;
    int      curve_y;
    int      curve_size;
    int      curve_rotation;
    int      curve_color_r;
    int      curve_color_g;
    int      curve_color_b;

    AssetFxConfig asset_fx;

    // 0 = auto (bake static effects only), 1 = force baked sprite
    int      bake_mode;

    // Optional baked text texture (generated by editor export).
    // When present, runtime can load this image directly instead of rasterizing via GDI+.
    char     baked_asset_key[64];
    char     baked_asset_path[512];

    // Exported glyph atlas used by per-character text rendering.
    char     glyph_atlas_key[64];
    char     glyph_atlas_path[512];
    char     glyph_meta_key[64];
    char     glyph_meta_path[512];

    // Versioned, composable animation configuration. Zero keeps legacy behavior.
    TextAnimationConfig animation;
};

// Scroll text cue (dedicated style/preset-driven marquee pipeline)
struct ScrollTextCue {
    char     text[512];
    char     font_name[64];
    float    x, y;          // Anchor in normalized screen space [0..1]
    float    size;          // Font size in pixels
    float    rotation;      // Rotation in degrees around each glyph centre
    ColorRGB color;
    TextColorAnimation color_animation;

    // Timing and layering
    float    cue_start;
    float    cue_end;
    float    fade_in_start;
    float    fade_in_end;
    float    fade_out_start;
    float    fade_out_end;
    float    opacity;
    int      layer_order;
    int      blend_mode;    // 0=alpha, 1=additive, 2=multiply, 3=screen

    // Scroll controls
    int      style_id;      // Preset style selector
    int      direction;     // 0=left, 1=right, 2=up, 3=down
    int      loop_mode;     // 0=loop, 1=clamp
    float    speed;         // Units per second in normalized screen space
    float    wrap_gap;      // Gap before the next repetition
    float    spacing;       // Glyph/word spacing multiplier
    float    slant_deg;     // Italic/slant style hint
    float    wave_amp;      // Optional vertical wobble amount
    float    wave_freq;     // Wobble frequency
    float    wave_length;   // Glyphs per sinus cycle
    float    jitter_amp;    // Per-frame jitter amount
    float    jitter_freq;   // Jitter speed
    float    glow;          // Style intensity helper
    float    shadow;
    float    outline;
    float    chroma_shift;
    float    distortion;

    // Curve assignments (-1 = no curve)
    int      curve_x;
    int      curve_y;
    int      curve_speed;
    int      curve_size;
    int      curve_rotation;
    int      curve_opacity;
    int      curve_color_r;
    int      curve_color_g;
    int      curve_color_b;
    int      curve_wave_amp;
    int      curve_wave_freq;
    int      curve_wave_length;
    int      curve_jitter_amp;
    int      curve_jitter_freq;

    AssetFxConfig asset_fx;

    // 0 = auto (dynamic), 1 = force baked sprite
    int      bake_mode;

    // Optional baked scroll texture generated by editor export.
    char     baked_asset_key[64];
    char     baked_asset_path[512];

    // Exported glyph atlas used by dynamic scroll rendering.
    char     glyph_atlas_key[64];
    char     glyph_atlas_path[512];
    char     glyph_meta_key[64];
    char     glyph_meta_path[512];
};

// Music cue
struct MusicCue {
    char  asset_key[64];
    char  asset_path[512];
    float cue_start;
    float cue_end;
};

// Texture-free 5x7 text rendered directly by a tiny glyph shader.
// This cue deliberately has no font/image asset fields so packed projects can
// use text without pulling in GDI+, WIC, or texture decoding.
struct ShaderTextCue {
    char     text[512];
    float    x, y;          // Anchor in normalized screen space [0..1]
    float    size;          // Glyph height in pixels
    ColorRGB color;
    TextColorAnimation color_animation;
    float    opacity;
    int      mode;          // 0=static, 1=horizontal scroll
    int      alignment;     // 0=left, 1=center, 2=right (static mode)
    int      direction;     // 0=left, 1=right (scroll mode)
    int      loop_mode;     // 0=loop, 1=clamp
    float    speed;         // Pixels per second
    float    spacing;       // Advance multiplier
    float    cue_start;
    float    cue_end;
    float    fade_in;
    float    fade_out;
    int      layer_order;
    int      blend_mode;    // 0=alpha, 1=additive, 2=multiply, 3=screen
    int      curve_x;
    int      curve_y;
    int      curve_size;
    int      curve_color_r;
    int      curve_color_g;
    int      curve_color_b;
    int      curve_opacity;
    int      curve_speed;
    int      curve_spacing;

    AssetFxConfig asset_fx;
};

// Scene navigation metadata. These rows remain code-only in packed builds.
enum SceneWipeType {
    SceneWipeNone = 0,
    SceneWipeLeft = 1,
    SceneWipeRight = 2,
    SceneWipeUp = 3,
    SceneWipeDown = 4,
};

struct SceneNavigation {
    char name[64];
    float start_time;
    float end_time;
    int wipe_type;
    float wipe_duration;
    float wipe_color[3];
};

struct MenuItem {
    char label[64];
    int target_scene;
    int visual_type;          // 0=label button, 1=existing animated-sprite cue
    int animated_sprite_cue;  // scene-local cue index, -1 when unassigned
    float image_x;            // sprite-mode centre position [0..1]
    float image_y;
    float x;
    float y;
    float width;
    float height;
};

constexpr int kMaxMenuItems = 32;

struct SceneMenu {
    int enabled;
    int wrap;
    int mouse_enabled;
    int initial_item;
    float highlight_color[4];
    MenuItem items[kMaxMenuItems];
    int item_count;
};

// 3-D mesh cue
// mesh_type: 0=cube  1=sphere  2=plane  3=torus
// pos/rot/scale: world transform (rot in degrees, Euler XYZ)
// color: RGBA [0..1]
// mesh_size: primary size (cube edge, sphere radius, plane width, torus major_radius)
// mesh_param: secondary param (sphere segment count, plane height, torus minor_radius)
struct MeshCue {
    char  asset_key[64];
    char  asset_path[512];  // file path for mesh_type==4 (glTF/GLB); empty for procedural types
    int   mesh_type;        // 0=Cube 1=Sphere 2=Plane 3=Torus 4=External(glTF/GLB)
    float pos[3];
    float rot[3];
    float scale[3];
    float color[4];         // RGBA base color
    float mesh_size;
    float mesh_param;
    float metallic;         // PBR metallic factor [0..1] (0=dielectric, 1=metal)
    float roughness;        // PBR roughness factor [0..1] (0=glossy, 1=rough)
    float emissive_color[3]; // Emissive tint/multiplier
    float emissive_strength; // Emissive intensity multiplier
    float fov_deg;          // Per-cue camera FOV in degrees (defaults to 45)
    int   cull_mode;        // 0=off, 1=back, 2=front
    int   use_imported_light;
    int   use_imported_camera;
    int   effect_type;      // 0=none  1=fade_in_out
    float cue_start;
    float cue_end;
    float fade_in_start;
    float fade_in_end;
    float fade_out_start;
    float fade_out_end;
    int   layer_order;
    
    // Curve assignments (-1 = no curve)
    int   curve_pos_x;
    int   curve_pos_y;
    int   curve_pos_z;
    int   curve_rot_x;
    int   curve_rot_y;
    int   curve_rot_z;
    int   curve_scale_x;
    int   curve_scale_y;
    int   curve_scale_z;
    int   curve_color_r;
    int   curve_color_g;
    int   curve_color_b;
    int   curve_color_a;
    int   curve_mesh_size;
    int   curve_metallic;
    int   curve_roughness;
    int   curve_fov;
    AssetFxConfig asset_fx;
};

// Project-wide authored environment. Compact builds ignore this contract;
// high-detail builds use it and fall back deterministically when unavailable.
struct EnvironmentSettings {
    int enabled;
    char asset_key[128];
    char asset_path[512];
    float intensity;
    float rotation_degrees;
    int background_visible;
    float background_exposure;
};

void InitializeEnvironmentSettings(EnvironmentSettings* settings);

struct HdrImage {
    float* pixels;
    int width;
    int height;
};

bool DecodeRadianceHdr(const unsigned char* data, size_t size, HdrImage* image);
bool LoadRadianceHdr(const char* path, HdrImage* image);
void FreeHdrImage(HdrImage* image);

// ------------------------------------------------------------------
// Texture handles
// ------------------------------------------------------------------
struct ImageTexture {
    unsigned int texture_id;
    int          width;
    int          height;
};
typedef ImageTexture TextTexture;

struct TextGlyph {
    int   codepoint;
    float u0, v0, u1, v1;
    float width, height;
    float advance;
    float bearing_y;
};

struct TextGlyphAtlas {
    unsigned int texture_id;
    int          width;
    int          height;
    float        font_size;
    float        line_height;
    TextGlyph    glyphs[128];
};

struct TextEffectFrame {
    char  text[256];
    float offset_x;      // Normalized screen-space offset in cue space [0..1]
    float offset_y;      // Normalized screen-space offset in cue space [0..1]
    float opacity_mul;   // Additional multiplier on top of base effect opacity
};

// ------------------------------------------------------------------
// Effect helpers
// ------------------------------------------------------------------

// Returns opacity [0..1] for the given effect and timeline position.
float ComputeEffectOpacity(int   effect_type,
                           float fade_in_start,  float fade_in_end,
                           float fade_out_start, float fade_out_end,
                           float time);

// Returns the black-fade amount for a post effect. threshold and radius are
// authored as fade-in and fade-out durations for PostEffectFade.
float ComputePostFadeIntensity(float maximum_intensity, float time,
                               float start_time, float end_time,
                               float fade_in_duration, float fade_out_duration);

// Build per-frame text content and transform modifiers for advanced text effects.
// Returns false when no visible text should be drawn for this frame.
bool BuildTextEffectFrame(const TextCue* cue, float time, TextEffectFrame* out);

void InitializeTextColorAnimation(TextColorAnimation* animation);
float EvaluateTextColorAnimation(const TextColorAnimation* animation, float local_time,
                                 float spatial_position);
ColorRGB EvaluateTextAnimatedColor(const TextColorAnimation* animation,
                                   const ColorRGB& color_a, float local_time,
                                   float spatial_position);

float ApplyTextEasing(float progress, int easing);
float GetTextElementOrder(unsigned int element_index, unsigned int element_count,
                          int order, unsigned int seed);
float CalculateTextStaggeredProgress(float global_progress, float element_order,
                                     float stagger_amount);
float GetBeatDurationSeconds(float bpm);
float GetTriggerTimeSeconds(const TriggerTiming* timing, float beat);
float QuantizeTriggerBeat(float beat, float interval_beats);
float EvaluateTriggerPulse(const TriggerTrack* track, float time_seconds, float pulse_beats);
bool AddTriggerEvent(TriggerTrack* track, float beat, int value);
void InitializeTextAnimationConfig(TextAnimationConfig* config);
void InitializeShaderTextCue(ShaderTextCue* cue);
bool GetShaderTextGlyph(unsigned char character, unsigned int* rows_0_to_5,
                        unsigned int* row_6);
const char* GetShaderTextVertexSource();
const char* GetShaderTextFragmentSource();
bool ParseTextAnimationConfig(const char* serialized, TextAnimationConfig* config);
void InitializeGlyphAnimationState(GlyphAnimationState* state);
// timeline_time is relative to the cue/asset start; reveal and exit offsets use this local time.
void EvaluateTextGlyphAnimation(const TextAnimationConfig* config,
                                float timeline_time,
                                const TextGlyphTimingInfo* glyph,
                                GlyphAnimationState* state);

// ------------------------------------------------------------------
// GDI+ texture loaders  (call GdiplusStartup before using these)
// ------------------------------------------------------------------

// Load an image file and upload it to an OpenGL texture.
bool LoadImageTexture(const char* path, ImageTexture* tex);
void SetImageTextureWrap(unsigned int texture_id, int wrap_s, int wrap_t);

// Load an image from a memory buffer (for packed-asset builds).
bool LoadImageTextureFromMemory(const unsigned char* data, size_t size,
                                ImageTexture* tex);

// Load a specific animation frame from an image. Frame 0 is the first frame.
bool LoadImageTextureFrame(const char* path, int frame_index, ImageTexture* tex);
bool LoadImageTextureFrameFromMemory(const unsigned char* data, size_t size,
                                     int frame_index, ImageTexture* tex);
int GetImageFrameCount(const char* path);
int GetImageFrameCountFromMemory(const unsigned char* data, size_t size);

// Rasterise text via GDI+ and upload to an OpenGL texture.
bool RenderTextToTexture(const char* text, const char* font_name, float size,
                         float r, float g, float b, TextTexture* tex);

// Build a white-alpha atlas for printable ASCII glyphs. Color is supplied at draw time.
bool CreateTextGlyphAtlas(const char* font_name, float size, TextGlyphAtlas* atlas);

// Distance, in normalized screen coordinates, for one complete scroll cycle.
float ComputeScrollTextTravel(const TextGlyphAtlas* atlas, const char* text,
                              int direction, float size_scale, float spacing,
                              float wrap_gap, float viewport_width,
                              float viewport_height, float start_x,
                              float start_y, int loop_mode);
// Copies the authored run used by scrolling text. Looping is performed by the
// travel calculation, so the run itself must contain exactly one text copy.
void BuildScrollTextRun(const char* text, char* output, size_t output_size);
// Pixel metrics are authored against the editor's 1920x1080 canvas. Scale
// them uniformly for other framebuffers while normalized anchors remain
// unchanged.
float ComputeAuthoredViewportScale(float viewport_width, float viewport_height);
float ComputeTextViewportScale(float viewport_width, float viewport_height);
bool SaveTextGlyphAtlas(const char* font_name, float size,
                        const char* image_path, const char* metadata_path);
bool LoadTextGlyphAtlasFromMemory(const unsigned char* image_data, size_t image_size,
                                  const unsigned char* metadata_data, size_t metadata_size,
                                  TextGlyphAtlas* atlas);
void DestroyTextGlyphAtlas(TextGlyphAtlas* atlas);
const TextGlyph* FindTextGlyph(const TextGlyphAtlas* atlas, unsigned int codepoint);

// ------------------------------------------------------------------
// Cue file parsers  (parse the first matching cue from a cues.txt)
// ------------------------------------------------------------------
bool LoadImageCue(const char* cues_path, ImageCue* cue);
bool LoadAnimatedSpriteCue(const char* cues_path, AnimatedSpriteCue* cue);
bool LoadTextCue (const char* cues_path, TextCue*  cue);
bool LoadMusicCue(const char* cues_path, MusicCue* cue);
bool LoadMeshCue (const char* cues_path, MeshCue*  cue);

// Load all curves from cues.txt into the provided array (max kMaxCurves curves)
// Returns the number of curves loaded
int LoadCurves(const char* cues_path, curve::Curve* curves, int max_curves);

// ------------------------------------------------------------------
// 4×4 column-major matrix math (float[16])
// Used by both the editor 3D preview and the runtime mesh renderer.
// ------------------------------------------------------------------
void Mat4Identity    (float* m);
void Mat4Perspective (float* m, float fov_rad, float aspect, float znear, float zfar);
void Mat4PerspectiveShift(float* m, float fov_rad, float aspect, float znear,
                          float zfar, float shift_x, float shift_y);
void Mat4Orthographic(float* m, float xmag, float ymag, float znear, float zfar,
                      float shift_x, float shift_y);
void Mat4LookAt      (float* m, const float eye[3], const float center[3], const float up[3]);
void Mat4Translate   (float* m, float x, float y, float z);
void Mat4RotateEuler (float* m, float rx_deg, float ry_deg, float rz_deg);
void Mat4Scale       (float* m, float sx, float sy, float sz);
void Mat4Multiply    (float* out, const float* a, const float* b);
// Build a full model matrix: translation × rotationXYZ × scale (result into out)
void Mat4Model       (float* out, const float pos[3], const float rot_deg[3], const float scale[3]);

} // namespace runtime
} // namespace rev
