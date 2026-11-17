// ButterscotchX launcher: the first screen when no game was chosen yet.
//
// Layout on the drive (created by tools/xdk/build-xdk.ps1 -Package):
//   game:\games\Undertale\data.win
//   game:\games\Deltarune\data.win (+ chapter1_windows ... chapter5_windows)
//   game:\games\Other\<Name>\data.win
//   game:\launcher\icon.png, wordmark.png, covers\<name>.png   (all optional)
//
// A loading screen (sliding cover art, vignette, logo, wave progress bar) runs while
// the drive is scanned and images load, then a Metro-style hub with one section per
// group lets the player pick a game. Everything is drawn with this file's own tiny
// quad renderer on the shared device, and released before the game boots.
#include <xtl.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <stdint.h>
#include <xaudio2.h>
#include <xmedia2.h>
#include "stb_image.h" // implementation lives in d3d9_renderer.cpp
#include "image_decoder.h"
#include "xdk_launcher.h"

void xdkLog(const char* fmt, ...);
WORD xdkScriptedButtonsAt(uint32_t frame); // main.cpp: INPUT.TXT presses, for unattended tests

namespace {

struct Vert { float x, y, z, w, u, v, r, g, b, a; };

IDirect3DDevice9* g_dev;
IDirect3DVertexShader9* g_vs;
IDirect3DPixelShader9* g_ps;
IDirect3DVertexDeclaration9* g_decl;
IDirect3DTexture9 *g_white, *g_font, *g_vignette, *g_icon, *g_wordmark;
int g_iconW, g_iconH, g_wordW, g_wordH;
float g_screenW = 1280.0f, g_screenH = 720.0f;

struct Cover { IDirect3DTexture9* tex; int w, h; char key[64]; };
Cover g_covers[16];
int g_coverCount;

IDirect3DPixelShader9* g_psShine;  // gradient sheen over text / the loading bar
IDirect3DTexture9* g_depth;        // Deltarune Ch1 survey background (IMAGE_DEPTH), optional
int g_depthW, g_depthH;
IDirect3DTexture9* g_uiFont;       // baked Segoe UI sheet (launcher\font.png), optional
float g_glyphX[95], g_glyphY[95], g_glyphAdv[95];
float g_glyphCellW, g_glyphLine;
int g_uiFontW, g_uiFontH;
IXAudio2* g_xa;
IXAudio2MasteringVoice* g_master;
struct Sfx { BYTE* pcm; UINT32 bytes; IXAudio2SourceVoice* voice; };
Sfx g_sfx[4]; // move, select, back, intro video audio
enum { SFX_MOVE, SFX_SELECT, SFX_BACK, SFX_INTRO };
IDirect3DTexture9* g_loadingTex; // launcher\loading.png: the loading screens' image
// covers\<key>_anim.png + .txt: a frame sheet looping in the tile while it is selected.
struct Anim { IDirect3DTexture9* tex; int frames, w, h, ms; char key[64]; };
Anim g_anims[8];
int g_animCount;
bool g_bgCovers = true; // loading screens: sliding cover art when there is any

struct Entry { char label[48]; char path[260]; char coverKey[64]; };
struct Section { const char* title; const char* emptyHint; Entry entries[24]; int count; };
Section g_sections[3] = {
    { "DELTARUNE", "PUT DELTARUNE IN GAMES\\DELTARUNE", {}, 0 },
    { "UNDERTALE", "PUT DATA.WIN IN GAMES\\UNDERTALE", {}, 0 },
    { "GAMES", "PUT GAMES IN GAMES\\OTHER\\<NAME>", {}, 0 },
};

// ---- 5x7 pixel font (ASCII 32..95; '@' is a heart) --------------------------------
const unsigned char kFont[64][7] = {
    {0,0,0,0,0,0,0},{4,4,4,4,4,0,4},{10,10,0,0,0,0,0},{10,31,10,10,31,10,0},          // space ! " #
    {4,15,20,14,5,30,4},{24,25,2,4,8,19,3},{12,18,20,8,21,18,13},{12,4,8,0,0,0,0},    // $ % & '
    {2,4,8,8,8,4,2},{8,4,2,2,2,4,8},{0,4,21,14,21,4,0},{0,4,4,31,4,4,0},              // ( ) * +
    {0,0,0,0,12,4,8},{0,0,0,31,0,0,0},{0,0,0,0,0,12,12},{0,1,2,4,8,16,0},             // , - . /
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{31,2,4,2,1,17,14},   // 0 1 2 3
    {2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{6,8,16,30,17,17,14},{31,1,2,4,8,8,8},    // 4 5 6 7
    {14,17,17,14,17,17,14},{14,17,17,15,1,2,12},{0,12,12,0,12,12,0},{0,12,12,0,12,4,8}, // 8 9 : ;
    {2,4,8,16,8,4,2},{0,0,31,0,31,0,0},{8,4,2,1,2,4,8},{14,17,1,2,4,0,4},             // < = > ?
    {0,10,31,31,14,4,0},{14,17,17,17,31,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14}, // @ A B C
    {28,18,17,17,17,18,28},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15}, // D E F G
    {17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17}, // H I J K
    {16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,17,25,21,19,17,17},{14,17,17,17,17,17,14}, // L M N O
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30}, // P Q R S
    {31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10}, // T U V W
    {17,17,10,4,10,17,17},{17,17,17,10,4,4,4},{31,1,2,4,8,16,31},{14,8,8,8,8,8,14},    // X Y Z [
    {0,16,8,4,2,1,0},{14,2,2,2,2,2,14},{4,10,17,0,0,0,0},{0,0,0,0,0,0,31},            // \ ] ^ _
};

IDirect3DTexture9* makeTexture(const unsigned char* rgba, int w, int h) {
    IDirect3DTexture9* tex = NULL;
    D3DLOCKED_RECT lr;
    if (FAILED(g_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL)) || !tex) return NULL;
    if (FAILED(tex->LockRect(0, &lr, NULL, 0))) { tex->Release(); return NULL; }
    for (int y = 0; y < h; y++) {
        DWORD* row = (DWORD*)((unsigned char*)lr.pBits + (size_t)y * lr.Pitch);
        for (int x = 0; x < w; x++) {
            const unsigned char* p = rgba + ((size_t)y * w + x) * 4;
            row[x] = D3DCOLOR_ARGB(p[3], p[0], p[1], p[2]);
        }
    }
    tex->UnlockRect(0);
    return tex;
}

IDirect3DTexture9* loadPng(const char* path, int* w, int* h) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char* bytes = size > 0 && size < 32 * 1024 * 1024 ? (unsigned char*)malloc(size) : NULL;
    IDirect3DTexture9* tex = NULL;
    if (bytes && fread(bytes, 1, size, f) == (size_t)size) {
        int n = 0;
        unsigned char* rgba = stbi_load_from_memory(bytes, (int)size, w, h, &n, 4);
        if (rgba && *w <= 4096 && *h <= 4096) tex = makeTexture(rgba, *w, *h);
        stbi_image_free(rgba);
    }
    free(bytes);
    fclose(f);
    return tex;
}

bool initDevice() {
    static const char* vs =
        "struct V { float4 p : POSITION; float2 t : TEXCOORD0; float4 c : TEXCOORD1; };\n"
        "V main(V i) { return i; }\n";
    static const char* ps =
        "sampler2D s0 : register(s0);\n"
        "float4 main(float2 t : TEXCOORD0, float4 c : TEXCOORD1) : COLOR0 { return tex2D(s0, t) * c; }\n";
    ID3DXBuffer* code = NULL;
    if (FAILED(D3DXCompileShader(vs, (UINT)strlen(vs), NULL, NULL, "main", "vs_2_0", 0, &code, NULL, NULL))) return false;
    g_dev->CreateVertexShader((const DWORD*)code->GetBufferPointer(), &g_vs);
    code->Release();
    if (FAILED(D3DXCompileShader(ps, (UINT)strlen(ps), NULL, NULL, "main", "ps_2_0", 0, &code, NULL, NULL))) return false;
    g_dev->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_ps);
    code->Release();
    // Sheen: a white gradient band sliding across the screen, screen-blended into the
    // drawn pixels only (alpha untouched), like Discord's animated gradient role names.
    static const char* shine =
        "sampler2D s0 : register(s0);\n"
        "float4 k : register(c0);\n" // x: phase, y: wavelength (px), z: strength
        "float4 main(float2 t : TEXCOORD0, float4 c : TEXCOORD1, float2 p : VPOS) : COLOR0 {\n"
        "  float4 b = tex2D(s0, t) * c;\n"
        "  float w = 0.5 + 0.5 * sin((p.x + p.y * 0.6) / k.y * 6.2832 - k.x);\n"
        "  w = w * w * w * k.z;\n"
        "  b.rgb = b.rgb + (1 - b.rgb) * w;\n"
        "  return b;\n"
        "}\n";
    if (SUCCEEDED(D3DXCompileShader(shine, (UINT)strlen(shine), NULL, NULL, "main", "ps_3_0", 0, &code, NULL, NULL))) {
        g_dev->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_psShine);
        code->Release();
    }
    static const D3DVERTEXELEMENT9 decl[] = {
        { 0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        { 0, 24, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
        D3DDECL_END()
    };
    g_dev->CreateVertexDeclaration(decl, &g_decl);
    if (!g_vs || !g_ps || !g_decl) return false;

    unsigned char white[4] = { 255, 255, 255, 255 };
    g_white = makeTexture(white, 1, 1);
    // Font atlas: 16 x 4 cells of 6 x 8 pixels.
    static unsigned char atlas[96 * 32 * 4];
    memset(atlas, 0, sizeof(atlas));
    for (int c = 0; c < 64; c++)
        for (int row = 0; row < 7; row++)
            for (int bit = 0; bit < 5; bit++)
                if (kFont[c][row] & (16 >> bit)) {
                    unsigned char* p = atlas + (((c / 16) * 8 + row) * 96 + (c % 16) * 6 + bit) * 4;
                    p[0] = p[1] = p[2] = p[3] = 255;
                }
    g_font = makeTexture(atlas, 96, 32);
    // Vignette: transparent centre, darkening towards the corners.
    static unsigned char vig[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 31.5f, dy = (y - 31.5f) / 31.5f;
            float d = sqrtf(dx * dx + dy * dy) / 1.4142f, a = (d - 0.45f) / 0.55f;
            a = a < 0 ? 0 : (a > 1 ? 1 : a);
            unsigned char* p = vig + (y * 64 + x) * 4;
            p[0] = p[1] = p[2] = 0;
            p[3] = (unsigned char)(a * a * 200.0f); // medium-light
        }
    g_vignette = makeTexture(vig, 64, 64);
    return g_white && g_font && g_vignette;
}

void releaseTex(IDirect3DTexture9*& t) { if (t) { t->Release(); t = NULL; } }

void shutdown() {
    g_dev->BlockUntilIdle();
    for (DWORD s = 0; s < 4; s++) g_dev->SetTexture(s, NULL);
    releaseTex(g_white); releaseTex(g_font); releaseTex(g_vignette); releaseTex(g_icon); releaseTex(g_wordmark);
    releaseTex(g_depth); releaseTex(g_uiFont);
    if (g_psShine) { g_psShine->Release(); g_psShine = NULL; }
    releaseTex(g_loadingTex);
    for (int i = 0; i < g_animCount; i++) releaseTex(g_anims[i].tex);
    g_animCount = 0;
    for (int i = 0; i < 4; i++) {
        if (g_sfx[i].voice) { g_sfx[i].voice->DestroyVoice(); g_sfx[i].voice = NULL; }
        free(g_sfx[i].pcm);
        g_sfx[i].pcm = NULL;
    }
    if (g_master) { g_master->DestroyVoice(); g_master = NULL; }
    if (g_xa) { g_xa->Release(); g_xa = NULL; } // the game creates its own audio system
    for (int i = 0; i < g_coverCount; i++) releaseTex(g_covers[i].tex);
    g_coverCount = 0;
    if (g_vs) { g_dev->SetVertexShader(NULL); g_vs->Release(); g_vs = NULL; }
    if (g_ps) { g_dev->SetPixelShader(NULL); g_ps->Release(); g_ps = NULL; }
    if (g_decl) { g_dev->SetVertexDeclaration(NULL); g_decl->Release(); g_decl = NULL; }
}

// ---- drawing -----------------------------------------------------------------------
void quad(IDirect3DTexture9* tex, float x, float y, float w, float h,
          float u0, float v0, float u1, float v1, float r, float g, float b, float a) {
    Vert v[6] = {
        { x, y, 0, 1, u0, v0, r, g, b, a }, { x + w, y, 0, 1, u1, v0, r, g, b, a }, { x + w, y + h, 0, 1, u1, v1, r, g, b, a },
        { x, y, 0, 1, u0, v0, r, g, b, a }, { x + w, y + h, 0, 1, u1, v1, r, g, b, a }, { x, y + h, 0, 1, u0, v1, r, g, b, a },
    };
    g_dev->SetTexture(0, tex);
    D3DTEXTUREFILTERTYPE filter = tex == g_font || tex == g_depth ? D3DTEXF_POINT : D3DTEXF_LINEAR; // crisp pixel art
    g_dev->SetSamplerState(0, D3DSAMP_MINFILTER, filter);
    g_dev->SetSamplerState(0, D3DSAMP_MAGFILTER, filter);
    g_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(Vert));
}

void rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    quad(g_white, x, y, w, h, 0, 0, 1, 1, r, g, b, a);
}

float uiFontFactor(float scale) { return 8.0f * scale * 1.5f / g_glyphLine; }

void heart(float x, float y, float scale) {
    int c = '@' - 32;
    float u = (c % 16) * 6.0f / 96.0f, v = (c / 16) * 8.0f / 32.0f;
    quad(g_font, x, y, 6.0f * scale, 8.0f * scale, u, v, u + 6.0f / 96.0f, v + 8.0f / 32.0f, 1, 0, 0, 1);
}

void blackout(float a) { // fade-to-black overlay for transitions
    if (a > 0.0f) rect(0, 0, g_screenW, g_screenH, 0, 0, 0, a > 1.0f ? 1.0f : a);
}

float textWidth(const char* s, float scale) {
    if (g_uiFont) {
        float w = 0, f = uiFontFactor(scale);
        for (; *s; s++) { int c = (unsigned char)*s - 32; if (c >= 0 && c < 95) w += g_glyphAdv[c] * f; }
        return w;
    }
    return (float)strlen(s) * 6.0f * scale - scale;
}

void text(const char* s, float x, float y, float scale, float r, float g, float b, float a) {
    if (g_uiFont) {
        float f = uiFontFactor(scale);
        y -= 8.0f * scale * 0.3f; // sit on the same baseline as the pixel font
        for (; *s; s++) {
            int c = (unsigned char)*s - 32;
            if (c < 0 || c >= 95) continue;
            quad(g_uiFont, x - 2.0f * f, y, g_glyphCellW * f, g_glyphLine * f,
                 g_glyphX[c] / g_uiFontW, g_glyphY[c] / g_uiFontH,
                 (g_glyphX[c] + g_glyphCellW) / g_uiFontW, (g_glyphY[c] + g_glyphLine) / g_uiFontH, r, g, b, a);
            x += g_glyphAdv[c] * f;
        }
        return;
    }
    for (; *s; s++, x += 6.0f * scale) {
        int c = (unsigned char)*s;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c < 32 || c > 95) c = '?';
        c -= 32;
        float u = (c % 16) * 6.0f / 96.0f, v = (c / 16) * 8.0f / 32.0f;
        quad(g_font, x, y, 6.0f * scale, 8.0f * scale, u, v, u + 6.0f / 96.0f, v + 8.0f / 32.0f, r, g, b, a);
    }
}

void beginFrame(float r, float g, float b) {
    g_dev->BeginScene();
    g_dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, (int)(r * 255), (int)(g * 255), (int)(b * 255)), 1.0f, 0);
    g_dev->SetVertexShader(g_vs);
    g_dev->SetPixelShader(g_ps);
    g_dev->SetVertexDeclaration(g_decl);
    g_dev->SetRenderState(D3DRS_VIEWPORTENABLE, FALSE);
    g_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    g_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    g_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    g_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    g_dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    g_dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    g_dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    g_dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    g_dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
}

void endFrame() {
    g_dev->EndScene();
    g_dev->Present(NULL, NULL, NULL, NULL);
}

// A quad with the sliding sheen; wavelength in pixels, speed in radians per second.
void shineQuad(IDirect3DTexture9* tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
               float a, float wavelength, float speed, float strength, float t) {
    if (!g_psShine) { quad(tex, x, y, w, h, u0, v0, u1, v1, 1, 1, 1, a); return; }
    float k[4] = { t * speed, wavelength, strength, 0 };
    g_dev->SetPixelShader(g_psShine);
    g_dev->SetPixelShaderConstantF(0, k, 1);
    quad(tex, x, y, w, h, u0, v0, u1, v1, 1, 1, 1, a);
    g_dev->SetPixelShader(g_ps);
}

// Deltarune Chapter 1's survey-program background (DEVICE_OBACK_4): IMAGE_DEPTH drawn four
// times mirrored about the centre, each layer zooming out and fading; a new layer every 20
// frames (30 fps), the newest behind. The 320x240 original is stretched to 16:9.
void depthBackground(float t, float fade) {
    float frame = t * 18.0f, cx = g_screenW * 0.5f, cy = g_screenH * 0.5f; // 60% of the original 30 fps pace
    fade *= 0.65f; // darker than the original, so the launcher reads on top of it
    float sx = g_screenW / 320.0f, sy = g_screenH / 240.0f;
    int newest = (int)(frame / 20.0f);
    for (int n = newest; n > newest - 9 && n >= 0; n--) { // newest first: drawn behind
        float age = frame - n * 20.0f;
        if (age < 0) continue;
        float stretch = 1.0f + 0.01f * age;
        float o = stretch > 2.0f ? (age - 100.0f) * 0.01f : 0.0f;
        if (o >= 0.5f) continue;
        float b = age < 20.0f ? -0.2f + 0.01f * age : 0.0f;
        float alpha = ((0.2f + sinf(age / 34.0f) * 0.2f) - o + b) * fade;
        if (alpha <= 0.0f) continue;
        float s = 1.0f + stretch, hw = 160.0f * s * sx, hh = 120.0f * s * sy;
        quad(g_depth, cx, cy, hw, hh, 0, 0, 1, 1, 1, 1, 1, alpha);        // bottom right
        quad(g_depth, cx - hw, cy, hw, hh, 1, 0, 0, 1, 1, 1, 1, alpha);   // bottom left (mirrored)
        quad(g_depth, cx - hw, cy - hh, hw, hh, 1, 1, 0, 0, 1, 1, 1, alpha);
        quad(g_depth, cx, cy - hh, hw, hh, 0, 1, 1, 0, 1, 1, 1, alpha);
    }
}

// Cover art drifting sideways across the background, darkened, with the vignette on top.
void background(float t, float dim) {
    if (g_bgCovers && g_loadingTex) {
        float z = 1.03f + 0.03f * sinf(t * 0.15f), w = g_screenW * z, h = g_screenH * z;
        quad(g_loadingTex, (g_screenW - w) * 0.5f, (g_screenH - h) * 0.5f, w, h, 0, 0, 1, 1, dim, dim, dim, 1);
        quad(g_vignette, 0, 0, g_screenW, g_screenH, 0, 0, 1, 1, 1, 1, 1, 1);
        return;
    }
    if (g_depth && !(g_bgCovers && g_coverCount > 0)) {
        depthBackground(t, dim / 0.55f > 1.0f ? 1.0f : dim / 0.55f);
        quad(g_vignette, 0, 0, g_screenW, g_screenH, 0, 0, 1, 1, 1, 1, 1, 1);
        return;
    }
    if (g_coverCount > 0) {
        float h = g_screenH, x = -fmodf(t * 30.0f, 1.0f);
        float total = 0;
        for (int i = 0; i < g_coverCount; i++) total += h * g_covers[i].w / (float)g_covers[i].h;
        x = -fmodf(t * 30.0f, total);
        for (int pass = 0; pass < 3 && x < g_screenW; pass++)
            for (int i = 0; i < g_coverCount && x < g_screenW; i++) {
                float w = h * g_covers[i].w / (float)g_covers[i].h;
                if (x + w > 0) quad(g_covers[i].tex, x, 0, w, h, 0, 0, 1, 1, dim, dim, dim, 1);
                x += w;
            }
    }
    quad(g_vignette, 0, 0, g_screenW, g_screenH, 0, 0, 1, 1, 1, 1, 1, 1);
}

// Full-width bar at the very bottom: one solid bar growing left to right, with a longer,
// faster sheen than the wordmark's.
void waveBar(float progress, float t) {
    const float h = 8.0f, y = g_screenH - h;
    rect(0, y, g_screenW, h, 1, 1, 1, 0.12f);
    float filled = g_screenW * progress;
    if (filled > 0.5f) shineQuad(g_white, 0, y, filled, h, 0, 0, 1, 1, 0.75f, 900.0f, 7.0f, 1.0f, t);
}

bool readFastLoad();

void loadingLabel(float centerY, float t, bool fastWarn) {
    const float s = 4.0f;
    float x = g_screenW - 28.0f - textWidth("LOADING...", s), y = centerY - 4.0f * s;
    text("LOADING", x, y, s, 1, 1, 1, 1);
    static const char* dots[] = { "", ".", "..", "..." };
    text(dots[(int)(t * 2.5f) % 4], x + textWidth("LOADING", s), y, s, 1, 1, 1, 1);
    if (fastWarn) {
        const char* note = "FAST LOAD IS ON: THE FIRST BOOT OF EACH GAME TAKES A WHILE";
        text(note, g_screenW - 28.0f - textWidth(note, 1.6f), y - 26.0f, 1.6f, 1.0f, 1.0f, 0.0f, 0.85f);
    }
}

float easeOut(float k) { k = k < 0 ? 0 : (k > 1 ? 1 : k); return 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k); }

// Logo and wordmark. `intro` is the opening animation time (seconds, < 0 = finished): the
// logo rises from below, then the wordmark slides out from behind it; both ease out. The
// wordmark always carries the sheen.
void brandAnimated(float y, float height, float intro, float t) {
    float x = 28.0f, iconW = 0;
    float logoK = intro < 0 ? 1.0f : easeOut((intro - 0.35f) / 0.8f);
    float wordK = intro < 0 ? 1.0f : easeOut((intro - 1.0f) / 0.9f);
    if (g_icon) {
        iconW = height * g_iconW / (float)g_iconH;
        float rise = (1.0f - logoK) * (g_screenH - y + height);
        quad(g_icon, x, y + rise, iconW, height, 0, 0, 1, 1, 1, 1, 1, logoK > 0 ? 1.0f : 0.0f);
    }
    float wordX = x + iconW + 18.0f;
    if (g_wordmark && wordK > 0) {
        float wh = height * 0.72f, ww = wh * g_wordW / (float)g_wordH;
        float slide = (1.0f - wordK) * (ww + 18.0f); // starts tucked behind the logo
        RECT clip = { (LONG)(x + iconW * 0.7f), 0, (LONG)g_screenW, (LONG)g_screenH };
        g_dev->SetScissorRect(&clip);
        g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        shineQuad(g_wordmark, wordX - slide, y + (height - wh) * 0.5f, ww, wh, 0, 0, 1, 1, 1.0f, 420.0f, 2.6f, 0.85f, t);
        g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    }
}

void brand(float y, float height) {
    float x = 28.0f;
    if (g_icon || g_wordmark) {
        brandAnimated(y, height, -1.0f, GetTickCount() / 1000.0f);
        return;
    } else {
        text("BUTTERSCOTCH", x, y + height * 0.2f, height * 0.08f, 0.47f, 0.8f, 0.13f, 1);
        text("360", x + textWidth("BUTTERSCOTCH ", height * 0.08f), y + height * 0.2f, height * 0.08f, 0.6f, 0.6f, 0.6f, 1);
    }
}

// ---- optional assets ---------------------------------------------------------------
// launcher\font.png + font.txt: Segoe UI baked at packaging (tools/xdk/bake_launcher_font.py).
void loadUiFont() {
    FILE* f = fopen("game:\\launcher\\font.txt", "rb");
    if (!f) return;
    int size = 0, line = 0, code, x, y, cw, ch;
    float adv;
    bool ok = fscanf(f, "%d %d", &size, &line) == 2;
    while (ok && fscanf(f, "%d %d %d %d %d %f", &code, &x, &y, &cw, &ch, &adv) == 6)
        if (code >= 32 && code < 127) {
            g_glyphX[code - 32] = (float)x; g_glyphY[code - 32] = (float)y; g_glyphAdv[code - 32] = adv;
            g_glyphCellW = (float)cw; g_glyphLine = (float)ch;
        }
    fclose(f);
    if (ok && g_glyphLine > 0) g_uiFont = loadPng("game:\\launcher\\font.png", &g_uiFontW, &g_uiFontH);
}

// IMAGE_DEPTH from the player's own Deltarune Chapter 1: launcher\depth.txt (written at
// packaging by tools/xdk/extract_launcher_assets.py) says where it sits in its texture
// page; the page is decoded once here and the 160x120 crop cached as launcher\depth.raw.
void loadDepth(bool allowDecode) {
    const int W = 160, H = 120;
    static unsigned char crop[W * H * 4];
    FILE* f = fopen("game:\\launcher\\depth.raw", "rb");
    if (f) {
        bool ok = fread(crop, 1, sizeof(crop), f) == sizeof(crop);
        fclose(f);
        if (ok) { g_depth = makeTexture(crop, W, H); g_depthW = W; g_depthH = H; }
        return;
    }
    if (!allowDecode) return;
    unsigned blob, size, sx, sy, sw, sh, tx, ty, bw;
    f = fopen("game:\\launcher\\depth.txt", "rb");
    if (!f) return;
    bool ok = fscanf(f, "%u %u %u %u %u %u %u %u %u", &blob, &size, &sx, &sy, &sw, &sh, &tx, &ty, &bw) == 9;
    fclose(f);
    if (!ok || size > 64u * 1024u * 1024u || sw + tx > W || sh + ty > H) return;
    f = fopen("game:\\games\\Deltarune\\chapter1_windows\\data.win", "rb");
    if (!f) return;
    unsigned char* data = (unsigned char*)malloc(size);
    ok = data && fseek(f, (long)blob, SEEK_SET) == 0 && fread(data, 1, size, f) == size;
    fclose(f);
    int pw = 0, ph = 0;
    unsigned char* page = ok ? ImageDecoder_decodeToRgba(data, size, true, &pw, &ph) : NULL;
    free(data);
    if (!page) return;
    memset(crop, 0, sizeof(crop));
    for (unsigned y = 0; y < sh && sy + y < (unsigned)ph; y++)
        memcpy(crop + ((ty + y) * W + tx) * 4, page + ((size_t)(sy + y) * pw + sx) * 4, sw * 4);
    free(page);
    g_depth = makeTexture(crop, W, H);
    g_depthW = W; g_depthH = H;
    f = fopen("game:\\launcher\\depth.raw", "wb"); // read-only game:\ (Xenia): just not cached
    if (f) { fwrite(crop, 1, sizeof(crop), f); fclose(f); }
}

// Deltarune's menu sounds (launcher\sfx\*.wav, extracted at packaging) on our own XAudio2.
void loadSfx(int slot, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return;
    unsigned char hdr[12];
    WAVEFORMATEX fmt;
    memset(&fmt, 0, sizeof(fmt));
    bool haveFmt = false;
    if (fread(hdr, 1, 12, f) == 12 && !memcmp(hdr, "RIFF", 4) && !memcmp(hdr + 8, "WAVE", 4)) {
        unsigned char ck[8];
        while (fread(ck, 1, 8, f) == 8) {
            unsigned len = ck[4] | (ck[5] << 8) | (ck[6] << 16) | ((unsigned)ck[7] << 24);
            if (!memcmp(ck, "fmt ", 4) && len >= 16) {
                unsigned char b[16];
                fread(b, 1, 16, f);
                fseek(f, (long)(len - 16 + (len & 1)), SEEK_CUR);
                fmt.wFormatTag = WAVE_FORMAT_PCM;
                fmt.nChannels = b[2] | (b[3] << 8);
                fmt.nSamplesPerSec = b[4] | (b[5] << 8) | (b[6] << 16) | ((unsigned)b[7] << 24);
                fmt.wBitsPerSample = b[14] | (b[15] << 8);
                fmt.nBlockAlign = (WORD)(fmt.nChannels * fmt.wBitsPerSample / 8);
                fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
                haveFmt = (b[0] | (b[1] << 8)) == 1 && fmt.wBitsPerSample == 16 && fmt.nChannels >= 1 && fmt.nChannels <= 2;
            } else if (!memcmp(ck, "data", 4) && haveFmt && len < 8u * 1024u * 1024u) {
                Sfx& sx = g_sfx[slot];
                sx.pcm = (BYTE*)malloc(len);
                if (sx.pcm && fread(sx.pcm, 1, len, f) == len) {
                    for (unsigned i = 0; i + 1 < len; i += 2) { BYTE t = sx.pcm[i]; sx.pcm[i] = sx.pcm[i + 1]; sx.pcm[i + 1] = t; } // LE -> Xenon
                    sx.bytes = len;
                    if (FAILED(g_xa->CreateSourceVoice(&sx.voice, &fmt))) sx.voice = NULL;
                }
                break;
            } else {
                fseek(f, (long)(len + (len & 1)), SEEK_CUR);
            }
        }
    }
    fclose(f);
}

void initAudio() {
    if (FAILED(XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !g_xa) { g_xa = NULL; return; }
    if (FAILED(g_xa->CreateMasteringVoice(&g_master))) { g_master = NULL; return; }
    loadSfx(SFX_MOVE, "game:\\launcher\\sfx\\move.wav");
    loadSfx(SFX_SELECT, "game:\\launcher\\sfx\\select.wav");
    loadSfx(SFX_BACK, "game:\\launcher\\sfx\\back.wav");
}

void playSfx(int slot) {
    Sfx& sx = g_sfx[slot];
    if (!sx.voice || !sx.pcm) return;
    sx.voice->Stop();
    sx.voice->FlushSourceBuffers();
    XAUDIO2_BUFFER b;
    memset(&b, 0, sizeof(b));
    b.AudioBytes = sx.bytes;
    b.pAudioData = sx.pcm;
    b.Flags = XAUDIO2_END_OF_STREAM;
    sx.voice->SubmitSourceBuffer(&b);
    sx.voice->Start();
}

// launcher\intro\NNNN.jpg + intro.wav + intro.txt ("frames fps"): decoded frame by frame
// into two alternating textures (one is never written while the GPU may still read it),
// timed by the clock, with the audio started alongside.
bool playIntroFrames() {
    FILE* f = fopen("game:\\launcher\\intro.txt", "rb");
    if (!f) return false;
    int count = 0;
    float fps = 0;
    bool ok = fscanf(f, "%d %f", &count, &fps) == 2 && count > 0 && count < 20000 && fps > 0;
    fclose(f);
    if (!ok) return false;
    unsigned char** jpg = (unsigned char**)calloc(count, sizeof(unsigned char*));
    int* jpgSize = (int*)calloc(count, sizeof(int));
    if (!jpg || !jpgSize) { free(jpg); free(jpgSize); return false; }
    for (int i = 0; i < count; i++) { // a few MB: read up front so playback never waits on the disk
        char path[64];
        _snprintf(path, sizeof(path), "game:\\launcher\\intro\\%04d.jpg", i + 1);
        FILE* jf = fopen(path, "rb");
        if (!jf) continue;
        fseek(jf, 0, SEEK_END);
        jpgSize[i] = (int)ftell(jf);
        fseek(jf, 0, SEEK_SET);
        jpg[i] = (unsigned char*)malloc(jpgSize[i]);
        if (jpg[i] && fread(jpg[i], 1, jpgSize[i], jf) != (size_t)jpgSize[i]) { free(jpg[i]); jpg[i] = NULL; }
        fclose(jf);
    }
    IDirect3DTexture9* tex[2] = { NULL, NULL };
    int texW = 0, texH = 0, shown = -1, slot = 0;
    loadSfx(SFX_INTRO, "game:\\launcher\\intro.wav");
    DWORD start = GetTickCount();
    playSfx(SFX_INTRO);
    for (;;) {
        float e = (GetTickCount() - start) / 1000.0f;
        int frame = (int)(e * fps);
        if (frame >= count) break;
        if (frame != shown && jpg[frame]) {
            int w, h, n;
            unsigned char* rgba = stbi_load_from_memory(jpg[frame], jpgSize[frame], &w, &h, &n, 4);
            if (rgba) {
                slot ^= 1;
                if (!tex[slot] || w != texW || h != texH) {
                    if (tex[slot]) { g_dev->BlockUntilIdle(); tex[slot]->Release(); }
                    tex[slot] = makeTexture(rgba, w, h);
                    texW = w; texH = h;
                } else {
                    D3DLOCKED_RECT lr;
                    if (SUCCEEDED(tex[slot]->LockRect(0, &lr, NULL, 0))) {
                        for (int y = 0; y < h; y++) {
                            DWORD* row = (DWORD*)((unsigned char*)lr.pBits + (size_t)y * lr.Pitch);
                            const unsigned char* sp = rgba + (size_t)y * w * 4;
                            for (int x = 0; x < w; x++, sp += 4) row[x] = D3DCOLOR_ARGB(255, sp[0], sp[1], sp[2]);
                        }
                        tex[slot]->UnlockRect(0);
                    }
                }
                stbi_image_free(rgba);
                shown = frame;
            }
        }
        beginFrame(0, 0, 0);
        if (tex[slot]) { // fit 16:9 inside the screen
            float sc = g_screenW / texW < g_screenH / texH ? g_screenW / texW : g_screenH / texH;
            float w = texW * sc, h = texH * sc;
            quad(tex[slot], (g_screenW - w) * 0.5f, (g_screenH - h) * 0.5f, w, h, 0, 0, 1, 1, 1, 1, 1, 1);
        }
        float total = count / fps;
        blackout(1.0f - e / 0.25f);                  // fade in
        blackout(1.0f - (total - e) / 0.35f);        // fade out
        endFrame();
    }
    g_dev->BlockUntilIdle();
    for (int i = 0; i < 2; i++) if (tex[i]) tex[i]->Release();
    for (int i = 0; i < count; i++) free(jpg[i]);
    free(jpg);
    free(jpgSize);
    return true;
}

// Startup video: the frame player above, else launcher\intro.wmv (WMV9, the 360's XMV
// player), else a note.
void playIntroVideo() {
    if (playIntroFrames()) return;
    if (GetFileAttributesA("game:\\launcher\\intro.wmv") != INVALID_FILE_ATTRIBUTES && g_xa) {
        XMEDIA_XMV_CREATE_PARAMETERS params;
        ZeroMemory(&params, sizeof(params));
        params.createType = XMEDIA_CREATE_FROM_FILE;
        params.createFromFile.szFileName = "game:\\launcher\\intro.wmv";
        params.dwAudioStreamId = XMEDIA_STREAM_ID_USE_DEFAULT;
        params.dwVideoStreamId = XMEDIA_STREAM_ID_USE_DEFAULT;
        IXMedia2XmvPlayer* player = NULL;
        if (SUCCEEDED(XMedia2CreateXmvPlayer(g_dev, g_xa, &params, &player)) && player) {
            player->Play(0, 0); // blocks until the movie ends
            player->Release();
            return;
        }
    }
    DWORD start = GetTickCount();
    while (GetTickCount() - start < 2000) {
        beginFrame(0, 0, 0);
        const char* msg = "no vido found :(";
        float e = (GetTickCount() - start) / 1000.0f, a = e / 0.3f;
        if ((2.0f - e) / 0.3f < a) a = (2.0f - e) / 0.3f;
        text(msg, (g_screenW - textWidth(msg, 4.0f)) * 0.5f, g_screenH * 0.5f - 16.0f, 4.0f, 1, 1, 1, a > 1.0f ? 1.0f : a);
        endFrame();
    }
}

// ---- scanning ----------------------------------------------------------------------
bool exists(const char* path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

void addEntry(Section& s, const char* label, const char* path, const char* coverKey) {
    if (s.count >= 24) return;
    Entry& e = s.entries[s.count++];
    _snprintf(e.label, sizeof(e.label) - 1, "%s", label);
    _snprintf(e.path, sizeof(e.path) - 1, "%s", path);
    _snprintf(e.coverKey, sizeof(e.coverKey) - 1, "%s", coverKey);
}

void scanGames() {
    char path[260];
    if (exists("game:\\games\\Deltarune\\data.win")) addEntry(g_sections[0], "DELTARUNE", "game:\\games\\Deltarune\\data.win", "deltarune");
    // Deltarune's own chapter select handles the chapters; list them only without it.
    bool hasChapterSelect = g_sections[0].count > 0;
    for (int c = 1; c <= 9 && !hasChapterSelect; c++) {
        _snprintf(path, sizeof(path), "game:\\games\\Deltarune\\chapter%d_windows\\data.win", c);
        char label[32], key[32];
        _snprintf(label, sizeof(label), "CHAPTER %d", c);
        _snprintf(key, sizeof(key), "chapter%d", c);
        if (exists(path)) addEntry(g_sections[0], label, path, key);
    }
    if (exists("game:\\games\\Undertale\\data.win")) addEntry(g_sections[1], "UNDERTALE", "game:\\games\\Undertale\\data.win", "undertale");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("game:\\games\\Other\\*", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
            _snprintf(path, sizeof(path), "game:\\games\\Other\\%s\\data.win", fd.cFileName);
            if (exists(path)) addEntry(g_sections[2], fd.cFileName, path, fd.cFileName);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

void loadCover(const char* key) {
    if (g_coverCount >= 16) return;
    for (int i = 0; i < g_coverCount; i++) if (!_stricmp(g_covers[i].key, key)) return;
    char path[260];
    _snprintf(path, sizeof(path), "game:\\launcher\\covers\\%s.png", key);
    Cover& c = g_covers[g_coverCount];
    c.tex = loadPng(path, &c.w, &c.h);
    if (!c.tex) return;
    _snprintf(c.key, sizeof(c.key) - 1, "%s", key);
    g_coverCount++;
}

void loadAnim(const char* key) {
    if (g_animCount >= 8) return;
    char path[260];
    _snprintf(path, sizeof(path), "game:\\launcher\\covers\\%s_anim.txt", key);
    FILE* f = fopen(path, "rb");
    if (!f) return;
    Anim& a = g_anims[g_animCount];
    bool ok = fscanf(f, "%d %d %d %d", &a.frames, &a.w, &a.h, &a.ms) == 4 && a.frames > 0 && a.ms > 0;
    fclose(f);
    if (!ok) return;
    int tw, th;
    _snprintf(path, sizeof(path), "game:\\launcher\\covers\\%s_anim.png", key);
    a.tex = loadPng(path, &tw, &th);
    if (!a.tex) return;
    _snprintf(a.key, sizeof(a.key) - 1, "%s", key);
    g_animCount++;
}

Anim* animFor(const char* key) {
    for (int i = 0; i < g_animCount; i++) if (!_stricmp(g_anims[i].key, key)) return &g_anims[i];
    return NULL;
}

Cover* coverFor(const char* key) {
    for (int i = 0; i < g_coverCount; i++) if (!_stricmp(g_covers[i].key, key)) return &g_covers[i];
    return NULL;
}

// ---- settings ----------------------------------------------------------------------
// game:\launcher\settings.jsn: { "fastLoad": true } compresses and preloads every texture.
bool readFastLoad() {
    FILE* f = fopen("game:\\launcher\\settings.jsn", "rb");
    if (!f) return false;
    char buf[256] = "";
    fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    const char* key = strstr(buf, "\"fastLoad\"");
    return key && strstr(key, "true") != NULL;
}

void writeFastLoad(bool on) {
    FILE* f = fopen("game:\\launcher\\settings.jsn", "wb");
    if (!f) return;
    fputs(on ? "{ \"fastLoad\": true }\n" : "{ \"fastLoad\": false }\n", f);
    fclose(f);
}

// ---- input -------------------------------------------------------------------------
WORD g_prevButtons;
uint32_t g_frame;
WORD pressed() {
    XINPUT_STATE st;
    memset(&st, 0, sizeof(st));
    WORD b = XInputGetState(0, &st) == ERROR_SUCCESS ? st.Gamepad.wButtons : 0;
    b |= xdkScriptedButtonsAt(g_frame++);
    if (st.Gamepad.sThumbLX < -16384) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (st.Gamepad.sThumbLX > 16384) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    WORD edge = b & ~g_prevButtons;
    g_prevButtons = b;
    return edge;
}

// Deltarune-like palette for tiles without cover art.
const float kTileColors[4][3] = { { 0.13f, 0.12f, 0.35f }, { 0.35f, 0.08f, 0.18f }, { 0.07f, 0.28f, 0.3f }, { 0.3f, 0.22f, 0.05f } };

} // namespace

bool XdkLauncher_run(void* device, char* outPath, int outSize) {
    g_dev = (IDirect3DDevice9*)device;
    if (!g_dev || !initDevice()) { shutdown(); return false; }
    IDirect3DSurface9* bb = NULL;
    if (SUCCEEDED(g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC desc;
        bb->GetDesc(&desc);
        g_screenW = (float)desc.Width;
        g_screenH = (float)desc.Height;
        bb->Release();
    }
    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
#define LAUNCHER_TIME() (QueryPerformanceCounter(&now), (float)((now.QuadPart - start.QuadPart) / (double)freq.QuadPart))

    // ---- opening: black screen, the logo rises, the wordmark slides out of it ----
    initAudio();
    g_icon = loadPng("game:\\launcher\\icon.png", &g_iconW, &g_iconH);
    g_wordmark = loadPng("game:\\launcher\\wordmark.png", &g_wordW, &g_wordH);
    loadUiFont();
    const float brandH = 54.0f, brandY = g_screenH - 8.0f - 18.0f - 54.0f;
    float introStart = LAUNCHER_TIME();
    for (float it = 0; it < 2.2f; it = LAUNCHER_TIME() - introStart) {
        beginFrame(0, 0, 0);
        brandAnimated(brandY, brandH, it, LAUNCHER_TIME());
        endFrame();
    }

    // ---- loading screen: each step advances the bar; at least 1.6 s on screen ----
    const int steps = 3 + 16;
    float loadStart = LAUNCHER_TIME();
    int done = 0;
    float shown = 0.0f, leaving = -1.0f;
    for (int step = 0; ; step++) {
        if (step == 0) { // the survey background (Chapter 1's page decoded once, then cached), the loading image
            loadDepth(true);
            int lw, lh;
            g_loadingTex = loadPng("game:\\launcher\\loading.png", &lw, &lh);
        }
        else if (step == 1) { /* logo and font loaded during the opening */ }
        else if (step == 2) scanGames();
        else if (step - 3 < 16) { // covers for whatever was found, then the general ones
            static const char* general[] = { "deltarune", "undertale" };
            int k = step - 3, n = 0;
            for (int s = 0; s < 3; s++)
                for (int e = 0; e < g_sections[s].count; e++, n++)
                    if (n == k) {
                        char icon[80];
                        _snprintf(icon, sizeof(icon), "%s_icon", g_sections[s].entries[e].coverKey);
                        loadCover(g_sections[s].entries[e].coverKey);
                        loadCover(icon);
                        loadAnim(g_sections[s].entries[e].coverKey);
                    }
            if (k < 2) loadCover(general[k]);
        }
        done = step + 1 < steps ? step + 1 : steps;
        float t = LAUNCHER_TIME(), target = (float)done / steps;
        shown += (target - shown) * 0.15f;
        if (shown > target) shown = target;
        beginFrame(0, 0, 0);
        float fadeIn = (t - loadStart) / 1.0f; // the background fades in after the opening
        background(t, 0.55f * (fadeIn > 1.0f ? 1.0f : fadeIn));
        brandAnimated(brandY, brandH, -1.0f, t);
        float s = 4.0f;
        (void)s;
        loadingLabel(brandY + brandH * 0.5f, t, false); // the launcher itself loads quickly either way
        waveBar(shown < 0.02f ? 0.02f : shown, t);
        if (leaving >= 0.0f) blackout((t - leaving) / 0.45f);
        endFrame();
        if (leaving >= 0.0f && t - leaving >= 0.45f) break;
        if (leaving < 0.0f && done >= steps && t - loadStart > 1.6f && shown > 0.98f) leaving = t;
        if (done >= steps) shown += (1.0f - shown) * 0.08f + 0.004f;
    }

    playIntroVideo();

    // ---- hub ----
    int section = g_sections[0].count ? 0 : (g_sections[1].count ? 1 : (g_sections[2].count ? 2 : 0));
    int selected[3] = { 0, 0, 0 };
    float scroll = 0.0f, tabSlide = 0.0f;
    bool chosen = false;
    bool fastLoad = readFastLoad();
    g_prevButtons = 0xFFFF; // ignore buttons still held from the dashboard
    g_bgCovers = false;     // the hub sits on the survey background
    float hubStart = LAUNCHER_TIME();
    leaving = -1.0f;
    for (;;) {
        WORD edge = leaving < 0.0f ? pressed() : 0;
        Section& sec = g_sections[section];
        if (edge & XINPUT_GAMEPAD_RIGHT_SHOULDER) { section = (section + 1) % 3; tabSlide = 1.0f; playSfx(SFX_MOVE); }
        if (edge & XINPUT_GAMEPAD_LEFT_SHOULDER) { section = (section + 2) % 3; tabSlide = -1.0f; playSfx(SFX_MOVE); }
        if ((edge & XINPUT_GAMEPAD_DPAD_RIGHT) && selected[section] + 1 < g_sections[section].count) { selected[section]++; playSfx(SFX_MOVE); }
        if ((edge & XINPUT_GAMEPAD_DPAD_LEFT) && selected[section] > 0) { selected[section]--; playSfx(SFX_MOVE); }
        if (edge & XINPUT_GAMEPAD_Y) { fastLoad = !fastLoad; writeFastLoad(fastLoad); playSfx(SFX_BACK); }
        if ((edge & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) && sec.count > 0) {
            playSfx(SFX_SELECT);
            _snprintf(outPath, outSize - 1, "%s", g_sections[section].entries[selected[section]].path);
            outPath[outSize - 1] = 0;
            chosen = true;
            leaving = LAUNCHER_TIME(); // fade out (also lets the select sound play), then go
        }
        float t = LAUNCHER_TIME();
        if (leaving >= 0.0f && t - leaving >= 0.5f) break;
        // Entrance: element k rises 140 px from below, 70 ms after the previous one.
        float since = t - hubStart;
#define RISE(k) ((1.0f - easeOut((since - 0.07f * (k)) / 0.55f)) * 140.0f)
#define SHOW(k) (easeOut((since - 0.07f * (k)) / 0.35f))
        tabSlide *= 0.82f;
        beginFrame(0, 0, 0);
        background(t, g_depth ? 0.45f : 0.22f);
        brand(36.0f + RISE(0), 40.0f);

        // Metro pivot headers: the current section large and white, the others trailing in grey.
        float hx = 56.0f + tabSlide * 120.0f;
        for (int k = 0; k < 3; k++) {
            int s = (section + k) % 3;
            float sc = k == 0 ? 7.0f : 5.0f, a = (k == 0 ? 1.0f : 0.35f) * SHOW(1);
            text(g_sections[s].title, hx, (k == 0 ? 112.0f : 112.0f + 2.0f * 8.0f) + RISE(1), sc, 1, 1, 1, a);
            hx += textWidth(g_sections[s].title, sc) + 48.0f;
        }

        // Tile strip.
        const float tileW = 300.0f, tileH = 300.0f, gap = 16.0f, top = 210.0f;
        Section& cur = g_sections[section];
        float targetScroll = selected[section] * (tileW + gap) - (g_screenW - 112.0f - tileW) * 0.5f;
        if (targetScroll < 0) targetScroll = 0;
        scroll += (targetScroll - scroll) * 0.2f;
        if (cur.count == 0) {
            rect(56.0f, top, g_screenW - 112.0f, tileH * 0.5f, 1, 1, 1, 0.06f);
            text(cur.emptyHint, 80.0f, top + 60.0f, 3.0f, 1, 1, 1, 0.8f);
        }
        for (int e = 0; e < cur.count; e++) {
            float x = 56.0f + e * (tileW + gap) - scroll;
            if (x > g_screenW || x + tileW < 0) continue;
            bool sel = e == selected[section];
            float top = 210.0f + RISE(2 + e); // tiles rise one after another
            Cover* c = coverFor(cur.entries[e].coverKey);
            char iconKey[80];
            _snprintf(iconKey, sizeof(iconKey), "%s_icon", cur.entries[e].coverKey);
            Cover* icon = coverFor(iconKey);
            Anim* anim = sel ? animFor(cur.entries[e].coverKey) : NULL;
            if (sel) rect(x - 6, top - 6, tileW + 12, tileH + 12, 1.0f, 1.0f, 0.0f, 1.0f); // Deltarune yellow
            if (anim) { // selected: the key art loops, cropped to the square
                int f = (int)(t * 1000.0f / anim->ms) % anim->frames;
                float half = 0.5f * anim->h / (float)anim->w;
                quad(anim->tex, x, top, tileW, tileH, 0.5f - half, f / (float)anim->frames, 0.5f + half,
                     (f + 1) / (float)anim->frames, 1, 1, 1, 1);
            } else if (icon) { // idle: the game's icon on its tile colour
                const float* col = kTileColors[e % 4];
                rect(x, top, tileW, tileH, col[0], col[1], col[2], 1);
                float iw = tileW * 0.5f, ih = iw * icon->h / (float)icon->w;
                quad(icon->tex, x + (tileW - iw) * 0.5f, top + (tileH - 52.0f - ih) * 0.5f, iw, ih, 0, 0, 1, 1, 1, 1, 1, 1);
            } else if (c) {
                float aspect = c->w / (float)c->h; // crop the cover to a square
                float u0 = aspect > 1 ? 0.5f - 0.5f / aspect : 0, u1 = aspect > 1 ? 0.5f + 0.5f / aspect : 1;
                float v0 = aspect < 1 ? 0.5f - 0.5f * aspect : 0, v1 = aspect < 1 ? 0.5f + 0.5f * aspect : 1;
                quad(c->tex, x, top, tileW, tileH, u0, v0, u1, v1, 1, 1, 1, 1);
            } else {
                const float* col = kTileColors[e % 4];
                rect(x, top, tileW, tileH, col[0], col[1], col[2], 1);
            }
            rect(x, top + tileH - 52.0f, tileW, 52.0f, 0, 0, 0, 0.6f);
            float labelX = x + 14.0f;
            if (sel) { heart(labelX, top + tileH - 38.0f, 3.0f); labelX += 24.0f; }
            text(cur.entries[e].label, labelX, top + tileH - 38.0f, 3.0f, 1, 1, 1, 1);
        }
        float hintY = g_screenH - 60.0f + RISE(6), hintA = SHOW(6);
        text("(A) PLAY    (LB/RB) SECTION    (LEFT/RIGHT) MOVE", 56.0f, hintY, 2.0f, 1, 1, 1, 0.55f * hintA);
        // Fast load: every texture compressed (DXT) and preloaded behind the loading screen.
        const char* fl = fastLoad ? "(Y) FAST LOAD: ON" : "(Y) FAST LOAD: OFF";
        text(fl, g_screenW - 56.0f - textWidth(fl, 2.0f), hintY, 2.0f, 1.0f, 1.0f, fastLoad ? 0.0f : 1.0f,
             (fastLoad ? 1.0f : 0.55f) * hintA);
        blackout(1.0f - since / 0.4f);                         // fade in
        if (leaving >= 0.0f) blackout((t - leaving) / 0.45f);  // fade out
        endFrame();
    }
    shutdown();
    xdkLog("BS: launcher chose %s\n", chosen ? outPath : "(nothing)");
    return chosen;
}

// ---- loading screen while a game's data.win is parsed ----------------------------------
// Drawn from its own thread: the main thread is blocked in DataWin_parse. Xbox 360 D3D
// devices belong to one thread at a time, so ownership is handed over and back.
namespace {
volatile bool g_loadingRun;
bool g_fastLoadNote; // fast load on: warn that the first boot is slow
HANDLE g_loadingThread;

DWORD WINAPI loadingThread(LPVOID) {
    g_dev->AcquireThreadOwnership();
    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    float shown = 0.0f;
    while (g_loadingRun) {
        QueryPerformanceCounter(&now);
        float t = (float)((now.QuadPart - start.QuadPart) / (double)freq.QuadPart);
        shown += (0.92f - shown) * 0.004f; // no real progress figure: ease towards 92%
        beginFrame(0.267f, 0.267f, 0.267f);
        background(t, 0.55f);
        float brandH = 54.0f, s = 4.0f;
        brand(g_screenH - 8.0f - 18.0f - brandH, brandH);
        (void)s;
        loadingLabel(g_screenH - 8.0f - 18.0f - brandH * 0.5f, t, g_fastLoadNote);
        waveBar(shown < 0.02f ? 0.02f : shown, t);
        endFrame();
    }
    g_dev->BlockUntilIdle();
    g_dev->ReleaseThreadOwnership();
    return 0;
}
} // namespace

void XdkLauncher_showLoading(void* device) {
    g_dev = (IDirect3DDevice9*)device;
    if (!g_dev || !initDevice()) { shutdown(); return; }
    g_icon = loadPng("game:\\launcher\\icon.png", &g_iconW, &g_iconH);
    g_wordmark = loadPng("game:\\launcher\\wordmark.png", &g_wordW, &g_wordH);
    loadUiFont();
    loadDepth(false);
    int lw, lh;
    g_loadingTex = loadPng("game:\\launcher\\loading.png", &lw, &lh);
    loadCover("deltarune");
    loadCover("undertale");
    g_fastLoadNote = readFastLoad();
    g_loadingRun = true;
    g_dev->ReleaseThreadOwnership();
    g_loadingThread = CreateThread(NULL, 64 * 1024, loadingThread, NULL, 0, NULL);
    if (!g_loadingThread) { g_loadingRun = false; g_dev->AcquireThreadOwnership(); shutdown(); }
}

static float g_loadingShown;

void XdkLauncher_hideLoading() {
    if (!g_loadingThread) return;
    g_loadingRun = false;
    WaitForSingleObject(g_loadingThread, INFINITE);
    CloseHandle(g_loadingThread);
    g_loadingThread = NULL;
    g_dev->AcquireThreadOwnership();
    g_loadingShown = 0.5f; // the parse is behind us: a preload continues from the middle
}

// One loading-screen frame on the calling thread (which owns the device), e.g. while
// textures preload. progress is 0..1 for the remaining preload work.
void XdkLauncher_drawLoadingFrame(float progress) {
    if (!g_vs || !g_dev) return;
    float target = 0.5f + 0.5f * progress;
    g_loadingShown += (target - g_loadingShown) * 0.2f;
    float t = GetTickCount() / 1000.0f;
    beginFrame(0.267f, 0.267f, 0.267f);
    background(t, 0.55f);
    float brandH = 54.0f, sc = 4.0f;
    brand(g_screenH - 8.0f - 18.0f - brandH, brandH);
    (void)sc;
    loadingLabel(g_screenH - 8.0f - 18.0f - brandH * 0.5f, t, g_fastLoadNote);
    waveBar(g_loadingShown, t);
    endFrame();
}

void XdkLauncher_endLoading() {
    if (g_vs) shutdown();
}

bool XdkLauncher_fastLoadEnabled() {
    return readFastLoad();
}
