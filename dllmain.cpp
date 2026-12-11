// NFSMW2012_Rain.asi v15 — Custom User Config Only (No Preset Row) + 3D Rain + Static Crown Splashes + Sound
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

typedef HRESULT(STDMETHODCALLTYPE* PresentFn)(IDXGISwapChain*, UINT, UINT);

// Minimal dynamic XInput + WinMM Joystick structs (zero extra .lib needed)
struct XInputGamepad { WORD wButtons; BYTE bLeftTrigger; BYTE bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; };
struct XInputState   { DWORD dwPacketNumber; XInputGamepad Gamepad; };
typedef DWORD(WINAPI* XInputGetStateFn)(DWORD, XInputState*);
static XInputGetStateFn g_xinputGetState = nullptr;

struct JoyInfoEx {
    DWORD dwSize, dwFlags, dwXpos, dwYpos, dwZpos, dwRpos, dwUpos, dwVpos;
    DWORD dwButtons, dwButtonNumber, dwPOV, dwReserved1, dwReserved2;
};
typedef UINT(WINAPI* JoyGetPosExFn)(UINT, JoyInfoEx*);
static JoyGetPosExFn g_joyGetPosEx = nullptr;
typedef BOOL(WINAPI* PlaySoundAFn)(LPCSTR, HMODULE, DWORD);
typedef DWORD(WINAPI* WaveOutSetVolumeFn)(HANDLE, DWORD);
static PlaySoundAFn g_playSoundA = nullptr;
static WaveOutSetVolumeFn g_waveOutSetVol = nullptr;

struct PadState {
    bool connected = false;
    bool accel = false, brake = false;
    float steer = 0.0f;
    bool up = false, dn = false, lt = false, rt = false, btnA = false, btnB = false;
};
static PadState g_pad = {};
static bool g_padUp=false, g_padDn=false, g_padLt=false, g_padRt=false, g_padA=false, g_padB=false;

static bool EdgeBool(bool down, bool& prev) {
    bool e = down && !prev;
    prev = down;
    return e;
}

static int g_xiSlot = -1;
static int g_joySlot = -1;
static ULONGLONG g_lastPadScan = 0;

static void FillXInput(const XInputState& xs, PadState& ps) {
    ps.connected = true;
    WORD b = xs.Gamepad.wButtons;
    ps.accel = (xs.Gamepad.bRightTrigger > 20) || ((b & 0x1000) != 0);
    ps.brake = (xs.Gamepad.bLeftTrigger > 20)  || ((b & 0x2000) != 0) || ((b & 0x4000) != 0);
    if (abs(xs.Gamepad.sThumbLX) > 6000) ps.steer = -(float)xs.Gamepad.sThumbLX / 32768.0f;
    ps.up   = ((b & 0x0001) != 0) || (xs.Gamepad.sThumbLY >  18000);
    ps.dn   = ((b & 0x0002) != 0) || (xs.Gamepad.sThumbLY < -18000);
    ps.lt   = ((b & 0x0004) != 0) || (xs.Gamepad.sThumbLX < -18000);
    ps.rt   = ((b & 0x0008) != 0) || (xs.Gamepad.sThumbLX >  18000);
    ps.btnA = (b & 0x1000) != 0;
    ps.btnB = (b & 0x2000) != 0;
}

static void FillJoy(const JoyInfoEx& ji, PadState& ps) {
    ps.connected = true;
    int dx = (int)ji.dwXpos - 32767;
    int dy = (int)ji.dwYpos - 32767;
    if (abs(dx) > 6000) ps.steer = -(float)dx / 32768.0f;
    bool bCross = (ji.dwButtons & 0x01) != 0;
    bool bCirc  = (ji.dwButtons & 0x02) != 0;
    bool bSq    = (ji.dwButtons & 0x04) != 0;
    bool bL2    = (ji.dwButtons & 0x40) != 0;
    bool bR2    = (ji.dwButtons & 0x80) != 0;
    bool zRT    = (ji.dwZpos < 24000);
    bool zLT    = (ji.dwZpos > 41000);
    bool rR2    = (ji.dwRpos > 42000) || (ji.dwVpos > 42000);
    ps.accel = bCross || bR2 || zRT || rR2;
    ps.brake = bCirc || bSq || bL2 || zLT;
    DWORD pov = ji.dwPOV;
    bool pValid = (pov != 0xFFFF && pov != 65535);
    ps.up   = (pValid && (pov >= 31500 || pov <= 4500)) || (dy < -18000);
    ps.rt   = (pValid && pov >= 4500  && pov <= 13500) || (dx >  18000);
    ps.dn   = (pValid && pov >= 13500 && pov <= 22500) || (dy >  18000);
    ps.lt   = (pValid && pov >= 22500 && pov <= 31500) || (dx < -18000);
    ps.btnA = bCross;
    ps.btnB = bCirc;
}

static PadState PollGamepad(ULONGLONG now) {
    PadState ps;
    if (g_xiSlot >= 0 && g_xinputGetState) {
        XInputState xs = {};
        if (g_xinputGetState((DWORD)g_xiSlot, &xs) == 0) { FillXInput(xs, ps); return ps; }
        g_xiSlot = -1;
    }
    if (g_joySlot >= 0 && g_joyGetPosEx) {
        JoyInfoEx ji = {}; ji.dwSize = sizeof(JoyInfoEx); ji.dwFlags = 0xFF;
        if (g_joyGetPosEx((UINT)g_joySlot, &ji) == 0) { FillJoy(ji, ps); return ps; }
        g_joySlot = -1;
    }
    // Only scan disconnected slots once every 2000 ms (prevents 33 FPS USB/HID stall!)
    if (now - g_lastPadScan < 2000) return ps;
    g_lastPadScan = now;

    if (g_xinputGetState) {
        for (DWORD i = 0; i < 4; i++) {
            XInputState xs = {};
            if (g_xinputGetState(i, &xs) == 0) { g_xiSlot = (int)i; FillXInput(xs, ps); return ps; }
        }
    }
    if (g_joyGetPosEx) {
        for (UINT j = 0; j < 4; j++) {
            JoyInfoEx ji = {}; ji.dwSize = sizeof(JoyInfoEx); ji.dwFlags = 0xFF;
            if (g_joyGetPosEx(j, &ji) == 0) { g_joySlot = (int)j; FillJoy(ji, ps); return ps; }
        }
    }
    return ps;
}

static PresentFn g_origPresent = nullptr;
static void** g_vtable = nullptr;
static HMODULE g_hMod = nullptr;

static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static ID3D11VertexShader* g_vs = nullptr;
static ID3D11PixelShader* g_ps = nullptr;
static ID3D11InputLayout* g_il = nullptr;
static ID3D11Buffer* g_vb = nullptr;
static ID3D11Buffer* g_cbColor = nullptr;
static ID3D11BlendState* g_blend = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static IDXGISwapChain* g_lastSwap = nullptr;
static ID3D11Texture2D* g_stageTex = nullptr;

static ID3D11VertexShader* g_vsMenu = nullptr;
static ID3D11PixelShader* g_psMenu = nullptr;
static ID3D11Buffer* g_vbMenu = nullptr;
static ID3D11InputLayout* g_ilMenu = nullptr;
static ID3D11Texture2D* g_menuTex = nullptr;
static ID3D11ShaderResourceView* g_menuSRV = nullptr;
static ID3D11SamplerState* g_menuSamp = nullptr;

static const int MENU_W = 460;
static const int MENU_H = 650;
static HDC g_memDC = nullptr;
static HBITMAP g_memBmp = nullptr;
static void* g_memBits = nullptr;
static HFONT g_fontTitle = nullptr;
static HFONT g_fontBody = nullptr;
static HFONT g_fontSmall = nullptr;

static UINT g_lastW = 0, g_lastH = 0;
static bool g_initFailed = false;

static const int MAX_DROPS = 2400;
static const int MAX_SPLASHES = 260;
static const int MAX_VERTS = (MAX_DROPS + MAX_SPLASHES + 4) * 6;

struct RainVert { float x, y, u, v, alpha, isSplash; };
struct MenuVert { float x, y, u, v; };
struct ColorCB  { float r, g, b, pad; };
struct Drop3D   { float x, y, z, speedVar, alphaVar; };
struct Splash3D { float x, y, z, age, maxAge; bool active; };

static Drop3D g_drops[MAX_DROPS];
static Splash3D g_splashes[MAX_SPLASHES];
static RainVert g_verts[MAX_VERTS];
static int g_splashCursor = 0;
static bool g_dropsInit = false;

static ULONGLONG g_prevTick = 0;
static float g_smoothSpeed = 0.0f;
static float g_steerSway = 0.0f;
static int g_frameCounter = 0;
static bool g_isBlackScreen = false;

static bool g_menuOpen = false;
static bool g_menuDirty = true;
static int g_selectedRow = 0;
static int g_draggingRow = -1;
static bool g_prevLMB = false;
static char g_statusToast[64] = "";
static float g_toastTimer = 0.0f;

static bool g_pF9=false, g_pF10=false, g_pF11=false, g_pF12=false;
static bool g_pUp=false, g_pDn=false, g_pLt=false, g_pRt=false, g_pEnt=false;

struct RainConfig {
    bool enabled = true;
    bool soundEnabled = true;
    bool splashesEnabled = true;
    bool hideOnLoading = true;
    int dropCount = 1650;
    float opacity = 0.48f;
    float fallSpeed = 26.0f;
    float maxDriveSpeed = 85.0f;
    float streakSeconds = 0.038f;
    float dropWidthPx = 1.65f;
    float windX = 0.0f;
    float fovDeg = 62.0f;
    float splashOpacity = 0.70f;
    float groundY = -2.15f;
    float colorR = 0.86f;
    float colorG = 0.91f;
    float colorB = 0.96f;
    float soundVolume = 0.75f;
};
static RainConfig g_cfg;
static char g_iniPath[MAX_PATH] = {};

static float Rand01(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return (float)((s >> 8) & 0x00FFFFFF) / 16777216.0f;
}
static uint32_t g_rng = 0x13579BDFu;

static void GetIniPath() {
    if (g_iniPath[0]) return;
    char modPath[MAX_PATH] = {};
    GetModuleFileNameA(g_hMod, modPath, MAX_PATH);
    char* slash = strrchr(modPath, '\\');
    if (slash) *(slash + 1) = '\0';
    sprintf_s(g_iniPath, "%sNFSMW2012_Rain.ini", modPath);
}

static float ReadIniFloat(const char* key, float defVal) {
    char buf[64] = {}, defBuf[64] = {};
    sprintf_s(defBuf, "%.3f", defVal);
    GetPrivateProfileStringA("Rain", key, defBuf, buf, sizeof(buf), g_iniPath);
    return (float)atof(buf);
}

static void SaveConfig() {
    GetIniPath();
    FILE* f = nullptr;
    if (fopen_s(&f, g_iniPath, "w") == 0 && f) {
        fprintf(f, "[Rain]\n");
        fprintf(f, "Enabled=%d\n", g_cfg.enabled ? 1 : 0);
        fprintf(f, "SoundEnabled=%d\n", g_cfg.soundEnabled ? 1 : 0);
        fprintf(f, "SplashesEnabled=%d\n", g_cfg.splashesEnabled ? 1 : 0);
        fprintf(f, "HideOnLoading=%d\n", g_cfg.hideOnLoading ? 1 : 0);
        fprintf(f, "DropCount=%d\n", g_cfg.dropCount);
        fprintf(f, "Opacity=%.2f\n", g_cfg.opacity);
        fprintf(f, "FallSpeed=%.2f\n", g_cfg.fallSpeed);
        fprintf(f, "MaxDriveSpeed=%.2f\n", g_cfg.maxDriveSpeed);
        fprintf(f, "StreakSeconds=%.3f\n", g_cfg.streakSeconds);
        fprintf(f, "DropWidthPx=%.2f\n", g_cfg.dropWidthPx);
        fprintf(f, "WindX=%.2f\n", g_cfg.windX);
        fprintf(f, "FovDegrees=%.1f\n", g_cfg.fovDeg);
        fprintf(f, "SplashOpacity=%.2f\n", g_cfg.splashOpacity);
        fprintf(f, "GroundY=%.2f\n", g_cfg.groundY);
        fprintf(f, "ColorR=%.2f\n", g_cfg.colorR);
        fprintf(f, "ColorG=%.2f\n", g_cfg.colorG);
        fprintf(f, "ColorB=%.2f\n", g_cfg.colorB);
        fprintf(f, "SoundVolume=%.2f\n", g_cfg.soundVolume);
        fclose(f);
    }
    sprintf_s(g_statusToast, "Saved to NFSMW2012_Rain.ini!");
    g_toastTimer = 2.0f;
    g_menuDirty = true;
}

static void LoadOrCreateConfig() {
    GetIniPath();
    if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES) SaveConfig();
    g_cfg.enabled = GetPrivateProfileIntA("Rain", "Enabled", 1, g_iniPath) != 0;
    g_cfg.soundEnabled = GetPrivateProfileIntA("Rain", "SoundEnabled", 1, g_iniPath) != 0;
    g_cfg.splashesEnabled = GetPrivateProfileIntA("Rain", "SplashesEnabled", 1, g_iniPath) != 0;
    g_cfg.hideOnLoading = GetPrivateProfileIntA("Rain", "HideOnLoading", 1, g_iniPath) != 0;
    g_cfg.dropCount = GetPrivateProfileIntA("Rain", "DropCount", 1650, g_iniPath);
    if (g_cfg.dropCount < 100) g_cfg.dropCount = 100;
    if (g_cfg.dropCount > MAX_DROPS) g_cfg.dropCount = MAX_DROPS;
    g_cfg.opacity = ReadIniFloat("Opacity", 0.48f);
    g_cfg.fallSpeed = ReadIniFloat("FallSpeed", 26.0f);
    g_cfg.maxDriveSpeed = ReadIniFloat("MaxDriveSpeed", 85.0f);
    g_cfg.streakSeconds = ReadIniFloat("StreakSeconds", 0.038f);
    g_cfg.dropWidthPx = ReadIniFloat("DropWidthPx", 1.65f);
    g_cfg.windX = ReadIniFloat("WindX", 0.0f);
    g_cfg.fovDeg = ReadIniFloat("FovDegrees", 62.0f);
    g_cfg.splashOpacity = ReadIniFloat("SplashOpacity", 0.70f);
    g_cfg.groundY = ReadIniFloat("GroundY", -2.15f);
    g_cfg.colorR = ReadIniFloat("ColorR", 0.86f);
    g_cfg.colorG = ReadIniFloat("ColorG", 0.91f);
    g_cfg.colorB = ReadIniFloat("ColorB", 0.96f);
    g_cfg.soundVolume = ReadIniFloat("SoundVolume", 0.75f);
    g_menuDirty = true;
}

static void ResetDefaults() {
    g_cfg.dropCount = 1650; g_cfg.opacity = 0.48f; g_cfg.fallSpeed = 26.0f;
    g_cfg.maxDriveSpeed = 85.0f; g_cfg.streakSeconds = 0.038f; g_cfg.dropWidthPx = 1.65f;
    g_cfg.windX = 0.0f; g_cfg.fovDeg = 62.0f; g_cfg.splashOpacity = 0.70f;
    g_cfg.groundY = -2.15f; g_cfg.colorR = 0.86f; g_cfg.colorG = 0.91f; g_cfg.colorB = 0.96f;
    g_cfg.soundVolume = 0.75f;
    sprintf_s(g_statusToast, "Reset to Defaults");
    g_toastTimer = 2.0f;
    g_menuDirty = true;
}

static const char* g_hlsl = R"(
cbuffer ColorCB : register(b0) { float4 rainColor; };
struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; float alpha : COLOR0; float isSplash : TEXCOORD1; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float alpha : COLOR0; float isSplash : TEXCOORD1; };
VSOut VS_Main(VSIn i) {
    VSOut o; o.pos = float4(i.pos, 0.0, 1.0); o.uv = i.uv; o.alpha = i.alpha; o.isSplash = i.isSplash; return o;
}
float4 PS_Main(VSOut i) : SV_Target {
    if (i.isSplash > 1.5) {
        // Software cursor dot when F10 menu is open
        float r = length(i.uv * 2.0 - 1.0);
        return float4(1.0, 0.55, 0.15, smoothstep(0.95, 0.55, r));
    }
    if (i.isSplash > 0.5) {
        // Crisp upward V-crown micro-splash on wet asphalt
        float cx = i.uv.x * 2.0 - 1.0;
        float h = 1.0 - i.uv.y;
        float jetC = smoothstep(0.20, 0.0, abs(cx)) * smoothstep(1.0, 0.15, h) * smoothstep(0.0, 0.22, h);
        float jetL = smoothstep(0.18, 0.0, abs(cx + 0.52 * h)) * smoothstep(0.88, 0.12, h) * smoothstep(0.04, 0.24, h);
        float jetR = smoothstep(0.18, 0.0, abs(cx - 0.52 * h)) * smoothstep(0.88, 0.12, h) * smoothstep(0.04, 0.24, h);
        float base = smoothstep(0.70, 0.0, abs(cx)) * smoothstep(0.26, 0.0, h);
        float crown = saturate(jetC * 0.90 + jetL + jetR + base * 0.85);
        return float4(rainColor.rgb, crown * i.alpha);
    }
    float across = smoothstep(0.0, 0.75, 1.0 - abs(i.uv.x * 2.0 - 1.0));
    float along = smoothstep(0.0, 0.65, i.uv.y) * smoothstep(1.0, 0.88, i.uv.y);
    return float4(rainColor.rgb, across * (0.20 + 0.80 * along) * i.alpha);
}
)";

static const char* g_hlslMenu = R"(
Texture2D texMenu : register(t0);
SamplerState sampMenu : register(s0);
struct VSIn  { float2 pos : POSITION; float2 uv : TEXCOORD0; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut VS_Menu(VSIn i) { VSOut o; o.pos = float4(i.pos, 0.0, 1.0); o.uv = i.uv; return o; }
float4 PS_Menu(VSOut i) : SV_Target { return texMenu.Sample(sampMenu, i.uv); }
)";

static void InitDrops() {
    for (int i = 0; i < MAX_DROPS; i++) {
        g_drops[i].x = (Rand01(g_rng) * 2.0f - 1.0f) * 22.0f;
        g_drops[i].y = (Rand01(g_rng) * 2.0f - 1.0f) * 12.0f + 2.0f;
        g_drops[i].z = 1.8f + Rand01(g_rng) * 34.0f;
        g_drops[i].speedVar = 0.84f + Rand01(g_rng) * 0.34f;
        g_drops[i].alphaVar = 0.45f + Rand01(g_rng) * 0.55f;
    }
    memset(g_splashes, 0, sizeof(g_splashes));
    g_dropsInit = true;
}

static void SpawnSplash(float x, float y, float z) {
    Splash3D& sp = g_splashes[g_splashCursor];
    g_splashCursor = (g_splashCursor + 1) % MAX_SPLASHES;
    sp.x = x; sp.y = y; sp.z = z;
    sp.age = 0.0f;
    sp.maxAge = 0.22f + Rand01(g_rng) * 0.14f;
    sp.active = true;
}

enum RowType { RT_TOGGLE, RT_SLIDER };
struct MenuItem { const char* label; RowType type; float minV, maxV, stepV; };
static const int NUM_ROWS = 18;
static const MenuItem g_items[NUM_ROWS] = {
    { "Rain Enabled (F9)",   RT_TOGGLE,  0, 1, 1 },
    { "Sound Enabled",       RT_TOGGLE,  0, 1, 1 },
    { "Road Splashes",       RT_TOGGLE,  0, 1, 1 },
    { "Hide On Loading",     RT_TOGGLE,  0, 1, 1 },
    { "Drop Count",          RT_SLIDER,  100.0f, 2400.0f, 50.0f },
    { "Opacity",             RT_SLIDER,  0.05f,  1.00f,   0.05f },
    { "Fall Speed (Stand)",  RT_SLIDER,  5.0f,   55.0f,   1.0f },
    { "3D Speed (Drive)",    RT_SLIDER,  15.0f,  130.0f,  5.0f },
    { "Streak Length",       RT_SLIDER,  0.010f, 0.100f,  0.004f },
    { "Drop Width (px)",     RT_SLIDER,  0.8f,   4.5f,    0.1f },
    { "Wind Angle (X)",      RT_SLIDER, -15.0f,  15.0f,   0.5f },
    { "3D FOV",              RT_SLIDER,  35.0f,  95.0f,   1.0f },
    { "Splash Opacity",      RT_SLIDER,  0.00f,  1.50f,   0.05f },
    { "Ground Level (Y)",    RT_SLIDER, -4.00f, -0.50f,   0.05f },
    { "Color Red",           RT_SLIDER,  0.00f,  1.00f,   0.04f },
    { "Color Green",         RT_SLIDER,  0.00f,  1.00f,   0.04f },
    { "Color Blue",          RT_SLIDER,  0.00f,  1.00f,   0.04f },
    { "Sound Volume",        RT_SLIDER,  0.00f,  1.00f,   0.05f }
};

static float GetSliderVal(int row) {
    switch (row) {
        case 4:  return (float)g_cfg.dropCount;
        case 5:  return g_cfg.opacity;
        case 6:  return g_cfg.fallSpeed;
        case 7:  return g_cfg.maxDriveSpeed;
        case 8:  return g_cfg.streakSeconds;
        case 9:  return g_cfg.dropWidthPx;
        case 10: return g_cfg.windX;
        case 11: return g_cfg.fovDeg;
        case 12: return g_cfg.splashOpacity;
        case 13: return g_cfg.groundY;
        case 14: return g_cfg.colorR;
        case 15: return g_cfg.colorG;
        case 16: return g_cfg.colorB;
        case 17: return g_cfg.soundVolume;
        default: return 0.0f;
    }
}

static void SetSliderVal(int row, float v) {
    const MenuItem& m = g_items[row];
    if (v < m.minV) v = m.minV;
    if (v > m.maxV) v = m.maxV;
    switch (row) {
        case 4:  g_cfg.dropCount = (int)(v + 0.5f); break;
        case 5:  g_cfg.opacity = v; break;
        case 6:  g_cfg.fallSpeed = v; break;
        case 7:  g_cfg.maxDriveSpeed = v; break;
        case 8:  g_cfg.streakSeconds = v; break;
        case 9:  g_cfg.dropWidthPx = v; break;
        case 10: g_cfg.windX = v; break;
        case 11: g_cfg.fovDeg = v; break;
        case 12: g_cfg.splashOpacity = v; break;
        case 13: g_cfg.groundY = v; break;
        case 14: g_cfg.colorR = v; break;
        case 15: g_cfg.colorG = v; break;
        case 16: g_cfg.colorB = v; break;
        case 17: g_cfg.soundVolume = v; break;
    }
    g_menuDirty = true;
}

static void FillRectARGB(int x0, int y0, int x1, int y1, uint32_t argb) {
    if (!g_memBits) return;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > MENU_W) x1 = MENU_W; if (y1 > MENU_H) y1 = MENU_H;
    uint32_t* p = (uint32_t*)g_memBits;
    for (int y = y0; y < y1; y++) {
        uint32_t* row = p + y * MENU_W;
        for (int x = x0; x < x1; x++) row[x] = argb;
    }
}

static void RedrawMenuTexture() {
    if (!g_memDC || !g_memBits || !g_menuTex) return;
    FillRectARGB(0, 0, MENU_W, MENU_H, 0xE60E131B);
    FillRectARGB(0, 0, MENU_W, 46, 0xF0151C28);
    FillRectARGB(0, 44, MENU_W, 46, 0xFFFF7A1A);
    FillRectARGB(0, 0, MENU_W, 2, 0xFF2D3A4F);
    FillRectARGB(0, MENU_H - 2, MENU_W, MENU_H, 0xFF2D3A4F);
    FillRectARGB(0, 0, 2, MENU_H, 0xFF2D3A4F);
    FillRectARGB(MENU_W - 2, 0, MENU_W, MENU_H, 0xFF2D3A4F);

    SetBkMode(g_memDC, TRANSPARENT);
    SelectObject(g_memDC, g_fontTitle);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    RECT tr = { 16, 10, MENU_W - 80, 40 };
    DrawTextA(g_memDC, "RAIN VFX STUDIO  [F10]", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    uint8_t cr = (uint8_t)(g_cfg.colorR * 255.0f);
    uint8_t cg = (uint8_t)(g_cfg.colorG * 255.0f);
    uint8_t cb = (uint8_t)(g_cfg.colorB * 255.0f);
    FillRectARGB(MENU_W - 56, 12, MENU_W - 16, 34, 0xFF000000 | (cr << 16) | (cg << 8) | cb);

    int startY = 56, rowH = 29;
    for (int i = 0; i < NUM_ROWS; i++) {
        int y = startY + i * rowH;
        bool sel = (i == g_selectedRow);
        if (sel) FillRectARGB(8, y, MENU_W - 8, y + rowH - 2, 0xFF1D283A);

        SelectObject(g_memDC, g_fontBody);
        SetTextColor(g_memDC, sel ? RGB(255, 165, 70) : RGB(215, 224, 236));
        RECT lr = { 16, y, 195, y + rowH - 2 };
        DrawTextA(g_memDC, g_items[i].label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (g_items[i].type == RT_TOGGLE) {
            bool val = (i == 0) ? g_cfg.enabled : (i == 1) ? g_cfg.soundEnabled : (i == 2) ? g_cfg.splashesEnabled : g_cfg.hideOnLoading;
            int bx = 210;
            FillRectARGB(bx, y + 4, bx + 54, y + rowH - 6, val ? 0xFFFF7A1A : 0xFF2B3444);
            SelectObject(g_memDC, g_fontSmall);
            SetTextColor(g_memDC, RGB(255, 255, 255));
            RECT br = { bx, y + 4, bx + 54, y + rowH - 6 };
            DrawTextA(g_memDC, val ? "ON" : "OFF", -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            float v = GetSliderVal(i);
            float t = (v - g_items[i].minV) / (g_items[i].maxV - g_items[i].minV);
            if (t < 0.0f) t = 0.0f; if (t > 1.0f) t = 1.0f;
            int sx = 200, sw = 180;
            FillRectARGB(sx, y + 10, sx + sw, y + 17, 0xFF283344);
            int fillW = (int)(sw * t);
            FillRectARGB(sx, y + 10, sx + fillW, y + 17, 0xFFFF7A1A);
            FillRectARGB(sx + fillW - 3, y + 6, sx + fillW + 3, y + 21, 0xFFFFFFFF);

            char vbuf[32];
            if (i == 4) sprintf_s(vbuf, "%d", g_cfg.dropCount);
            else if (i == 8) sprintf_s(vbuf, "%.3f", v);
            else sprintf_s(vbuf, "%.2f", v);
            SelectObject(g_memDC, g_fontSmall);
            SetTextColor(g_memDC, RGB(230, 238, 248));
            RECT vr = { sx + sw + 8, y, MENU_W - 12, y + rowH - 2 };
            DrawTextA(g_memDC, vbuf, -1, &vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    int by = MENU_H - 62;
    FillRectARGB(16, by, 224, by + 28, 0xFFFF7A1A);
    FillRectARGB(236, by, MENU_W - 16, by + 28, 0xFF2A364B);
    SelectObject(g_memDC, g_fontBody);
    SetTextColor(g_memDC, RGB(255, 255, 255));
    RECT b1 = { 16, by, 224, by + 28 }, b2 = { 236, by, MENU_W - 16, by + 28 };
    DrawTextA(g_memDC, "Save .INI [F12]", -1, &b1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextA(g_memDC, "Reset Default", -1, &b2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(g_memDC, g_fontSmall);
    SetTextColor(g_memDC, (g_toastTimer > 0.0f) ? RGB(110, 240, 140) : RGB(155, 172, 195));
    RECT fr = { 16, MENU_H - 28, MENU_W - 16, MENU_H - 6 };
    char footer[96];
    if (g_toastTimer > 0.0f) sprintf_s(footer, "%s", g_statusToast);
    else sprintf_s(footer, "Drive: %d%% (%s) | Keys/Pad/Mouse | F10 Close", (int)(g_smoothSpeed * 100.0f + 0.5f), g_pad.connected ? "Pad" : "Key");
    DrawTextA(g_memDC, footer, -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    uint32_t* px = (uint32_t*)g_memBits;
    for (int i = 0; i < MENU_W * MENU_H; i++) {
        if ((px[i] >> 24) == 0) px[i] |= 0xFF000000;
    }

    D3D11_MAPPED_SUBRESOURCE ms = {};
    if (SUCCEEDED(g_ctx->Map(g_menuTex, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        for (int row = 0; row < MENU_H; row++)
            memcpy((uint8_t*)ms.pData + row * ms.RowPitch, (uint8_t*)g_memBits + row * MENU_W * 4, MENU_W * 4);
        g_ctx->Unmap(g_menuTex, 0);
    }
    g_menuDirty = false;
}

static void InitRainPipeline(IDXGISwapChain* sc, UINT w, UINT h) {
    if (g_initFailed) return;
    if (g_lastSwap != sc || g_lastW != w || g_lastH != h) {
        if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
        g_lastSwap = sc; g_lastW = w; g_lastH = h;
    }
    if (!g_dev) {
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_dev)) || !g_dev) {
            g_initFailed = true; return;
        }
        g_dev->GetImmediateContext(&g_ctx);
        ID3DBlob* vsb = nullptr, *psb = nullptr;
        if (FAILED(D3DCompile(g_hlsl, strlen(g_hlsl), nullptr, nullptr, nullptr, "VS_Main", "vs_4_0", 0, 0, &vsb, nullptr)) || !vsb) {
            g_initFailed = true; return;
        }
        g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs);
        D3D11_INPUT_ELEMENT_DESC ied[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32_FLOAT,    0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,    0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 }
        };
        g_dev->CreateInputLayout(ied, 4, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_il);
        vsb->Release();

        if (FAILED(D3DCompile(g_hlsl, strlen(g_hlsl), nullptr, nullptr, nullptr, "PS_Main", "ps_4_0", 0, 0, &psb, nullptr)) || !psb) {
            g_initFailed = true; return;
        }
        g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps);
        psb->Release();

        if (SUCCEEDED(D3DCompile(g_hlslMenu, strlen(g_hlslMenu), nullptr, nullptr, nullptr, "VS_Menu", "vs_4_0", 0, 0, &vsb, nullptr)) && vsb) {
            g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vsMenu);
            D3D11_INPUT_ELEMENT_DESC mied[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 }
            };
            g_dev->CreateInputLayout(mied, 2, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_ilMenu);
            vsb->Release();
        }
        if (SUCCEEDED(D3DCompile(g_hlslMenu, strlen(g_hlslMenu), nullptr, nullptr, nullptr, "PS_Menu", "ps_4_0", 0, 0, &psb, nullptr)) && psb) {
            g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_psMenu);
            psb->Release();
        }

        D3D11_BUFFER_DESC vbd = { sizeof(RainVert) * MAX_VERTS, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        g_dev->CreateBuffer(&vbd, nullptr, &g_vb);
        D3D11_BUFFER_DESC mvbd = { sizeof(MenuVert) * 6, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        g_dev->CreateBuffer(&mvbd, nullptr, &g_vbMenu);
        D3D11_BUFFER_DESC cbd = { sizeof(ColorCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        g_dev->CreateBuffer(&cbd, nullptr, &g_cbColor);

        D3D11_BLEND_DESC bld = {};
        bld.RenderTarget[0].BlendEnable = TRUE;
        bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        g_dev->CreateBlendState(&bld, &g_blend);

        D3D11_TEXTURE2D_DESC mtd = { (UINT)MENU_W, (UINT)MENU_H, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0 };
        if (SUCCEEDED(g_dev->CreateTexture2D(&mtd, nullptr, &g_menuTex)) && g_menuTex)
            g_dev->CreateShaderResourceView(g_menuTex, nullptr, &g_menuSRV);

        D3D11_SAMPLER_DESC sdSamp = {};
        sdSamp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sdSamp.AddressU = sdSamp.AddressV = sdSamp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        g_dev->CreateSamplerState(&sdSamp, &g_menuSamp);

        D3D11_TEXTURE2D_DESC std = { 1, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0 };
        g_dev->CreateTexture2D(&std, nullptr, &g_stageTex);

        HDC screenDC = GetDC(nullptr);
        g_memDC = CreateCompatibleDC(screenDC);
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = MENU_W;
        bmi.bmiHeader.biHeight = -MENU_H;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        g_memBmp = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &g_memBits, nullptr, 0);
        SelectObject(g_memDC, g_memBmp);
        ReleaseDC(nullptr, screenDC);

        g_fontTitle = CreateFontA(18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        g_fontBody  = CreateFontA(15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
        g_fontSmall = CreateFontA(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");

        g_prevTick = GetTickCount64();
        InitDrops();
        g_menuDirty = true;
    }
    if (!g_rtv && g_dev) {
        ID3D11Texture2D* bb = nullptr;
        if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) {
            g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
            bb->Release();
        }
    }
}

static bool EdgeKey(int vk, bool& prev) {
    bool cur = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool fired = cur && !prev;
    prev = cur;
    return fired;
}

static void HandleMenuInput(HWND hwnd, float dt) {
    if (g_toastTimer > 0.0f) {
        g_toastTimer -= dt;
        if (g_toastTimer <= 0.0f) g_menuDirty = true;
    }
    if (!g_menuOpen) return;

    bool pUp = EdgeBool(g_pad.up, g_padUp);
    bool pDn = EdgeBool(g_pad.dn, g_padDn);
    bool pLt = EdgeBool(g_pad.lt, g_padLt);
    bool pRt = EdgeBool(g_pad.rt, g_padRt);
    bool pA  = EdgeBool(g_pad.btnA, g_padA);
    bool pB  = EdgeBool(g_pad.btnB, g_padB);

    if (pB) { g_menuOpen = false; g_menuDirty = true; return; }
    if (EdgeKey(VK_UP, g_pUp) || pUp)   { g_selectedRow = (g_selectedRow - 1 + NUM_ROWS) % NUM_ROWS; g_menuDirty = true; }
    if (EdgeKey(VK_DOWN, g_pDn) || pDn) { g_selectedRow = (g_selectedRow + 1) % NUM_ROWS; g_menuDirty = true; }
    bool lt = EdgeKey(VK_LEFT, g_pLt) || pLt;
    bool rt = EdgeKey(VK_RIGHT, g_pRt) || pRt;
    bool ent = EdgeKey(VK_RETURN, g_pEnt) || pA;
    const MenuItem& cur = g_items[g_selectedRow];
    if (cur.type == RT_TOGGLE && (lt || rt || ent)) {
        if (g_selectedRow == 0) g_cfg.enabled = !g_cfg.enabled;
        else if (g_selectedRow == 1) g_cfg.soundEnabled = !g_cfg.soundEnabled;
        else if (g_selectedRow == 2) g_cfg.splashesEnabled = !g_cfg.splashesEnabled;
        else if (g_selectedRow == 3) g_cfg.hideOnLoading = !g_cfg.hideOnLoading;
        g_menuDirty = true;
    } else if (cur.type == RT_SLIDER && (lt || rt)) {
        SetSliderVal(g_selectedRow, GetSliderVal(g_selectedRow) + (rt ? cur.stepV : -cur.stepV));
    }

    int panelX = 28, panelY = 60;
    POINT pt;
    if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
        bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool lmbDown = lmb && !g_prevLMB;
        g_prevLMB = lmb;
        if (!lmb) g_draggingRow = -1;

        int mx = pt.x - panelX, my = pt.y - panelY;
        if (mx >= 0 && mx < MENU_W && my >= 0 && my < MENU_H && lmbDown) {
            int startY = 56, rowH = 29;
            int row = (my - startY) / rowH;
            if (my >= startY && row >= 0 && row < NUM_ROWS) {
                g_selectedRow = row;
                if (g_items[row].type == RT_TOGGLE) {
                    if (row == 0) g_cfg.enabled = !g_cfg.enabled;
                    else if (row == 1) g_cfg.soundEnabled = !g_cfg.soundEnabled;
                    else if (row == 2) g_cfg.splashesEnabled = !g_cfg.splashesEnabled;
                    else if (row == 3) g_cfg.hideOnLoading = !g_cfg.hideOnLoading;
                } else if (g_items[row].type == RT_SLIDER) {
                    g_draggingRow = row;
                }
                g_menuDirty = true;
            }
            int by = MENU_H - 62;
            if (my >= by && my <= by + 28) {
                if (mx >= 16 && mx <= 224) SaveConfig();
                else if (mx >= 236 && mx <= MENU_W - 16) { ResetDefaults(); }
            }
        }
        if (lmb && g_draggingRow >= 4 && g_draggingRow < NUM_ROWS) {
            int sx = 200, sw = 180;
            float t = (float)(mx - sx) / (float)sw;
            if (t < 0.0f) t = 0.0f; if (t > 1.0f) t = 1.0f;
            const MenuItem& m = g_items[g_draggingRow];
            SetSliderVal(g_draggingRow, m.minV + t * (m.maxV - m.minV));
        }
    }
}

static BYTE* g_wavMem = nullptr;
static bool  g_audioPlaying = false;
static int   g_audioLastVol = -1;
static ULONGLONG g_audioLastToggle = 0;

static void LoadRainWavAsync() {
    char exeDir[MAX_PATH] = {}, asiDir[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exeDir, MAX_PATH);
    char* s1 = strrchr(exeDir, '\\'); if (s1) *(s1 + 1) = '\0';
    GetModuleFileNameA(g_hMod, asiDir, MAX_PATH);
    char* s2 = strrchr(asiDir, '\\'); if (s2) *(s2 + 1) = '\0';

    const char* rels[] = {
        "SOUND\\01000000000079D5.wav",
        "SOUND\\STREAMS\\01000000000079D5.wav",
        "01000000000079D5.wav",
        "SOUND\\STREAMS\\31189.wav",
        "31189.wav",
        "rain.wav"
    };
    for (int pass = 0; pass < 2 && !g_wavMem; pass++) {
        const char* base = (pass == 0) ? exeDir : asiDir;
        for (int r = 0; r < 6; r++) {
            char cand[MAX_PATH] = {};
            sprintf_s(cand, "%s%s", base, rels[r]);
            FILE* f = nullptr;
            if (fopen_s(&f, cand, "rb") == 0 && f) {
                fseek(f, 0, SEEK_END);
                long sz = ftell(f);
                fseek(f, 0, SEEK_SET);
                if (sz > 44 && sz < 32 * 1024 * 1024) {
                    BYTE* buf = (BYTE*)malloc((size_t)sz);
                    if (buf && fread(buf, 1, (size_t)sz, f) == (size_t)sz) {
                        g_wavMem = buf;
                    } else {
                        free(buf);
                    }
                }
                fclose(f);
                if (g_wavMem) break;
            }
        }
    }
}

static void UpdateRainAudio(bool shouldPlay) {
    if (!g_playSoundA || !g_wavMem) return;

    int v16 = (int)(g_cfg.soundVolume * 65535.0f + 0.5f);
    if (v16 < 0) v16 = 0;
    if (v16 > 65535) v16 = 65535;
    if (v16 != g_audioLastVol && g_waveOutSetVol) {
        DWORD stereoVol = ((DWORD)v16 & 0xFFFF) | (((DWORD)v16 & 0xFFFF) << 16);
        g_waveOutSetVol(nullptr, stereoVol);
        g_audioLastVol = v16;
    }

    if (shouldPlay != g_audioPlaying) {
        ULONGLONG now = GetTickCount64();
        if (now - g_audioLastToggle < 400) return; // debounce state flips
        g_audioLastToggle = now;
        if (shouldPlay) {
            // SND_MEMORY (0x04) | SND_ASYNC (0x01) | SND_LOOP (0x08) | SND_NODEFAULT (0x02) = 0x0F
            g_playSoundA((LPCSTR)g_wavMem, nullptr, 0x000F);
            g_audioPlaying = true;
        } else {
            g_playSoundA(nullptr, nullptr, 0);
            g_audioPlaying = false;
        }
    }
}

static HRESULT STDMETHODCALLTYPE HookedPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (EdgeKey(VK_F9, g_pF9))   { g_cfg.enabled = !g_cfg.enabled; g_menuDirty = true; }
    if (EdgeKey(VK_F10, g_pF10)) { g_menuOpen = !g_menuOpen; g_menuDirty = true; }
    if (EdgeKey(VK_F11, g_pF11)) { LoadOrCreateConfig(); sprintf_s(g_statusToast, "Reloaded .INI"); g_toastTimer = 2.0f; g_menuDirty = true; }
    if (EdgeKey(VK_F12, g_pF12)) { SaveConfig(); }

    // Zero-overhead bypass when rain is disabled (F9) and menu is closed (F10)
    if (!g_cfg.enabled && !g_menuOpen) {
        UpdateRainAudio(false);
        return g_origPresent(sc, sync, flags);
    }

    ULONGLONG now = GetTickCount64();
    float dt = (g_prevTick > 0) ? (float)(now - g_prevTick) * 0.001f : 0.016f;
    if (dt > 0.08f) dt = 0.08f;
    g_prevTick = now;

    // Poll universal gamepad (XInput slots 0..3 + WinMM DirectInput fallback)
    g_pad = PollGamepad(now);

    bool accel = ((GetAsyncKeyState('W') & 0x8000) != 0) || ((GetAsyncKeyState(VK_UP) & 0x8000) != 0) || g_pad.accel;
    bool brake = ((GetAsyncKeyState('S') & 0x8000) != 0) || ((GetAsyncKeyState(VK_DOWN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) || g_pad.brake;
    if (accel) g_smoothSpeed += dt * 0.45f;
    else if (brake) g_smoothSpeed -= dt * 1.25f;
    else g_smoothSpeed -= dt * 0.28f;
    if (g_smoothSpeed < 0.0f) g_smoothSpeed = 0.0f;
    if (g_smoothSpeed > 1.0f) g_smoothSpeed = 1.0f;

    float easedSpeed = g_smoothSpeed * g_smoothSpeed * (3.0f - 2.0f * g_smoothSpeed);

    float targetSway = g_pad.steer;
    if ((GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState(VK_LEFT) & 0x8000)) targetSway += 1.0f;
    if ((GetAsyncKeyState('D') & 0x8000) || (GetAsyncKeyState(VK_RIGHT) & 0x8000)) targetSway -= 1.0f;
    g_steerSway += (targetSway * easedSpeed * 12.0f - g_steerSway) * (dt * 4.5f);

    DXGI_SWAP_CHAIN_DESC sd = {};
    if (SUCCEEDED(sc->GetDesc(&sd)) && sd.BufferDesc.Width > 0 && sd.BufferDesc.Height > 0) {
        if (GetForegroundWindow() != sd.OutputWindow) {
            UpdateRainAudio(false);
            return g_origPresent(sc, sync, flags);
        }

        InitRainPipeline(sc, sd.BufferDesc.Width, sd.BufferDesc.Height);
        HandleMenuInput(sd.OutputWindow, dt);
        if (g_menuOpen && (g_frameCounter % 10 == 0)) g_menuDirty = true;

        if (g_cfg.enabled && g_cfg.hideOnLoading && g_ctx && g_stageTex && (++g_frameCounter % 12 == 0)) {
            D3D11_MAPPED_SUBRESOURCE ms = {};
            if (SUCCEEDED(g_ctx->Map(g_stageTex, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms))) {
                uint8_t* px = (uint8_t*)ms.pData;
                g_isBlackScreen = (px[0] + px[1] + px[2]) < 14;
                g_ctx->Unmap(g_stageTex, 0);
            }
            ID3D11Texture2D* bb = nullptr;
            if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) {
                D3D11_TEXTURE2D_DESC bbd = {};
                bb->GetDesc(&bbd);
                if (bbd.Format == DXGI_FORMAT_R8G8B8A8_UNORM || bbd.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
                    D3D11_BOX box = { sd.BufferDesc.Width / 2, sd.BufferDesc.Height / 2, 0,
                                      sd.BufferDesc.Width / 2 + 1, sd.BufferDesc.Height / 2 + 1, 1 };
                    g_ctx->CopySubresourceRegion(g_stageTex, 0, 0, 0, 0, bb, 0, &box);
                }
                bb->Release();
            }
        }

        float w = (float)sd.BufferDesc.Width;
        float h = (float)sd.BufferDesc.Height;

        ID3D11RenderTargetView* oldRTV = nullptr;
        ID3D11DepthStencilView* oldDSV = nullptr;
        ID3D11BlendState* oldBlend = nullptr;
        FLOAT oldFactor[4] = {}; UINT oldMask = 0;
        bool savedState = false;

        bool rainVis = g_cfg.enabled && !(g_cfg.hideOnLoading && g_isBlackScreen);
        UpdateRainAudio(rainVis && g_cfg.soundEnabled && g_cfg.soundVolume > 0.01f);
        if (rainVis && g_ctx && g_rtv && g_vs && g_ps && g_il && g_vb && g_cbColor && g_blend && g_dropsInit) {
            float aspect = w / h;
            float tanHalfFov = tanf(g_cfg.fovDeg * 0.5f * 3.14159265f / 180.0f);
            float projY = 1.0f / tanHalfFov;
            float projX = projY / aspect;

            // Flatten vertical velocity & boost radial Z velocity when driving so speed transition is dramatic!
            float vz = easedSpeed * g_cfg.maxDriveSpeed;
            float vyBase = -g_cfg.fallSpeed * (1.0f - 0.65f * easedSpeed);
            float vxBase = g_steerSway + g_cfg.windX * (1.0f - 0.5f * easedSpeed);
            float streakSec = g_cfg.streakSeconds * (1.0f + 0.85f * easedSpeed);

            int vCount = 0;
            for (int i = 0; i < g_cfg.dropCount; i++) {
                Drop3D& d = g_drops[i];
                float vy = vyBase * d.speedVar;
                float vzDrop = -vz * d.speedVar;
                d.x += vxBase * dt;
                d.y += vy * dt;
                d.z += vzDrop * dt;

                if (d.y <= g_cfg.groundY) {
                    if (g_cfg.splashesEnabled && fabsf(d.x) < 10.0f && d.z > 3.5f && d.z < 24.0f) {
                        if (!(fabsf(d.x) < 1.35f && d.z < 6.8f)) SpawnSplash(d.x, g_cfg.groundY, d.z);
                    }
                    d.y += 16.0f + Rand01(g_rng) * 4.0f;
                }
                if (d.y > 14.0f) d.y -= 16.0f;
                if (d.z < 1.5f) {
                    d.z += 34.0f;
                    d.x = (Rand01(g_rng) * 2.0f - 1.0f) * 22.0f;
                    d.y = (Rand01(g_rng) * 2.0f - 1.0f) * 8.0f + 4.0f;
                }
                if (d.x < -22.0f) d.x += 44.0f;
                if (d.x >  22.0f) d.x -= 44.0f;

                float x0 = d.x, y0 = d.y, z0 = d.z;
                float x1 = d.x - vxBase * streakSec;
                float y1 = d.y - vy * streakSec;
                float z1 = d.z - vzDrop * streakSec;
                if (z1 < 0.8f) z1 = 0.8f;

                float sx0 = (x0 / z0) * projX, sy0 = (y0 / z0) * projY;
                float sx1 = (x1 / z1) * projX, sy1 = (y1 / z1) * projY;
                if ((sx0 < -1.1f && sx1 < -1.1f) || (sx0 > 1.1f && sx1 > 1.1f)) continue;
                if ((sy0 < -1.1f && sy1 < -1.1f) || (sy0 > 1.1f && sy1 > 1.1f)) continue;

                float dx = (sx0 - sx1) * w * 0.5f;
                float dy = (sy0 - sy1) * h * 0.5f;
                float len = sqrtf(dx * dx + dy * dy);
                if (len < 1.0f) { dy = -1.0f; dx = 0.0f; len = 1.0f; }
                float nx = (-dy / len) * (g_cfg.dropWidthPx / w);
                float ny = (dx / len)  * (g_cfg.dropWidthPx / h);

                float depthFade = 1.0f - (z0 - 1.5f) / 35.0f;
                if (depthFade < 0.15f) depthFade = 0.15f;
                float a = g_cfg.opacity * d.alphaVar * depthFade;
                if (a > 0.90f) a = 0.90f;

                RainVert vTL = { sx1 - nx, sy1 - ny, 0.0f, 0.0f, a, 0.0f };
                RainVert vTR = { sx1 + nx, sy1 + ny, 1.0f, 0.0f, a, 0.0f };
                RainVert vBL = { sx0 - nx, sy0 - ny, 0.0f, 1.0f, a, 0.0f };
                RainVert vBR = { sx0 + nx, sy0 + ny, 1.0f, 1.0f, a, 0.0f };
                g_verts[vCount++] = vTL; g_verts[vCount++] = vTR; g_verts[vCount++] = vBR;
                g_verts[vCount++] = vTL; g_verts[vCount++] = vBR; g_verts[vCount++] = vBL;
            }

            if (g_cfg.splashesEnabled) {
                for (int i = 0; i < MAX_SPLASHES; i++) {
                    Splash3D& sp = g_splashes[i];
                    if (!sp.active) continue;
                    sp.age += dt;
                    if (sp.age >= sp.maxAge || sp.z < 2.2f) { sp.active = false; continue; }
                    float life = sp.age / sp.maxAge;
                    float fade = sinf(life * 3.14159265f) * (1.0f - (sp.z - 2.2f) / 22.0f);
                    if (fade <= 0.02f) continue;
                    float a = fade * g_cfg.splashOpacity * (1.0f - 0.45f * easedSpeed);
                    float w3d = 0.055f + 0.040f * life;
                    float h3d = 0.075f + 0.055f * sinf(life * 3.14159265f);
                    float xL = sp.x - w3d, xR = sp.x + w3d;
                    float yBot = sp.y, yTop = sp.y + h3d;

                    RainVert s0 = { (xL / sp.z) * projX, (yTop / sp.z) * projY, 0.0f, 0.0f, a, 1.0f };
                    RainVert s1 = { (xR / sp.z) * projX, (yTop / sp.z) * projY, 1.0f, 0.0f, a, 1.0f };
                    RainVert s2 = { (xR / sp.z) * projX, (yBot / sp.z) * projY, 1.0f, 1.0f, a, 1.0f };
                    RainVert s3 = { (xL / sp.z) * projX, (yBot / sp.z) * projY, 0.0f, 1.0f, a, 1.0f };
                    g_verts[vCount++] = s0; g_verts[vCount++] = s1; g_verts[vCount++] = s2;
                    g_verts[vCount++] = s0; g_verts[vCount++] = s2; g_verts[vCount++] = s3;
                }
            }

            if (vCount > 0) {
                D3D11_MAPPED_SUBRESOURCE ms = {};
                if (SUCCEEDED(g_ctx->Map(g_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    memcpy(ms.pData, g_verts, sizeof(RainVert) * vCount);
                    g_ctx->Unmap(g_vb, 0);

                    g_ctx->OMGetRenderTargets(1, &oldRTV, &oldDSV);
                    g_ctx->OMGetBlendState(&oldBlend, oldFactor, &oldMask);
                    savedState = true;

                    ColorCB ccb = { g_cfg.colorR, g_cfg.colorG, g_cfg.colorB, 1.0f };
                    g_ctx->UpdateSubresource(g_cbColor, 0, nullptr, &ccb, 0, 0);

                    D3D11_VIEWPORT vp = { 0, 0, w, h, 0.0f, 1.0f };
                    UINT stride = sizeof(RainVert), offset = 0;
                    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
                    g_ctx->RSSetViewports(1, &vp);
                    g_ctx->OMSetBlendState(g_blend, nullptr, 0xFFFFFFFF);
                    g_ctx->IASetInputLayout(g_il);
                    g_ctx->IASetVertexBuffers(0, 1, &g_vb, &stride, &offset);
                    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    g_ctx->VSSetShader(g_vs, nullptr, 0);
                    g_ctx->PSSetShader(g_ps, nullptr, 0);
                    g_ctx->PSSetConstantBuffers(0, 1, &g_cbColor);
                    g_ctx->Draw(vCount, 0);
                }
            }
        }

        if (g_menuOpen && g_ctx && g_rtv && g_vsMenu && g_psMenu && g_ilMenu && g_vbMenu && g_menuSRV && g_menuSamp && g_blend) {
            if (g_menuDirty) RedrawMenuTexture();

            float x0 = (28.0f / w) * 2.0f - 1.0f;
            float x1 = ((28.0f + MENU_W) / w) * 2.0f - 1.0f;
            float y0 = 1.0f - (60.0f / h) * 2.0f;
            float y1 = 1.0f - ((60.0f + MENU_H) / h) * 2.0f;

            MenuVert mv[6] = {
                { x0, y0, 0.0f, 0.0f }, { x1, y0, 1.0f, 0.0f }, { x1, y1, 1.0f, 1.0f },
                { x0, y0, 0.0f, 0.0f }, { x1, y1, 1.0f, 1.0f }, { x0, y1, 0.0f, 1.0f }
            };
            D3D11_MAPPED_SUBRESOURCE ms = {};
            if (SUCCEEDED(g_ctx->Map(g_vbMenu, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                memcpy(ms.pData, mv, sizeof(mv));
                g_ctx->Unmap(g_vbMenu, 0);

                if (!savedState) {
                    g_ctx->OMGetRenderTargets(1, &oldRTV, &oldDSV);
                    g_ctx->OMGetBlendState(&oldBlend, oldFactor, &oldMask);
                    savedState = true;
                }
                D3D11_VIEWPORT vp = { 0, 0, w, h, 0.0f, 1.0f };
                UINT stride = sizeof(MenuVert), offset = 0;
                g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
                g_ctx->RSSetViewports(1, &vp);
                g_ctx->OMSetBlendState(g_blend, nullptr, 0xFFFFFFFF);
                g_ctx->IASetInputLayout(g_ilMenu);
                g_ctx->IASetVertexBuffers(0, 1, &g_vbMenu, &stride, &offset);
                g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                g_ctx->VSSetShader(g_vsMenu, nullptr, 0);
                g_ctx->PSSetShader(g_psMenu, nullptr, 0);
                g_ctx->PSSetShaderResources(0, 1, &g_menuSRV);
                g_ctx->PSSetSamplers(0, 1, &g_menuSamp);
                g_ctx->Draw(6, 0);
            }

            // Draw a visible cursor dot when F10 menu is open
            POINT pt;
            if (GetCursorPos(&pt) && ScreenToClient(sd.OutputWindow, &pt)) {
                float cx = ((float)pt.x / w) * 2.0f - 1.0f;
                float cy = 1.0f - ((float)pt.y / h) * 2.0f;
                float cw = 12.0f / w, ch = 12.0f / h;
                RainVert cv[6] = {
                    { cx - cw, cy + ch, 0, 0, 1, 2.0f }, { cx + cw, cy + ch, 1, 0, 1, 2.0f }, { cx + cw, cy - ch, 1, 1, 1, 2.0f },
                    { cx - cw, cy + ch, 0, 0, 1, 2.0f }, { cx + cw, cy - ch, 1, 1, 1, 2.0f }, { cx - cw, cy - ch, 0, 1, 1, 2.0f }
                };
                if (SUCCEEDED(g_ctx->Map(g_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                    memcpy(ms.pData, cv, sizeof(cv));
                    g_ctx->Unmap(g_vb, 0);
                    UINT stride = sizeof(RainVert), offset = 0;
                    g_ctx->IASetInputLayout(g_il);
                    g_ctx->IASetVertexBuffers(0, 1, &g_vb, &stride, &offset);
                    g_ctx->VSSetShader(g_vs, nullptr, 0);
                    g_ctx->PSSetShader(g_ps, nullptr, 0);
                    g_ctx->Draw(6, 0);
                }
            }
        }

        if (savedState) {
            g_ctx->OMSetRenderTargets(1, &oldRTV, oldDSV);
            g_ctx->OMSetBlendState(oldBlend, oldFactor, oldMask);
            if (oldRTV) oldRTV->Release();
            if (oldDSV) oldDSV->Release();
            if (oldBlend) oldBlend->Release();
        }
    }
    return g_origPresent(sc, sync, flags);
}

static DWORD WINAPI InitThread(LPVOID) {
    HMODULE xi = LoadLibraryA("xinput1_4.dll");
    if (!xi) xi = LoadLibraryA("xinput1_3.dll");
    if (!xi) xi = LoadLibraryA("xinput9_1_0.dll");
    if (xi) g_xinputGetState = (XInputGetStateFn)GetProcAddress(xi, "XInputGetState");

    HMODULE wm = LoadLibraryA("winmm.dll");
    if (wm) {
        g_joyGetPosEx = (JoyGetPosExFn)GetProcAddress(wm, "joyGetPosEx");
        g_playSoundA = (PlaySoundAFn)GetProcAddress(wm, "PlaySoundA");
        g_waveOutSetVol = (WaveOutSetVolumeFn)GetProcAddress(wm, "waveOutSetVolume");
    }
    LoadRainWavAsync();

    LoadOrCreateConfig();
    Sleep(1500);
    WNDCLASSEXA wc = { sizeof(WNDCLASSEXA), CS_CLASSDC, DefWindowProcA, 0, 0, GetModuleHandleA(nullptr), nullptr, nullptr, nullptr, nullptr, "DummyDX11Rain3D", nullptr };
    RegisterClassExA(&wc);
    HWND hwnd = CreateWindowA("DummyDX11Rain3D", "", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, nullptr))) {
        g_vtable = *(void***)sc;
        DWORD oldProt = 0;
        if (VirtualProtect(&g_vtable[8], sizeof(void*), PAGE_READWRITE, &oldProt)) {
            g_origPresent = (PresentFn)g_vtable[8];
            g_vtable[8] = (void*)HookedPresent;
            VirtualProtect(&g_vtable[8], sizeof(void*), oldProt, &oldProt);
        }
        sc->Release();
        dev->Release();
    }
    DestroyWindow(hwnd);
    UnregisterClassA("DummyDX11Rain3D", wc.hInstance);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hMod = hMod;
        DisableThreadLibraryCalls(hMod);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    return TRUE;
}