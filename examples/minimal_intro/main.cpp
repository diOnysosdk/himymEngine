#include <windows.h>
#include <gl/gl.h>

// Packed builds receive project-derived feature macros from rev_pack. Keep
// legacy generated headers and the file-based development runtime universal.
#ifdef HIMYM_PACKED_ASSETS
#include "rev_pack.h"
#include "packed_assets.h"
#endif
#ifndef HIMYM_USE_XM
#define HIMYM_USE_XM 1
#endif
#ifndef HIMYM_USE_AUDIO_FILE
#ifdef HIMYM_PACKED_ASSETS
#define HIMYM_USE_AUDIO_FILE 0
#else
#define HIMYM_USE_AUDIO_FILE 1
#endif
#endif
#ifndef HIMYM_USE_PIXEL
#define HIMYM_USE_PIXEL 1
#endif
#ifndef HIMYM_USE_PARTICLES
#define HIMYM_USE_PARTICLES 1
#endif
#ifndef HIMYM_USE_MESH
#define HIMYM_USE_MESH 1
#endif
#ifndef HIMYM_USE_GLTF
#define HIMYM_USE_GLTF 1
#endif
#ifndef HIMYM_USE_ANIMATED_SPRITE
#define HIMYM_USE_ANIMATED_SPRITE 1
#endif
#ifndef HIMYM_USE_SCROLL_TEXT
#define HIMYM_USE_SCROLL_TEXT 1
#endif
#ifndef HIMYM_USE_IMAGE
#define HIMYM_USE_IMAGE 1
#endif
#ifndef HIMYM_USE_TEXT
#define HIMYM_USE_TEXT 1
#endif
#ifndef HIMYM_USE_IMAGE_DECODER
#define HIMYM_USE_IMAGE_DECODER 1
#endif
#ifndef HIMYM_USE_SHADER_TEXT
#define HIMYM_USE_SHADER_TEXT 1
#endif
#ifndef HIMYM_PACKED_DIAGNOSTICS
#ifdef HIMYM_PACKED_ASSETS
#define HIMYM_PACKED_DIAGNOSTICS 0
#else
#define HIMYM_PACKED_DIAGNOSTICS 1
#endif
#endif

#if HIMYM_USE_IMAGE_DECODER
#include <gdiplus.h>
#endif

#include "rev_platform.h"
#include "rev_shader.h"
#define REV_MUSIC_USE_XM HIMYM_USE_XM
#define REV_MUSIC_USE_AUDIO_FILE HIMYM_USE_AUDIO_FILE
#include "rev_music_player.h"
#include "rev_runtime.h"
#if HIMYM_USE_PIXEL
#include "rev_pixel.h"
#endif
#if HIMYM_USE_PARTICLES
#include "rev_particles.h"
#endif
#if HIMYM_USE_MESH
#include "rev_mesh.h"
#include "rev_mesh_shadow.h"
#endif
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
#include "rev_gltf.h"
#endif
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#ifndef HIMYM_CRINKLER_BUILD
#include <mutex>
#endif

#include "rev_shader_presets.h"

// Pull shared types into the global scope for this file.
using rev::runtime::ColorRGB;
using rev::runtime::ImageCue;
using rev::runtime::AnimatedSpriteCue;
using rev::runtime::PixelCue;
using rev::runtime::PixelEmitterCue;
using rev::runtime::ImageTexture;
using rev::runtime::TextCue;
using rev::runtime::ScrollTextCue;
using rev::runtime::ShaderTextCue;
using rev::runtime::ShaderCue;
using rev::runtime::NoiseSettings;
using rev::runtime::NoiseTextureSettings;
using rev::runtime::TextTexture;
using rev::runtime::TextGlyphAtlas;
using rev::runtime::TextGlyph;
using rev::runtime::TextEffectFrame;
using rev::runtime::MusicCue;
using rev::runtime::ComputeEffectOpacity;
using rev::runtime::BuildTextEffectFrame;
using rev::runtime::LoadImageTexture;
using rev::runtime::LoadImageTextureFromMemory;
using rev::runtime::LoadImageTextureFrame;
using rev::runtime::LoadImageTextureFrameFromMemory;
using rev::runtime::GetImageFrameCount;
using rev::runtime::GetImageFrameCountFromMemory;
using rev::runtime::RenderTextToTexture;
using rev::runtime::CreateTextGlyphAtlas;
using rev::runtime::DestroyTextGlyphAtlas;
using rev::runtime::FindTextGlyph;
using rev::runtime::MeshCue;
using rev::runtime::LoadImageCue;
using rev::runtime::LoadAnimatedSpriteCue;
using rev::runtime::LoadTextCue;
using rev::runtime::LoadMeshCue;
#if HIMYM_USE_PIXEL
using rev::pixel::PixelAnimation;
using rev::pixel::LoadAnimation;
using rev::pixel::LoadAnimationFromMemory;
using rev::pixel::DestroyAnimation;
#endif
using rev::runtime::LoadCurves;
using rev::runtime::Mat4Perspective;
using rev::runtime::Mat4LookAt;
using rev::runtime::Mat4Model;
using rev::runtime::Mat4Multiply;

struct RuntimePostEffect {
    int type;
    bool enabled;
    int order;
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
};

struct RuntimeSceneLayerPostEffects {
    float scene_start;
    float scene_end;
    rev::runtime::LayerPostEffect effects[rev::runtime::kMaxLayerPostEffects];
    int effect_count;
    rev::runtime::AssetFxConfig asset_fx;
};

struct RuntimeSceneMenu {
    int scene_index;
    rev::runtime::SceneMenu menu;
    float sprite_animation_time[rev::runtime::kMaxMenuItems];
};

static const int kPostEffectCount = 23;
static const int kPostEffectFade = 12;

#if HIMYM_USE_IMAGE_DECODER
#pragma comment(lib, "gdiplus.lib")
#endif
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
#pragma comment(lib, "winmm.lib")
#include <mmsystem.h>
#endif

// Global debug log file
static FILE* g_logfile = nullptr;

static void ParseShaderNoiseMapPaths(const char* line, char paths[4][512]) {
    if (!line || !paths) return;
    const char* field = line;
    for (int delimiter = 0; delimiter < 63; ++delimiter) {
        field = strchr(field, '|');
        if (!field) return;
        ++field;
    }
    for (int map_index = 0; map_index < 4; ++map_index) {
        const char* end = strchr(field, '|');
        size_t length = end ? (size_t)(end - field) : strcspn(field, "\r\n");
        if (length >= 512) length = 511;
        if (length == 1 && field[0] == '-') {
            paths[map_index][0] = '\0';
        } else {
            memcpy(paths[map_index], field, length);
            paths[map_index][length] = '\0';
        }
        if (!end) break;
        field = end + 1;
    }
}
#if HIMYM_PACKED_DIAGNOSTICS
static bool g_verbose_logging = false;
static bool IsVerboseLoggingEnabled() {
    char env[16] = {};
    DWORD n = GetEnvironmentVariableA("HIMYM_VERBOSE", env, sizeof(env));
    return (n > 0 && env[0] != '0');
}
#define LOGV(...) do { if (g_verbose_logging) printf(__VA_ARGS__); } while (0)
#else
static constexpr bool g_verbose_logging = false;
#define LOGV(...) ((void)0)
#endif

// ===== WinMM audio thread for music playback =====
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
static const int kAudioSampleRate = 48000;
static const int kAudioChannels   = 2;
static const int kAudioFrames     = 2048;   // frames per waveOut buffer
static const int kAudioBufCount   = 4;      // ring-buffer depth

struct AudioState {
    std::atomic<rev::music::Player*> player;
    HWAVEOUT         wave_out;
    WAVEHDR          headers[kAudioBufCount];
    int16_t*         pcm[kAudioBufCount];
    float            fbuf[kAudioFrames * kAudioChannels];
#ifdef HIMYM_CRINKLER_BUILD
    CRITICAL_SECTION shader_audio_mutex;
#else
    std::mutex       shader_audio_mutex;
#endif
    float            shader_audio_samples[rev::runtime::kShaderAudioSampleFrames * 2];
    std::atomic<bool> stop;
};

struct ShaderAudioLock {
#ifdef HIMYM_CRINKLER_BUILD
    CRITICAL_SECTION* mutex;
    explicit ShaderAudioLock(CRITICAL_SECTION& value) : mutex(&value) {
        EnterCriticalSection(mutex);
    }
    ~ShaderAudioLock() { LeaveCriticalSection(mutex); }
#else
    std::lock_guard<std::mutex> lock;
    explicit ShaderAudioLock(std::mutex& value) : lock(value) {}
#endif
};

static AudioState* g_shader_audio_state = nullptr;

static void CaptureShaderAudioSamples(AudioState* state, const float* samples, int frame_count) {
    if (!state || !samples) return;
    const int captured_frames = frame_count < rev::runtime::kShaderAudioSampleFrames
        ? frame_count : rev::runtime::kShaderAudioSampleFrames;
    const int first_frame = frame_count - captured_frames;
    ShaderAudioLock lock(state->shader_audio_mutex);
    memset(state->shader_audio_samples, 0, sizeof(state->shader_audio_samples));
    memcpy(state->shader_audio_samples, samples + (size_t)first_frame * 2,
           (size_t)captured_frames * 2 * sizeof(float));
}

static void FillAudioBufferFromPlayer(rev::music::Player* player,
                                      float* fbuf,
                                      int16_t* pcm,
                                      int frame_count) {
    const int sample_count = frame_count * kAudioChannels;
    if (player) {
        rev::music::Update(player, fbuf, frame_count);
    } else {
        memset(fbuf, 0, sizeof(float) * sample_count);
    }

    for (int s = 0; s < sample_count; ++s) {
        float v = fbuf[s];
        if (v >  1.0f) v =  1.0f;
        if (v < -1.0f) v = -1.0f;
        pcm[s] = (int16_t)(v * 32767.0f);
    }
}

static DWORD WINAPI AudioThreadProc(LPVOID param) {
    AudioState* a = (AudioState*)param;

    for (int i = 0; i < kAudioBufCount; ++i) {
        a->pcm[i] = new int16_t[kAudioFrames * kAudioChannels];
        memset(&a->headers[i], 0, sizeof(WAVEHDR));
        a->headers[i].lpData         = (LPSTR)a->pcm[i];
        a->headers[i].dwBufferLength = kAudioFrames * kAudioChannels * (DWORD)sizeof(int16_t);
        waveOutPrepareHeader(a->wave_out, &a->headers[i], sizeof(WAVEHDR));
    }

    // Pre-fill and submit all buffers before entering the loop
    for (int i = 0; i < kAudioBufCount; ++i) {
        FillAudioBufferFromPlayer(a->player.load(std::memory_order_acquire), a->fbuf, a->pcm[i], kAudioFrames);
        CaptureShaderAudioSamples(a, a->fbuf, kAudioFrames);
        waveOutWrite(a->wave_out, &a->headers[i], sizeof(WAVEHDR));
    }

    while (!a->stop.load(std::memory_order_acquire)) {
        for (int i = 0; i < kAudioBufCount; ++i) {
            if (a->headers[i].dwFlags & WHDR_DONE) {
                a->headers[i].dwFlags &= ~WHDR_DONE;
                FillAudioBufferFromPlayer(a->player.load(std::memory_order_acquire), a->fbuf, a->pcm[i], kAudioFrames);
                CaptureShaderAudioSamples(a, a->fbuf, kAudioFrames);
                waveOutWrite(a->wave_out, &a->headers[i], sizeof(WAVEHDR));
            }
        }
        Sleep(1);
    }

    waveOutReset(a->wave_out);
    for (int i = 0; i < kAudioBufCount; ++i) {
        waveOutUnprepareHeader(a->wave_out, &a->headers[i], sizeof(WAVEHDR));
        delete[] a->pcm[i];
    }
    return 0;
}
#endif

// Define missing GL constants
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#ifndef GL_TRIANGLE_STRIP
#define GL_TRIANGLE_STRIP 0x0005
#endif
#ifndef GL_CLAMP
#define GL_CLAMP 0x2900
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_CONSTANT_ALPHA
#define GL_CONSTANT_ALPHA 0x8003
#endif
#ifndef GL_ONE_MINUS_CONSTANT_ALPHA
#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_FUNC_SUBTRACT
#define GL_FUNC_SUBTRACT 0x800A
#endif
#ifndef GL_FUNC_REVERSE_SUBTRACT
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#endif

// GL 3.3 function pointers (VAO support required for core profile)
typedef void (APIENTRY *PFNGLGENVERTEXARRAYSPROC)(GLsizei n, GLuint* arrays);
typedef void (APIENTRY *PFNGLBINDVERTEXARRAYPROC)(GLuint array);
typedef void (APIENTRY *PFNGLACTIVETEXTUREPROC)(GLenum texture);
typedef void (APIENTRY *PFNGLBLENDCOLORPROC)(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
typedef void (APIENTRY *PFNGLBLENDEQUATIONPROC)(GLenum mode);

static PFNGLGENVERTEXARRAYSPROC glGenVertexArrays = nullptr;
static PFNGLBINDVERTEXARRAYPROC glBindVertexArray = nullptr;
static PFNGLACTIVETEXTUREPROC glActiveTexture = nullptr;
static PFNGLBLENDCOLORPROC glBlendColor = nullptr;
static PFNGLBLENDEQUATIONPROC glBlendEquation_rt = nullptr;

static void ApplySpriteBlendMode(int blend_mode) {
    if (glBlendEquation_rt) glBlendEquation_rt(GL_FUNC_ADD);
    switch (blend_mode) {
        case 1: // Additive
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            break;
        case 2: // Multiply
            glBlendFunc(GL_DST_COLOR, GL_ZERO);
            break;
        case 3: // Screen
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
            break;
        case 0:
        default: // Alpha
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
    }
}

static void ApplyShaderLayerBlendMode(int blend_mode, float opacity) {
    float clamped_opacity = opacity < 0.0f ? 0.0f : (opacity > 1.0f ? 1.0f : opacity);
    if (glBlendColor) glBlendColor(0.0f, 0.0f, 0.0f, clamped_opacity);
    if (glBlendEquation_rt) glBlendEquation_rt(GL_FUNC_ADD);
    switch (blend_mode) {
        case 1: // Additive
            glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
            break;
        case 2: // Multiply
            glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
            break;
        case 3: // Screen
            glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_SRC_COLOR);
            break;
        case 4: // Subtract: destination - source
            if (glBlendEquation_rt) {
                glBlendEquation_rt(GL_FUNC_REVERSE_SUBTRACT);
                glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
            } else {
                glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
            }
            break;
        case 5: // Reverse subtract: source - destination
            if (glBlendEquation_rt) {
                glBlendEquation_rt(GL_FUNC_SUBTRACT);
                glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
            } else {
                glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
            }
            break;
        case 0:
        default: // Alpha
            // The compositor shader has already multiplied the sampled per-pixel
            // alpha by authored opacity. Use that combined alpha exactly once.
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
    }
}

static float Clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static float ComputeShaderCueEnvelope(float local_time, float cue_duration, float fade_in, float fade_out) {
    float env = 1.0f;

    if (fade_in > 0.0001f) {
        env *= Clamp01(local_time / fade_in);
    }

    if (fade_out > 0.0001f && cue_duration > 0.0001f) {
        float time_to_end = cue_duration - local_time;
        env *= Clamp01(time_to_end / fade_out);
    }

    return env;
}

// Keep standalone playback comfortably above the editor's normal authored cue
// count. The editor owns shader cues dynamically, so this is the runtime cap
// for the exported project as a whole (not a per-scene limit).
static constexpr int kMaxShaderCues = 64;

struct ShaderProgramState {
    rev::shader::Program* prog;
    bool compile_failed;
    int u_time;
    int u_resolution;
    int u_palette_low;
    int u_palette_mid;
    int u_palette_high;
    int u_speed;
    int u_intensity;
    int u_warp;
    int u_exposure_base;
    int u_fade_base;
    int u_position;
    int u_rotation;
    int u_motion;
    int u_noise_enabled;
    int u_noise_type;
    int u_noise_scale;
    int u_noise_strength;
    int u_noise_octaves;
    int u_noise_lacunarity;
    int u_noise_gain;
    int u_noise_warp;
    int u_noise_speed;
    int u_noise_seed;
    int u_noise_contrast;
    int u_noise_maps[4];
    int u_noise_map_count;
    int i_resolution;
    int i_time;
    int i_time_delta;
    int i_frame;
    int i_mouse;
    int i_channels[4];
};

static int LoadShaderPipelines(const char* path,
                               rev::runtime::ShaderPipeline* pipelines,
                               int max_pipelines) {
    if (!path || !pipelines || max_pipelines <= 0) return 0;
    for (int i = 0; i < max_pipelines; ++i) rev::runtime::InitializeShaderPipeline(&pipelines[i]);
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;
    enum Section { None, Pipelines, Passes, Channels } section = None;
    int count = 0;
    char line[1024] = {};
    while (fgets(line, sizeof(line), f)) {
        char* start = line;
        while (*start == ' ' || *start == '\t') ++start;
        if (strstr(start, "[shader_pipelines]")) { section = Pipelines; continue; }
        if (strstr(start, "[shader_pipeline_passes]")) { section = Passes; continue; }
        if (strstr(start, "[shader_pipeline_channels]")) { section = Channels; continue; }
        if (*start == '[') { section = None; continue; }
        if (*start == '#' || *start == '\r' || *start == '\n' || !*start) continue;
        if (section == Pipelines) {
            int pipeline_index = -1;
            char name[64] = {};
            if (sscanf_s(start, "%d|%63[^\r\n]", &pipeline_index, name, (unsigned)_countof(name)) == 2 &&
                pipeline_index >= 0 && pipeline_index < max_pipelines) {
                strncpy_s(pipelines[pipeline_index].name, name, _TRUNCATE);
                if (count <= pipeline_index) count = pipeline_index + 1;
            }
        } else if (section == Passes) {
            int pipeline_index = -1, pass_index = -1, enabled = 0;
            float scale = 1.0f;
            char source[512] = {};
            if (sscanf_s(start, "%d|%d|%d|%f|%511[^\r\n]", &pipeline_index, &pass_index,
                         &enabled, &scale, source, (unsigned)_countof(source)) == 5 &&
                pipeline_index >= 0 && pipeline_index < max_pipelines && pass_index >= 0 &&
                pass_index < rev::runtime::kMaxShaderPasses) {
                rev::runtime::ShaderPass& pass = pipelines[pipeline_index].passes[pass_index];
                pass.enabled = enabled != 0;
                pass.resolution_scale = scale;
                if (strcmp(source, "-") != 0) strncpy_s(pass.source_path, source, _TRUNCATE);
            }
        } else if (section == Channels) {
            int pipeline_index = -1, pass_index = -1, channel_index = -1, kind = 0;
            char asset[512] = {};
            if (sscanf_s(start, "%d|%d|%d|%d|%511[^\r\n]", &pipeline_index, &pass_index,
                         &channel_index, &kind, asset, (unsigned)_countof(asset)) == 5 &&
                pipeline_index >= 0 && pipeline_index < max_pipelines && pass_index >= 0 &&
                pass_index < rev::runtime::kMaxShaderPasses && channel_index >= 0 &&
                channel_index < rev::runtime::kMaxShaderChannels) {
                rev::runtime::ShaderChannel& channel = pipelines[pipeline_index].passes[pass_index].channels[channel_index];
                channel.kind = kind;
                if (strcmp(asset, "-") != 0) strncpy_s(channel.asset_path, asset, _TRUNCATE);
            }
        }
    }
    fclose(f);
    return count;
}

static void LoadShaderPipelineCueRefs(const char* path, ShaderCue* cues, int cue_count) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return;
    bool in_section = false;
    char line[256] = {};
    while (fgets(line, sizeof(line), f)) {
        char* start = line;
        while (*start == ' ' || *start == '\t') ++start;
        if (strstr(start, "[shader_pipeline_cues]")) { in_section = true; continue; }
        if (*start == '[' && in_section) break;
        if (!in_section || *start == '#' || *start == '\r' || *start == '\n') continue;
        int cue_index = -1, pipeline_index = -1;
        if (sscanf_s(start, "%d|%d", &cue_index, &pipeline_index) == 2 &&
            cue_index >= 0 && cue_index < cue_count)
            cues[cue_index].shader_pipeline_index = pipeline_index;
    }
    fclose(f);
}

// Music cue data structure — provided by rev_runtime (MusicCue using above)
// Image cue data structure — provided by rev_runtime (ImageCue using above)

// Image texture data — provided by rev_runtime (ImageTexture using above)

// Text cue data structure — provided by rev_runtime (TextCue using above)
// Text texture — provided by rev_runtime (TextTexture using above)

// Parse cues.txt and extract first shader cue
bool LoadShaderCue(const char* path, ShaderCue* cue) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return false;
    
    char line[1024];
    bool in_shader_cues = false;
    bool found = false;
    
    while (fgets(line, sizeof(line), f)) {
        // Trim whitespace
        char* start = line;
        while (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r') start++;
        
        if (strstr(start, "[shader_cues]")) {
            in_shader_cues = true;
            continue;
        }
        
        if (start[0] == '[' && in_shader_cues) {
            break;  // End of shader_cues section
        }
        
        if (in_shader_cues && start[0] != '#' && start[0] != '\0' && start[0] != '\n') {
            LOGV("[LoadShaderCue] Parsing line: %s\n", start);
            
            // Initialize curve fields to -1 (no curve)
            cue->curve_speed = cue->curve_intensity = cue->curve_warp = -1;
            cue->curve_exposure = cue->curve_fade = -1;
            cue->curve_palette_low_r = cue->curve_palette_low_g = cue->curve_palette_low_b = -1;
            cue->curve_palette_mid_r = cue->curve_palette_mid_g = cue->curve_palette_mid_b = -1;
            cue->curve_palette_high_r = cue->curve_palette_high_g = cue->curve_palette_high_b = -1;
            cue->curve_opacity = cue->curve_exposure_ramp = cue->curve_fade_ramp = -1;
            cue->noise.enabled = 0;
            cue->noise.type = 0;
            cue->noise.scale = 3.0f;
            cue->noise.strength = 1.0f;
            cue->noise.octaves = 4.0f;
            cue->noise.lacunarity = 2.0f;
            cue->noise.gain = 0.5f;
            cue->noise.warp = 0.0f;
            cue->noise.speed_x = 0.0f;
            cue->noise.speed_y = 0.0f;
            cue->noise.seed = 0.0f;
            cue->noise.contrast = 1.0f;
            
            int parsed = sscanf_s(start,
                "%d|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%d|%f|%d|%d|"
                "%d|%d|%d|%d|%d|%d|%d|%d|%d|"
                "%d|%d|%d|%d|%d|%d|%d|%d|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f",
                &cue->shader_scene_id,
                &cue->palette_low[0], &cue->palette_low[1], &cue->palette_low[2],
                &cue->palette_mid[0], &cue->palette_mid[1], &cue->palette_mid[2],
                &cue->palette_high[0], &cue->palette_high[1], &cue->palette_high[2],
                &cue->speed, &cue->intensity, &cue->warp,
                &cue->exposure_base, &cue->exposure_ramp,
                &cue->fade_base, &cue->fade_ramp,
                &cue->cue_start, &cue->cue_end,
                &cue->fade_in, &cue->fade_out,
                &cue->layer_role, &cue->opacity, &cue->blend_mode, &cue->layer_order,
                &cue->curve_speed, &cue->curve_intensity, &cue->curve_warp,
                &cue->curve_exposure, &cue->curve_fade,
                &cue->curve_palette_low_r, &cue->curve_palette_low_g, &cue->curve_palette_low_b,
                &cue->curve_palette_mid_r, &cue->curve_palette_mid_g, &cue->curve_palette_mid_b,
                &cue->curve_palette_high_r, &cue->curve_palette_high_g, &cue->curve_palette_high_b,
                &cue->curve_opacity, &cue->curve_exposure_ramp, &cue->curve_fade_ramp,
                &cue->position_x, &cue->position_y, &cue->position_z,
                &cue->rotation_x, &cue->rotation_y, &cue->rotation_z,
                &cue->motion_x, &cue->motion_y, &cue->motion_z,
                &cue->noise.enabled, &cue->noise.type, &cue->noise.scale,
                &cue->noise.strength, &cue->noise.octaves, &cue->noise.lacunarity,
                &cue->noise.gain, &cue->noise.warp, &cue->noise.speed_x,
                &cue->noise.speed_y, &cue->noise.seed, &cue->noise.contrast);
            ParseShaderNoiseMapPaths(start, cue->noise_textures.paths);
            
            LOGV("[LoadShaderCue] Parsed %d fields, shader_scene_id=%d\n", parsed, cue->shader_scene_id);
            
            if (parsed >= 14) {  // At least old format (14 basic fields)
                found = true;
                break;
            }
        }
    }
    
    fclose(f);
    return found;
}

static void ParseAssetFxPipe(const char* data, const char* asset_path,
                             rev::runtime::AssetFxConfig* asset_fx);

static void ParseTextColorAnimationPipe(const char* data,
                                        rev::runtime::TextColorAnimation* animation) {
    rev::runtime::InitializeTextColorAnimation(animation);
    const char* tag = data ? strstr(data, "|textcolor:") : nullptr;
    if (!tag) return;
    sscanf_s(tag + 11, "%d,%f,%f,%f,%d,%d,%d,%f,%f,%f,%f",
             &animation->enabled, &animation->color_b.r, &animation->color_b.g,
             &animation->color_b.b, &animation->waveform, &animation->time_direction,
             &animation->spatial_direction, &animation->speed, &animation->spatial_cycles,
             &animation->phase, &animation->amount);
    const char* gradient = strstr(data, "|textgradient:");
    if (!gradient) { animation->stop_count = 0; return; }
    const char* cursor = gradient + 14;
    int count = 0;
    if (sscanf_s(cursor, "%d,%d", &animation->playback_mode, &count) != 2) return;
    if (count < 2) count = 2;
    if (count > rev::runtime::kMaxTextColorStops) count = rev::runtime::kMaxTextColorStops;
    animation->stop_count = count;
    cursor = strchr(cursor, ';');
    for (int i = 0; cursor && i < count; ++i) {
        ++cursor;
        sscanf_s(cursor, "%f,%f,%f,%f", &animation->stop_positions[i],
                 &animation->stop_colors[i].r, &animation->stop_colors[i].g,
                 &animation->stop_colors[i].b);
        cursor = strchr(cursor, ';');
    }
}

// Load ALL shader cues from cues.txt (for multi-scene support)
int LoadAllShaderCues(const char* path, ShaderCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;
    
    char line[1024];
    bool in_shader_cues = false;
    int count = 0;
    
    while (fgets(line, sizeof(line), f) && count < max_cues) {
        // Trim whitespace
        char* start = line;
        while (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r') start++;
        
        if (strstr(start, "[shader_cues]")) {
            in_shader_cues = true;
            continue;
        }
        
        if (start[0] == '[' && in_shader_cues) {
            break;  // End of shader_cues section
        }
        
        if (in_shader_cues && start[0] != '#' && start[0] != '\0' && start[0] != '\n') {
            ShaderCue* cue = &cues[count];
            rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);
            
            // Initialize curve fields to -1 (no curve)
            cue->curve_speed = cue->curve_intensity = cue->curve_warp = -1;
            cue->curve_exposure = cue->curve_fade = -1;
            cue->curve_palette_low_r = cue->curve_palette_low_g = cue->curve_palette_low_b = -1;
            cue->curve_palette_mid_r = cue->curve_palette_mid_g = cue->curve_palette_mid_b = -1;
            cue->curve_palette_high_r = cue->curve_palette_high_g = cue->curve_palette_high_b = -1;
            cue->curve_opacity = cue->curve_exposure_ramp = cue->curve_fade_ramp = -1;
            cue->noise.enabled = 0;
            cue->noise.type = 0;
            cue->noise.scale = 3.0f;
            cue->noise.strength = 1.0f;
            cue->noise.octaves = 4.0f;
            cue->noise.lacunarity = 2.0f;
            cue->noise.gain = 0.5f;
            cue->noise.warp = 0.0f;
            cue->noise.speed_x = 0.0f;
            cue->noise.speed_y = 0.0f;
            cue->noise.seed = 0.0f;
            cue->noise.contrast = 1.0f;
            
            int parsed = sscanf_s(start,
                "%d|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%d|%f|%d|%d|"
                "%d|%d|%d|%d|%d|%d|%d|%d|%d|"
                "%d|%d|%d|%d|%d|%d|%d|%"
                "d|"
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|"
                "%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f",
                &cue->shader_scene_id,
                &cue->palette_low[0], &cue->palette_low[1], &cue->palette_low[2],
                &cue->palette_mid[0], &cue->palette_mid[1], &cue->palette_mid[2],
                &cue->palette_high[0], &cue->palette_high[1], &cue->palette_high[2],
                &cue->speed, &cue->intensity, &cue->warp,
                &cue->exposure_base, &cue->exposure_ramp,
                &cue->fade_base, &cue->fade_ramp,
                &cue->cue_start, &cue->cue_end,
                &cue->fade_in, &cue->fade_out,
                &cue->layer_role, &cue->opacity, &cue->blend_mode, &cue->layer_order,
                &cue->curve_speed, &cue->curve_intensity, &cue->curve_warp,
                &cue->curve_exposure, &cue->curve_fade,
                &cue->curve_palette_low_r, &cue->curve_palette_low_g, &cue->curve_palette_low_b,
                &cue->curve_palette_mid_r, &cue->curve_palette_mid_g, &cue->curve_palette_mid_b,
                &cue->curve_palette_high_r, &cue->curve_palette_high_g, &cue->curve_palette_high_b,
                &cue->curve_opacity, &cue->curve_exposure_ramp, &cue->curve_fade_ramp,
                &cue->position_x, &cue->position_y, &cue->position_z,
                &cue->rotation_x, &cue->rotation_y, &cue->rotation_z,
                &cue->motion_x, &cue->motion_y, &cue->motion_z,
                &cue->noise.enabled, &cue->noise.type, &cue->noise.scale,
                &cue->noise.strength, &cue->noise.octaves, &cue->noise.lacunarity,
                &cue->noise.gain, &cue->noise.warp, &cue->noise.speed_x,
                &cue->noise.speed_y, &cue->noise.seed, &cue->noise.contrast);
            ParseShaderNoiseMapPaths(start, cue->noise_textures.paths);
            ParseAssetFxPipe(start, nullptr, &cue->asset_fx);
            
            if (parsed >= 14) {  // At least old format (14 basic fields)
                LOGV("[LoadAllShaderCues] Loaded cue %d: shader_id=%d, time=%.1f-%.1f\n", 
                    count, cue->shader_scene_id, cue->cue_start, cue->cue_end);
                count++;
            }
        }
    }
    
    fclose(f);
    return count;
}

static void ParseAssetFxPipe(const char* data, const char* asset_path,
                             rev::runtime::AssetFxConfig* asset_fx);

// Load ALL mesh cues from cues.txt (supports multiple 3D assets)
#if HIMYM_USE_MESH
int LoadAllMeshCues(const char* path, MeshCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[8192];
    bool in_mesh_cues = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;

        if (strstr(s, "[mesh_cues]")) {
            in_mesh_cues = true;
            continue;
        }
        if (s[0] == '[' && in_mesh_cues) {
            break;
        }
        if (!in_mesh_cues || s[0] == '#' || s[0] == '\0' || s[0] == '\n') {
            continue;
        }

        MeshCue* cue = &cues[count];
        memset(cue, 0, sizeof(MeshCue));
        rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);
        cue->scale[0] = cue->scale[1] = cue->scale[2] = 1.0f;
        cue->metallic = 0.0f;
        cue->roughness = 0.5f;
        cue->curve_pos_x = cue->curve_pos_y = cue->curve_pos_z = -1;
        cue->curve_rot_x = cue->curve_rot_y = cue->curve_rot_z = -1;
        cue->curve_scale_x = cue->curve_scale_y = cue->curve_scale_z = -1;
        cue->curve_color_r = cue->curve_color_g = cue->curve_color_b = cue->curve_color_a = -1;
        cue->curve_mesh_size = cue->curve_metallic = cue->curve_roughness = cue->curve_fov = -1;
        cue->use_imported_light = 0;
        cue->use_imported_camera = 0;

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        size_t key_len = (size_t)(pipe1 - s);
        if (key_len >= sizeof(cue->asset_key)) key_len = sizeof(cue->asset_key) - 1;
        strncpy_s(cue->asset_key, s, key_len);
        cue->asset_key[key_len] = '\0';

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        size_t path_len = (size_t)(pipe2 - (pipe1 + 1));
        if (path_len >= sizeof(cue->asset_path)) path_len = sizeof(cue->asset_path) - 1;
        strncpy_s(cue->asset_path, pipe1 + 1, path_len);
        cue->asset_path[path_len] = '\0';

        cue->fov_deg = 45.0f;
        cue->cull_mode = 0;

        int n = sscanf_s(pipe2 + 1,
            "%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%d|%d|%d|%d",
            &cue->mesh_type,
            &cue->pos[0], &cue->pos[1], &cue->pos[2],
            &cue->rot[0], &cue->rot[1], &cue->rot[2],
            &cue->scale[0], &cue->scale[1], &cue->scale[2],
            &cue->color[0], &cue->color[1], &cue->color[2], &cue->color[3],
            &cue->mesh_size, &cue->mesh_param,
            &cue->cue_start, &cue->cue_end,
            &cue->layer_order, &cue->effect_type,
            &cue->fade_in_start, &cue->fade_in_end,
            &cue->fade_out_start, &cue->fade_out_end,
            &cue->metallic, &cue->roughness,
            &cue->curve_pos_x, &cue->curve_pos_y, &cue->curve_pos_z,
            &cue->curve_rot_x, &cue->curve_rot_y, &cue->curve_rot_z,
            &cue->curve_scale_x, &cue->curve_scale_y, &cue->curve_scale_z,
            &cue->curve_color_r, &cue->curve_color_g, &cue->curve_color_b, &cue->curve_color_a,
            &cue->curve_mesh_size, &cue->curve_metallic, &cue->curve_roughness,
            &cue->fov_deg, &cue->cull_mode, &cue->curve_fov,
            &cue->use_imported_light, &cue->use_imported_camera);
        ParseAssetFxPipe(pipe2 + 1, cue->asset_path, &cue->asset_fx);

        if (n >= 18) {
            LOGV("[LoadAllMeshCues] Loaded cue %d: key=%s type=%d time=%.1f-%.1f\n",
                count, cue->asset_key, cue->mesh_type, cue->cue_start, cue->cue_end);
            count++;
        }
    }

    fclose(f);
    return count;
}
#endif

static void ParseScrollGlyphAssetRefs(const char* fields, ScrollTextCue* cue)
{
    if (!fields || !cue) return;
    char copy[4096] = {};
    strncpy_s(copy, sizeof(copy), fields, _TRUNCATE);
    char* context = nullptr;
    char* token = strtok_s(copy, "|\r\n", &context);
    char* values[64] = {};
    int count = 0;
    while (token && count < (int)_countof(values)) {
        values[count++] = token;
        token = strtok_s(nullptr, "|\r\n", &context);
    }
    if (count >= 50) {
        strncpy_s(cue->glyph_atlas_key, values[46], _TRUNCATE);
        strncpy_s(cue->glyph_atlas_path, values[47], _TRUNCATE);
        strncpy_s(cue->glyph_meta_key, values[48], _TRUNCATE);
        strncpy_s(cue->glyph_meta_path, values[49], _TRUNCATE);
    }
}

static void ParseAssetFxPipe(const char* data, const char* asset_path,
                             rev::runtime::AssetFxConfig* asset_fx);

// Load ALL text cues from cues.txt
int LoadAllTextCues(const char* path, TextCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[8192];
    bool in_section = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;

        if (strstr(s, "[text_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) { break; }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        TextCue* cue = &cues[count];
        memset(cue, 0, sizeof(TextCue));
        cue->blend_mode = 0;
        cue->bake_mode = 0;
        cue->alignment = rev::runtime::TextAlignmentCenter;
        cue->curve_x = cue->curve_y = cue->curve_size = -1;
        cue->curve_color_r = cue->curve_color_g = cue->curve_color_b = -1;
        rev::runtime::InitializeTextColorAnimation(&cue->color_animation);
        rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);
        InitializeTextAnimationConfig(&cue->animation);

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';

        char decoded_text[256];
        const char* src = s;
        char* dst = decoded_text;
        while (*src && (dst - decoded_text) < 254) {
            if (src[0] == '\\' && src[1] == 'n') {
                *dst++ = '\n';
                src += 2;
            } else {
                *dst++ = *src++;
            }
        }
        *dst = '\0';
        strncpy_s(cue->text, decoded_text, _TRUNCATE);

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->font_name, pipe1 + 1, _TRUNCATE);

        int layer_order = 0;
        int blend_mode = 0;
        int curve_x = -1, curve_y = -1, curve_size = -1;
        int curve_color_r = -1, curve_color_g = -1, curve_color_b = -1;
        int curve_rotation = -1;
        float rotation = 0.0f;
        int bake_mode = 0;
        char baked_asset_key[64] = {};
        char baked_asset_path[512] = {};
        char glyph_atlas_key[64] = {};
        char glyph_atlas_path[512] = {};
        char glyph_meta_key[64] = {};
        char glyph_meta_path[512] = {};

        bool parsed_with_bake_mode = true;
        int parsed = sscanf_s(pipe2 + 1,
                 "%f|%f|%f|%f|%f|%f|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%63[^|]|%511[^|]|%63[^|]|%511[^|]|%63[^|]|%511[^|\r\n]|%f|%d",
                     &cue->x, &cue->y, &cue->size,
                     &cue->color.r, &cue->color.g, &cue->color.b,
                     &cue->effect_type,
                     &cue->cue_start, &cue->cue_end,
                     &cue->fade_in_start,  &cue->fade_in_end,
                     &cue->fade_out_start, &cue->fade_out_end,
                     &layer_order,
                     &blend_mode,
                     &curve_x, &curve_y, &curve_size,
                     &curve_color_r, &curve_color_g, &curve_color_b,
                     &bake_mode,
                     baked_asset_key, (unsigned)_countof(baked_asset_key),
                     baked_asset_path, (unsigned)_countof(baked_asset_path),
                     glyph_atlas_key, (unsigned)_countof(glyph_atlas_key),
                     glyph_atlas_path, (unsigned)_countof(glyph_atlas_path),
                     glyph_meta_key, (unsigned)_countof(glyph_meta_key),
                     glyph_meta_path, (unsigned)_countof(glyph_meta_path),
                     &rotation, &curve_rotation);
        if (parsed < 23) {
            parsed_with_bake_mode = false;
            parsed = sscanf_s(pipe2 + 1,
                 "%f|%f|%f|%f|%f|%f|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%63[^|]|%511[^|\r\n]",
                     &cue->x, &cue->y, &cue->size,
                     &cue->color.r, &cue->color.g, &cue->color.b,
                     &cue->effect_type,
                     &cue->cue_start, &cue->cue_end,
                     &cue->fade_in_start,  &cue->fade_in_end,
                     &cue->fade_out_start, &cue->fade_out_end,
                     &layer_order,
                     &curve_x, &curve_y, &curve_size,
                     &curve_color_r, &curve_color_g, &curve_color_b,
                     baked_asset_key, (unsigned)_countof(baked_asset_key),
                     baked_asset_path, (unsigned)_countof(baked_asset_path));
        }

        if (parsed >= 14) {
            cue->layer_order = layer_order;
            cue->blend_mode = (parsed_with_bake_mode && parsed >= 15) ? blend_mode : 0;
            if (parsed_with_bake_mode) {
                cue->curve_x = (parsed >= 16) ? curve_x : -1;
                cue->curve_y = (parsed >= 17) ? curve_y : -1;
                cue->curve_size = (parsed >= 18) ? curve_size : -1;
                cue->curve_color_r = (parsed >= 19) ? curve_color_r : -1;
                cue->curve_color_g = (parsed >= 20) ? curve_color_g : -1;
                cue->curve_color_b = (parsed >= 21) ? curve_color_b : -1;
            } else {
                cue->curve_x = (parsed >= 15) ? curve_x : -1;
                cue->curve_y = (parsed >= 16) ? curve_y : -1;
                cue->curve_size = (parsed >= 17) ? curve_size : -1;
                cue->curve_color_r = (parsed >= 18) ? curve_color_r : -1;
                cue->curve_color_g = (parsed >= 19) ? curve_color_g : -1;
                cue->curve_color_b = (parsed >= 20) ? curve_color_b : -1;
            }
            cue->bake_mode = (parsed_with_bake_mode && parsed >= 22) ? bake_mode : 0;
            cue->rotation = (parsed_with_bake_mode && parsed >= 29) ? rotation : 0.0f;
            cue->curve_rotation = (parsed_with_bake_mode && parsed >= 30) ? curve_rotation : -1;
            if (parsed_with_bake_mode) {
                if (parsed >= 23) strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
                if (parsed >= 24) strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
                if (parsed >= 25) strncpy_s(cue->glyph_atlas_key, glyph_atlas_key, _TRUNCATE);
                if (parsed >= 26) strncpy_s(cue->glyph_atlas_path, glyph_atlas_path, _TRUNCATE);
                if (parsed >= 27) strncpy_s(cue->glyph_meta_key, glyph_meta_key, _TRUNCATE);
                if (parsed >= 28) strncpy_s(cue->glyph_meta_path, glyph_meta_path, _TRUNCATE);
            } else {
                if (parsed >= 21) strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
                if (parsed >= 22) strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
            }

            ParseTextColorAnimationPipe(pipe2 + 1, &cue->color_animation);
            char* reveal_extension = strstr(pipe2 + 1, "|reveal:");
            if (reveal_extension) *reveal_extension = '\0';
            char* animation_payload = pipe2 + 1;
            for (int field = 0; field < 30 && animation_payload; ++field) {
                animation_payload = strchr(animation_payload, '|');
                if (animation_payload) ++animation_payload;
            }
            if (animation_payload && *animation_payload) {
                char* line_end = strpbrk(animation_payload, "\r\n");
                if (line_end) *line_end = '\0';
                char* alignment_separator = strstr(animation_payload, "|align=");
                if (alignment_separator) {
                    int alignment = rev::runtime::TextAlignmentCenter;
                    if (sscanf_s(alignment_separator + 1, "align=%d", &alignment) == 1 &&
                        alignment >= rev::runtime::TextAlignmentLeft &&
                        alignment <= rev::runtime::TextAlignmentRight) {
                        cue->alignment = alignment;
                        *alignment_separator = '\0';
                    }
                }
                ParseTextAnimationConfig(animation_payload, &cue->animation);
            }

            if (reveal_extension) {
                *reveal_extension = '|';
                ParseAssetFxPipe(reveal_extension, cue->baked_asset_path, &cue->asset_fx);
            }

            count++;
        }
    }

    fclose(f);
    return count;
}

int LoadAllShaderTextCues(const char* path, ShaderTextCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;
    char line[2048]; bool section = false; int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line; while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
        if (strstr(s, "[shader_text_cues]")) { section = true; continue; }
        if (s[0] == '[' && section) break;
        if (!section || s[0] == '#' || !s[0] || s[0] == '\r' || s[0] == '\n') continue;
        char* pipe = strchr(s, '|'); if (!pipe) continue; *pipe = 0;
        ShaderTextCue* cue = &cues[count];
        rev::runtime::InitializeShaderTextCue(cue);
        char decoded[512] = {}; const char* src = s; char* dst = decoded;
        while (*src && dst < decoded + 511) {
            if (src[0] == '\\' && src[1] == 'n') { *dst++ = '\n'; src += 2; }
            else *dst++ = *src++;
        }
        strncpy_s(cue->text, decoded, _TRUNCATE);
        int parsed = sscanf_s(pipe + 1,
            "%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d",
            &cue->x, &cue->y, &cue->size, &cue->color.r, &cue->color.g, &cue->color.b,
            &cue->opacity, &cue->mode, &cue->alignment, &cue->direction, &cue->loop_mode,
            &cue->speed, &cue->spacing, &cue->cue_start, &cue->cue_end, &cue->fade_in,
            &cue->fade_out, &cue->layer_order, &cue->blend_mode,
            &cue->curve_x, &cue->curve_y, &cue->curve_size,
            &cue->curve_color_r, &cue->curve_color_g, &cue->curve_color_b,
            &cue->curve_opacity, &cue->curve_speed, &cue->curve_spacing);
        if (parsed >= 15) {
            ParseTextColorAnimationPipe(pipe + 1, &cue->color_animation);
            ParseAssetFxPipe(pipe + 1, nullptr, &cue->asset_fx);
            ++count;
        }
    }
    fclose(f);
    return count;
}

int LoadAllScrollTextCues(const char* path, ScrollTextCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[2048];
    bool in_section = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;

        if (strstr(s, "[scroll_text_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) { break; }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        ScrollTextCue* cue = &cues[count];
        memset(cue, 0, sizeof(ScrollTextCue));
        cue->opacity = 1.0f;
        cue->size = 40.0f;
        cue->speed = 0.25f;
        cue->wrap_gap = 0.2f;
        cue->spacing = 1.0f;
        cue->wave_freq = 1.0f;
        cue->wave_length = 9.0f;
        cue->jitter_freq = 1.0f;
        cue->bake_mode = 0;
        cue->curve_x = cue->curve_y = cue->curve_speed = cue->curve_size = cue->curve_opacity = -1;
        cue->curve_color_r = cue->curve_color_g = cue->curve_color_b = -1;
        cue->curve_wave_amp = cue->curve_wave_freq = cue->curve_jitter_amp = cue->curve_jitter_freq = -1;
        cue->curve_wave_length = -1;
        rev::runtime::InitializeTextColorAnimation(&cue->color_animation);
        rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';

        char decoded_text[256];
        const char* src = s;
        char* dst = decoded_text;
        while (*src && (dst - decoded_text) < 254) {
            if (src[0] == '\\' && src[1] == 'n') {
                *dst++ = '\n';
                src += 2;
            } else {
                *dst++ = *src++;
            }
        }
        *dst = '\0';
        strncpy_s(cue->text, decoded_text, _TRUNCATE);

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->font_name, pipe1 + 1, _TRUNCATE);

        char baked_asset_key[64] = {};
        char baked_asset_path[512] = {};

        int parsed = sscanf_s(pipe2 + 1,
            "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%f|%d|%63[^|]|%511[^|\r\n]",
            &cue->x, &cue->y, &cue->size,
            &cue->color.r, &cue->color.g, &cue->color.b,
            &cue->cue_start, &cue->cue_end,
            &cue->fade_in_start, &cue->fade_in_end, &cue->fade_out_start, &cue->fade_out_end,
            &cue->layer_order, &cue->blend_mode, &cue->style_id, &cue->direction,
            &cue->speed, &cue->spacing, &cue->wave_amp, &cue->wave_freq,
            &cue->glow, &cue->opacity, &cue->wrap_gap, &cue->slant_deg,
            &cue->jitter_amp, &cue->jitter_freq, &cue->shadow, &cue->outline,
            &cue->curve_x, &cue->curve_y, &cue->curve_speed, &cue->curve_size, &cue->curve_opacity,
            &cue->curve_color_r, &cue->curve_color_g, &cue->curve_color_b,
            &cue->curve_wave_amp, &cue->curve_wave_freq, &cue->curve_jitter_amp, &cue->curve_jitter_freq,
            &cue->loop_mode, &cue->chroma_shift, &cue->distortion,
            &cue->bake_mode,
            baked_asset_key, (unsigned)_countof(baked_asset_key),
            baked_asset_path, (unsigned)_countof(baked_asset_path));

        if (parsed < 44) {
            parsed = sscanf_s(pipe2 + 1,
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%f|%d|%63[^|]|%511[^|\r\n]",
                &cue->x, &cue->y, &cue->size,
                &cue->color.r, &cue->color.g, &cue->color.b,
                &cue->cue_start, &cue->cue_end,
                &cue->fade_in_start, &cue->fade_in_end, &cue->fade_out_start, &cue->fade_out_end,
                &cue->layer_order, &cue->blend_mode, &cue->style_id, &cue->direction,
                &cue->speed, &cue->spacing, &cue->wave_amp, &cue->wave_freq,
                &cue->glow, &cue->opacity, &cue->wrap_gap, &cue->slant_deg,
                &cue->jitter_amp, &cue->jitter_freq, &cue->shadow, &cue->outline,
                &cue->curve_x, &cue->curve_y, &cue->curve_speed, &cue->curve_size, &cue->curve_opacity,
                &cue->curve_color_r, &cue->curve_color_g, &cue->curve_color_b,
                &cue->loop_mode, &cue->chroma_shift, &cue->distortion,
                &cue->bake_mode,
                baked_asset_key, (unsigned)_countof(baked_asset_key),
                baked_asset_path, (unsigned)_countof(baked_asset_path));

            if (parsed >= 40) strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
            if (parsed >= 41) strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
        }

        if (parsed < 39) {
            parsed = sscanf_s(pipe2 + 1,
                "%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%f",
                &cue->x, &cue->y, &cue->size,
                &cue->color.r, &cue->color.g, &cue->color.b,
                &cue->cue_start, &cue->cue_end,
                &cue->fade_in_start, &cue->fade_in_end, &cue->fade_out_start, &cue->fade_out_end,
                &cue->layer_order, &cue->blend_mode, &cue->style_id, &cue->direction,
                &cue->speed, &cue->spacing, &cue->wave_amp, &cue->wave_freq,
                &cue->glow, &cue->opacity, &cue->wrap_gap, &cue->slant_deg,
                &cue->jitter_amp, &cue->jitter_freq, &cue->shadow, &cue->outline,
                &cue->curve_x, &cue->curve_y, &cue->curve_speed, &cue->curve_size, &cue->curve_opacity,
                &cue->curve_color_r, &cue->curve_color_g, &cue->curve_color_b,
                &cue->loop_mode, &cue->chroma_shift, &cue->distortion);
        } else {
            if (parsed >= 40) strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
            if (parsed >= 41) strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
        }

        ParseTextColorAnimationPipe(pipe2 + 1, &cue->color_animation);
        char* text_color_extension = strstr(pipe2 + 1, "|textcolor:");
        char* reveal_extension = strstr(pipe2 + 1, "|reveal:");
        if (reveal_extension) *reveal_extension = '\0';
        if (text_color_extension) *text_color_extension = '\0';
        ParseScrollGlyphAssetRefs(pipe2 + 1, cue);
        char* last_separator = strrchr(pipe2 + 1, '|');
        if (last_separator) {
            char* curve_rotation_separator = last_separator;
            char* rotation_separator = curve_rotation_separator - 1;
            while (rotation_separator > pipe2 + 1 && *rotation_separator != '|') --rotation_separator;
            char* curve_wave_length_separator = rotation_separator - 1;
            while (curve_wave_length_separator > pipe2 + 1 && *curve_wave_length_separator != '|') --curve_wave_length_separator;
            char* wave_length_separator = curve_wave_length_separator - 1;
            while (wave_length_separator > pipe2 + 1 && *wave_length_separator != '|') --wave_length_separator;
            if (wave_length_separator > pipe2 + 1) {
                float wave_length = 0.0f;
                int curve_wave_length = -1;
                float rotation = 0.0f;
                int curve_rotation = -1;
                if (sscanf_s(wave_length_separator, "|%f", &wave_length) == 1 &&
                    sscanf_s(curve_wave_length_separator, "|%d", &curve_wave_length) == 1 &&
                    sscanf_s(rotation_separator, "|%f", &rotation) == 1 &&
                    sscanf_s(curve_rotation_separator, "|%d", &curve_rotation) == 1) {
                    cue->wave_length = wave_length;
                    cue->curve_wave_length = curve_wave_length;
                    cue->rotation = rotation;
                    cue->curve_rotation = curve_rotation;
                } else {
                    char* legacy_curve_separator = last_separator;
                    char* legacy_wave_separator = legacy_curve_separator - 1;
                    while (legacy_wave_separator > pipe2 + 1 && *legacy_wave_separator != '|') --legacy_wave_separator;
                    if (legacy_wave_separator > pipe2 + 1 &&
                        sscanf_s(legacy_wave_separator, "|%f", &wave_length) == 1 &&
                        sscanf_s(legacy_curve_separator, "|%d", &curve_wave_length) == 1) {
                        cue->wave_length = wave_length;
                        cue->curve_wave_length = curve_wave_length;
                    }
                }
            }
        }
        if (parsed >= 12) {
            if (reveal_extension) {
                *reveal_extension = '|';
                ParseAssetFxPipe(reveal_extension, cue->baked_asset_path, &cue->asset_fx);
            }
            count++;
        }
    }

    fclose(f);
    return count;
}

static void ParseLayerPostEffectsPipe(char* data, int base_field_count,
                                      rev::runtime::LayerPostEffect* effects, int* effect_count) {
    if (!data || !effects || !effect_count) return;
    char* field = data;
    for (int i = 0; i < base_field_count; ++i) {
        field = strchr(field, '|');
        if (!field) return;
        ++field;
    }
    int count = atoi(field);
    if (count < 0) count = 0;
    if (count > rev::runtime::kMaxLayerPostEffects) count = rev::runtime::kMaxLayerPostEffects;
    *effect_count = count;
    for (int i = 0; i < count; ++i) {
        field = strchr(field, '|');
        if (!field) break;
        ++field;
        rev::runtime::LayerPostEffect& effect = effects[i];
        int enabled = 0;
        effect.blend_mode = 0;
        int parsed = sscanf_s(field,
            "%d,%d,%d,%f,%f,%f,%f,%f,%f,%f,%f,%f,%d,%d,%d,%d,%d,%d,%d,%d,%d",
            &effect.type, &enabled, &effect.order,
            &effect.intensity, &effect.threshold, &effect.radius,
            &effect.color[0], &effect.color[1], &effect.color[2], &effect.color[3],
            &effect.start_time, &effect.end_time,
            &effect.curve_intensity, &effect.curve_threshold, &effect.curve_radius,
            &effect.curve_color_r, &effect.curve_color_g, &effect.curve_color_b,
            &effect.curve_color_a, &effect.curve_amount, &effect.blend_mode);
        effect.enabled = enabled != 0;
        if (parsed < 21) effect.blend_mode = 0;
        if (parsed < 20) {
            *effect_count = i;
            break;
        }
    }
}

static int LoadSceneLayerPostEffects(const char* path,
                                     RuntimeSceneLayerPostEffects* scenes,
                                     int max_scenes) {
    if (!path || !scenes || max_scenes <= 0) return 0;
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[4096];
    bool in_section = false;
    int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_scenes) {
        char* start = line;
        while (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r') ++start;
        if (strstr(start, "[scene_layer_post_effects]")) {
            in_section = true;
            continue;
        }
        if (start[0] == '[' && in_section) break;
        if (!in_section || start[0] == '#' || start[0] == '\0' || start[0] == '\n') continue;

        RuntimeSceneLayerPostEffects& scene = scenes[count];
        scene.effect_count = 0;
        rev::runtime::InitializeAssetFxConfig(&scene.asset_fx);
        if (sscanf_s(start, "%f|%f", &scene.scene_start, &scene.scene_end) == 2) {
            ParseLayerPostEffectsPipe(start, 2, scene.effects, &scene.effect_count);
            ParseAssetFxPipe(start, nullptr, &scene.asset_fx);
            ++count;
        }
    }
    fclose(f);
    return count;
}

static void ParseAssetShadersPipe(char* data, int base_field_count,
                                  rev::runtime::AssetShader* shaders, int* shader_count) {
    if (!data || !shaders || !shader_count) return;
    char* field = data;
    for (int i = 0; i < base_field_count; ++i) {
        field = strchr(field, '|');
        if (!field) return;
        ++field;
    }
    int effect_count = atoi(field);
    for (int i = 0; i < effect_count; ++i) {
        field = strchr(field, '|');
        if (!field) return;
        ++field;
    }
    field = strchr(field, '|');
    if (!field) return;
    int count = atoi(++field);
    if (count < 0) count = 0;
    if (count > rev::runtime::kMaxAssetShaders) count = rev::runtime::kMaxAssetShaders;
    *shader_count = count;
    for (int i = 0; i < count; ++i) {
        field = strchr(field, '|');
        if (!field) break;
        ++field;
        rev::runtime::AssetShader& shader = shaders[i];
        shader.curve_speed = shader.curve_intensity = shader.curve_warp = -1;
        shader.curve_exposure = shader.curve_fade = shader.curve_opacity = -1;
        shader.curve_exposure_ramp = shader.curve_fade_ramp = -1;
        shader.curve_palette_low_r = shader.curve_palette_low_g = shader.curve_palette_low_b = -1;
        shader.curve_palette_mid_r = shader.curve_palette_mid_g = shader.curve_palette_mid_b = -1;
        shader.curve_palette_high_r = shader.curve_palette_high_g = shader.curve_palette_high_b = -1;
        int enabled = 0;
        int parsed = sscanf_s(field,
            "%d,%d,%d,%d,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f"
            ",%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
            &shader.shader_id, &enabled, &shader.order, &shader.blend_mode,
            &shader.opacity, &shader.speed, &shader.intensity, &shader.warp,
            &shader.exposure_base, &shader.exposure_ramp, &shader.fade_base, &shader.fade_ramp,
            &shader.palette_low[0], &shader.palette_low[1], &shader.palette_low[2],
            &shader.palette_mid[0], &shader.palette_mid[1], &shader.palette_mid[2],
            &shader.palette_high[0], &shader.palette_high[1], &shader.palette_high[2],
            &shader.start_time, &shader.end_time,
            &shader.curve_speed, &shader.curve_intensity, &shader.curve_warp,
            &shader.curve_exposure, &shader.curve_fade, &shader.curve_opacity,
            &shader.curve_exposure_ramp, &shader.curve_fade_ramp,
            &shader.curve_palette_low_r, &shader.curve_palette_low_g, &shader.curve_palette_low_b,
            &shader.curve_palette_mid_r, &shader.curve_palette_mid_g, &shader.curve_palette_mid_b,
            &shader.curve_palette_high_r, &shader.curve_palette_high_g, &shader.curve_palette_high_b);
        shader.enabled = enabled != 0;
        if (parsed < 23) {
            *shader_count = i;
            break;
        }
    }
}

static void ParseAssetFxPipe(const char* data, const char* asset_path,
                             rev::runtime::AssetFxConfig* asset_fx) {
    if (!data || !asset_fx) return;
    rev::runtime::InitializeAssetFxConfig(asset_fx);
    rev::runtime::RevealEffect& fx = asset_fx->reveal;
    const char* reveal = strstr(data, "|reveal:");
    if (reveal) {
        int enabled = 0, invert = 0;
        sscanf_s(reveal + 8, "%d,%d,%f,%d,%f,%f,%f,%f,%d,%f,%d,%63[^|\r\n]",
            &enabled, &fx.type, &fx.progress, &invert, &fx.angle, &fx.softness,
            &fx.scale, &fx.density, &fx.seed, &fx.pixel_size, &fx.curve_progress,
            fx.mask_asset_key, (unsigned)_countof(fx.mask_asset_key));
        fx.enabled = enabled != 0; fx.invert = invert != 0;
        if (strcmp(fx.mask_asset_key, "-") == 0) fx.mask_asset_key[0] = '\0';
        if (fx.mask_asset_key[0] && asset_path) {
            strncpy_s(fx.mask_asset_path, asset_path, _TRUNCATE);
            char* slash = strrchr(fx.mask_asset_path, '/');
            char* backslash = strrchr(fx.mask_asset_path, '\\');
            if (backslash && (!slash || backslash > slash)) slash = backslash;
            if (slash) strcpy_s(slash + 1, sizeof(fx.mask_asset_path) - (size_t)(slash + 1 - fx.mask_asset_path), fx.mask_asset_key);
            else strncpy_s(fx.mask_asset_path, fx.mask_asset_key, _TRUNCATE);
        }
    }
    const char* v2 = strstr(data, "|assetfx2:");
    if (v2) {
        int glow = 0;
        sscanf_s(v2 + 10, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%d,%f,%f,%f,%f,%d,%d,%d,%d,%d",
            &fx.origin[0], &fx.origin[1], &fx.frequency, &fx.edge_width,
            &fx.edge_color[0], &fx.edge_color[1], &fx.edge_color[2], &fx.edge_color[3],
            &fx.edge_intensity, &glow, &fx.target_color[0], &fx.target_color[1],
            &fx.target_color[2], &fx.color_tolerance, &fx.direction, &fx.coordinate_space,
            &fx.rgb_channel, &fx.procedural_id, &fx.custom_glsl_id);
        fx.edge_glow = glow != 0;
    }
}

// Load ALL image cues from cues.txt
int LoadAllImageCues(const char* path, ImageCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[1024];
    bool in_section = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
        if (strstr(s, "[image_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section)  { break; }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        ImageCue* cue = &cues[count];
        memset(cue, 0, sizeof(ImageCue));
        cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_opacity = -1;
        cue->curve_rotation = -1;
        rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        strncpy_s(cue->asset_key, s, _TRUNCATE);

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->asset_path, pipe1 + 1, _TRUNCATE);

        int layer_order = 0;
        int curve_x = -1, curve_y = -1, curve_scale = -1, curve_opacity = -1;
        int curve_rotation = -1;
        int blend_mode = 0;
        int scanned = sscanf_s(pipe2 + 1,
                 "%f|%f|%f|%f|%f|%f|%d|%d|%f|%f|%f|%f|%d|%d|%d|%d|%d|%f|%d",
                     &cue->x, &cue->y, &cue->scale, &cue->opacity,
                     &cue->cue_start, &cue->cue_end,
                     &layer_order, &cue->effect_type,
                     &cue->fade_in_start, &cue->fade_in_end,
                     &cue->fade_out_start, &cue->fade_out_end,
                     &curve_x, &curve_y, &curve_scale, &curve_opacity,
                     &blend_mode, &cue->rotation, &curve_rotation);
        if (scanned >= 6) {
            cue->layer_order = layer_order;
            cue->curve_x     = (scanned >= 13) ? curve_x     : -1;
            cue->curve_y     = (scanned >= 14) ? curve_y     : -1;
            cue->curve_scale = (scanned >= 15) ? curve_scale : -1;
            cue->curve_opacity = (scanned >= 16) ? curve_opacity : -1;
            cue->blend_mode  = (scanned >= 17) ? blend_mode  : 0;
            cue->curve_rotation = (scanned >= 19) ? curve_rotation : -1;
            ParseLayerPostEffectsPipe(pipe2 + 1, scanned >= 19 ? 19 : 17,
                                      cue->post_effects, &cue->post_effect_count);
            ParseAssetShadersPipe(pipe2 + 1, scanned >= 19 ? 19 : 17,
                                  cue->shaders, &cue->shader_count);
            char* reveal = strstr(pipe2 + 1, "|reveal:");
            if (reveal) {
                int enabled = 0, invert = 0;
                sscanf_s(reveal + 8, "%d,%d,%f,%d,%f,%f,%f,%f,%d,%f,%d,%63[^|\r\n]",
                    &enabled, &cue->asset_fx.reveal.type, &cue->asset_fx.reveal.progress, &invert,
                    &cue->asset_fx.reveal.angle, &cue->asset_fx.reveal.softness, &cue->asset_fx.reveal.scale,
                    &cue->asset_fx.reveal.density, &cue->asset_fx.reveal.seed, &cue->asset_fx.reveal.pixel_size,
                    &cue->asset_fx.reveal.curve_progress, cue->asset_fx.reveal.mask_asset_key,
                    (unsigned)_countof(cue->asset_fx.reveal.mask_asset_key));
                cue->asset_fx.reveal.enabled = enabled != 0;
                cue->asset_fx.reveal.invert = invert != 0;
                if (strcmp(cue->asset_fx.reveal.mask_asset_key, "-") == 0) cue->asset_fx.reveal.mask_asset_key[0] = '\0';
                if (cue->asset_fx.reveal.mask_asset_key[0]) {
                    strncpy_s(cue->asset_fx.reveal.mask_asset_path, cue->asset_path, _TRUNCATE);
                    char* slash = strrchr(cue->asset_fx.reveal.mask_asset_path, '/');
                    char* backslash = strrchr(cue->asset_fx.reveal.mask_asset_path, '\\');
                    if (backslash && (!slash || backslash > slash)) slash = backslash;
                    if (slash) strcpy_s(slash + 1, sizeof(cue->asset_fx.reveal.mask_asset_path) - (size_t)(slash + 1 - cue->asset_fx.reveal.mask_asset_path), cue->asset_fx.reveal.mask_asset_key);
                    else strncpy_s(cue->asset_fx.reveal.mask_asset_path, cue->asset_fx.reveal.mask_asset_key, _TRUNCATE);
                }
            }
            char* asset_fx2 = strstr(pipe2 + 1, "|assetfx2:");
            if (asset_fx2) {
                int edge_glow = 0;
                sscanf_s(asset_fx2 + 10, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%d,%f,%f,%f,%f,%d,%d,%d,%d,%d",
                    &cue->asset_fx.reveal.origin[0], &cue->asset_fx.reveal.origin[1], &cue->asset_fx.reveal.frequency,
                    &cue->asset_fx.reveal.edge_width, &cue->asset_fx.reveal.edge_color[0], &cue->asset_fx.reveal.edge_color[1],
                    &cue->asset_fx.reveal.edge_color[2], &cue->asset_fx.reveal.edge_color[3], &cue->asset_fx.reveal.edge_intensity,
                    &edge_glow, &cue->asset_fx.reveal.target_color[0], &cue->asset_fx.reveal.target_color[1],
                    &cue->asset_fx.reveal.target_color[2], &cue->asset_fx.reveal.color_tolerance,
                    &cue->asset_fx.reveal.direction, &cue->asset_fx.reveal.coordinate_space, &cue->asset_fx.reveal.rgb_channel,
                    &cue->asset_fx.reveal.procedural_id, &cue->asset_fx.reveal.custom_glsl_id);
                cue->asset_fx.reveal.edge_glow = edge_glow != 0;
            }
            count++;
        }
    }

    fclose(f);
    return count;
}

int LoadAllAnimatedSpriteCues(const char* path, AnimatedSpriteCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[8192];
    bool in_section = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
        if (strstr(s, "[animated_sprite_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) { break; }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        AnimatedSpriteCue* cue = &cues[count];
        memset(cue, 0, sizeof(AnimatedSpriteCue));
        cue->fps = 12.0f;
        cue->playback_mode = 0;
        cue->start_frame = 0;
        cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_opacity = cue->curve_frame = -1;

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        strncpy_s(cue->sprite_name, s, _TRUNCATE);

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->frame_keys_csv, pipe1 + 1, _TRUNCATE);

        char* pipe3 = strchr(pipe2 + 1, '|');
        if (!pipe3) continue;
        *pipe3 = '\0';
        strncpy_s(cue->frame_paths_csv, pipe2 + 1, _TRUNCATE);

        int parsed = sscanf_s(pipe3 + 1,
            "%f|%f|%f|%f|%f|%f|%d|%d|%f|%f|%f|%f|%d|%f|%d|%d|%d|%d|%d|%d|%d|%f|%d",
            &cue->x, &cue->y, &cue->scale, &cue->opacity,
            &cue->cue_start, &cue->cue_end,
            &cue->layer_order, &cue->effect_type,
            &cue->fade_in_start, &cue->fade_in_end,
            &cue->fade_out_start, &cue->fade_out_end,
            &cue->blend_mode,
            &cue->fps,
            &cue->playback_mode,
            &cue->start_frame,
            &cue->curve_x, &cue->curve_y, &cue->curve_scale, &cue->curve_opacity, &cue->curve_frame,
            &cue->rotation, &cue->curve_rotation);
        if (parsed >= 6) {
            ParseLayerPostEffectsPipe(pipe3 + 1, parsed >= 23 ? 23 : 21,
                                      cue->post_effects, &cue->post_effect_count);
            ParseAssetShadersPipe(pipe3 + 1, parsed >= 23 ? 23 : 21,
                                  cue->shaders, &cue->shader_count);
            char first_frame_path[512] = {};
            size_t first_frame_length = strcspn(cue->frame_paths_csv, ";");
            if (first_frame_length >= sizeof(first_frame_path)) first_frame_length = sizeof(first_frame_path) - 1;
            strncpy_s(first_frame_path, cue->frame_paths_csv, first_frame_length);
            ParseAssetFxPipe(pipe3 + 1, first_frame_path, &cue->asset_fx);
            ++count;
        }
    }

    fclose(f);
    return count;
}

int LoadAllPixelCues(const char* path, PixelCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[8192];
    bool in_section = false;
    int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
        if (strstr(s, "[pixel_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) break;
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        PixelCue* cue = &cues[count];
        memset(cue, 0, sizeof(PixelCue));
        cue->fps = 12.0f;
        cue->snap_to_pixels = 1;
        cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_rotation =
            cue->curve_opacity = cue->curve_frame = cue->curve_palette_offset = -1;

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        strncpy_s(cue->asset_key, s, _TRUNCATE);
        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->asset_path, pipe1 + 1, _TRUNCATE);

        int parsed = sscanf_s(pipe2 + 1,
            "%f|%f|%f|%f|%f|%f|%f|%d|%d|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d",
            &cue->x, &cue->y, &cue->scale, &cue->rotation, &cue->opacity,
            &cue->cue_start, &cue->cue_end, &cue->layer_order, &cue->blend_mode,
            &cue->fps, &cue->playback_mode, &cue->start_frame, &cue->palette_offset,
            &cue->palette_cycle_speed, &cue->snap_to_pixels, &cue->curve_x, &cue->curve_y,
            &cue->curve_scale, &cue->curve_rotation, &cue->curve_opacity, &cue->curve_frame,
            &cue->curve_palette_offset);
        if (parsed >= 7) {
            ParseLayerPostEffectsPipe(pipe2 + 1, parsed >= 22 ? 22 : 7,
                                      cue->post_effects, &cue->post_effect_count);
            ParseAssetShadersPipe(pipe2 + 1, parsed >= 22 ? 22 : 7,
                                  cue->shaders, &cue->shader_count);
            ParseAssetFxPipe(pipe2 + 1, cue->asset_path, &cue->asset_fx);
            ++count;
        }
    }
    fclose(f);
    return count;
}

#if HIMYM_USE_PARTICLES
int LoadAllPixelEmitterCues(const char* path, PixelEmitterCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[8192];
    bool in_section = false;
    int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
        if (strncmp(s, "[pixel_emitter_cues]", 20) == 0) { in_section = true; continue; }
        if (s[0] == '[') {
            if (in_section) break;
            continue;
        }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        PixelEmitterCue* cue = &cues[count];
        memset(cue, 0, sizeof(PixelEmitterCue));
        cue->direction_y = 1.0f;
        cue->primitive_color[0] = cue->primitive_color[1] = cue->primitive_color[2] = 1.0f;
        cue->primitive_color[3] = 1.0f;
        cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_rotation = -1;
        cue->curve_opacity = cue->curve_emission_rate = -1;
        cue->curve_speed_min = cue->curve_speed_max = -1;
        cue->curve_lifetime_min = cue->curve_lifetime_max = -1;
        cue->curve_scale_min = cue->curve_scale_max = -1;
        rev::runtime::InitializeAssetFxConfig(&cue->asset_fx);
        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        strncpy_s(cue->asset_key, s, _TRUNCATE);
        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->asset_path, pipe1 + 1, _TRUNCATE);
        int parsed = sscanf_s(pipe2 + 1,
            "%d|%d|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%f|%d|%f|%d|%f|%f|%f|%f|%f|%f|%u|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%f|%f|%d|%63[^|]|%63[^|]|%f|%f|%f|%d",
            &cue->visual_source, &cue->primitive_shape, &cue->x, &cue->y,
            &cue->scale, &cue->rotation, &cue->opacity, &cue->cue_start,
            &cue->cue_end, &cue->layer_order, &cue->blend_mode, &cue->max_particles,
            &cue->emission_rate, &cue->burst_count, &cue->duration, &cue->loop,
            &cue->speed_min, &cue->speed_max, &cue->lifetime_min, &cue->lifetime_max,
            &cue->scale_min, &cue->scale_max, &cue->seed,
            &cue->primitive_color[0], &cue->primitive_color[1], &cue->primitive_color[2], &cue->primitive_color[3],
            &cue->curve_x, &cue->curve_y, &cue->curve_scale, &cue->curve_rotation,
            &cue->curve_opacity, &cue->curve_emission_rate, &cue->curve_speed_min, &cue->curve_speed_max,
            &cue->curve_lifetime_min, &cue->curve_lifetime_max, &cue->curve_scale_min, &cue->curve_scale_max,
            &cue->direction_x, &cue->direction_y, &cue->cone_angle_degrees,
            &cue->attachment_enabled,
            cue->attachment_mesh_key, (unsigned)sizeof(cue->attachment_mesh_key),
            cue->attachment_node_name, (unsigned)sizeof(cue->attachment_node_name),
            &cue->attachment_offset[0], &cue->attachment_offset[1],
            &cue->attachment_offset[2], &cue->attachment_axis);
        if (parsed >= 23) { ParseAssetFxPipe(pipe2 + 1, cue->asset_path, &cue->asset_fx); ++count; }
    }
    fclose(f);
    return count;
}

#endif

static int LoadSceneNavigation(const char* path, rev::runtime::SceneNavigation* scenes, int max_scenes) {
    FILE* f = nullptr; fopen_s(&f, path, "r"); if (!f) return 0;
    char line[2048]; bool in_section = false; int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_scenes) {
        char* s = line; while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
        if (strstr(s, "[scenes]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) break;
        if (!in_section || s[0] == '#' || !s[0]) continue;
        rev::runtime::SceneNavigation& scene = scenes[count];
        if (sscanf_s(s, "%63[^|]|%f|%f|%d|%f|%f|%f|%f", scene.name,
                     (unsigned)_countof(scene.name), &scene.start_time, &scene.end_time,
                     &scene.wipe_type, &scene.wipe_duration, &scene.wipe_color[0],
                     &scene.wipe_color[1], &scene.wipe_color[2]) == 8) ++count;
    }
    fclose(f); return count;
}

static int LoadSceneMenus(const char* path, RuntimeSceneMenu* menus, int max_menus) {
    FILE* f = nullptr; fopen_s(&f, path, "r"); if (!f) return 0;
    char line[4096]; bool in_section = false; int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_menus) {
        char* s = line; while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
        if (strstr(s, "[scene_menus]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) break;
        if (!in_section || s[0] == '#' || !s[0]) continue;
        RuntimeSceneMenu& out = menus[count]; out = {}; out.menu.enabled = 1;
        char* context = nullptr; char* field = strtok_s(s, "|\r\n", &context);
        if (!field) continue; out.scene_index = atoi(field);
        field = strtok_s(nullptr, "|\r\n", &context); if (!field) continue; out.menu.wrap = atoi(field);
        field = strtok_s(nullptr, "|\r\n", &context); if (!field) continue; out.menu.initial_item = atoi(field);
        field = strtok_s(nullptr, "|\r\n", &context); if (!field) continue;
        sscanf_s(field, "%f,%f,%f,%f,%d", &out.menu.highlight_color[0], &out.menu.highlight_color[1],
                 &out.menu.highlight_color[2], &out.menu.highlight_color[3], &out.menu.mouse_enabled);
        field = strtok_s(nullptr, "|\r\n", &context); if (!field) continue;
        int declared_count = atoi(field);
        for (int i = 0; i < declared_count && i < rev::runtime::kMaxMenuItems; ++i) {
            field = strtok_s(nullptr, "|\r\n", &context); if (!field) break;
            rev::runtime::MenuItem& item = out.menu.items[out.menu.item_count];
            item.animated_sprite_cue = -1;
            int parsed = sscanf_s(field, "%63[^,],%d,%f,%f,%f,%f,%d,%d,%f,%f", item.label,
                         (unsigned)_countof(item.label), &item.target_scene, &item.x, &item.y,
                         &item.width, &item.height, &item.visual_type, &item.animated_sprite_cue,
                         &item.image_x, &item.image_y);
            if (parsed >= 6) {
                if (parsed < 10) {
                    item.image_x = item.x + item.width * 0.5f;
                    item.image_y = item.y + item.height * 0.5f;
                }
                ++out.menu.item_count;
            }
        }
        ++count;
    }
    fclose(f); return count;
}
#if HIMYM_USE_PIXEL
static bool UploadPixelFrame(const PixelAnimation* animation, int frame_index,
                             int palette_offset, unsigned int* out_texture) {
    if (!animation || !animation->pixels || !out_texture ||
        animation->width == 0 || animation->height == 0 || animation->frame_count == 0 ||
        animation->palette_count == 0) return false;

    size_t pixel_count = static_cast<size_t>(animation->width) * animation->height;
    unsigned char* rgba = new unsigned char[pixel_count * 4];
    int palette_count = animation->palette_count;
    int frame = frame_index % animation->frame_count;
    if (frame < 0) frame += animation->frame_count;
    for (size_t i = 0; i < pixel_count; ++i) {
        int palette_index = animation->pixels[static_cast<size_t>(frame) * pixel_count + i];
        palette_index = (palette_index + palette_offset) % palette_count;
        if (palette_index < 0) palette_index += palette_count;
        const rev::pixel::PixelColor& color = animation->palette[palette_index];
        rgba[i * 4 + 0] = color.r;
        rgba[i * 4 + 1] = color.g;
        rgba[i * 4 + 2] = color.b;
        rgba[i * 4 + 3] = color.a;
    }

    glGenTextures(1, out_texture);
    glBindTexture(GL_TEXTURE_2D, *out_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, animation->width, animation->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    delete[] rgba;
    return *out_texture != 0;
}
#endif

#if HIMYM_USE_PARTICLES
static bool UploadPrimitiveEmitterTexture(const PixelEmitterCue* cue, unsigned int* out_texture) {
    if (!cue || !out_texture) return false;
    const int size = 16;
    unsigned char pixels[size * size * 4] = {};
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float nx = ((float)x + 0.5f) / size * 2.0f - 1.0f;
            float ny = ((float)y + 0.5f) / size * 2.0f - 1.0f;
            bool filled = true;
            if (cue->primitive_shape == rev::particles::PrimitiveShapeCircle) {
                filled = nx * nx + ny * ny <= 1.0f;
            } else if (cue->primitive_shape == rev::particles::PrimitiveShapeTriangle) {
                filled = ny >= -1.0f && ny <= 1.0f && fabsf(nx) <= (1.0f - ny) * 0.5f;
            } else if (cue->primitive_shape == rev::particles::PrimitiveShapeDiamond) {
                filled = fabsf(nx) + fabsf(ny) <= 1.0f;
            }
            size_t index = ((size_t)y * size + x) * 4;
            pixels[index + 0] = (unsigned char)(cue->primitive_color[0] * 255.0f);
            pixels[index + 1] = (unsigned char)(cue->primitive_color[1] * 255.0f);
            pixels[index + 2] = (unsigned char)(cue->primitive_color[2] * 255.0f);
            pixels[index + 3] = filled ? (unsigned char)(cue->primitive_color[3] * 255.0f) : 0;
        }
    }
    glGenTextures(1, out_texture);
    glBindTexture(GL_TEXTURE_2D, *out_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return *out_texture != 0;
}
#endif

struct RuntimePlaybackSettings {
    float total_duration;
    bool intro_loop;
    bool music_loop;
    bool music_persist_across_scenes;
    bool runtime_fullscreen;
    int rendering_precision;
    int final_tone_mapping;
    int runtime_window_divisor;
    char runtime_title[128];
    rev::runtime::EnvironmentSettings environment;
    rev::runtime::AudioEffects audio_effects;
};

bool LoadRuntimePlaybackSettings(const char* path, RuntimePlaybackSettings* settings) {
    if (!settings) return false;
    settings->total_duration = 0.0f;
    settings->intro_loop = false;
    settings->music_loop = false;
    settings->music_persist_across_scenes = false;
    settings->runtime_fullscreen = true;
    settings->rendering_precision = 0;
    settings->final_tone_mapping = 0;
    settings->runtime_window_divisor = 1;
    strncpy_s(settings->runtime_title, sizeof(settings->runtime_title), "HiMYM - Minimal Intro Test", _TRUNCATE);
    rev::runtime::InitializeEnvironmentSettings(&settings->environment);
    rev::runtime::InitializeAudioEffects(&settings->audio_effects);

    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return false;

    char line[512];
    bool in_metadata = false;
    bool found = false;

    while (fgets(line, sizeof(line), f)) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;

        if (strstr(s, "[metadata]")) {
            in_metadata = true;
            continue;
        }
        if (s[0] == '[' && in_metadata) {
            break;
        }
        if (!in_metadata || s[0] == '#' || s[0] == '\0' || s[0] == '\n') {
            continue;
        }

        int bool_value = 0;
        if (sscanf_s(s, "total_duration=%f", &settings->total_duration) == 1) {
            found = true;
        } else if (sscanf_s(s, "intro_loop=%d", &bool_value) == 1) {
            settings->intro_loop = (bool_value != 0);
            found = true;
        } else if (sscanf_s(s, "music_loop=%d", &bool_value) == 1) {
            settings->music_loop = (bool_value != 0);
            found = true;
        } else if (sscanf_s(s, "music_persist=%d", &bool_value) == 1) {
            settings->music_persist_across_scenes = (bool_value != 0);
            found = true;
        } else if (sscanf_s(s, "runtime_fullscreen=%d", &bool_value) == 1) {
            settings->runtime_fullscreen = (bool_value != 0);
            found = true;
        } else if (sscanf_s(s, "rendering_precision=%d", &settings->rendering_precision) == 1) {
            settings->rendering_precision = settings->rendering_precision == 1 ? 1 : 0;
            found = true;
        } else if (sscanf_s(s, "final_tone_mapping=%d", &settings->final_tone_mapping) == 1) {
            if (settings->final_tone_mapping < 0 || settings->final_tone_mapping > 2) settings->final_tone_mapping = 0;
            found = true;
        } else if (sscanf_s(s, "runtime_window_divisor=%d", &settings->runtime_window_divisor) == 1) {
            if (settings->runtime_window_divisor != 1 && settings->runtime_window_divisor != 2 &&
                settings->runtime_window_divisor != 4 && settings->runtime_window_divisor != 8) {
                settings->runtime_window_divisor = 1;
            }
        } else if (sscanf_s(s, "environment_enabled=%d", &bool_value) == 1) {
            settings->environment.enabled = bool_value != 0;
        } else if (strncmp(s, "environment_asset_key=", 22) == 0) {
            strncpy_s(settings->environment.asset_key, sizeof(settings->environment.asset_key), s + 22, _TRUNCATE);
            settings->environment.asset_key[strcspn(settings->environment.asset_key, "\r\n")] = '\0';
        } else if (strncmp(s, "environment_asset_path=", 23) == 0) {
            strncpy_s(settings->environment.asset_path, sizeof(settings->environment.asset_path), s + 23, _TRUNCATE);
            settings->environment.asset_path[strcspn(settings->environment.asset_path, "\r\n")] = '\0';
        } else if (sscanf_s(s, "environment_intensity=%f", &settings->environment.intensity) == 1) {
        } else if (sscanf_s(s, "environment_rotation=%f", &settings->environment.rotation_degrees) == 1) {
        } else if (sscanf_s(s, "environment_background_visible=%d", &bool_value) == 1) {
            settings->environment.background_visible = bool_value != 0;
        } else if (sscanf_s(s, "environment_background_exposure=%f", &settings->environment.background_exposure) == 1) {
            found = true;
        } else if (strncmp(s, "runtime_title=", 14) == 0) {
            char* title = s + 14;
            size_t title_len = strcspn(title, "\r\n");
            if (title_len >= sizeof(settings->runtime_title)) title_len = sizeof(settings->runtime_title) - 1;
            memcpy(settings->runtime_title, title, title_len);
            settings->runtime_title[title_len] = '\0';
            found = true;
        } else if (sscanf_s(s, "audio_gain_enabled=%d", &settings->audio_effects.gain_enabled) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_gain_db=%f", &settings->audio_effects.gain_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_gain_db=%d", &settings->audio_effects.curve_gain_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_compressor_enabled=%d", &settings->audio_effects.compressor_enabled) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_compressor_threshold=%f", &settings->audio_effects.compressor_threshold) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_compressor_ratio=%f", &settings->audio_effects.compressor_ratio) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_compressor_attack=%f", &settings->audio_effects.compressor_attack) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_compressor_release=%f", &settings->audio_effects.compressor_release) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_compressor_threshold=%d", &settings->audio_effects.curve_compressor_threshold) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_compressor_ratio=%d", &settings->audio_effects.curve_compressor_ratio) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_compressor_attack=%d", &settings->audio_effects.curve_compressor_attack) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_compressor_release=%d", &settings->audio_effects.curve_compressor_release) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_widener_enabled=%d", &settings->audio_effects.widener_enabled) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_widener_amount=%f", &settings->audio_effects.widener_amount) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_widener_amount=%d", &settings->audio_effects.curve_widener_amount) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_eq_enabled=%d", &settings->audio_effects.eq_enabled) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_eq_low_db=%f", &settings->audio_effects.eq_low_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_eq_mid_db=%f", &settings->audio_effects.eq_mid_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_eq_high_db=%f", &settings->audio_effects.eq_high_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_eq_low_db=%d", &settings->audio_effects.curve_eq_low_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_eq_mid_db=%d", &settings->audio_effects.curve_eq_mid_db) == 1) {
            found = true;
        } else if (sscanf_s(s, "audio_curve_eq_high_db=%d", &settings->audio_effects.curve_eq_high_db) == 1) {
            found = true;
        }
    }

    fclose(f);
    return found;
}

int LoadAllPostEffects(const char* path, RuntimePostEffect* effects, int max_effects) {
    if (!path || !effects || max_effects <= 0) return 0;
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[1024];
    bool in_section = false;
    int count = 0;
    while (fgets(line, sizeof(line), f) && count < max_effects) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;
        if (strstr(s, "[post_effects]")) {
            in_section = true;
            continue;
        }
        if (s[0] == '[' && in_section) break;
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        int scene_index = 0;
        int enabled = 1;
        RuntimePostEffect effect = {};
        float curve_amount_legacy = 0.0f;
        int parsed = sscanf_s(s, "%d|%d|%d|%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d",
            &scene_index, &effect.type, &enabled, &effect.order,
            &effect.intensity, &effect.threshold, &effect.radius,
            &effect.color[0], &effect.color[1], &effect.color[2], &effect.color[3],
            &effect.start_time, &effect.end_time, &curve_amount_legacy,
            &effect.curve_intensity, &effect.curve_threshold, &effect.curve_radius,
            &effect.curve_color_r, &effect.curve_color_g, &effect.curve_color_b,
            &effect.curve_color_a, &effect.curve_amount);
        if (parsed >= 14) {
            if (parsed < 22) {
                effect.curve_intensity = effect.curve_threshold = effect.curve_radius = -1;
                effect.curve_color_r = effect.curve_color_g = effect.curve_color_b = effect.curve_color_a = -1;
                effect.curve_amount = -1;
            }
            effect.enabled = enabled != 0;
            effect.order = scene_index * 1000 + effect.order;
            effects[count++] = effect;
        }
    }
    fclose(f);
    return count;
}

int LoadAllMusicCues(const char* path, MusicCue* cues, int max_cues) {
    FILE* f = nullptr;
    fopen_s(&f, path, "r");
    if (!f) return 0;

    char line[1024];
    bool in_section = false;
    int count = 0;

    while (fgets(line, sizeof(line), f) && count < max_cues) {
        char* s = line;
        while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') ++s;

        if (strstr(s, "[music_cues]")) {
            in_section = true;
            continue;
        }
        if (s[0] == '[' && in_section) {
            break;
        }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') {
            continue;
        }

        MusicCue* cue = &cues[count];
        memset(cue, 0, sizeof(MusicCue));

        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        size_t key_len = (size_t)(pipe1 - s);
        if (key_len >= sizeof(cue->asset_key)) key_len = sizeof(cue->asset_key) - 1;
        strncpy_s(cue->asset_key, s, key_len);
        cue->asset_key[key_len] = '\0';

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        size_t path_len = (size_t)(pipe2 - (pipe1 + 1));
        if (path_len >= sizeof(cue->asset_path)) path_len = sizeof(cue->asset_path) - 1;
        strncpy_s(cue->asset_path, pipe1 + 1, path_len);
        cue->asset_path[path_len] = '\0';

        int parsed = sscanf_s(pipe2 + 1, "%f|%f", &cue->cue_start, &cue->cue_end);
        if (parsed >= 1) {
            if (parsed < 2) cue->cue_end = -1.0f;
            ++count;
        }
    }

    fclose(f);
    return count;
}

static float ResolveCueEnd(float cue_end, float fallback_end) {
    if (cue_end < 0.0f) {
        return fallback_end;
    }
    return cue_end;
}

// LoadImageCue, LoadTextCue, LoadImageTexture,
// LoadImageTextureFromMemory, RenderTextToTexture, and ComputeEffectOpacity
// are all provided by rev_runtime (via the using declarations at the top).

// Minimal vertex shader - fullscreen quad
const char* vertex_shader = R"(
#version 330 core
out vec2 uv;
uniform float u_warp;
void main() {
    float x = -1.0 + float((gl_VertexID & 1) << 2);
    float y = -1.0 + float((gl_VertexID & 2) << 1);

    vec2 base_uv = vec2((x + 1.0) * 0.5, (y + 1.0) * 0.5);
    vec2 p = base_uv * 2.0 - 1.0;
    float r2 = dot(p, p);
    vec2 swirl = vec2(-p.y, p.x);
    float warp = clamp(u_warp, 0.0, 1.0);

    // Small common UV warp so every preset reacts to the warp parameter.
    base_uv += swirl * (0.03 * warp) * (0.2 + 0.8 * max(0.0, 1.0 - r2));
    uv = base_uv;

    gl_Position = vec4(x, y, 0.0, 1.0);
}
)";
#ifdef HIMYM_HIGH_DETAIL_RENDER
const char* environment_background_fragment_shader = R"(
#version 330 core
in vec2 uv;
out vec4 fragColor;
uniform sampler2D u_environment_map;
uniform float u_environment_rotation;
uniform float u_environment_exposure;
void main() {
    vec2 environment_uv=vec2(fract(uv.x+u_environment_rotation/6.28318530718),clamp(uv.y,0.0,1.0));
    vec3 color=texture(u_environment_map,environment_uv).rgb*u_environment_exposure;
    fragColor=vec4(pow(max(color,vec3(0.0)),vec3(1.0/2.2)),1.0);
}
)";
#endif
// Sprite vertex shader - textured quad with position/scale
const char* sprite_vertex_shader = R"(
#version 330 core
out vec2 uv;
out vec2 local_uv;
uniform vec2 u_position;  // -1 to 1
uniform vec2 u_size;      // width, height in normalized coords
uniform float u_rotation; // degrees around the sprite centre
uniform float u_flip_v;
uniform vec4 u_uv_rect;   // atlas rectangle, or full texture for sprites
void main() {
    float x = -1.0 + float((gl_VertexID & 1) << 1);
    float y = -1.0 + float((gl_VertexID >> 1) << 1);
    float base_v = (y + 1.0) * 0.5;
    local_uv = vec2((x + 1.0) * 0.5, mix(base_v, 1.0 - base_v, u_flip_v));
    uv = mix(u_uv_rect.xy, u_uv_rect.zw, local_uv);
    float angle = radians(u_rotation);
    float c = cos(angle);
    float s = sin(angle);
    vec2 rotated = vec2(x * c - y * s, x * s + y * c);
    gl_Position = vec4(u_position + rotated * u_size, 0.0, 1.0);
}
)";

struct SpriteUniformCache {
    rev::shader::Program* program = nullptr;
    int position = -1;
    int size = -1;
    int texture = -1;
    int opacity = -1;
    int color = -1;
    int uv_rect = -1;
    int rotation = -1;
    int reveal_enabled = -1, reveal_type = -1, reveal_progress = -1, reveal_invert = -1;
    int reveal_angle = -1, reveal_softness = -1, reveal_scale = -1, reveal_density = -1;
    int reveal_seed = -1, reveal_pixel_size = -1, reveal_mask = -1;
    int reveal_origin = -1, reveal_frequency = -1, reveal_edge_width = -1;
    int reveal_edge_color = -1, reveal_edge_intensity = -1, reveal_target_color = -1;
    int reveal_color_tolerance = -1, reveal_rgb_channel = -1;
};

static bool IsSpriteVisible(float center_x, float center_y, float width, float height)
{
    return !(center_x + width * 0.5f < -1.0f || center_x - width * 0.5f > 1.0f ||
             center_y + height * 0.5f < -1.0f || center_y - height * 0.5f > 1.0f);
}

static SpriteUniformCache GetSpriteUniformCache(rev::shader::Program* program)
{
    static SpriteUniformCache cache;
    if (cache.program != program) {
        cache.program = program;
        cache.position = rev::shader::GetUniformLocation(program, "u_position");
        cache.size = rev::shader::GetUniformLocation(program, "u_size");
        cache.texture = rev::shader::GetUniformLocation(program, "u_texture");
        cache.opacity = rev::shader::GetUniformLocation(program, "u_opacity");
        cache.color = rev::shader::GetUniformLocation(program, "u_color_tint");
        cache.uv_rect = rev::shader::GetUniformLocation(program, "u_uv_rect");
        cache.rotation = rev::shader::GetUniformLocation(program, "u_rotation");
        cache.reveal_enabled = rev::shader::GetUniformLocation(program, "u_reveal_enabled");
        cache.reveal_type = rev::shader::GetUniformLocation(program, "u_reveal_type");
        cache.reveal_progress = rev::shader::GetUniformLocation(program, "u_reveal_progress");
        cache.reveal_invert = rev::shader::GetUniformLocation(program, "u_reveal_invert");
        cache.reveal_angle = rev::shader::GetUniformLocation(program, "u_reveal_angle");
        cache.reveal_softness = rev::shader::GetUniformLocation(program, "u_reveal_softness");
        cache.reveal_scale = rev::shader::GetUniformLocation(program, "u_reveal_scale");
        cache.reveal_density = rev::shader::GetUniformLocation(program, "u_reveal_density");
        cache.reveal_seed = rev::shader::GetUniformLocation(program, "u_reveal_seed");
        cache.reveal_pixel_size = rev::shader::GetUniformLocation(program, "u_reveal_pixel_size");
        cache.reveal_mask = rev::shader::GetUniformLocation(program, "u_reveal_mask");
        cache.reveal_origin = rev::shader::GetUniformLocation(program, "u_reveal_origin");
        cache.reveal_frequency = rev::shader::GetUniformLocation(program, "u_reveal_frequency");
        cache.reveal_edge_width = rev::shader::GetUniformLocation(program, "u_reveal_edge_width");
        cache.reveal_edge_color = rev::shader::GetUniformLocation(program, "u_reveal_edge_color");
        cache.reveal_edge_intensity = rev::shader::GetUniformLocation(program, "u_reveal_edge_intensity");
        cache.reveal_target_color = rev::shader::GetUniformLocation(program, "u_reveal_target_color");
        cache.reveal_color_tolerance = rev::shader::GetUniformLocation(program, "u_reveal_color_tolerance");
        cache.reveal_rgb_channel = rev::shader::GetUniformLocation(program, "u_reveal_rgb_channel");
    }
    return cache;
}

static void ApplySpriteAssetFx(rev::shader::Program* program,
                               const rev::runtime::AssetFxConfig& asset_fx,
                               const rev::curve::Curve* curves, int curve_count,
                               float cue_time, unsigned int mask_texture = 0)
{
    if (!program) return;
    const SpriteUniformCache u = GetSpriteUniformCache(program);
    const rev::runtime::RevealEffect& reveal = asset_fx.reveal;
    float progress = reveal.progress;
    if (reveal.curve_progress >= 0 && reveal.curve_progress < curve_count && curves) {
        const rev::curve::Curve& curve = curves[reveal.curve_progress];
        progress = rev::curve::Evaluate(curve, curve.duration > 0.0f ? cue_time / curve.duration : 0.0f);
    }
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    rev::shader::SetInt(program, u.reveal_enabled, reveal.enabled ? 1 : 0);
    if (!reveal.enabled) return;
    rev::shader::SetInt(program, u.reveal_type, reveal.type);
    rev::shader::SetFloat(program, u.reveal_progress, progress);
    rev::shader::SetInt(program, u.reveal_invert, reveal.invert ? 1 : 0);
    rev::shader::SetFloat(program, u.reveal_angle, reveal.angle);
    rev::shader::SetFloat(program, u.reveal_softness, reveal.softness);
    rev::shader::SetFloat(program, u.reveal_scale, reveal.scale);
    rev::shader::SetFloat(program, u.reveal_density, reveal.density);
    rev::shader::SetFloat(program, u.reveal_seed, (float)reveal.seed);
    rev::shader::SetFloat(program, u.reveal_pixel_size, reveal.pixel_size);
    rev::shader::SetVec2(program, u.reveal_origin, reveal.origin[0], reveal.origin[1]);
    rev::shader::SetFloat(program, u.reveal_frequency, reveal.frequency);
    rev::shader::SetFloat(program, u.reveal_edge_width, reveal.edge_width);
    rev::shader::SetVec4(program, u.reveal_edge_color, reveal.edge_color[0], reveal.edge_color[1], reveal.edge_color[2], reveal.edge_color[3]);
    rev::shader::SetFloat(program, u.reveal_edge_intensity, reveal.edge_intensity * (reveal.edge_glow ? 1.5f : 1.0f));
    rev::shader::SetVec3(program, u.reveal_target_color, reveal.target_color[0], reveal.target_color[1], reveal.target_color[2]);
    rev::shader::SetFloat(program, u.reveal_color_tolerance, reveal.color_tolerance);
    rev::shader::SetInt(program, u.reveal_rgb_channel, reveal.rgb_channel);
    if (glActiveTexture && mask_texture != 0) {
        glActiveTexture(0x84C1u); glBindTexture(GL_TEXTURE_2D, mask_texture);
        rev::shader::SetInt(program, u.reveal_mask, 1);
        glActiveTexture(GL_TEXTURE0);
    }
}

static bool DrawGlyphRun(rev::shader::Program* program, const TextGlyphAtlas* atlas,
                         const char* text, float x, float y, float size_scale,
                         float spacing, float opacity, float r, float g, float b,
                         float viewport_width, float viewport_height,
                         float wave_amp, float wave_freq, float wave_length,
                         float jitter_amp, float jitter_freq, float time, float rotation,
                         bool horizontal_scroll, int alignment,
                         const rev::runtime::TextAnimationConfig* animation = nullptr,
                         float animation_time = 0.0f,
                         const rev::runtime::TextColorAnimation* color_animation = nullptr) {
    if (!program || !atlas || atlas->texture_id == 0 || !text) return false;
    const SpriteUniformCache uniforms = GetSpriteUniformCache(program);
    int u_pos = uniforms.position;
    int u_sz = uniforms.size;
    int u_tex = uniforms.texture;
    int u_opa = uniforms.opacity;
    int u_col = uniforms.color;
    int u_vertical_color = rev::shader::GetUniformLocation(program, "u_text_color_vertical");
    int u_color_samples[9] = {};
    for (int i = 0; i < 9; ++i) {
        char name[40] = {};
        sprintf_s(name, "u_text_color_samples[%d]", i);
        u_color_samples[i] = rev::shader::GetUniformLocation(program, name);
    }
    int u_uv = uniforms.uv_rect;
    int u_rot = uniforms.rotation;
    int u_flip_v = rev::shader::GetUniformLocation(program, "u_flip_v");
    if (u_tex >= 0) rev::shader::SetInt(program, u_tex, 0);
    if (u_opa >= 0) rev::shader::SetFloat(program, u_opa, opacity);
    if (u_col >= 0) rev::shader::SetVec3(program, u_col, r, g, b);
    if (u_vertical_color >= 0) rev::shader::SetInt(program, u_vertical_color, 0);
    if (u_rot >= 0) rev::shader::SetFloat(program, u_rot, rotation);
    if (u_flip_v >= 0) rev::shader::SetFloat(program, u_flip_v, 1.0f);
    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas->texture_id);

    if (spacing < 0.01f) spacing = 0.01f;
    auto MeasureLineWidth = [&](const unsigned char* line_start) {
        float width = 0.0f;
        for (const unsigned char* p = line_start; *p && *p != '\n'; ++p) {
            const TextGlyph* glyph = FindTextGlyph(atlas, *p);
            if (glyph) width += glyph->advance * spacing * size_scale;
        }
        return width;
    };
    auto GetLineStartX = [&](const unsigned char* line_start) {
        float factor = alignment == rev::runtime::TextAlignmentLeft ? 0.0f :
                       alignment == rev::runtime::TextAlignmentRight ? 2.0f : 1.0f;
        return x - factor * MeasureLineWidth(line_start) / viewport_width;
    };
    const unsigned char* line_start = (const unsigned char*)text;
    float cursor_x = GetLineStartX(line_start);
    float cursor_y = y;
    bool drew_glyph = false;
    int glyph_index = 0;
    unsigned int character_count = 0;
    unsigned int word_count = 0;
    unsigned int line_count = 1;
    bool in_word = false;
    for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
        if (*p == '\n') {
            ++line_count;
            in_word = false;
        } else {
            ++character_count;
            if (*p != ' ' && *p != '\t' && *p != '\r') {
                if (!in_word) ++word_count;
                in_word = true;
            } else {
                in_word = false;
            }
        }
    }
    unsigned int word_index = 0;
    unsigned int line_index = 0;
    unsigned int character_index = 0;
    in_word = false;
    for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
        if (*p == '\n') {
            line_start = p + 1;
            cursor_x = GetLineStartX(line_start);
            cursor_y += (atlas->line_height * size_scale / viewport_height) * 2.0f;
            ++line_index;
            in_word = false;
            continue;
        }
        const TextGlyph* glyph = FindTextGlyph(atlas, *p);
        bool whitespace = (*p == ' ' || *p == '\t' || *p == '\r');
        unsigned int current_character_index = character_index++;
        if (!whitespace && !in_word) ++word_index;
        in_word = !whitespace;
        if (!glyph) continue;
        float w = glyph->width * size_scale / viewport_width * 2.0f;
        float h = glyph->height * size_scale / viewport_height * 2.0f;
        float safe_wave_length = wave_length < 2.0f ? 2.0f : wave_length;
        float phase = time * wave_freq * 6.2831853f + (float)glyph_index * 6.2831853f / safe_wave_length;
        float jitter_phase = time * jitter_freq * 6.2831853f + (float)glyph_index * 1.19f;
        float wave = sinf(phase) * wave_amp;
        float jitter_x = sinf(jitter_phase * 1.7f) * jitter_amp;
        float jitter_y = cosf(jitter_phase * 1.3f) * jitter_amp;
        float glyph_x = cursor_x + (glyph->width * 0.5f * size_scale / viewport_width * 2.0f);
        float glyph_y = cursor_y;
        if (horizontal_scroll) {
            glyph_x += jitter_x;
            glyph_y += wave + jitter_y;
        } else {
            glyph_x += wave + jitter_x;
            glyph_y += jitter_y;
        }
        rev::runtime::GlyphAnimationState animation_state = {};
        if (animation && animation->version > 0) {
            rev::runtime::TextGlyphTimingInfo timing = {};
            timing.character_index = current_character_index;
            timing.word_index = word_index > 0 ? word_index - 1 : 0;
            timing.line_index = line_index;
            timing.character_count = character_count;
            timing.word_count = word_count;
            timing.line_count = line_count;
            timing.whitespace = whitespace ? 1 : 0;
            rev::runtime::EvaluateTextGlyphAnimation(animation, animation_time, &timing, &animation_state);
            if (!animation_state.visible) {
                cursor_x += glyph->advance * spacing * size_scale / viewport_width * 2.0f;
                ++glyph_index;
                continue;
            }
            glyph_x += animation_state.position_offset_x;
            glyph_y += animation_state.position_offset_y;
            w *= animation_state.scale_x;
            h *= animation_state.scale_y;
            if (u_opa >= 0) rev::shader::SetFloat(program, u_opa, opacity * animation_state.opacity);
            if (u_rot >= 0) rev::shader::SetFloat(program, u_rot, rotation + animation_state.rotation);
        } else {
            if (u_opa >= 0) rev::shader::SetFloat(program, u_opa, opacity);
            if (u_rot >= 0) rev::shader::SetFloat(program, u_rot, rotation);
        }
        const bool outside_x = (glyph_x + w * 0.5f < 0.0f) || (glyph_x - w * 0.5f > 1.0f);
        const bool outside_y = (glyph_y + h * 0.5f < 0.0f) || (glyph_y - h * 0.5f > 1.0f);
        if (outside_x || outside_y) {
            cursor_x += glyph->advance * spacing * size_scale / viewport_width * 2.0f;
            ++glyph_index;
            continue;
        }
        if (color_animation && color_animation->enabled && u_col >= 0) {
            float spatial_position = character_count > 1 ?
                (float)current_character_index / (float)(character_count - 1) : 0.0f;
            const rev::runtime::ColorRGB base = {r, g, b};
            const bool vertical_color = color_animation->spatial_direction >= 2;
            if (vertical_color) spatial_position = (float)line_index / (float)line_count;
            const rev::runtime::ColorRGB animated = rev::runtime::EvaluateTextAnimatedColor(
                color_animation, base, animation_time, spatial_position);
            rev::shader::SetVec3(program, u_col, animated.r, animated.g, animated.b);
            if (vertical_color) {
                for (int i = 0; i < 9; ++i) {
                    const float line_position = ((float)line_index + (float)i / 8.0f) /
                                                (float)line_count;
                    const rev::runtime::ColorRGB sample = rev::runtime::EvaluateTextAnimatedColor(
                        color_animation, base, animation_time, line_position);
                    if (u_color_samples[i] >= 0)
                        rev::shader::SetVec3(program, u_color_samples[i], sample.r, sample.g, sample.b);
                }
            }
            if (u_vertical_color >= 0)
                rev::shader::SetInt(program, u_vertical_color, vertical_color ? 1 : 0);
        }
        if (u_pos >= 0) rev::shader::SetVec2(program, u_pos, glyph_x * 2.0f - 1.0f, -((glyph_y * 2.0f) - 1.0f));
        if (u_sz >= 0) rev::shader::SetVec2(program, u_sz, w, h);
        if (u_uv >= 0) rev::shader::SetVec4(program, u_uv, glyph->u0, glyph->v0, glyph->u1, glyph->v1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        cursor_x += glyph->advance * spacing * size_scale / viewport_width * 2.0f;
        ++glyph_index;
        drew_glyph = true;
    }
    if (u_vertical_color >= 0) rev::shader::SetInt(program, u_vertical_color, 0);
    return drew_glyph;
}

static void DrawShaderText(rev::shader::Program* program, const ShaderTextCue& cue,
                           float time, float viewport_width, float viewport_height,
                           const rev::curve::Curve* curves, int curve_count) {
    if (!program || !cue.text[0] || viewport_width <= 0.0f || viewport_height <= 0.0f) return;
    const float local = time - cue.cue_start;
    auto Evaluate = [&](int curve_index, float fallback) {
        if (!curves || curve_index < 0 || curve_index >= curve_count || local < 0.0f) return fallback;
        const rev::curve::Curve& curve = curves[curve_index];
        return curve.duration > 0.0f ? rev::curve::Evaluate(curve, local / curve.duration) : fallback;
    };
    const float x = Evaluate(cue.curve_x, cue.x);
    const float y = Evaluate(cue.curve_y, cue.y);
    const float size = Evaluate(cue.curve_size, cue.size);
    const float speed = Evaluate(cue.curve_speed, cue.speed);
    const float spacing = Evaluate(cue.curve_spacing, cue.spacing);
    const float color_r = Evaluate(cue.curve_color_r, cue.color.r);
    const float color_g = Evaluate(cue.curve_color_g, cue.color.g);
    const float color_b = Evaluate(cue.curve_color_b, cue.color.b);
    float alpha = Evaluate(cue.curve_opacity, cue.opacity);
    if (cue.fade_in > 0.0f && local < cue.fade_in) alpha *= local / cue.fade_in;
    const float remaining = cue.cue_end - time;
    if (cue.fade_out > 0.0f && remaining < cue.fade_out) alpha *= remaining / cue.fade_out;
    if (alpha <= 0.0f) return;
    const size_t length = strlen(cue.text);
    const float viewport_scale = rev::runtime::ComputeTextViewportScale(viewport_width, viewport_height);
    const float glyph_height = size * viewport_scale;
    const float glyph_width = glyph_height * (5.0f / 7.0f);
    const float advance = glyph_height * (6.0f / 7.0f) * (spacing > 0.01f ? spacing : 0.01f);
    const float text_width = length ? advance * (float)length - (advance - glyph_width) : 0.0f;
    float cursor = x * viewport_width;
    if (cue.mode == 0) {
        if (cue.alignment == 1) cursor -= text_width * 0.5f;
        else if (cue.alignment == 2) cursor -= text_width;
    } else {
        const float travel = viewport_width + text_width;
        float moved = local * speed * viewport_scale;
        if (cue.loop_mode == 0 && travel > 0.0f) moved = fmodf(moved, travel);
        else if (moved > travel) moved = travel;
        cursor = cue.direction == 1 ? -text_width + moved : viewport_width - moved;
    }
    rev::shader::Use(program);
    const int u_position = rev::shader::GetUniformLocation(program, "u_position");
    const int u_size = rev::shader::GetUniformLocation(program, "u_size");
    const int u_color = rev::shader::GetUniformLocation(program, "u_color");
    rev::shader::SetVec2(program, u_size, glyph_width / viewport_width, glyph_height / viewport_height);
    rev::shader::SetVec4(program, u_color, color_r, color_g, color_b, alpha);
    int row_locations[7];
    for (int row = 0; row < 7; ++row) {
        char name[16]; sprintf_s(name, "u_rows[%d]", row);
        row_locations[row] = rev::shader::GetUniformLocation(program, name);
    }
    for (size_t i = 0; i < length; ++i, cursor += advance) {
        if (cue.text[i] == '\n') continue;
        const float center = cursor + glyph_width * 0.5f;
        if (center + glyph_width * 0.5f < 0.0f || center - glyph_width * 0.5f > viewport_width) continue;
        if (cue.color_animation.enabled) {
            const float spatial_position = length > 1 ? (float)i / (float)(length - 1) : 0.0f;
            const rev::runtime::ColorRGB base = {color_r, color_g, color_b};
            const rev::runtime::ColorRGB animated = rev::runtime::EvaluateTextAnimatedColor(
                &cue.color_animation, base, local, spatial_position);
            rev::shader::SetVec4(program, u_color, animated.r, animated.g, animated.b, alpha);
        }
        unsigned int packed = 0, last = 0;
        rev::runtime::GetShaderTextGlyph((unsigned char)cue.text[i], &packed, &last);
        for (int row = 0; row < 6; ++row)
            rev::shader::SetFloat(program, row_locations[row], (float)((packed >> (row * 5)) & 31u));
        rev::shader::SetFloat(program, row_locations[6], (float)(last & 31u));
        rev::shader::SetVec2(program, u_position, center / viewport_width * 2.0f - 1.0f,
                            1.0f - y * 2.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

// Sprite fragment shader - textured with opacity
const char* sprite_fragment_shader = R"(
#version 330 core
in vec2 uv;
in vec2 local_uv;
out vec4 fragColor;
uniform sampler2D u_texture;
uniform float u_opacity;
uniform vec3 u_color_tint;
uniform vec3 u_text_color_samples[9];
uniform int u_text_color_vertical;
uniform int u_reveal_enabled;
uniform int u_reveal_type;
uniform float u_reveal_progress;
uniform int u_reveal_invert;
uniform float u_reveal_angle;
uniform float u_reveal_softness;
uniform float u_reveal_scale;
uniform float u_reveal_density;
uniform float u_reveal_seed;
uniform float u_reveal_pixel_size;
uniform vec2 u_reveal_origin;
uniform float u_reveal_frequency;
uniform float u_reveal_edge_width;
uniform vec4 u_reveal_edge_color;
uniform float u_reveal_edge_intensity;
uniform vec3 u_reveal_target_color;
uniform float u_reveal_color_tolerance;
uniform int u_reveal_rgb_channel;
uniform sampler2D u_reveal_mask;
float revealHash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7)) + u_reveal_seed * 17.0) * 43758.5453);
}
float revealThreshold(vec2 p, vec4 source) {
    float a = radians(u_reveal_angle);
    vec2 q = p - 0.5;
    vec2 r = vec2(q.x * cos(a) - q.y * sin(a), q.x * sin(a) + q.y * cos(a)) + 0.5;
    if (u_reveal_type == 1) return clamp(r.x, 0.0, 1.0);
    if (u_reveal_type == 2) return floor(clamp(r.y, 0.0, 0.999999) * max(u_reveal_density, 1.0)) / max(u_reveal_density - 1.0, 1.0);
    if (u_reveal_type == 3) return revealHash(floor(p * max(u_reveal_density, 1.0)));
    if (u_reveal_type == 4) return dot(source.rgb, vec3(0.2126, 0.7152, 0.0722));
    if (u_reveal_type == 5) return revealHash(floor(p * max(u_reveal_scale, 1.0)));
    if (u_reveal_type == 6) return texture(u_reveal_mask, p).r;
    if (u_reveal_type == 7) return fract(r.x * max(u_reveal_density, 1.0));
    if (u_reveal_type == 8) return clamp(length(p - u_reveal_origin) * 1.41421356, 0.0, 1.0);
    if (u_reveal_type == 9) return fract(atan(p.y-u_reveal_origin.y, p.x-u_reveal_origin.x)/6.2831853 + 1.0);
    if (u_reveal_type == 10) { vec2 cell=floor(p*max(u_reveal_density,1.0)); return revealHash(cell); }
    if (u_reveal_type == 11) { vec2 cell=floor(p*max(u_reveal_density,2.0)); return mod(cell.x+cell.y,2.0); }
    if (u_reveal_type == 12) return revealHash(floor(p*max(u_reveal_scale,1.0)));
    float hi=max(source.r,max(source.g,source.b)), lo=min(source.r,min(source.g,source.b));
    float chroma=hi-lo; float hue=0.0;
    if (chroma>0.00001) { if (hi==source.r) hue=mod((source.g-source.b)/chroma,6.0); else if (hi==source.g) hue=(source.b-source.r)/chroma+2.0; else hue=(source.r-source.g)/chroma+4.0; hue=fract(hue/6.0); }
    if (u_reveal_type == 13) return hue;
    if (u_reveal_type == 14) return hi<=0.00001 ? 0.0 : chroma/hi;
    if (u_reveal_type == 15) return u_reveal_rgb_channel==0 ? source.r : (u_reveal_rgb_channel==1 ? source.g : source.b);
    if (u_reveal_type == 16) return clamp(length(source.rgb-u_reveal_target_color)/max(u_reveal_color_tolerance,0.0001),0.0,1.0);
    if (u_reveal_type == 17) return source.a;
    if (u_reveal_type == 18 || u_reveal_type == 20 || u_reveal_type == 21 || u_reveal_type == 27 || u_reveal_type == 28) {
        vec2 n=p*max(u_reveal_frequency,1.0); float f=0.0;
        f+=revealHash(floor(n))*.5333; n=n*2.03+17.1; f+=revealHash(floor(n))*.2667;
        n=n*2.01+11.7; f+=revealHash(floor(n))*.1333; n=n*2.04+7.3; f+=revealHash(floor(n))*.0667;
        return u_reveal_type==20 ? smoothstep(0.2,0.8,f) : f;
    }
    if (u_reveal_type == 19) { vec2 g=fract(p*max(u_reveal_scale,1.0)); vec2 c=floor(p*max(u_reveal_scale,1.0)); float d=1.0; d=min(d,length(g-vec2(revealHash(c),revealHash(c+9.1)))); d=min(d,length(g-vec2(revealHash(c+vec2(1,0)),revealHash(c+vec2(1,9.1))))); d=min(d,length(g-vec2(revealHash(c+vec2(0,1)),revealHash(c+vec2(0,10.1))))); return clamp(d*1.5,0.0,1.0); }
    if (u_reveal_type == 22) return clamp(r.x + sin(r.y*max(u_reveal_frequency,1.0)*6.2831853)*0.15,0.0,1.0);
    if (u_reveal_type == 23) { vec2 d=p-u_reveal_origin; return fract(length(d)*max(u_reveal_frequency,1.0)+atan(d.y,d.x)/6.2831853); }
    if (u_reveal_type == 24) return fract(length(p-u_reveal_origin)*max(u_reveal_frequency,1.0));
    if (u_reveal_type == 25) { float band=floor(p.y*max(u_reveal_density,1.0)); return revealHash(vec2(floor((p.x+revealHash(vec2(band))*0.2)*max(u_reveal_scale,1.0)),band)); }
    if (u_reveal_type == 26) { vec2 q=mod(floor(p*vec2(1920.0,1080.0)),4.0); return (mod(q.x+q.y*2.0,4.0)+mod(q.y+q.x*2.0,4.0)*4.0)/15.0; }
    return 0.0;
}
void main() {
    vec4 texColor = texture(u_texture, uv);
    float visibility = 1.0;
    float threshold = 0.0;
    if (u_reveal_enabled != 0) {
        threshold = revealThreshold(uv, texColor);
        float progress = u_reveal_invert != 0 ? 1.0 - u_reveal_progress : u_reveal_progress;
        if (progress <= 0.0) visibility = 0.0;
        else if (progress >= 1.0) visibility = 1.0;
        else visibility = 1.0 - smoothstep(progress - max(u_reveal_softness, 0.00001), progress + max(u_reveal_softness, 0.00001), threshold);
    }
    float edge=(u_reveal_enabled!=0 && u_reveal_progress>0.0 && u_reveal_progress<1.0 && u_reveal_edge_width>0.0) ? 1.0-smoothstep(u_reveal_edge_width,u_reveal_edge_width+max(u_reveal_softness,0.00001),abs(threshold-(u_reveal_invert!=0?1.0-u_reveal_progress:u_reveal_progress))) : 0.0;
    float sample_position = clamp(local_uv.y, 0.0, 1.0) * 8.0;
    int sample_index = min(int(sample_position), 7);
    vec3 text_tint = u_text_color_vertical != 0
        ? mix(u_text_color_samples[sample_index], u_text_color_samples[sample_index + 1],
              sample_position - float(sample_index))
        : u_color_tint;
    vec3 rgb=mix(texColor.rgb*text_tint,u_reveal_edge_color.rgb,clamp(edge*u_reveal_edge_intensity,0.0,1.0));
    fragColor=vec4(rgb,texColor.a*u_opacity*max(visibility,edge*u_reveal_edge_color.a));
}
)";

const char* presentation_fragment_shader = R"(
#version 330 core
in vec2 uv;
out vec4 fragColor;
uniform sampler2D u_scene;
uniform int u_tone_mapping;
vec3 Aces(vec3 color) {
    return clamp((color * (2.51 * color + 0.03)) /
                 (color * (2.43 * color + 0.59) + 0.14), 0.0, 1.0);
}
void main() {
    vec4 scene = texture(u_scene, uv);
    vec3 color = max(scene.rgb, vec3(0.0));
    if (u_tone_mapping == 1) color = color / (color + vec3(1.0));
    else if (u_tone_mapping == 2) color = Aces(color);
    fragColor = vec4(color, scene.a);
}
)";
// Mesh (3D Phong) shaders
#if HIMYM_USE_MESH
const char* mesh_vertex_shader_src = R"(
#version 330 core
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_tangent;
out vec3 v_frag_pos;
out vec3 v_normal;
out vec2 v_uv;
out vec3 v_noise_pos;
out vec4 v_light_space_pos;
out vec3 v_tangent;
out float v_tangent_sign;
uniform mat4 u_model;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform mat4 u_light_matrix;
void main() {
    vec4 world_pos = u_model * vec4(a_pos, 1.0);
    v_frag_pos = world_pos.xyz;
    v_normal   = mat3(transpose(inverse(u_model))) * a_normal;
    v_tangent  = mat3(u_model) * a_tangent.xyz;
    v_tangent_sign = a_tangent.w * (determinant(mat3(u_model)) < 0.0 ? -1.0 : 1.0);
    v_uv       = a_uv;
    v_noise_pos = a_pos;
    v_light_space_pos = u_light_matrix * world_pos;
    gl_Position = u_projection * u_view * world_pos;
}
)";

#ifdef HIMYM_HIGH_DETAIL_RENDER
#define HIMYM_MESH_DETAIL_GLSL "#define HIMYM_HIGH_DETAIL_RENDER 1\n"
#else
#define HIMYM_MESH_DETAIL_GLSL ""
#endif
const char* mesh_fragment_shader_src =
"#version 330 core\n" HIMYM_MESH_DETAIL_GLSL R"(
in vec3 v_frag_pos;
in vec3 v_normal;
in vec2 v_uv;
in vec3 v_noise_pos;
in vec4 v_light_space_pos;
in vec3 v_tangent;
in float v_tangent_sign;
out vec4 fragColor;
uniform vec3  u_light_pos;
uniform vec3  u_light_direction;
uniform int   u_light_directional;
uniform vec3 u_light_color;
uniform float u_light_intensity;
uniform int u_light_type;
uniform float u_light_range;
uniform float u_spot_inner;
uniform float u_spot_outer;
uniform sampler2D u_shadow_map;
uniform int u_shadow_enabled;
uniform vec3  u_view_pos;
uniform vec4  u_color;
uniform float u_metallic;
uniform float u_roughness;
uniform vec3  u_emissive_color;
uniform float u_emissive_strength;
uniform sampler2D u_base_color_texture;
uniform int u_has_texture;
uniform sampler2D u_normal_texture;
uniform sampler2D u_metallic_roughness_texture;
uniform sampler2D u_emissive_texture;
uniform sampler2D u_occlusion_texture;
uniform int u_has_normal_texture;
uniform int u_has_metallic_roughness_texture;
uniform int u_has_emissive_texture;
uniform int u_has_occlusion_texture;
uniform float u_occlusion_strength;
uniform float u_normal_scale;
uniform float u_base_color_alpha;
uniform int u_alpha_mode;
uniform float u_alpha_cutoff;
uniform int u_noise_target;
uniform float u_noise_scale;
uniform float u_noise_detail;
uniform float u_noise_roughness;
uniform float u_noise_distortion;
uniform float u_noise_strength;
uniform sampler2D u_environment_map;
uniform int u_environment_enabled;
uniform float u_environment_intensity;
uniform float u_environment_rotation;
uniform float u_environment_max_lod;
vec3 sample_environment(vec3 direction) {
    direction = normalize(direction);
    float longitude = atan(direction.z, direction.x) + u_environment_rotation;
    vec2 uv = vec2(fract(longitude / 6.28318530718 + 0.5), acos(clamp(direction.y,-1.0,1.0)) / 3.14159265359);
    return texture(u_environment_map, uv).rgb * u_environment_intensity;
}
vec3 sample_environment_lod(vec3 direction,float lod) {
    direction=normalize(direction);
    float longitude=atan(direction.z,direction.x)+u_environment_rotation;
    vec2 uv=vec2(fract(longitude/6.28318530718+0.5),acos(clamp(direction.y,-1.0,1.0))/3.14159265359);
    return textureLod(u_environment_map,uv,clamp(lod,0.0,u_environment_max_lod)).rgb*u_environment_intensity;
}
vec3 environment_brdf(vec3 specular_color,float roughness,float no_v) {
    vec4 c0=vec4(-1.0,-0.0275,-0.572,0.022);
    vec4 c1=vec4(1.0,0.0425,1.04,-0.04);
    vec4 r=roughness*c0+c1;
    float a004=min(r.x*r.x,exp2(-9.28*no_v))*r.x+r.y;
    vec2 ab=vec2(-1.04,1.04)*a004+r.zw;
    return specular_color*ab.x+ab.y;
}
float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float value_noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash31(i), hash31(i + vec3(1,0,0)), f.x),
                   mix(hash31(i + vec3(0,1,0)), hash31(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash31(i + vec3(0,0,1)), hash31(i + vec3(1,0,1)), f.x),
                   mix(hash31(i + vec3(0,1,1)), hash31(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float material_noise(vec3 p) {
    p *= u_noise_scale;
    p += value_noise(p) * u_noise_distortion;
    float sum = 0.0, amp = 1.0, norm = 0.0;
    for (int octave = 0; octave < 4; ++octave) {
        if (float(octave) >= u_noise_detail) break;
        sum += value_noise(p) * amp; norm += amp;
        p *= 2.0; amp *= u_noise_roughness;
    }
    return norm > 0.0 ? sum / norm : 0.0;
}
float shadow_visibility(vec3 normal, vec3 light_dir) {
    if (u_shadow_enabled == 0) return 1.0;
    vec3 p = v_light_space_pos.xyz / v_light_space_pos.w;
    p = p * 0.5 + 0.5;
    if (p.z < 0.0 || p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return 1.0;
    float bias = max(0.0015 * (1.0 - dot(normal, light_dir)), 0.0003);
    vec2 texel = 1.0 / vec2(textureSize(u_shadow_map, 0));
    float visible = 0.0;
#ifdef HIMYM_HIGH_DETAIL_RENDER
    for (int x=-2;x<=2;++x) for(int y=-2;y<=2;++y)
        visible += p.z - bias <= texture(u_shadow_map, p.xy + vec2(x,y)*texel).r ? 1.0 : 0.0;
    return visible / 25.0;
#else
    for (int x=-1;x<=1;++x) for(int y=-1;y<=1;++y)
        visible += p.z - bias <= texture(u_shadow_map, p.xy + vec2(x,y)*texel).r ? 1.0 : 0.0;
    return visible / 9.0;
#endif
}
void main() {
    vec3  base = u_color.rgb;
    float alpha = u_color.a;
    if (u_has_texture != 0) {
        vec4 tex_color = texture(u_base_color_texture, v_uv);
        base *= pow(tex_color.rgb,vec3(2.2));
        alpha *= tex_color.a;
    }
    if (u_alpha_mode != 0) alpha *= u_base_color_alpha;
    float noise_value = u_noise_target != 0 ? material_noise(v_noise_pos) : 0.0;
    if (u_noise_target == 1) base *= mix(1.0, noise_value, u_noise_strength);
    float material_roughness = u_noise_target == 2
        ? mix(u_roughness, noise_value, u_noise_strength) : u_roughness;
    float material_metallic = u_metallic;
    if (u_has_metallic_roughness_texture != 0) {
        vec4 mr = texture(u_metallic_roughness_texture, v_uv);
        material_roughness *= mr.g;
        material_metallic *= mr.b;
    }
    if (u_alpha_mode == 1 && alpha < u_alpha_cutoff) discard;
    vec3 norm = normalize(v_normal);
    if (u_has_normal_texture != 0) {
        vec3 tangent = normalize(v_tangent - norm * dot(norm, v_tangent));
        vec3 bitangent = normalize(cross(norm, tangent)) * v_tangent_sign;
        vec3 map_normal = texture(u_normal_texture, v_uv).xyz * 2.0 - 1.0;
        map_normal.xy *= u_normal_scale;
        norm = normalize(mat3(tangent, bitangent, norm) * map_normal);
    }
    vec3  ldir     = u_light_directional != 0 ? normalize(-u_light_direction) : normalize(u_light_pos - v_frag_pos);
    float light_weight=u_light_type==1 ? u_light_intensity : log2(1.0+max(u_light_intensity,0.0));
    if(u_light_type!=1){float d=length(u_light_pos-v_frag_pos);light_weight/=max(d*d,1.0);if(u_light_range>0.0){float r=clamp(1.0-d/u_light_range,0.0,1.0);light_weight*=r*r;}if(u_light_type==3){float cone=dot(normalize(v_frag_pos-u_light_pos),normalize(u_light_direction));light_weight*=smoothstep(cos(u_spot_outer),cos(u_spot_inner),cone);}}
    vec3  vdir     = normalize(u_view_pos  - v_frag_pos);
    vec3  hdir     = normalize(ldir + vdir);
    float ndotl=max(dot(norm,ldir),0.0), ndotv=max(dot(norm,vdir),0.0);
    float ndoth=max(dot(norm,hdir),0.0), vdoth=max(dot(vdir,hdir),0.0);
    float a=max(material_roughness*material_roughness,0.0025), a2=a*a;
    float denominator=ndoth*ndoth*(a2-1.0)+1.0;
    float distribution=a2/max(3.14159265*denominator*denominator,0.0001);
    float k=(material_roughness+1.0); k=k*k*0.125;
    float geometry=ndotv/(ndotv*(1.0-k)+k)*ndotl/(ndotl*(1.0-k)+k);
    vec3 f0=mix(vec3(0.04),base,material_metallic);
    vec3 fresnel=f0+(1.0-f0)*pow(1.0-vdoth,5.0);
    vec3 spec=distribution*geometry*fresnel/max(4.0*ndotv*ndotl,0.0001);
    vec3 diffuse=(1.0-fresnel)*(1.0-material_metallic)*base/3.14159265;
    vec3  emissive    = u_emissive_color * u_emissive_strength;
    if (u_has_emissive_texture != 0) emissive *= pow(texture(u_emissive_texture,v_uv).rgb,vec3(2.2));
    if (u_noise_target == 3) emissive *= mix(1.0, noise_value, u_noise_strength);
    float visibility  = shadow_visibility(norm, ldir);
    float occlusion = u_has_occlusion_texture != 0
        ? mix(1.0, texture(u_occlusion_texture, v_uv).r, u_occlusion_strength) : 1.0;
#ifdef HIMYM_HIGH_DETAIL_RENDER
    float sky_weight = norm.y * 0.5 + 0.5;
    vec3 environment_diffuse = mix(vec3(0.025,0.020,0.018), vec3(0.22,0.30,0.42), sky_weight);
    vec3 reflected = reflect(-vdir, norm);
    float reflection_sky = reflected.y * 0.5 + 0.5;
    vec3 environment_specular = mix(vec3(0.035,0.028,0.024), vec3(0.30,0.40,0.58), reflection_sky);
    if (u_environment_enabled != 0) {
        environment_diffuse = sample_environment_lod(norm,u_environment_max_lod);
        environment_specular = sample_environment_lod(reflected,material_roughness*u_environment_max_lod);
    }
    vec3 environment_fresnel = f0 + (max(vec3(1.0-material_roughness),f0)-f0)*pow(1.0-ndotv,5.0);
    vec3 environment_specular_brdf=environment_brdf(environment_fresnel,material_roughness,ndotv);
    vec3 environment = ((1.0-environment_fresnel)*(1.0-material_metallic)*base*environment_diffuse
        + environment_specular_brdf*environment_specular)*occlusion;
    vec3 result = environment+(diffuse+spec)*ndotl*visibility*u_light_color*light_weight+emissive;
#else
    vec3 result = base*0.15*occlusion+(diffuse+spec)*ndotl*visibility*u_light_color*light_weight+emissive;
#endif
    fragColor = vec4(pow(max(result,vec3(0.0)),vec3(1.0/2.2)),alpha);
}
)";
#undef HIMYM_MESH_DETAIL_GLSL

static uint32_t LoadGltfMaterialTexture(const char* path, bool, void*) {
    rev::runtime::ImageTexture texture{};
    return rev::runtime::LoadImageTexture(path, &texture) ? texture.texture_id : 0;
}

static void SetMeshNoiseUniforms(rev::shader::Program* program,
                                 const rev::mesh::MaterialSlot* slot) {
    const int target = slot ? slot->noise_target : 0;
    int loc = rev::shader::GetUniformLocation(program, "u_noise_target");
    if (loc >= 0) rev::shader::SetInt(program, loc, target);
    if (!slot || target == 0) return;
    loc = rev::shader::GetUniformLocation(program, "u_noise_scale");
    if (loc >= 0) rev::shader::SetFloat(program, loc, slot->noise_scale);
    loc = rev::shader::GetUniformLocation(program, "u_noise_detail");
    if (loc >= 0) rev::shader::SetFloat(program, loc, slot->noise_detail);
    loc = rev::shader::GetUniformLocation(program, "u_noise_roughness");
    if (loc >= 0) rev::shader::SetFloat(program, loc, slot->noise_roughness);
    loc = rev::shader::GetUniformLocation(program, "u_noise_distortion");
    if (loc >= 0) rev::shader::SetFloat(program, loc, slot->noise_distortion);
    loc = rev::shader::GetUniformLocation(program, "u_noise_strength");
    if (loc >= 0) rev::shader::SetFloat(program, loc, slot->noise_strength);
}

static void SetMeshPbrSlot(rev::shader::Program* program,
                           const rev::mesh::MaterialSlot& slot) {
    auto set_int = [program](const char* name, int value) {
        int location = rev::shader::GetUniformLocation(program, name);
        if (location >= 0) rev::shader::SetInt(program, location, value);
    };
    auto set_float = [program](const char* name, float value) {
        int location = rev::shader::GetUniformLocation(program, name);
        if (location >= 0) rev::shader::SetFloat(program, location, value);
    };
    set_float("u_metallic", slot.metallic);
    set_float("u_roughness", slot.roughness);
    set_float("u_normal_scale", slot.normal_scale);
    set_float("u_base_color_alpha", slot.base_color_alpha);
    set_float("u_occlusion_strength", slot.occlusion_strength);
    set_int("u_alpha_mode", slot.alpha_mode);
    set_float("u_alpha_cutoff", slot.alpha_cutoff);
    const uint32_t textures[4] = {slot.normal_texture, slot.metallic_roughness_texture,
                                  slot.emissive_texture, slot.occlusion_texture};
    const char* samplers[4] = {"u_normal_texture", "u_metallic_roughness_texture",
                               "u_emissive_texture", "u_occlusion_texture"};
    const char* flags[4] = {"u_has_normal_texture", "u_has_metallic_roughness_texture",
                            "u_has_emissive_texture", "u_has_occlusion_texture"};
    for (int index = 0; index < 4; ++index) {
        set_int(flags[index], textures[index] ? 1 : 0);
        if (textures[index] && glActiveTexture) {
            glActiveTexture(0x84C1u + (unsigned int)index);
            glBindTexture(0x0DE1, textures[index]);
            set_int(samplers[index], index + 1);
        }
    }
    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
}

static void BuildMeshProjection(float out[16], const rev::mesh::Mesh* mesh,
                                bool use_imported_camera, float fallback_fov_deg,
                                float viewport_aspect) {
    if (!use_imported_camera || !mesh || !mesh->has_imported_camera) {
        Mat4Perspective(out, fallback_fov_deg * 3.14159265f / 180.0f,
                        viewport_aspect, 0.1f, 100.0f);
        return;
    }
    float znear = mesh->imported_camera_znear > 0.0001f
        ? mesh->imported_camera_znear : 0.0001f;
    if (mesh->imported_camera_type == 1) {
        rev::runtime::Mat4Orthographic(out,
            mesh->imported_camera_xmag, mesh->imported_camera_ymag,
            znear, mesh->imported_camera_zfar,
            mesh->imported_camera_shift_x, mesh->imported_camera_shift_y);
        return;
    }
    float aspect = mesh->imported_camera_aspect_ratio > 0.0f
        ? mesh->imported_camera_aspect_ratio : viewport_aspect;
    rev::runtime::Mat4PerspectiveShift(out,
        mesh->imported_camera_fov_deg * 3.14159265f / 180.0f,
        aspect, znear, mesh->imported_camera_zfar,
        mesh->imported_camera_shift_x, mesh->imported_camera_shift_y);
}

static void TransformPoint3(const float matrix[16], const float point[3], float out[3]) {
    out[0] = matrix[0] * point[0] + matrix[4] * point[1] + matrix[8]  * point[2] + matrix[12];
    out[1] = matrix[1] * point[0] + matrix[5] * point[1] + matrix[9]  * point[2] + matrix[13];
    out[2] = matrix[2] * point[0] + matrix[6] * point[1] + matrix[10] * point[2] + matrix[14];
}

static bool ProjectToEmitterSpace(const float view[16], const float projection[16],
                                  const float world[3], float* out_x, float* out_y) {
    float view_point[4] = {
        view[0] * world[0] + view[4] * world[1] + view[8]  * world[2] + view[12],
        view[1] * world[0] + view[5] * world[1] + view[9]  * world[2] + view[13],
        view[2] * world[0] + view[6] * world[1] + view[10] * world[2] + view[14],
        view[3] * world[0] + view[7] * world[1] + view[11] * world[2] + view[15]
    };
    float clip[4] = {
        projection[0] * view_point[0] + projection[4] * view_point[1] +
            projection[8] * view_point[2] + projection[12] * view_point[3],
        projection[1] * view_point[0] + projection[5] * view_point[1] +
            projection[9] * view_point[2] + projection[13] * view_point[3],
        projection[2] * view_point[0] + projection[6] * view_point[1] +
            projection[10] * view_point[2] + projection[14] * view_point[3],
        projection[3] * view_point[0] + projection[7] * view_point[1] +
            projection[11] * view_point[2] + projection[15] * view_point[3]
    };
    if (clip[3] <= 0.00001f) return false;
    *out_x = clip[0] / clip[3] * 0.5f + 0.5f;
    *out_y = 0.5f - clip[1] / clip[3] * 0.5f;
    return true;
}

static void AttachmentAxisVector(int axis, float out[3]) {
    out[0] = out[1] = out[2] = 0.0f;
    switch (axis) {
        case 1: out[0] = -1.0f; break;
        case 2: out[1] =  1.0f; break;
        case 3: out[1] = -1.0f; break;
        case 4: out[2] =  1.0f; break;
        case 5: out[2] = -1.0f; break;
        default: out[0] = 1.0f; break;
    }
}
#endif

// Fragment shaders - synchronized with rev_editor shader_presets.cpp
static const char* GetRuntimeShaderSourceById(int shader_id) {
#if defined(HIMYM_PACKED_ASSETS) && defined(HIMYM_PACKED_SHADER_FORMAT_VERSION)
    for (int i = 0; i < kPackedShaderSourceCount; ++i) {
        if (kPackedShaderSources[i].id == shader_id) return kPackedShaderSources[i].source;
    }
    return nullptr;
#else
    return rev::editor::GetShaderSourceById(shader_id);
#endif
}

static int GetRuntimeShaderCount() {
#if defined(HIMYM_PACKED_ASSETS) && defined(HIMYM_PACKED_SHADER_FORMAT_VERSION)
    return 64;
#else
    return rev::editor::g_shader_preset_count;
#endif
}

static const char* GetRuntimePostEffectFragmentSource() {
#if defined(HIMYM_PACKED_ASSETS) && defined(HIMYM_PACKED_SHADER_FORMAT_VERSION) && HIMYM_PACKED_SHADER_FORMAT_VERSION >= 2
    return kPackedPostEffectFragmentSource;
#else
    return rev::editor::GetPostEffectFragmentSource();
#endif
}

static bool RuntimeFileExists(const char* path) {
    if (!path || !path[0]) return false;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool RuntimeDirContainsFile(const char* dir, const char* rel_file) {
    if (!dir || !dir[0] || !rel_file || !rel_file[0]) return false;
    char full_path[MAX_PATH] = {};
    snprintf(full_path, sizeof(full_path), "%s\\%s", dir, rel_file);
    return RuntimeFileExists(full_path);
}

static bool RuntimeIsAbsolutePath(const char* path) {
    if (!path || !path[0]) return false;
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':' && (path[2] == '\\' || path[2] == '/')) {
        return true;
    }
    if ((path[0] == '\\' && path[1] == '\\') || path[0] == '/') return true;
    return false;
}

static void RuntimeNormalizeSlashes(char* path) {
    if (!path) return;
    for (char* p = path; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
}

static void RuntimeGetDirectoryOfPath(const char* path, char* out_dir, size_t out_dir_size) {
    if (!out_dir || out_dir_size == 0) return;
    out_dir[0] = '\0';
    if (!path || !path[0]) return;
    strncpy_s(out_dir, out_dir_size, path, _TRUNCATE);
    char* p = strrchr(out_dir, '\\');
    if (!p) p = strrchr(out_dir, '/');
    if (p) *p = '\0';
}

static void RuntimeGetLeafName(const char* path, char* out_name, size_t out_name_size) {
    if (!out_name || out_name_size == 0) return;
    out_name[0] = '\0';
    if (!path || !path[0]) return;

    const char* leaf = strrchr(path, '\\');
    if (!leaf) leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    strncpy_s(out_name, out_name_size, leaf, _TRUNCATE);
}

static bool ResolveRuntimeAssetPath(const char* declared_path,
                                    const char* cues_path,
                                    char* out_path,
                                    size_t out_path_size) {
    if (!out_path || out_path_size == 0) return false;
    out_path[0] = '\0';
    if (!declared_path || !declared_path[0]) return false;

    char declared_norm[512] = {};
    strncpy_s(declared_norm, sizeof(declared_norm), declared_path, _TRUNCATE);
    RuntimeNormalizeSlashes(declared_norm);

    if (RuntimeFileExists(declared_norm)) {
        strncpy_s(out_path, out_path_size, declared_norm, _TRUNCATE);
        return true;
    }

    bool is_abs = RuntimeIsAbsolutePath(declared_norm);
    bool has_sep = strchr(declared_norm, '\\') != nullptr;

    char cues_abs[MAX_PATH] = {};
    char cues_dir[MAX_PATH] = {};
    if (cues_path && cues_path[0]) {
        if (GetFullPathNameA(cues_path, (DWORD)sizeof(cues_abs), cues_abs, nullptr) > 0) {
            RuntimeGetDirectoryOfPath(cues_abs, cues_dir, sizeof(cues_dir));
        } else {
            RuntimeGetDirectoryOfPath(cues_path, cues_dir, sizeof(cues_dir));
            RuntimeNormalizeSlashes(cues_dir);
        }
    }

    if (!is_abs && cues_dir[0]) {
        char candidate[640] = {};
        snprintf(candidate, sizeof(candidate), "%s\\%s", cues_dir, declared_norm);
        RuntimeNormalizeSlashes(candidate);
        if (RuntimeFileExists(candidate)) {
            strncpy_s(out_path, out_path_size, candidate, _TRUNCATE);
            return true;
        }
    }

    if (!is_abs && !has_sep) {
        char candidate[640] = {};
        snprintf(candidate, sizeof(candidate), "project_assets\\%s", declared_norm);
        if (RuntimeFileExists(candidate)) {
            strncpy_s(out_path, out_path_size, candidate, _TRUNCATE);
            return true;
        }

        if (cues_dir[0]) {
            char cues_leaf[128] = {};
            char project_assets_dir[260] = {};
            RuntimeGetLeafName(cues_dir, cues_leaf, sizeof(cues_leaf));
            if (cues_leaf[0]) {
                snprintf(project_assets_dir, sizeof(project_assets_dir), "%s_assets", cues_leaf);
                snprintf(candidate, sizeof(candidate), "%s\\%s", project_assets_dir, declared_norm);
                if (RuntimeFileExists(candidate)) {
                    strncpy_s(out_path, out_path_size, candidate, _TRUNCATE);
                    return true;
                }
            }
        }

        if (cues_dir[0]) {
            snprintf(candidate, sizeof(candidate), "%s\\project_assets\\%s", cues_dir, declared_norm);
            if (RuntimeFileExists(candidate)) {
                strncpy_s(out_path, out_path_size, candidate, _TRUNCATE);
                return true;
            }

            char cues_leaf[128] = {};
            char project_assets_dir[260] = {};
            RuntimeGetLeafName(cues_dir, cues_leaf, sizeof(cues_leaf));
            if (cues_leaf[0]) {
                snprintf(project_assets_dir, sizeof(project_assets_dir), "%s_assets", cues_leaf);
                snprintf(candidate, sizeof(candidate), "%s\\%s\\%s", cues_dir, project_assets_dir, declared_norm);
                if (RuntimeFileExists(candidate)) {
                    strncpy_s(out_path, out_path_size, candidate, _TRUNCATE);
                    return true;
                }
            }
        }
    }

    strncpy_s(out_path, out_path_size, declared_norm, _TRUNCATE);
    return false;
}

static void TrimLastPathSegment(char* path) {
    if (!path || !path[0]) return;
    char* p = strrchr(path, '\\');
    if (p) *p = '\0';
}

static void ExtractCsvItemByIndex(const char* csv, int index, char* out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!csv || index < 0) return;

    int current = 0;
    const char* start = csv;
    const char* p = csv;
    while (true) {
        if (*p == ';' || *p == '\0') {
            if (current == index) {
                size_t len = (size_t)(p - start);
                if (len >= out_size) len = out_size - 1;
                strncpy_s(out, out_size, start, len);
                return;
            }
            if (*p == '\0') break;
            start = p + 1;
            ++current;
        }
        if (*p == '\0') break;
        ++p;
    }
}


int main(int argc, char* argv[]) {
    bool screen_saver_mode = false;
    float validation_start_time = 0.0f;
    int validation_width = 0, validation_height = 0;
    for (int i = 1; i < argc; ++i) {
        if (_stricmp(argv[i], "/s") == 0 || _stricmp(argv[i], "-s") == 0) {
            screen_saver_mode = true;
        } else if (sscanf_s(argv[i], "--start-time=%f", &validation_start_time) == 1) {
            if (validation_start_time < 0.0f) validation_start_time = 0.0f;
        } else if (sscanf_s(argv[i], "--width=%d", &validation_width) == 1) {
            if (validation_width < 64) validation_width = 64;
        } else if (sscanf_s(argv[i], "--height=%d", &validation_height) == 1) {
            if (validation_height < 64) validation_height = 64;
        }
    }
    // Pick runtime CWD from the executable location so both layouts work:
    // - build/bin/Release/minimal_intro.exe  -> workspace root
    // - <project>/bin/Release/minimal_intro.exe -> project root
    {
        char module_path[MAX_PATH] = {};
        GetModuleFileNameA(NULL, module_path, sizeof(module_path));

        char exe_dir[MAX_PATH] = {};
        strncpy_s(exe_dir, module_path, _TRUNCATE);
        TrimLastPathSegment(exe_dir);      // .../bin/Release

        char up1[MAX_PATH] = {};
        strncpy_s(up1, exe_dir, _TRUNCATE);
        TrimLastPathSegment(up1);          // .../bin

        char up2[MAX_PATH] = {};
        strncpy_s(up2, up1, _TRUNCATE);
        TrimLastPathSegment(up2);          // .../<project> or .../build

        char up3[MAX_PATH] = {};
        strncpy_s(up3, up2, _TRUNCATE);
        TrimLastPathSegment(up3);          // .../<workspace parent> or .../<workspace>

        const char* chosen_cwd = nullptr;
        if (RuntimeDirContainsFile(up2, "cues.txt")) {
            chosen_cwd = up2;
        } else if (RuntimeDirContainsFile(up3, "cues.txt")) {
            chosen_cwd = up3;
        } else if (RuntimeDirContainsFile(up3, "assets\\cues.txt")) {
            chosen_cwd = up3;
        } else if (RuntimeDirContainsFile(up2, "assets\\cues.txt")) {
            chosen_cwd = up2;
        } else if (up3[0]) {
            chosen_cwd = up3;
        } else {
            chosen_cwd = exe_dir;
        }

        if (chosen_cwd && chosen_cwd[0]) {
            SetCurrentDirectoryA(chosen_cwd);
        }
    }

#if HIMYM_PACKED_DIAGNOSTICS
    g_verbose_logging = IsVerboseLoggingEnabled();
    if (g_verbose_logging) {
        // Optional debug console for verbose sessions.
        AllocConsole();
        FILE* fp;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }

    if (g_verbose_logging) {
        fopen_s(&g_logfile, "intro_debug.log", "w");
        if (g_logfile) fprintf(g_logfile, "=== HiMYM Minimal Intro Debug Log ===\n\n");
        printf("=== HiMYM Minimal Intro ===\n");
        printf("Verbose logging: ON (HIMYM_VERBOSE)\n\n");
    }
#endif

    // Cues file path: argv[1] takes priority (editor always passes it).
    // Packed standalone build: extract embedded kPackedCuesContent to a temp file —
    // zero disk dependency, works from any launch location.
#ifdef HIMYM_PACKED_ASSETS
    char packed_cues_tmp[MAX_PATH] = {};
#ifdef HIMYM_HAS_PACKED_CUES
    {
        char tmpdir[MAX_PATH] = {};
        GetTempPathA(sizeof(tmpdir), tmpdir);
        GetTempFileNameA(tmpdir, "cues", 0, packed_cues_tmp);
        FILE* tf = nullptr;
        fopen_s(&tf, packed_cues_tmp, "wb");
        if (tf) { fwrite(kPackedCuesContent, 1, kPackedCuesSize, tf); fclose(tf); }
        if (g_logfile) {
            fprintf(g_logfile, "[Packed] Wrote embedded cues (%zu bytes) to: %s\n",
                    kPackedCuesSize, packed_cues_tmp);
            fflush(g_logfile);
        }
    }
#endif
    bool root_cues_exists = false;
    {
        FILE* root_cues = nullptr;
        fopen_s(&root_cues, "cues.txt", "rb");
        if (root_cues) {
            root_cues_exists = true;
            fclose(root_cues);
        }
    }
    // Packed builds are self-contained: argv[1] is intentionally ignored so a
    // stale or missing disk cues.txt cannot replace the embedded project.
    const char* cues_path = packed_cues_tmp[0] ? packed_cues_tmp
                          : (root_cues_exists ? "cues.txt" : "assets/cues.txt");
    if (g_logfile) fprintf(g_logfile, "[Packed] Using embedded cues; argv cue path ignored\n");
#else
    bool root_cues_exists = false;
    {
        FILE* root_cues = nullptr;
        fopen_s(&root_cues, "cues.txt", "rb");
        if (root_cues) {
            root_cues_exists = true;
            fclose(root_cues);
        }
    }
    const char* cues_path = (argc > 1 && argv[1] && argv[1][0]) ? argv[1]
                          : (root_cues_exists ? "cues.txt" : "assets/cues.txt");
#endif
    LOGV("Cues file: %s\n", cues_path);
    if (g_logfile) fprintf(g_logfile, "Cues file: %s\n", cues_path);

    // Load ALL shader cues (multi-scene support)
    ShaderCue shader_cues[kMaxShaderCues];
    int shader_cue_count = LoadAllShaderCues(cues_path, shader_cues, kMaxShaderCues);
    for (int i = 0; i < shader_cue_count; ++i) shader_cues[i].shader_pipeline_index = -1;
    LoadShaderPipelineCueRefs(cues_path, shader_cues, shader_cue_count);
    // Pipeline definitions are large (five passes with source/channel paths),
    // so keep the expanded project-wide table off the Windows stack.
    static rev::runtime::ShaderPipeline shader_pipelines[rev::runtime::kMaxShaderPipelines];
    const int shader_pipeline_count = LoadShaderPipelines(
        cues_path, shader_pipelines, rev::runtime::kMaxShaderPipelines);
    for (int pipeline_index = 0; pipeline_index < shader_pipeline_count; ++pipeline_index) {
        int pass_order[rev::runtime::kMaxShaderPasses] = {};
        char pipeline_error[256] = {};
        if (rev::runtime::BuildShaderPassOrder(&shader_pipelines[pipeline_index], pass_order,
                                               pipeline_error, sizeof(pipeline_error)) < 0) {
            printf("WARNING: Shader pipeline %d is invalid: %s\n", pipeline_index, pipeline_error);
        }
    }
    LOGV("Loaded %d shader cue(s)\n", shader_cue_count);

    ImageTexture shader_noise_textures[HIMYM_USE_IMAGE_DECODER ? kMaxShaderCues : 1][4] = {};
#if HIMYM_USE_IMAGE_DECODER
    for (int cue_index = 0; cue_index < shader_cue_count; ++cue_index) {
        for (int map_index = 0; map_index < 4; ++map_index) {
            const char* declared_path = shader_cues[cue_index].noise_textures.paths[map_index];
            if (!declared_path[0]) continue;
#ifdef HIMYM_PACKED_ASSETS
            char packed_key[128] = {};
            snprintf(packed_key, sizeof(packed_key), "shader_cue_%d_channel_%d",
                     cue_index, map_index);
            const rev::pack::PackedAsset* asset = rev::pack::GetPackedAsset(
                packed_key, kPackedAssets, kPackedAssetCount);
            if (!asset) {
                printf("WARNING: Missing packed shader texture %s (cue %d iChannel%d, authored path: %s)\n",
                       packed_key, cue_index, map_index, declared_path);
                continue;
            }
            if (!LoadImageTextureFromMemory(asset->data, asset->size,
                                            &shader_noise_textures[cue_index][map_index])) {
                printf("WARNING: Failed to decode packed shader texture %s (cue %d iChannel%d)\n",
                       packed_key, cue_index, map_index);
            } else {
                LOGV("Loaded packed shader texture %s for cue %d iChannel%d\n",
                     packed_key, cue_index, map_index);
            }
#else
            char resolved_path[512] = {};
            if (ResolveRuntimeAssetPath(declared_path, cues_path, resolved_path, sizeof(resolved_path)) &&
                LoadImageTexture(resolved_path, &shader_noise_textures[cue_index][map_index])) {
                LOGV("Loaded shader noise map %d for cue %d: %s\n", map_index, cue_index, resolved_path);
            } else {
                printf("WARNING: Failed to load shader texture for cue %d iChannel%d: %s\n",
                       cue_index, map_index, declared_path);
            }
#endif
        }
    }
#endif

    const int kMaxPostEffects = 64;
    RuntimePostEffect post_effects[kMaxPostEffects] = {};
    int post_effect_count = LoadAllPostEffects(cues_path, post_effects, kMaxPostEffects);
    LOGV("Loaded %d post effect(s)\n", post_effect_count);
    RuntimeSceneLayerPostEffects scene_layer_post_effects[64] = {};
    int scene_layer_post_effect_count = LoadSceneLayerPostEffects(
        cues_path, scene_layer_post_effects, 64);
    LOGV("Loaded %d scene layer post-effect stack(s)\n", scene_layer_post_effect_count);
    static rev::runtime::SceneNavigation scene_navigation[64] = {};
    int scene_navigation_count = LoadSceneNavigation(cues_path, scene_navigation, 64);
    static RuntimeSceneMenu scene_menus[64] = {};
#if HIMYM_USE_TEXT
    int scene_menu_count = LoadSceneMenus(cues_path, scene_menus, 64);
#else
    const int scene_menu_count = 0;
#endif
    static TextTexture scene_menu_textures[HIMYM_USE_TEXT ? 64 : 1][rev::runtime::kMaxMenuItems] = {};
    LOGV("Loaded %d scene row(s), %d interactive menu(s)\n", scene_navigation_count, scene_menu_count);
    
    // Setup default fallback shader cue
    ShaderCue fallback_cue = {};
    fallback_cue.shader_scene_id = 0;
    fallback_cue.palette_low[0] = 0.1f; fallback_cue.palette_low[1] = 0.3f; fallback_cue.palette_low[2] = 0.8f;      // Blue
    fallback_cue.palette_mid[0] = 0.8f; fallback_cue.palette_mid[1] = 0.4f; fallback_cue.palette_mid[2] = 0.2f;      // Orange
    fallback_cue.palette_high[0] = 1.0f; fallback_cue.palette_high[1] = 0.9f; fallback_cue.palette_high[2] = 0.7f;   // Warm white
    fallback_cue.speed = 1.0f;
    fallback_cue.intensity = 1.0f;
    fallback_cue.warp = 0.5f;
    fallback_cue.exposure_base = 0.76f;
    fallback_cue.fade_base = 1.0f;
    fallback_cue.cue_start = 0.0f;
    fallback_cue.cue_end = 999999.0f;  // Always active
    
    if (shader_cue_count == 0) {
        LOGV("No shader cues found, using fallback\n");
        shader_cues[0] = fallback_cue;
        shader_cue_count = 1;
    }
    
    // Load curves
    rev::curve::Curve curves[rev::runtime::kMaxCurves];
    int curve_count = LoadCurves(cues_path, curves, rev::runtime::kMaxCurves);
    LOGV("Loaded %d curves\n", curve_count);
    if (g_logfile) {
        fprintf(g_logfile, "Loaded %d curves\n", curve_count);
        for (int i = 0; i < curve_count; ++i) {
            fprintf(g_logfile, "  Curve %d: duration=%.2f, points=%d, wrap_mode=%d\n", 
                i, curves[i].duration, curves[i].point_count, (int)curves[i].wrap_mode);
        }
    }

    RuntimePlaybackSettings playback_settings = {};
    LoadRuntimePlaybackSettings(cues_path, &playback_settings);
    
    // Load music cues (multi-cue support)
    const int kMaxMusicCues = 32;
    MusicCue music_cues[kMaxMusicCues] = {};
    int music_cue_count = LoadAllMusicCues(cues_path, music_cues, kMaxMusicCues);
    bool has_music = (music_cue_count > 0);
    
    // Load image cues (multi-cue support)
    const int kMaxImageCues = HIMYM_USE_IMAGE ? 32 : 0;
    static ImageCue image_cues[HIMYM_USE_IMAGE ? kMaxImageCues : 1] = {};
    static ImageTexture image_texes[HIMYM_USE_IMAGE ? kMaxImageCues : 1] = {};
    static ImageTexture reveal_mask_texes[HIMYM_USE_IMAGE ? kMaxImageCues : 1] = {};
    static bool image_loaded[HIMYM_USE_IMAGE ? kMaxImageCues : 1] = {};
    static int image_frame_counts[HIMYM_USE_IMAGE ? kMaxImageCues : 1] = {};
    static char image_runtime_paths[HIMYM_USE_IMAGE ? kMaxImageCues : 1][512] = {};
#if HIMYM_USE_IMAGE
    int image_cue_count = LoadAllImageCues(cues_path, image_cues, kMaxImageCues);
#else
    const int image_cue_count = 0;
#endif
    bool has_image = (image_cue_count > 0);
    LOGV("Image cues loaded: %d\n", image_cue_count);
    if (g_logfile) {
        fprintf(g_logfile, "Image cues loaded: %d\n", image_cue_count);
        fflush(g_logfile);
    }
    for (int i = 0; i < image_cue_count; ++i) {
        LOGV("  [%d] Key: %s, Time: %.1f-%.1fs\n",
             i, image_cues[i].asset_key, image_cues[i].cue_start, image_cues[i].cue_end);
    }

    const int kMaxAnimatedSpriteCues = HIMYM_USE_ANIMATED_SPRITE ? 32 : 0;
    static AnimatedSpriteCue animated_sprite_cues[HIMYM_USE_ANIMATED_SPRITE ? kMaxAnimatedSpriteCues : 1] = {};
    static ImageTexture animated_reveal_mask_texes[HIMYM_USE_ANIMATED_SPRITE ? kMaxAnimatedSpriteCues : 1] = {};
#if HIMYM_USE_ANIMATED_SPRITE
    const int animated_sprite_cue_count = LoadAllAnimatedSpriteCues(cues_path, animated_sprite_cues, kMaxAnimatedSpriteCues);
#else
    const int animated_sprite_cue_count = 0;
#endif
    LOGV("Animated sprite cues loaded: %d\n", animated_sprite_cue_count);
    if (g_logfile) fflush(g_logfile);

    const int kMaxPixelCues = 32;
#if HIMYM_USE_PIXEL
    static PixelCue pixel_cues[kMaxPixelCues] = {};
    static ImageTexture pixel_reveal_mask_texes[kMaxPixelCues] = {};
    PixelAnimation* pixel_animations[kMaxPixelCues] = {};
    int pixel_cue_count = LoadAllPixelCues(cues_path, pixel_cues, kMaxPixelCues);
    LOGV("Pixel cues loaded: %d\n", pixel_cue_count);
    if (g_logfile) fflush(g_logfile);
    for (int i = 0; i < pixel_cue_count; ++i) {
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* pixel_asset = rev::pack::GetPackedAsset(
            pixel_cues[i].asset_key, kPackedAssets, kPackedAssetCount);
        if (pixel_asset) {
            pixel_animations[i] = LoadAnimationFromMemory(pixel_asset->data, pixel_asset->size);
        }
#else
        char pixel_path[512] = {};
        if (ResolveRuntimeAssetPath(pixel_cues[i].asset_path[0] ? pixel_cues[i].asset_path : pixel_cues[i].asset_key,
                                    cues_path, pixel_path, sizeof(pixel_path))) {
            pixel_animations[i] = LoadAnimation(pixel_path);
        }
#endif
        if (!pixel_animations[i]) {
            LOGV("Pixel asset unavailable: %s\n", pixel_cues[i].asset_key);
        }
    }
#endif

    const int kMaxPixelEmitterCues = 32;
#if HIMYM_USE_PARTICLES
    PixelEmitterCue pixel_emitter_cues[kMaxPixelEmitterCues] = {};
    ImageTexture pixel_emitter_images[kMaxPixelEmitterCues] = {};
    int pixel_emitter_cue_count = LoadAllPixelEmitterCues(cues_path, pixel_emitter_cues, kMaxPixelEmitterCues);
    LOGV("Pixel emitter cues loaded: %d\n", pixel_emitter_cue_count);
    if (g_logfile) fflush(g_logfile);
    for (int i = 0; i < pixel_emitter_cue_count; ++i) {
        LOGV("  Emitter [%d]: key=%s path=%s source=%d\n", i,
             pixel_emitter_cues[i].asset_key, pixel_emitter_cues[i].asset_path,
             pixel_emitter_cues[i].visual_source);
        if (pixel_emitter_cues[i].visual_source != 0) continue;
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* emitter_asset = rev::pack::GetPackedAsset(
            pixel_emitter_cues[i].asset_key, kPackedAssets, kPackedAssetCount);
        LOGV("    Packed lookup: %s\n", emitter_asset ? "found" : "missing");
        if (emitter_asset) {
            bool loaded = LoadImageTextureFromMemory(emitter_asset->data, emitter_asset->size, &pixel_emitter_images[i]);
            LOGV("    Image load: %s (%dx%d)\n", loaded ? "ok" : "failed",
                 pixel_emitter_images[i].width, pixel_emitter_images[i].height);
        }
#else
        char emitter_path[512] = {};
        const char* declared_path = pixel_emitter_cues[i].asset_path[0] ? pixel_emitter_cues[i].asset_path : pixel_emitter_cues[i].asset_key;
        bool resolved = ResolveRuntimeAssetPath(declared_path, cues_path, emitter_path, sizeof(emitter_path));
        LOGV("    Path: %s -> %s\n", declared_path, resolved ? emitter_path : "missing");
        if (resolved) {
            bool loaded = LoadImageTexture(emitter_path, &pixel_emitter_images[i]);
            LOGV("    Image load: %s (%dx%d)\n", loaded ? "ok" : "failed",
                 pixel_emitter_images[i].width, pixel_emitter_images[i].height);
        }
#endif
    }
#endif
    
    // Load text cues (multi-cue support)
    const int kMaxTextCues = HIMYM_USE_TEXT ? 32 : 0;
    TextCue text_cues[HIMYM_USE_TEXT ? kMaxTextCues : 1] = {};
    TextTexture text_texes[HIMYM_USE_TEXT ? kMaxTextCues : 1] = {};
    TextGlyphAtlas text_atlases[HIMYM_USE_TEXT ? kMaxTextCues : 1] = {};
    bool text_loaded[HIMYM_USE_TEXT ? kMaxTextCues : 1] = {};
    bool text_force_baked[HIMYM_USE_TEXT ? kMaxTextCues : 1] = {};
#if HIMYM_USE_TEXT
    int text_cue_count = LoadAllTextCues(cues_path, text_cues, kMaxTextCues);
#else
    const int text_cue_count = 0;
#endif

    const int kMaxScrollTextCues = HIMYM_USE_SCROLL_TEXT ? 64 : 0;
    static ScrollTextCue scroll_text_cues[HIMYM_USE_SCROLL_TEXT ? kMaxScrollTextCues : 1] = {};
    static TextTexture scroll_text_texes[HIMYM_USE_SCROLL_TEXT ? kMaxScrollTextCues : 1] = {};
    static TextGlyphAtlas scroll_text_atlases[HIMYM_USE_SCROLL_TEXT ? kMaxScrollTextCues : 1] = {};
    static bool scroll_text_loaded[HIMYM_USE_SCROLL_TEXT ? kMaxScrollTextCues : 1] = {};
    static bool scroll_text_force_baked[HIMYM_USE_SCROLL_TEXT ? kMaxScrollTextCues : 1] = {};
#if HIMYM_USE_SCROLL_TEXT
    const int scroll_text_cue_count = LoadAllScrollTextCues(cues_path, scroll_text_cues, kMaxScrollTextCues);
#else
    const int scroll_text_cue_count = 0;
#endif

    const int kMaxShaderTextCues = HIMYM_USE_SHADER_TEXT ? 64 : 0;
    static ShaderTextCue shader_text_cues[HIMYM_USE_SHADER_TEXT ? kMaxShaderTextCues : 1] = {};
#if HIMYM_USE_SHADER_TEXT
    const int shader_text_cue_count = LoadAllShaderTextCues(cues_path, shader_text_cues, kMaxShaderTextCues);
#else
    const int shader_text_cue_count = 0;
#endif
#if HIMYM_PACKED_DIAGNOSTICS
    if (g_logfile) {
        fprintf(g_logfile, "Shader text cues loaded: %d\n", shader_text_cue_count);
        fflush(g_logfile);
    }
#endif

    // Load mesh cues (multi-cue support)
    const int kMaxMeshCues = 32;
    int mesh_cue_count = 0;
    bool has_mesh = false;
#if HIMYM_USE_MESH
    // Mesh support is feature-gated in packed builds. Keeping this array on the
    // WinMain stack made enabling the feature push the already sizeable runtime
    // frame over Windows' default 1 MiB stack while the next cue parser entered.
    static MeshCue mesh_cues[kMaxMeshCues] = {};
    mesh_cue_count = LoadAllMeshCues(cues_path, mesh_cues, kMaxMeshCues);
    has_mesh = (mesh_cue_count > 0);
    LOGV("Mesh cues loaded: %d\n", mesh_cue_count);
    for (int i = 0; i < mesh_cue_count; ++i) {
        LOGV("  [%d] Key: %s, Type: %d, Size: %.2f, Time: %.1f-%.1f\n",
               i, mesh_cues[i].asset_key, mesh_cues[i].mesh_type,
               mesh_cues[i].mesh_size, mesh_cues[i].cue_start, mesh_cues[i].cue_end);
    }
#endif
    
    LOGV("Text cues loaded: %d\n", text_cue_count);
    for (int i = 0; i < text_cue_count; ++i) {
        LOGV("  [%d] Text: \"%s\", Font: %s, Time: %.1f-%.1fs\n",
             i, text_cues[i].text, text_cues[i].font_name, text_cues[i].cue_start, text_cues[i].cue_end);
    }
    
    // Calculate total duration from all cues
    float total_duration = 0.0f;
    for (int i = 0; i < shader_cue_count; i++) {
        if (shader_cues[i].cue_end > total_duration) total_duration = shader_cues[i].cue_end;
    }
    for (int i = 0; i < image_cue_count; ++i) {
        if (image_cues[i].cue_end > total_duration) total_duration = image_cues[i].cue_end;
    }
    for (int i = 0; i < animated_sprite_cue_count; ++i) {
        if (animated_sprite_cues[i].cue_end > total_duration) total_duration = animated_sprite_cues[i].cue_end;
    }
#if HIMYM_USE_PIXEL
    for (int i = 0; i < pixel_cue_count; ++i) {
        if (pixel_cues[i].cue_end > total_duration) total_duration = pixel_cues[i].cue_end;
    }
#endif
#if HIMYM_USE_PARTICLES
    for (int i = 0; i < pixel_emitter_cue_count; ++i) {
        if (pixel_emitter_cues[i].cue_end > total_duration) total_duration = pixel_emitter_cues[i].cue_end;
    }
#endif
    for (int i = 0; i < text_cue_count; ++i) {
        if (text_cues[i].cue_end > total_duration) total_duration = text_cues[i].cue_end;
    }
    for (int i = 0; i < scroll_text_cue_count; ++i) {
        if (scroll_text_cues[i].cue_end > total_duration) total_duration = scroll_text_cues[i].cue_end;
    }
    for (int i = 0; i < shader_text_cue_count; ++i) {
        if (shader_text_cues[i].cue_end > total_duration) total_duration = shader_text_cues[i].cue_end;
    }
#if HIMYM_USE_MESH
    for (int i = 0; i < mesh_cue_count; ++i) {
        if (mesh_cues[i].cue_end > total_duration) total_duration = mesh_cues[i].cue_end;
    }
#endif
    for (int i = 0; i < music_cue_count; ++i) {
        float music_end = ResolveCueEnd(music_cues[i].cue_end, playback_settings.total_duration > 0.0f ? playback_settings.total_duration : total_duration);
        if (music_end > total_duration) total_duration = music_end;
    }
    // Exported metadata is the authored timeline boundary. Cue ends may
    // intentionally extend past it (for example persistent overlays), but they
    // must not silently lengthen an intro loop and leave shorter cues inactive.
    if (playback_settings.total_duration > 0.0f) {
        total_duration = playback_settings.total_duration;
    }
    
    // If no cues or all have 0 duration, use default
    if (total_duration <= 0.0f) total_duration = 10.0f;
    
printf("Summary: shaders=%d curves=%d image=%d anim_sprite=%d text=%d scroll=%d mesh=%d music=%s duration=%.1fs\n",
           shader_cue_count,
           curve_count,
           image_cue_count,
           animated_sprite_cue_count,
           text_cue_count,
           scroll_text_cue_count,
            mesh_cue_count,
            has_music ? "yes" : "no",
            total_duration);
        printf("Playback: intro_loop=%s music_loop=%s music_persist=%s music_cues=%d\n",
           playback_settings.intro_loop ? "on" : "off",
           playback_settings.music_loop ? "on" : "off",
            playback_settings.music_persist_across_scenes ? "on" : "off",
           music_cue_count);
    
    // Create window and OpenGL context
    rev::platform::WindowConfig config;
    config.fullscreen = playback_settings.runtime_fullscreen || screen_saver_mode;
    const int window_divisor = config.fullscreen ? 1 : playback_settings.runtime_window_divisor;
    config.width = 1920 / window_divisor;
    config.height = 1080 / window_divisor;
    if (!config.fullscreen && validation_width > 0) config.width = validation_width;
    if (!config.fullscreen && validation_height > 0) config.height = validation_height;
    config.borderless = !config.fullscreen;
    config.title = playback_settings.runtime_title;
    
    rev::platform::Window* window = rev::platform::CreateIntroWindow(config);
    if (!window) {
        return -1;
    }
    
    // Load OpenGL functions
    rev::platform::LoadGLFunctions();
    rev::platform::OpenGLInfo gl_info = {};
    if (!rev::platform::GetOpenGLInfo(&gl_info)) {
        printf("ERROR: Unable to query the active OpenGL context\n");
        rev::platform::DestroyIntroWindow(window);
        return -1;
    }
    LOGV("OpenGL: %s | GLSL: %s | %s | %s\n",
         gl_info.version ? gl_info.version : "unknown",
         gl_info.glsl_version ? gl_info.glsl_version : "unknown",
         gl_info.vendor ? gl_info.vendor : "unknown",
         gl_info.renderer ? gl_info.renderer : "unknown");
    
    // Initialize GDI+ only when this packed project needs image/text decoding.
#if HIMYM_USE_IMAGE_DECODER
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);
#endif
    
    // Load GL 3.3+ function pointers
    glGenVertexArrays = (PFNGLGENVERTEXARRAYSPROC)rev::platform::GetProcAddress("glGenVertexArrays");
    glBindVertexArray = (PFNGLBINDVERTEXARRAYPROC)rev::platform::GetProcAddress("glBindVertexArray");
    glActiveTexture = (PFNGLACTIVETEXTUREPROC)rev::platform::GetProcAddress("glActiveTexture");
    glBlendColor = (PFNGLBLENDCOLORPROC)rev::platform::GetProcAddress("glBlendColor");
    glBlendEquation_rt = (PFNGLBLENDEQUATIONPROC)rev::platform::GetProcAddress("glBlendEquation");
    if (!glGenVertexArrays || !glBindVertexArray || !glActiveTexture ||
        !glBlendColor || !glBlendEquation_rt) {
        printf("ERROR: Required OpenGL 3.3 rendering functions are unavailable\n");
        rev::platform::DestroyIntroWindow(window);
        return -1;
    }
    
    // Create and bind VAO (required for OpenGL 3.3 core)
    GLuint vao;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);

    // WGL extension entry points are __stdcall on x86. Omitting APIENTRY is
    // invisible on x64 but corrupts the Crinkler runtime stack on every call.
    typedef void (APIENTRY *PFNGLGENFRAMEBUFFERSPROC)(int, unsigned int*);
    typedef void (APIENTRY *PFNGLBINDFRAMEBUFFERPROC)(unsigned int, unsigned int);
    typedef void (APIENTRY *PFNGLFRAMEBUFFERTEXTURE2DPROC)(unsigned int, unsigned int, unsigned int, unsigned int, int);
    typedef void (APIENTRY *PFNGLGENRENDERBUFFERSPROC)(int, unsigned int*);
    typedef void (APIENTRY *PFNGLBINDRENDERBUFFERPROC)(unsigned int, unsigned int);
    typedef void (APIENTRY *PFNGLRENDERBUFFERSTORAGEPROC)(unsigned int, unsigned int, int, int);
    typedef void (APIENTRY *PFNGLFRAMEBUFFERRENDERBUFFERPROC)(unsigned int, unsigned int, unsigned int, unsigned int);
    typedef void (APIENTRY *PFNGLBLITFRAMEBUFFERPROC)(int, int, int, int, int, int, int, int, unsigned int, unsigned int);
    typedef unsigned int (APIENTRY *PFNGLCHECKFRAMEBUFFERSTATUSPROC)(unsigned int);
    typedef void (APIENTRY *PFNGLDELETEFRAMEBUFFERSPROC)(int, const unsigned int*);
    typedef void (APIENTRY *PFNGLDELETERENDERBUFFERSPROC)(int, const unsigned int*);
    auto glGenFramebuffers_rt = (PFNGLGENFRAMEBUFFERSPROC)rev::platform::GetProcAddress("glGenFramebuffers");
    auto glBindFramebuffer_rt = (PFNGLBINDFRAMEBUFFERPROC)rev::platform::GetProcAddress("glBindFramebuffer");
    auto glFramebufferTexture2D_rt = (PFNGLFRAMEBUFFERTEXTURE2DPROC)rev::platform::GetProcAddress("glFramebufferTexture2D");
    auto glGenRenderbuffers_rt = (PFNGLGENRENDERBUFFERSPROC)rev::platform::GetProcAddress("glGenRenderbuffers");
    auto glBindRenderbuffer_rt = (PFNGLBINDRENDERBUFFERPROC)rev::platform::GetProcAddress("glBindRenderbuffer");
    auto glRenderbufferStorage_rt = (PFNGLRENDERBUFFERSTORAGEPROC)rev::platform::GetProcAddress("glRenderbufferStorage");
    auto glFramebufferRenderbuffer_rt = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)rev::platform::GetProcAddress("glFramebufferRenderbuffer");
    auto glCheckFramebufferStatus_rt = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)rev::platform::GetProcAddress("glCheckFramebufferStatus");
    auto glDeleteFramebuffers_rt = (PFNGLDELETEFRAMEBUFFERSPROC)rev::platform::GetProcAddress("glDeleteFramebuffers");
    auto glDeleteRenderbuffers_rt = (PFNGLDELETERENDERBUFFERSPROC)rev::platform::GetProcAddress("glDeleteRenderbuffers");
    auto glBlitFramebuffer_rt = (PFNGLBLITFRAMEBUFFERPROC)rev::platform::GetProcAddress("glBlitFramebuffer");

    unsigned int scene_fbo = 0;
    unsigned int scene_texture = 0;
    unsigned int scene_depth = 0;
    unsigned int post_fbo = 0;
    unsigned int post_texture = 0;
    unsigned int history_fbo = 0;
    unsigned int history_texture = 0;
    unsigned int layer_fbo = 0;
    unsigned int layer_texture = 0;
    unsigned int layer_depth = 0;
    const bool hdr_rendering = playback_settings.rendering_precision == 1;
    const int scene_color_internal_format = hdr_rendering ? 0x881A : 0x8058; // GL_RGBA16F / GL_RGBA8
    const unsigned int scene_color_type = hdr_rendering ? GL_FLOAT : GL_UNSIGNED_BYTE;
    bool scene_fbo_ready = glGenFramebuffers_rt && glBindFramebuffer_rt && glFramebufferTexture2D_rt &&
                           glGenRenderbuffers_rt && glBindRenderbuffer_rt && glRenderbufferStorage_rt &&
                           glFramebufferRenderbuffer_rt && glCheckFramebufferStatus_rt;
    if (scene_fbo_ready) {
        glGenFramebuffers_rt(1, &scene_fbo);
        glBindFramebuffer_rt(0x8D40, scene_fbo);
        glGenTextures(1, &scene_texture);
        glBindTexture(GL_TEXTURE_2D, scene_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, scene_color_internal_format, config.width, config.height, 0, GL_RGBA, scene_color_type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D_rt(0x8D40, 0x8CE0, GL_TEXTURE_2D, scene_texture, 0);
        glGenRenderbuffers_rt(1, &scene_depth);
        glBindRenderbuffer_rt(0x8D41, scene_depth);
        glRenderbufferStorage_rt(0x8D41, 0x81A5, config.width, config.height);
        glFramebufferRenderbuffer_rt(0x8D40, 0x8D00, 0x8D41, scene_depth);
        const unsigned int status = glCheckFramebufferStatus_rt(0x8D40);
        scene_fbo_ready = status == 0x8CD5;
        if (!scene_fbo_ready) printf("ERROR: Scene framebuffer incomplete (status=0x%04X, precision=%s)\n", status, hdr_rendering ? "HDR" : "LDR");
        glBindFramebuffer_rt(0x8D40, 0);
    }
    if (!scene_fbo_ready) {
        printf("WARNING: Post effects disabled because the scene framebuffer is unavailable\n");
        if (scene_texture) glDeleteTextures(1, &scene_texture);
        if (scene_depth && glDeleteRenderbuffers_rt) glDeleteRenderbuffers_rt(1, &scene_depth);
        if (scene_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &scene_fbo);
        scene_fbo = scene_texture = scene_depth = 0;
    }
    if (scene_fbo_ready && glBlitFramebuffer_rt) {
        glGenFramebuffers_rt(1, &post_fbo);
        glBindFramebuffer_rt(0x8D40, post_fbo);
        glGenTextures(1, &post_texture);
        glBindTexture(GL_TEXTURE_2D, post_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, scene_color_internal_format, config.width, config.height, 0, GL_RGBA, scene_color_type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D_rt(0x8D40, 0x8CE0, GL_TEXTURE_2D, post_texture, 0);
        unsigned int target_status = glCheckFramebufferStatus_rt(0x8D40);
        bool post_ready = target_status == 0x8CD5;
        if (!post_ready) printf("ERROR: Post framebuffer incomplete (status=0x%04X precision=%s)\n", target_status, hdr_rendering ? "HDR" : "LDR");

        glGenFramebuffers_rt(1, &history_fbo);
        glBindFramebuffer_rt(0x8D40, history_fbo);
        glGenTextures(1, &history_texture);
        glBindTexture(GL_TEXTURE_2D, history_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, scene_color_internal_format, config.width, config.height, 0, GL_RGBA, scene_color_type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D_rt(0x8D40, 0x8CE0, GL_TEXTURE_2D, history_texture, 0);
        target_status = glCheckFramebufferStatus_rt(0x8D40);
        if (target_status != 0x8CD5) printf("ERROR: History framebuffer incomplete (status=0x%04X precision=%s)\n", target_status, hdr_rendering ? "HDR" : "LDR");
        post_ready = post_ready && target_status == 0x8CD5;
        glGenFramebuffers_rt(1, &layer_fbo);
        glBindFramebuffer_rt(0x8D40, layer_fbo);
        glGenTextures(1, &layer_texture);
        glBindTexture(GL_TEXTURE_2D, layer_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, scene_color_internal_format, config.width, config.height, 0, GL_RGBA, scene_color_type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D_rt(0x8D40, 0x8CE0, GL_TEXTURE_2D, layer_texture, 0);
        glGenRenderbuffers_rt(1, &layer_depth);
        glBindRenderbuffer_rt(0x8D41, layer_depth);
        glRenderbufferStorage_rt(0x8D41, 0x81A5, config.width, config.height);
        glFramebufferRenderbuffer_rt(0x8D40, 0x8D00, 0x8D41, layer_depth);
        target_status = glCheckFramebufferStatus_rt(0x8D40);
        if (target_status != 0x8CD5) printf("ERROR: Layer framebuffer incomplete (status=0x%04X precision=%s)\n", target_status, hdr_rendering ? "HDR" : "LDR");
        post_ready = post_ready && target_status == 0x8CD5;
        if (post_ready) {
            glBindFramebuffer_rt(0x8D40, history_fbo);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(0x00004000);
            glBindFramebuffer_rt(0x8D40, post_fbo ? post_fbo : 0);
        } else {
            if (post_texture) glDeleteTextures(1, &post_texture);
            if (history_texture) glDeleteTextures(1, &history_texture);
            if (layer_texture) glDeleteTextures(1, &layer_texture);
            if (layer_depth && glDeleteRenderbuffers_rt) glDeleteRenderbuffers_rt(1, &layer_depth);
            if (post_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &post_fbo);
            if (history_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &history_fbo);
            if (layer_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &layer_fbo);
            post_fbo = post_texture = history_fbo = history_texture = layer_fbo = layer_texture = 0;
            layer_depth = 0;
        }
    }

    for (int i = 0; i < animated_sprite_cue_count; ++i) {
        const rev::runtime::RevealEffect& reveal = animated_sprite_cues[i].asset_fx.reveal;
        if (!reveal.enabled || reveal.type != rev::runtime::RevealEffectMaskTexture || !reveal.mask_asset_key[0]) continue;
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* mask_pa = rev::pack::GetPackedAsset(
            reveal.mask_asset_key, kPackedAssets, kPackedAssetCount);
        if (mask_pa) LoadImageTextureFromMemory(mask_pa->data, mask_pa->size, &animated_reveal_mask_texes[i]);
#else
        char mask_path[512] = {};
        ResolveRuntimeAssetPath(reveal.mask_asset_path, cues_path, mask_path, sizeof(mask_path));
        LoadImageTexture(mask_path, &animated_reveal_mask_texes[i]);
#endif
    }
#if HIMYM_USE_PIXEL
    for (int i = 0; i < pixel_cue_count; ++i) {
        const rev::runtime::RevealEffect& reveal = pixel_cues[i].asset_fx.reveal;
        if (!reveal.enabled || reveal.type != rev::runtime::RevealEffectMaskTexture || !reveal.mask_asset_key[0]) continue;
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* mask_pa = rev::pack::GetPackedAsset(
            reveal.mask_asset_key, kPackedAssets, kPackedAssetCount);
        if (mask_pa) LoadImageTextureFromMemory(mask_pa->data, mask_pa->size, &pixel_reveal_mask_texes[i]);
#else
        char mask_path[512] = {};
        ResolveRuntimeAssetPath(reveal.mask_asset_path, cues_path, mask_path, sizeof(mask_path));
        LoadImageTexture(mask_path, &pixel_reveal_mask_texes[i]);
#endif
    }
#endif
    
    // Shader cue rendering now supports multiple active layers; compile on demand per shader id.
    const int num_shaders = GetRuntimeShaderCount();
    ShaderProgramState shader_programs[64] = {};
    if (num_shaders > (int)(sizeof(shader_programs) / sizeof(shader_programs[0]))) {
        printf("ERROR: Too many shaders (%d), max supported is %zu\n",
               num_shaders,
               sizeof(shader_programs) / sizeof(shader_programs[0]));
        rev::platform::DestroyIntroWindow(window);
        return -1;
    }

    auto get_shader_program = [&](int shader_id) -> ShaderProgramState* {
        if (shader_id < 0 || shader_id >= num_shaders) {
            return nullptr;
        }
        ShaderProgramState& state = shader_programs[shader_id];
        if (state.prog || state.compile_failed) {
            return state.prog ? &state : nullptr;
        }

        const char* shader_source = GetRuntimeShaderSourceById(shader_id);
        if (!shader_source) {
            state.compile_failed = true;
            return nullptr;
        }
        state.prog = rev::shader::CompileFromSource(vertex_shader, shader_source);
        if (!state.prog) {
            printf("ERROR: Failed to compile shader cue program %d (%s source registry)\n",
                   shader_id,
#ifdef HIMYM_PACKED_ASSETS
                   "packed"
#else
                   "development"
#endif
            );
            state.compile_failed = true;
            return nullptr;
        }

        state.u_time = rev::shader::GetUniformLocation(state.prog, "u_time");
        state.u_resolution = rev::shader::GetUniformLocation(state.prog, "u_resolution");
        state.u_palette_low = rev::shader::GetUniformLocation(state.prog, "u_palette_low");
        state.u_palette_mid = rev::shader::GetUniformLocation(state.prog, "u_palette_mid");
        state.u_palette_high = rev::shader::GetUniformLocation(state.prog, "u_palette_high");
        state.u_speed = rev::shader::GetUniformLocation(state.prog, "u_speed");
        state.u_intensity = rev::shader::GetUniformLocation(state.prog, "u_intensity");
        state.u_warp = rev::shader::GetUniformLocation(state.prog, "u_warp");
        state.u_exposure_base = rev::shader::GetUniformLocation(state.prog, "u_exposure_base");
        state.u_fade_base = rev::shader::GetUniformLocation(state.prog, "u_fade_base");
        state.u_position = rev::shader::GetUniformLocation(state.prog, "u_position");
        state.u_rotation = rev::shader::GetUniformLocation(state.prog, "u_rotation");
        state.u_motion = rev::shader::GetUniformLocation(state.prog, "u_motion");
        state.u_noise_enabled = rev::shader::GetUniformLocation(state.prog, "u_noise_enabled");
        state.u_noise_type = rev::shader::GetUniformLocation(state.prog, "u_noise_type");
        state.u_noise_scale = rev::shader::GetUniformLocation(state.prog, "u_noise_scale");
        state.u_noise_strength = rev::shader::GetUniformLocation(state.prog, "u_noise_strength");
        state.u_noise_octaves = rev::shader::GetUniformLocation(state.prog, "u_noise_octaves");
        state.u_noise_lacunarity = rev::shader::GetUniformLocation(state.prog, "u_noise_lacunarity");
        state.u_noise_gain = rev::shader::GetUniformLocation(state.prog, "u_noise_gain");
        state.u_noise_warp = rev::shader::GetUniformLocation(state.prog, "u_noise_warp");
        state.u_noise_speed = rev::shader::GetUniformLocation(state.prog, "u_noise_speed");
        state.u_noise_seed = rev::shader::GetUniformLocation(state.prog, "u_noise_seed");
        state.u_noise_contrast = rev::shader::GetUniformLocation(state.prog, "u_noise_contrast");
        for (int map_index = 0; map_index < 4; ++map_index) {
            char uniform_name[32] = {};
            snprintf(uniform_name, sizeof(uniform_name), "u_noise_map_%d", map_index);
            state.u_noise_maps[map_index] = rev::shader::GetUniformLocation(state.prog, uniform_name);
        }
        state.u_noise_map_count = rev::shader::GetUniformLocation(state.prog, "u_noise_map_count");
        state.i_resolution = rev::shader::GetUniformLocation(state.prog, "iResolution");
        state.i_time = rev::shader::GetUniformLocation(state.prog, "iTime");
        state.i_time_delta = rev::shader::GetUniformLocation(state.prog, "iTimeDelta");
        state.i_frame = rev::shader::GetUniformLocation(state.prog, "iFrame");
        state.i_mouse = rev::shader::GetUniformLocation(state.prog, "iMouse");
        for (int channel = 0; channel < 4; ++channel) {
            char uniform_name[24] = {};
            snprintf(uniform_name, sizeof(uniform_name), "iChannel%d", channel);
            state.i_channels[channel] = rev::shader::GetUniformLocation(state.prog, uniform_name);
        }
        return &state;
    };
    ShaderProgramState asset_shader_programs[64] = {};
    auto get_asset_shader_program = [&](int shader_id) -> ShaderProgramState* {
        if (shader_id < 0 || shader_id >= 64) return nullptr;
        ShaderProgramState& state = asset_shader_programs[shader_id];
        if (state.prog || state.compile_failed) return state.prog ? &state : nullptr;
        const char* source = GetRuntimeShaderSourceById(shader_id);
        if (source) {
            std::string asset_source(source);
            const size_t output_decl = asset_source.find("out vec4 fragColor;");
            const size_t main_end = asset_source.rfind('}');
            if (output_decl != std::string::npos && main_end != std::string::npos && main_end > output_decl) {
                asset_source.insert(output_decl + strlen("out vec4 fragColor;"),
                                    "\nuniform sampler2D u_asset_texture;\nuniform float u_asset_opacity;");
                asset_source.insert(asset_source.rfind('}'),
                                    "\n    float asset_alpha = texture(u_asset_texture, uv).a * u_asset_opacity;\n"
                                    "    fragColor.rgb *= asset_alpha;\n"
                                    "    fragColor.a *= asset_alpha;");
                state.prog = rev::shader::CompileFromSource(sprite_vertex_shader, asset_source.c_str());
            }
        }
        state.compile_failed = state.prog == nullptr;
        return state.prog ? &state : nullptr;
    };

    bool has_valid_shader_cue = false;
    for (int i = 0; i < shader_cue_count; ++i) {
        int shader_id = shader_cues[i].shader_scene_id;
        if (shader_id < 0 || shader_id >= num_shaders) {
            printf("WARNING: Shader cue %d has invalid shader_scene_id %d (valid 0-%d)\n",
                   i, shader_id, num_shaders - 1);
            continue;
        }
        if (get_shader_program(shader_id)) {
            has_valid_shader_cue = true;
        }
    }
    if (!has_valid_shader_cue) {
        printf("ERROR: No valid shader programs available for shader cues\n");
        rev::platform::DestroyIntroWindow(window);
        return -1;
    }
    
    // Compile sprite shader
    rev::shader::Program* sprite_shader = rev::shader::CompileFromSource(sprite_vertex_shader, sprite_fragment_shader);
    rev::shader::Program* presentation_shader = playback_settings.final_tone_mapping != 0
        ? rev::shader::CompileFromSource(vertex_shader, presentation_fragment_shader) : nullptr;
    if (playback_settings.final_tone_mapping != 0 && !presentation_shader) {
        printf("ERROR: Final presentation shader failed to compile\n");
        rev::platform::DestroyIntroWindow(window);
        return -1;
    }
    rev::shader::Program* shader_text_shader = nullptr;
#if HIMYM_USE_SHADER_TEXT
    if (shader_text_cue_count > 0)
        shader_text_shader = rev::shader::CompileFromSource(
            rev::runtime::GetShaderTextVertexSource(), rev::runtime::GetShaderTextFragmentSource());
#if HIMYM_PACKED_DIAGNOSTICS
    if (g_logfile) {
        fprintf(g_logfile, "Shader text program: %s\n", shader_text_shader ? "OK" : "FAILED");
        fflush(g_logfile);
    }
#endif
#endif
    if (!sprite_shader) {
        printf("ERROR: Sprite shader failed to compile\n");
    } else {
        rev::shader::Use(sprite_shader);
        rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
        rev::shader::SetVec4(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_uv_rect"), 0.0f, 0.0f, 1.0f, 1.0f);
        LOGV("Sprite shader OK\n");
#if HIMYM_USE_TEXT
        for (int menu_index = 0; menu_index < scene_menu_count; ++menu_index) {
            for (int item_index = 0; item_index < scene_menus[menu_index].menu.item_count; ++item_index) {
                const char* label = scene_menus[menu_index].menu.items[item_index].label;
                if (scene_menus[menu_index].menu.items[item_index].visual_type == 0 && label[0])
                    RenderTextToTexture(label, "Segoe UI", 42.0f, 1.0f, 1.0f, 1.0f,
                                                  &scene_menu_textures[menu_index][item_index]);
            }
        }
#endif
    }

    unsigned int runtime_shader_audio_texture = 0;
    int runtime_shader_audio_frame = -1;
    auto update_runtime_shader_audio_texture = [&](int frame) -> unsigned int {
        if (runtime_shader_audio_texture && runtime_shader_audio_frame == frame)
            return runtime_shader_audio_texture;
        float samples[rev::runtime::kShaderAudioSampleFrames * 2] = {};
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
        if (g_shader_audio_state) {
            ShaderAudioLock lock(g_shader_audio_state->shader_audio_mutex);
            memcpy(samples, g_shader_audio_state->shader_audio_samples, sizeof(samples));
        }
#endif
        unsigned char pixels[rev::runtime::kShaderAudioTextureWidth * 2] = {};
        rev::runtime::BuildShaderAudioTexture(samples, rev::runtime::kShaderAudioSampleFrames, pixels);
        if (!runtime_shader_audio_texture) {
            glGenTextures(1, &runtime_shader_audio_texture);
            glBindTexture(GL_TEXTURE_2D, runtime_shader_audio_texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, 0x8229, rev::runtime::kShaderAudioTextureWidth, 2,
                         0, 0x1903, GL_UNSIGNED_BYTE, pixels);
        } else {
            glBindTexture(GL_TEXTURE_2D, runtime_shader_audio_texture);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rev::runtime::kShaderAudioTextureWidth, 2,
                            0x1903, GL_UNSIGNED_BYTE, pixels);
        }
        runtime_shader_audio_frame = frame;
        return runtime_shader_audio_texture;
    };

    struct RuntimePipelinePassState {
        rev::shader::Program* program;
        unsigned int fbos[2];
        unsigned int textures[2];
        int width;
        int height;
        int front;
        ImageTexture channel_textures[rev::runtime::kMaxShaderChannels];
    };
    struct RuntimePipelineState {
        bool valid;
        int order[rev::runtime::kMaxShaderPasses];
        int order_count;
        RuntimePipelinePassState passes[rev::runtime::kMaxShaderPasses];
    };
    static RuntimePipelineState runtime_pipelines[rev::runtime::kMaxShaderPipelines] = {};

    auto load_pipeline_source = [&](int pipeline_index, int pass_index,
                                    const char* declared_path, std::string* source) -> bool {
        if (!source) return false;
#if defined(HIMYM_PACKED_ASSETS)
        char key[128] = {};
        snprintf(key, sizeof(key), "shader_pipeline_%d_pass_%d_source", pipeline_index, pass_index);
        const rev::pack::PackedAsset* asset = rev::pack::GetPackedAsset(key, kPackedAssets, kPackedAssetCount);
        if (asset && asset->data && asset->size) {
            source->assign(reinterpret_cast<const char*>(asset->data), asset->size);
            return true;
        }
#endif
        char resolved[640] = {};
        if (!ResolveRuntimeAssetPath(declared_path, cues_path, resolved, sizeof(resolved))) return false;
        FILE* source_file = nullptr;
        fopen_s(&source_file, resolved, "rb");
        if (!source_file) return false;
        fseek(source_file, 0, SEEK_END);
        long size = ftell(source_file);
        fseek(source_file, 0, SEEK_SET);
        if (size <= 0) { fclose(source_file); return false; }
        source->resize((size_t)size);
        const bool ok = fread(&(*source)[0], 1, (size_t)size, source_file) == (size_t)size;
        fclose(source_file);
        return ok;
    };

    if (scene_fbo_ready) {
        for (int pipeline_index = 0; pipeline_index < shader_pipeline_count; ++pipeline_index) {
            bool pipeline_referenced = false;
            for (int cue_index = 0; cue_index < shader_cue_count; ++cue_index) {
                if (shader_cues[cue_index].shader_pipeline_index == pipeline_index) {
                    pipeline_referenced = true;
                    break;
                }
            }
            if (!pipeline_referenced) continue;
            RuntimePipelineState& state = runtime_pipelines[pipeline_index];
            char error[256] = {};
            state.order_count = rev::runtime::BuildShaderPassOrder(
                &shader_pipelines[pipeline_index], state.order, error, sizeof(error));
            state.valid = state.order_count > 0;
            for (int order_index = 0; state.valid && order_index < state.order_count; ++order_index) {
                const int pass_index = state.order[order_index];
                const rev::runtime::ShaderPass& pass = shader_pipelines[pipeline_index].passes[pass_index];
                RuntimePipelinePassState& pass_state = state.passes[pass_index];
                std::string source;
                if (!load_pipeline_source(pipeline_index, pass_index, pass.source_path, &source)) {
                    printf("WARNING: Cannot load shader pipeline %d pass %d: %s\n",
                           pipeline_index, pass_index, pass.source_path);
                    state.valid = false;
                    break;
                }
                pass_state.program = rev::shader::CompileFromSource(vertex_shader, source.c_str());
                if (!pass_state.program) { state.valid = false; break; }
                pass_state.width = (int)(config.width * pass.resolution_scale);
                pass_state.height = (int)(config.height * pass.resolution_scale);
                if (pass_state.width < 1) pass_state.width = 1;
                if (pass_state.height < 1) pass_state.height = 1;
                glGenFramebuffers_rt(2, pass_state.fbos);
                glGenTextures(2, pass_state.textures);
                for (int target = 0; target < 2; ++target) {
                    glBindTexture(GL_TEXTURE_2D, pass_state.textures[target]);
                    glTexImage2D(GL_TEXTURE_2D, 0, scene_color_internal_format, pass_state.width, pass_state.height,
                                 0, GL_RGBA, scene_color_type, nullptr);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
                    glBindFramebuffer_rt(0x8D40, pass_state.fbos[target]);
                    glFramebufferTexture2D_rt(0x8D40, 0x8CE0, GL_TEXTURE_2D, pass_state.textures[target], 0);
                    const unsigned int status = glCheckFramebufferStatus_rt(0x8D40);
                    if (status != 0x8CD5) {
                        printf("ERROR: Shader pipeline framebuffer incomplete (pipeline=%d pass=%d buffer=%d status=0x%04X precision=%s)\n",
                               pipeline_index, pass_index, target, status, hdr_rendering ? "HDR" : "LDR");
                        state.valid = false;
                    }
                    glClearColor(0, 0, 0, 0);
                    glClear(GL_COLOR_BUFFER_BIT);
                }
#if HIMYM_USE_IMAGE_DECODER
                for (int channel_index = 0; channel_index < rev::runtime::kMaxShaderChannels; ++channel_index) {
                    const rev::runtime::ShaderChannel& channel = pass.channels[channel_index];
                    if (channel.kind != rev::runtime::ShaderChannelTexture) continue;
#if defined(HIMYM_PACKED_ASSETS)
                    char key[128] = {};
                    snprintf(key, sizeof(key), "shader_pipeline_%d_pass_%d_channel_%d",
                             pipeline_index, pass_index, channel_index);
                    const rev::pack::PackedAsset* asset = rev::pack::GetPackedAsset(key, kPackedAssets, kPackedAssetCount);
                    if (asset) LoadImageTextureFromMemory(asset->data, asset->size,
                                                          &pass_state.channel_textures[channel_index]);
#else
                    char resolved[640] = {};
                    if (ResolveRuntimeAssetPath(channel.asset_path, cues_path, resolved, sizeof(resolved)))
                        LoadImageTexture(resolved, &pass_state.channel_textures[channel_index]);
#endif
                }
#endif
            }
        }
        glBindFramebuffer_rt(0x8D40, scene_fbo);
        glViewport(0, 0, config.width, config.height);
    }

    auto render_shader_pipeline = [&](int pipeline_index, float pipeline_time,
                                      float pipeline_dt, int pipeline_frame,
                                      bool blend_layer, int blend_mode, float opacity,
                                      const rev::runtime::AssetFxConfig* asset_fx,
                                      float asset_fx_time) -> bool {
        if (pipeline_index < 0 || pipeline_index >= shader_pipeline_count || !sprite_shader) return false;
        RuntimePipelineState& state = runtime_pipelines[pipeline_index];
        if (!state.valid) return false;
        const rev::runtime::ShaderPipeline& pipeline = shader_pipelines[pipeline_index];
        for (int order_index = 0; order_index < state.order_count; ++order_index) {
            const int pass_index = state.order[order_index];
            const rev::runtime::ShaderPass& pass = pipeline.passes[pass_index];
            RuntimePipelinePassState& pass_state = state.passes[pass_index];
            const int previous = pass_state.front;
            const int destination = 1 - previous;
            glBindFramebuffer_rt(0x8D40, pass_state.fbos[destination]);
            glViewport(0, 0, pass_state.width, pass_state.height);
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);
            rev::shader::Use(pass_state.program);
            rev::shader::SetVec3(pass_state.program, rev::shader::GetUniformLocation(pass_state.program, "iResolution"),
                                 (float)pass_state.width, (float)pass_state.height, 1.0f);
            rev::shader::SetFloat(pass_state.program, rev::shader::GetUniformLocation(pass_state.program, "iTime"), pipeline_time);
            rev::shader::SetFloat(pass_state.program, rev::shader::GetUniformLocation(pass_state.program, "iTimeDelta"), pipeline_dt);
            rev::shader::SetInt(pass_state.program, rev::shader::GetUniformLocation(pass_state.program, "iFrame"), pipeline_frame);
            for (int channel_index = 0; channel_index < rev::runtime::kMaxShaderChannels; ++channel_index) {
                const rev::runtime::ShaderChannel& channel = pass.channels[channel_index];
                unsigned int texture = 0;
                if (channel.kind == rev::runtime::ShaderChannelTexture)
                    texture = pass_state.channel_textures[channel_index].texture_id;
                else if (channel.kind >= rev::runtime::ShaderChannelBufferA &&
                         channel.kind <= rev::runtime::ShaderChannelBufferD) {
                    const int source_pass = channel.kind - rev::runtime::ShaderChannelBufferA + rev::runtime::ShaderPassBufferA;
                    RuntimePipelinePassState& source = state.passes[source_pass];
                    texture = source.textures[source.front];
                } else if (channel.kind == rev::runtime::ShaderChannelSelfPreviousFrame)
                    texture = pass_state.textures[previous];
                else if (channel.kind == rev::runtime::ShaderChannelAudioSpectrum)
                    texture = update_runtime_shader_audio_texture(pipeline_frame);
                glActiveTexture(GL_TEXTURE0 + channel_index);
                glBindTexture(GL_TEXTURE_2D, texture);
                char uniform_name[24] = {};
                snprintf(uniform_name, sizeof(uniform_name), "iChannel%d", channel_index);
                rev::shader::SetInt(pass_state.program,
                                    rev::shader::GetUniformLocation(pass_state.program, uniform_name), channel_index);
            }
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            pass_state.front = destination;
        }

        RuntimePipelinePassState& image = state.passes[rev::runtime::ShaderPassImage];
        if (!pipeline.passes[rev::runtime::ShaderPassImage].enabled) return false;
        glBindFramebuffer_rt(0x8D40, scene_fbo_ready ? scene_fbo : 0);
        glViewport(0, 0, config.width, config.height);
        if (blend_layer) {
            glEnable(GL_BLEND);
            ApplyShaderLayerBlendMode(blend_mode, opacity);
        } else if (opacity < 0.9999f) {
            // A reduced source alpha has no visual effect when blending is
            // disabled. Alpha-composite the bottom pipeline layer so authored
            // opacity curves and fade envelopes can fade it against black.
            glEnable(GL_BLEND);
            ApplyShaderLayerBlendMode(0, opacity);
        } else {
            glDisable(GL_BLEND);
        }
        rev::shader::Use(sprite_shader);
        const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
        rev::shader::SetVec2(sprite_shader, uniforms.position, 0.0f, 0.0f);
        rev::shader::SetVec2(sprite_shader, uniforms.size, 1.0f, 1.0f);
        rev::shader::SetFloat(sprite_shader, uniforms.rotation, 0.0f);
        rev::shader::SetFloat(sprite_shader, uniforms.opacity, opacity);
        rev::shader::SetVec3(sprite_shader, uniforms.color, 1.0f, 1.0f, 1.0f);
        rev::shader::SetVec4(sprite_shader, uniforms.uv_rect, 0.0f, 0.0f, 1.0f, 1.0f);
        rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 0.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, image.textures[image.front]);
        rev::shader::SetInt(sprite_shader, uniforms.texture, 0);
        if (asset_fx) ApplySpriteAssetFx(sprite_shader, *asset_fx, curves, curve_count, asset_fx_time);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        // Restore the shared sprite shader's atlas/image convention after
        // sampling the pipeline render target with inverted V coordinates.
        rev::shader::SetFloat(sprite_shader,
                              rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
        return true;
    };

    rev::shader::Program* post_shader = nullptr;
    if (scene_fbo_ready) {
        post_shader = rev::shader::CompileFromSource(vertex_shader, GetRuntimePostEffectFragmentSource());
        if (!post_shader) {
            printf("WARNING: Post shader failed to compile; effects disabled\n");
        }
    }

    // Compile mesh shader
#if HIMYM_USE_MESH
    rev::shader::Program* mesh_shader = nullptr;
    rev::shader::Program* environment_background_shader = nullptr;
    unsigned int environment_texture = 0;
    rev::mesh::ShadowMap mesh_shadow = {};
    rev::mesh::Mesh* mesh_objs[kMaxMeshCues] = {};
    if (has_mesh) {
        mesh_shader = rev::shader::CompileFromSource(mesh_vertex_shader_src, mesh_fragment_shader_src);
        if (!mesh_shader) {
            printf("ERROR: Mesh shader failed to compile\n");
        } else {
            LOGV("Mesh shader OK\n");
#ifdef HIMYM_HIGH_DETAIL_RENDER
            rev::runtime::HdrImage environment_image = {};
            bool environment_loaded = false;
            if (playback_settings.environment.enabled) {
#ifdef HIMYM_PACKED_ASSETS
                const rev::pack::PackedAsset* environment_asset = rev::pack::GetPackedAsset(
                    playback_settings.environment.asset_key, kPackedAssets, kPackedAssetCount);
                if (environment_asset) environment_loaded = rev::runtime::DecodeRadianceHdr(
                    environment_asset->data, environment_asset->size, &environment_image);
#else
                environment_loaded = rev::runtime::LoadRadianceHdr(
                    playback_settings.environment.asset_path, &environment_image);
#endif
            }
            if (environment_loaded) {
                glGenTextures(1, &environment_texture);
                glActiveTexture(0x84C6); // GL_TEXTURE6
                glBindTexture(GL_TEXTURE_2D, environment_texture);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703); // GL_LINEAR_MIPMAP_LINEAR
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, 0x881B, environment_image.width, environment_image.height,
                             0, GL_RGB, GL_FLOAT, environment_image.pixels);
                typedef void (APIENTRY *GenerateMipmapProc)(unsigned int);
                auto generate_mipmap = (GenerateMipmapProc)rev::platform::GetProcAddress("glGenerateMipmap");
                if (generate_mipmap) generate_mipmap(GL_TEXTURE_2D);
            }
            rev::runtime::FreeHdrImage(&environment_image);
            rev::shader::Use(mesh_shader);
            rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_environment_map"), 6);
            rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_environment_enabled"), environment_texture ? 1 : 0);
            rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_environment_intensity"), playback_settings.environment.intensity);
            rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_environment_rotation"), playback_settings.environment.rotation_degrees * 0.01745329252f);
            rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_environment_max_lod"), environment_texture ? 10.0f : 0.0f);
            if (playback_settings.environment.background_visible) {
                environment_background_shader = rev::shader::CompileFromSource(vertex_shader, environment_background_fragment_shader);
            }
#endif
        }

        for (int mi = 0; mi < mesh_cue_count; ++mi) {
            MeshCue& mesh_cue = mesh_cues[mi];
            rev::mesh::Mesh* mesh_obj = nullptr;
            float size  = mesh_cue.mesh_size  > 0.0f ? mesh_cue.mesh_size  : 1.0f;
            float param = mesh_cue.mesh_param > 0.0f ? mesh_cue.mesh_param : 16.0f;
            switch (mesh_cue.mesh_type) {
                case 0: mesh_obj = rev::mesh::CreateCube(size); break;
                case 1: mesh_obj = rev::mesh::CreateSphere(size, (int)param); break;
                case 2: mesh_obj = rev::mesh::CreatePlane(size, param > 0.0f ? param : size); break;
                case 3: mesh_obj = rev::mesh::CreateTorus(size, param > 0.0f ? param : 0.3f, 32, 16); break;
                case 4: {
                    // External glTF/GLB — loaded via rev_gltf
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
#ifdef HIMYM_PACKED_ASSETS
                    {
                        const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(
                            mesh_cue.asset_key, kPackedAssets, kPackedAssetCount);
                        if (pa) {
                            // Extract textures to current directory (project workspace when launched by editor)
                            rev::gltf::ImportResult* ir = rev::gltf::LoadMeshFromMemory(pa->data, pa->size, ".");
                            if (ir && ir->ok) {
                                mesh_obj = ir->mesh;
                                ir->mesh = nullptr;

                                if (mesh_obj) {
                                    mesh_obj->has_imported_light = ir->has_light;
                                    mesh_obj->imported_light_pos[0] = ir->light_pos[0];
                                    mesh_obj->imported_light_pos[1] = ir->light_pos[1];
                                    mesh_obj->imported_light_pos[2] = ir->light_pos[2];
                                    memcpy(mesh_obj->imported_light_direction, ir->light_direction, sizeof(ir->light_direction));
                                    mesh_obj->imported_light_type = ir->light_type;
                                    mesh_obj->imported_light_node_index = ir->light_node_index;
                                    mesh_obj->emissive_color[0] = ir->material.emissive[0];
                                    mesh_obj->emissive_color[1] = ir->material.emissive[1];
                                    mesh_obj->emissive_color[2] = ir->material.emissive[2];
                                    mesh_obj->emissive_strength = ir->material.emissive_strength;
                                }

                                // Load base color texture if present
                                if (ir->material.base_color_texture[0] != '\0') {
                                    rev::runtime::ImageTexture tex{};
                                    if (rev::runtime::LoadImageTexture(ir->material.base_color_texture, &tex)) {
                                        mesh_obj->base_color_texture = tex.texture_id;
                                        LOGV("Loaded mesh texture (packed): %s\n", ir->material.base_color_texture);
                                    } else {
                                        LOGV("Failed to load texture (packed): %s\n", ir->material.base_color_texture);
                                    }
                                }

                                // Load all glTF material textures and assign per slot.
                                if (mesh_obj && ir->material_count > 0 && ir->materials) {
                                    unsigned int* material_textures = new unsigned int[ir->material_count];
                                    memset(material_textures, 0, sizeof(unsigned int) * ir->material_count);
                                    for (int mat_i = 0; mat_i < ir->material_count; ++mat_i) {
                                        const char* tex_path = ir->materials[mat_i].base_color_texture;
                                        if (tex_path[0] == '\0') continue;
                                        rev::runtime::ImageTexture tex{};
                                        if (rev::runtime::LoadImageTexture(tex_path, &tex)) {
                                            rev::runtime::SetImageTextureWrap(tex.texture_id,
                                                ir->materials[mat_i].base_color_wrap_s,
                                                ir->materials[mat_i].base_color_wrap_t);
                                            material_textures[mat_i] = tex.texture_id;
                                        }
                                    }
                                    for (uint32_t si = 0; si < mesh_obj->material_slot_count; ++si) {
                                        rev::mesh::MaterialSlot& slot = mesh_obj->material_slots[si];
                                        if (slot.material_index >= 0 && slot.material_index < ir->material_count) {
                                            slot.base_color_texture = material_textures[slot.material_index];
                                        }
                                    }
                                    delete[] material_textures;
                                }
                                rev::gltf::ConnectMaterialTextures(ir, mesh_obj, LoadGltfMaterialTexture);

                                // Transfer animations to mesh
                                if (ir->animation_count > 0) {
                                    mesh_obj->animation_data = ir->animations;
                                    mesh_obj->animation_count = ir->animation_count;
                                    mesh_obj->current_animation = 0;  // Start first animation
                                    mesh_obj->animation_time = 0.0f;
                                    mesh_obj->animation_speed = 1.0f;
                                    mesh_obj->animation_loop = true;
                                    ir->animations = nullptr;  // Transfer ownership
                                    LOGV("glTF loaded (packed): %s with %d animations\n", mesh_cue.asset_key, ir->animation_count);
                                } else {
                                    LOGV("glTF loaded (packed): %s\n", mesh_cue.asset_key);
                                }
                            } else {
                                printf("glTF load failed (packed): %s\n", (ir ? ir->error : "null result"));
                                mesh_obj = rev::mesh::CreateCube(1.0f);
                            }
                            if (ir) rev::gltf::FreeImportResult(ir);
                        } else {
                            printf("Packed mesh asset not found: %s — using cube fallback\n", mesh_cue.asset_key);
                            mesh_obj = rev::mesh::CreateCube(1.0f);
                        }
                    }
#else
                    {
                        char resolved_mesh_path[512] = {};
                        ResolveRuntimeAssetPath(mesh_cue.asset_path, cues_path,
                                                resolved_mesh_path, sizeof(resolved_mesh_path));

                        // Extract textures to the same directory as the mesh file
                        char mesh_dir[512] = {};
                        strncpy_s(mesh_dir, resolved_mesh_path, sizeof(mesh_dir) - 1);
                        char* last_slash = strrchr(mesh_dir, '\\');
                        if (!last_slash) last_slash = strrchr(mesh_dir, '/');
                        if (last_slash) *last_slash = '\0'; else mesh_dir[0] = '\0';

                        rev::gltf::ImportResult* ir = rev::gltf::LoadMesh(resolved_mesh_path, mesh_dir[0] ? mesh_dir : ".");
                        if (ir && ir->ok) {
                            mesh_obj = ir->mesh;
                            ir->mesh = nullptr;

                            if (mesh_obj) {
                                mesh_obj->has_imported_light = ir->has_light;
                                mesh_obj->imported_light_pos[0] = ir->light_pos[0];
                                mesh_obj->imported_light_pos[1] = ir->light_pos[1];
                                mesh_obj->imported_light_pos[2] = ir->light_pos[2];
                                memcpy(mesh_obj->imported_light_direction, ir->light_direction, sizeof(ir->light_direction));
                                mesh_obj->imported_light_type = ir->light_type;
                                mesh_obj->imported_light_node_index = ir->light_node_index;
                                mesh_obj->emissive_color[0] = ir->material.emissive[0];
                                mesh_obj->emissive_color[1] = ir->material.emissive[1];
                                mesh_obj->emissive_color[2] = ir->material.emissive[2];
                                mesh_obj->emissive_strength = ir->material.emissive_strength;
                            }

                            // Load base color texture if present
                            if (ir->material.base_color_texture[0] != '\0') {
                                rev::runtime::ImageTexture tex{};
                                if (rev::runtime::LoadImageTexture(ir->material.base_color_texture, &tex)) {
                                    mesh_obj->base_color_texture = tex.texture_id;
                                    LOGV("Loaded mesh texture: %s\n", ir->material.base_color_texture);
                                }
                            }

                            // Load all glTF material textures and assign per slot.
                            if (mesh_obj && ir->material_count > 0 && ir->materials) {
                                unsigned int* material_textures = new unsigned int[ir->material_count];
                                memset(material_textures, 0, sizeof(unsigned int) * ir->material_count);
                                for (int mat_i = 0; mat_i < ir->material_count; ++mat_i) {
                                    const char* tex_path = ir->materials[mat_i].base_color_texture;
                                    if (tex_path[0] == '\0') continue;
                                    rev::runtime::ImageTexture tex{};
                                    if (rev::runtime::LoadImageTexture(tex_path, &tex)) {
                                        rev::runtime::SetImageTextureWrap(tex.texture_id,
                                            ir->materials[mat_i].base_color_wrap_s,
                                            ir->materials[mat_i].base_color_wrap_t);
                                        material_textures[mat_i] = tex.texture_id;
                                    }
                                }
                                for (uint32_t si = 0; si < mesh_obj->material_slot_count; ++si) {
                                    rev::mesh::MaterialSlot& slot = mesh_obj->material_slots[si];
                                    if (slot.material_index >= 0 && slot.material_index < ir->material_count) {
                                        slot.base_color_texture = material_textures[slot.material_index];
                                    }
                                }
                                delete[] material_textures;
                            }
                            rev::gltf::ConnectMaterialTextures(ir, mesh_obj, LoadGltfMaterialTexture);

                            // Transfer animations to mesh
                            if (ir->animation_count > 0) {
                                mesh_obj->animation_data = ir->animations;
                                mesh_obj->animation_count = ir->animation_count;
                                mesh_obj->current_animation = 0;  // Start first animation
                                mesh_obj->animation_time = 0.0f;
                                mesh_obj->animation_speed = 1.0f;
                                mesh_obj->animation_loop = true;
                                ir->animations = nullptr;  // Transfer ownership
                                LOGV("glTF loaded: %s with %d animations\n", resolved_mesh_path, ir->animation_count);
                            } else {
                                LOGV("glTF loaded: %s\n", resolved_mesh_path);
                            }
                        } else {
                            printf("glTF load failed: %s\n", (ir ? ir->error : "null result"));
                            mesh_obj = rev::mesh::CreateCube(1.0f);
                        }
                        if (ir) rev::gltf::FreeImportResult(ir);
                    }
#endif
#else
                    printf("mesh_type=4 (glTF) not available in this build — using cube fallback\n");
                    mesh_obj = rev::mesh::CreateCube(1.0f);
#endif
                    break;
                }
                default: mesh_obj = rev::mesh::CreateCube(1.0f); break;
            }
            if (mesh_obj) {
                rev::mesh::UploadToGPU(mesh_obj);
                mesh_objs[mi] = mesh_obj;
                LOGV("Mesh created [%d]: type=%d size=%.2f\n", mi, mesh_cue.mesh_type, size);
            }
        }
    }
#endif
    
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
    struct LoadedMusicPlayer {
        MusicCue cue;
        rev::music::Player* player;
    };
    LoadedMusicPlayer music_players[kMaxMusicCues] = {};
    int loaded_music_player_count = 0;

    for (int mi = 0; mi < music_cue_count && mi < kMaxMusicCues; ++mi) {
        const MusicCue& cue = music_cues[mi];
        if (cue.asset_key[0] == '\0') {
            continue;
        }

        rev::music::Player* player = nullptr;
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(cue.asset_key, kPackedAssets, kPackedAssetCount);
        if (pa) {
            player = rev::music::CreatePlayer(pa->data, (long)pa->size, cue.asset_key);
            if (player) {
                LOGV("Loaded music cue %d (packed): %s\n", mi, cue.asset_key);
            }
        } else {
            printf("WARNING: Packed music asset not found: %s\n", cue.asset_key);
        }
#else
        char music_path[512] = {};
    ResolveRuntimeAssetPath(cue.asset_path, cues_path, music_path, sizeof(music_path));

        FILE* xm_file = nullptr;
        fopen_s(&xm_file, music_path, "rb");
        if (xm_file) {
            fseek(xm_file, 0, SEEK_END);
            long xm_size = ftell(xm_file);
            fseek(xm_file, 0, SEEK_SET);

            if (xm_size > 0) {
                unsigned char* xm_data = new unsigned char[xm_size];
                fread(xm_data, 1, xm_size, xm_file);
                fclose(xm_file);
                xm_file = nullptr;

                player = rev::music::CreatePlayer(xm_data, xm_size, cue.asset_path);
                delete[] xm_data;
            }
        }
        if (xm_file) {
            fclose(xm_file);
        }

        if (player) {
            LOGV("Loaded music cue %d: %s (start: %.2f, end: %.2f)\n",
                 mi, cue.asset_key, cue.cue_start, cue.cue_end);
        } else {
            printf("WARNING: Failed to load music cue %d: %s\n", mi, cue.asset_path);
        }
#endif

        if (player) {
            rev::music::SetAudioEffects(player, &playback_settings.audio_effects);
            music_players[loaded_music_player_count].cue = cue;
            music_players[loaded_music_player_count].player = player;
            ++loaded_music_player_count;
        }
    }
#endif
    
    // Load image texture
    // Load image textures for all image cues
    for (int ii = 0; ii < image_cue_count; ++ii) {
        ImageCue& image_cue = image_cues[ii];
        if (image_cue.asset_key[0] == '\0') continue;
#ifdef HIMYM_PACKED_ASSETS
        const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(image_cue.asset_key, kPackedAssets, kPackedAssetCount);
        if (pa) {
            if (LoadImageTextureFromMemory(pa->data, pa->size, &image_texes[ii])) {
                image_loaded[ii] = true;
                image_frame_counts[ii] = rev::runtime::GetImageFrameCountFromMemory(pa->data, pa->size);
                LOGV("Image loaded (packed) [%d]: %s %dx%d\n", ii, image_cue.asset_key, image_texes[ii].width, image_texes[ii].height);
                if (g_logfile) {
                    fprintf(g_logfile, "Image loaded (packed) [%d]: %s %dx%d\n",
                            ii, image_cue.asset_key, image_texes[ii].width, image_texes[ii].height);
                    fflush(g_logfile);
                }
            } else {
                printf("FAILED to decode embedded image [%d]: %s\n", ii, image_cue.asset_key);
            }
        }
        if (!image_loaded[ii] && !pa) {
            printf("Embedded image asset not found [%d]: %s\n", ii, image_cue.asset_key);
        }
#else
        char image_path[512];
    ResolveRuntimeAssetPath(image_cue.asset_path, cues_path, image_path, sizeof(image_path));
        strncpy_s(image_runtime_paths[ii], image_path, _TRUNCATE);
        LOGV("Loading image [%d]: %s\n", ii, image_path);
        if (LoadImageTexture(image_path, &image_texes[ii])) {
            image_loaded[ii] = true;
            image_frame_counts[ii] = rev::runtime::GetImageFrameCount(image_path);
            LOGV("  -> %dx%d, show at %.1f-%.1fs\n",
                 image_texes[ii].width, image_texes[ii].height,
                 image_cue.cue_start, image_cue.cue_end);
        } else {
            printf("FAILED to load image [%d]: %s\n", ii, image_path);
        }
#endif
        if (image_cue.asset_fx.reveal.enabled && image_cue.asset_fx.reveal.type == rev::runtime::RevealEffectMaskTexture &&
            image_cue.asset_fx.reveal.mask_asset_key[0]) {
#ifdef HIMYM_PACKED_ASSETS
            const rev::pack::PackedAsset* mask_pa = rev::pack::GetPackedAsset(
                image_cue.asset_fx.reveal.mask_asset_key, kPackedAssets, kPackedAssetCount);
            if (mask_pa) LoadImageTextureFromMemory(mask_pa->data, mask_pa->size, &reveal_mask_texes[ii]);
#else
            char mask_path[512] = {};
            ResolveRuntimeAssetPath(image_cue.asset_fx.reveal.mask_asset_path, cues_path, mask_path, sizeof(mask_path));
            LoadImageTexture(mask_path, &reveal_mask_texes[ii]);
#endif
        }
    }
    
    // Prepare text textures for all text cues
    for (int ti = 0; ti < text_cue_count; ++ti) {
        TextCue& text_cue = text_cues[ti];
        if (text_cue.text[0] == '\0') {
            continue;
        }

        LOGV("\nPreparing text cue [%d]: \"%s\"\n", ti, text_cue.text);
        text_force_baked[ti] = (text_cue.bake_mode == 1);
        bool atlas_loaded = false;
#ifdef HIMYM_PACKED_ASSETS
        if (text_cue.glyph_atlas_key[0] != '\0' && text_cue.glyph_meta_key[0] != '\0') {
            const rev::pack::PackedAsset* atlas_asset = rev::pack::GetPackedAsset(
                text_cue.glyph_atlas_key, kPackedAssets, kPackedAssetCount);
            const rev::pack::PackedAsset* meta_asset = rev::pack::GetPackedAsset(
                text_cue.glyph_meta_key, kPackedAssets, kPackedAssetCount);
            if (atlas_asset && meta_asset) {
                atlas_loaded = LoadTextGlyphAtlasFromMemory(
                    atlas_asset->data, atlas_asset->size,
                    meta_asset->data, meta_asset->size,
                    &text_atlases[ti]);
                LOGV("Text glyph atlas [%d] %s\n", ti, atlas_loaded ? "loaded (packed)" : "failed to load (packed)");
            }
        }
#else
        if (!text_force_baked[ti]) {
            CreateTextGlyphAtlas(text_cue.font_name, text_cue.size, &text_atlases[ti]);
            atlas_loaded = text_atlases[ti].texture_id != 0;
        }
#endif
        bool has_color_curve = (text_cue.curve_color_r >= 0 || text_cue.curve_color_g >= 0 || text_cue.curve_color_b >= 0);
        bool requires_dynamic_text = ((!text_force_baked[ti]) && (text_cue.effect_type >= 3)) || has_color_curve;

        bool baked_loaded = false;
        if (text_cue.baked_asset_key[0] != '\0') {
    #ifdef HIMYM_PACKED_ASSETS
            const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(text_cue.baked_asset_key, kPackedAssets, kPackedAssetCount);
            if (pa && LoadImageTextureFromMemory(pa->data, pa->size, &text_texes[ti])) {
            baked_loaded = true;
            LOGV("Text fallback loaded (packed): %s %dx%d\n",
                 text_cue.baked_asset_key, text_texes[ti].width, text_texes[ti].height);
            }
    #else
            if (text_cue.baked_asset_path[0] != '\0') {
            char baked_path[512] = {};
            ResolveRuntimeAssetPath(text_cue.baked_asset_path, cues_path, baked_path, sizeof(baked_path));
            baked_loaded = LoadImageTexture(baked_path, &text_texes[ti]);
            }
    #endif
        }

        if (!requires_dynamic_text) {
            if (text_cue.baked_asset_key[0] != '\0') {
#ifdef HIMYM_PACKED_ASSETS
                const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(text_cue.baked_asset_key, kPackedAssets, kPackedAssetCount);
            if (!baked_loaded && pa && LoadImageTextureFromMemory(pa->data, pa->size, &text_texes[ti])) {
                    baked_loaded = true;
                    LOGV("Text baked image loaded (packed): %s %dx%d\n",
                         text_cue.baked_asset_key, text_texes[ti].width, text_texes[ti].height);
                }
#else
                if (text_cue.baked_asset_path[0] != '\0') {
                    char baked_path[512] = {};
                    ResolveRuntimeAssetPath(text_cue.baked_asset_path, cues_path, baked_path, sizeof(baked_path));
                    if (!baked_loaded && LoadImageTexture(baked_path, &text_texes[ti])) {
                        baked_loaded = true;
                        LOGV("Text baked image loaded: %s %dx%d\n",
                             baked_path, text_texes[ti].width, text_texes[ti].height);
                    }
                }
#endif
            }

            if (!baked_loaded) {
#ifdef HIMYM_PACKED_ASSETS
                if (text_force_baked[ti]) {
                    printf("Embedded baked text asset not found [%d]: %s\n", ti, text_cue.baked_asset_key);
                }
#else
                if (RenderTextToTexture(text_cue.text, text_cue.font_name, text_cue.size,
                                        text_cue.color.r, text_cue.color.g, text_cue.color.b, &text_texes[ti])) {
                    LOGV("Text rendered (fallback): %dx%d, will show at %.1f-%.1fs\n",
                         text_texes[ti].width, text_texes[ti].height,
                         text_cue.cue_start, text_cue.cue_end);
                    baked_loaded = true;
                } else {
                    printf("FAILED to render text cue %d\n", ti);
                }
#endif
            }

            text_loaded[ti] = baked_loaded;
            if (text_force_baked[ti]) {
                LOGV("Text cue [%d] uses forced baked mode\n", ti);
            }
            if (has_color_curve && text_force_baked[ti]) {
                LOGV("Text cue [%d] has color curves and will still render dynamically in runtime\n", ti);
            }
        } else {
            // Dynamic glyphs are preferred; the exported full-text image remains a fallback.
            text_loaded[ti] = baked_loaded || atlas_loaded;
            LOGV("Text cue [%d] effect mode %d renders dynamically per frame\n", ti, text_cue.effect_type);
        }
    }

    // Prepare scroll text textures when baked mode is enabled.
    for (int si = 0; si < scroll_text_cue_count; ++si) {
        ScrollTextCue& scroll_cue = scroll_text_cues[si];
        if (scroll_cue.text[0] == '\0') continue;

        scroll_text_force_baked[si] = (scroll_cue.bake_mode == 1);
        bool atlas_loaded = false;
#ifdef HIMYM_PACKED_ASSETS
        if (!scroll_text_force_baked[si] &&
            scroll_cue.glyph_atlas_key[0] != '\0' && scroll_cue.glyph_meta_key[0] != '\0') {
            const rev::pack::PackedAsset* atlas_asset = rev::pack::GetPackedAsset(
                scroll_cue.glyph_atlas_key, kPackedAssets, kPackedAssetCount);
            const rev::pack::PackedAsset* meta_asset = rev::pack::GetPackedAsset(
                scroll_cue.glyph_meta_key, kPackedAssets, kPackedAssetCount);
            if (atlas_asset && meta_asset) {
                atlas_loaded = LoadTextGlyphAtlasFromMemory(
                    atlas_asset->data, atlas_asset->size,
                    meta_asset->data, meta_asset->size,
                    &scroll_text_atlases[si]);
                LOGV("Scroll glyph atlas [%d] %s\n", si, atlas_loaded ? "loaded (packed)" : "failed to load (packed)");
            }
        }
#endif
        if (!atlas_loaded) {
    #ifndef HIMYM_PACKED_ASSETS
        if (!scroll_text_force_baked[si]) {
            CreateTextGlyphAtlas(scroll_cue.font_name, scroll_cue.size, &scroll_text_atlases[si]);
        }
    #endif
        }
        if (scroll_text_atlases[si].texture_id != 0 || !scroll_text_force_baked[si]) continue;

        bool baked_loaded = false;
        if (scroll_cue.baked_asset_key[0] != '\0') {
#ifdef HIMYM_PACKED_ASSETS
            const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(scroll_cue.baked_asset_key, kPackedAssets, kPackedAssetCount);
            if (pa && LoadImageTextureFromMemory(pa->data, pa->size, &scroll_text_texes[si])) {
                baked_loaded = true;
                LOGV("Scroll baked image loaded (packed): %s %dx%d\n",
                     scroll_cue.baked_asset_key, scroll_text_texes[si].width, scroll_text_texes[si].height);
            }
#else
            if (scroll_cue.baked_asset_path[0] != '\0') {
                char baked_path[512] = {};
                ResolveRuntimeAssetPath(scroll_cue.baked_asset_path, cues_path, baked_path, sizeof(baked_path));
                if (LoadImageTexture(baked_path, &scroll_text_texes[si])) {
                    baked_loaded = true;
                    LOGV("Scroll baked image loaded: %s %dx%d\n",
                         baked_path, scroll_text_texes[si].width, scroll_text_texes[si].height);
                }
            }
#endif
        }

        scroll_text_loaded[si] = baked_loaded;
        if (!baked_loaded) {
            LOGV("Scroll cue [%d] baked mode enabled but baked texture missing, falling back to dynamic render\n", si);
        }
    }

    // Warm-up prerender: touch all major render paths before playback starts.
    // This helps avoid first-frame hitches from late GL driver/setup work.
    {
        const int kWarmupFrames = 2;
        const double warmup_begin = rev::platform::GetTime();

        typedef void (APIENTRY *PFNGLUNIFORMMATRIX4FVPROC)(int, int, unsigned char, const float*);
        typedef void (APIENTRY *PFNGLUNIFORM4FVPROC)(int, int, const float*);
        auto glUniformMatrix4fv_fn = (PFNGLUNIFORMMATRIX4FVPROC)wglGetProcAddress("glUniformMatrix4fv");
        auto glUniform4fv_fn = (PFNGLUNIFORM4FVPROC)wglGetProcAddress("glUniform4fv");

        for (int wf = 0; wf < kWarmupFrames; ++wf) {
            int ww = window->win_width  > 0 ? window->win_width  : config.width;
            int wh = window->win_height > 0 ? window->win_height : config.height;
            glViewport(0, 0, ww, wh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glBindVertexArray(vao);

            // Warm all shader scene programs once.
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glDisable(GL_BLEND);
            for (int si = 0; si < shader_cue_count; ++si) {
                ShaderProgramState* shader_state = get_shader_program(shader_cues[si].shader_scene_id);
                if (!shader_state) continue;
                rev::shader::Use(shader_state->prog);
                if (shader_state->u_time >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_time, 0.0f);
                }
                if (shader_state->u_resolution >= 0) {
                    rev::shader::SetVec2(shader_state->prog, shader_state->u_resolution,
                                         static_cast<float>(config.width),
                                         static_cast<float>(config.height));
                }
                if (shader_state->i_resolution >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->i_resolution,
                                         static_cast<float>(config.width),
                                         static_cast<float>(config.height), 1.0f);
                }
                if (shader_state->i_time >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->i_time, 0.0f);
                if (shader_state->i_time_delta >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->i_time_delta, 0.0f);
                if (shader_state->i_frame >= 0) rev::shader::SetInt(shader_state->prog, shader_state->i_frame, 0);
                if (shader_state->i_mouse >= 0) {
                    int mouse_x = 0, mouse_y = 0;
                    rev::platform::GetMousePosition(window, &mouse_x, &mouse_y);
                    rev::shader::SetVec4(shader_state->prog, shader_state->i_mouse,
                                         static_cast<float>(mouse_x),
                                         static_cast<float>(config.height - mouse_y), 0.0f, 0.0f);
                }
                for (int channel = 0; channel < 4; ++channel) {
                    if (shader_state->i_channels[channel] >= 0)
                        rev::shader::SetInt(shader_state->prog, shader_state->i_channels[channel], 4 + channel);
                }
                if (shader_state->u_palette_low >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_low,
                                         shader_cues[si].palette_low[0], shader_cues[si].palette_low[1], shader_cues[si].palette_low[2]);
                }
                if (shader_state->u_palette_mid >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_mid,
                                         shader_cues[si].palette_mid[0], shader_cues[si].palette_mid[1], shader_cues[si].palette_mid[2]);
                }
                if (shader_state->u_palette_high >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_high,
                                         shader_cues[si].palette_high[0], shader_cues[si].palette_high[1], shader_cues[si].palette_high[2]);
                }
                if (shader_state->u_speed >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_speed, shader_cues[si].speed);
                if (shader_state->u_intensity >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_intensity, shader_cues[si].intensity);
                if (shader_state->u_warp >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_warp, shader_cues[si].warp);
                if (shader_state->u_exposure_base >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_exposure_base, shader_cues[si].exposure_base);
                if (shader_state->u_fade_base >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_fade_base, shader_cues[si].fade_base);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }

            // Warm sprite path with loaded image/text textures.
            if (sprite_shader) {
                rev::shader::Use(sprite_shader);
                int u_pos = rev::shader::GetUniformLocation(sprite_shader, "u_position");
                int u_sz  = rev::shader::GetUniformLocation(sprite_shader, "u_size");
            rev::shader::Use(sprite_shader);
            rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
                int u_tex = rev::shader::GetUniformLocation(sprite_shader, "u_texture");
                int u_opa = rev::shader::GetUniformLocation(sprite_shader, "u_opacity");
                if (u_pos >= 0) rev::shader::SetVec2(sprite_shader, u_pos, -0.95f, -0.95f);
                if (u_sz >= 0) rev::shader::SetVec2(sprite_shader, u_sz, 0.05f, 0.05f);
                if (u_tex >= 0) rev::shader::SetInt(sprite_shader, u_tex, 0);
                if (u_opa >= 0) rev::shader::SetFloat(sprite_shader, u_opa, 1.0f);

                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                if (glActiveTexture) glActiveTexture(GL_TEXTURE0);

                for (int ii = 0; ii < image_cue_count; ++ii) {
                    if (!image_loaded[ii] || image_texes[ii].texture_id == 0) continue;
                    glBindTexture(GL_TEXTURE_2D, image_texes[ii].texture_id);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }
                for (int ti = 0; ti < text_cue_count; ++ti) {
                    if (!text_loaded[ti] || text_texes[ti].texture_id == 0) continue;
                    glBindTexture(GL_TEXTURE_2D, text_texes[ti].texture_id);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }

                glDisable(GL_BLEND);
            }

            // Warm mesh path (including per-slot materials/textures).
#if HIMYM_USE_MESH
            if (mesh_shader && has_mesh) {
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                rev::shader::Use(mesh_shader);

                float aspect = (float)config.width / (float)config.height;
                float eye[3]    = {0.0f, 0.0f, 5.0f};
                float center[3] = {0.0f, 0.0f, 0.0f};
                float up_v[3]   = {0.0f, 1.0f, 0.0f};
                float view_mat[16], proj_mat[16], model_mat[16];
                Mat4LookAt(view_mat, eye, center, up_v);

                int loc_model = rev::shader::GetUniformLocation(mesh_shader, "u_model");
                int loc_view = rev::shader::GetUniformLocation(mesh_shader, "u_view");
                int loc_proj = rev::shader::GetUniformLocation(mesh_shader, "u_projection");
                int loc_light = rev::shader::GetUniformLocation(mesh_shader, "u_light_pos");
                int loc_vpos = rev::shader::GetUniformLocation(mesh_shader, "u_view_pos");
                int loc_color = rev::shader::GetUniformLocation(mesh_shader, "u_color");
                int loc_metal = rev::shader::GetUniformLocation(mesh_shader, "u_metallic");
                int loc_rough = rev::shader::GetUniformLocation(mesh_shader, "u_roughness");
                int loc_emissive_color = rev::shader::GetUniformLocation(mesh_shader, "u_emissive_color");
                int loc_emissive_strength = rev::shader::GetUniformLocation(mesh_shader, "u_emissive_strength");
                int loc_has_tex = rev::shader::GetUniformLocation(mesh_shader, "u_has_texture");
                int loc_tex = rev::shader::GetUniformLocation(mesh_shader, "u_base_color_texture");

                if (glUniformMatrix4fv_fn && loc_view >= 0) glUniformMatrix4fv_fn(loc_view, 1, 0, view_mat);
                if (loc_vpos >= 0) rev::shader::SetVec3(mesh_shader, loc_vpos, eye[0], eye[1], eye[2]);

                for (int mi = 0; mi < mesh_cue_count; ++mi) {
                    MeshCue& mesh_cue = mesh_cues[mi];
                    rev::mesh::Mesh* mesh_obj = mesh_objs[mi];
                    if (!mesh_obj) continue;

                    float fov_deg = (mesh_cue.fov_deg > 0.0f) ? mesh_cue.fov_deg : 45.0f;
                    Mat4Perspective(proj_mat, fov_deg * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
                    if (glUniformMatrix4fv_fn && loc_proj >= 0) glUniformMatrix4fv_fn(loc_proj, 1, 0, proj_mat);

                    if (mesh_cue.cull_mode == 1) {
                        glEnable(GL_CULL_FACE);
                        glCullFace(GL_BACK);
                    } else if (mesh_cue.cull_mode == 2) {
                        glEnable(GL_CULL_FACE);
                        glCullFace(GL_FRONT);
                    } else {
                        glDisable(GL_CULL_FACE);
                    }

                    float camera_eye[3] = {0.0f, 0.0f, 5.0f};
                    float camera_center[3] = {0.0f, 0.0f, 0.0f};
                    float camera_up[3] = {0.0f, 1.0f, 0.0f};
                    float camera_fov_deg = mesh_cue.fov_deg > 0.0f ? mesh_cue.fov_deg : 45.0f;
                    float* node_delta_mats = nullptr;
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
                    if (mesh_obj->animation_data && mesh_obj->animation_count > 0 &&
                        mesh_obj->imported_nodes && mesh_obj->imported_node_count > 0) {
                        rev::gltf::Animation* anims = (rev::gltf::Animation*)mesh_obj->animation_data;
                        float anim_time = 0.0f;
                        node_delta_mats = new float[mesh_obj->imported_node_count * 16];
                        if (!rev::gltf::BuildAnimatedNodeDeltaMatricesAll(mesh_obj,
                                                                         anims,
                                                                         mesh_obj->animation_count,
                                                                         anim_time,
                                                                         mesh_obj->animation_loop,
                                                                         node_delta_mats,
                                                                         (int)mesh_obj->imported_node_count)) {
                            delete[] node_delta_mats;
                            node_delta_mats = nullptr;
                        }
                    }
#endif
                    if (mesh_cue.use_imported_camera && mesh_obj->has_imported_camera) {
                        if (mesh_obj->imported_camera_node_index >= 0 &&
                            mesh_obj->imported_camera_node_index < (int)mesh_obj->imported_node_count) {
                            float camera_world[16] = {};
                            const float* base_world = mesh_obj->imported_nodes[mesh_obj->imported_camera_node_index].base_world;
                            if (node_delta_mats) {
                                const float* camera_delta = &node_delta_mats[mesh_obj->imported_camera_node_index * 16];
                                Mat4Multiply(camera_world, camera_delta, base_world);
                            } else {
                                memcpy(camera_world, base_world, sizeof(camera_world));
                            }

                            camera_eye[0] = camera_world[12];
                            camera_eye[1] = camera_world[13];
                            camera_eye[2] = camera_world[14];

                            float forward[3] = {-camera_world[8], -camera_world[9], -camera_world[10]};
                            float forward_len = sqrtf(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
                            if (forward_len > 0.000001f) {
                                forward[0] /= forward_len;
                                forward[1] /= forward_len;
                                forward[2] /= forward_len;
                            }

                            camera_up[0] = camera_world[4];
                            camera_up[1] = camera_world[5];
                            camera_up[2] = camera_world[6];
                            float up_len = sqrtf(camera_up[0] * camera_up[0] + camera_up[1] * camera_up[1] + camera_up[2] * camera_up[2]);
                            if (up_len > 0.000001f) {
                                camera_up[0] /= up_len;
                                camera_up[1] /= up_len;
                                camera_up[2] /= up_len;
                            }

                            camera_center[0] = camera_eye[0] + forward[0];
                            camera_center[1] = camera_eye[1] + forward[1];
                            camera_center[2] = camera_eye[2] + forward[2];
                        } else {
                            camera_eye[0] = mesh_obj->imported_camera_pos[0];
                            camera_eye[1] = mesh_obj->imported_camera_pos[1];
                            camera_eye[2] = mesh_obj->imported_camera_pos[2];
                            camera_center[0] = mesh_obj->imported_camera_target[0];
                            camera_center[1] = mesh_obj->imported_camera_target[1];
                            camera_center[2] = mesh_obj->imported_camera_target[2];
                        }
                        camera_fov_deg = mesh_obj->imported_camera_fov_deg;
                    }
                    if (camera_fov_deg < 1.0f) camera_fov_deg = 1.0f;
                    if (camera_fov_deg > 170.0f) camera_fov_deg = 170.0f;
                    Mat4LookAt(view_mat, camera_eye, camera_center, camera_up);
                    BuildMeshProjection(proj_mat, mesh_obj,
                        mesh_cue.use_imported_camera != 0,
                        camera_fov_deg, aspect);
                    if (glUniformMatrix4fv_fn && loc_view >= 0) glUniformMatrix4fv_fn(loc_view, 1, 0, view_mat);
                    if (glUniformMatrix4fv_fn && loc_proj >= 0) glUniformMatrix4fv_fn(loc_proj, 1, 0, proj_mat);
                    if (loc_vpos >= 0) rev::shader::SetVec3(mesh_shader, loc_vpos, camera_eye[0], camera_eye[1], camera_eye[2]);

                    Mat4Model(model_mat, mesh_cue.pos, mesh_cue.rot, mesh_cue.scale);
                    float light_direction[3] = {-0.45f, -1.0f, -0.35f};
                    const bool imported_light = mesh_cue.use_imported_light && mesh_obj->has_imported_light;
                    const bool directional_light = !imported_light || mesh_obj->imported_light_type == 1;
                    const bool spot_light = imported_light && mesh_obj->imported_light_type == 3;
                    if (imported_light && (directional_light || spot_light)) {
                        memcpy(light_direction, mesh_obj->imported_light_direction, sizeof(light_direction));
                        if (node_delta_mats && mesh_obj->imported_light_node_index >= 0 &&
                            mesh_obj->imported_light_node_index < (int)mesh_obj->imported_node_count) {
                            const float* d = &node_delta_mats[mesh_obj->imported_light_node_index * 16];
                            const float x=light_direction[0], y=light_direction[1], z=light_direction[2];
                            light_direction[0]=d[0]*x+d[4]*y+d[8]*z;
                            light_direction[1]=d[1]*x+d[5]*y+d[9]*z;
                            light_direction[2]=d[2]*x+d[6]*y+d[10]*z;
                        }
                    }
                    if (directional_light) {
                        rev::mesh::RenderDirectionalShadow(&mesh_shadow, mesh_obj, model_mat, light_direction);
                        rev::shader::Use(mesh_shader);
                    }
                    rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_directional"), directional_light ? 1 : 0);
                    rev::shader::SetVec3(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_color"), mesh_obj->imported_light_color[0], mesh_obj->imported_light_color[1], mesh_obj->imported_light_color[2]);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_intensity"), imported_light ? mesh_obj->imported_light_intensity : 1.0f);
                    rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_type"), imported_light ? mesh_obj->imported_light_type : 1);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_range"), mesh_obj->imported_light_range);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_spot_inner"), mesh_obj->imported_light_inner_cone);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_spot_outer"), mesh_obj->imported_light_outer_cone);
                    rev::shader::SetVec3(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_direction"), light_direction[0], light_direction[1], light_direction[2]);
                    if (glUniformMatrix4fv_fn && loc_model >= 0) glUniformMatrix4fv_fn(loc_model, 1, 0, model_mat);

                    float light_pos[3] = {3.0f, 5.0f, 4.0f};
                    if (mesh_cue.use_imported_light && mesh_obj->has_imported_light) {
                        const float* light_delta = nullptr;
                        if (node_delta_mats && mesh_obj->imported_light_node_index >= 0 &&
                            mesh_obj->imported_light_node_index < (int)mesh_obj->imported_node_count) {
                            light_delta = &node_delta_mats[mesh_obj->imported_light_node_index * 16];
                        }
                        if (light_delta) {
                            const float* base_light = mesh_obj->imported_light_pos;
                            light_pos[0] = light_delta[0] * base_light[0] + light_delta[4] * base_light[1] + light_delta[8]  * base_light[2] + light_delta[12];
                            light_pos[1] = light_delta[1] * base_light[0] + light_delta[5] * base_light[1] + light_delta[9]  * base_light[2] + light_delta[13];
                            light_pos[2] = light_delta[2] * base_light[0] + light_delta[6] * base_light[1] + light_delta[10] * base_light[2] + light_delta[14];
                        } else {
                            light_pos[0] = mesh_obj->imported_light_pos[0];
                            light_pos[1] = mesh_obj->imported_light_pos[1];
                            light_pos[2] = mesh_obj->imported_light_pos[2];
                        }
                    }
                    if (loc_light >= 0) rev::shader::SetVec3(mesh_shader, loc_light, light_pos[0], light_pos[1], light_pos[2]);
                    if (spot_light) {
                        rev::mesh::RenderSpotShadow(&mesh_shadow, mesh_obj, model_mat, light_pos,
                            light_direction, mesh_obj->imported_light_outer_cone,
                            mesh_obj->imported_light_range);
                        rev::shader::Use(mesh_shader);
                    }
                    rev::mesh::BindDirectionalShadow((directional_light || spot_light) ? &mesh_shadow : nullptr, mesh_shader);

                    if (loc_metal >= 0) rev::shader::SetFloat(mesh_shader, loc_metal, mesh_cue.metallic);
                    if (loc_rough >= 0) rev::shader::SetFloat(mesh_shader, loc_rough, mesh_cue.roughness);

                    bool rendered_slot = false;
                    for (uint32_t si = 0; si < mesh_obj->material_slot_count; ++si) {
                        const rev::mesh::MaterialSlot& slot = mesh_obj->material_slots[si];
                        if (loc_color >= 0 && glUniform4fv_fn) {
                            float slot_r = (float)((slot.diffuse_color >> 0) & 0xFF) / 255.0f;
                            float slot_g = (float)((slot.diffuse_color >> 8) & 0xFF) / 255.0f;
                            float slot_b = (float)((slot.diffuse_color >> 16) & 0xFF) / 255.0f;
                            float slot_a = (float)((slot.diffuse_color >> 24) & 0xFF) / 255.0f;
                            float col[4] = { mesh_cue.color[0] * slot_r, mesh_cue.color[1] * slot_g, mesh_cue.color[2] * slot_b, mesh_cue.color[3] * slot_a };
                            glUniform4fv_fn(loc_color, 1, col);
                        }
                        if (loc_emissive_color >= 0) {
                            rev::shader::SetVec3(mesh_shader, loc_emissive_color,
                                mesh_cue.emissive_color[0] * slot.emissive_color[0],
                                mesh_cue.emissive_color[1] * slot.emissive_color[1],
                                mesh_cue.emissive_color[2] * slot.emissive_color[2]);
                        }
                        if (loc_emissive_strength >= 0) {
                            rev::shader::SetFloat(mesh_shader, loc_emissive_strength,
                                mesh_cue.emissive_strength * slot.emissive_strength);
                        }
                        unsigned int tex_id = slot.base_color_texture;
                        if (tex_id == 0) tex_id = mesh_obj->base_color_texture;
                        if (tex_id != 0) {
                            glBindTexture(GL_TEXTURE_2D, tex_id);
                            if (loc_tex >= 0) rev::shader::SetInt(mesh_shader, loc_tex, 0);
                            if (loc_has_tex >= 0) rev::shader::SetInt(mesh_shader, loc_has_tex, 1);
                        } else if (loc_has_tex >= 0) {
                            rev::shader::SetInt(mesh_shader, loc_has_tex, 0);
                        }
                        SetMeshNoiseUniforms(mesh_shader, &slot);
                        SetMeshPbrSlot(mesh_shader, slot);
                        rev::mesh::Render(mesh_obj, (int)si);
                        rendered_slot = true;
                    }
                    if (!rendered_slot) {
                        if (loc_color >= 0 && glUniform4fv_fn) {
                            float col[4] = { mesh_cue.color[0], mesh_cue.color[1], mesh_cue.color[2], mesh_cue.color[3] };
                            glUniform4fv_fn(loc_color, 1, col);
                        }
                        if (loc_emissive_color >= 0) {
                            rev::shader::SetVec3(mesh_shader, loc_emissive_color,
                                mesh_cue.emissive_color[0] * mesh_obj->emissive_color[0],
                                mesh_cue.emissive_color[1] * mesh_obj->emissive_color[1],
                                mesh_cue.emissive_color[2] * mesh_obj->emissive_color[2]);
                        }
                        if (loc_emissive_strength >= 0) {
                            rev::shader::SetFloat(mesh_shader, loc_emissive_strength,
                                mesh_cue.emissive_strength * mesh_obj->emissive_strength);
                        }
                        unsigned int tex_id = mesh_obj->base_color_texture;
                        if (tex_id != 0) {
                            glBindTexture(GL_TEXTURE_2D, tex_id);
                            if (loc_tex >= 0) rev::shader::SetInt(mesh_shader, loc_tex, 0);
                            if (loc_has_tex >= 0) rev::shader::SetInt(mesh_shader, loc_has_tex, 1);
                        } else if (loc_has_tex >= 0) {
                            rev::shader::SetInt(mesh_shader, loc_has_tex, 0);
                        }
                        SetMeshNoiseUniforms(mesh_shader, nullptr);
                        rev::mesh::Render(mesh_obj, -1);
                    }
                    delete[] node_delta_mats;
                }

                glDisable(GL_CULL_FACE);

                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
            }
#endif

            rev::platform::SwapBuffers(window);
            rev::platform::PollEvents(window);
        }

        const double warmup_end = rev::platform::GetTime();
        printf("Warm-up prerender complete: %d frames in %.3f s\n", kWarmupFrames, warmup_end - warmup_begin);
    }
    
    // Start audio thread
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
    AudioState* audio_state = nullptr;
    HANDLE audio_thread = nullptr;
    int active_music_index = -1;
    int finished_music_index = -1;
    rev::music::Player* active_music_player = nullptr;
    bool music_finish_latched = false;
    if (loaded_music_player_count > 0) {
        float latest_start = -1.0f;
        float earliest_start = 1.0e30f;
        int earliest_index = 0;
        for (int mi = 0; mi < loaded_music_player_count; ++mi) {
            if (music_players[mi].cue.cue_start < earliest_start) {
                earliest_start = music_players[mi].cue.cue_start;
                earliest_index = mi;
            }
            float cue_end = ResolveCueEnd(music_players[mi].cue.cue_end, total_duration);
            if (0.0f >= music_players[mi].cue.cue_start && 0.0f <= cue_end) {
                if (music_players[mi].cue.cue_start >= latest_start) {
                    latest_start = music_players[mi].cue.cue_start;
                    active_music_index = mi;
                }
            }
        }
        if (active_music_index < 0) {
            active_music_index = earliest_index;
        }
        if (active_music_index >= 0) {
            active_music_player = music_players[active_music_index].player;
        }
    }

    if (loaded_music_player_count > 0) {
        WAVEFORMATEX wfx = {};
        wfx.wFormatTag      = WAVE_FORMAT_PCM;
        wfx.nChannels       = (WORD)kAudioChannels;
        wfx.nSamplesPerSec  = kAudioSampleRate;
        wfx.wBitsPerSample  = 16;
        wfx.nBlockAlign     = wfx.nChannels * wfx.wBitsPerSample / 8;
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

        audio_state = new AudioState{};
#ifdef HIMYM_CRINKLER_BUILD
        InitializeCriticalSection(&audio_state->shader_audio_mutex);
#endif
        audio_state->player.store(active_music_player, std::memory_order_release);
        audio_state->stop.store(false, std::memory_order_release);

        if (waveOutOpen(&audio_state->wave_out, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            g_shader_audio_state = audio_state;
            audio_thread = CreateThread(nullptr, 0, AudioThreadProc, audio_state, 0, nullptr);
            LOGV("Audio started: %d Hz stereo\n", kAudioSampleRate);
        } else {
            printf("ERROR: waveOutOpen failed\n");
#ifdef HIMYM_CRINKLER_BUILD
            DeleteCriticalSection(&audio_state->shader_audio_mutex);
#endif
            delete audio_state;
            audio_state = nullptr;
        }
    }
#endif

    // Main loop
    double start_time = rev::platform::GetTime() - validation_start_time;
    double prev_time = start_time;
    int debug_frame = 0;
    int shader_frame = 0;
    int menu_selection = 0;
    int active_menu_scene = -1;
    int menu_return_scene = -1;
    int menu_destination_scene = -1;
    bool previous_up = false, previous_down = false, previous_enter = false, previous_mouse = false;

    while (rev::platform::PollEvents(window) && !window->should_close) {
        glDisable(0x8DB9); // GL_FRAMEBUFFER_SRGB; authored colors remain display-space.
        bool authored_tone_mapping_applied = false;
        double current_time = rev::platform::GetTime();
        float time = static_cast<float>(current_time - start_time);
        float dt = static_cast<float>(current_time - prev_time);
        prev_time = current_time;

        // A scene entered from an interactive menu is a temporary destination,
        // not the next step in the linear timeline. Return to its originating
        // menu when its authored scene interval expires.
        if (menu_return_scene >= 0 && menu_return_scene < scene_navigation_count &&
            menu_destination_scene >= 0 && menu_destination_scene < scene_navigation_count) {
            const rev::runtime::SceneNavigation& destination = scene_navigation[menu_destination_scene];
            float previous_time = time - dt;
            if (previous_time >= destination.start_time && previous_time < destination.end_time &&
                time >= destination.end_time) {
                time = scene_navigation[menu_return_scene].start_time;
                start_time = current_time - time;
                menu_return_scene = -1;
                menu_destination_scene = -1;
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
                finished_music_index = -1;
#endif
            }
        }

        // Interactive menu scenes own the clock until the user activates an
        // item. Wrap only that scene, preserving the rest of the timeline.
        for (int menu_index = 0; menu_index < scene_menu_count; ++menu_index) {
            int scene_index = scene_menus[menu_index].scene_index;
            if (scene_index < 0 || scene_index >= scene_navigation_count) continue;
            const rev::runtime::SceneNavigation& scene = scene_navigation[scene_index];
            float duration = scene.end_time - scene.start_time;
            float previous_time = time - dt;
            if (duration > 0.0f && previous_time >= scene.start_time && previous_time < scene.end_time &&
                time >= scene.end_time) {
                time = scene.start_time + fmodf(time - scene.start_time, duration);
                start_time = current_time - time;
                break;
            }
        }

        // Wrap before cue selection and rendering. Rendering once at a time past
        // the final cue produces a blank frame at the loop boundary.
        if (playback_settings.intro_loop && total_duration > 0.0f && time >= total_duration) {
            float wrapped_time = fmodf(time, total_duration);
            start_time = current_time - wrapped_time;
            time = wrapped_time;
            prev_time = current_time;

            // Keep currently playing music continuous across timeline wraps when
            // music looping is enabled; otherwise reset it to cue starts.
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
            if (!playback_settings.music_loop) {
                active_music_index = -1;
                if (audio_state) {
                    for (int mi = 0; mi < loaded_music_player_count; ++mi) {
                        if (music_players[mi].player) {
                            rev::music::SetPositionSeconds(music_players[mi].player, 0.0f);
                        }
                    }
                    audio_state->player.store(nullptr, std::memory_order_release);
                }
            }
#endif
        }

        int current_scene_index = -1;
        for (int si = 0; si < scene_navigation_count; ++si) {
            if (time >= scene_navigation[si].start_time && time < scene_navigation[si].end_time) {
                current_scene_index = si; break;
            }
        }
        RuntimeSceneMenu* active_menu = nullptr;
        for (int mi = 0; mi < scene_menu_count; ++mi) {
            if (scene_menus[mi].scene_index == current_scene_index) { active_menu = &scene_menus[mi]; break; }
        }
        if (current_scene_index != active_menu_scene) {
            active_menu_scene = current_scene_index;
            menu_selection = active_menu ? active_menu->menu.initial_item : 0;
        }
        bool up = rev::platform::IsKeyPressed(window, VK_UP);
        bool down = rev::platform::IsKeyPressed(window, VK_DOWN);
        bool enter = rev::platform::IsKeyPressed(window, VK_RETURN);
        bool mouse = active_menu && active_menu->menu.mouse_enabled
            ? rev::platform::IsMouseButtonPressed(window, 0) : false;
        int activate_item = -1;
        if (active_menu && active_menu->menu.item_count > 0) {
            int item_count = active_menu->menu.item_count;
            if (up && !previous_up) menu_selection = active_menu->menu.wrap
                ? (menu_selection + item_count - 1) % item_count : (menu_selection > 0 ? menu_selection - 1 : 0);
            if (down && !previous_down) menu_selection = active_menu->menu.wrap
                ? (menu_selection + 1) % item_count : (menu_selection + 1 < item_count ? menu_selection + 1 : item_count - 1);
            if (active_menu->menu.mouse_enabled) {
                int mouse_x = 0, mouse_y = 0; rev::platform::GetMousePosition(window, &mouse_x, &mouse_y);
                float nx = window->win_width > 0 ? (float)mouse_x / window->win_width : 0.0f;
                float ny = window->win_height > 0 ? (float)mouse_y / window->win_height : 0.0f;
                for (int i = 0; i < item_count; ++i) {
                    const rev::runtime::MenuItem& item = active_menu->menu.items[i];
                    if (nx >= item.x && nx <= item.x + item.width && ny >= item.y && ny <= item.y + item.height) {
                        menu_selection = i;
                        if (mouse && !previous_mouse) activate_item = i;
                    }
                }
            }
            if (menu_selection >= 0 && menu_selection < item_count &&
                active_menu->menu.items[menu_selection].visual_type == 1) {
                active_menu->sprite_animation_time[menu_selection] += dt;
            }
            if (enter && !previous_enter) activate_item = menu_selection;
            if (activate_item >= 0) {
                int target = active_menu->menu.items[activate_item].target_scene;
                if (target >= 0 && target < scene_navigation_count) {
                    menu_return_scene = current_scene_index;
                    menu_destination_scene = target;
                    time = scene_navigation[target].start_time;
                    start_time = current_time - time;
                    current_scene_index = target;
                    active_menu_scene = -1;
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
                    finished_music_index = -1;
#endif
                }
            }
        }
        previous_up = up; previous_down = down; previous_enter = enter; previous_mouse = mouse;

#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
        if (audio_state && loaded_music_player_count > 0) {
            int new_music_index = -1;
            float latest_start = -1.0f;
            for (int mi = 0; mi < loaded_music_player_count; ++mi) {
                float cue_end = ResolveCueEnd(music_players[mi].cue.cue_end, total_duration);
                if (!playback_settings.music_loop && mi == finished_music_index) {
                    continue;
                }
                if (time >= music_players[mi].cue.cue_start && time <= cue_end) {
                    if (music_players[mi].cue.cue_start >= latest_start) {
                        latest_start = music_players[mi].cue.cue_start;
                        new_music_index = mi;
                    }
                }
            }

            if (playback_settings.music_persist_across_scenes && new_music_index < 0) {
                new_music_index = active_music_index;
            }

            if (new_music_index != active_music_index) {
                if (new_music_index != finished_music_index) {
                    finished_music_index = -1;
                }
                bool keep_progress = false;
                if (playback_settings.music_persist_across_scenes &&
                    active_music_index >= 0 && new_music_index >= 0) {
                    const char* old_key = music_players[active_music_index].cue.asset_key;
                    const char* new_key = music_players[new_music_index].cue.asset_key;
                    if (_stricmp(old_key, new_key) == 0) {
                        keep_progress = true;
                    }
                }

                if (keep_progress) {
                    active_music_index = new_music_index;
                } else {
                    active_music_index = new_music_index;
                    rev::music::Player* selected_player = nullptr;
                    if (active_music_index >= 0) {
                        selected_player = music_players[active_music_index].player;
                        if (selected_player) {
                            rev::music::SetPositionSeconds(selected_player, 0.0f);
                        }
                    }
                    audio_state->player.store(selected_player, std::memory_order_release);
                    music_finish_latched = false;
                }
            }

            if (active_music_index >= 0) {
                rev::music::Player* selected_player = audio_state->player.load(std::memory_order_acquire);
                if (selected_player) {
                    rev::runtime::AudioEffects evaluated_audio = {};
                    rev::runtime::EvaluateAudioEffects(&playback_settings.audio_effects,
                                                       curves, curve_count, time,
                                                       &evaluated_audio);
                    rev::music::SetAudioEffects(selected_player, &evaluated_audio);
                    bool finished = rev::music::IsFinished(selected_player);
                    if (finished) {
                        if (!playback_settings.music_loop) {
                            finished_music_index = active_music_index;
                            active_music_index = -1;
                            audio_state->player.store(nullptr, std::memory_order_release);
                            music_finish_latched = true;
                            if (menu_return_scene >= 0 && menu_return_scene < scene_navigation_count &&
                                current_scene_index == menu_destination_scene) {
                                time = scene_navigation[menu_return_scene].start_time;
                                start_time = current_time - time;
                                current_scene_index = menu_return_scene;
                                active_menu_scene = -1;
                                menu_return_scene = -1;
                                menu_destination_scene = -1;
                                finished_music_index = -1;
                            }
                        } else if (!music_finish_latched) {
                            rev::music::SetPositionSeconds(selected_player, 0.0f);
                            music_finish_latched = true;
                        }
                    } else {
                        music_finish_latched = false;
                    }
                }
            }
        }
#endif
        
        // Clear the full physical window (letterbox bars go black too)
        int ww = window->win_width  > 0 ? window->win_width  : config.width;
        int wh = window->win_height > 0 ? window->win_height : config.height;
        glViewport(0, 0, ww, wh);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        // Letterbox viewport: fit render resolution centered in the actual window.
        // NDC calculations throughout still use config.width/height (1920×1080).
        {
            float ta = (float)config.width / (float)config.height;
            float wa = (float)ww / (float)wh;
            int vx = 0, vy = 0, vw = ww, vh = wh;
            if (wa > ta) { vw = (int)((float)vh * ta + 0.5f); vx = (ww - vw) / 2; }
            else         { vh = (int)((float)vw / ta + 0.5f); vy = (wh - vh) / 2; }
            glViewport(vx, vy, vw, vh);
        }

        if (scene_fbo_ready && layer_fbo && layer_texture && sprite_shader && glBindFramebuffer_rt) {
            for (int scene_index = 0; scene_index < scene_layer_post_effect_count; ++scene_index) {
                const RuntimeSceneLayerPostEffects& scene_effects = scene_layer_post_effects[scene_index];
                if (time < scene_effects.scene_start || time >= scene_effects.scene_end ||
                    !scene_effects.asset_fx.reveal.enabled) continue;
                glBindFramebuffer_rt(0x8D40, layer_fbo);
                glViewport(0,0,config.width,config.height); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
                glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
                rev::shader::Use(sprite_shader);
                const SpriteUniformCache u = GetSpriteUniformCache(sprite_shader);
                rev::shader::SetVec2(sprite_shader,u.position,0,0); rev::shader::SetVec2(sprite_shader,u.size,1,1);
                rev::shader::SetFloat(sprite_shader,u.rotation,0); rev::shader::SetFloat(sprite_shader,u.opacity,1);
                rev::shader::SetVec3(sprite_shader,u.color,1,1,1); rev::shader::SetVec4(sprite_shader,u.uv_rect,0,0,1,1);
                rev::shader::SetFloat(sprite_shader,rev::shader::GetUniformLocation(sprite_shader,"u_flip_v"),0);
                ApplySpriteAssetFx(sprite_shader,scene_effects.asset_fx,curves,curve_count,time-scene_effects.scene_start);
                glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,scene_texture); rev::shader::SetInt(sprite_shader,u.texture,0);
                glDrawArrays(GL_TRIANGLE_STRIP,0,4);
                glBindFramebuffer_rt(0x8D40,scene_fbo); glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
                glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
                rev::shader::SetInt(sprite_shader,u.reveal_enabled,0); glBindTexture(GL_TEXTURE_2D,layer_texture);
                glDrawArrays(GL_TRIANGLE_STRIP,0,4); glDisable(GL_BLEND);
                rev::shader::SetFloat(sprite_shader,rev::shader::GetUniformLocation(sprite_shader,"u_flip_v"),1);
                break;
            }
        }

        if (scene_fbo_ready && post_shader && glBindFramebuffer_rt) {
            glBindFramebuffer_rt(0x8D40, scene_fbo);
            glViewport(0, 0, config.width, config.height);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        }

        // Rebind the global VAO: rev::mesh::UploadToGPU / Render leave the mesh VAO
        // (or VAO 0) current, but the background fullscreen quad requires a valid VAO
        // in OpenGL 3.3 core profile (vertex shader only uses gl_VertexID, no attribs).
        glBindVertexArray(vao);

        // Clear depth buffer BEFORE drawing anything (shader background + layers)
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        
        // Disable depth test for background shader (fullscreen quad at infinite depth)
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);

#if defined(HIMYM_HIGH_DETAIL_RENDER) && HIMYM_USE_MESH
        if (environment_background_shader && environment_texture) {
            rev::shader::Use(environment_background_shader);
            rev::shader::SetFloat(environment_background_shader, rev::shader::GetUniformLocation(environment_background_shader,"u_warp"),0.0f);
            rev::shader::SetInt(environment_background_shader, rev::shader::GetUniformLocation(environment_background_shader,"u_environment_map"),6);
            rev::shader::SetFloat(environment_background_shader, rev::shader::GetUniformLocation(environment_background_shader,"u_environment_rotation"),playback_settings.environment.rotation_degrees*0.01745329252f);
            rev::shader::SetFloat(environment_background_shader, rev::shader::GetUniformLocation(environment_background_shader,"u_environment_exposure"),playback_settings.environment.background_exposure);
            glActiveTexture(0x84C6); glBindTexture(GL_TEXTURE_2D,environment_texture);
            glDrawArrays(GL_TRIANGLES,0,3);
        }
#endif

        // Build active shader layer list (supports stacked shader compositing).
        struct ActiveShaderLayer {
            int cue_index;
            int layer_order;
            int layer_role;
            float absolute_start;
            float absolute_end;
        };
        ActiveShaderLayer active_layers[kMaxShaderCues];
        int active_layer_count = 0;
        for (int i = 0; i < shader_cue_count && active_layer_count < kMaxShaderCues; ++i) {
            const ShaderCue& cue = shader_cues[i];
            float cue_end = cue.cue_end;
            if (cue_end < 0.0f) cue_end = total_duration;
            // Cue ranges are half-open so a scene-ending shader cannot remain
            // active on the same frame that the next scene starts.
            if (time >= cue.cue_start && time < cue_end) {
                active_layers[active_layer_count++] = { i, cue.layer_order, cue.layer_role, cue.cue_start, cue_end };
            }
        }

        if (g_verbose_logging && (debug_frame < 240) && (debug_frame % 30 == 0)) {
            LOGV("[Frame %d] t=%.3f shader_layers=%d\n", debug_frame, time, active_layer_count);
            if (active_layer_count > 0) {
                const ShaderCue& dbg_cue = shader_cues[active_layers[0].cue_index];
                LOGV("           first_shader id=%d layer=%d role=%d\n",
                     dbg_cue.shader_scene_id, dbg_cue.layer_order, dbg_cue.layer_role);
            }
        }

        // Stable sort by layer_order, then role. Lower values draw first (further back).
        for (int i = 0; i < active_layer_count - 1; ++i) {
            for (int j = 0; j < active_layer_count - i - 1; ++j) {
                const ActiveShaderLayer& a = active_layers[j];
                const ActiveShaderLayer& b = active_layers[j + 1];
                if ((a.layer_order > b.layer_order) ||
                    (a.layer_order == b.layer_order && a.layer_role > b.layer_role)) {
                    ActiveShaderLayer tmp = active_layers[j];
                    active_layers[j] = active_layers[j + 1];
                    active_layers[j + 1] = tmp;
                }
            }
        }

        auto draw_shader_layer = [&](int li, bool blend_layer) {
                const ShaderCue& cue = shader_cues[active_layers[li].cue_index];
                ShaderProgramState* shader_state = get_shader_program(cue.shader_scene_id);
                if (!shader_state) {
                    return;
                }

                float elapsed_time = time - cue.cue_start;
                float anim_palette_low[3] = {cue.palette_low[0], cue.palette_low[1], cue.palette_low[2]};
                float anim_palette_mid[3] = {cue.palette_mid[0], cue.palette_mid[1], cue.palette_mid[2]};
                float anim_palette_high[3] = {cue.palette_high[0], cue.palette_high[1], cue.palette_high[2]};
                float anim_speed = cue.speed;
                float anim_intensity = cue.intensity;
                float anim_warp = cue.warp;
                float anim_exposure = cue.exposure_base;
                float anim_exposure_ramp = cue.exposure_ramp;
                float anim_fade = cue.fade_base;
                float anim_fade_ramp = cue.fade_ramp;
                float anim_opacity = cue.opacity;

                float cue_duration = active_layers[li].absolute_end - active_layers[li].absolute_start;
                float local_time = elapsed_time;
                if (local_time < 0.0f) local_time = 0.0f;
                if (cue_duration > 0.0f && local_time > cue_duration) local_time = cue_duration;
                elapsed_time = local_time;

                if (elapsed_time >= 0.0f) {
                    if (cue.curve_palette_low_r >= 0 && cue.curve_palette_low_r < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_low_r].duration;
                        anim_palette_low[0] = rev::curve::Evaluate(curves[cue.curve_palette_low_r], t);
                    }
                    if (cue.curve_palette_low_g >= 0 && cue.curve_palette_low_g < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_low_g].duration;
                        anim_palette_low[1] = rev::curve::Evaluate(curves[cue.curve_palette_low_g], t);
                    }
                    if (cue.curve_palette_low_b >= 0 && cue.curve_palette_low_b < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_low_b].duration;
                        anim_palette_low[2] = rev::curve::Evaluate(curves[cue.curve_palette_low_b], t);
                    }
                    if (cue.curve_palette_mid_r >= 0 && cue.curve_palette_mid_r < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_mid_r].duration;
                        anim_palette_mid[0] = rev::curve::Evaluate(curves[cue.curve_palette_mid_r], t);
                    }
                    if (cue.curve_palette_mid_g >= 0 && cue.curve_palette_mid_g < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_mid_g].duration;
                        anim_palette_mid[1] = rev::curve::Evaluate(curves[cue.curve_palette_mid_g], t);
                    }
                    if (cue.curve_palette_mid_b >= 0 && cue.curve_palette_mid_b < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_mid_b].duration;
                        anim_palette_mid[2] = rev::curve::Evaluate(curves[cue.curve_palette_mid_b], t);
                    }
                    if (cue.curve_palette_high_r >= 0 && cue.curve_palette_high_r < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_high_r].duration;
                        anim_palette_high[0] = rev::curve::Evaluate(curves[cue.curve_palette_high_r], t);
                    }
                    if (cue.curve_palette_high_g >= 0 && cue.curve_palette_high_g < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_high_g].duration;
                        anim_palette_high[1] = rev::curve::Evaluate(curves[cue.curve_palette_high_g], t);
                    }
                    if (cue.curve_palette_high_b >= 0 && cue.curve_palette_high_b < curve_count) {
                        float t = elapsed_time / curves[cue.curve_palette_high_b].duration;
                        anim_palette_high[2] = rev::curve::Evaluate(curves[cue.curve_palette_high_b], t);
                    }
                    if (cue.curve_speed >= 0 && cue.curve_speed < curve_count) {
                        float t = elapsed_time / curves[cue.curve_speed].duration;
                        anim_speed = rev::curve::Evaluate(curves[cue.curve_speed], t);
                    }
                    if (cue.curve_intensity >= 0 && cue.curve_intensity < curve_count) {
                        float t = elapsed_time / curves[cue.curve_intensity].duration;
                        anim_intensity = rev::curve::Evaluate(curves[cue.curve_intensity], t);
                    }
                    if (cue.curve_warp >= 0 && cue.curve_warp < curve_count) {
                        float t = elapsed_time / curves[cue.curve_warp].duration;
                        anim_warp = rev::curve::Evaluate(curves[cue.curve_warp], t);
                    }
                    if (cue.curve_exposure >= 0 && cue.curve_exposure < curve_count) {
                        float t = elapsed_time / curves[cue.curve_exposure].duration;
                        anim_exposure = rev::curve::Evaluate(curves[cue.curve_exposure], t);
                    }
                    if (cue.curve_fade >= 0 && cue.curve_fade < curve_count) {
                        float t = elapsed_time / curves[cue.curve_fade].duration;
                        anim_fade = rev::curve::Evaluate(curves[cue.curve_fade], t);
                    }
                    if (cue.curve_opacity >= 0 && cue.curve_opacity < curve_count) {
                        float t = elapsed_time / curves[cue.curve_opacity].duration;
                        anim_opacity = rev::curve::Evaluate(curves[cue.curve_opacity], t);
                    }
                    if (cue.curve_exposure_ramp >= 0 && cue.curve_exposure_ramp < curve_count) {
                        float t = elapsed_time / curves[cue.curve_exposure_ramp].duration;
                        anim_exposure_ramp = rev::curve::Evaluate(curves[cue.curve_exposure_ramp], t);
                    }
                    if (cue.curve_fade_ramp >= 0 && cue.curve_fade_ramp < curve_count) {
                        float t = elapsed_time / curves[cue.curve_fade_ramp].duration;
                        anim_fade_ramp = rev::curve::Evaluate(curves[cue.curve_fade_ramp], t);
                    }
                }

                anim_exposure = anim_exposure + anim_exposure_ramp * local_time;
                anim_fade = anim_fade + anim_fade_ramp * local_time;

                float envelope = ComputeShaderCueEnvelope(local_time, cue_duration, cue.fade_in, cue.fade_out);
                float composite_opacity = Clamp01(anim_opacity * envelope);
                anim_fade *= envelope;
                if (anim_exposure < 0.0f) anim_exposure = 0.0f;
                if (anim_fade < 0.0f) anim_fade = 0.0f;

                // If the shader uses fade as alpha/intensity, fold layer opacity in there too.
                anim_fade *= anim_opacity;

                const bool asset_fx_layer = cue.asset_fx.reveal.enabled &&
                    cue.shader_pipeline_index < 0 && scene_fbo_ready && layer_fbo &&
                    layer_texture && sprite_shader && glBindFramebuffer_rt;
                if (asset_fx_layer) {
                    glBindFramebuffer_rt(0x8D40, layer_fbo);
                    glViewport(0, 0, config.width, config.height);
                    glDisable(GL_BLEND);
                    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                    glClear(GL_COLOR_BUFFER_BIT);
                }

                if (asset_fx_layer || !blend_layer) {
                    glDisable(GL_BLEND);
                } else {
                    glEnable(GL_BLEND);
                    ApplyShaderLayerBlendMode(cue.blend_mode, anim_opacity);
                }

                if (cue.shader_pipeline_index >= 0 &&
                    render_shader_pipeline(cue.shader_pipeline_index, time, dt, shader_frame,
                                           blend_layer, cue.blend_mode, composite_opacity,
                                           &cue.asset_fx, elapsed_time)) {
                    return;
                }

                rev::shader::Use(shader_state->prog);
                if (shader_state->i_resolution >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->i_resolution,
                                         static_cast<float>(config.width),
                                         static_cast<float>(config.height), 1.0f);
                }
                if (shader_state->i_time >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->i_time, time);
                if (shader_state->i_time_delta >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->i_time_delta, dt);
                if (shader_state->i_frame >= 0) rev::shader::SetInt(shader_state->prog, shader_state->i_frame, shader_frame);
                if (shader_state->i_mouse >= 0) {
                    int mouse_x = 0, mouse_y = 0;
                    rev::platform::GetMousePosition(window, &mouse_x, &mouse_y);
                    rev::shader::SetVec4(shader_state->prog, shader_state->i_mouse,
                                         static_cast<float>(mouse_x),
                                         static_cast<float>(config.height - mouse_y), 0.0f, 0.0f);
                }
                for (int channel = 0; channel < 4; ++channel) {
                    if (shader_state->i_channels[channel] >= 0)
                        rev::shader::SetInt(shader_state->prog, shader_state->i_channels[channel], 4 + channel);
                }
                if (shader_state->u_time >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_time, time);
                }
                if (shader_state->u_resolution >= 0) {
                    rev::shader::SetVec2(shader_state->prog, shader_state->u_resolution,
                                         static_cast<float>(config.width),
                                         static_cast<float>(config.height));
                }
                if (shader_state->u_palette_low >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_low,
                                         anim_palette_low[0], anim_palette_low[1], anim_palette_low[2]);
                }
                if (shader_state->u_palette_mid >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_mid,
                                         anim_palette_mid[0], anim_palette_mid[1], anim_palette_mid[2]);
                }
                if (shader_state->u_palette_high >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_palette_high,
                                         anim_palette_high[0], anim_palette_high[1], anim_palette_high[2]);
                }
                if (shader_state->u_speed >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_speed, anim_speed);
                }
                if (shader_state->u_intensity >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_intensity, anim_intensity);
                }
                if (shader_state->u_warp >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_warp, anim_warp);
                }
                if (shader_state->u_exposure_base >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_exposure_base, anim_exposure);
                }
                if (shader_state->u_fade_base >= 0) {
                    rev::shader::SetFloat(shader_state->prog, shader_state->u_fade_base, anim_fade);
                }
                if (shader_state->u_position >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_position,
                                         cue.position_x, cue.position_y, cue.position_z);
                }
                if (shader_state->u_rotation >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_rotation,
                                         cue.rotation_x, cue.rotation_y, cue.rotation_z);
                }
                if (shader_state->u_motion >= 0) {
                    rev::shader::SetVec3(shader_state->prog, shader_state->u_motion,
                                         cue.motion_x, cue.motion_y, cue.motion_z);
                }
                if (shader_state->u_noise_enabled >= 0) rev::shader::SetInt(shader_state->prog, shader_state->u_noise_enabled, cue.noise.enabled);
                if (shader_state->u_noise_type >= 0) rev::shader::SetInt(shader_state->prog, shader_state->u_noise_type, cue.noise.type);
                if (shader_state->u_noise_scale >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_scale, cue.noise.scale);
                if (shader_state->u_noise_strength >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_strength, cue.noise.strength);
                if (shader_state->u_noise_octaves >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_octaves, cue.noise.octaves);
                if (shader_state->u_noise_lacunarity >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_lacunarity, cue.noise.lacunarity);
                if (shader_state->u_noise_gain >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_gain, cue.noise.gain);
                if (shader_state->u_noise_warp >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_warp, cue.noise.warp);
                if (shader_state->u_noise_speed >= 0) rev::shader::SetVec2(shader_state->prog, shader_state->u_noise_speed, cue.noise.speed_x, cue.noise.speed_y);
                if (shader_state->u_noise_seed >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_seed, cue.noise.seed);
                if (shader_state->u_noise_contrast >= 0) rev::shader::SetFloat(shader_state->prog, shader_state->u_noise_contrast, cue.noise.contrast);
#if HIMYM_USE_IMAGE_DECODER
                if (glActiveTexture) {
                    int noise_map_count = 0;
                    for (int map_index = 0; map_index < 4; ++map_index) {
                        if (shader_noise_textures[active_layers[li].cue_index][map_index].texture_id != 0) ++noise_map_count;
                        glActiveTexture(0x84C4u + (unsigned int)map_index);
                        glBindTexture(GL_TEXTURE_2D, shader_noise_textures[active_layers[li].cue_index][map_index].texture_id);
                        if (shader_state->u_noise_maps[map_index] >= 0) {
                            rev::shader::SetTextureUnit(shader_state->prog,
                                                        shader_state->u_noise_maps[map_index],
                                                        4 + map_index);
                        }
                        if (shader_state->i_channels[map_index] >= 0) {
                            rev::shader::SetTextureUnit(shader_state->prog,
                                                        shader_state->i_channels[map_index],
                                                        4 + map_index);
                        }
                    }
                    if (shader_state->u_noise_map_count >= 0) {
                        rev::shader::SetInt(shader_state->prog, shader_state->u_noise_map_count, noise_map_count);
                    }
                    glActiveTexture(GL_TEXTURE0);
                }
#else
                if (shader_state->u_noise_map_count >= 0) {
                    rev::shader::SetInt(shader_state->prog, shader_state->u_noise_map_count, 0);
                }
#endif

                glDrawArrays(GL_TRIANGLES, 0, 3);
                if (asset_fx_layer) {
                    glBindFramebuffer_rt(0x8D40, scene_fbo);
                    glViewport(0, 0, config.width, config.height);
                    glEnable(GL_BLEND);
                    ApplyShaderLayerBlendMode(cue.blend_mode, anim_opacity);
                    rev::shader::Use(sprite_shader);
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    rev::shader::SetVec2(sprite_shader, uniforms.position, 0.0f, 0.0f);
                    rev::shader::SetVec2(sprite_shader, uniforms.size, 1.0f, 1.0f);
                    rev::shader::SetFloat(sprite_shader, uniforms.rotation, 0.0f);
                    rev::shader::SetFloat(sprite_shader, uniforms.opacity, 1.0f);
                    rev::shader::SetVec3(sprite_shader, uniforms.color, 1.0f, 1.0f, 1.0f);
                    rev::shader::SetVec4(sprite_shader, uniforms.uv_rect, 0.0f, 0.0f, 1.0f, 1.0f);
                    rev::shader::SetFloat(sprite_shader,
                        rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 0.0f);
                    ApplySpriteAssetFx(sprite_shader, cue.asset_fx, curves, curve_count, elapsed_time);
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, layer_texture);
                    rev::shader::SetInt(sprite_shader, uniforms.texture, 0);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                    rev::shader::SetFloat(sprite_shader,
                        rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
                    rev::shader::SetInt(sprite_shader, uniforms.reveal_enabled, 0);
                }
        };
        
        // --- Unified layered draw pass ---
        // Collect every active visual cue, sort by global layer_order, draw in order.
        {
            struct DrawEntry { int type; int layer; int cue_idx; }; // 7=shader text, 8=shader cue
            DrawEntry entries[kMaxShaderCues + kMaxImageCues + kMaxAnimatedSpriteCues + kMaxPixelCues + kMaxPixelEmitterCues + kMaxTextCues + kMaxScrollTextCues + kMaxShaderTextCues + kMaxMeshCues]; int ne = 0;

            for (int si = 0; si < active_layer_count; ++si)
                entries[ne++] = {8, active_layers[si].layer_order, si};

            for (int ii = 0; ii < image_cue_count; ++ii) {
                ImageCue& icue = image_cues[ii];
                bool img_active = sprite_shader && image_loaded[ii]
                                  && time >= icue.cue_start && time <= icue.cue_end;
                if (img_active) entries[ne++] = {0, icue.layer_order, ii};
            }
            for (int ai = 0; ai < animated_sprite_cue_count; ++ai) {
                AnimatedSpriteCue& cue = animated_sprite_cues[ai];
                bool asp_active = sprite_shader && cue.frame_keys_csv[0]
                                  && time >= cue.cue_start && time <= cue.cue_end;
                if (asp_active) entries[ne++] = {4, cue.layer_order, ai};
            }
#if HIMYM_USE_PIXEL
            for (int pi = 0; pi < pixel_cue_count; ++pi) {
                PixelCue& cue = pixel_cues[pi];
                bool pixel_active = sprite_shader && pixel_animations[pi]
                                  && time >= cue.cue_start && time <= cue.cue_end;
                if (pixel_active) entries[ne++] = {5, cue.layer_order, pi};
            }
#endif
#if HIMYM_USE_PARTICLES
            for (int ei = 0; ei < pixel_emitter_cue_count; ++ei) {
                PixelEmitterCue& cue = pixel_emitter_cues[ei];
                bool emitter_active = sprite_shader && time >= cue.cue_start && time <= cue.cue_end;
                if (emitter_active) entries[ne++] = {6, cue.layer_order, ei};
            }
#endif
            for (int ti = 0; ti < text_cue_count; ++ti) {
                TextCue& text_cue = text_cues[ti];
                bool txt_active = sprite_shader && text_loaded[ti]
                                  && time >= text_cue.cue_start && time <= text_cue.cue_end;
                if (txt_active) entries[ne++] = {1, text_cue.layer_order, ti};
            }
            for (int si = 0; si < scroll_text_cue_count; ++si) {
                ScrollTextCue& scroll_cue = scroll_text_cues[si];
                bool baked_ready = (!scroll_text_force_baked[si]) || scroll_text_loaded[si];
                bool scr_active = sprite_shader && scroll_cue.text[0] && baked_ready
                                  && time >= scroll_cue.cue_start && time <= scroll_cue.cue_end;
                if (scr_active) entries[ne++] = {3, scroll_cue.layer_order, si};
            }
#if HIMYM_USE_MESH
            for (int mi = 0; mi < mesh_cue_count; ++mi) {
                MeshCue& mesh_cue = mesh_cues[mi];
                bool msh_active = mesh_shader && mesh_objs[mi] && has_mesh
                                  && time >= mesh_cue.cue_start && time <= mesh_cue.cue_end;
                if (msh_active) entries[ne++] = {2, mesh_cue.layer_order, mi};
            }
#endif
            for (int si = 0; si < shader_text_cue_count; ++si) {
                ShaderTextCue& cue = shader_text_cues[si];
                if (shader_text_shader && cue.text[0] && time >= cue.cue_start && time <= cue.cue_end)
                    entries[ne++] = {7, cue.layer_order, si};
            }

            // Bubble sort ascending (lower layer_order draws first = further back)
            // Tie-break rule for same layer: mesh behind image behind text/scroll.
            auto draw_priority = [](int type) {
                // Equal layers preserve the historic category order. The stable
                // sort keeps original insertion order within each category.
                if (type == 2) return 0; // mesh first (back)
                if (type == 8) return 1; // shader
                if (type == 0 || type == 4 || type == 5 || type == 6) return 2; // image middle
                return 3;                // text/scroll front
            };
            for (int i = 0; i < ne - 1; i++)
                for (int j = 0; j < ne - i - 1; j++)
                    if (rev::runtime::RenderQueueComesAfter(
                            entries[j].layer, draw_priority(entries[j].type),
                            entries[j+1].layer, draw_priority(entries[j+1].type))) {
                        DrawEntry tmp = entries[j]; entries[j] = entries[j+1]; entries[j+1] = tmp;
                    }

            if (g_verbose_logging && (debug_frame < 240) && (debug_frame % 30 == 0)) {
                LOGV("           draw_entries=%d", ne);
                for (int di = 0; di < ne && di < 8; ++di) {
                    const char* type_name = (entries[di].type == 8) ? "shader" : (entries[di].type == 0) ? "img" : (entries[di].type == 1) ? "txt" : (entries[di].type == 3) ? "scr" : (entries[di].type == 4) ? "asp" : (entries[di].type == 5) ? "pix" : (entries[di].type == 6) ? "emit" : "msh";
                    LOGV(" [%s L%d idx%d]", type_name, entries[di].layer, entries[di].cue_idx);
                }
                LOGV("\n");
            }

            bool blend_on = false, depth_on = false;

            auto render_layer_post = [&](unsigned int source_texture, float x, float y, float width, float height,
                                         float rotation,
                                         float opacity, const rev::runtime::LayerPostEffect* effects, int effect_count,
                                         float layer_time) -> bool {
                if (!layer_fbo || !layer_texture || !post_fbo || !post_texture || !post_shader ||
                    !effects || effect_count <= 0) return false;
                int enabled[kPostEffectCount] = {};
                float intensity[kPostEffectCount] = {};
                float threshold[kPostEffectCount] = {};
                float radius[kPostEffectCount] = {};
                float color[kPostEffectCount][4] = {};
                int layer_blend_mode = 0;
                for (int i = 0; i < effect_count && i < rev::runtime::kMaxLayerPostEffects; ++i) {
                    const rev::runtime::LayerPostEffect& effect = effects[i];
                    float end_time = effect.end_time < 0.0f ? 1.0e30f : effect.end_time;
                    if (!effect.enabled || effect.type < 0 || effect.type >= kPostEffectCount ||
                        effect.type >= 20 ||
                        layer_time < effect.start_time || layer_time > end_time) continue;
                    layer_blend_mode = (effect.blend_mode >= 0 && effect.blend_mode <= 3)
                        ? effect.blend_mode : 0;
                    auto evaluate_layer_curve = [&](int curve_index, float fallback) {
                        if (curve_index < 0 || curve_index >= curve_count) return fallback;
                        float duration = curves[curve_index].duration;
                        float normalized_time = duration > 0.0f
                            ? (layer_time - effect.start_time) / duration : 0.0f;
                        return rev::curve::Evaluate(curves[curve_index], normalized_time);
                    };
                    enabled[effect.type] = 1;
                    intensity[effect.type] = evaluate_layer_curve(effect.curve_intensity, effect.intensity);
                    threshold[effect.type] = evaluate_layer_curve(effect.curve_threshold, effect.threshold);
                    radius[effect.type] = evaluate_layer_curve(effect.curve_radius, effect.radius);
                    color[effect.type][0] = evaluate_layer_curve(effect.curve_color_r, effect.color[0]);
                    color[effect.type][1] = evaluate_layer_curve(effect.curve_color_g, effect.color[1]);
                    color[effect.type][2] = evaluate_layer_curve(effect.curve_color_b, effect.color[2]);
                    color[effect.type][3] = evaluate_layer_curve(effect.curve_color_a, effect.color[3]);
                }

                glBindFramebuffer_rt(0x8D40, layer_fbo);
                glViewport(0, 0, config.width, config.height);
                glDisable(GL_BLEND);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(0x00004000);
                rev::shader::Use(sprite_shader);
                int sprite_pos = rev::shader::GetUniformLocation(sprite_shader, "u_position");
                int sprite_size = rev::shader::GetUniformLocation(sprite_shader, "u_size");
                int sprite_tex = rev::shader::GetUniformLocation(sprite_shader, "u_texture");
                int sprite_opa = rev::shader::GetUniformLocation(sprite_shader, "u_opacity");
                int sprite_rot = rev::shader::GetUniformLocation(sprite_shader, "u_rotation");
                if (sprite_pos >= 0) rev::shader::SetVec2(sprite_shader, sprite_pos, x, y);
                if (sprite_size >= 0) rev::shader::SetVec2(sprite_shader, sprite_size, width, height);
                if (sprite_tex >= 0) rev::shader::SetInt(sprite_shader, sprite_tex, 0);
                if (sprite_opa >= 0) rev::shader::SetFloat(sprite_shader, sprite_opa, opacity);
                if (sprite_rot >= 0) rev::shader::SetFloat(sprite_shader, sprite_rot, rotation);
                if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, source_texture);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

                glBindFramebuffer_rt(0x8D40, post_fbo);
                rev::shader::Use(post_shader);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_scene"), 0);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_history"), 1);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_unpremultiply_scene"), 1);
                rev::shader::SetVec2(post_shader, rev::shader::GetUniformLocation(post_shader, "u_resolution"),
                                     (float)config.width, (float)config.height);
                rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, "u_time"), layer_time);
                if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, layer_texture);
                if (glActiveTexture) glActiveTexture(0x84C1);
                glBindTexture(GL_TEXTURE_2D, history_texture);
                for (int i = 0; i < kPostEffectCount; ++i) {
                    char uniform_name[64];
                    snprintf(uniform_name, sizeof(uniform_name), "u_enabled[%d]", i);
                    rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), enabled[i]);
                    snprintf(uniform_name, sizeof(uniform_name), "u_intensity[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), intensity[i]);
                    snprintf(uniform_name, sizeof(uniform_name), "u_threshold[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), threshold[i]);
                    snprintf(uniform_name, sizeof(uniform_name), "u_radius[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), radius[i]);
                    snprintf(uniform_name, sizeof(uniform_name), "u_color[%d]", i);
                    rev::shader::SetVec4(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name),
                                         color[i][0], color[i][1], color[i][2], color[i][3]);
                }
                glDrawArrays(GL_TRIANGLES, 0, 3);

                glBindFramebuffer_rt(0x8D40, scene_fbo);
                glEnable(GL_BLEND);
                ApplySpriteBlendMode(layer_blend_mode);
                rev::shader::Use(sprite_shader);
                if (sprite_pos >= 0) rev::shader::SetVec2(sprite_shader, sprite_pos, 0.0f, 0.0f);
                if (sprite_size >= 0) rev::shader::SetVec2(sprite_shader, sprite_size, 1.0f, 1.0f);
                if (sprite_tex >= 0) rev::shader::SetInt(sprite_shader, sprite_tex, 0);
                if (sprite_opa >= 0) rev::shader::SetFloat(sprite_shader, sprite_opa, 1.0f);
                if (sprite_rot >= 0) rev::shader::SetFloat(sprite_shader, sprite_rot, 0.0f);
                rev::shader::SetInt(sprite_shader,
                    rev::shader::GetUniformLocation(sprite_shader, "u_reveal_enabled"), 0);
                rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 0.0f);
                if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, post_texture);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
                return true;
            };

            auto render_asset_shaders = [&](float x, float y, float width, float height,
                                            float rotation, float layer_time,
                                            const rev::runtime::AssetShader* shaders, int shader_count,
                                            unsigned int asset_texture_id) {
                if (!shaders || shader_count <= 0) return;
                for (int shader_index = 0; shader_index < shader_count && shader_index < rev::runtime::kMaxAssetShaders; ++shader_index) {
                    const rev::runtime::AssetShader& asset_shader = shaders[shader_index];
                    float end_time = asset_shader.end_time < 0.0f ? 1.0e30f : asset_shader.end_time;
                    if (!asset_shader.enabled || layer_time < asset_shader.start_time || layer_time > end_time) continue;
                    auto evaluate_curve = [&](int curve_index, float fallback) {
                        if (curve_index < 0 || curve_index >= curve_count) return fallback;
                        const rev::curve::Curve& curve = curves[curve_index];
                        const float curve_time = curve.duration > 0.0f
                            ? (layer_time - asset_shader.start_time) / curve.duration : 0.0f;
                        return rev::curve::Evaluate(curve, curve_time);
                    };
                    const float shader_speed = evaluate_curve(asset_shader.curve_speed, asset_shader.speed);
                    const float shader_intensity = evaluate_curve(asset_shader.curve_intensity, asset_shader.intensity);
                    const float shader_warp = evaluate_curve(asset_shader.curve_warp, asset_shader.warp);
                    const float shader_exposure = evaluate_curve(asset_shader.curve_exposure, asset_shader.exposure_base);
                    const float shader_fade = evaluate_curve(asset_shader.curve_fade, asset_shader.fade_base);
                    const float shader_opacity = evaluate_curve(asset_shader.curve_opacity, asset_shader.opacity);
                    const float shader_low_r = evaluate_curve(asset_shader.curve_palette_low_r, asset_shader.palette_low[0]);
                    const float shader_low_g = evaluate_curve(asset_shader.curve_palette_low_g, asset_shader.palette_low[1]);
                    const float shader_low_b = evaluate_curve(asset_shader.curve_palette_low_b, asset_shader.palette_low[2]);
                    const float shader_mid_r = evaluate_curve(asset_shader.curve_palette_mid_r, asset_shader.palette_mid[0]);
                    const float shader_mid_g = evaluate_curve(asset_shader.curve_palette_mid_g, asset_shader.palette_mid[1]);
                    const float shader_mid_b = evaluate_curve(asset_shader.curve_palette_mid_b, asset_shader.palette_mid[2]);
                    const float shader_high_r = evaluate_curve(asset_shader.curve_palette_high_r, asset_shader.palette_high[0]);
                    const float shader_high_g = evaluate_curve(asset_shader.curve_palette_high_g, asset_shader.palette_high[1]);
                    const float shader_high_b = evaluate_curve(asset_shader.curve_palette_high_b, asset_shader.palette_high[2]);
                    ShaderProgramState* shader_state = get_asset_shader_program(asset_shader.shader_id);
                    if (!shader_state) continue;

                    rev::shader::Use(shader_state->prog);
                    int u_position = rev::shader::GetUniformLocation(shader_state->prog, "u_position");
                    int u_size = rev::shader::GetUniformLocation(shader_state->prog, "u_size");
                    int u_rotation = rev::shader::GetUniformLocation(shader_state->prog, "u_rotation");
                    int u_flip_v = rev::shader::GetUniformLocation(shader_state->prog, "u_flip_v");
                    int u_uv_rect = rev::shader::GetUniformLocation(shader_state->prog, "u_uv_rect");
                    int u_time = rev::shader::GetUniformLocation(shader_state->prog, "u_time");
                    int u_resolution = rev::shader::GetUniformLocation(shader_state->prog, "u_resolution");
                    int u_palette_low = rev::shader::GetUniformLocation(shader_state->prog, "u_palette_low");
                    int u_palette_mid = rev::shader::GetUniformLocation(shader_state->prog, "u_palette_mid");
                    int u_palette_high = rev::shader::GetUniformLocation(shader_state->prog, "u_palette_high");
                    int u_speed = rev::shader::GetUniformLocation(shader_state->prog, "u_speed");
                    int u_intensity = rev::shader::GetUniformLocation(shader_state->prog, "u_intensity");
                    int u_warp = rev::shader::GetUniformLocation(shader_state->prog, "u_warp");
                    int u_exposure_base = rev::shader::GetUniformLocation(shader_state->prog, "u_exposure_base");
                    int u_fade_base = rev::shader::GetUniformLocation(shader_state->prog, "u_fade_base");
                    int u_asset_texture = rev::shader::GetUniformLocation(shader_state->prog, "u_asset_texture");
                    int u_asset_opacity = rev::shader::GetUniformLocation(shader_state->prog, "u_asset_opacity");
                    if (u_position >= 0) rev::shader::SetVec2(shader_state->prog, u_position, x, y);
                    if (u_size >= 0) rev::shader::SetVec2(shader_state->prog, u_size, width, height);
                    if (u_rotation >= 0) rev::shader::SetFloat(shader_state->prog, u_rotation, rotation);
                    if (u_flip_v >= 0) rev::shader::SetFloat(shader_state->prog, u_flip_v, 1.0f);
                    if (u_uv_rect >= 0) rev::shader::SetVec4(shader_state->prog, u_uv_rect, 0.0f, 0.0f, 1.0f, 1.0f);
                    if (u_time >= 0) rev::shader::SetFloat(shader_state->prog, u_time, layer_time);
                    if (u_resolution >= 0) rev::shader::SetVec2(shader_state->prog, u_resolution, (float)config.width, (float)config.height);
                    if (u_palette_low >= 0) rev::shader::SetVec3(shader_state->prog, u_palette_low, shader_low_r, shader_low_g, shader_low_b);
                    if (u_palette_mid >= 0) rev::shader::SetVec3(shader_state->prog, u_palette_mid, shader_mid_r, shader_mid_g, shader_mid_b);
                    if (u_palette_high >= 0) rev::shader::SetVec3(shader_state->prog, u_palette_high, shader_high_r, shader_high_g, shader_high_b);
                    if (u_speed >= 0) rev::shader::SetFloat(shader_state->prog, u_speed, shader_speed);
                    if (u_intensity >= 0) rev::shader::SetFloat(shader_state->prog, u_intensity, shader_intensity);
                    if (u_warp >= 0) rev::shader::SetFloat(shader_state->prog, u_warp, shader_warp);
                    if (u_exposure_base >= 0) rev::shader::SetFloat(shader_state->prog, u_exposure_base, shader_exposure);
                    if (u_fade_base >= 0) rev::shader::SetFloat(shader_state->prog, u_fade_base, shader_fade);
                    if (u_asset_texture >= 0) rev::shader::SetInt(shader_state->prog, u_asset_texture, 0);
                    if (u_asset_opacity >= 0) rev::shader::SetFloat(shader_state->prog, u_asset_opacity, shader_opacity);
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, asset_texture_id);
                    glEnable(GL_BLEND);
                    ApplyShaderLayerBlendMode(asset_shader.blend_mode, shader_opacity);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }
            };

            for (int ei = 0; ei < ne; ei++) {
                glDisable(GL_CULL_FACE);
                if (sprite_shader) {
                    const SpriteUniformCache reset_uniforms = GetSpriteUniformCache(sprite_shader);
                    rev::shader::Use(sprite_shader);
                    rev::shader::SetInt(sprite_shader, reset_uniforms.reveal_enabled, 0);
                }
                if (entries[ei].type == 8) {
                    glBindVertexArray(vao);
                    if (depth_on) glClear(GL_DEPTH_BUFFER_BIT);
                    glDisable(GL_DEPTH_TEST);
                    glDepthMask(GL_FALSE);
                    depth_on = false;
                    draw_shader_layer(entries[ei].cue_idx, ei != 0);
                    blend_on = ei != 0;
                    continue;
                }
                if (entries[ei].type == 0) {
                    // Image sprite
                    int img_idx = entries[ei].cue_idx;
                    ImageCue& image_cue = image_cues[img_idx];
                    ImageTexture& image_tex = image_texes[img_idx];

                    // Mesh rendering may leave a different VAO (or VAO 0) bound.
                    // Sprite fullscreen-quad draws require our gl_VertexID VAO.
                    glBindVertexArray(vao);

                    // 2D overlays must always render on top of 3D regardless of depth buffer state.
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(image_cue.blend_mode);
                    rev::shader::Use(sprite_shader);
                    int image_uv = rev::shader::GetUniformLocation(sprite_shader, "u_uv_rect");
                    if (image_uv >= 0) rev::shader::SetVec4(sprite_shader, image_uv, 0.0f, 0.0f, 1.0f, 1.0f);

                    // Evaluate curves for animation
                    float anim_x = image_cue.x;
                    float anim_y = image_cue.y;
                    float anim_scale = image_cue.scale;
                    float anim_rotation = image_cue.rotation;
                    float anim_opacity = image_cue.opacity;

                    float elapsed_time = time - image_cue.cue_start;
                    if (elapsed_time >= 0.0f) {
                        if (image_cue.curve_x >= 0 && image_cue.curve_x < curve_count) {
                            float t = elapsed_time / curves[image_cue.curve_x].duration;
                            anim_x = rev::curve::Evaluate(curves[image_cue.curve_x], t);
                        }
                        if (image_cue.curve_y >= 0 && image_cue.curve_y < curve_count) {
                            float t = elapsed_time / curves[image_cue.curve_y].duration;
                            anim_y = rev::curve::Evaluate(curves[image_cue.curve_y], t);
                        }
                        if (image_cue.curve_scale >= 0 && image_cue.curve_scale < curve_count) {
                            float t = elapsed_time / curves[image_cue.curve_scale].duration;
                            anim_scale = rev::curve::Evaluate(curves[image_cue.curve_scale], t);
                        }
                        if (image_cue.curve_rotation >= 0 && image_cue.curve_rotation < curve_count) {
                            float t = elapsed_time / curves[image_cue.curve_rotation].duration;
                            anim_rotation = rev::curve::Evaluate(curves[image_cue.curve_rotation], t);
                        }
                        if (image_cue.curve_opacity >= 0 && image_cue.curve_opacity < curve_count) {
                            float t = elapsed_time / curves[image_cue.curve_opacity].duration;
                            anim_opacity = rev::curve::Evaluate(curves[image_cue.curve_opacity], t);
                        }
                    }

                    ImageTexture animated_image_tex = {};
                    ImageTexture* draw_image_tex = &image_tex;
                    int image_frame_index = image_frame_counts[img_idx] > 1
                        ? (int)(elapsed_time * 12.0f) % image_frame_counts[img_idx] : 0;
#ifdef HIMYM_PACKED_ASSETS
                    const rev::pack::PackedAsset* animated_image_pa =
                        rev::pack::GetPackedAsset(image_cue.asset_key, kPackedAssets, kPackedAssetCount);
                    if (animated_image_pa && image_frame_counts[img_idx] > 1 &&
                        LoadImageTextureFrameFromMemory(animated_image_pa->data, animated_image_pa->size,
                                                        image_frame_index, &animated_image_tex)) {
                        draw_image_tex = &animated_image_tex;
                    }
#else
                    if (image_frame_counts[img_idx] > 1 && image_runtime_paths[img_idx][0] &&
                        LoadImageTextureFrame(image_runtime_paths[img_idx], image_frame_index,
                                              &animated_image_tex)) {
                        draw_image_tex = &animated_image_tex;
                    }
#endif

                    const float viewport_scale = rev::runtime::ComputeAuthoredViewportScale(
                        (float)config.width, (float)config.height);
                    float w = (draw_image_tex->width  * anim_scale * viewport_scale) / (float)config.width  * 2.0f;
                    float h = (draw_image_tex->height * anim_scale * viewport_scale) / (float)config.height * 2.0f;
                    float x =  (anim_x * 2.0f - 1.0f);
                    float y = -((anim_y * 2.0f) - 1.0f);
                    if (!IsSpriteVisible(x, y, w, h)) continue;
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    int u_pos = uniforms.position;
                    int u_sz  = uniforms.size;
                    int u_rot = uniforms.rotation;
                    int u_tex = uniforms.texture;
                    int u_opa = uniforms.opacity;
                    int u_col = uniforms.color;
                    if (u_pos >= 0) rev::shader::SetVec2(sprite_shader, u_pos, x, y);
                    if (u_sz  >= 0) rev::shader::SetVec2(sprite_shader, u_sz, w, h);
                    if (u_rot >= 0) rev::shader::SetFloat(sprite_shader, u_rot, anim_rotation);
                    if (u_tex >= 0) rev::shader::SetInt(sprite_shader, u_tex, 0);
                    if (u_opa >= 0) rev::shader::SetFloat(sprite_shader, u_opa,
                        anim_opacity * ComputeEffectOpacity(
                            image_cue.effect_type, image_cue.fade_in_start, image_cue.fade_in_end,
                            image_cue.fade_out_start, image_cue.fade_out_end, time));
                    if (u_col >= 0) rev::shader::SetVec3(sprite_shader, u_col, 1.0f, 1.0f, 1.0f);
                    float reveal_progress = image_cue.asset_fx.reveal.progress;
                    if (image_cue.asset_fx.reveal.curve_progress >= 0 && image_cue.asset_fx.reveal.curve_progress < curve_count) {
                        const rev::curve::Curve& curve = curves[image_cue.asset_fx.reveal.curve_progress];
                        reveal_progress = rev::curve::Evaluate(curve, curve.duration > 0.0f ? elapsed_time / curve.duration : 0.0f);
                    }
                    if (reveal_progress < 0.0f) reveal_progress = 0.0f;
                    if (reveal_progress > 1.0f) reveal_progress = 1.0f;
                    rev::shader::SetInt(sprite_shader, uniforms.reveal_enabled, image_cue.asset_fx.reveal.enabled ? 1 : 0);
                    rev::shader::SetInt(sprite_shader, uniforms.reveal_type, image_cue.asset_fx.reveal.type);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_progress, reveal_progress);
                    rev::shader::SetInt(sprite_shader, uniforms.reveal_invert, image_cue.asset_fx.reveal.invert ? 1 : 0);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_angle, image_cue.asset_fx.reveal.angle);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_softness, image_cue.asset_fx.reveal.softness);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_scale, image_cue.asset_fx.reveal.scale);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_density, image_cue.asset_fx.reveal.density);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_seed, (float)image_cue.asset_fx.reveal.seed);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_pixel_size, image_cue.asset_fx.reveal.pixel_size);
                    rev::shader::SetVec2(sprite_shader, uniforms.reveal_origin, image_cue.asset_fx.reveal.origin[0], image_cue.asset_fx.reveal.origin[1]);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_frequency, image_cue.asset_fx.reveal.frequency);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_edge_width, image_cue.asset_fx.reveal.edge_width);
                    rev::shader::SetVec4(sprite_shader, uniforms.reveal_edge_color,
                        image_cue.asset_fx.reveal.edge_color[0], image_cue.asset_fx.reveal.edge_color[1],
                        image_cue.asset_fx.reveal.edge_color[2], image_cue.asset_fx.reveal.edge_color[3]);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_edge_intensity, image_cue.asset_fx.reveal.edge_intensity);
                    rev::shader::SetVec3(sprite_shader, uniforms.reveal_target_color,
                        image_cue.asset_fx.reveal.target_color[0], image_cue.asset_fx.reveal.target_color[1],
                        image_cue.asset_fx.reveal.target_color[2]);
                    rev::shader::SetFloat(sprite_shader, uniforms.reveal_color_tolerance, image_cue.asset_fx.reveal.color_tolerance);
                    rev::shader::SetInt(sprite_shader, uniforms.reveal_rgb_channel, image_cue.asset_fx.reveal.rgb_channel);
                    if (glActiveTexture && reveal_mask_texes[img_idx].texture_id != 0) {
                        glActiveTexture(0x84C1u);
                        glBindTexture(GL_TEXTURE_2D, reveal_mask_texes[img_idx].texture_id);
                        rev::shader::SetInt(sprite_shader, uniforms.reveal_mask, 1);
                    }
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    if (!render_layer_post(draw_image_tex->texture_id, x, y, w, h, anim_rotation,
                                           anim_opacity * ComputeEffectOpacity(
                                               image_cue.effect_type, image_cue.fade_in_start, image_cue.fade_in_end,
                                               image_cue.fade_out_start, image_cue.fade_out_end, time),
                                           image_cue.post_effects, image_cue.post_effect_count, elapsed_time)) {
                        glBindTexture(GL_TEXTURE_2D, draw_image_tex->texture_id);
                        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                    }
                    render_asset_shaders(x, y, w, h, anim_rotation, elapsed_time,
                                         image_cue.shaders, image_cue.shader_count, draw_image_tex->texture_id);
                    if (animated_image_tex.texture_id != 0) {
                        glDeleteTextures(1, &animated_image_tex.texture_id);
                    }

                } else if (entries[ei].type == 4) {
                    int anim_idx = entries[ei].cue_idx;
                    AnimatedSpriteCue& cue = animated_sprite_cues[anim_idx];

                    glBindVertexArray(vao);
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(cue.blend_mode);
                    rev::shader::Use(sprite_shader);
                    int animated_uv = rev::shader::GetUniformLocation(sprite_shader, "u_uv_rect");
                    if (animated_uv >= 0) rev::shader::SetVec4(sprite_shader, animated_uv, 0.0f, 0.0f, 1.0f, 1.0f);

                    float elapsed_time = time - cue.cue_start;
                    if (elapsed_time < 0.0f) elapsed_time = 0.0f;
                    ApplySpriteAssetFx(sprite_shader, cue.asset_fx, curves, curve_count, elapsed_time,
                                       animated_reveal_mask_texes[anim_idx].texture_id);

                    float anim_x = cue.x;
                    float anim_y = cue.y;
                    float anim_scale = cue.scale;
                    float anim_rotation = cue.rotation;
                    float anim_opacity = cue.opacity;

                    if (cue.curve_x >= 0 && cue.curve_x < curve_count) {
                        float t = elapsed_time / curves[cue.curve_x].duration;
                        anim_x = rev::curve::Evaluate(curves[cue.curve_x], t);
                    }
                    if (cue.curve_y >= 0 && cue.curve_y < curve_count) {
                        float t = elapsed_time / curves[cue.curve_y].duration;
                        anim_y = rev::curve::Evaluate(curves[cue.curve_y], t);
                    }
                    if (cue.curve_scale >= 0 && cue.curve_scale < curve_count) {
                        float t = elapsed_time / curves[cue.curve_scale].duration;
                        anim_scale = rev::curve::Evaluate(curves[cue.curve_scale], t);
                    }
                    if (cue.curve_rotation >= 0 && cue.curve_rotation < curve_count) {
                        float t = elapsed_time / curves[cue.curve_rotation].duration;
                        anim_rotation = rev::curve::Evaluate(curves[cue.curve_rotation], t);
                    }
                    if (cue.curve_opacity >= 0 && cue.curve_opacity < curve_count) {
                        float t = elapsed_time / curves[cue.curve_opacity].duration;
                        anim_opacity = rev::curve::Evaluate(curves[cue.curve_opacity], t);
                    }

                    float instance_x[rev::runtime::kMaxMenuItems] = {};
                    float instance_y[rev::runtime::kMaxMenuItems] = {};
                    float instance_elapsed[rev::runtime::kMaxMenuItems] = {};
                    int instance_item[rev::runtime::kMaxMenuItems] = {};
                    int instance_count = 0;
                    int scene_sprite_index = -1;
                    if (active_menu && current_scene_index >= 0 && current_scene_index < scene_navigation_count) {
                        int ordinal = 0;
                        const rev::runtime::SceneNavigation& active_scene = scene_navigation[current_scene_index];
                        for (int candidate = 0; candidate < animated_sprite_cue_count; ++candidate) {
                            if (animated_sprite_cues[candidate].cue_start >= active_scene.start_time &&
                                animated_sprite_cues[candidate].cue_start < active_scene.end_time) {
                                if (candidate == anim_idx) { scene_sprite_index = ordinal; break; }
                                ++ordinal;
                            }
                        }
                        for (int item_index = 0; item_index < active_menu->menu.item_count; ++item_index) {
                            const rev::runtime::MenuItem& menu_item = active_menu->menu.items[item_index];
                            if (menu_item.visual_type == 1 &&
                                menu_item.animated_sprite_cue == scene_sprite_index) {
                                instance_x[instance_count] = menu_item.image_x;
                                instance_y[instance_count] = menu_item.image_y;
                                instance_elapsed[instance_count] = active_menu->sprite_animation_time[item_index];
                                instance_item[instance_count] = item_index;
                                ++instance_count;
                            }
                        }
                    }
                    if (instance_count == 0) {
                        instance_x[0] = anim_x;
                        instance_y[0] = anim_y;
                        instance_elapsed[0] = elapsed_time;
                        instance_item[0] = -1;
                        instance_count = 1;
                    }

                    int frame_count = 0;
                    for (const char* p = cue.frame_keys_csv; *p; ++p) if (*p == ';') ++frame_count;
                    if (cue.frame_keys_csv[0]) ++frame_count;
                    if (frame_count <= 0) continue;

                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    int u_pos = uniforms.position;
                    int u_sz  = uniforms.size;
                    int u_rot = uniforms.rotation;
                    int u_tex = uniforms.texture;
                    int u_opa = uniforms.opacity;
                    int u_col = uniforms.color;
                    if (u_rot >= 0) rev::shader::SetFloat(sprite_shader, u_rot, anim_rotation);
                    if (u_tex >= 0) rev::shader::SetInt(sprite_shader, u_tex, 0);
                    if (u_opa >= 0) rev::shader::SetFloat(sprite_shader, u_opa,
                        anim_opacity * ComputeEffectOpacity(
                            cue.effect_type, cue.fade_in_start, cue.fade_in_end,
                            cue.fade_out_start, cue.fade_out_end, time));
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);

                    for (int instance = 0; instance < instance_count; ++instance) {
                        const float animation_elapsed = instance_elapsed[instance];
                        int frame_idx = cue.start_frame;
                        if (cue.fps > 0.0f && animation_elapsed > 0.0f) {
                            float frame_f = animation_elapsed * cue.fps;
                            if (cue.playback_mode == 1) {
                                frame_idx = (int)frame_f;
                                if (frame_idx >= frame_count) frame_idx = frame_count - 1;
                            } else if (cue.playback_mode == 2 && frame_count > 1) {
                                int period = frame_count * 2 - 2;
                                int ping_idx = ((int)frame_f) % period;
                                if (ping_idx < 0) ping_idx += period;
                                frame_idx = (ping_idx >= frame_count) ? (period - ping_idx) : ping_idx;
                            } else {
                                frame_idx = ((int)frame_f) % frame_count;
                                if (frame_idx < 0) frame_idx += frame_count;
                            }
                        }
                        if (cue.curve_frame >= 0 && cue.curve_frame < curve_count) {
                            const rev::curve::Curve& frame_curve = curves[cue.curve_frame];
                            float curve_time = frame_curve.duration > 0.0f
                                ? animation_elapsed / frame_curve.duration : 0.0f;
                            frame_idx = (int)rev::curve::Evaluate(frame_curve, curve_time);
                        }
                        if (frame_idx < 0) frame_idx = 0;
                        if (frame_idx >= frame_count) frame_idx = frame_count - 1;

                        char selected_key[256] = {};
                        char selected_path[512] = {};
                        ExtractCsvItemByIndex(cue.frame_keys_csv, frame_idx, selected_key, sizeof(selected_key));
                        ExtractCsvItemByIndex(cue.frame_paths_csv, frame_idx, selected_path, sizeof(selected_path));
                        if (!selected_key[0]) continue;

                        ImageTexture frame_tex = {};
                        bool frame_loaded = false;
                        int webp_frame_count = 1;
#ifdef HIMYM_PACKED_ASSETS
                        const rev::pack::PackedAsset* pa = rev::pack::GetPackedAsset(selected_key, kPackedAssets, kPackedAssetCount);
                        if (pa) {
                            frame_loaded = LoadImageTextureFromMemory(pa->data, pa->size, &frame_tex);
                            webp_frame_count = GetImageFrameCountFromMemory(pa->data, pa->size);
                            if (webp_frame_count > 1) {
                                int webp_frame = (int)(animation_elapsed * (cue.fps > 0.0f ? cue.fps : 12.0f)) % webp_frame_count;
                                if (frame_loaded) glDeleteTextures(1, &frame_tex.texture_id);
                                frame_tex = {};
                                frame_loaded = LoadImageTextureFrameFromMemory(pa->data, pa->size, webp_frame, &frame_tex);
                            }
                        }
#else
                        char frame_path[512] = {};
                        ResolveRuntimeAssetPath(selected_path[0] ? selected_path : selected_key,
                                                cues_path, frame_path, sizeof(frame_path));
                        frame_loaded = LoadImageTexture(frame_path, &frame_tex);
                        webp_frame_count = GetImageFrameCount(frame_path);
                        if (webp_frame_count > 1) {
                            int webp_frame = (int)(animation_elapsed * (cue.fps > 0.0f ? cue.fps : 12.0f)) % webp_frame_count;
                            if (frame_loaded) glDeleteTextures(1, &frame_tex.texture_id);
                            frame_tex = {};
                            frame_loaded = LoadImageTextureFrame(frame_path, webp_frame, &frame_tex);
                        }
#endif
                        if (!frame_loaded || frame_tex.texture_id == 0) continue;

                        float w = (frame_tex.width * anim_scale) / (float)config.width * 2.0f;
                        float h = (frame_tex.height * anim_scale) / (float)config.height * 2.0f;
                        float x = instance_x[instance] * 2.0f - 1.0f;
                        float y = -(instance_y[instance] * 2.0f - 1.0f);
                        if (!IsSpriteVisible(x, y, w, h)) { glDeleteTextures(1, &frame_tex.texture_id); continue; }
                        if (u_sz >= 0) rev::shader::SetVec2(sprite_shader, u_sz, w, h);
                        if (u_pos >= 0) rev::shader::SetVec2(sprite_shader, u_pos, x, y);
                        bool selected = active_menu && instance_item[instance] == menu_selection;
                        if (u_col >= 0) {
                            if (selected)
                                rev::shader::SetVec3(sprite_shader, u_col,
                                    active_menu->menu.highlight_color[0], active_menu->menu.highlight_color[1],
                                    active_menu->menu.highlight_color[2]);
                            else
                                rev::shader::SetVec3(sprite_shader, u_col, 1.0f, 1.0f, 1.0f);
                        }
                        if (!render_layer_post(frame_tex.texture_id, x, y, w, h, anim_rotation,
                                               anim_opacity * ComputeEffectOpacity(
                                                   cue.effect_type, cue.fade_in_start, cue.fade_in_end,
                                                   cue.fade_out_start, cue.fade_out_end, time),
                                               cue.post_effects, cue.post_effect_count, animation_elapsed)) {
                            glBindTexture(GL_TEXTURE_2D, frame_tex.texture_id);
                            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                        }
                        render_asset_shaders(x, y, w, h, anim_rotation, animation_elapsed,
                                             cue.shaders, cue.shader_count, frame_tex.texture_id);
                        glDeleteTextures(1, &frame_tex.texture_id);
                    }

                }
#if HIMYM_USE_PIXEL
                else if (entries[ei].type == 5) {
                    int pixel_idx = entries[ei].cue_idx;
                    PixelCue& cue = pixel_cues[pixel_idx];
                    PixelAnimation* animation = pixel_animations[pixel_idx];
                    if (!animation) continue;

                    glBindVertexArray(vao);
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(cue.blend_mode);
                    rev::shader::Use(sprite_shader);

                    float elapsed_time = time - cue.cue_start;
                    if (elapsed_time < 0.0f) elapsed_time = 0.0f;
                    ApplySpriteAssetFx(sprite_shader, cue.asset_fx, curves, curve_count, elapsed_time,
                                       pixel_reveal_mask_texes[pixel_idx].texture_id);
                    float anim_x = cue.x;
                    float anim_y = cue.y;
                    float anim_scale = cue.scale;
                    float anim_rotation = cue.rotation;
                    float anim_opacity = cue.opacity;
                    float anim_frame = (float)cue.start_frame;
                    float palette_offset = (float)cue.palette_offset;
                    if (cue.curve_x >= 0 && cue.curve_x < curve_count)
                        anim_x = rev::curve::Evaluate(curves[cue.curve_x], elapsed_time / curves[cue.curve_x].duration);
                    if (cue.curve_y >= 0 && cue.curve_y < curve_count)
                        anim_y = rev::curve::Evaluate(curves[cue.curve_y], elapsed_time / curves[cue.curve_y].duration);
                    if (cue.curve_scale >= 0 && cue.curve_scale < curve_count)
                        anim_scale = rev::curve::Evaluate(curves[cue.curve_scale], elapsed_time / curves[cue.curve_scale].duration);
                    if (cue.curve_rotation >= 0 && cue.curve_rotation < curve_count)
                        anim_rotation = rev::curve::Evaluate(curves[cue.curve_rotation], elapsed_time / curves[cue.curve_rotation].duration);
                    if (cue.curve_opacity >= 0 && cue.curve_opacity < curve_count)
                        anim_opacity = rev::curve::Evaluate(curves[cue.curve_opacity], elapsed_time / curves[cue.curve_opacity].duration);
                    if (cue.curve_frame >= 0 && cue.curve_frame < curve_count)
                        anim_frame = rev::curve::Evaluate(curves[cue.curve_frame], elapsed_time / curves[cue.curve_frame].duration);
                    if (cue.curve_palette_offset >= 0 && cue.curve_palette_offset < curve_count)
                        palette_offset = rev::curve::Evaluate(curves[cue.curve_palette_offset], elapsed_time / curves[cue.curve_palette_offset].duration);

                    int frame_idx = cue.start_frame;
                    if (cue.fps > 0.0f && elapsed_time > 0.0f) {
                        float frame_f = elapsed_time * cue.fps;
                        if (cue.playback_mode == 1) {
                            frame_idx = (int)frame_f;
                            if (frame_idx >= animation->frame_count) frame_idx = animation->frame_count - 1;
                        } else if (cue.playback_mode == 2 && animation->frame_count > 1) {
                            int period = animation->frame_count * 2 - 2;
                            int ping_idx = ((int)frame_f) % period;
                            if (ping_idx < 0) ping_idx += period;
                            frame_idx = (ping_idx >= animation->frame_count) ? (period - ping_idx) : ping_idx;
                        } else {
                            frame_idx = (int)frame_f % animation->frame_count;
                            if (frame_idx < 0) frame_idx += animation->frame_count;
                        }
                    }
                    if (cue.curve_frame >= 0 && cue.curve_frame < curve_count) frame_idx = (int)anim_frame;
                    if (frame_idx < 0) frame_idx = 0;
                    if (frame_idx >= animation->frame_count) frame_idx = animation->frame_count - 1;
                    palette_offset += elapsed_time * (float)cue.palette_cycle_speed;

                    if (cue.snap_to_pixels) {
                        anim_x = floorf(anim_x * config.width + 0.5f) / config.width;
                        anim_y = floorf(anim_y * config.height + 0.5f) / config.height;
                    }
                    unsigned int pixel_texture = 0;
                    if (!UploadPixelFrame(animation, frame_idx, (int)palette_offset, &pixel_texture)) continue;
                    float w = (animation->width * anim_scale) / (float)config.width * 2.0f;
                    float h = (animation->height * anim_scale) / (float)config.height * 2.0f;
                    float x = anim_x * 2.0f - 1.0f;
                    float y = -((anim_y * 2.0f) - 1.0f);
                    if (!IsSpriteVisible(x, y, w, h)) {
                        glDeleteTextures(1, &pixel_texture);
                        continue;
                    }
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    if (uniforms.position >= 0) rev::shader::SetVec2(sprite_shader, uniforms.position, x, y);
                    if (uniforms.size >= 0) rev::shader::SetVec2(sprite_shader, uniforms.size, w, h);
                    if (uniforms.rotation >= 0) rev::shader::SetFloat(sprite_shader, uniforms.rotation, anim_rotation);
                    if (uniforms.texture >= 0) rev::shader::SetInt(sprite_shader, uniforms.texture, 0);
                    if (uniforms.opacity >= 0) rev::shader::SetFloat(sprite_shader, uniforms.opacity, anim_opacity);
                    if (uniforms.color >= 0) rev::shader::SetVec3(sprite_shader, uniforms.color, 1.0f, 1.0f, 1.0f);
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    if (!render_layer_post(pixel_texture, x, y, w, h, anim_rotation, anim_opacity,
                                           cue.post_effects, cue.post_effect_count, elapsed_time)) {
                        glBindTexture(GL_TEXTURE_2D, pixel_texture);
                        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                    }
                    render_asset_shaders(x, y, w, h, anim_rotation, elapsed_time,
                                         cue.shaders, cue.shader_count, pixel_texture);
                    glDeleteTextures(1, &pixel_texture);
                }
#endif
#if HIMYM_USE_PARTICLES
                else if (entries[ei].type == 6) {
                    PixelEmitterCue& cue = pixel_emitter_cues[entries[ei].cue_idx];
                    ImageTexture& emitter_image = pixel_emitter_images[entries[ei].cue_idx];
                    if (cue.visual_source == 0 && emitter_image.texture_id == 0) continue;

                    // Pixel emitters are an independent 2D layer. Establish the
                    // complete sprite state instead of inheriting VAO, depth,
                    // blend, shader, or UV state from the previous layer.
                    glBindVertexArray(vao);
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(cue.blend_mode);
                    rev::shader::Use(sprite_shader);
                    int emitter_uv = rev::shader::GetUniformLocation(sprite_shader, "u_uv_rect");
                    if (emitter_uv >= 0)
                        rev::shader::SetVec4(sprite_shader, emitter_uv, 0.0f, 0.0f, 1.0f, 1.0f);

                    float elapsed_time = time - cue.cue_start;
                    if (elapsed_time < 0.0f) continue;
                    ApplySpriteAssetFx(sprite_shader, cue.asset_fx, curves, curve_count, elapsed_time);
                    rev::particles::EmitterSettings settings = {};
                    auto EvaluateEmitterCurve = [&](int curve_index, float fallback) {
                        if (curve_index < 0 || curve_index >= curve_count) return fallback;
                        const rev::curve::Curve& curve = curves[curve_index];
                        float curve_time = curve.duration > 0.0f ? elapsed_time / curve.duration : 0.0f;
                        return rev::curve::Evaluate(curve, curve_time);
                    };
                    float emitter_x = EvaluateEmitterCurve(cue.curve_x, cue.x);
                    float emitter_y = EvaluateEmitterCurve(cue.curve_y, cue.y);
                    float emitter_scale = EvaluateEmitterCurve(cue.curve_scale, cue.scale);
                    float emitter_rotation = EvaluateEmitterCurve(cue.curve_rotation, cue.rotation);
                    float emitter_opacity = EvaluateEmitterCurve(cue.curve_opacity, cue.opacity);
                    float emission_rate = EvaluateEmitterCurve(cue.curve_emission_rate, cue.emission_rate);
                    float speed_min = EvaluateEmitterCurve(cue.curve_speed_min, cue.speed_min);
                    float speed_max = EvaluateEmitterCurve(cue.curve_speed_max, cue.speed_max);
                    float lifetime_min = EvaluateEmitterCurve(cue.curve_lifetime_min, cue.lifetime_min);
                    float lifetime_max = EvaluateEmitterCurve(cue.curve_lifetime_max, cue.lifetime_max);
                    float scale_min = EvaluateEmitterCurve(cue.curve_scale_min, cue.scale_min);
                    float scale_max = EvaluateEmitterCurve(cue.curve_scale_max, cue.scale_max);
                    float spray_direction_x = cue.direction_x;
                    float spray_direction_y = cue.direction_y;

#if HIMYM_USE_MESH
                    if (cue.attachment_enabled && cue.attachment_mesh_key[0] &&
                        cue.attachment_node_name[0]) {
                        int attached_mesh_index = -1;
                        for (int mesh_index = 0; mesh_index < mesh_cue_count; ++mesh_index) {
                            if (strcmp(mesh_cues[mesh_index].asset_key,
                                       cue.attachment_mesh_key) == 0) {
                                attached_mesh_index = mesh_index;
                                break;
                            }
                        }
                        if (attached_mesh_index >= 0 && mesh_objs[attached_mesh_index]) {
                            MeshCue& attached_cue = mesh_cues[attached_mesh_index];
                            rev::mesh::Mesh* attached_mesh = mesh_objs[attached_mesh_index];
                            int node_index = -1;
                            for (uint32_t imported_index = 0;
                                 imported_index < attached_mesh->imported_node_count; ++imported_index) {
                                const rev::mesh::ImportedNode& node =
                                    attached_mesh->imported_nodes[imported_index];
                                if (node.is_attachment &&
                                    strcmp(node.name, cue.attachment_node_name) == 0) {
                                    node_index = (int)imported_index;
                                    break;
                                }
                            }
                            if (node_index >= 0) {
                                const rev::mesh::ImportedNode& node =
                                    attached_mesh->imported_nodes[node_index];
                                float node_world[16] = {};
                                memcpy(node_world, node.base_world, sizeof(node_world));
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
                                if (attached_mesh->animation_data &&
                                    attached_mesh->animation_count > 0) {
                                    float* deltas =
                                        new float[attached_mesh->imported_node_count * 16];
                                    float attachment_time = time - attached_cue.cue_start;
                                    if (attachment_time < 0.0f) attachment_time = 0.0f;
                                    if (rev::gltf::BuildAnimatedNodeDeltaMatricesAll(
                                            attached_mesh,
                                            (rev::gltf::Animation*)attached_mesh->animation_data,
                                            attached_mesh->animation_count,
                                            attachment_time,
                                            attached_mesh->animation_loop,
                                            deltas,
                                            (int)attached_mesh->imported_node_count)) {
                                        Mat4Multiply(node_world, &deltas[node_index * 16],
                                                     node.base_world);
                                    }
                                    delete[] deltas;
                                }
#endif
                                float model[16], attachment_world[16];
                                float attached_pos[3] = {
                                    attached_cue.pos[0], attached_cue.pos[1], attached_cue.pos[2]
                                };
                                float attached_rot[3] = {
                                    attached_cue.rot[0], attached_cue.rot[1], attached_cue.rot[2]
                                };
                                float attached_scale[3] = {
                                    attached_cue.scale[0], attached_cue.scale[1], attached_cue.scale[2]
                                };
                                float attached_elapsed = time - attached_cue.cue_start;
                                auto EvaluateAttachedCurve = [&](int curve_index, float fallback) {
                                    if (curve_index < 0 || curve_index >= curve_count ||
                                        attached_elapsed < 0.0f) return fallback;
                                    const rev::curve::Curve& curve = curves[curve_index];
                                    float curve_time = curve.duration > 0.0f
                                        ? attached_elapsed / curve.duration : 0.0f;
                                    return rev::curve::Evaluate(curve, curve_time);
                                };
                                attached_pos[0] = EvaluateAttachedCurve(attached_cue.curve_pos_x, attached_pos[0]);
                                attached_pos[1] = EvaluateAttachedCurve(attached_cue.curve_pos_y, attached_pos[1]);
                                attached_pos[2] = EvaluateAttachedCurve(attached_cue.curve_pos_z, attached_pos[2]);
                                attached_rot[0] = EvaluateAttachedCurve(attached_cue.curve_rot_x, attached_rot[0]);
                                attached_rot[1] = EvaluateAttachedCurve(attached_cue.curve_rot_y, attached_rot[1]);
                                attached_rot[2] = EvaluateAttachedCurve(attached_cue.curve_rot_z, attached_rot[2]);
                                attached_scale[0] = EvaluateAttachedCurve(attached_cue.curve_scale_x, attached_scale[0]);
                                attached_scale[1] = EvaluateAttachedCurve(attached_cue.curve_scale_y, attached_scale[1]);
                                attached_scale[2] = EvaluateAttachedCurve(attached_cue.curve_scale_z, attached_scale[2]);
                                Mat4Model(model, attached_pos, attached_rot, attached_scale);
                                Mat4Multiply(attachment_world, model, node_world);
                                float local_origin[3] = {
                                    cue.attachment_offset[0], cue.attachment_offset[1],
                                    cue.attachment_offset[2]
                                };
                                int axis = cue.attachment_axis > 0
                                    ? cue.attachment_axis - 1 : node.attachment_axis;
                                float local_axis[3] = {};
                                AttachmentAxisVector(axis, local_axis);
                                float local_tip[3] = {
                                    local_origin[0] + local_axis[0],
                                    local_origin[1] + local_axis[1],
                                    local_origin[2] + local_axis[2]
                                };
                                float world_origin[3], world_tip[3];
                                TransformPoint3(attachment_world, local_origin, world_origin);
                                TransformPoint3(attachment_world, local_tip, world_tip);

                                float eye[3] = {0.0f, 0.0f, 5.0f};
                                float center[3] = {0.0f, 0.0f, 0.0f};
                                float up[3] = {0.0f, 1.0f, 0.0f};
                                if (attached_cue.use_imported_camera &&
                                    attached_mesh->has_imported_camera) {
                                    eye[0] = attached_mesh->imported_camera_pos[0];
                                    eye[1] = attached_mesh->imported_camera_pos[1];
                                    eye[2] = attached_mesh->imported_camera_pos[2];
                                    center[0] = attached_mesh->imported_camera_target[0];
                                    center[1] = attached_mesh->imported_camera_target[1];
                                    center[2] = attached_mesh->imported_camera_target[2];
                                }
                                float view[16], projection[16];
                                Mat4LookAt(view, eye, center, up);
                                BuildMeshProjection(
                                    projection, attached_mesh,
                                    attached_cue.use_imported_camera != 0,
                                    attached_cue.fov_deg > 0.0f
                                        ? attached_cue.fov_deg : 45.0f,
                                    (float)config.width / (float)config.height);
                                float origin_x, origin_y, tip_x, tip_y;
                                if (ProjectToEmitterSpace(view, projection, world_origin,
                                                          &origin_x, &origin_y) &&
                                    ProjectToEmitterSpace(view, projection, world_tip,
                                                          &tip_x, &tip_y)) {
                                    emitter_x = origin_x;
                                    emitter_y = origin_y;
                                    spray_direction_x = tip_x - origin_x;
                                    spray_direction_y = tip_y - origin_y;
                                }
                            }
                        }
                    }
#endif
                    settings.seed = cue.seed;
                    settings.visual_source = cue.visual_source == 0
                        ? rev::particles::VisualSourceAsset : rev::particles::VisualSourcePrimitive;
                    settings.primitive_shape = (rev::particles::PrimitiveShape)cue.primitive_shape;
                    settings.max_particles = cue.max_particles > 0 ? cue.max_particles : 1;
                    settings.emission_rate = emission_rate;
                    settings.burst_count = cue.burst_count;
                    settings.duration = cue.duration;
                    settings.loop = cue.loop != 0;
                    settings.start_delay = cue.start_delay;
                    settings.simulation_space = (rev::particles::SimulationSpace)cue.simulation_space;
                    settings.direction = {spray_direction_x, spray_direction_y, 0.0f};
                    settings.cone_angle_degrees = cue.cone_angle_degrees;
                    settings.speed = {speed_min, speed_max};
                    settings.lifetime = {lifetime_min, lifetime_max};
                    settings.scale = {scale_min, scale_max};
                    settings.rotation = {cue.rotation_min, cue.rotation_max};
                    settings.angular_velocity = {cue.angular_velocity_min, cue.angular_velocity_max};
                    settings.acceleration = {cue.acceleration_x, cue.acceleration_y, 0.0f};
                    settings.drag = cue.drag;
                    int capacity = settings.max_particles > 256 ? 256 : settings.max_particles;
                    rev::particles::Particle storage[256] = {};
                    rev::particles::ParticleSystem system = {};
                    if (!rev::particles::Initialize(&system, storage, capacity, settings)) continue;
                    const float fixed_step = 1.0f / 120.0f;
                    int step_count = (int)floorf(elapsed_time / fixed_step);
                    for (int step_index = 0; step_index < step_count; ++step_index)
                        rev::particles::Update(&system, fixed_step);
                    float remainder = elapsed_time - (float)step_count * fixed_step;
                    if (remainder > 0.0f) rev::particles::Update(&system, remainder);

                    unsigned int emitter_texture = 0;
                    int emitter_width = 1;
                    int emitter_height = 1;
                    if (cue.visual_source == 0) {
                        emitter_texture = emitter_image.texture_id;
                        emitter_width = emitter_image.width;
                        emitter_height = emitter_image.height;
                    } else {
                        if (!UploadPrimitiveEmitterTexture(&cue, &emitter_texture)) continue;
                        emitter_width = 16;
                        emitter_height = 16;
                    }
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, emitter_texture);
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    if (uniforms.texture >= 0) rev::shader::SetInt(sprite_shader, uniforms.texture, 0);
                    if (uniforms.color >= 0) rev::shader::SetVec3(sprite_shader, uniforms.color, 1.0f, 1.0f, 1.0f);
                    const rev::particles::Particle* particles = rev::particles::GetParticles(&system);
                    for (int particle_index = 0; particle_index < capacity; ++particle_index) {
                        const rev::particles::Particle& particle = particles[particle_index];
                        if (!particle.active) continue;
                        float x = (emitter_x + particle.position.x) * 2.0f - 1.0f;
                        float y = -((emitter_y + particle.position.y) * 2.0f - 1.0f);
                        float size = emitter_scale * particle.scale;
                        float opacity = emitter_opacity;
                        if (particle.lifetime > 0.0f && particle.age / particle.lifetime > 0.8f)
                            opacity *= (1.0f - particle.age / particle.lifetime) * 5.0f;
                        if (uniforms.position >= 0) rev::shader::SetVec2(sprite_shader, uniforms.position, x, y);
                        if (uniforms.size >= 0) rev::shader::SetVec2(sprite_shader, uniforms.size,
                            size * emitter_width * 2.0f / (float)config.width,
                            size * emitter_height * 2.0f / (float)config.height);
                        if (uniforms.rotation >= 0) rev::shader::SetFloat(sprite_shader, uniforms.rotation,
                            emitter_rotation + particle.rotation);
                        if (uniforms.opacity >= 0) rev::shader::SetFloat(sprite_shader, uniforms.opacity, opacity);
                        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                    }
                    if (cue.visual_source == 1) glDeleteTextures(1, &emitter_texture);
                }
#endif
                else if (entries[ei].type == 7) {
                    ShaderTextCue& cue = shader_text_cues[entries[ei].cue_idx];
                    glBindVertexArray(vao);
                    if (depth_on) { glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); depth_on = false; }
                    if (!blend_on) { glEnable(GL_BLEND); blend_on = true; }
                    ApplySpriteBlendMode(cue.blend_mode);
                    ApplySpriteAssetFx(shader_text_shader, cue.asset_fx, curves, curve_count,
                                       time > cue.cue_start ? time - cue.cue_start : 0.0f);
                    DrawShaderText(shader_text_shader, cue, time,
                                   (float)config.width, (float)config.height,
                                   curves, curve_count);
                }
                else if (entries[ei].type == 1) {
                    // Text sprite
                    int text_idx = entries[ei].cue_idx;
                    TextCue& text_cue = text_cues[text_idx];
                    TextTexture& base_text_tex = text_texes[text_idx];
                    bool force_baked = text_force_baked[text_idx];

                    // Mesh rendering may leave a different VAO (or VAO 0) bound.
                    // Sprite fullscreen-quad draws require our gl_VertexID VAO.
                    glBindVertexArray(vao);

                    // 2D overlays must always render on top of 3D regardless of depth buffer state.
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(text_cue.blend_mode);
                    rev::shader::Use(sprite_shader);

                    // Curve evaluation for text
                    float elapsed_time = time - text_cue.cue_start;
                    ApplySpriteAssetFx(sprite_shader, text_cue.asset_fx, curves, curve_count,
                                       elapsed_time < 0.0f ? 0.0f : elapsed_time);
                    float anim_text_x = text_cue.x;
                    float anim_text_y = text_cue.y;
                    float anim_text_size = text_cue.size;
                    float anim_text_rotation = text_cue.rotation;
                    float anim_text_color_r = text_cue.color.r;
                    float anim_text_color_g = text_cue.color.g;
                    float anim_text_color_b = text_cue.color.b;

                    if (elapsed_time >= 0.0f) {
                        if (text_cue.curve_x >= 0 && text_cue.curve_x < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_x].duration;
                            anim_text_x = rev::curve::Evaluate(curves[text_cue.curve_x], t);
                        }
                        if (text_cue.curve_y >= 0 && text_cue.curve_y < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_y].duration;
                            anim_text_y = rev::curve::Evaluate(curves[text_cue.curve_y], t);
                        }
                        if (text_cue.curve_size >= 0 && text_cue.curve_size < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_size].duration;
                            anim_text_size = rev::curve::Evaluate(curves[text_cue.curve_size], t);
                        }
                        if (text_cue.curve_rotation >= 0 && text_cue.curve_rotation < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_rotation].duration;
                            anim_text_rotation = rev::curve::Evaluate(curves[text_cue.curve_rotation], t);
                        }
                        if (text_cue.curve_color_r >= 0 && text_cue.curve_color_r < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_color_r].duration;
                            anim_text_color_r = rev::curve::Evaluate(curves[text_cue.curve_color_r], t);
                        }
                        if (text_cue.curve_color_g >= 0 && text_cue.curve_color_g < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_color_g].duration;
                            anim_text_color_g = rev::curve::Evaluate(curves[text_cue.curve_color_g], t);
                        }
                        if (text_cue.curve_color_b >= 0 && text_cue.curve_color_b < curve_count) {
                            float t = elapsed_time / curves[text_cue.curve_color_b].duration;
                            anim_text_color_b = rev::curve::Evaluate(curves[text_cue.curve_color_b], t);
                        }
                    }

                    TextEffectFrame fx = {};
                    if (!BuildTextEffectFrame(&text_cue, time, &fx)) {
                        continue;
                    }

                    bool has_color_curve = (text_cue.curve_color_r >= 0 || text_cue.curve_color_g >= 0 || text_cue.curve_color_b >= 0);
                    bool has_text_animation = text_cue.animation.version > 0;
                    bool requires_dynamic_text = ((!force_baked) && (text_cue.effect_type >= 3)) ||
                        has_color_curve || has_text_animation || text_cue.color_animation.enabled;

                    float opacity = ComputeEffectOpacity(text_cue.effect_type,
                        text_cue.fade_in_start, text_cue.fade_in_end,
                        text_cue.fade_out_start, text_cue.fade_out_end, time) * fx.opacity_mul;

                    if (text_atlases[text_idx].texture_id != 0) {
                        const char* glyph_text = has_text_animation ? text_cue.text : fx.text;
                        DrawGlyphRun(sprite_shader, &text_atlases[text_idx], glyph_text,
                                     anim_text_x + fx.offset_x, anim_text_y + fx.offset_y,
                                     anim_text_size / text_cue.size, 1.0f, opacity,
                                     anim_text_color_r, anim_text_color_g, anim_text_color_b,
                                     (float)config.width, (float)config.height,
                                     0.0f, 0.0f, 9.0f, 0.0f, 0.0f, time, anim_text_rotation, true,
                                     text_cue.alignment,
                                     has_text_animation ? &text_cue.animation : nullptr,
                                     elapsed_time, &text_cue.color_animation);
                        continue;
                    }

                    if (has_text_animation) {
                        continue;
                    }

                    TextTexture frame_text_tex = base_text_tex;
                    bool has_frame_text = (frame_text_tex.texture_id != 0);
                    bool frame_tex_transient = false;

                    if (requires_dynamic_text && !has_frame_text) {
#ifdef HIMYM_PACKED_ASSETS
                        continue;
#else
                        frame_text_tex = {};
                        if (!RenderTextToTexture(
                                fx.text, text_cue.font_name, anim_text_size,
                                anim_text_color_r, anim_text_color_g, anim_text_color_b,
                                &frame_text_tex)) {
                            continue;
                        }
                        has_frame_text = true;
                        frame_tex_transient = true;
#endif
                    }

                    if (!has_frame_text) {
                        continue;
                    }

                    float size_scale = anim_text_size / text_cue.size;  // Scale based on size curve
                    float w = ((float)frame_text_tex.width  * size_scale) / (float)config.width  * 2.0f;
                    float h = ((float)frame_text_tex.height * size_scale) / (float)config.height * 2.0f;
                    float x =  ((anim_text_x + fx.offset_x) * 2.0f - 1.0f);
                    float y = -(((anim_text_y + fx.offset_y) * 2.0f) - 1.0f);
                    if (text_cue.alignment == rev::runtime::TextAlignmentLeft) x += w * 0.5f;
                    else if (text_cue.alignment == rev::runtime::TextAlignmentRight) x -= w * 0.5f;
                    if (!IsSpriteVisible(x, y, w, h)) continue;
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    int u_pos = uniforms.position;
                    int u_sz  = uniforms.size;
                    int u_rot = uniforms.rotation;
                    int u_tex = uniforms.texture;
                    int u_opa = uniforms.opacity;
                    int u_col = uniforms.color;
                    if (u_pos >= 0) rev::shader::SetVec2(sprite_shader, u_pos, x, y);
                    if (u_sz  >= 0) rev::shader::SetVec2(sprite_shader, u_sz, w, h);
                    if (u_rot >= 0) rev::shader::SetFloat(sprite_shader, u_rot, anim_text_rotation);
                    if (u_tex >= 0) rev::shader::SetInt(sprite_shader, u_tex, 0);
                    if (u_opa >= 0) rev::shader::SetFloat(sprite_shader, u_opa, opacity);
                    if (u_col >= 0) rev::shader::SetVec3(sprite_shader, u_col, 1.0f, 1.0f, 1.0f);
                    int u_uv = uniforms.uv_rect;
                    if (u_uv >= 0) rev::shader::SetVec4(sprite_shader, u_uv, 0.0f, 0.0f, 1.0f, 1.0f);
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, frame_text_tex.texture_id);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

                    if (frame_tex_transient && frame_text_tex.texture_id != 0) {
                        glDeleteTextures(1, &frame_text_tex.texture_id);
                    }

                } else if (entries[ei].type == 3) {
                    // Scroll text sprite (always dynamic)
                    int scroll_idx = entries[ei].cue_idx;
                    ScrollTextCue& cue = scroll_text_cues[scroll_idx];

                    glBindVertexArray(vao);
                    if (depth_on) {
                        glDisable(GL_DEPTH_TEST);
                        glDepthMask(GL_FALSE);
                        depth_on = false;
                    }
                    if (!blend_on) {
                        glEnable(GL_BLEND);
                        blend_on = true;
                    }
                    ApplySpriteBlendMode(cue.blend_mode);
                    rev::shader::Use(sprite_shader);

                    float elapsed_time = time - cue.cue_start;
                    if (elapsed_time < 0.0f) elapsed_time = 0.0f;
                    ApplySpriteAssetFx(sprite_shader, cue.asset_fx, curves, curve_count, elapsed_time);

                    float anim_x = cue.x;
                    float anim_y = cue.y;
                    float anim_speed = cue.speed;
                    float anim_size = cue.size;
                    float anim_rotation = cue.rotation;
                    float anim_opacity = cue.opacity;
                    float anim_color_r = cue.color.r;
                    float anim_color_g = cue.color.g;
                    float anim_color_b = cue.color.b;
                    float anim_wave_amp = cue.wave_amp;
                    float anim_wave_freq = cue.wave_freq;
                    float anim_wave_length = cue.wave_length;
                    float anim_jitter_amp = cue.jitter_amp;
                    float anim_jitter_freq = cue.jitter_freq;

                    if (cue.curve_x >= 0 && cue.curve_x < curve_count) {
                        float t = elapsed_time / curves[cue.curve_x].duration;
                        anim_x = rev::curve::Evaluate(curves[cue.curve_x], t);
                    }
                    if (cue.curve_y >= 0 && cue.curve_y < curve_count) {
                        float t = elapsed_time / curves[cue.curve_y].duration;
                        anim_y = rev::curve::Evaluate(curves[cue.curve_y], t);
                    }
                    if (cue.curve_speed >= 0 && cue.curve_speed < curve_count) {
                        float t = elapsed_time / curves[cue.curve_speed].duration;
                        anim_speed = rev::curve::Evaluate(curves[cue.curve_speed], t);
                    }
                    if (cue.curve_size >= 0 && cue.curve_size < curve_count) {
                        float t = elapsed_time / curves[cue.curve_size].duration;
                        anim_size = rev::curve::Evaluate(curves[cue.curve_size], t);
                    }
                    if (cue.curve_rotation >= 0 && cue.curve_rotation < curve_count) {
                        float t = elapsed_time / curves[cue.curve_rotation].duration;
                        anim_rotation = rev::curve::Evaluate(curves[cue.curve_rotation], t);
                    }
                    if (cue.curve_opacity >= 0 && cue.curve_opacity < curve_count) {
                        float t = elapsed_time / curves[cue.curve_opacity].duration;
                        anim_opacity = rev::curve::Evaluate(curves[cue.curve_opacity], t);
                    }
                    if (cue.curve_color_r >= 0 && cue.curve_color_r < curve_count) {
                        float t = elapsed_time / curves[cue.curve_color_r].duration;
                        anim_color_r = rev::curve::Evaluate(curves[cue.curve_color_r], t);
                    }
                    if (cue.curve_color_g >= 0 && cue.curve_color_g < curve_count) {
                        float t = elapsed_time / curves[cue.curve_color_g].duration;
                        anim_color_g = rev::curve::Evaluate(curves[cue.curve_color_g], t);
                    }
                    if (cue.curve_color_b >= 0 && cue.curve_color_b < curve_count) {
                        float t = elapsed_time / curves[cue.curve_color_b].duration;
                        anim_color_b = rev::curve::Evaluate(curves[cue.curve_color_b], t);
                    }
                    if (cue.curve_wave_amp >= 0 && cue.curve_wave_amp < curve_count) {
                        float t = elapsed_time / curves[cue.curve_wave_amp].duration;
                        anim_wave_amp = rev::curve::Evaluate(curves[cue.curve_wave_amp], t);
                    }
                    if (cue.curve_wave_freq >= 0 && cue.curve_wave_freq < curve_count) {
                        float t = elapsed_time / curves[cue.curve_wave_freq].duration;
                        anim_wave_freq = rev::curve::Evaluate(curves[cue.curve_wave_freq], t);
                    }
                    if (cue.curve_wave_length >= 0 && cue.curve_wave_length < curve_count) {
                        float t = elapsed_time / curves[cue.curve_wave_length].duration;
                        anim_wave_length = rev::curve::Evaluate(curves[cue.curve_wave_length], t);
                    }
                    if (cue.curve_jitter_amp >= 0 && cue.curve_jitter_amp < curve_count) {
                        float t = elapsed_time / curves[cue.curve_jitter_amp].duration;
                        anim_jitter_amp = rev::curve::Evaluate(curves[cue.curve_jitter_amp], t);
                    }
                    if (cue.curve_jitter_freq >= 0 && cue.curve_jitter_freq < curve_count) {
                        float t = elapsed_time / curves[cue.curve_jitter_freq].duration;
                        anim_jitter_freq = rev::curve::Evaluate(curves[cue.curve_jitter_freq], t);
                    }

                    auto clamp01 = [](float v) {
                        if (v < 0.0f) return 0.0f;
                        if (v > 1.0f) return 1.0f;
                        return v;
                    };

                    const float viewport_text_scale = rev::runtime::ComputeTextViewportScale(
                        (float)config.width, (float)config.height);
                    float size_scale = (cue.size > 0.0f ? anim_size / cue.size : 1.0f) *
                        viewport_text_scale;
                    float travel = rev::runtime::ComputeScrollTextTravel(
                        &scroll_text_atlases[scroll_idx], cue.text, cue.direction,
                        size_scale, cue.spacing, cue.wrap_gap,
                        (float)config.width, (float)config.height,
                        anim_x, anim_y, cue.loop_mode);
                    float wrapped = elapsed_time * anim_speed;
                    if (cue.loop_mode == 0) {
                        float speed_abs = fabsf(anim_speed);
                        if (speed_abs < 0.0001f) speed_abs = 0.0001f;
                        float cycle_duration = travel / speed_abs;
                        float local_time = fmodf(elapsed_time, cycle_duration);
                        if (local_time < 0.0f) local_time += cycle_duration;
                        wrapped = local_time * anim_speed;
                    } else {
                        wrapped = elapsed_time * anim_speed;
                        if (wrapped > travel) wrapped = travel;
                        if (wrapped < -travel) wrapped = -travel;
                    }

                    float dir_x = 0.0f;
                    float dir_y = 0.0f;
                    if (cue.direction == 0) dir_x = -1.0f;
                    else if (cue.direction == 1) dir_x = 1.0f;
                    else if (cue.direction == 2) dir_y = -1.0f;
                    else dir_y = 1.0f;

                    float wave_phase = elapsed_time * anim_wave_freq * 6.2831853f;
                    float jitter_phase = elapsed_time * anim_jitter_freq * 6.2831853f;
                    float wave_offset = sinf(wave_phase) * anim_wave_amp;
                    float jitter_x = sinf(jitter_phase * 1.7f) * anim_jitter_amp;
                    float jitter_y = cosf(jitter_phase * 1.3f) * anim_jitter_amp;
                    float distortion = cue.distortion * sinf(elapsed_time * 17.0f);

                    float glow_boost = cue.glow * 0.28f;
                    float chroma = cue.chroma_shift;
                    float draw_r = clamp01(anim_color_r + glow_boost + chroma * 0.25f);
                    float draw_g = clamp01(anim_color_g + glow_boost * 0.8f);
                    float draw_b = clamp01(anim_color_b + glow_boost + chroma * 0.6f);

                    float effective_size = anim_size * (1.0f + cue.outline * 0.08f + fabsf(distortion) * 0.05f);
                    if (effective_size < 4.0f) effective_size = 4.0f;

                    char glyph_scroll_text[512] = {};
                    rev::runtime::BuildScrollTextRun(
                        cue.text, glyph_scroll_text, sizeof(glyph_scroll_text));

                    TextTexture frame_text_tex = {};
                    bool frame_tex_transient = false;
                    bool force_baked = scroll_text_force_baked[scroll_idx];
                    if (force_baked && !cue.color_animation.enabled) {
                        frame_text_tex = scroll_text_texes[scroll_idx];
                        if (frame_text_tex.texture_id == 0) {
                            continue;
                        }
                    }

                    float fade_mul = ComputeEffectOpacity(1,
                        cue.fade_in_start, cue.fade_in_end,
                        cue.fade_out_start, cue.fade_out_end,
                        time);
                    float opacity = clamp01(anim_opacity * fade_mul * (1.0f + cue.shadow * 0.1f));
                    float glyph_scale = (cue.size > 0.0f ? (anim_size / cue.size) : 1.0f) *
                        viewport_text_scale;

                    float spacing_mul = (cue.spacing <= 0.01f) ? 0.01f : cue.spacing;
                    float scroll_x = anim_x + dir_x * wrapped + jitter_x + distortion;
                    float scroll_y = anim_y + dir_y * wrapped + jitter_y;
                    if (cue.direction <= 1) scroll_y += wave_offset;
                    else scroll_x += wave_offset;
                    if ((!force_baked || cue.color_animation.enabled) && scroll_text_atlases[scroll_idx].texture_id != 0) {
                        DrawGlyphRun(sprite_shader, &scroll_text_atlases[scroll_idx], glyph_scroll_text,
                                     scroll_x - jitter_x, scroll_y - jitter_y - wave_offset,
                                     glyph_scale, cue.spacing, opacity,
                                     draw_r, draw_g, draw_b,
                                     (float)config.width, (float)config.height,
                                     anim_wave_amp, anim_wave_freq,
                                     anim_wave_length,
                                     anim_jitter_amp, anim_jitter_freq, elapsed_time, anim_rotation,
                                     cue.direction <= 1, rev::runtime::TextAlignmentCenter,
                                     nullptr, elapsed_time, &cue.color_animation);
                        continue;
                    }
                    if (!force_baked || frame_text_tex.texture_id == 0) {
                        continue;
                    }
                    float w = ((float)frame_text_tex.width  * spacing_mul * size_scale) / (float)config.width  * 2.0f;
                    float h = ((float)frame_text_tex.height * size_scale) / (float)config.height * 2.0f;
                    float x = (scroll_x * 2.0f - 1.0f);
                    float y = -((scroll_y * 2.0f) - 1.0f);
                    if (!IsSpriteVisible(x, y, w, h)) {
                        if (frame_tex_transient && frame_text_tex.texture_id != 0) {
                            glDeleteTextures(1, &frame_text_tex.texture_id);
                        }
                        continue;
                    }
                    const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                    int u_pos = uniforms.position;
                    int u_sz  = uniforms.size;
                    int u_rot = uniforms.rotation;
                    int u_tex = uniforms.texture;
                    int u_opa = uniforms.opacity;
                    int u_col = uniforms.color;
                    if (u_pos >= 0) rev::shader::SetVec2(sprite_shader, u_pos, x, y);
                    if (u_sz  >= 0) rev::shader::SetVec2(sprite_shader, u_sz, w, h);
                    if (u_rot >= 0) rev::shader::SetFloat(sprite_shader, u_rot, anim_rotation);
                    if (u_tex >= 0) rev::shader::SetInt(sprite_shader, u_tex, 0);
                    if (u_opa >= 0) rev::shader::SetFloat(sprite_shader, u_opa, opacity);
                    if (u_col >= 0) rev::shader::SetVec3(sprite_shader, u_col, 1.0f, 1.0f, 1.0f);
                    int u_uv = uniforms.uv_rect;
                    if (u_uv >= 0) rev::shader::SetVec4(sprite_shader, u_uv, 0.0f, 0.0f, 1.0f, 1.0f);
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, frame_text_tex.texture_id);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

                    if (frame_tex_transient && frame_text_tex.texture_id != 0) {
                        glDeleteTextures(1, &frame_text_tex.texture_id);
                    }

                }
#if HIMYM_USE_MESH
                else {
                    // 3D mesh
                    int mesh_idx = entries[ei].cue_idx;
                    MeshCue& mesh_cue = mesh_cues[mesh_idx];
                    rev::mesh::Mesh* mesh_obj = mesh_objs[mesh_idx];
                    if (!mesh_obj) {
                        continue;
                    }

                    const bool mesh_asset_fx = mesh_cue.asset_fx.reveal.enabled &&
                        layer_fbo && layer_texture && layer_depth && scene_fbo_ready && sprite_shader;
                    if (mesh_asset_fx) {
                        glBindFramebuffer_rt(0x8D40, layer_fbo);
                        glViewport(0, 0, config.width, config.height);
                        glDisable(GL_BLEND);
                        glDepthMask(GL_TRUE);
                        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                        blend_on = false;
                        depth_on = false;
                    }

                    if (!depth_on) {
                        glEnable(0x0B71);        // GL_DEPTH_TEST
                        glDepthMask(GL_TRUE);    // Re-enable depth writes after 2D overlay passes
                        // Don't clear depth here - already cleared before layer pass
                        depth_on = true;
                    }
                    if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                    rev::shader::Use(mesh_shader);
                    
                    // Animated transform (start with cue values)

                // Ensure next frame can clear depth regardless of what the last layer type was.
                glDepthMask(GL_TRUE);
                    float anim_pos[3] = {mesh_cue.pos[0], mesh_cue.pos[1], mesh_cue.pos[2]};
                    float anim_rot[3] = {mesh_cue.rot[0], mesh_cue.rot[1], mesh_cue.rot[2]};
                    float anim_scale[3] = {mesh_cue.scale[0], mesh_cue.scale[1], mesh_cue.scale[2]};
                    float anim_color[4] = {mesh_cue.color[0], mesh_cue.color[1], mesh_cue.color[2], mesh_cue.color[3]};
                    float anim_mesh_size = mesh_cue.mesh_size;
                    float anim_metallic = mesh_cue.metallic;
                    float anim_roughness = mesh_cue.roughness;
                    float anim_fov = (mesh_cue.fov_deg > 0.0f) ? mesh_cue.fov_deg : 45.0f;

                    // Keep built-in mesh animation in sync with visibility when fade-in starts later than cue start.
                    float animation_start_time = mesh_cue.cue_start;
                    if (mesh_cue.fade_in_start > animation_start_time) {
                        animation_start_time = mesh_cue.fade_in_start;
                    }
                    float animation_elapsed_time = time - animation_start_time;
                    if (animation_elapsed_time < 0.0f) {
                        animation_elapsed_time = 0.0f;
                    }
                    float* node_delta_mats = nullptr;
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
                    if (mesh_obj->animation_data && mesh_obj->animation_count > 0 &&
                        mesh_obj->imported_nodes && mesh_obj->imported_node_count > 0) {
                        rev::gltf::Animation* anims = (rev::gltf::Animation*)mesh_obj->animation_data;
                        node_delta_mats = new float[mesh_obj->imported_node_count * 16];
                        if (!rev::gltf::BuildAnimatedNodeDeltaMatricesAll(mesh_obj,
                                                                         anims,
                                                                         mesh_obj->animation_count,
                                                                         animation_elapsed_time,
                                                                         mesh_obj->animation_loop,
                                                                         node_delta_mats,
                                                                         (int)mesh_obj->imported_node_count)) {
                            delete[] node_delta_mats;
                            node_delta_mats = nullptr;
                        }
                    }
#endif
                    
                    // Curve evaluation for mesh
                    float elapsed_time = time - mesh_cue.cue_start;
                    if (elapsed_time >= 0.0f) {
                        if (mesh_cue.curve_pos_x >= 0 && mesh_cue.curve_pos_x < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_pos_x].duration;
                            anim_pos[0] = rev::curve::Evaluate(curves[mesh_cue.curve_pos_x], t);
                        }
                        if (mesh_cue.curve_pos_y >= 0 && mesh_cue.curve_pos_y < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_pos_y].duration;
                            anim_pos[1] = rev::curve::Evaluate(curves[mesh_cue.curve_pos_y], t);
                        }
                        if (mesh_cue.curve_pos_z >= 0 && mesh_cue.curve_pos_z < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_pos_z].duration;
                            anim_pos[2] = rev::curve::Evaluate(curves[mesh_cue.curve_pos_z], t);
                        }
                        if (mesh_cue.curve_rot_x >= 0 && mesh_cue.curve_rot_x < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_rot_x].duration;
                            anim_rot[0] = rev::curve::Evaluate(curves[mesh_cue.curve_rot_x], t);
                        }
                        if (mesh_cue.curve_rot_y >= 0 && mesh_cue.curve_rot_y < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_rot_y].duration;
                            anim_rot[1] = rev::curve::Evaluate(curves[mesh_cue.curve_rot_y], t);
                        }
                        if (mesh_cue.curve_rot_z >= 0 && mesh_cue.curve_rot_z < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_rot_z].duration;
                            anim_rot[2] = rev::curve::Evaluate(curves[mesh_cue.curve_rot_z], t);
                        }
                        if (mesh_cue.curve_scale_x >= 0 && mesh_cue.curve_scale_x < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_scale_x].duration;
                            anim_scale[0] = rev::curve::Evaluate(curves[mesh_cue.curve_scale_x], t);
                        }
                        if (mesh_cue.curve_scale_y >= 0 && mesh_cue.curve_scale_y < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_scale_y].duration;
                            anim_scale[1] = rev::curve::Evaluate(curves[mesh_cue.curve_scale_y], t);
                        }
                        if (mesh_cue.curve_scale_z >= 0 && mesh_cue.curve_scale_z < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_scale_z].duration;
                            anim_scale[2] = rev::curve::Evaluate(curves[mesh_cue.curve_scale_z], t);
                        }
                        if (mesh_cue.curve_color_r >= 0 && mesh_cue.curve_color_r < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_color_r].duration;
                            anim_color[0] = rev::curve::Evaluate(curves[mesh_cue.curve_color_r], t);
                        }
                        if (mesh_cue.curve_color_g >= 0 && mesh_cue.curve_color_g < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_color_g].duration;
                            anim_color[1] = rev::curve::Evaluate(curves[mesh_cue.curve_color_g], t);
                        }
                        if (mesh_cue.curve_color_b >= 0 && mesh_cue.curve_color_b < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_color_b].duration;
                            anim_color[2] = rev::curve::Evaluate(curves[mesh_cue.curve_color_b], t);
                        }
                        if (mesh_cue.curve_color_a >= 0 && mesh_cue.curve_color_a < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_color_a].duration;
                            anim_color[3] = rev::curve::Evaluate(curves[mesh_cue.curve_color_a], t);
                        }
                        if (mesh_cue.curve_mesh_size >= 0 && mesh_cue.curve_mesh_size < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_mesh_size].duration;
                            anim_mesh_size = rev::curve::Evaluate(curves[mesh_cue.curve_mesh_size], t);
                        }
                        if (mesh_cue.curve_metallic >= 0 && mesh_cue.curve_metallic < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_metallic].duration;
                            anim_metallic = rev::curve::Evaluate(curves[mesh_cue.curve_metallic], t);
                        }
                        if (mesh_cue.curve_roughness >= 0 && mesh_cue.curve_roughness < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_roughness].duration;
                            anim_roughness = rev::curve::Evaluate(curves[mesh_cue.curve_roughness], t);
                        }
                        if (mesh_cue.curve_fov >= 0 && mesh_cue.curve_fov < curve_count) {
                            float t = elapsed_time / curves[mesh_cue.curve_fov].duration;
                            anim_fov = rev::curve::Evaluate(curves[mesh_cue.curve_fov], t);
                        }
                    }
                    
                    // Update and apply animation if present.
                    // Imported multi-node meshes use per-node delta matrices later during slot draws.
#if HIMYM_USE_GLTF && defined(REV_GLTF_AVAILABLE)
                    if (mesh_obj->current_animation >= 0) {
                        rev::gltf::Animation* anims = (rev::gltf::Animation*)mesh_obj->animation_data;
                        if (anims && (!mesh_obj->imported_nodes || mesh_obj->imported_node_count == 0)) {
                            if (time < animation_start_time) {
                                mesh_obj->animation_time = 0.0f;
                            } else {
                                rev::gltf::UpdateMeshAnimation(mesh_obj, dt);
                            }
                            float translation[3], rotation[4], scale[3];
                            rev::gltf::EvaluateAnimation(&anims[mesh_obj->current_animation],
                                                        mesh_obj->animation_time,
                                                        translation, rotation, scale);
                            rev::gltf::ApplyAnimationTransform(anim_pos, anim_rot, anim_scale,
                                                              translation, rotation, scale);
                        }
                    }
#endif

                    // Apply mesh_size curve as a uniform scale factor relative to authored base size.
                    // This makes curve_mesh_size visible for pre-created procedural meshes and glTF meshes.
                    if (anim_mesh_size > 0.0f) {
                        float base_size = (mesh_cue.mesh_size > 0.0f) ? mesh_cue.mesh_size : 1.0f;
                        float mesh_size_scale = anim_mesh_size / base_size;
                        if (mesh_size_scale < 0.0001f) {
                            mesh_size_scale = 0.0001f;
                        }
                        anim_scale[0] *= mesh_size_scale;
                        anim_scale[1] *= mesh_size_scale;
                        anim_scale[2] *= mesh_size_scale;
                    }


                    float aspect = (float)config.width / (float)config.height;
                    float eye[3]    = {0.0f, 0.0f, 5.0f};
                    float center[3] = {0.0f, 0.0f, 0.0f};
                    float up_v[3]   = {0.0f, 1.0f, 0.0f};
                    float view_mat[16], proj_mat[16], model_mat[16];
                    if (anim_fov < 1.0f) anim_fov = 1.0f;
                    if (anim_fov > 170.0f) anim_fov = 170.0f;
                    BuildMeshProjection(proj_mat, mesh_obj,
                        mesh_cue.use_imported_camera != 0,
                        anim_fov, aspect);
                    Mat4LookAt(view_mat, eye, center, up_v);
                    Mat4Model(model_mat, anim_pos, anim_rot, anim_scale);  // Use animated transform
                    float light_direction[3] = {-0.45f, -1.0f, -0.35f};
                    const bool imported_light = mesh_cue.use_imported_light && mesh_obj->has_imported_light;
                    const bool directional_light = !imported_light || mesh_obj->imported_light_type == 1;
                    const bool spot_light = imported_light && mesh_obj->imported_light_type == 3;
                    if (imported_light && (directional_light || spot_light)) {
                        memcpy(light_direction, mesh_obj->imported_light_direction, sizeof(light_direction));
                        if (node_delta_mats && mesh_obj->imported_light_node_index >= 0 &&
                            mesh_obj->imported_light_node_index < (int)mesh_obj->imported_node_count) {
                            const float* d = &node_delta_mats[mesh_obj->imported_light_node_index * 16];
                            const float x=light_direction[0], y=light_direction[1], z=light_direction[2];
                            light_direction[0]=d[0]*x+d[4]*y+d[8]*z;
                            light_direction[1]=d[1]*x+d[5]*y+d[9]*z;
                            light_direction[2]=d[2]*x+d[6]*y+d[10]*z;
                        }
                    }
                    if (directional_light) {
                        rev::mesh::RenderDirectionalShadow(&mesh_shadow, mesh_obj, model_mat, light_direction);
                        rev::shader::Use(mesh_shader);
                    }
                    rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_directional"), directional_light ? 1 : 0);
                    rev::shader::SetVec3(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_color"), mesh_obj->imported_light_color[0], mesh_obj->imported_light_color[1], mesh_obj->imported_light_color[2]);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_intensity"), imported_light ? mesh_obj->imported_light_intensity : 1.0f);
                    rev::shader::SetInt(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_type"), imported_light ? mesh_obj->imported_light_type : 1);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_range"), mesh_obj->imported_light_range);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_spot_inner"), mesh_obj->imported_light_inner_cone);
                    rev::shader::SetFloat(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_spot_outer"), mesh_obj->imported_light_outer_cone);
                    rev::shader::SetVec3(mesh_shader, rev::shader::GetUniformLocation(mesh_shader, "u_light_direction"), light_direction[0], light_direction[1], light_direction[2]);
                    typedef void (APIENTRY *PFNGLUNIFORMMATRIX4FVPROC)(int, int, unsigned char, const float*);
                    auto glUniformMatrix4fv_fn = (PFNGLUNIFORMMATRIX4FVPROC)wglGetProcAddress("glUniformMatrix4fv");
                    int loc_model = rev::shader::GetUniformLocation(mesh_shader, "u_model");
                    if (mesh_cue.use_imported_camera && mesh_obj->has_imported_camera) {
                        if (mesh_obj->imported_camera_node_index >= 0 &&
                            mesh_obj->imported_camera_node_index < (int)mesh_obj->imported_node_count) {
                            float camera_world[16] = {};
                            const float* base_world = mesh_obj->imported_nodes[mesh_obj->imported_camera_node_index].base_world;
                            if (node_delta_mats) {
                                const float* camera_delta = &node_delta_mats[mesh_obj->imported_camera_node_index * 16];
                                Mat4Multiply(camera_world, camera_delta, base_world);
                            } else {
                                memcpy(camera_world, base_world, sizeof(camera_world));
                            }

                            eye[0] = camera_world[12];
                            eye[1] = camera_world[13];
                            eye[2] = camera_world[14];

                            float forward[3] = {-camera_world[8], -camera_world[9], -camera_world[10]};
                            float forward_len = sqrtf(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
                            if (forward_len > 0.000001f) {
                                forward[0] /= forward_len;
                                forward[1] /= forward_len;
                                forward[2] /= forward_len;
                            }

                            up_v[0] = camera_world[4];
                            up_v[1] = camera_world[5];
                            up_v[2] = camera_world[6];
                            float up_len = sqrtf(up_v[0] * up_v[0] + up_v[1] * up_v[1] + up_v[2] * up_v[2]);
                            if (up_len > 0.000001f) {
                                up_v[0] /= up_len;
                                up_v[1] /= up_len;
                                up_v[2] /= up_len;
                            }

                            center[0] = eye[0] + forward[0];
                            center[1] = eye[1] + forward[1];
                            center[2] = eye[2] + forward[2];
                        } else {
                            eye[0] = mesh_obj->imported_camera_pos[0];
                            eye[1] = mesh_obj->imported_camera_pos[1];
                            eye[2] = mesh_obj->imported_camera_pos[2];
                            center[0] = mesh_obj->imported_camera_target[0];
                            center[1] = mesh_obj->imported_camera_target[1];
                            center[2] = mesh_obj->imported_camera_target[2];
                        }
                        anim_fov = mesh_obj->imported_camera_fov_deg;
                    }
                    if (anim_fov < 1.0f) anim_fov = 1.0f;
                    if (anim_fov > 170.0f) anim_fov = 170.0f;
                    Mat4LookAt(view_mat, eye, center, up_v);
                    Mat4Perspective(proj_mat, anim_fov * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
                    if (glUniformMatrix4fv_fn) {
                        glUniformMatrix4fv_fn(loc_model, 1,0,model_mat);
                        glUniformMatrix4fv_fn(rev::shader::GetUniformLocation(mesh_shader,"u_view"),  1,0,view_mat);
                        glUniformMatrix4fv_fn(rev::shader::GetUniformLocation(mesh_shader,"u_projection"),1,0,proj_mat);
                    }
                    float light_pos[3] = {3.0f, 5.0f, 4.0f};
                    if (mesh_cue.use_imported_light && mesh_obj->has_imported_light) {
                        const float* light_delta = nullptr;
                        if (node_delta_mats && mesh_obj->imported_light_node_index >= 0 &&
                            mesh_obj->imported_light_node_index < (int)mesh_obj->imported_node_count) {
                            light_delta = &node_delta_mats[mesh_obj->imported_light_node_index * 16];
                        }
                        if (light_delta) {
                            const float* base_light = mesh_obj->imported_light_pos;
                            light_pos[0] = light_delta[0] * base_light[0] + light_delta[4] * base_light[1] + light_delta[8]  * base_light[2] + light_delta[12];
                            light_pos[1] = light_delta[1] * base_light[0] + light_delta[5] * base_light[1] + light_delta[9]  * base_light[2] + light_delta[13];
                            light_pos[2] = light_delta[2] * base_light[0] + light_delta[6] * base_light[1] + light_delta[10] * base_light[2] + light_delta[14];
                        } else {
                            light_pos[0] = mesh_obj->imported_light_pos[0];
                            light_pos[1] = mesh_obj->imported_light_pos[1];
                            light_pos[2] = mesh_obj->imported_light_pos[2];
                        }
                    }
                    int loc_light = rev::shader::GetUniformLocation(mesh_shader, "u_light_pos");
                    int loc_vpos  = rev::shader::GetUniformLocation(mesh_shader, "u_view_pos");
                    int loc_color = rev::shader::GetUniformLocation(mesh_shader, "u_color");
                    int loc_metal = rev::shader::GetUniformLocation(mesh_shader, "u_metallic");
                    int loc_rough = rev::shader::GetUniformLocation(mesh_shader, "u_roughness");
                    if (loc_light >= 0) rev::shader::SetVec3(mesh_shader, loc_light, light_pos[0], light_pos[1], light_pos[2]);
                    if (spot_light) {
                        rev::mesh::RenderSpotShadow(&mesh_shadow, mesh_obj, model_mat, light_pos,
                            light_direction, mesh_obj->imported_light_outer_cone,
                            mesh_obj->imported_light_range);
                        rev::shader::Use(mesh_shader);
                    }
                    rev::mesh::BindDirectionalShadow((directional_light || spot_light) ? &mesh_shadow : nullptr, mesh_shader);
                    if (loc_vpos  >= 0) rev::shader::SetVec3(mesh_shader, loc_vpos, eye[0], eye[1], eye[2]);
                    float opa = ComputeEffectOpacity(mesh_cue.effect_type,
                        mesh_cue.fade_in_start, mesh_cue.fade_in_end,
                        mesh_cue.fade_out_start, mesh_cue.fade_out_end, time);
                    float cue_col[4] = {anim_color[0], anim_color[1], anim_color[2], anim_color[3] * opa};
                    typedef void (APIENTRY *PFNGLUNIFORM4FVPROC)(int, int, const float*);
                    auto glUniform4fv_fn = (PFNGLUNIFORM4FVPROC)wglGetProcAddress("glUniform4fv");
                    if (loc_color >= 0 && glUniform4fv_fn) {
                        glUniform4fv_fn(loc_color, 1, cue_col);
                    }

                    if (loc_metal >= 0) rev::shader::SetFloat(mesh_shader, loc_metal, anim_metallic);
                    if (loc_rough >= 0) rev::shader::SetFloat(mesh_shader, loc_rough, anim_roughness);
                    if (mesh_cue.cull_mode == 1) {
                        glEnable(GL_CULL_FACE);
                        glCullFace(GL_BACK);
                    } else if (mesh_cue.cull_mode == 2) {
                        glEnable(GL_CULL_FACE);
                        glCullFace(GL_FRONT);
                    } else {
                        glDisable(GL_CULL_FACE);
                    }
                    
                    // Bind texture if available
                    int loc_has_tex = rev::shader::GetUniformLocation(mesh_shader, "u_has_texture");
                    int loc_tex = rev::shader::GetUniformLocation(mesh_shader, "u_base_color_texture");
                    int loc_emissive_color = rev::shader::GetUniformLocation(mesh_shader, "u_emissive_color");
                    int loc_emissive_strength = rev::shader::GetUniformLocation(mesh_shader, "u_emissive_strength");
                    bool rendered_slot = false;
                    // Pass 0: opaque slots. Pass 1: transparent slots.
                    for (int pass = 0; pass < 2; ++pass) {
                        bool pass_transparent = (pass == 1);
                        bool pass_started = false;

                        for (uint32_t si = 0; si < mesh_obj->material_slot_count; ++si) {
                            const rev::mesh::MaterialSlot& slot = mesh_obj->material_slots[si];
                            bool slot_transparent = (cue_col[3] < 0.999f) || (((slot.diffuse_color >> 24) & 0xFF) < 255);
                            if (slot_transparent != pass_transparent) {
                                continue;
                            }

                            if (!pass_started) {
                                if (pass_transparent) {
                                    if (!blend_on) {
                                        glEnable(GL_BLEND);
                                        blend_on = true;
                                    }
                                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                                    glDepthMask(GL_FALSE);
                                } else {
                                    if (blend_on) {
                                        glDisable(GL_BLEND);
                                        blend_on = false;
                                    }
                                    glDepthMask(GL_TRUE);
                                }
                                pass_started = true;
                            }

                            if (loc_color >= 0 && glUniform4fv_fn) {
                                float slot_r = (float)((slot.diffuse_color >> 0)  & 0xFF) / 255.0f;
                                float slot_g = (float)((slot.diffuse_color >> 8)  & 0xFF) / 255.0f;
                                float slot_b = (float)((slot.diffuse_color >> 16) & 0xFF) / 255.0f;
                                float slot_a = (float)((slot.diffuse_color >> 24) & 0xFF) / 255.0f;
                                float col[4] = {
                                    cue_col[0] * slot_r,
                                    cue_col[1] * slot_g,
                                    cue_col[2] * slot_b,
                                    cue_col[3] * slot_a
                                };
                                glUniform4fv_fn(loc_color, 1, col);
                            }
                            if (loc_emissive_color >= 0) {
                                rev::shader::SetVec3(mesh_shader, loc_emissive_color,
                                    mesh_cue.emissive_color[0] * slot.emissive_color[0],
                                    mesh_cue.emissive_color[1] * slot.emissive_color[1],
                                    mesh_cue.emissive_color[2] * slot.emissive_color[2]);
                            }
                            if (loc_emissive_strength >= 0) {
                                rev::shader::SetFloat(mesh_shader, loc_emissive_strength,
                                    mesh_cue.emissive_strength * slot.emissive_strength);
                            }

                            if (glUniformMatrix4fv_fn && loc_model >= 0) {
                                if (node_delta_mats && slot.source_node_index >= 0 &&
                                    slot.source_node_index < (int)mesh_obj->imported_node_count) {
                                    float slot_model[16] = {};
                                    Mat4Multiply(slot_model, model_mat, &node_delta_mats[slot.source_node_index * 16]);
                                    glUniformMatrix4fv_fn(loc_model, 1, 0, slot_model);
                                } else {
                                    glUniformMatrix4fv_fn(loc_model, 1, 0, model_mat);
                                }
                            }

                            unsigned int tex_id = slot.base_color_texture;
                            if (tex_id == 0) tex_id = mesh_obj->base_color_texture;
                            if (tex_id != 0) {
                                glBindTexture(0x0DE1, tex_id); // GL_TEXTURE_2D = 0x0DE1
                                if (loc_tex >= 0) rev::shader::SetInt(mesh_shader, loc_tex, 0);
                                if (loc_has_tex >= 0) rev::shader::SetInt(mesh_shader, loc_has_tex, 1);
                            } else if (loc_has_tex >= 0) {
                                rev::shader::SetInt(mesh_shader, loc_has_tex, 0);
                            }

                            SetMeshNoiseUniforms(mesh_shader, &slot);
                            SetMeshPbrSlot(mesh_shader, slot);
                            rev::mesh::Render(mesh_obj, (int)si);
                            rendered_slot = true;
                        }
                    }

                    if (!rendered_slot) {
                        if (glUniformMatrix4fv_fn && loc_model >= 0) {
                            glUniformMatrix4fv_fn(loc_model, 1, 0, model_mat);
                        }
                        bool mesh_needs_blend = (cue_col[3] < 0.999f);
                        if (mesh_needs_blend) {
                            if (!blend_on) {
                                glEnable(GL_BLEND);
                                blend_on = true;
                            }
                            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                            glDepthMask(GL_FALSE);
                        } else {
                            if (blend_on) {
                                glDisable(GL_BLEND);
                                blend_on = false;
                            }
                            glDepthMask(GL_TRUE);
                        }

                        if (loc_color >= 0 && glUniform4fv_fn) {
                            glUniform4fv_fn(loc_color, 1, cue_col);
                        }
                        if (loc_emissive_color >= 0) {
                            rev::shader::SetVec3(mesh_shader, loc_emissive_color,
                                mesh_cue.emissive_color[0] * mesh_obj->emissive_color[0],
                                mesh_cue.emissive_color[1] * mesh_obj->emissive_color[1],
                                mesh_cue.emissive_color[2] * mesh_obj->emissive_color[2]);
                        }
                        if (loc_emissive_strength >= 0) {
                            rev::shader::SetFloat(mesh_shader, loc_emissive_strength,
                                mesh_cue.emissive_strength * mesh_obj->emissive_strength);
                        }
                        if (mesh_obj->base_color_texture != 0) {
                            glBindTexture(0x0DE1, mesh_obj->base_color_texture);
                            if (loc_tex >= 0) rev::shader::SetInt(mesh_shader, loc_tex, 0);
                            if (loc_has_tex >= 0) rev::shader::SetInt(mesh_shader, loc_has_tex, 1);
                        } else if (loc_has_tex >= 0) {
                            rev::shader::SetInt(mesh_shader, loc_has_tex, 0);
                        }
                        SetMeshNoiseUniforms(mesh_shader, nullptr);
                        rev::mesh::Render(mesh_obj, -1);
                    }
                    delete[] node_delta_mats;
                    glDisable(GL_CULL_FACE);
                    if (mesh_asset_fx) {
                        glDepthMask(GL_TRUE);
                        glDisable(GL_DEPTH_TEST);
                        depth_on = false;
                        glBindFramebuffer_rt(0x8D40, scene_fbo);
                        glViewport(0, 0, config.width, config.height);
                        glEnable(GL_BLEND);
                        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                        blend_on = true;
                        rev::shader::Use(sprite_shader);
                        const SpriteUniformCache uniforms = GetSpriteUniformCache(sprite_shader);
                        rev::shader::SetVec2(sprite_shader, uniforms.position, 0.0f, 0.0f);
                        rev::shader::SetVec2(sprite_shader, uniforms.size, 1.0f, 1.0f);
                        rev::shader::SetFloat(sprite_shader, uniforms.rotation, 0.0f);
                        rev::shader::SetFloat(sprite_shader, uniforms.opacity, 1.0f);
                        rev::shader::SetVec3(sprite_shader, uniforms.color, 1.0f, 1.0f, 1.0f);
                        rev::shader::SetVec4(sprite_shader, uniforms.uv_rect, 0.0f, 0.0f, 1.0f, 1.0f);
                        rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 0.0f);
                        ApplySpriteAssetFx(sprite_shader, mesh_cue.asset_fx, curves, curve_count,
                                           time - mesh_cue.cue_start);
                        if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D, layer_texture);
                        rev::shader::SetInt(sprite_shader, uniforms.texture, 0);
                        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                        rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
                        rev::shader::SetInt(sprite_shader, uniforms.reveal_enabled, 0);
                    }
                }
#endif
            }

            if (blend_on) glDisable(GL_BLEND);
            if (depth_on) {
                glDepthMask(GL_TRUE);
                glDisable(0x0B71); // GL_DEPTH_TEST
            }
        }

        if (scene_fbo_ready && post_shader && glBindFramebuffer_rt) {
            struct ActivePostEffect {
                int type;
                float intensity;
                float threshold;
                float radius;
                float color[4];
                float time;
            };
            std::vector<ActivePostEffect> layer_effects;
            std::vector<ActivePostEffect> overall_effects;
            auto evaluate_curve = [&](int curve_index, float fallback, float curve_time) {
                if (curve_index < 0 || curve_index >= curve_count) return fallback;
                float duration = curves[curve_index].duration;
                float normalized_time = duration > 0.0f ? curve_time / duration : 0.0f;
                return rev::curve::Evaluate(curves[curve_index], normalized_time);
            };
            auto add_effect = [&](std::vector<ActivePostEffect>& target, int type,
                                  float intensity, float threshold, float radius,
                                  const float* color, float effect_time) {
                target.push_back({type, intensity, threshold, radius,
                                  {color[0], color[1], color[2], color[3]}, effect_time});
            };

            for (int scene_index = 0; scene_index < scene_layer_post_effect_count; ++scene_index) {
                const RuntimeSceneLayerPostEffects& scene_effects = scene_layer_post_effects[scene_index];
                if (time < scene_effects.scene_start || time >= scene_effects.scene_end) continue;
                float scene_time = time - scene_effects.scene_start;
                for (int i = 0; i < scene_effects.effect_count; ++i) {
                    const rev::runtime::LayerPostEffect& effect = scene_effects.effects[i];
                    float effect_end = effect.end_time < 0.0f
                        ? (scene_effects.scene_end - scene_effects.scene_start) : effect.end_time;
                    if (!effect.enabled || effect.type < 0 || effect.type >= kPostEffectCount ||
                        scene_time < effect.start_time || scene_time >= effect_end) continue;
                    float curve_time = scene_time - effect.start_time;
                    float effect_color[4] = {
                        evaluate_curve(effect.curve_color_r, effect.color[0], curve_time),
                        evaluate_curve(effect.curve_color_g, effect.color[1], curve_time),
                        evaluate_curve(effect.curve_color_b, effect.color[2], curve_time),
                        evaluate_curve(effect.curve_color_a, effect.color[3], curve_time)};
                    float effect_intensity =
                        evaluate_curve(effect.curve_intensity, effect.intensity, curve_time);
                    float effect_threshold =
                        evaluate_curve(effect.curve_threshold, effect.threshold, curve_time);
                    float effect_radius =
                        evaluate_curve(effect.curve_radius, effect.radius, curve_time);
                    if (effect.type == kPostEffectFade && effect.curve_intensity < 0) {
                        effect_intensity = rev::runtime::ComputePostFadeIntensity(
                            effect_intensity, scene_time, effect.start_time, effect_end,
                            effect_threshold, effect_radius);
                    }
                    add_effect(layer_effects, effect.type,
                               effect_intensity, effect_threshold, effect_radius,
                               effect_color, scene_time);
                }
            }
            for (int i = 0; i < post_effect_count; ++i) {
                const RuntimePostEffect& effect = post_effects[i];
                float effect_end = effect.end_time < 0.0f ? total_duration : effect.end_time;
                if (!effect.enabled || effect.type < 0 || effect.type >= kPostEffectCount ||
                    time < effect.start_time || time >= effect_end) continue;
                float curve_time = time - effect.start_time;
                float effect_color[4] = {
                    evaluate_curve(effect.curve_color_r, effect.color[0], curve_time),
                    evaluate_curve(effect.curve_color_g, effect.color[1], curve_time),
                    evaluate_curve(effect.curve_color_b, effect.color[2], curve_time),
                    evaluate_curve(effect.curve_color_a, effect.color[3], curve_time)};
                add_effect(overall_effects, effect.type,
                           evaluate_curve(effect.curve_intensity, effect.intensity, curve_time),
                           evaluate_curve(effect.curve_threshold, effect.threshold, curve_time),
                           evaluate_curve(effect.curve_radius, effect.radius, curve_time),
                           effect_color, time);
            }

            unsigned int source_fbo = scene_fbo;
            unsigned int source_texture = scene_texture;
            unsigned int destination_fbo = post_fbo;
            auto apply_effect = [&](const ActivePostEffect& effect) {
                glBindFramebuffer_rt(0x8D40, destination_fbo);
                glViewport(0, 0, config.width, config.height);
                glDisable(GL_DEPTH_TEST);
                glDisable(GL_BLEND);
                glBindVertexArray(vao);
                rev::shader::Use(post_shader);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_scene"), 0);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_history"), 1);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_unpremultiply_scene"), 0);
                rev::shader::SetVec2(post_shader, rev::shader::GetUniformLocation(post_shader, "u_resolution"),
                                     (float)config.width, (float)config.height);
                rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, "u_time"), effect.time);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, source_texture);
                glActiveTexture(0x84C1);
                glBindTexture(GL_TEXTURE_2D, history_texture);
                for (int i = 0; i < kPostEffectCount; ++i) {
                    char uniform_name[64];
                    snprintf(uniform_name, sizeof(uniform_name), "u_enabled[%d]", i);
                    rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), i == effect.type ? 1 : 0);
                    snprintf(uniform_name, sizeof(uniform_name), "u_intensity[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), i == effect.type ? effect.intensity : 0.0f);
                    snprintf(uniform_name, sizeof(uniform_name), "u_threshold[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), i == effect.type ? effect.threshold : 0.0f);
                    snprintf(uniform_name, sizeof(uniform_name), "u_radius[%d]", i);
                    rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), i == effect.type ? effect.radius : 0.0f);
                    snprintf(uniform_name, sizeof(uniform_name), "u_color[%d]", i);
                    rev::shader::SetVec4(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name),
                                         i == effect.type ? effect.color[0] : 0.0f,
                                         i == effect.type ? effect.color[1] : 0.0f,
                                         i == effect.type ? effect.color[2] : 0.0f,
                                         i == effect.type ? effect.color[3] : 0.0f);
                }
                glDrawArrays(GL_TRIANGLES, 0, 3);
                unsigned int previous_source_fbo = source_fbo;
                source_fbo = destination_fbo;
                source_texture = destination_fbo == post_fbo ? post_texture : scene_texture;
                destination_fbo = previous_source_fbo;
            };
            for (const ActivePostEffect& effect : layer_effects) {
                if (effect.type == 0 || effect.type == 1) authored_tone_mapping_applied = true;
                apply_effect(effect);
            }
            for (const ActivePostEffect& effect : overall_effects) {
                if (effect.type == 0 || effect.type == 1) authored_tone_mapping_applied = true;
                apply_effect(effect);
            }

            if (!layer_effects.empty() || !overall_effects.empty()) {
#if 0
                };
                enabled[effect.type] = 1;
                intensity[effect.type] = evaluate_effect_curve(effect.curve_intensity, effect.intensity);
                threshold[effect.type] = evaluate_effect_curve(effect.curve_threshold, effect.threshold);
                radius[effect.type] = evaluate_effect_curve(effect.curve_radius, effect.radius);
                color[effect.type][0] = evaluate_effect_curve(effect.curve_color_r, effect.color[0]);
                color[effect.type][1] = evaluate_effect_curve(effect.curve_color_g, effect.color[1]);
                color[effect.type][2] = evaluate_effect_curve(effect.curve_color_b, effect.color[2]);
                color[effect.type][3] = evaluate_effect_curve(effect.curve_color_a, effect.color[3]);
            }

            for (int scene_index = 0; scene_index < scene_layer_post_effect_count; ++scene_index) {
                const RuntimeSceneLayerPostEffects& scene_effects = scene_layer_post_effects[scene_index];
                if (time < scene_effects.scene_start || time >= scene_effects.scene_end) continue;
                float scene_time = time - scene_effects.scene_start;
                for (int i = 0; i < scene_effects.effect_count; ++i) {
                    const rev::runtime::LayerPostEffect& effect = scene_effects.effects[i];
                    float effect_end = effect.end_time < 0.0f
                        ? (scene_effects.scene_end - scene_effects.scene_start)
                        : effect.end_time;
                    if (!effect.enabled || effect.type < 0 || effect.type >= kPostEffectCount ||
                        scene_time < effect.start_time || scene_time >= effect_end) continue;
                    if (enabled[effect.type] != 0) continue;
                    has_active_effect = true;
                    float curve_time = scene_time - effect.start_time;
                    auto evaluate_scene_layer_curve = [&](int curve_index, float fallback) {
                        if (curve_index < 0 || curve_index >= curve_count) return fallback;
                        float duration = curves[curve_index].duration;
                        float normalized_time = duration > 0.0f ? curve_time / duration : 0.0f;
                        return rev::curve::Evaluate(curves[curve_index], normalized_time);
                    };
                    enabled[effect.type] = 1;
                    intensity[effect.type] = evaluate_scene_layer_curve(effect.curve_intensity, effect.intensity);
                    threshold[effect.type] = evaluate_scene_layer_curve(effect.curve_threshold, effect.threshold);
                    radius[effect.type] = evaluate_scene_layer_curve(effect.curve_radius, effect.radius);
                    color[effect.type][0] = evaluate_scene_layer_curve(effect.curve_color_r, effect.color[0]);
                    color[effect.type][1] = evaluate_scene_layer_curve(effect.curve_color_g, effect.color[1]);
                    color[effect.type][2] = evaluate_scene_layer_curve(effect.curve_color_b, effect.color[2]);
                    color[effect.type][3] = evaluate_scene_layer_curve(effect.curve_color_a, effect.color[3]);
                }
            }

            if (has_active_effect) {
            int ww_post = window->win_width > 0 ? window->win_width : config.width;
            int wh_post = window->win_height > 0 ? window->win_height : config.height;
            float target_aspect = (float)config.width / (float)config.height;
            float window_aspect = (float)ww_post / (float)wh_post;
            int post_x = 0, post_y = 0, post_w = ww_post, post_h = wh_post;
            if (window_aspect > target_aspect) {
                post_w = (int)((float)post_h * target_aspect + 0.5f);
                post_x = (ww_post - post_w) / 2;
            } else {
                post_h = (int)((float)post_w / target_aspect + 0.5f);
                post_y = (wh_post - post_h) / 2;
            }
            glBindFramebuffer_rt(0x8D40, post_fbo ? post_fbo : 0);
            glViewport(0, 0, config.width, config.height);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_BLEND);
            glBindVertexArray(vao);
            rev::shader::Use(post_shader);
            rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_scene"), 0);
            rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_history"), 1);
            rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, "u_unpremultiply_scene"), 0);
            rev::shader::SetVec2(post_shader, rev::shader::GetUniformLocation(post_shader, "u_resolution"),
                                 (float)config.width, (float)config.height);
            rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, "u_time"), time);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, scene_texture);
            glActiveTexture(0x84C1); // GL_TEXTURE1
            glBindTexture(GL_TEXTURE_2D, history_texture);
            for (int i = 0; i < kPostEffectCount; ++i) {
                char uniform_name[64];
                snprintf(uniform_name, sizeof(uniform_name), "u_enabled[%d]", i);
                rev::shader::SetInt(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), enabled[i]);
                snprintf(uniform_name, sizeof(uniform_name), "u_intensity[%d]", i);
                rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), intensity[i]);
                snprintf(uniform_name, sizeof(uniform_name), "u_threshold[%d]", i);
                rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), threshold[i]);
                snprintf(uniform_name, sizeof(uniform_name), "u_radius[%d]", i);
                rev::shader::SetFloat(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name), radius[i]);
                snprintf(uniform_name, sizeof(uniform_name), "u_color[%d]", i);
                rev::shader::SetVec4(post_shader, rev::shader::GetUniformLocation(post_shader, uniform_name),
                                     color[i][0], color[i][1], color[i][2], color[i][3]);
            }
            glDrawArrays(GL_TRIANGLES, 0, 3);
            if (post_fbo && history_fbo && glBlitFramebuffer_rt) {
                glBindFramebuffer_rt(0x8CA8, post_fbo); // GL_READ_FRAMEBUFFER
                glBindFramebuffer_rt(0x8CA9, 0); // GL_DRAW_FRAMEBUFFER
                glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                     post_x, post_y, post_x + post_w, post_y + post_h,
                                     0x00004000, 0x2600);
                glBindFramebuffer_rt(0x8CA9, history_fbo);
                glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                     0, 0, config.width, config.height,
                                     0x00004000, 0x2600);
                glBindFramebuffer_rt(0x8D40, 0);
            }
            } else if (glBlitFramebuffer_rt) {
                int ww_scene = window->win_width > 0 ? window->win_width : config.width;
                int wh_scene = window->win_height > 0 ? window->win_height : config.height;
                float scene_aspect = (float)config.width / (float)config.height;
                float output_aspect = (float)ww_scene / (float)wh_scene;
                int scene_x = 0, scene_y = 0, scene_w = ww_scene, scene_h = wh_scene;
                if (output_aspect > scene_aspect) {
                    scene_w = (int)((float)scene_h * scene_aspect + 0.5f);
                    scene_x = (ww_scene - scene_w) / 2;
                } else {
                    scene_h = (int)((float)scene_w / scene_aspect + 0.5f);
                    scene_y = (wh_scene - scene_h) / 2;
                }

                glBindFramebuffer_rt(0x8CA8, scene_fbo); // GL_READ_FRAMEBUFFER
                glBindFramebuffer_rt(0x8CA9, 0); // GL_DRAW_FRAMEBUFFER
                glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                     scene_x, scene_y, scene_x + scene_w, scene_y + scene_h,
                                     0x00004000, 0x2600);
                if (history_fbo) {
                    glBindFramebuffer_rt(0x8CA9, history_fbo);
                    glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                         0, 0, config.width, config.height,
                                         0x00004000, 0x2600);
                }
                glBindFramebuffer_rt(0x8D40, 0);
            }
#endif
            }
            if (glBlitFramebuffer_rt) {
                int ww_output = window->win_width > 0 ? window->win_width : config.width;
                int wh_output = window->win_height > 0 ? window->win_height : config.height;
                float target_aspect = (float)config.width / (float)config.height;
                float output_aspect = (float)ww_output / (float)wh_output;
                int output_x = 0, output_y = 0, output_w = ww_output, output_h = wh_output;
                if (output_aspect > target_aspect) {
                    output_w = (int)((float)output_h * target_aspect + 0.5f);
                    output_x = (ww_output - output_w) / 2;
                } else {
                    output_h = (int)((float)output_w / target_aspect + 0.5f);
                    output_y = (wh_output - output_h) / 2;
                }
                const int final_tone_mapping = authored_tone_mapping_applied
                    ? 0 : playback_settings.final_tone_mapping;
                if (final_tone_mapping != 0 && presentation_shader) {
                    glBindFramebuffer_rt(0x8D40, 0);
                    glViewport(output_x, output_y, output_w, output_h);
                    glDisable(GL_DEPTH_TEST);
                    glDisable(GL_BLEND);
                    glBindVertexArray(vao);
                    rev::shader::Use(presentation_shader);
                    rev::shader::SetInt(presentation_shader, rev::shader::GetUniformLocation(presentation_shader, "u_scene"), 0);
                    rev::shader::SetInt(presentation_shader, rev::shader::GetUniformLocation(presentation_shader, "u_tone_mapping"),
                                        final_tone_mapping);
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, source_texture);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                } else {
                    glBindFramebuffer_rt(0x8CA8, source_fbo); // GL_READ_FRAMEBUFFER
                    glBindFramebuffer_rt(0x8CA9, 0); // GL_DRAW_FRAMEBUFFER
                    glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                         output_x, output_y, output_x + output_w, output_y + output_h,
                                         0x00004000, 0x2600);
                }
                if (history_fbo) {
                    glBindFramebuffer_rt(0x8CA8, source_fbo);
                    glBindFramebuffer_rt(0x8CA9, history_fbo);
                    glBlitFramebuffer_rt(0, 0, config.width, config.height,
                                         0, 0, config.width, config.height,
                                         0x00004000, 0x2600);
                }
                glBindFramebuffer_rt(0x8D40, 0);
            }
        }

        // Code-only menu highlight and scene-entry wipe are drawn last so they
        // cover the complete composited frame without adding shader assets.
        int overlay_w = window->win_width > 0 ? window->win_width : config.width;
        int overlay_h = window->win_height > 0 ? window->win_height : config.height;
        if (active_menu) {
            int active_menu_index = (int)(active_menu - scene_menus);
            glBindVertexArray(vao);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            rev::shader::Use(sprite_shader);
            rev::shader::SetInt(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_texture"), 0);
            rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_opacity"), 1.0f);
            rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_rotation"), 0.0f);
            rev::shader::SetFloat(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_flip_v"), 1.0f);
            rev::shader::SetVec4(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_uv_rect"), 0, 0, 1, 1);
            if (glActiveTexture) glActiveTexture(GL_TEXTURE0);
            for (int item_index = 0; item_index < active_menu->menu.item_count; ++item_index) {
                const rev::runtime::MenuItem& item = active_menu->menu.items[item_index];
                const TextTexture& texture = scene_menu_textures[active_menu_index][item_index];
                if (!texture.texture_id) continue;
                // Button bounds control input/highlight. Fit the label inside
                // them without stretching the rasterized text texture.
                float label_width = item.width;
                float label_height = item.height;
                float texture_aspect = texture.height > 0 ? (float)texture.width / (float)texture.height : 1.0f;
                float bounds_aspect = item.height > 0.0f ? item.width / item.height : texture_aspect;
                if (texture_aspect > bounds_aspect) label_height = label_width / texture_aspect;
                else label_width = label_height * texture_aspect;
                float label_x = item.x + (item.width - label_width) * 0.5f;
                float label_y = item.y + (item.height - label_height) * 0.5f;
                float half_w = label_width;
                float half_h = label_height;
                float center_x = label_x * 2.0f - 1.0f + half_w;
                float center_y = 1.0f - label_y * 2.0f - half_h;
                rev::shader::SetVec2(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_position"), center_x, center_y);
                rev::shader::SetVec2(sprite_shader, rev::shader::GetUniformLocation(sprite_shader, "u_size"), half_w, half_h);
                glBindTexture(GL_TEXTURE_2D, texture.texture_id);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }
            glDisable(GL_BLEND);
        }
        if (active_menu && menu_selection >= 0 && menu_selection < active_menu->menu.item_count &&
            active_menu->menu.items[menu_selection].visual_type == 0) {
            const rev::runtime::MenuItem& item = active_menu->menu.items[menu_selection];
            glEnable(GL_SCISSOR_TEST);
            glClearColor(active_menu->menu.highlight_color[0], active_menu->menu.highlight_color[1],
                         active_menu->menu.highlight_color[2], 1.0f);
            int hx = (int)(item.x * overlay_w), hy = (int)((1.0f - item.y - item.height) * overlay_h);
            int hw = (int)(item.width * overlay_w), hh = (int)(item.height * overlay_h);
            int border = 3;
            const int rects[4][4] = {{hx, hy, hw, border}, {hx, hy + hh - border, hw, border},
                                     {hx, hy, border, hh}, {hx + hw - border, hy, border, hh}};
            for (int ri = 0; ri < 4; ++ri) {
                glScissor(rects[ri][0], rects[ri][1], rects[ri][2], rects[ri][3]);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            glDisable(GL_SCISSOR_TEST);
        }
        if (current_scene_index >= 0 && current_scene_index < scene_navigation_count) {
            const rev::runtime::SceneNavigation& scene = scene_navigation[current_scene_index];
            float elapsed = time - scene.start_time;
            if (scene.wipe_type != rev::runtime::SceneWipeNone && scene.wipe_duration > 0.0f &&
                elapsed >= 0.0f && elapsed < scene.wipe_duration) {
                float remaining = 1.0f - elapsed / scene.wipe_duration;
                int x = 0, y = 0, w = overlay_w, h = overlay_h;
                if (scene.wipe_type == rev::runtime::SceneWipeLeft) w = (int)(overlay_w * remaining);
                else if (scene.wipe_type == rev::runtime::SceneWipeRight) { w = (int)(overlay_w * remaining); x = overlay_w - w; }
                else if (scene.wipe_type == rev::runtime::SceneWipeUp) h = (int)(overlay_h * remaining);
                else if (scene.wipe_type == rev::runtime::SceneWipeDown) { h = (int)(overlay_h * remaining); y = overlay_h - h; }
                glEnable(GL_SCISSOR_TEST); glScissor(x, y, w, h);
                glClearColor(scene.wipe_color[0], scene.wipe_color[1], scene.wipe_color[2], 1.0f);
                glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
            }
        }

        // Swap buffers
        rev::platform::SwapBuffers(window);
        ++shader_frame;
        
        // Exit on ESC. On duration end, either loop or stop based on metadata.
        if (rev::platform::IsKeyPressed(window, VK_ESCAPE)) {
            break;
        }
        if (!playback_settings.intro_loop && time > total_duration) {
            break;
        }

        ++debug_frame;
    }
    
    // Cleanup audio
#if HIMYM_USE_XM || HIMYM_USE_AUDIO_FILE
    if (audio_state) {
        g_shader_audio_state = nullptr;
        audio_state->stop.store(true, std::memory_order_release);
        if (audio_thread) {
            WaitForSingleObject(audio_thread, 2000);
            CloseHandle(audio_thread);
        }
        waveOutClose(audio_state->wave_out);
#ifdef HIMYM_CRINKLER_BUILD
        DeleteCriticalSection(&audio_state->shader_audio_mutex);
#endif
        delete audio_state;
    }
    for (int mi = 0; mi < loaded_music_player_count; ++mi) {
        if (music_players[mi].player) {
            rev::music::DestroyPlayer(music_players[mi].player);
            music_players[mi].player = nullptr;
        }
    }
#endif
    for (int menu_index = 0; menu_index < scene_menu_count; ++menu_index)
        for (int item_index = 0; item_index < scene_menus[menu_index].menu.item_count; ++item_index)
            if (scene_menu_textures[menu_index][item_index].texture_id)
                glDeleteTextures(1, &scene_menu_textures[menu_index][item_index].texture_id);
    if (runtime_shader_audio_texture)
        glDeleteTextures(1, &runtime_shader_audio_texture);
    for (int pipeline_index = 0; pipeline_index < shader_pipeline_count; ++pipeline_index) {
        for (int pass_index = 0; pass_index < rev::runtime::kMaxShaderPasses; ++pass_index) {
            RuntimePipelinePassState& pass = runtime_pipelines[pipeline_index].passes[pass_index];
            if (pass.program) rev::shader::DestroyProgram(pass.program);
            if (pass.textures[0] || pass.textures[1]) glDeleteTextures(2, pass.textures);
            if ((pass.fbos[0] || pass.fbos[1]) && glDeleteFramebuffers_rt)
                glDeleteFramebuffers_rt(2, pass.fbos);
            for (int channel = 0; channel < rev::runtime::kMaxShaderChannels; ++channel)
                if (pass.channel_textures[channel].texture_id)
                    glDeleteTextures(1, &pass.channel_textures[channel].texture_id);
        }
    }
    if (sprite_shader) {
        rev::shader::DestroyProgram(sprite_shader);
    }
    if (shader_text_shader) rev::shader::DestroyProgram(shader_text_shader);
    if (post_shader) {
        rev::shader::DestroyProgram(post_shader);
    }
    if (presentation_shader) rev::shader::DestroyProgram(presentation_shader);
    for (int ii = 0; ii < image_cue_count; ++ii) {
        if (image_texes[ii].texture_id != 0) {
            glDeleteTextures(1, &image_texes[ii].texture_id);
            image_texes[ii].texture_id = 0;
        }
        if (reveal_mask_texes[ii].texture_id != 0) {
            glDeleteTextures(1, &reveal_mask_texes[ii].texture_id);
            reveal_mask_texes[ii].texture_id = 0;
        }
    }
    for (int ai = 0; ai < animated_sprite_cue_count; ++ai) {
        if (animated_reveal_mask_texes[ai].texture_id != 0) {
            glDeleteTextures(1, &animated_reveal_mask_texes[ai].texture_id);
            animated_reveal_mask_texes[ai].texture_id = 0;
        }
    }
#if HIMYM_USE_PIXEL
    for (int pi = 0; pi < pixel_cue_count; ++pi) {
        if (pixel_reveal_mask_texes[pi].texture_id != 0) {
            glDeleteTextures(1, &pixel_reveal_mask_texes[pi].texture_id);
            pixel_reveal_mask_texes[pi].texture_id = 0;
        }
        DestroyAnimation(pixel_animations[pi]);
        pixel_animations[pi] = nullptr;
    }
#endif
#if HIMYM_USE_PARTICLES
    for (int ei = 0; ei < pixel_emitter_cue_count; ++ei) {
        if (pixel_emitter_images[ei].texture_id != 0) {
            glDeleteTextures(1, &pixel_emitter_images[ei].texture_id);
            pixel_emitter_images[ei].texture_id = 0;
        }
    }
#endif
    for (int ti = 0; ti < text_cue_count; ++ti) {
        if (text_texes[ti].texture_id != 0) {
            glDeleteTextures(1, &text_texes[ti].texture_id);
            text_texes[ti].texture_id = 0;
        }
    }
    for (int si = 0; si < scroll_text_cue_count; ++si) {
        if (scroll_text_texes[si].texture_id != 0) {
            glDeleteTextures(1, &scroll_text_texes[si].texture_id);
            scroll_text_texes[si].texture_id = 0;
        }
        DestroyTextGlyphAtlas(&scroll_text_atlases[si]);
    }
    for (int ti = 0; ti < text_cue_count; ++ti) {
        DestroyTextGlyphAtlas(&text_atlases[ti]);
    }
#if HIMYM_USE_MESH
    if (mesh_shader) {
        rev::shader::DestroyProgram(mesh_shader);
    }
    if (environment_texture) glDeleteTextures(1, &environment_texture);
    if (environment_background_shader) rev::shader::DestroyProgram(environment_background_shader);
    rev::mesh::DestroyShadowMap(&mesh_shadow);
    for (int mi = 0; mi < mesh_cue_count; ++mi) {
        if (mesh_objs[mi]) {
            rev::mesh::DestroyMesh(mesh_objs[mi]);
            mesh_objs[mi] = nullptr;
        }
    }
#endif
    for (int i = 0; i < num_shaders; ++i) {
        if (shader_programs[i].prog) {
            rev::shader::DestroyProgram(shader_programs[i].prog);
            shader_programs[i].prog = nullptr;
        }
    }
#if HIMYM_USE_IMAGE_DECODER
    for (int cue_index = 0; cue_index < shader_cue_count; ++cue_index) {
        for (int map_index = 0; map_index < 4; ++map_index) {
            if (shader_noise_textures[cue_index][map_index].texture_id != 0) {
                glDeleteTextures(1, &shader_noise_textures[cue_index][map_index].texture_id);
                shader_noise_textures[cue_index][map_index].texture_id = 0;
            }
        }
    }
#endif
    if (scene_texture) glDeleteTextures(1, &scene_texture);
    if (post_texture) glDeleteTextures(1, &post_texture);
    if (history_texture) glDeleteTextures(1, &history_texture);
    if (layer_texture) glDeleteTextures(1, &layer_texture);
    if (layer_depth && glDeleteRenderbuffers_rt) glDeleteRenderbuffers_rt(1, &layer_depth);
    if (scene_depth && glDeleteRenderbuffers_rt) glDeleteRenderbuffers_rt(1, &scene_depth);
    if (scene_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &scene_fbo);
    if (post_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &post_fbo);
    if (history_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &history_fbo);
    if (layer_fbo && glDeleteFramebuffers_rt) glDeleteFramebuffers_rt(1, &layer_fbo);
    rev::platform::DestroyIntroWindow(window);
    
    // Clean up curves
    for (int i = 0; i < curve_count; ++i) {
        rev::curve::DestroyCurve(curves[i]);
    }
    
#if HIMYM_USE_IMAGE_DECODER
    Gdiplus::GdiplusShutdown(gdiplusToken);
#endif
    
    if (g_logfile) {
        fflush(g_logfile);
        fclose(g_logfile);
    }
    
    return 0;
}

