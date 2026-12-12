#include "rev_runtime.h"
#include <windows.h>
#include <gl/gl.h>
#include <gdiplus.h>
#include <wincodec.h>
#include <cstdio>
#include <cstring>
#include <cmath>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_RGBA
#define GL_RGBA 0x1908
#endif

namespace rev {
namespace runtime {

void InitializeEnvironmentSettings(EnvironmentSettings* settings) {
    if (!settings) return;
    memset(settings, 0, sizeof(*settings));
    settings->intensity = 1.0f;
    settings->background_visible = 1;
    settings->background_exposure = 1.0f;
}

void FreeHdrImage(HdrImage* image) {
    if (!image) return;
    delete[] image->pixels;
    image->pixels = nullptr;
    image->width = image->height = 0;
}

bool DecodeRadianceHdr(const unsigned char* data, size_t size, HdrImage* image) {
    if (!data || !image || size < 16) return false;
    FreeHdrImage(image);
    size_t cursor = 0;
    auto read_line = [&](char* out, size_t capacity) {
        if (!out || capacity == 0 || cursor >= size) return false;
        size_t count = 0;
        while (cursor < size && data[cursor] != '\n') {
            if (data[cursor] != '\r' && count + 1 < capacity) out[count++] = (char)data[cursor];
            ++cursor;
        }
        if (cursor < size && data[cursor] == '\n') ++cursor;
        out[count] = '\0';
        return true;
    };
    char line[256] = {};
    if (!read_line(line, sizeof(line)) || strncmp(line, "#?RADIANCE", 10) != 0) return false;
    bool format_ok = false;
    while (read_line(line, sizeof(line)) && line[0]) {
        if (strcmp(line, "FORMAT=32-bit_rle_rgbe") == 0) format_ok = true;
    }
    int width = 0, height = 0;
    if (!format_ok || !read_line(line, sizeof(line)) ||
        sscanf_s(line, "-Y %d +X %d", &height, &width) != 2 || width <= 0 || height <= 0 || width > 32767)
        return false;
    float* pixels = new (std::nothrow) float[(size_t)width * height * 3];
    unsigned char* scanline = new (std::nothrow) unsigned char[(size_t)width * 4];
    if (!pixels || !scanline) { delete[] pixels; delete[] scanline; return false; }
    bool ok = true;
    for (int y = 0; y < height && ok; ++y) {
        if (cursor + 4 > size || data[cursor] != 2 || data[cursor + 1] != 2 ||
            (((int)data[cursor + 2] << 8) | data[cursor + 3]) != width) { ok = false; break; }
        cursor += 4;
        for (int channel = 0; channel < 4 && ok; ++channel) {
            int x = 0;
            while (x < width) {
                if (cursor >= size) { ok = false; break; }
                unsigned char code = data[cursor++];
                if (code > 128) {
                    int count = code - 128;
                    if (count == 0 || x + count > width || cursor >= size) { ok = false; break; }
                    unsigned char value = data[cursor++];
                    while (count--) scanline[(size_t)channel * width + x++] = value;
                } else {
                    int count = code;
                    if (count == 0 || x + count > width || cursor + count > size) { ok = false; break; }
                    while (count--) scanline[(size_t)channel * width + x++] = data[cursor++];
                }
            }
        }
        for (int x = 0; x < width && ok; ++x) {
            unsigned char exponent = scanline[(size_t)3 * width + x];
            float scale = exponent ? ldexpf(1.0f, (int)exponent - (128 + 8)) : 0.0f;
            size_t destination = ((size_t)y * width + x) * 3;
            pixels[destination] = scanline[x] * scale;
            pixels[destination + 1] = scanline[(size_t)width + x] * scale;
            pixels[destination + 2] = scanline[(size_t)2 * width + x] * scale;
        }
    }
    delete[] scanline;
    if (!ok) { delete[] pixels; return false; }
    image->pixels = pixels; image->width = width; image->height = height;
    return true;
}

bool LoadRadianceHdr(const char* path, HdrImage* image) {
    if (!path || !image) return false;
    FILE* file = nullptr;
    fopen_s(&file, path, "rb");
    if (!file) return false;
    fseek(file, 0, SEEK_END); long length = ftell(file); fseek(file, 0, SEEK_SET);
    if (length <= 0) { fclose(file); return false; }
    unsigned char* bytes = new (std::nothrow) unsigned char[(size_t)length];
    bool ok = bytes && fread(bytes, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (ok) ok = DecodeRadianceHdr(bytes, (size_t)length, image);
    delete[] bytes;
    return ok;
}

void InitializeTextColorAnimation(TextColorAnimation* animation) {
    if (!animation) return;
    memset(animation, 0, sizeof(*animation));
    animation->color_b = {1.0f, 1.0f, 1.0f};
    animation->waveform = TextColorWaveSine;
    animation->speed = 1.0f;
    animation->spatial_cycles = 1.0f;
    animation->amount = 1.0f;
    animation->playback_mode = TextColorLoop;
    animation->stop_count = 2;
    animation->stop_positions[0] = 0.0f;
    animation->stop_positions[1] = 1.0f;
    animation->stop_colors[0] = {1.0f, 1.0f, 1.0f};
    animation->stop_colors[1] = {1.0f, 1.0f, 1.0f};
}

static float TextColorFraction(float value) {
    value -= floorf(value);
    return value < 0.0f ? value + 1.0f : value;
}

float EvaluateTextColorAnimation(const TextColorAnimation* animation, float local_time,
                                 float spatial_position) {
    if (!animation || !animation->enabled) return 0.0f;
    float time_phase = local_time * animation->speed;
    if (animation->time_direction == TextColorReverse) time_phase = -time_phase;
    if (animation->playback_mode == TextColorClamp) {
        if (time_phase < 0.0f) time_phase = 0.0f;
        if (time_phase > 1.0f) time_phase = 1.0f;
    } else if (animation->playback_mode == TextColorPingPong) {
        float cycle = TextColorFraction(time_phase * 0.5f) * 2.0f;
        time_phase = cycle <= 1.0f ? cycle : 2.0f - cycle;
    } else {
        time_phase = TextColorFraction(time_phase);
    }
    float spatial_phase = spatial_position * animation->spatial_cycles;
    if (animation->spatial_direction == 1 || animation->spatial_direction == 3)
        spatial_phase = -spatial_phase;
    float phase = time_phase + spatial_phase + animation->phase;
    if (animation->playback_mode == TextColorClamp) {
        if (phase < 0.0f) phase = 0.0f;
        if (phase > 1.0f) phase = 1.0f;
    } else {
        phase = TextColorFraction(phase);
    }
    float value = phase;
    switch (animation->waveform) {
        case TextColorWaveSine: value = 0.5f + 0.5f * sinf(phase * 6.28318530718f); break;
        case TextColorWaveCosine: value = 0.5f + 0.5f * cosf(phase * 6.28318530718f); break;
        case TextColorWaveTriangle: value = 1.0f - fabsf(phase * 2.0f - 1.0f); break;
        case TextColorWaveSaw: value = phase; break;
        default: value = phase; break;
    }
    return value;
}

ColorRGB EvaluateTextAnimatedColor(const TextColorAnimation* animation,
                                   const ColorRGB& color_a, float local_time,
                                   float spatial_position) {
    if (!animation || !animation->enabled) return color_a;
    const float mix = EvaluateTextColorAnimation(animation, local_time, spatial_position);
    ColorRGB gradient = {
        color_a.r + (animation->color_b.r - color_a.r) * mix,
        color_a.g + (animation->color_b.g - color_a.g) * mix,
        color_a.b + (animation->color_b.b - color_a.b) * mix
    };
    int stop_count = animation->stop_count;
    if (stop_count > kMaxTextColorStops) stop_count = kMaxTextColorStops;
    if (stop_count >= 2) {
        gradient = animation->stop_colors[stop_count - 1];
        if (mix <= animation->stop_positions[0]) gradient = animation->stop_colors[0];
        else {
            for (int i = 0; i + 1 < stop_count; ++i) {
                const float a = animation->stop_positions[i];
                const float b = animation->stop_positions[i + 1];
                if (mix <= b) {
                    float t = b > a ? (mix - a) / (b - a) : 0.0f;
                    if (t < 0.0f) t = 0.0f;
                    if (t > 1.0f) t = 1.0f;
                    gradient.r = animation->stop_colors[i].r + (animation->stop_colors[i + 1].r - animation->stop_colors[i].r) * t;
                    gradient.g = animation->stop_colors[i].g + (animation->stop_colors[i + 1].g - animation->stop_colors[i].g) * t;
                    gradient.b = animation->stop_colors[i].b + (animation->stop_colors[i + 1].b - animation->stop_colors[i].b) * t;
                    break;
                }
            }
        }
    }
    ColorRGB result = {};
    const float amount = animation->amount < 0.0f ? 0.0f : (animation->amount > 1.0f ? 1.0f : animation->amount);
    result.r = color_a.r + (gradient.r - color_a.r) * amount;
    result.g = color_a.g + (gradient.g - color_a.g) * amount;
    result.b = color_a.b + (gradient.b - color_a.b) * amount;
    return result;
}

void InitializeShaderTextCue(ShaderTextCue* cue) {
    if (!cue) return;
    memset(cue, 0, sizeof(*cue));
    strcpy_s(cue->text, "SHADER TEXT");
    cue->x = 0.5f;
    cue->y = 0.5f;
    cue->size = 56.0f;
    cue->color = {1.0f, 0.85f, 0.35f};
    cue->opacity = 1.0f;
    cue->alignment = 1;
    cue->speed = 42.0f;
    cue->spacing = 1.0f;
    cue->cue_end = 10.0f;
    cue->fade_in = 0.15f;
    cue->fade_out = 0.15f;
    cue->curve_x = -1;
    cue->curve_y = -1;
    cue->curve_size = -1;
    cue->curve_color_r = -1;
    cue->curve_color_g = -1;
    cue->curve_color_b = -1;
    cue->curve_opacity = -1;
    cue->curve_speed = -1;
    cue->curve_spacing = -1;
    InitializeTextColorAnimation(&cue->color_animation);
    InitializeAssetFxConfig(&cue->asset_fx);
}

bool GetShaderTextGlyph(unsigned char c, unsigned int* a, unsigned int* b) {
    unsigned int x = 0, y = 0;
#define GLYPH(ch, lo, hi) case ch: x = lo##u; y = hi##u; break
    switch (c) {
    GLYPH('A',589284910,17); GLYPH('B',589252158,30); GLYPH('C',554189327,15); GLYPH('D',588826174,30);
    GLYPH('E',554648095,31); GLYPH('F',554648095,16); GLYPH('G',589021711,15); GLYPH('H',589284913,17);
    GLYPH('I',138547342,14); GLYPH('J',606144583,12); GLYPH('K',625758801,17); GLYPH('L',554189328,31);
    GLYPH('M',588961649,17); GLYPH('N',588896049,17); GLYPH('O',588826158,14); GLYPH('P',554649150,16);
    GLYPH('Q',626574894,13); GLYPH('R',625952318,17); GLYPH('S',35078671,30); GLYPH('T',138547359,4);
    GLYPH('U',588826161,14); GLYPH('V',353945137,4); GLYPH('W',727369265,10); GLYPH('X',581052977,17);
    GLYPH('Y',138553905,4); GLYPH('Z',545392703,31);
    GLYPH('a',586201088,15); GLYPH('b',589093392,30); GLYPH('c',554187776,15); GLYPH('d',588887073,15);
    GLYPH('e',569948160,15); GLYPH('f',277750054,8); GLYPH('g',49858016,14); GLYPH('h',589093392,17);
    GLYPH('i',138555396,14); GLYPH('j',606148610,12); GLYPH('k',696928784,18); GLYPH('l',138547340,14);
    GLYPH('m',727377920,21); GLYPH('n',589092864,17); GLYPH('o',588822528,14); GLYPH('p',568915968,16);
    GLYPH('q',49855488,1); GLYPH('r',554489856,16); GLYPH('s',48774144,30); GLYPH('t',310669576,6);
    GLYPH('u',655934464,13); GLYPH('v',353944576,4); GLYPH('w',727237632,10); GLYPH('x',340083712,17);
    GLYPH('y',49857536,14); GLYPH('z',272727040,31);
    GLYPH('0',597347886,14); GLYPH('1',138547588,14); GLYPH('2',272696878,31); GLYPH('3',35062846,30);
    GLYPH('4',100214978,2); GLYPH('5',35602975,30); GLYPH('6',589251086,14); GLYPH('7',276957247,8);
    GLYPH('8',588727854,14); GLYPH('9',35112494,14);
    GLYPH(' ',0,0); GLYPH('.',201326592,6); GLYPH(',',207618048,4); GLYPH('!',4329604,4);
    GLYPH('?',4261422,4); GLYPH(':',207624384,0); GLYPH(';',207624384,4); GLYPH('-',1015808,0);
    GLYPH('_',0,31); GLYPH('+',139432064,0); GLYPH('/',17043521,0); GLYPH('\\',1118480,0);
    GLYPH('"',10570,0); GLYPH('\'',4228,0); GLYPH('(',142876802,2); GLYPH(')',136382600,8);
    GLYPH('[',277094670,14); GLYPH(']',69273678,14); GLYPH('=',1016800,0); GLYPH('*',720353952,0);
    GLYPH('#',368409930,10); GLYPH('%',224662361,0); GLYPH('&',626283084,13); GLYPH('@',561700398,14);
    default: x = 4261422u; y = 4u; break;
    }
#undef GLYPH
    if (a) *a = x;
    if (b) *b = y;
    return c >= 32 && c <= 126;
}

const char* GetShaderTextVertexSource() {
    return R"(#version 330 core
out vec2 uv; uniform vec2 u_position; uniform vec2 u_size;
void main(){float x=-1.0+float((gl_VertexID&1)<<1);float y=-1.0+float((gl_VertexID>>1)<<1);
uv=vec2((x+1.0)*.5,(y+1.0)*.5);gl_Position=vec4(u_position+vec2(x,y)*u_size,.999,1.0);})";
}

const char* GetShaderTextFragmentSource() {
    return R"(#version 330 core
in vec2 uv;out vec4 fragColor;uniform float u_rows[7];uniform vec4 u_color;
uniform vec3 u_text_color_samples[9];uniform int u_text_color_vertical;
uniform int u_reveal_enabled,u_reveal_type,u_reveal_invert,u_reveal_rgb_channel;
uniform float u_reveal_progress,u_reveal_angle,u_reveal_softness,u_reveal_scale,u_reveal_density,u_reveal_seed,u_reveal_frequency,u_reveal_edge_width,u_reveal_edge_intensity,u_reveal_color_tolerance;
uniform vec2 u_reveal_origin;uniform vec4 u_reveal_edge_color;uniform vec3 u_reveal_target_color;
float h(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7))+u_reveal_seed)*43758.5453);}
float m(vec4 s){vec2 p=uv,d=p-u_reveal_origin;float a=u_reveal_angle*.0174532925,c=cos(a),q=sin(a);vec2 r=vec2(c*d.x-q*d.y,q*d.x+c*d.y)+.5;
 if(u_reveal_type==1)return r.x;if(u_reveal_type==2||u_reveal_type==7)return fract(r.y*max(u_reveal_density,1.));
 if(u_reveal_type==3||u_reveal_type==10)return h(floor(p*max(u_reveal_density,1.)));if(u_reveal_type==4)return dot(s.rgb,vec3(.2126,.7152,.0722));
 if(u_reveal_type==5||u_reveal_type==12||u_reveal_type==18||u_reveal_type==20||u_reveal_type==21||u_reveal_type>=25)return h(floor(p*max(u_reveal_scale,1.)));
 if(u_reveal_type==8)return clamp(length(d)*1.4142,0.,1.);if(u_reveal_type==9)return fract(atan(d.y,d.x)/6.2831853+1.);
 if(u_reveal_type==11){vec2 z=floor(p*max(u_reveal_density,2.));return mod(z.x+z.y,2.);}if(u_reveal_type==13)return max(s.r,max(s.g,s.b));
 if(u_reveal_type==14)return max(s.r,max(s.g,s.b))-min(s.r,min(s.g,s.b));if(u_reveal_type==15)return u_reveal_rgb_channel==0?s.r:(u_reveal_rgb_channel==1?s.g:s.b);
 if(u_reveal_type==16)return clamp(length(s.rgb-u_reveal_target_color)/max(u_reveal_color_tolerance,.0001),0.,1.);if(u_reveal_type==17)return s.a;
 if(u_reveal_type==22)return clamp(r.x+sin(r.y*max(u_reveal_frequency,1.)*6.283)*.15,0.,1.);if(u_reveal_type==23)return fract(length(d)*max(u_reveal_frequency,1.)+atan(d.y,d.x)/6.283);
 if(u_reveal_type==24)return fract(length(d)*max(u_reveal_frequency,1.));return r.x;}
void main(){ivec2 p=ivec2(floor(uv*vec2(5.0,7.0)));int row=clamp(6-p.y,0,6);
float bit=mod(floor(u_rows[row]/exp2(float(4-p.x))),2.0);float z=clamp(1.-uv.y,0.,1.)*8.;int j=min(int(z),7);vec3 tc=u_text_color_vertical!=0?mix(u_text_color_samples[j],u_text_color_samples[j+1],z-float(j)):u_color.rgb;vec4 s=vec4(tc,u_color.a*bit);if(u_reveal_enabled==0){fragColor=s;return;}
float v=m(s),p0=u_reveal_invert!=0?1.-u_reveal_progress:u_reveal_progress,w=max(u_reveal_softness,.0001),vis=smoothstep(v-w,v+w,p0),edge=(1.-smoothstep(0.,max(u_reveal_edge_width,.0001),abs(v-p0)))*vis;
fragColor=vec4(mix(s.rgb,u_reveal_edge_color.rgb,clamp(edge*u_reveal_edge_color.a*u_reveal_edge_intensity,0.,1.)),s.a*vis);})";
}

void InitializeShaderPipeline(ShaderPipeline* pipeline) {
    if (!pipeline) return;
    memset(pipeline, 0, sizeof(*pipeline));
    for (int pass_index = 0; pass_index < kMaxShaderPasses; ++pass_index) {
        pipeline->passes[pass_index].kind = pass_index;
        pipeline->passes[pass_index].resolution_scale = 1.0f;
    }
}

static int ChannelBufferPass(int channel_kind) {
    if (channel_kind >= ShaderChannelBufferA && channel_kind <= ShaderChannelBufferD)
        return channel_kind - ShaderChannelBufferA + ShaderPassBufferA;
    return -1;
}

int BuildShaderPassOrder(const ShaderPipeline* pipeline,
                         int order[kMaxShaderPasses],
                         char* error, size_t error_size) {
    if (error && error_size) error[0] = '\0';
    if (!pipeline || !order) return -1;

    int indegree[kMaxShaderPasses] = {};
    bool edge[kMaxShaderPasses][kMaxShaderPasses] = {};
    int enabled_count = 0;
    for (int pass_index = 0; pass_index < kMaxShaderPasses; ++pass_index) {
        const ShaderPass& pass = pipeline->passes[pass_index];
        if (!pass.enabled) continue;
        ++enabled_count;
        if (!pass.source_path[0] || pass.resolution_scale <= 0.0f || pass.resolution_scale > 1.0f) {
            if (error && error_size)
                snprintf(error, error_size, "Pass %d needs source and resolution scale in (0, 1]", pass_index);
            return -1;
        }
        for (int channel = 0; channel < kMaxShaderChannels; ++channel) {
            const ShaderChannel& input = pass.channels[channel];
            const int dependency = ChannelBufferPass(input.kind);
            if (input.kind == ShaderChannelTexture && !input.asset_path[0]) {
                if (error && error_size) snprintf(error, error_size, "Pass %d channel %d has no texture", pass_index, channel);
                return -1;
            }
            if (dependency >= 0) {
                if (!pipeline->passes[dependency].enabled) {
                    if (error && error_size) snprintf(error, error_size, "Pass %d depends on disabled buffer %d", pass_index, dependency);
                    return -1;
                }
                if (dependency == pass_index) {
                    if (error && error_size) snprintf(error, error_size, "Pass %d must use self-feedback, not a direct self dependency", pass_index);
                    return -1;
                }
                if (!edge[dependency][pass_index]) {
                    edge[dependency][pass_index] = true;
                    ++indegree[pass_index];
                }
            }
        }
    }

    int written = 0;
    bool emitted[kMaxShaderPasses] = {};
    while (written < enabled_count) {
        int next = -1;
        for (int pass_index = ShaderPassBufferA; pass_index < kMaxShaderPasses; ++pass_index) {
            if (pipeline->passes[pass_index].enabled && !emitted[pass_index] && indegree[pass_index] == 0) {
                next = pass_index;
                break;
            }
        }
        if (next < 0 && pipeline->passes[ShaderPassImage].enabled &&
            !emitted[ShaderPassImage] && indegree[ShaderPassImage] == 0)
            next = ShaderPassImage;
        if (next < 0) {
            if (error && error_size) snprintf(error, error_size, "Shader pass dependency cycle");
            return -1;
        }
        order[written++] = next;
        emitted[next] = true;
        for (int consumer = 0; consumer < kMaxShaderPasses; ++consumer)
            if (edge[next][consumer]) --indegree[consumer];
    }
    return written;
}

void BuildShaderAudioTexture(const float* stereo_samples, int frame_count,
                             unsigned char output[kShaderAudioTextureWidth * 2]) {
    if (!output) return;
    memset(output, 0, kShaderAudioTextureWidth * 2);
    if (!stereo_samples || frame_count <= 0) return;

    const int sample_frames = frame_count < kShaderAudioSampleFrames
        ? frame_count : kShaderAudioSampleFrames;
    float mono[kShaderAudioSampleFrames] = {};
    for (int i = 0; i < sample_frames; ++i)
        mono[i] = 0.5f * (stereo_samples[i * 2] + stereo_samples[i * 2 + 1]);

    constexpr float kTwoPi = 6.2831853071795864769f;
    float windowed[kShaderAudioSampleFrames] = {};
    for (int i = 0; i < sample_frames; ++i) {
        const float window = sample_frames > 1
            ? 0.5f - 0.5f * cosf(kTwoPi * (float)i / (float)(sample_frames - 1)) : 1.0f;
        windowed[i] = mono[i] * window;
    }
    for (int bin = 0; bin < kShaderAudioTextureWidth; ++bin) {
        const float step = kTwoPi * (float)bin / (float)kShaderAudioSampleFrames;
        const float rotation_cos = cosf(step);
        const float rotation_sin = sinf(step);
        float oscillator_cos = 1.0f;
        float oscillator_sin = 0.0f;
        float real = 0.0f;
        float imaginary = 0.0f;
        for (int i = 0; i < sample_frames; ++i) {
            const float sample = windowed[i];
            real += sample * oscillator_cos;
            imaginary -= sample * oscillator_sin;
            const float next_cos = oscillator_cos * rotation_cos - oscillator_sin * rotation_sin;
            oscillator_sin = oscillator_sin * rotation_cos + oscillator_cos * rotation_sin;
            oscillator_cos = next_cos;
        }
        float magnitude = sqrtf(real * real + imaginary * imaginary) * (2.0f / (float)sample_frames);
        magnitude = sqrtf(magnitude * 4.0f);
        if (magnitude > 1.0f) magnitude = 1.0f;
        output[bin] = (unsigned char)(magnitude * 255.0f + 0.5f);
    }

    for (int x = 0; x < kShaderAudioTextureWidth; ++x) {
        const int source_index = sample_frames > 1
            ? (x * (sample_frames - 1)) / (kShaderAudioTextureWidth - 1) : 0;
        float waveform = mono[source_index] * 0.5f + 0.5f;
        if (waveform < 0.0f) waveform = 0.0f;
        if (waveform > 1.0f) waveform = 1.0f;
        output[kShaderAudioTextureWidth + x] = (unsigned char)(waveform * 255.0f + 0.5f);
    }
}

void InitializeAudioEffects(AudioEffects* effects)
{
    if (!effects) return;
    memset(effects, 0, sizeof(*effects));
    effects->compressor_threshold = 0.7f;
    effects->compressor_ratio = 4.0f;
    effects->compressor_attack = 0.01f;
    effects->compressor_release = 0.12f;
    effects->widener_amount = 1.0f;
    effects->curve_gain_db = -1;
    effects->curve_compressor_threshold = -1;
    effects->curve_compressor_ratio = -1;
    effects->curve_compressor_attack = -1;
    effects->curve_compressor_release = -1;
    effects->curve_widener_amount = -1;
    effects->curve_eq_low_db = -1;
    effects->curve_eq_mid_db = -1;
    effects->curve_eq_high_db = -1;
}

static float EvaluateAudioCurve(const rev::curve::Curve* curves, int curve_count,
                                int curve_index, float timeline_time, float fallback)
{
    if (!curves || curve_index < 0 || curve_index >= curve_count) return fallback;
    const rev::curve::Curve& curve = curves[curve_index];
    if (curve.duration <= 0.0f) return fallback;
    return rev::curve::Evaluate(curve, timeline_time / curve.duration);
}

void EvaluateAudioEffects(const AudioEffects* authored,
                          const rev::curve::Curve* curves, int curve_count,
                          float timeline_time, AudioEffects* evaluated)
{
    if (!authored || !evaluated) return;
    *evaluated = *authored;
    evaluated->gain_db = EvaluateAudioCurve(
        curves, curve_count, authored->curve_gain_db, timeline_time, authored->gain_db);
    evaluated->compressor_threshold = EvaluateAudioCurve(
        curves, curve_count, authored->curve_compressor_threshold, timeline_time,
        authored->compressor_threshold);
    evaluated->compressor_ratio = EvaluateAudioCurve(
        curves, curve_count, authored->curve_compressor_ratio, timeline_time,
        authored->compressor_ratio);
    evaluated->compressor_attack = EvaluateAudioCurve(
        curves, curve_count, authored->curve_compressor_attack, timeline_time,
        authored->compressor_attack);
    evaluated->compressor_release = EvaluateAudioCurve(
        curves, curve_count, authored->curve_compressor_release, timeline_time,
        authored->compressor_release);
    evaluated->widener_amount = EvaluateAudioCurve(
        curves, curve_count, authored->curve_widener_amount, timeline_time,
        authored->widener_amount);
    evaluated->eq_low_db = EvaluateAudioCurve(
        curves, curve_count, authored->curve_eq_low_db, timeline_time, authored->eq_low_db);
    evaluated->eq_mid_db = EvaluateAudioCurve(
        curves, curve_count, authored->curve_eq_mid_db, timeline_time, authored->eq_mid_db);
    evaluated->eq_high_db = EvaluateAudioCurve(
        curves, curve_count, authored->curve_eq_high_db, timeline_time, authored->eq_high_db);
}

// ------------------------------------------------------------------
// ComputeEffectOpacity
// ------------------------------------------------------------------
float ComputeEffectOpacity(int effect_type,
                           float fade_in_start,  float fade_in_end,
                           float fade_out_start, float fade_out_end,
                           float time)
{
    if (effect_type == 1) { // fade_in_out
        if (time < fade_in_start) return 0.0f;
        float in_dur = fade_in_end - fade_in_start;
        if (in_dur > 0.0f && time < fade_in_end)
            return (time - fade_in_start) / in_dur;
        float out_dur = fade_out_end - fade_out_start;
        if (out_dur > 0.0f && time >= fade_out_start)
            return (time > fade_out_end) ? 0.0f
                                         : 1.0f - (time - fade_out_start) / out_dur;
    }
    return 1.0f;
}

float ComputePostFadeIntensity(float maximum_intensity, float time,
                               float start_time, float end_time,
                               float fade_in_duration, float fade_out_duration)
{
    float fade = 0.0f;
    if (fade_in_duration > 0.0f) {
        float progress = (time - start_time) / fade_in_duration;
        if (progress < 0.0f) progress = 0.0f;
        if (progress > 1.0f) progress = 1.0f;
        fade = 1.0f - progress;
    }
    if (fade_out_duration > 0.0f && end_time > start_time) {
        float progress = (end_time - time) / fade_out_duration;
        if (progress < 0.0f) progress = 0.0f;
        if (progress > 1.0f) progress = 1.0f;
        float fade_out = 1.0f - progress;
        if (fade_out > fade) fade = fade_out;
    }
    if (maximum_intensity < 0.0f) maximum_intensity = 0.0f;
    if (maximum_intensity > 1.0f) maximum_intensity = 1.0f;
    return maximum_intensity * fade;
}

static float Clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static float Hash01(unsigned int x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return (float)(x & 0x00FFFFFFU) / 16777215.0f;
}

static unsigned int Hash32(unsigned int x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

bool BuildTextEffectFrame(const TextCue* cue, float time, TextEffectFrame* out)
{
    if (!cue || !out) return false;

    memset(out, 0, sizeof(*out));
    strncpy_s(out->text, cue->text, _TRUNCATE);
    out->offset_x = 0.0f;
    out->offset_y = 0.0f;
    out->opacity_mul = 1.0f;

    const float in_dur = cue->fade_in_end - cue->fade_in_start;
    const float out_dur = cue->fade_out_end - cue->fade_out_start;
    float in_t = 1.0f;
    float out_t = 0.0f;

    if (in_dur > 0.0f) in_t = Clamp01((time - cue->fade_in_start) / in_dur);
    if (out_dur > 0.0f) out_t = Clamp01((time - cue->fade_out_start) / out_dur);

    if (cue->effect_type == 2) {
        // Classic scroll: enters from below, exits upward.
        out->offset_y = (1.0f - in_t) * 0.08f - out_t * 0.08f;
    } else if (cue->effect_type == 3) {
        // Line-by-line reveal / hide.
        int total_lines = 1;
        for (int i = 0; cue->text[i] != '\0'; ++i) {
            if (cue->text[i] == '\n') total_lines++;
        }

        int visible_lines = (int)(in_t * (float)total_lines + 0.999f);
        if (visible_lines < 0) visible_lines = 0;
        if (visible_lines > total_lines) visible_lines = total_lines;

        if (out_t > 0.0f) {
            int hide_lines = (int)(out_t * (float)total_lines + 0.999f);
            int remain = total_lines - hide_lines;
            if (remain < visible_lines) visible_lines = remain;
            if (visible_lines < 0) visible_lines = 0;
        }

        char result[256] = {};
        int ri = 0;
        int line_idx = 1;
        for (int i = 0; cue->text[i] != '\0' && ri < 255; ++i) {
            if (line_idx > visible_lines) break;
            result[ri++] = cue->text[i];
            if (cue->text[i] == '\n') line_idx++;
        }
        result[ri] = '\0';
        strncpy_s(out->text, result, _TRUNCATE);
    } else if (cue->effect_type == 4) {
        // Character-by-character reveal / hide.
        const int len = (int)strlen(cue->text);
        int visible = (int)(in_t * (float)len + 0.999f);
        if (visible < 0) visible = 0;
        if (visible > len) visible = len;

        if (out_t > 0.0f) {
            int hide = (int)(out_t * (float)len + 0.999f);
            int remain = len - hide;
            if (remain < visible) visible = remain;
            if (visible < 0) visible = 0;
        }

        strncpy_s(out->text, cue->text, visible);
        out->text[visible] = '\0';
        out->opacity_mul = 0.6f + 0.4f * in_t;
    } else if (cue->effect_type == 5) {
        // Sandstorm gather/disperse: stochastic character reveal + jitter.
        char result[256] = {};
        int ri = 0;
        bool has_visible = false;

        for (int i = 0; cue->text[i] != '\0' && ri < 255; ++i) {
            const char c = cue->text[i];
            if (c == '\n') {
                result[ri++] = '\n';
                continue;
            }

            if (c == ' ') {
                result[ri++] = ' ';
                continue;
            }

            float score = Hash01((unsigned int)(i * 131 + 17));
            bool appear = (score <= in_t);
            bool keep = (score > out_t);
            if (appear && keep) {
                result[ri++] = c;
                has_visible = true;
            } else {
                result[ri++] = ' ';
            }
        }
        result[ri] = '\0';
        strncpy_s(out->text, result, _TRUNCATE);

        float gather_amp = (1.0f - in_t) * (1.0f - out_t) * 0.045f;
        float spread_amp = out_t * 0.065f;
        float amp = (gather_amp > spread_amp) ? gather_amp : spread_amp;
        out->offset_x = sinf(time * 21.7f + 1.7f) * amp;
        out->offset_y = cosf(time * 17.9f + 0.4f) * amp;
        out->opacity_mul = (1.0f - out_t) * (0.35f + 0.65f * in_t);

        if (!has_visible && in_t > 0.0f && out_t < 1.0f) {
            // Keep at least one glyph visible during transition to avoid hard pop.
            for (int i = 0; result[i] != '\0'; ++i) {
                if (result[i] != ' ' && result[i] != '\n') {
                    has_visible = true;
                    break;
                }
                if (cue->text[i] != ' ' && cue->text[i] != '\n') {
                    result[i] = cue->text[i];
                    has_visible = true;
                    break;
                }
            }
            strncpy_s(out->text, result, _TRUNCATE);
        }
    }

    // No drawable glyphs left this frame.
    bool has_drawable = false;
    for (int i = 0; out->text[i] != '\0'; ++i) {
        if (out->text[i] != ' ' && out->text[i] != '\n' && out->text[i] != '\r' && out->text[i] != '\t') {
            has_drawable = true;
            break;
        }
    }

    return has_drawable;
}

float ApplyTextEasing(float progress, int easing)
{
    progress = Clamp01(progress);
    switch (easing) {
    case TextEasingEaseInQuad: return progress * progress;
    case TextEasingEaseOutQuad: return progress * (2.0f - progress);
    case TextEasingEaseInOutQuad:
        return progress < 0.5f ? 2.0f * progress * progress
                               : 1.0f - powf(-2.0f * progress + 2.0f, 2.0f) * 0.5f;
    case TextEasingEaseInCubic: return progress * progress * progress;
    case TextEasingEaseOutCubic: {
        float inverse = 1.0f - progress;
        return 1.0f - inverse * inverse * inverse;
    }
    case TextEasingEaseInOutCubic:
        return progress < 0.5f ? 4.0f * progress * progress * progress
                               : 1.0f - powf(-2.0f * progress + 2.0f, 3.0f) * 0.5f;
    case TextEasingSmoothStep: return progress * progress * (3.0f - 2.0f * progress);
    case TextEasingSmootherStep:
        return progress * progress * progress * (progress * (progress * 6.0f - 15.0f) + 10.0f);
    default: return progress;
    }
}

float GetTextElementOrder(unsigned int element_index, unsigned int element_count,
                          int order, unsigned int seed)
{
    if (element_count <= 1) return 0.0f;
    if (order == TextStaggerOrderReverse) {
        return 1.0f - (float)element_index / (float)(element_count - 1);
    }
    if (order == TextStaggerOrderCenterOut || order == TextStaggerOrderOutsideIn) {
        float center = ((float)element_count - 1.0f) * 0.5f;
        float distance = fabsf((float)element_index - center);
        float max_distance = center > 0.0f ? center : 1.0f;
        float normalized = distance / max_distance;
        return order == TextStaggerOrderCenterOut ? normalized : 1.0f - normalized;
    }
    if (order == TextStaggerOrderRandom) {
        unsigned int rank = Hash32(seed ^ Hash32(element_index));
        return (float)(rank % element_count) / (float)(element_count - 1);
    }
    return (float)element_index / (float)(element_count - 1);
}

float CalculateTextStaggeredProgress(float global_progress, float element_order,
                                     float stagger_amount)
{
    global_progress = Clamp01(global_progress);
    stagger_amount = Clamp01(stagger_amount);
    float start = element_order * stagger_amount;
    float duration = fmaxf(0.0001f, 1.0f - stagger_amount);
    return Clamp01((global_progress - start) / duration);
}

float GetBeatDurationSeconds(float bpm)
{
    return bpm > 0.0f ? 60.0f / bpm : 0.0f;
}

float GetTriggerTimeSeconds(const TriggerTiming* timing, float beat)
{
    if (!timing) return 0.0f;
    return timing->beat_offset + beat * GetBeatDurationSeconds(timing->bpm);
}

float QuantizeTriggerBeat(float beat, float interval_beats)
{
    if (beat < 0.0f || interval_beats <= 0.0f) return beat;
    return floorf(beat / interval_beats + 0.5f) * interval_beats;
}

float EvaluateTriggerPulse(const TriggerTrack* track, float time_seconds, float pulse_beats)
{
    if (!track || track->event_count <= 0 || pulse_beats <= 0.0f) return 0.0f;
    float beat_duration = GetBeatDurationSeconds(track->timing.bpm);
    if (beat_duration <= 0.0f) return 0.0f;
    float beat = (time_seconds - track->timing.beat_offset) / beat_duration;
    for (int i = track->event_count - 1; i >= 0; --i) {
        float elapsed_beats = beat - track->events[i].beat;
        if (elapsed_beats < 0.0f) continue;
        if (elapsed_beats <= pulse_beats) return 1.0f;
        break;
    }
    return 0.0f;
}

bool AddTriggerEvent(TriggerTrack* track, float beat, int value)
{
    if (!track || beat < 0.0f || track->event_count >= kMaxTriggerEvents) return false;

    int insert_index = track->event_count;
    while (insert_index > 0 && track->events[insert_index - 1].beat > beat) {
        track->events[insert_index] = track->events[insert_index - 1];
        --insert_index;
    }
    track->events[insert_index].beat = beat;
    track->events[insert_index].value = value;
    ++track->event_count;
    return true;
}

void InitializeTextAnimationConfig(TextAnimationConfig* config)
{
    if (!config) return;
    memset(config, 0, sizeof(*config));
    config->version = 1;
    config->reveal.type = TextRevealNone;
    config->reveal.duration = 1.0f;
    config->reveal.easing = TextEasingLinear;
    config->reveal.stagger.unit = TextAnimationUnitCharacter;
    config->reveal.stagger.order = TextStaggerOrderForward;
    config->reveal.stagger.random_seed = 1;
    config->reveal.direction_x = 1.0f;
    config->exit.type = TextExitNone;
    config->exit.duration = 1.0f;
    config->exit.easing = TextEasingLinear;
    config->exit.stagger.unit = TextAnimationUnitCharacter;
    config->exit.stagger.order = TextStaggerOrderReverse;
    config->exit.stagger.random_seed = 1;
    config->exit.direction_x = 1.0f;
}

bool ParseTextAnimationConfig(const char* serialized, TextAnimationConfig* config)
{
    if (!serialized || !config) return false;
    InitializeTextAnimationConfig(config);

    char buffer[4096] = {};
    strncpy_s(buffer, serialized, _TRUNCATE);
    char* context = nullptr;
    char* cursor = strtok_s(buffer, "|", &context);
    auto next_int = [&]() { char* token = cursor; cursor = strtok_s(nullptr, "|", &context); return token ? atoi(token) : 0; };
    auto next_uint = [&]() { char* token = cursor; cursor = strtok_s(nullptr, "|", &context); return token ? (unsigned int)strtoul(token, nullptr, 10) : 0U; };
    auto next_float = [&]() { char* token = cursor; cursor = strtok_s(nullptr, "|", &context); return token ? (float)atof(token) : 0.0f; };
    if (!cursor) return false;

    config->version = next_int();
    TextRevealConfig& reveal = config->reveal;
    reveal.type = next_int(); reveal.start_offset = next_float(); reveal.duration = next_float(); reveal.easing = next_int();
    reveal.stagger.unit = next_int(); reveal.stagger.order = next_int(); reveal.stagger.delay = next_float(); reveal.stagger.overlap = next_float();
    reveal.stagger.random_seed = next_uint(); reveal.stagger.ignore_whitespace = next_int(); reveal.distance = next_float();
    reveal.start_scale = next_float(); reveal.start_rotation = next_float(); reveal.direction_x = next_float(); reveal.direction_y = next_float();
    reveal.fade = next_int(); reveal.seed = next_uint();
    TextExitConfig& exit = config->exit;
    exit.type = next_int(); exit.start_offset = next_float(); exit.duration = next_float(); exit.easing = next_int();
    exit.stagger.unit = next_int(); exit.stagger.order = next_int(); exit.stagger.delay = next_float(); exit.stagger.overlap = next_float();
    exit.stagger.random_seed = next_uint(); exit.stagger.ignore_whitespace = next_int(); exit.distance = next_float();
    exit.end_scale = next_float(); exit.end_rotation = next_float(); exit.direction_x = next_float(); exit.direction_y = next_float();
    exit.fade = next_int(); exit.seed = next_uint();
    config->modifier_count = next_int();
    if (config->modifier_count < 0) config->modifier_count = 0;
    if (config->modifier_count > kMaxTextAnimationModifiers) config->modifier_count = kMaxTextAnimationModifiers;
    for (int i = 0; i < config->modifier_count; ++i) {
        TextModifierConfig& modifier = config->modifiers[i];
        modifier.type = next_int(); modifier.enabled = next_int(); modifier.start_time = next_float();
        modifier.end_time = next_float(); modifier.amount = next_float(); modifier.speed = next_float();
        modifier.frequency = next_float(); modifier.phase = next_float(); modifier.seed = next_uint();
    }
    return true;
}

void InitializeGlyphAnimationState(GlyphAnimationState* state)
{
    if (!state) return;
    state->position_offset_x = 0.0f;
    state->position_offset_y = 0.0f;
    state->scale_x = 1.0f;
    state->scale_y = 1.0f;
    state->rotation = 0.0f;
    state->opacity = 1.0f;
    state->glow = 0.0f;
    state->visible = 1;
}

static float EvaluateTextProgress(float time, float start, float duration, int easing)
{
    if (duration <= 0.0f) return time >= start ? 1.0f : 0.0f;
    return ApplyTextEasing(Clamp01((time - start) / duration), easing);
}

static unsigned int GetTextUnitIndex(const TextStaggerConfig& stagger,
                                     const TextGlyphTimingInfo& glyph)
{
    switch (stagger.unit) {
    case TextAnimationUnitLine: return glyph.line_index;
    case TextAnimationUnitWord: return glyph.word_index;
    case TextAnimationUnitCharacter: return glyph.character_index;
    default: return 0;
    }
}

static unsigned int GetTextUnitCount(const TextStaggerConfig& stagger,
                                     const TextGlyphTimingInfo& glyph)
{
    switch (stagger.unit) {
    case TextAnimationUnitLine: return glyph.line_count;
    case TextAnimationUnitWord: return glyph.word_count;
    case TextAnimationUnitCharacter: return glyph.character_count;
    default: return 1;
    }
}

static float GetLocalTextProgress(float global_progress, const TextStaggerConfig& stagger,
                                  const TextGlyphTimingInfo& glyph)
{
    if (stagger.ignore_whitespace && glyph.whitespace) return 1.0f;
    unsigned int count = GetTextUnitCount(stagger, glyph);
    unsigned int index = GetTextUnitIndex(stagger, glyph);
    float stagger_amount = stagger.delay * (count > 0 ? (float)(count - 1) : 0.0f);
    stagger_amount *= 1.0f - Clamp01(stagger.overlap);
    float order = GetTextElementOrder(index, count, stagger.order, stagger.random_seed);
    return CalculateTextStaggeredProgress(global_progress, order, stagger_amount);
}

void EvaluateTextGlyphAnimation(const TextAnimationConfig* config,
                                float timeline_time,
                                const TextGlyphTimingInfo* glyph,
                                GlyphAnimationState* state)
{
    if (!glyph || !state) return;
    InitializeGlyphAnimationState(state);
    if (!config || config->version <= 0) return;

    const TextRevealConfig& reveal = config->reveal;
    if (reveal.type != TextRevealNone) {
        float global = EvaluateTextProgress(timeline_time, reveal.start_offset,
                                            reveal.duration, reveal.easing);
        float progress = GetLocalTextProgress(global, reveal.stagger, *glyph);
        if (reveal.type == TextRevealCharacterByCharacter &&
            reveal.stagger.delay <= 0.0f && glyph->character_count > 1) {
            float implicit_stagger = ((float)glyph->character_count - 1.0f) /
                                     (float)glyph->character_count;
            float order = GetTextElementOrder(glyph->character_index,
                                               glyph->character_count,
                                               reveal.stagger.order,
                                               reveal.stagger.random_seed);
            progress = CalculateTextStaggeredProgress(global, order, implicit_stagger);
        }
        if (reveal.type == TextRevealFade) {
            state->opacity *= progress;
        } else if (reveal.type == TextRevealTypewriter ||
                   reveal.type == TextRevealLineByLine ||
                   reveal.type == TextRevealWordByWord ||
                   reveal.type == TextRevealCharacterByCharacter) {
            float order = GetTextElementOrder(GetTextUnitIndex(reveal.stagger, *glyph),
                                               GetTextUnitCount(reveal.stagger, *glyph),
                                               reveal.stagger.order,
                                               reveal.stagger.random_seed);
            if (progress <= 0.0f &&
                (timeline_time < reveal.start_offset || order > 0.0f)) {
                state->visible = 0;
            }
        } else if (reveal.type == TextRevealScaleIn) {
            float scale = reveal.start_scale + (1.0f - reveal.start_scale) * progress;
            state->scale_x *= scale;
            state->scale_y *= scale;
            if (reveal.fade) state->opacity *= progress;
        } else if (reveal.type == TextRevealSlideIn) {
            float distance = reveal.distance * (1.0f - progress);
            state->position_offset_x += reveal.direction_x * distance;
            state->position_offset_y += reveal.direction_y * distance;
            if (reveal.fade) state->opacity *= progress;
        } else if (reveal.type == TextRevealRotateIn) {
            state->rotation += reveal.start_rotation * (1.0f - progress);
            if (reveal.fade) state->opacity *= progress;
        }
    }

    const TextExitConfig& exit = config->exit;
    if (exit.type != TextExitNone) {
        float global = EvaluateTextProgress(timeline_time, exit.start_offset,
                                            exit.duration, exit.easing);
        float progress = GetLocalTextProgress(global, exit.stagger, *glyph);
        if (exit.type == TextExitFadeOut) {
            state->opacity *= 1.0f - progress;
        } else if (exit.type == TextExitReverseTypewriter) {
            if (progress >= 1.0f) state->visible = 0;
        } else if (exit.type == TextExitSlideOut) {
            state->position_offset_x += exit.direction_x * exit.distance * progress;
            state->position_offset_y += exit.direction_y * exit.distance * progress;
            if (exit.fade) state->opacity *= 1.0f - progress;
        } else if (exit.type == TextExitScaleOut) {
            float scale = 1.0f + (exit.end_scale - 1.0f) * progress;
            state->scale_x *= scale;
            state->scale_y *= scale;
            if (exit.fade) state->opacity *= 1.0f - progress;
        } else if (exit.type == TextExitRotateOut) {
            state->rotation += exit.end_rotation * progress;
            if (exit.fade) state->opacity *= 1.0f - progress;
        }
    }

    int modifier_count = config->modifier_count;
    if (modifier_count < 0) modifier_count = 0;
    if (modifier_count > kMaxTextAnimationModifiers) modifier_count = kMaxTextAnimationModifiers;
    for (int i = 0; i < modifier_count; ++i) {
        const TextModifierConfig& modifier = config->modifiers[i];
        if (!modifier.enabled || timeline_time < modifier.start_time) continue;
        if (modifier.end_time > modifier.start_time && timeline_time > modifier.end_time) continue;
        float phase = timeline_time * modifier.speed + modifier.phase;
        if (modifier.type == TextModifierGlow) {
            state->glow += modifier.amount;
        } else if (modifier.type == TextModifierGlowPulse) {
            state->glow += modifier.amount * (0.5f + 0.5f * sinf(phase));
        } else if (modifier.type == TextModifierJitter) {
            float step = modifier.frequency > 0.0f ? floorf(timeline_time * modifier.frequency) : 0.0f;
            unsigned int seed = modifier.seed ^ Hash32(glyph->character_index) ^ Hash32((unsigned int)step);
            state->position_offset_x += (Hash01(seed) * 2.0f - 1.0f) * modifier.amount;
            state->position_offset_y += (Hash01(seed + 1U) * 2.0f - 1.0f) * modifier.amount;
        } else if (modifier.type == TextModifierWave) {
            state->position_offset_y += sinf((float)glyph->character_index * modifier.frequency + phase) * modifier.amount;
        } else if (modifier.type == TextModifierFlicker) {
            state->opacity *= 0.75f + 0.25f * (0.5f + 0.5f * sinf(phase));
        } else if (modifier.type == TextModifierRotationWave) {
            state->rotation += sinf((float)glyph->character_index * modifier.frequency + phase) * modifier.amount;
        } else if (modifier.type == TextModifierScalePulse) {
            float scale = 1.0f + sinf(phase) * modifier.amount;
            state->scale_x *= scale;
            state->scale_y *= scale;
        }
    }
    if (state->opacity <= 0.001f) state->visible = 0;
}

// ------------------------------------------------------------------
// LoadImageTexture  (file path -> GL texture)
// ------------------------------------------------------------------
static bool UploadRgbaTexture(const unsigned char* pixels, int width, int height,
                              ImageTexture* tex)
{
    if (!pixels || width <= 0 || height <= 0 || !tex) return false;

    tex->width = width;
    tex->height = height;
    glGenTextures(1, &tex->texture_id);
    glBindTexture(GL_TEXTURE_2D, tex->texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703); // GL_LINEAR_MIPMAP_LINEAR
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    typedef void (APIENTRY *GenerateMipmapProc)(GLenum target);
    static GenerateMipmapProc generate_mipmap =
        (GenerateMipmapProc)wglGetProcAddress("glGenerateMipmap");
    if (generate_mipmap) generate_mipmap(GL_TEXTURE_2D);
    else glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    return true;
}

void SetImageTextureWrap(unsigned int texture_id, int wrap_s, int wrap_t)
{
    if (!texture_id) return;
    const int repeat = 10497;
    const int clamp = 33071;
    const int mirror = 33648;
    if (wrap_s != repeat && wrap_s != clamp && wrap_s != mirror) wrap_s = repeat;
    if (wrap_t != repeat && wrap_t != clamp && wrap_t != mirror) wrap_t = repeat;
    glBindTexture(GL_TEXTURE_2D, texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);
}

static bool LoadWicImageTextureFromStream(IStream* stream, int frame_index,
                                          ImageTexture* tex, int* out_frame_count)
{
    if (!stream || !tex) return false;

    HRESULT com_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool uninitialize_com = SUCCEEDED(com_result);

    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool loaded = false;
    UINT frame_count = 0;

    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                   CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(
            stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrameCount(&frame_count)) &&
        SUCCEEDED(decoder->GetFrame(
            frame_count > 0 ? (UINT)(frame_index < 0 ? 0 : frame_index) % frame_count : 0,
            &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(
            frame, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom))) {
        UINT width = 0;
        UINT height = 0;
        if (SUCCEEDED(converter->GetSize(&width, &height)) &&
            width <= static_cast<UINT>(INT_MAX / 4) &&
            height <= static_cast<UINT>(INT_MAX / 4)) {
            UINT stride = width * 4;
            UINT buffer_size = stride * height;
            unsigned char* pixels = new unsigned char[buffer_size];
            if (SUCCEEDED(converter->CopyPixels(nullptr, stride, buffer_size, pixels))) {
                loaded = UploadRgbaTexture(pixels, (int)width, (int)height, tex);
            }
            delete[] pixels;
        }
    }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (uninitialize_com) CoUninitialize();
    if (out_frame_count) *out_frame_count = (int)frame_count;
    return loaded;
}

static bool LoadWicImageTextureFromMemory(const unsigned char* data, size_t size,
                                          int frame_index, ImageTexture* tex,
                                          int* out_frame_count)
{
    if (!data || size == 0 || !tex) return false;

    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    void* destination = GlobalLock(memory);
    if (!destination) {
        GlobalFree(memory);
        return false;
    }
    memcpy(destination, data, size);
    GlobalUnlock(memory);

    IStream* stream = nullptr;
    HRESULT result = CreateStreamOnHGlobal(memory, TRUE, &stream);
    if (FAILED(result)) {
        GlobalFree(memory);
        return false;
    }

    bool loaded = LoadWicImageTextureFromStream(stream, frame_index, tex, out_frame_count);
    stream->Release();
    return loaded;
}

static bool LoadWicImageTextureFromFile(const wchar_t* path, int frame_index,
                                        ImageTexture* tex, int* out_frame_count)
{
    if (!path || !tex) return false;

    HRESULT com_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool uninitialize_com = SUCCEEDED(com_result);
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool loaded = false;
    UINT frame_count = 0;

    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                   CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(
            path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
            &decoder)) &&
        SUCCEEDED(decoder->GetFrameCount(&frame_count)) &&
        SUCCEEDED(decoder->GetFrame(
            frame_count > 0 ? (UINT)(frame_index < 0 ? 0 : frame_index) % frame_count : 0,
            &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(
            frame, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom))) {
        UINT width = 0;
        UINT height = 0;
        if (SUCCEEDED(converter->GetSize(&width, &height)) &&
            width <= static_cast<UINT>(INT_MAX / 4) &&
            height <= static_cast<UINT>(INT_MAX / 4)) {
            UINT stride = width * 4;
            UINT buffer_size = stride * height;
            unsigned char* pixels = new unsigned char[buffer_size];
            if (SUCCEEDED(converter->CopyPixels(nullptr, stride, buffer_size, pixels))) {
                loaded = UploadRgbaTexture(pixels, (int)width, (int)height, tex);
            }
            delete[] pixels;
        }
    }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (uninitialize_com) CoUninitialize();
    if (out_frame_count) *out_frame_count = (int)frame_count;
    return loaded;
}

bool LoadImageTexture(const char* path, ImageTexture* tex)
{
    if (!path || !tex) return false;
    wchar_t wpath[512];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512);

    Gdiplus::Bitmap* bitmap = new Gdiplus::Bitmap(wpath);
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok) {
        delete bitmap;
        return LoadWicImageTextureFromFile(wpath, 0, tex, nullptr);
    }

    tex->width  = (int)bitmap->GetWidth();
    tex->height = (int)bitmap->GetHeight();

    Gdiplus::Rect rect(0, 0, tex->width, tex->height);
    Gdiplus::BitmapData bitmapData;
    if (bitmap->LockBits(&rect, Gdiplus::ImageLockModeRead,
                         PixelFormat32bppARGB, &bitmapData) != Gdiplus::Ok) {
        delete bitmap;
        return false;
    }

    unsigned char* pixels = new unsigned char[tex->width * tex->height * 4];
    unsigned char* src    = (unsigned char*)bitmapData.Scan0;
    for (int i = 0; i < tex->width * tex->height; i++) {
        pixels[i*4 + 0] = src[i*4 + 2]; // R
        pixels[i*4 + 1] = src[i*4 + 1]; // G
        pixels[i*4 + 2] = src[i*4 + 0]; // B
        pixels[i*4 + 3] = src[i*4 + 3]; // A
    }

    glGenTextures(1, &tex->texture_id);
    glBindTexture(GL_TEXTURE_2D, tex->texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex->width, tex->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    delete[] pixels;
    bitmap->UnlockBits(&bitmapData);
    delete bitmap;
    return true;
}

// ------------------------------------------------------------------
// LoadImageTextureFromMemory  (packed-asset builds)
// ------------------------------------------------------------------
bool LoadImageTextureFromMemory(const unsigned char* data, size_t size,
                                ImageTexture* tex)
{
    if (!data || size == 0 || !tex) return false;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hMem) return false;
    void* pMem = GlobalLock(hMem);
    if (!pMem) { GlobalFree(hMem); return false; }
    memcpy(pMem, data, size);
    GlobalUnlock(hMem);

    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(hMem, TRUE, &stream) != S_OK) {
        GlobalFree(hMem);
        return false;
    }

    Gdiplus::Bitmap* bitmap = new Gdiplus::Bitmap(stream);
    // NOTE: do NOT release stream until after LockBits — GDI+ decodes PNG lazily.
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok) {
        delete bitmap;
        stream->Release();
        return LoadWicImageTextureFromMemory(data, size, 0, tex, nullptr);
    }

    tex->width  = (int)bitmap->GetWidth();
    tex->height = (int)bitmap->GetHeight();

    Gdiplus::Rect rect(0, 0, tex->width, tex->height);
    Gdiplus::BitmapData bitmapData;
    if (bitmap->LockBits(&rect, Gdiplus::ImageLockModeRead,
                         PixelFormat32bppARGB, &bitmapData) != Gdiplus::Ok) {
        delete bitmap;
        stream->Release();
        return false;
    }

    unsigned char* pixels = new unsigned char[tex->width * tex->height * 4];
    unsigned char* src    = (unsigned char*)bitmapData.Scan0;
    for (int i = 0; i < tex->width * tex->height; i++) {
        pixels[i*4 + 0] = src[i*4 + 2]; // R
        pixels[i*4 + 1] = src[i*4 + 1]; // G
        pixels[i*4 + 2] = src[i*4 + 0]; // B
        pixels[i*4 + 3] = src[i*4 + 3]; // A
    }

    glGenTextures(1, &tex->texture_id);
    glBindTexture(GL_TEXTURE_2D, tex->texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex->width, tex->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    delete[] pixels;
    bitmap->UnlockBits(&bitmapData);
    delete bitmap;
    stream->Release(); // safe: all pixel data is now in GL
    return true;
}

bool LoadImageTextureFrame(const char* path, int frame_index, ImageTexture* tex)
{
    if (!path || !tex) return false;
    wchar_t wpath[512] = {};
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512);
    return LoadWicImageTextureFromFile(wpath, frame_index, tex, nullptr);
}

bool LoadImageTextureFrameFromMemory(const unsigned char* data, size_t size,
                                     int frame_index, ImageTexture* tex)
{
    return LoadWicImageTextureFromMemory(data, size, frame_index, tex, nullptr);
}

int GetImageFrameCount(const char* path)
{
    if (!path) return 0;
    wchar_t wpath[512] = {};
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 512);
    ImageTexture unused = {};
    int frame_count = 0;
    LoadWicImageTextureFromFile(wpath, 0, &unused, &frame_count);
    if (unused.texture_id != 0) glDeleteTextures(1, &unused.texture_id);
    return frame_count;
}

int GetImageFrameCountFromMemory(const unsigned char* data, size_t size)
{
    ImageTexture unused = {};
    int frame_count = 0;
    LoadWicImageTextureFromMemory(data, size, 0, &unused, &frame_count);
    if (unused.texture_id != 0) glDeleteTextures(1, &unused.texture_id);
    return frame_count;
}

// ------------------------------------------------------------------
// RenderTextToTexture
// ------------------------------------------------------------------
bool RenderTextToTexture(const char* text, const char* font_name, float size,
                         float r, float g, float b, TextTexture* tex)
{
    wchar_t wtext[256];
    wchar_t wfont[64];
    MultiByteToWideChar(CP_UTF8, 0, text,      -1, wtext, 256);
    MultiByteToWideChar(CP_UTF8, 0, font_name, -1, wfont,  64);

    Gdiplus::Bitmap  temp_bitmap(1, 1, PixelFormat32bppARGB);
    Gdiplus::Graphics temp_g(&temp_bitmap);
    Gdiplus::Font font_obj(wfont, (Gdiplus::REAL)size,
                           Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    
    // Create StringFormat once for both measuring and drawing.
    // Keep explicit newlines but disable automatic word wrapping.
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentNear);
    format.SetLineAlignment(Gdiplus::StringAlignmentNear);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingNone);
    
    Gdiplus::RectF layout(0.0f, 0.0f, 2048.0f, 2048.0f);
    Gdiplus::RectF bounds;
    temp_g.MeasureString(wtext, -1, &font_obj, layout, &format, &bounds);

    int width  = (int)(bounds.Width)  + 16;
    int height = (int)(bounds.Height) + 8;
    if (width <= 0 || height <= 0) return false;

    Gdiplus::Bitmap*   bitmap = new Gdiplus::Bitmap(width, height, PixelFormat32bppARGB);
    Gdiplus::Graphics* gfx    = new Gdiplus::Graphics(bitmap);
    gfx->Clear(Gdiplus::Color(0, 0, 0, 0));
    gfx->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    Gdiplus::SolidBrush brush(Gdiplus::Color(255,
        (BYTE)(r * 255.0f), (BYTE)(g * 255.0f), (BYTE)(b * 255.0f)));
    
    // Use the same StringFormat for drawing
    Gdiplus::RectF draw_rect(4.0f, 4.0f, (float)width - 8.0f, (float)height - 8.0f);
    gfx->DrawString(wtext, -1, &font_obj, draw_rect, &format, &brush);
    delete gfx;

    tex->width  = width;
    tex->height = height;

    Gdiplus::Rect rect(0, 0, width, height);
    Gdiplus::BitmapData bitmapData;
    if (bitmap->LockBits(&rect, Gdiplus::ImageLockModeRead,
                         PixelFormat32bppARGB, &bitmapData) != Gdiplus::Ok) {
        delete bitmap;
        return false;
    }

    unsigned char* pixels = new unsigned char[width * height * 4];
    unsigned char* src    = (unsigned char*)bitmapData.Scan0;
    for (int i = 0; i < width * height; i++) {
        pixels[i*4 + 0] = src[i*4 + 2]; // R
        pixels[i*4 + 1] = src[i*4 + 1]; // G
        pixels[i*4 + 2] = src[i*4 + 0]; // B
        pixels[i*4 + 3] = src[i*4 + 3]; // A
    }

    glGenTextures(1, &tex->texture_id);
    glBindTexture(GL_TEXTURE_2D, tex->texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    delete[] pixels;
    bitmap->UnlockBits(&bitmapData);
    delete bitmap;
    return true;
}

static constexpr float kTextGlyphRasterScale = 2.0f;
static constexpr int kTextGlyphAtlasWidth = 4096;
static constexpr int kTextGlyphAtlasMaxHeight = 4096;
static constexpr int kTextGlyphPadding = 8;

bool CreateTextGlyphAtlas(const char* font_name, float size, TextGlyphAtlas* atlas)
{
    if (!font_name || !font_name[0] || !atlas || size <= 0.0f) return false;
    memset(atlas, 0, sizeof(*atlas));

    wchar_t wfont[64] = {};
    MultiByteToWideChar(CP_UTF8, 0, font_name, -1, wfont, (int)_countof(wfont));
    Gdiplus::Bitmap measure_bitmap(1, 1, PixelFormat32bppARGB);
    Gdiplus::Graphics measure_graphics(&measure_bitmap);
    Gdiplus::Font font(wfont, (Gdiplus::REAL)(size * kTextGlyphRasterScale),
                       Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentNear);
    format.SetLineAlignment(Gdiplus::StringAlignmentNear);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingNone);

    const int padding = kTextGlyphPadding;
    const int atlas_width = kTextGlyphAtlasWidth;
    int glyph_x[128] = {};
    int glyph_y[128] = {};
    int glyph_pixel_width[128] = {};
    int glyph_pixel_height[128] = {};
    int row_x = padding;
    int row_y = padding;
    int row_height = 0;
    int atlas_height = padding;
    Gdiplus::RectF bounds;

    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        wchar_t glyph_text[2] = {(wchar_t)codepoint, L'\0'};
        measure_graphics.MeasureString(glyph_text, -1, &font,
                                       Gdiplus::RectF(0.0f, 0.0f, 2048.0f, 2048.0f),
                                       &format, &bounds);
        int glyph_width = (int)ceilf(bounds.Width) + padding * 2;
        int glyph_height = (int)ceilf(bounds.Height) + padding * 2;
        if (glyph_width < padding * 2 + 1) glyph_width = padding * 2 + 1;
        if (glyph_height < padding * 2 + 1) glyph_height = padding * 2 + 1;
        if (row_x + glyph_width > atlas_width) {
            row_x = padding;
            row_y += row_height;
            row_height = 0;
        }
        if (row_y + glyph_height > kTextGlyphAtlasMaxHeight) return false;

        TextGlyph& glyph = atlas->glyphs[codepoint];
        glyph.codepoint = codepoint;
        glyph_x[codepoint] = row_x;
        glyph_y[codepoint] = row_y;
        glyph_pixel_width[codepoint] = glyph_width;
        glyph_pixel_height[codepoint] = glyph_height;
        glyph.width = (float)glyph_width / kTextGlyphRasterScale;
        glyph.height = (float)glyph_height / kTextGlyphRasterScale;
        glyph.advance = bounds.Width / kTextGlyphRasterScale;
        glyph.bearing_y = bounds.Y / kTextGlyphRasterScale;
        row_x += glyph_width;
        if (glyph_height > row_height) row_height = glyph_height;
        if (row_y + row_height > atlas_height) atlas_height = row_y + row_height;
    }

    atlas->width = atlas_width;
    atlas->height = atlas_height;
    atlas->font_size = size;
    atlas->line_height = size * 1.25f;
    if (atlas->line_height < 1.0f) atlas->line_height = 1.0f;
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        TextGlyph& glyph = atlas->glyphs[codepoint];
        glyph.u0 = (float)glyph_x[codepoint] / (float)atlas->width;
        glyph.v0 = (float)glyph_y[codepoint] / (float)atlas->height;
        glyph.u1 = (float)(glyph_x[codepoint] + glyph_pixel_width[codepoint]) / (float)atlas->width;
        glyph.v1 = (float)(glyph_y[codepoint] + glyph_pixel_height[codepoint]) / (float)atlas->height;
    }

    Gdiplus::Bitmap bitmap(atlas->width, atlas->height, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(&bitmap);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    Gdiplus::SolidBrush brush(Gdiplus::Color(255, 255, 255, 255));
    row_x = padding;
    row_y = padding;
    row_height = 0;
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        const TextGlyph& glyph = atlas->glyphs[codepoint];
        int glyph_width = glyph_pixel_width[codepoint];
        int glyph_height = glyph_pixel_height[codepoint];
        row_x = glyph_x[codepoint];
        row_y = glyph_y[codepoint];
        wchar_t glyph_text[2] = {(wchar_t)codepoint, L'\0'};
        graphics.DrawString(glyph_text, -1, &font,
                            Gdiplus::RectF((Gdiplus::REAL)row_x + padding,
                                           (Gdiplus::REAL)row_y + padding,
                                           (Gdiplus::REAL)glyph_width - padding * 2,
                                           (Gdiplus::REAL)glyph_height - padding * 2),
                            &format, &brush);
    }

    Gdiplus::Rect rect(0, 0, atlas->width, atlas->height);
    Gdiplus::BitmapData bitmap_data;
    if (bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead,
                        PixelFormat32bppARGB, &bitmap_data) != Gdiplus::Ok) {
        return false;
    }
    unsigned char* pixels = new unsigned char[atlas->width * atlas->height * 4];
    unsigned char* src = (unsigned char*)bitmap_data.Scan0;
    for (int i = 0; i < atlas->width * atlas->height; ++i) {
        pixels[i * 4 + 0] = 255;
        pixels[i * 4 + 1] = 255;
        pixels[i * 4 + 2] = 255;
        pixels[i * 4 + 3] = src[i * 4 + 3];
    }
    glGenTextures(1, &atlas->texture_id);
    glBindTexture(GL_TEXTURE_2D, atlas->texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, atlas->width, atlas->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    delete[] pixels;
    bitmap.UnlockBits(&bitmap_data);
    return atlas->texture_id != 0;
}

float ComputeAuthoredViewportScale(float viewport_width, float viewport_height)
{
    if (viewport_width <= 0.0f || viewport_height <= 0.0f) return 1.0f;
    const float scale_x = viewport_width / 1920.0f;
    const float scale_y = viewport_height / 1080.0f;
    return scale_x < scale_y ? scale_x : scale_y;
}

float ComputeTextViewportScale(float viewport_width, float viewport_height)
{
    return ComputeAuthoredViewportScale(viewport_width, viewport_height);
}

float ComputeScrollTextTravel(const TextGlyphAtlas* atlas, const char* text,
                              int direction, float size_scale, float spacing,
                              float wrap_gap, float viewport_width,
                              float viewport_height, float start_x,
                              float start_y, int loop_mode)
{
    if (!atlas || !text || viewport_width <= 0.0f || viewport_height <= 0.0f) {
        return 1.0f + wrap_gap;
    }

    if (size_scale < 0.0f) size_scale = 0.0f;
    if (spacing < 0.01f) spacing = 0.01f;
    if (wrap_gap < 0.0f) wrap_gap = 0.0f;

    float extent = 0.0f;
    if (direction <= 1) {
        for (const unsigned char* p = (const unsigned char*)text; *p && *p != '\n'; ++p) {
            const TextGlyph* glyph = FindTextGlyph(atlas, *p);
            if (glyph) extent += glyph->advance * spacing * size_scale;
        }
        extent = extent * 2.0f / viewport_width;
    } else {
        int line_count = 1;
        for (const char* p = text; *p; ++p) {
            if (*p == '\n') ++line_count;
        }
        extent = (float)line_count * atlas->line_height * size_scale * 2.0f / viewport_height;
    }

    float travel = extent + wrap_gap;
    if (loop_mode != 0) {
        const float half_extent = extent * 0.5f;
        if (direction == 0) travel = start_x + half_extent + 1.0f + wrap_gap;
        else if (direction == 1) travel = 1.0f - start_x + half_extent + wrap_gap;
        else if (direction == 2) travel = start_y + half_extent + 1.0f + wrap_gap;
        else travel = 1.0f - start_y + half_extent + wrap_gap;
    }

    return travel < 0.001f ? 0.001f : travel;
}

void BuildScrollTextRun(const char* text, char* output, size_t output_size)
{
    if (!output || output_size == 0) return;
    output[0] = '\0';
    if (!text) return;

    size_t index = 0;
    while (index + 1 < output_size && text[index]) {
        output[index] = text[index];
        ++index;
    }
    output[index] = '\0';
}

static bool GetPngEncoderClsid(CLSID* clsid)
{
    if (!clsid) return false;
    UINT count = 0, bytes = 0;
    if (Gdiplus::GetImageEncodersSize(&count, &bytes) != Gdiplus::Ok || bytes == 0) return false;
    unsigned char* buffer = new unsigned char[bytes];
    Gdiplus::ImageCodecInfo* codecs = (Gdiplus::ImageCodecInfo*)buffer;
    bool found = false;
    if (Gdiplus::GetImageEncoders(count, bytes, codecs) == Gdiplus::Ok) {
        for (UINT i = 0; i < count; ++i) {
            if (wcscmp(codecs[i].MimeType, L"image/png") == 0) {
                *clsid = codecs[i].Clsid;
                found = true;
                break;
            }
        }
    }
    delete[] buffer;
    return found;
}

bool SaveTextGlyphAtlas(const char* font_name, float size,
                        const char* image_path, const char* metadata_path)
{
    if (!font_name || !font_name[0] || !image_path || !metadata_path || size <= 0.0f) return false;

    wchar_t wfont[64] = {};
    wchar_t wimage[512] = {};
    MultiByteToWideChar(CP_UTF8, 0, font_name, -1, wfont, (int)_countof(wfont));
    MultiByteToWideChar(CP_UTF8, 0, image_path, -1, wimage, (int)_countof(wimage));

    Gdiplus::Bitmap measure_bitmap(1, 1, PixelFormat32bppARGB);
    Gdiplus::Graphics measure_graphics(&measure_bitmap);
    Gdiplus::Font font(wfont, (Gdiplus::REAL)(size * kTextGlyphRasterScale), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentNear);
    format.SetLineAlignment(Gdiplus::StringAlignmentNear);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingNone);

    const int padding = kTextGlyphPadding;
    const int atlas_width = kTextGlyphAtlasWidth;
    int atlas_height = padding;
    TextGlyph glyphs[128] = {};
    int glyph_x[128] = {};
    int glyph_y[128] = {};
    int glyph_pixel_width[128] = {};
    int glyph_pixel_height[128] = {};
    int row_x = padding, row_y = padding, row_height = 0;
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        wchar_t glyph_text[2] = {(wchar_t)codepoint, L'\0'};
        Gdiplus::RectF bounds;
        measure_graphics.MeasureString(glyph_text, -1, &font,
            Gdiplus::RectF(0.0f, 0.0f, 2048.0f, 2048.0f), &format, &bounds);
        int glyph_width = (int)ceilf(bounds.Width) + padding * 2;
        int glyph_height = (int)ceilf(bounds.Height) + padding * 2;
        if (glyph_width < padding * 2 + 1) glyph_width = padding * 2 + 1;
        if (glyph_height < padding * 2 + 1) glyph_height = padding * 2 + 1;
        if (row_x + glyph_width > atlas_width) {
            row_x = padding;
            row_y += row_height;
            row_height = 0;
        }
        if (row_y + glyph_height > kTextGlyphAtlasMaxHeight) return false;
        TextGlyph& glyph = glyphs[codepoint];
        glyph.codepoint = codepoint;
        glyph_x[codepoint] = row_x;
        glyph_y[codepoint] = row_y;
        glyph_pixel_width[codepoint] = glyph_width;
        glyph_pixel_height[codepoint] = glyph_height;
        glyph.width = (float)glyph_width / kTextGlyphRasterScale;
        glyph.height = (float)glyph_height / kTextGlyphRasterScale;
        glyph.advance = bounds.Width / kTextGlyphRasterScale;
        glyph.bearing_y = bounds.Y / kTextGlyphRasterScale;
        row_x += glyph_width;
        if (glyph_height > row_height) row_height = glyph_height;
        if (row_y + row_height > atlas_height) atlas_height = row_y + row_height;
    }
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        TextGlyph& glyph = glyphs[codepoint];
        glyph.u0 = (float)glyph_x[codepoint] / (float)atlas_width;
        glyph.v0 = (float)glyph_y[codepoint] / (float)atlas_height;
        glyph.u1 = (float)(glyph_x[codepoint] + glyph_pixel_width[codepoint]) / (float)atlas_width;
        glyph.v1 = (float)(glyph_y[codepoint] + glyph_pixel_height[codepoint]) / (float)atlas_height;
    }

    Gdiplus::Bitmap bitmap(atlas_width, atlas_height, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(&bitmap);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    Gdiplus::SolidBrush brush(Gdiplus::Color(255, 255, 255, 255));
    row_x = padding;
    row_y = padding;
    row_height = 0;
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        const TextGlyph& glyph = glyphs[codepoint];
        int glyph_width = glyph_pixel_width[codepoint];
        int glyph_height = glyph_pixel_height[codepoint];
        row_x = glyph_x[codepoint];
        row_y = glyph_y[codepoint];
        wchar_t glyph_text[2] = {(wchar_t)codepoint, L'\0'};
        graphics.DrawString(glyph_text, -1, &font,
            Gdiplus::RectF((Gdiplus::REAL)row_x + padding,
                           (Gdiplus::REAL)row_y + padding,
                           (Gdiplus::REAL)glyph_width - padding * 2,
                           (Gdiplus::REAL)glyph_height - padding * 2),
            &format, &brush);
    }

    CLSID png_clsid;
    if (!GetPngEncoderClsid(&png_clsid) || bitmap.Save(wimage, &png_clsid, nullptr) != Gdiplus::Ok) return false;
    FILE* meta = nullptr;
    fopen_s(&meta, metadata_path, "wb");
    if (!meta) return false;
    fprintf(meta, "REV_GLYPH_ATLAS_V1|%d|%d|%.6f|%.6f\n", atlas_width, atlas_height, size, size * 1.25f);
    for (int codepoint = 32; codepoint < 127; ++codepoint) {
        const TextGlyph& glyph = glyphs[codepoint];
        fprintf(meta, "%d|%.9f|%.9f|%.9f|%.9f|%.6f|%.6f|%.6f|%.6f\n",
                glyph.codepoint, glyph.u0, glyph.v0, glyph.u1, glyph.v1,
                glyph.width, glyph.height, glyph.advance, glyph.bearing_y);
    }
    fclose(meta);
    return true;
}

bool LoadTextGlyphAtlasFromMemory(const unsigned char* image_data, size_t image_size,
                                  const unsigned char* metadata_data, size_t metadata_size,
                                  TextGlyphAtlas* atlas)
{
    if (!image_data || image_size == 0 || !metadata_data || metadata_size == 0 || !atlas) return false;
    memset(atlas, 0, sizeof(*atlas));
    ImageTexture texture = {};
    if (!LoadImageTextureFromMemory(image_data, image_size, &texture)) return false;
    char* metadata = new char[metadata_size + 1];
    memcpy(metadata, metadata_data, metadata_size);
    metadata[metadata_size] = '\0';
    char* line = strtok(metadata, "\r\n");
    int width = 0, height = 0;
    float font_size = 0.0f, line_height = 0.0f;
    bool header_ok = line && sscanf_s(line, "REV_GLYPH_ATLAS_V1|%d|%d|%f|%f",
                                      &width, &height, &font_size, &line_height) == 4;
    if (!header_ok) {
        delete[] metadata;
        glDeleteTextures(1, &texture.texture_id);
        return false;
    }
    while ((line = strtok(nullptr, "\r\n")) != nullptr) {
        TextGlyph glyph = {};
        if (sscanf_s(line, "%d|%f|%f|%f|%f|%f|%f|%f|%f",
                     &glyph.codepoint, &glyph.u0, &glyph.v0, &glyph.u1, &glyph.v1,
                     &glyph.width, &glyph.height, &glyph.advance, &glyph.bearing_y) == 9 &&
            glyph.codepoint >= 0 && glyph.codepoint < 128) {
            atlas->glyphs[glyph.codepoint] = glyph;
        }
    }
    delete[] metadata;
    atlas->texture_id = texture.texture_id;
    atlas->width = width > 0 ? width : texture.width;
    atlas->height = height > 0 ? height : texture.height;
    atlas->font_size = font_size;
    atlas->line_height = line_height > 0.0f ? line_height : font_size * 1.25f;
    return true;
}

void DestroyTextGlyphAtlas(TextGlyphAtlas* atlas)
{
    if (!atlas) return;
    if (atlas->texture_id != 0) glDeleteTextures(1, &atlas->texture_id);
    memset(atlas, 0, sizeof(*atlas));
}

const TextGlyph* FindTextGlyph(const TextGlyphAtlas* atlas, unsigned int codepoint)
{
    if (!atlas || codepoint >= 128 || atlas->glyphs[codepoint].codepoint == 0) return nullptr;
    return &atlas->glyphs[codepoint];
}

// ------------------------------------------------------------------
// Cue file parsers
// ------------------------------------------------------------------

void InitializeAssetFxConfig(AssetFxConfig* config)
{
    if (!config) return;
    memset(config, 0, sizeof(*config));
    RevealEffect& reveal = config->reveal;
    reveal.progress = 1.0f;
    reveal.origin[0] = reveal.origin[1] = 0.5f;
    reveal.softness = 0.02f;
    reveal.scale = 8.0f;
    reveal.density = 64.0f;
    reveal.frequency = 8.0f;
    reveal.pixel_size = 8.0f;
    reveal.edge_color[0] = 1.0f;
    reveal.edge_color[1] = 0.35f;
    reveal.edge_color[2] = 0.05f;
    reveal.edge_color[3] = 1.0f;
    reveal.edge_intensity = 1.0f;
    reveal.target_color[0] = reveal.target_color[1] = reveal.target_color[2] = 1.0f;
    reveal.color_tolerance = 0.25f;
    reveal.curve_progress = -1;
}

static void TrimLeft(char*& p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
}

static void ParseTextColorAnimationPipe(const char* line, TextColorAnimation* animation) {
    if (!line || !animation) return;
    InitializeTextColorAnimation(animation);
    const char* tag = strstr(line, "|textcolor:");
    if (!tag) return;
    sscanf_s(tag + 11, "%d,%f,%f,%f,%d,%d,%d,%f,%f,%f,%f",
             &animation->enabled, &animation->color_b.r, &animation->color_b.g,
             &animation->color_b.b, &animation->waveform, &animation->time_direction,
             &animation->spatial_direction, &animation->speed, &animation->spatial_cycles,
             &animation->phase, &animation->amount);
    const char* gradient = strstr(line, "|textgradient:");
    if (!gradient) { animation->stop_count = 0; return; }
    const char* cursor = gradient + 14;
    int count = 0;
    if (sscanf_s(cursor, "%d,%d", &animation->playback_mode, &count) != 2) return;
    if (count < 2) count = 2;
    if (count > kMaxTextColorStops) count = kMaxTextColorStops;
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

bool LoadImageCue(const char* cues_path, ImageCue* cue)
{
    FILE* f = nullptr;
    fopen_s(&f, cues_path, "r");
    if (!f) return false;

    char line[1024];
    bool in_section = false;
    bool found      = false;
    InitializeAssetFxConfig(&cue->asset_fx);

    while (fgets(line, sizeof(line), f)) {
        char* s = line; TrimLeft(s);
        if (strstr(s, "[image_cues]")) { in_section = true;  continue; }
        if (s[0] == '[' && in_section)  {                    break;    }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        // Format: asset_key|asset_path|x|y|scale|opacity|cue_start|cue_end|
        //         layer_order|effect_type|fade_in_start|fade_in_end|
        //         fade_out_start|fade_out_end|curve_x|curve_y|curve_scale|curve_opacity|blend_mode|rotation|curve_rotation
        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        strncpy_s(cue->asset_key, s, _TRUNCATE);

        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        *pipe2 = '\0';
        strncpy_s(cue->asset_path, pipe1 + 1, _TRUNCATE);

        int layer_order = 0;
        int curve_x = -1, curve_y = -1, curve_scale = -1, curve_opacity = -1, curve_rotation = -1;
        int blend_mode = 0;
        int scanned = sscanf_s(pipe2 + 1,
                 "%f|%f|%f|%f|%f|%f|%d|%d|%f|%f|%f|%f|%d|%d|%d|%d|%d|%f|%d",
                     &cue->x, &cue->y, &cue->scale, &cue->opacity,
                     &cue->cue_start, &cue->cue_end,
                     &layer_order, &cue->effect_type,
                     &cue->fade_in_start,  &cue->fade_in_end,
                     &cue->fade_out_start, &cue->fade_out_end,
                 &curve_x, &curve_y, &curve_scale, &curve_opacity,
                 &blend_mode, &cue->rotation, &curve_rotation);
        
        if (scanned >= 6) {
            cue->layer_order = layer_order;
            // Load curve assignments if present (backwards compatible)
            if (scanned >= 16) {
                cue->curve_x = curve_x;
                cue->curve_y = curve_y;
                cue->curve_scale = curve_scale;
                cue->curve_rotation = curve_rotation;
                cue->curve_opacity = curve_opacity;
            } else {
                cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_rotation = cue->curve_opacity = -1;
            }
            cue->blend_mode = (scanned >= 17) ? blend_mode : 0;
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
            found = true;
            break;
        }
    }

    fclose(f);
    return found;
}

bool LoadAnimatedSpriteCue(const char* cues_path, AnimatedSpriteCue* cue)
{
    FILE* f = nullptr;
    fopen_s(&f, cues_path, "r");
    if (!f) return false;

    char line[8192];
    bool in_section = false;
    bool found      = false;

    cue->fps = 12.0f;
    cue->playback_mode = 0;
    cue->start_frame = 0;
    cue->curve_x = cue->curve_y = cue->curve_scale = cue->curve_rotation = cue->curve_opacity = cue->curve_frame = -1;

    while (fgets(line, sizeof(line), f)) {
        char* s = line; TrimLeft(s);
        if (strstr(s, "[animated_sprite_cues]")) { in_section = true; continue; }
        if (s[0] == '[' && in_section) { break; }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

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
            found = true;
            break;
        }
    }

    fclose(f);
    return found;
}

bool LoadTextCue(const char* cues_path, TextCue* cue)
{
    FILE* f = nullptr;
    InitializeTextColorAnimation(&cue->color_animation);
    fopen_s(&f, cues_path, "r");
    if (!f) return false;

    char line[2048];
    bool in_section = false;
    bool found      = false;

    cue->alignment = TextAlignmentCenter;

    while (fgets(line, sizeof(line), f)) {
        char* s = line; TrimLeft(s);
        if (strstr(s, "[text_cues]")) { in_section = true;  continue; }
        if (s[0] == '[' && in_section) {                    break;    }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        // Format: text|font_name|x|y|size|color_r|color_g|color_b|
        //         effect_type|cue_start|cue_end|
        //         fade_in_start|fade_in_end|fade_out_start|fade_out_end|layer_order|blend_mode|
        //         curve_x|curve_y|curve_size|curve_color_r|curve_color_g|curve_color_b|
        //         bake_mode|baked_asset_key|baked_asset_path|glyph_atlas_key|glyph_atlas_path|glyph_meta_key|glyph_meta_path|
        //         rotation|curve_rotation|animation|alignment (trailing fields optional)
        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        *pipe1 = '\0';
        
        // Decode literal \\n back to actual newlines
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
        int bake_mode = 0;
        char baked_asset_key[64] = {};
        char baked_asset_path[512] = {};
        char glyph_atlas_key[64] = {};
        char glyph_atlas_path[512] = {};
        char glyph_meta_key[64] = {};
        char glyph_meta_path[512] = {};

        int pipe_count = 0;
        for (const char* p = pipe2 + 1; *p; ++p) {
            if (*p == '|') ++pipe_count;
        }
        if (pipe_count >= 31) {
            const char* last_pipe = strrchr(pipe2 + 1, '|');
            int alignment = TextAlignmentCenter;
            if (last_pipe && sscanf_s(last_pipe + 1, "align=%d", &alignment) == 1 &&
                alignment >= TextAlignmentLeft && alignment <= TextAlignmentRight) {
                cue->alignment = alignment;
            }
        }
        
        bool parsed_with_bake_mode = true;
        int parsed = sscanf_s(pipe2 + 1,
                 "%f|%f|%f|%f|%f|%f|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%63[^|]|%511[^|]|%63[^|]|%511[^|]|%63[^|]|%511[^|\r\n]",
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
                     glyph_meta_path, (unsigned)_countof(glyph_meta_path));
        if (parsed < 23) {
            // Backward compatibility: older exports had no blend_mode column.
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
        
        if (parsed >= 14) {  // At least the old format
            cue->layer_order = layer_order;
            cue->blend_mode = (parsed_with_bake_mode && parsed >= 15) ? blend_mode : 0;
            // Curve fields (backwards compatible - default to -1)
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
            if (parsed_with_bake_mode) {
                if (parsed >= 23) {
                    strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
                } else {
                    cue->baked_asset_key[0] = '\0';
                }
                if (parsed >= 24) {
                    strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
                } else {
                    cue->baked_asset_path[0] = '\0';
                }
                if (parsed >= 25) strncpy_s(cue->glyph_atlas_key, glyph_atlas_key, _TRUNCATE);
                if (parsed >= 26) strncpy_s(cue->glyph_atlas_path, glyph_atlas_path, _TRUNCATE);
                if (parsed >= 27) strncpy_s(cue->glyph_meta_key, glyph_meta_key, _TRUNCATE);
                if (parsed >= 28) strncpy_s(cue->glyph_meta_path, glyph_meta_path, _TRUNCATE);
            } else {
                if (parsed >= 21) {
                    strncpy_s(cue->baked_asset_key, baked_asset_key, _TRUNCATE);
                } else {
                    cue->baked_asset_key[0] = '\0';
                }
                if (parsed >= 22) {
                    strncpy_s(cue->baked_asset_path, baked_asset_path, _TRUNCATE);
                } else {
                    cue->baked_asset_path[0] = '\0';
                }
            }
            ParseTextColorAnimationPipe(pipe2 + 1, &cue->color_animation);
            found = true;
            break;
        }
    }

    fclose(f);
    return found;
}

bool LoadMusicCue(const char* cues_path, MusicCue* cue)
{
    FILE* f = nullptr;
    fopen_s(&f, cues_path, "r");
    if (!f) return false;

    char line[1024];
    bool in_section = false;
    bool found      = false;

    while (fgets(line, sizeof(line), f)) {
        char* s = line; TrimLeft(s);
        if (strstr(s, "[music_cues]")) { in_section = true;  continue; }
        if (s[0] == '[' && in_section) {                    break;    }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        // Format: asset_key|asset_path|cue_start|cue_end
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

        if (sscanf_s(pipe2 + 1, "%f|%f", &cue->cue_start, &cue->cue_end) == 2) {
            found = true;
            break;
        }
    }

    fclose(f);
    return found;
}

} // namespace runtime
} // namespace rev

// ============================================================
// LoadMeshCue + Mat4 math
// ============================================================
#include <cmath>

namespace rev {
namespace runtime {

// ---- LoadMeshCue ---------------------------------------------------
// Format: asset_key|asset_path|mesh_type|pos_x|pos_y|pos_z|rot_x|rot_y|rot_z|
//         scale_x|scale_y|scale_z|color_r|color_g|color_b|color_a|
//         mesh_size|mesh_param|cue_start|cue_end|layer_order|
//         effect_type|fade_in_start|fade_in_end|fade_out_start|fade_out_end|
//         metallic|roughness|curve_pos_x|curve_pos_y|curve_pos_z|
//         curve_rot_x|curve_rot_y|curve_rot_z|curve_scale_x|curve_scale_y|curve_scale_z|
//         curve_color_r|curve_color_g|curve_color_b|curve_color_a|
//         curve_mesh_size|curve_metallic|curve_roughness|fov_deg|cull_mode
//         |curve_fov|use_imported_light|use_imported_camera
//         |emissive_r|emissive_g|emissive_b|emissive_strength
// mesh_type 4 = external file (asset_path holds path to .gltf/.glb)
bool LoadMeshCue(const char* cues_path, MeshCue* cue)
{
    FILE* f = nullptr;
    fopen_s(&f, cues_path, "r");
    if (!f) return false;

    cue->fov_deg = 45.0f;
    cue->cull_mode = 0;
    cue->emissive_color[0] = 1.0f;
    cue->emissive_color[1] = 1.0f;
    cue->emissive_color[2] = 1.0f;
    cue->emissive_strength = 0.0f;

    char line[2048];
    bool in_section = false;
    bool found      = false;

    while (fgets(line, sizeof(line), f)) {
        char* s = line; TrimLeft(s);
        if (strstr(s, "[mesh_cues]")) { in_section = true;  continue; }
        if (s[0] == '[' && in_section) {                    break;    }
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        // Split off asset_key (before first pipe)
        char* pipe1 = strchr(s, '|');
        if (!pipe1) continue;
        size_t key_len = (size_t)(pipe1 - s);
        if (key_len >= sizeof(cue->asset_key)) key_len = sizeof(cue->asset_key) - 1;
        strncpy_s(cue->asset_key, s, key_len);
        cue->asset_key[key_len] = '\0';

        // Split off asset_path (between first and second pipe)
        char* pipe2 = strchr(pipe1 + 1, '|');
        if (!pipe2) continue;
        size_t path_len = (size_t)(pipe2 - (pipe1 + 1));
        if (path_len >= sizeof(cue->asset_path)) path_len = sizeof(cue->asset_path) - 1;
        strncpy_s(cue->asset_path, pipe1 + 1, path_len);
        cue->asset_path[path_len] = '\0';

        // Parse remaining numeric fields
        // Old 26-field format + 16 curve fields + optional fov/cull/curve_fov/toggles
        // + emissive controls = 51 fields total:
        // mesh_type|pos(3)|rot(3)|scale(3)|color(4)|mesh_size|mesh_param|
        // cue_start|cue_end|layer_order|effect_type|fade_in/out(4)|metallic|roughness|
        // curve_pos(3)|curve_rot(3)|curve_scale(3)|curve_color(4)|curve_mesh_size|curve_metallic|curve_roughness|fov_deg|cull_mode|curve_fov|use_imported_light|use_imported_camera|emissive_color(3)|emissive_strength
        cue->metallic  = 0.0f;  // defaults for old files
        cue->roughness = 0.5f;
        int curve_pos_x = -1, curve_pos_y = -1, curve_pos_z = -1;
        int curve_rot_x = -1, curve_rot_y = -1, curve_rot_z = -1;
        int curve_scale_x = -1, curve_scale_y = -1, curve_scale_z = -1;
        int curve_color_r = -1, curve_color_g = -1, curve_color_b = -1, curve_color_a = -1;
        int curve_mesh_size = -1, curve_metallic = -1, curve_roughness = -1;
        float fov_deg = 45.0f;
        int cull_mode = 0;
        int curve_fov = -1;
        int use_imported_light = 0;
        int use_imported_camera = 0;
        float emissive_r = 1.0f;
        float emissive_g = 1.0f;
        float emissive_b = 1.0f;
        float emissive_strength = cue->emissive_strength;
        
        int n = sscanf_s(pipe2 + 1,
            "%d|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%f|%d|%d|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%f|%d|%d|%d|%d|%f|%f|%f|%f",
            &cue->mesh_type,
            &cue->pos[0],   &cue->pos[1],   &cue->pos[2],
            &cue->rot[0],   &cue->rot[1],   &cue->rot[2],
            &cue->scale[0], &cue->scale[1], &cue->scale[2],
            &cue->color[0], &cue->color[1], &cue->color[2], &cue->color[3],
            &cue->mesh_size, &cue->mesh_param,
            &cue->cue_start, &cue->cue_end,
            &cue->layer_order, &cue->effect_type,
            &cue->fade_in_start, &cue->fade_in_end,
            &cue->fade_out_start, &cue->fade_out_end,
            &cue->metallic, &cue->roughness,
            &curve_pos_x, &curve_pos_y, &curve_pos_z,
            &curve_rot_x, &curve_rot_y, &curve_rot_z,
            &curve_scale_x, &curve_scale_y, &curve_scale_z,
            &curve_color_r, &curve_color_g, &curve_color_b, &curve_color_a,
            &curve_mesh_size, &curve_metallic, &curve_roughness,
            &fov_deg, &cull_mode, &curve_fov,
            &use_imported_light, &use_imported_camera,
            &emissive_r, &emissive_g, &emissive_b, &emissive_strength);
        
        if (n >= 18) {   // minimum viable parse (first 18 fields after key+path)
            // Curve fields (backwards compatible - default to -1)
            cue->curve_pos_x = (n >= 27) ? curve_pos_x : -1;
            cue->curve_pos_y = (n >= 28) ? curve_pos_y : -1;
            cue->curve_pos_z = (n >= 29) ? curve_pos_z : -1;
            cue->curve_rot_x = (n >= 30) ? curve_rot_x : -1;
            cue->curve_rot_y = (n >= 31) ? curve_rot_y : -1;
            cue->curve_rot_z = (n >= 32) ? curve_rot_z : -1;
            cue->curve_scale_x = (n >= 33) ? curve_scale_x : -1;
            cue->curve_scale_y = (n >= 34) ? curve_scale_y : -1;
            cue->curve_scale_z = (n >= 35) ? curve_scale_z : -1;
            cue->curve_color_r = (n >= 36) ? curve_color_r : -1;
            cue->curve_color_g = (n >= 37) ? curve_color_g : -1;
            cue->curve_color_b = (n >= 38) ? curve_color_b : -1;
            cue->curve_color_a = (n >= 39) ? curve_color_a : -1;
            cue->curve_mesh_size = (n >= 40) ? curve_mesh_size : -1;
            cue->curve_metallic = (n >= 41) ? curve_metallic : -1;
            cue->curve_roughness = (n >= 42) ? curve_roughness : -1;
            cue->fov_deg = (n >= 43 && fov_deg > 0.0f) ? fov_deg : 45.0f;
            cue->cull_mode = (n >= 44 && cull_mode >= 0 && cull_mode <= 2) ? cull_mode : 0;
            cue->curve_fov = (n >= 45) ? curve_fov : -1;
            cue->use_imported_light = (n >= 46) ? use_imported_light : 0;
            cue->use_imported_camera = (n >= 47) ? use_imported_camera : 0;
            cue->emissive_color[0] = (n >= 48) ? emissive_r : 1.0f;
            cue->emissive_color[1] = (n >= 49) ? emissive_g : 1.0f;
            cue->emissive_color[2] = (n >= 50) ? emissive_b : 1.0f;
            cue->emissive_strength = (n >= 51) ? emissive_strength : 0.0f;
            found = true;
            break;
        }
    }

    fclose(f);
    return found;
}

int LoadCurves(const char* cues_path, curve::Curve* curves, int max_curves)
{
    FILE* f = nullptr;
    fopen_s(&f, cues_path, "r");
    if (!f) return 0;

    char line[2048];
    bool in_section = false;
    int curve_count = 0;
    int current_curve_idx = -1;

    while (fgets(line, sizeof(line), f) && curve_count < max_curves) {
        char* s = line;
        
        if (strstr(s, "[curves]")) { 
            in_section = true;  
            continue; 
        }
        if (s[0] == '[' && in_section) {
            break;
        }
        
        // Check indentation BEFORE trimming
        bool is_indented = (s[0] == ' ' || s[0] == '\t');
        TrimLeft(s);
        
        if (!in_section || s[0] == '#' || s[0] == '\0' || s[0] == '\n') continue;

        // Check if this is a curve header line (curve_id|wrap_mode|duration|point_count)
        if (!is_indented) {
            int curve_id, point_count;
            char wrap_mode[32];
            float duration;
            
            if (sscanf_s(s, "%d|%31[^|]|%f|%d", 
                &curve_id, wrap_mode, (unsigned)sizeof(wrap_mode), &duration, &point_count) == 4) {
                
                if (curve_id >= 0 && curve_id < max_curves) {
                    current_curve_idx = curve_id;
                    if (current_curve_idx >= curve_count) {
                        curve_count = current_curve_idx + 1;
                    }
                    
                    curves[current_curve_idx] = curve::CreateCurve(point_count);
                    curves[current_curve_idx].duration = duration;
                    
                    // Parse wrap mode
                    if (strcmp(wrap_mode, "loop") == 0) {
                        curves[current_curve_idx].wrap_mode = curve::WrapMode::Loop;
                    } else if (strcmp(wrap_mode, "pingpong") == 0) {
                        curves[current_curve_idx].wrap_mode = curve::WrapMode::PingPong;
                    } else if (strcmp(wrap_mode, "mirror") == 0) {
                        curves[current_curve_idx].wrap_mode = curve::WrapMode::Mirror;
                    } else {
                        curves[current_curve_idx].wrap_mode = curve::WrapMode::Clamp;
                    }
                }
            }
        }
        // Check if this is a point line (starts with spaces: t|v|in_ease|out_ease|mode)
        else if (is_indented && current_curve_idx >= 0 && current_curve_idx < max_curves) {
            float t, v, in_ease, out_ease;
            char mode[32];
            
            if (sscanf_s(s, "%f|%f|%f|%f|%31s", 
                &t, &v, &in_ease, &out_ease, mode, (unsigned)sizeof(mode)) == 5) {
                
                curve::EaseMode ease_mode = curve::EaseMode::Linear;
                if (strcmp(mode, "ease_in") == 0) ease_mode = curve::EaseMode::EaseIn;
                else if (strcmp(mode, "ease_out") == 0) ease_mode = curve::EaseMode::EaseOut;
                else if (strcmp(mode, "ease_in_out") == 0) ease_mode = curve::EaseMode::EaseInOut;
                else if (strcmp(mode, "smoothstep") == 0) ease_mode = curve::EaseMode::Smoothstep;
                else if (strcmp(mode, "hold") == 0) ease_mode = curve::EaseMode::Hold;
                
                curve::AddPoint(curves[current_curve_idx], t, v, ease_mode);
                curves[current_curve_idx].points[curves[current_curve_idx].point_count - 1].in_ease = in_ease;
                curves[current_curve_idx].points[curves[current_curve_idx].point_count - 1].out_ease = out_ease;
            }
        }
    }

    fclose(f);
    return curve_count;
}

// ---- Mat4 math -----------------------------------------------------

static const float kPi = 3.14159265358979323846f;

void Mat4Identity(float* m) {
    for (int i = 0; i < 16; ++i) m[i] = 0.0f;
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void Mat4Perspective(float* m, float fov_rad, float aspect, float znear, float zfar) {
    Mat4PerspectiveShift(m, fov_rad, aspect, znear, zfar, 0.0f, 0.0f);
}

void Mat4PerspectiveShift(float* m, float fov_rad, float aspect, float znear,
                          float zfar, float shift_x, float shift_y) {
    float f = 1.0f / tanf(fov_rad * 0.5f);
    Mat4Identity(m);
    m[0]  =  f / aspect;
    m[5]  =  f;
    m[8]  =  2.0f * shift_x;
    m[9]  =  2.0f * shift_y;
    m[10] = zfar > znear ? (zfar + znear) / (znear - zfar) : -1.0f;
    m[11] = -1.0f;
    m[14] = zfar > znear ? (2.0f * zfar * znear) / (znear - zfar) : -2.0f * znear;
    m[15] =  0.0f;
}

void Mat4Orthographic(float* m, float xmag, float ymag, float znear, float zfar,
                      float shift_x, float shift_y) {
    if (xmag <= 0.0f) xmag = 1.0f;
    if (ymag <= 0.0f) ymag = 1.0f;
    if (znear < 0.0f) znear = 0.0f;
    if (zfar <= znear) zfar = znear + 100.0f;
    Mat4Identity(m);
    m[0] = 1.0f / xmag;
    m[5] = 1.0f / ymag;
    m[10] = -2.0f / (zfar - znear);
    m[12] = -2.0f * shift_x;
    m[13] = -2.0f * shift_y;
    m[14] = -(zfar + znear) / (zfar - znear);
}

void Mat4LookAt(float* m, const float eye[3], const float center[3], const float up[3]) {
    float fx = center[0]-eye[0], fy = center[1]-eye[1], fz = center[2]-eye[2];
    float len = sqrtf(fx*fx + fy*fy + fz*fz);
    if (len < 1e-6f) { Mat4Identity(m); return; }
    fx /= len; fy /= len; fz /= len;

    float sx = fy*up[2] - fz*up[1];
    float sy = fz*up[0] - fx*up[2];
    float sz = fx*up[1] - fy*up[0];
    len = sqrtf(sx*sx + sy*sy + sz*sz);
    if (len < 1e-6f) { Mat4Identity(m); return; }
    sx /= len; sy /= len; sz /= len;

    float ux = sy*fz - sz*fy;
    float uy = sz*fx - sx*fz;
    float uz = sx*fy - sy*fx;

    Mat4Identity(m);
    // Column-major storage: the camera basis vectors form the rows of the
    // world-to-view transform.
    m[0] = sx; m[4] = sy; m[8]  = sz;
    m[1] = ux; m[5] = uy; m[9]  = uz;
    m[2] = -fx; m[6] = -fy; m[10] = -fz;
    m[12] = -(sx*eye[0] + sy*eye[1] + sz*eye[2]);
    m[13] = -(ux*eye[0] + uy*eye[1] + uz*eye[2]);
    m[14] =   fx*eye[0] + fy*eye[1] + fz*eye[2];
}

void Mat4Translate(float* m, float x, float y, float z) {
    Mat4Identity(m);
    m[12] = x; m[13] = y; m[14] = z;
}

void Mat4RotateEuler(float* m, float rx_deg, float ry_deg, float rz_deg) {
    float rx = rx_deg * kPi / 180.0f;
    float ry = ry_deg * kPi / 180.0f;
    float rz = rz_deg * kPi / 180.0f;

    float cx = cosf(rx), sx = sinf(rx);
    float cy = cosf(ry), sy = sinf(ry);
    float cz = cosf(rz), sz = sinf(rz);

    // Rx
    float Rx[16]; Mat4Identity(Rx);
    Rx[5] = cx; Rx[9] = -sx; Rx[6] = sx; Rx[10] = cx;

    // Ry
    float Ry[16]; Mat4Identity(Ry);
    Ry[0] = cy; Ry[8] = sy; Ry[2] = -sy; Ry[10] = cy;

    // Rz
    float Rz[16]; Mat4Identity(Rz);
    Rz[0] = cz; Rz[4] = -sz; Rz[1] = sz; Rz[5] = cz;

    float tmp[16];
    Mat4Multiply(tmp, Ry, Rx);
    Mat4Multiply(m, Rz, tmp);
}

void Mat4Scale(float* m, float sx, float sy, float sz) {
    Mat4Identity(m);
    m[0] = sx; m[5] = sy; m[10] = sz;
}

void Mat4Multiply(float* out, const float* a, const float* b) {
    float tmp[16];
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            tmp[col*4 + row] =
                a[0*4 + row] * b[col*4 + 0] +
                a[1*4 + row] * b[col*4 + 1] +
                a[2*4 + row] * b[col*4 + 2] +
                a[3*4 + row] * b[col*4 + 3];
        }
    }
    for (int i = 0; i < 16; ++i) out[i] = tmp[i];
}

void Mat4Model(float* out, const float pos[3], const float rot_deg[3], const float scale[3]) {
    float T[16], R[16], S[16], tmp[16];
    Mat4Translate(T, pos[0], pos[1], pos[2]);
    Mat4RotateEuler(R, rot_deg[0], rot_deg[1], rot_deg[2]);
    Mat4Scale(S, scale[0], scale[1], scale[2]);
    Mat4Multiply(tmp, R, S);
    Mat4Multiply(out, T, tmp);
}

} // namespace runtime
} // namespace rev
