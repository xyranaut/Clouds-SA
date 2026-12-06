// Clouds: clouds you can believe, for SA 1.0 (US), an ASI plugin.
//
//  - Two layers over the game's sky: low, full clouds about 700 m up and a
//    thin high veil about 2,500 m up, each drawn in perspective as a layer
//    at its height, so they sit in the world, shrink toward the horizon and
//    drift with the game's wind (the high one faster, as high wind is).
//  - How much of the sky they cover follows the weather (the game's cloud
//    cover, rain and fog), with a few fair-weather clouds on clear days, and
//    changes slowly as the weather does.
//  - Lit by the sun: sunlit white by day with grey undersides; at dusk the
//    sunset's light, gold to orange to pink to violet as the sun goes down
//    (the high veil keeping it longer), brighter toward the sun; grey under
//    rain; dark at night (the stars show through the gaps: NightSky's, drawn
//    before them).
//  - Some days' skies are pictures (PictureSkies of them): vivid sunsets,
//    crisp scattered cumulus on deep blue; the same all day.
//  - Indoors, none.
//
// How: the game's call to CClouds::Render in RenderScene goes on to what was
// there (the game's sky, or another plugin's: NightSky draws its stars and
// then calls on), then the layers are drawn, before the world: buildings and
// hills cover them.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// ---- the game (1.0 US)

struct V3 {
  float x, y, z;
};

auto& g_area = *reinterpret_cast<int32_t*>(0x00B72914);      // CGame::currArea: 0 outside
auto& g_time_ms = *reinterpret_cast<uint32_t*>(0x00B7CB84);  // CTimer::m_snTimeInMilliseconds
auto& g_camera_matrix = *reinterpret_cast<float**>(0x00B6F03C);
const float* const g_camera_pos = reinterpret_cast<const float*>(0x00B6F02C);
auto& g_rw_engine = *reinterpret_cast<uint8_t**>(0x00C97B24);   // RwEngineInstance
auto& g_rw_camera = *reinterpret_cast<uint8_t**>(0x00C1703C);   // Scene.m_pRwCamera
auto& g_fog = *reinterpret_cast<float*>(0x00C81300);            // CWeather::Foggyness
auto& g_cloud = *reinterpret_cast<float*>(0x00C81304);          // CWeather::CloudCoverage
auto& g_rain = *reinterpret_cast<float*>(0x00C81324);           // CWeather::Rain
auto& g_wind = *reinterpret_cast<float*>(0x00C812F0);           // CWeather::Wind
auto& g_old_weather = *reinterpret_cast<int16_t*>(0x00C81320);  // CWeather::OldWeatherType
auto& g_new_weather = *reinterpret_cast<int16_t*>(0x00C8131C);  // CWeather::NewWeatherType
auto& g_weather_mix = *reinterpret_cast<float*>(0x00C8130C);    // CWeather::InterpolationValue
auto& g_day = *reinterpret_cast<uint8_t*>(0x00B70154);           // CClock: day of the month
auto& g_days_passed = *reinterpret_cast<int32_t*>(0x00B78E20 + 134 * 4);  // stat 134: days passed
const float* const g_wind_dir = reinterpret_cast<const float*>(0x00C813E0);  // CWeather::WindDir
auto& g_sun_index = *reinterpret_cast<int32_t*>(0x00B79FD0);    // CTimeCycle::m_CurrentStoredValue
const float* const g_sun_dirs = reinterpret_cast<const float*>(0x00B7CA50);  // CTimeCycle::m_VectorToSun
// CTimeCycle::m_CurrentColours: sky top r, g, b, then bottom r, g, b (int16).
const uint8_t* const g_colours = reinterpret_cast<const uint8_t*>(0x00B7C4A0);

struct RwRaster;
const auto RasterCreate = reinterpret_cast<RwRaster*(__cdecl*)(int, int, int, int)>(0x007FB230);
const auto RasterLock = reinterpret_cast<uint8_t*(__cdecl*)(RwRaster*, uint8_t, int)>(0x007FB2D0);
const auto RasterUnlock = reinterpret_cast<RwRaster*(__cdecl*)(RwRaster*)>(0x007FAEC0);
const auto Im3DTransform = reinterpret_cast<void*(__cdecl*)(void*, uint32_t, void*, uint32_t)>(0x007EF450);
const auto Im3DRenderIndexed = reinterpret_cast<int(__cdecl*)(int, uint16_t*, int)>(0x007EF550);
const auto Im3DEnd = reinterpret_cast<int(__cdecl*)()>(0x007EF520);

// The open device's functions (RwGlobals.dOpenDevice, at +0x10).
using StateFn = int(__cdecl*)(int, void*);
StateFn StateSet() { return *reinterpret_cast<StateFn*>(g_rw_engine + 0x20); }
StateFn StateGet() { return *reinterpret_cast<StateFn*>(g_rw_engine + 0x24); }

enum : int {
  kTextureRaster = 1, kTextureAddress = 2, kZTest = 6, kZWrite = 8, kTextureFilter = 9, kSrcBlend = 10,
  kDestBlend = 11, kVertexAlpha = 12, kFog = 14, kCull = 20, kAlphaTestFunction = 29, kAlphaTestRef = 30,
};
enum : int { kBlendSrcAlpha = 5, kBlendInvSrcAlpha = 6, kFilterLinear = 2, kAddressWrap = 1, kCullNone = 1 };
constexpr int kTriList = 3;
constexpr uint32_t kIm3DFlags = 1 | 8 | 16;  // rwIM3D_VERTEXUV | VERTEXXYZ | VERTEXRGBA

struct Im3DVertex {  // RxObjSpace3DVertex (D3D9)
  V3 pos, normal;
  uint32_t colour;  // ARGB
  float u, v;
};

// The render states Clouds changes, put back as they were.
struct SavedStates {
  static constexpr int kStates[] = {kTextureRaster, kTextureAddress, kZTest,  kZWrite, kTextureFilter,
                                    kSrcBlend,      kDestBlend,      kVertexAlpha, kFog, kCull,
                                    kAlphaTestFunction, kAlphaTestRef};
  uintptr_t values[sizeof kStates / sizeof kStates[0]] = {};
  SavedStates() {
    for (size_t i = 0; i < sizeof kStates / sizeof kStates[0]; i++) StateGet()(kStates[i], &values[i]);
  }
  ~SavedStates() {
    for (size_t i = 0; i < sizeof kStates / sizeof kStates[0]; i++)
      StateSet()(kStates[i], reinterpret_cast<void*>(values[i]));
  }
};
void Set(int state, uintptr_t value) { StateSet()(state, reinterpret_cast<void*>(value)); }

// ---- settings (Clouds.ini, next to the plugin)

struct Settings {
  bool enabled = true;
  bool high = true;       // the high veil
  float cover = 1.0f;     // the weather's cover times this
  float fair = 0.15f;     // cover on a clear day
  float opacity = 0.9f;   // the low layer's at its thickest
  float speed = 1.0f;     // drift with the wind
  float pictures = 0.25f; // the share of days whose skies are pictures
  float force = -1.0f;    // [Test] Cover: this cover whatever the weather (-1: the weather's)
  float drama = -1.0f;    // [Test] Drama: this day's drama (0 plain .. 1 a picture; -1: the day's)
} g_set;

float IniFloat(const char* path, const char* section, const char* key, float def) {
  char buf[64], dflt[32];
  std::snprintf(dflt, sizeof dflt, "%g", def);
  GetPrivateProfileStringA(section, key, dflt, buf, sizeof buf, path);
  return float(std::atof(buf));
}

void ReadSettings(HMODULE module) {
  char path[MAX_PATH];
  if (!GetModuleFileNameA(module, path, MAX_PATH)) return;
  char* dot = std::strrchr(path, '.');
  if (!dot) return;
  std::memcpy(dot, ".ini", 5);  // (the same length as ".asi")
  g_set.enabled = IniFloat(path, "Clouds", "Enabled", 1) != 0;
  g_set.high = IniFloat(path, "Clouds", "HighLayer", 1) != 0;
  g_set.cover = std::clamp(IniFloat(path, "Clouds", "Cover", 1.0f), 0.0f, 2.0f);
  g_set.fair = std::clamp(IniFloat(path, "Clouds", "FairWeather", 0.15f), 0.0f, 1.0f);
  g_set.opacity = std::clamp(IniFloat(path, "Clouds", "Opacity", 0.9f), 0.0f, 1.0f);
  g_set.speed = std::clamp(IniFloat(path, "Clouds", "Speed", 1.0f), 0.0f, 5.0f);
  g_set.pictures = std::clamp(IniFloat(path, "Clouds", "PictureSkies", 0.25f), 0.0f, 1.0f);
  g_set.force = std::clamp(IniFloat(path, "Test", "Cover", -1.0f), -1.0f, 1.0f);
  g_set.drama = std::clamp(IniFloat(path, "Test", "Drama", -1.0f), -1.0f, 1.0f);
}

// ---- small helpers

float Smooth(float e0, float e1, float x) {
  const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
uint32_t Argb(float a, float r, float g, float b) {
  auto c = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
  return c(a) << 24 | c(r) << 16 | c(g) << 8 | c(b);
}

// Tileable value noise: a lattice of `period` cells repeating, smooth
// between its points; fBm of several, each twice as fine and half as strong.
float Lattice(int x, int y, int period, uint32_t seed) {
  x = ((x % period) + period) % period;
  y = ((y % period) + period) % period;
  uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}
float Noise(float u, float v, int period, uint32_t seed) {  // u, v in 0..1 of the tile
  const float x = u * period, y = v * period;
  const int ix = int(std::floor(x)), iy = int(std::floor(y));
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  const float a = Lattice(ix, iy, period, seed), b = Lattice(ix + 1, iy, period, seed);
  const float c = Lattice(ix, iy + 1, period, seed), d = Lattice(ix + 1, iy + 1, period, seed);
  return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}
float Fbm(float u, float v, int base, int octaves, uint32_t seed, float stretch = 1.0f) {
  float sum = 0, amp = 0.5f, norm = 0;
  int period = base;
  for (int o = 0; o < octaves; o++, period *= 2, amp *= 0.5f) {
    sum += amp * Noise(u, std::fmod(v * stretch, 1.0f), period, seed + uint32_t(o) * 7919u);
    norm += amp;
  }
  return sum / norm;
}

// ---- the layers

constexpr int kTex = 256;  // texels a side
struct Layer {
  float height;   // above sea level, metres
  float scale;    // metres a texture tile covers
  float speed;    // drift, times the wind's
  float opacity;  // at its thickest
  float soft;     // the edge's softness (cover's width over which a texel fills)
  std::vector<float> density;  // kTex², 0..1
  std::vector<float> sorted;   // the same, in order: a cover's threshold
  RwRaster* raster = nullptr;
  float made_for = -1;  // the cover its texture was made for
  float made_soft = -1;
  float off_x = 0, off_y = 0;  // drift, metres
};
Layer g_low{700, 1800, 1.0f, 0.95f, 0.12f, {}};
Layer g_high{2500, 7000, 2.2f, 0.5f, 0.3f, {}};

// The layers' density: puffy fBm for the low one (a few big shapes, broken
// edges), long streaks for the high one.
void MakeDensity() {
  g_low.density.resize(kTex * kTex);
  g_high.density.resize(kTex * kTex);
  for (int y = 0; y < kTex; y++)
    for (int x = 0; x < kTex; x++) {
      const float u = (x + 0.5f) / kTex, v = (y + 0.5f) / kTex;
      const float base = Fbm(u, v, 6, 6, 1);
      const float detail = Fbm(u, v, 24, 3, 2);
      g_low.density[y * kTex + x] = std::clamp((base * 0.75f + detail * 0.4f - 0.1f) * 1.25f - 0.08f, 0.0f, 1.0f);
      g_high.density[y * kTex + x] = Fbm(u, v, 2, 5, 3, 4.0f);
    }
  for (Layer* l : {&g_low, &g_high}) {
    l->sorted = l->density;
    std::sort(l->sorted.begin(), l->sorted.end());
  }
}

// The density above which a share `cover` of the layer is cloud.
float Threshold(const Layer& l, float cover) {
  const size_t n = l.sorted.size();
  if (!n) return 1.0f - cover;
  const float q = std::clamp(1.0f - cover, 0.0f, 1.0f) * float(n - 1);
  return l.sorted[size_t(q)];
}

// The layer's texture for a cover (0 none .. 1 overcast): white where cloud,
// its alpha the cloud's thickness, a little darker in thick parts (their
// shadowed undersides), clear elsewhere.
void MakeTexture(Layer& l, float cover, float soft) {
  if (!l.raster) l.raster = RasterCreate(kTex, kTex, 32, 0x04 | 0x0500);  // TEXTURE, 8888
  if (!l.raster) return;
  uint8_t* p = RasterLock(l.raster, 0, 0x01);  // write
  if (!p) return;
  int stride = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(l.raster) + 0x18);
  if (stride < kTex * 4) stride = kTex * 4;
  // The density at which cloud begins: a share `cover` of the sky above it,
  // the edge a band of `soft` (of the density's range) mostly outside.
  const float range = l.sorted.empty() ? 1.0f : l.sorted.back() - l.sorted.front();
  const float t = Threshold(l, cover);
  soft *= range;
  for (int y = 0; y < kTex; y++)
    for (int x = 0; x < kTex; x++) {
      const float d = l.density[y * kTex + x];
      const float a = Smooth(t - soft * 0.3f, t + soft, d);
      const float shade = 1.0f - 0.6f * Smooth(t, t + 0.6f * range, d);
      uint8_t* o = p + y * stride + x * 4;  // B, G, R, A
      o[0] = o[1] = o[2] = uint8_t(shade * 255.0f + 0.5f);
      o[3] = uint8_t(a * 255.0f + 0.5f);
    }
  RasterUnlock(l.raster);
  l.made_for = cover;
  l.made_soft = soft / range;
}

// ---- the frame

float g_cover = -1;  // the cover drawn, following the weather's slowly
uint32_t g_last_ms = 0;

// The camera's place: its matrix's (the placement's copy is stale once it
// has one, as it always does in play).
V3 CameraPos() {
  if (const float* m = g_camera_matrix) return {m[12], m[13], m[14]};
  return {g_camera_pos[0], g_camera_pos[1], g_camera_pos[2]};
}

// The camera's far plane (RwCamera.farPlane): the dome stays inside it.
float FarPlane() {
  if (!g_rw_camera) return 800;
  const float f = *reinterpret_cast<float*>(g_rw_camera + 0x84);
  return f > 100 && f < 10000 ? f : 800;
}

// A day's drama (0..1): some days' skies are pictures (vivid dusks, crisp
// scattered cumulus on deep blue, the high veil lit), most are plainer, as
// real ones are. From the date: the same all day.
float Drama() {
  if (g_set.drama >= 0) return g_set.drama;
  uint32_t h = uint32_t(g_days_passed) * 2654435761u ^ uint32_t(g_day) * 40503u ^ 0x5bd1e995u;
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  const float r = float(h & 0xFFFF) / 65535.0f;
  const float plain = 1.0f - g_set.pictures;  // (PictureSkies of the days vivid)
  if (r >= plain) return 0.65f + 0.35f * (r - plain) / std::max(1e-3f, 1.0f - plain);
  return 0.5f * r / std::max(1e-3f, plain);
}

struct Lit {
  float r, g, b;  // the clouds' sunlit side
  float glow;     // how much brighter toward the sun
};

// The light on a layer at `high` (0 low, 1 the high veil) from the sun's
// height (sin of its elevation): by day sunlit near white (a little of the
// sky's blue in the shadows, the texture greys their undersides); at dusk
// the sunset's light, gold to orange to pink to violet as the sun goes
// down, the high veil keeping it longer; at night dark grey-blue with the
// city's glow below; in overcast and rain grey and darker.
Lit Light(float sun_z, float high, float drama, float overcast) {
  const auto* sky = reinterpret_cast<const int16_t*>(g_colours + 0x24);  // top r, g, b; bottom r, g, b
  const float br = std::clamp(sky[3] / 255.0f, 0.0f, 1.0f), bg = std::clamp(sky[4] / 255.0f, 0.0f, 1.0f),
              bb = std::clamp(sky[5] / 255.0f, 0.0f, 1.0f);
  // The sun as the layer sees it: the high veil sees it about 2° longer.
  const float e = sun_z + 0.035f * high;
  const float day = Smooth(0.02f, 0.2f, e);
  const float dusk = Smooth(-0.11f, 0.0f, e) * (1 - Smooth(0.06f, 0.22f, e));
  Lit l{};
  // Day: white, a touch of the sky in it.
  const float dw = 0.96f;
  l.r = dw * 0.9f + 0.1f * br;
  l.g = dw * 0.9f + 0.1f * bg;
  l.b = dw * 0.9f + 0.1f * bb + 0.02f;
  // Dusk: gold high in the sky's light, through orange and pink to violet
  // as the sun drops below the horizon (t 0 at +6°, 1 at -6°).
  const float t = std::clamp((0.1f - e) / 0.2f, 0.0f, 1.0f);
  float sr, sg, sb;
  if (t < 0.35f) {  // gold to orange
    const float k = t / 0.35f;
    sr = 1.0f, sg = 0.78f - 0.28f * k, sb = 0.45f - 0.2f * k;
  } else if (t < 0.7f) {  // orange to pink
    const float k = (t - 0.35f) / 0.35f;
    sr = 1.0f - 0.05f * k, sg = 0.5f - 0.08f * k, sb = 0.25f + 0.3f * k;
  } else {  // pink to violet, darker
    const float k = (t - 0.7f) / 0.3f;
    sr = 0.95f - 0.45f * k, sg = 0.42f - 0.2f * k, sb = 0.55f - 0.05f * k;
  }
  const float vivid = 0.55f + 0.6f * drama;
  const float sat = std::min(1.0f, vivid);
  const float mean = (sr + sg + sb) / 3;
  sr = mean + (sr - mean) * sat, sg = mean + (sg - mean) * sat, sb = mean + (sb - mean) * sat;
  const float dusk_level = (0.95f - 0.45f * t) * (0.75f + 0.35f * drama);
  // Night: dark grey-blue, a little of the city's orange glow below.
  const float nr = 0.11f + 0.35f * br, ng = 0.11f + 0.3f * bg, nb = 0.14f + 0.3f * bb;
  float r = nr, g = ng, b = nb;
  r += (sr * dusk_level - r) * dusk;
  g += (sg * dusk_level - g) * dusk;
  b += (sb * dusk_level - b) * dusk;
  r += (l.r - r) * day;
  g += (l.g - g) * day;
  b += (l.b - b) * day;
  // Overcast and rain: grey, darker, less colour.
  const float grey = std::clamp(std::max(overcast * 0.6f, g_rain), 0.0f, 1.0f);
  const float m = (r + g + b) / 3;
  l.r = (r + (m - r) * 0.75f * grey) * (1 - 0.38f * grey);
  l.g = (g + (m - g) * 0.75f * grey) * (1 - 0.38f * grey);
  l.b = (b + (m - b) * 0.75f * grey) * (1 - 0.38f * grey);
  l.glow = 0.15f + 0.45f * dusk * (1 - grey);
  return l;
}

// The cover each weather has (the game's cloud cover stays low in most):
// EXTRASUNNY_LA, SUNNY_LA, EXTRASUNNY_SMOG_LA, SUNNY_SMOG_LA, CLOUDY_LA,
// SUNNY_SF, EXTRASUNNY_SF, CLOUDY_SF, RAINY_SF, FOGGY_SF, SUNNY_VEGAS,
// EXTRASUNNY_VEGAS, CLOUDY_VEGAS, EXTRASUNNY_COUNTRYSIDE, SUNNY_COUNTRYSIDE,
// CLOUDY_COUNTRYSIDE, RAINY_COUNTRYSIDE, EXTRASUNNY_DESERT, SUNNY_DESERT,
// SANDSTORM_DESERT, UNDERWATER, EXTRACOLOURS_1, EXTRACOLOURS_2.
constexpr float kWeatherCover[] = {0.1f, 0.25f, 0.12f, 0.3f, 0.7f, 0.25f, 0.1f, 0.7f, 0.97f, 0.75f, 0.2f, 0.06f,
                                   0.65f, 0.1f, 0.25f, 0.7f, 0.97f, 0.04f, 0.15f, 0.6f, 0.0f, 0.3f, 0.3f};
float WeatherCover(int w) {
  return w >= 0 && w < int(sizeof kWeatherCover / sizeof kWeatherCover[0]) ? kWeatherCover[w] : 0.35f;
}

// The dome: rings by elevation above the horizon, kSeg around.
constexpr float kRings[] = {0.0f, 0.02f, 0.05f, 0.1f, 0.18f, 0.3f, 0.48f, 0.72f, 1.0f};  // sin(elevation)
constexpr int kRingCount = sizeof kRings / sizeof kRings[0];
constexpr int kSeg = 32;

void DrawLayer(Layer& l, V3 cam, float radius, const Lit& lit, V3 sun) {
  if (!l.raster) return;
  const float above = l.height - cam.z;  // the layer above the camera
  if (above < 60) return;  // (flying at it or above: not drawn)
  std::vector<Im3DVertex> v;
  std::vector<uint16_t> idx;
  v.reserve(kRingCount * (kSeg + 1));
  for (int r = 0; r < kRingCount; r++) {
    const float sz = std::max(kRings[r], 0.004f), cz = std::sqrt(std::max(0.0f, 1 - sz * sz));
    for (int s = 0; s <= kSeg; s++) {
      const float az = 6.2831853f * s / kSeg;
      const V3 d{cz * std::cos(az), cz * std::sin(az), sz};
      // Where the ray meets the layer: the texture there (the layer in
      // perspective), fading toward the horizon and far off.
      const float t = above / sz;
      const float wx = cam.x + d.x * t + l.off_x, wy = cam.y + d.y * t + l.off_y;
      const float fade = Smooth(0.0f, 0.12f, kRings[r]) * (1 - Smooth(18000.0f, 40000.0f, t));
      const float toward_sun = std::max(0.0f, d.x * sun.x + d.y * sun.y + d.z * sun.z);
      const float k = 1.0f - 0.5f * lit.glow + lit.glow * 1.6f * toward_sun * toward_sun;
      Im3DVertex vx{};
      vx.pos = {cam.x + d.x * radius, cam.y + d.y * radius, cam.z + d.z * radius};
      vx.colour = Argb(l.opacity * g_set.opacity * fade, lit.r * k, lit.g * k, lit.b * k);
      vx.u = wx / l.scale;
      vx.v = wy / l.scale;
      v.push_back(vx);
    }
  }
  for (int r = 0; r + 1 < kRingCount; r++)
    for (int s = 0; s < kSeg; s++) {
      const uint16_t a = uint16_t(r * (kSeg + 1) + s), b = uint16_t(a + 1), c = uint16_t(a + kSeg + 1),
                     d = uint16_t(c + 1);
      idx.insert(idx.end(), {a, c, b, b, c, d});
    }
  Set(kTextureRaster, reinterpret_cast<uintptr_t>(l.raster));
  if (Im3DTransform(v.data(), uint32_t(v.size()), nullptr, kIm3DFlags)) {
    Im3DRenderIndexed(kTriList, idx.data(), int(idx.size()));
    Im3DEnd();
  }
}

void DrawClouds() {
  static bool made = false;
  if (!made) {
    MakeDensity();
    made = true;
  }
  const uint32_t now = g_time_ms;
  const float dt = g_last_ms && now > g_last_ms ? std::min(float(now - g_last_ms) / 1000, 0.25f) : 0;
  g_last_ms = now;

  // The cover: the weather's (fair-weather clouds at least; rain and fog
  // thicken it), followed slowly; the textures made again as it moves.
  const float mix = std::clamp(g_weather_mix, 0.0f, 1.0f);
  float want = WeatherCover(g_old_weather) * (1 - mix) + WeatherCover(g_new_weather) * mix;
  want = std::max({want, g_set.fair, std::clamp(g_cloud, 0.0f, 1.0f)});
  if (g_rain > 0.05f) want = std::max(want, 0.7f + 0.3f * std::clamp(g_rain, 0.0f, 1.0f));
  want = std::clamp(want * g_set.cover + 0.2f * std::clamp(g_fog, 0.0f, 1.0f), 0.0f, 0.98f);
  // A picture day: fair weather's scattered cumulus a little fuller and
  // crisper (the texture's edges), the high veil more there.
  const float drama = Drama();
  if (g_rain < 0.05f && want < 0.45f) want = std::max(want, 0.12f + 0.3f * drama);
  if (g_set.force >= 0) want = g_set.force;
  if (g_cover < 0) g_cover = want;
  g_cover += (want - g_cover) * std::min(1.0f, dt / 20.0f);
  // (A picture day's cumulus have crisp edges.)
  const float low_soft = g_low.soft * (1 - 0.55f * drama);
  if (std::fabs(g_cover - g_low.made_for) > 0.02f || std::fabs(low_soft - g_low.made_soft) > 0.01f)
    MakeTexture(g_low, g_cover, low_soft);
  const float high_cover = std::clamp(0.15f + 0.3f * drama + 0.5f * g_cover, 0.0f, 0.9f);
  if (g_set.high && (std::fabs(high_cover - g_high.made_for) > 0.03f || g_high.made_soft < 0))
    MakeTexture(g_high, high_cover, g_high.soft);

  // Drift with the wind (its direction, a breeze when calm).
  float wx = g_wind_dir[0], wy = g_wind_dir[1];
  const float wl = std::sqrt(wx * wx + wy * wy);
  if (wl > 1e-4f) wx /= wl, wy /= wl; else wx = 0.7f, wy = 0.7f;
  const float mps = (3.0f + 22.0f * std::clamp(g_wind, 0.0f, 1.5f)) * g_set.speed;
  for (Layer* l : {&g_low, &g_high}) {
    l->off_x = std::fmod(l->off_x - wx * mps * l->speed * dt, l->scale * 64);
    l->off_y = std::fmod(l->off_y - wy * mps * l->speed * dt, l->scale * 64);
  }

  const int si = std::clamp(g_sun_index, 0, 15);
  V3 sun{g_sun_dirs[si * 3], g_sun_dirs[si * 3 + 1], g_sun_dirs[si * 3 + 2]};
  const float sl = std::sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
  if (sl > 1e-4f) sun.x /= sl, sun.y /= sl, sun.z /= sl;
  const float overcast = Smooth(0.55f, 0.9f, g_cover);
  const Lit low_lit = Light(sun.z, 0, drama, overcast), high_lit = Light(sun.z, 1, drama, overcast);
  const V3 cam = CameraPos();
  const float radius = std::max(120.0f, FarPlane() * 0.85f);
  g_high.opacity = 0.35f + 0.3f * drama;

  SavedStates saved;
  Set(kZTest, 0);
  Set(kZWrite, 0);
  Set(kFog, 0);
  Set(kCull, kCullNone);
  Set(kVertexAlpha, 1);
  Set(kSrcBlend, kBlendSrcAlpha);
  Set(kDestBlend, kBlendInvSrcAlpha);
  Set(kTextureFilter, kFilterLinear);
  Set(kTextureAddress, kAddressWrap);
  Set(kAlphaTestFunction, 8);  // rwALPHATESTFUNCTIONALWAYS
  if (g_set.high) DrawLayer(g_high, cam, radius, high_lit, sun);
  DrawLayer(g_low, cam, radius * 0.98f, low_lit, sun);
}

// ---- hooking

constexpr uintptr_t kCloudsCall = 0x0053DFA0;  // RenderScene: CClouds::Render
void(__cdecl* g_clouds_next)() = nullptr;

void __cdecl CloudsHook() {
  g_clouds_next();  // the sky (and another plugin's: NightSky's stars)
  if (g_set.enabled && g_area == 0) DrawClouds();
}

uintptr_t CallTarget(uintptr_t at) {
  const auto* p = reinterpret_cast<const uint8_t*>(at);
  int32_t rel;
  std::memcpy(&rel, p + 1, 4);
  return p[0] == 0xE8 ? at + 5 + uintptr_t(rel) : 0;
}
void Redirect(uintptr_t at, void* to) {
  DWORD old;
  VirtualProtect(reinterpret_cast<void*>(at), 5, PAGE_EXECUTE_READWRITE, &old);
  const int32_t rel = int32_t(reinterpret_cast<uintptr_t>(to) - (at + 5));
  std::memcpy(reinterpret_cast<uint8_t*>(at) + 1, &rel, 4);
  VirtualProtect(reinterpret_cast<void*>(at), 5, old, &old);
  FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), 5);
}

void Install() {
  const uintptr_t next = CallTarget(kCloudsCall);
  if (!next) return;  // (not the game Clouds knows: nothing done)
  g_clouds_next = reinterpret_cast<void(__cdecl*)()>(next);
  Redirect(kCloudsCall, reinterpret_cast<void*>(&CloudsHook));
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    ReadSettings(module);
    Install();
  }
  return TRUE;
}
