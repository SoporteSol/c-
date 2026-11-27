#include "engine/renderer/TextureFactory.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace eng {

class ProcSamplerBase {
public:
    virtual ~ProcSamplerBase() = default;
    virtual void Sample(
        float u, float v, int px, int py, int sz,
        uint8_t& r, uint8_t& g, uint8_t& b,
        float& height, float& rough, float& metal, float& ao,
        uint8_t& emR, uint8_t& emG, uint8_t& emB) const = 0;
};

namespace {

inline uint32_t HashU(uint32_t x, uint32_t y) {
    uint32_t h = x * 374761393u + y * 668265263u + 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float Hash01(int x, int y, int period = 512) {
    int wx = ((x % period) + period) % period;
    int wy = ((y % period) + period) % period;
    return static_cast<float>(HashU(static_cast<uint32_t>(wx), static_cast<uint32_t>(wy)) & 0xFFFFu) / 65535.0f;
}

inline float SmoothNoiseTile(float x, float y, float freq) {
    float sx = x * freq;
    float sy = y * freq;
    int per = std::max(1, static_cast<int>(freq));
    int ix = static_cast<int>(floorf(sx));
    int iy = static_cast<int>(floorf(sy));
    float fx = sx - ix;
    float fy = sy - iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float a = Hash01(ix, iy, per);
    float b = Hash01(ix + 1, iy, per);
    float c = Hash01(ix, iy + 1, per);
    float d = Hash01(ix + 1, iy + 1, per);
    return Lerp(Lerp(a, b, fx), Lerp(c, d, fx), fy);
}

inline float FbmTile(float u, float v, float baseFreq = 8.0f) {
    float sum = 0.0f;
    float amp = 0.5f;
    float f = baseFreq;
    for (int i = 0; i < 4; ++i) {
        sum += amp * SmoothNoiseTile(u, v, f);
        f *= 2.0f;
        amp *= 0.5f;
    }
    return sum;
}

inline uint8_t ToU8(float x) {
    return static_cast<uint8_t>(Clamp(x * 255.0f, 0.0f, 255.0f));
}

class AsphaltSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float grit1 = FbmTile(u, v, 64.0f);
        float grit2 = FbmTile(u + 0.13f, v + 0.41f, 128.0f);
        float wear  = FbmTile(u + 0.37f, v + 0.19f, 8.0f);

        float trackL = expf(-((u - 0.26f) * (u - 0.26f)) / 0.008f);
        float trackR = expf(-((u - 0.74f) * (u - 0.74f)) / 0.008f);
        float tracks = std::min(1.0f, trackL + trackR);

        float lum = 0.088f + 0.028f * grit1 + 0.015f * grit2 - 0.014f * tracks;
        float cr = lum, cg = lum * 1.02f, cb = lum * 1.08f;
        rough = 0.72f - 0.18f * tracks - 0.08f * wear + 0.06f * grit2;

        bool centerYellow = (u > 0.474f && u < 0.490f) || (u > 0.510f && u < 0.526f);
        bool sideWhite = (u > 0.028f && u < 0.048f) || (u > 0.952f && u < 0.972f);
        bool dashed = ((u > 0.242f && u < 0.258f) || (u > 0.742f && u < 0.758f)) && (fmodf(v * 3.0f, 1.0f) < 0.42f);

        if (centerYellow) {
            float paint = 0.88f + 0.12f * grit1;
            cr = Lerp(cr, 0.96f, paint);
            cg = Lerp(cg, 0.74f, paint);
            cb = Lerp(cb, 0.12f, paint);
            rough = 0.42f;
        } else if (sideWhite || dashed) {
            float paint = 0.86f + 0.14f * grit1;
            cr = Lerp(cr, 0.92f, paint);
            cg = Lerp(cg, 0.93f, paint);
            cb = Lerp(cb, 0.94f, paint);
            rough = 0.44f;
        }

        r = ToU8(cr); g = ToU8(cg); b = ToU8(cb);
        h = 0.45f * grit1 + 0.45f * grit2 + 0.10f * wear;
        metal = 0.0f;
        ao = 0.88f + 0.12f * grit1;
        emR = emG = emB = 0;
    }
};

class SidewalkSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float tilesX = fmodf(u * 4.0f, 1.0f);
        float tilesY = fmodf(v * 4.0f, 1.0f);
        float seam = std::min(std::min(tilesX, 1.0f - tilesX), std::min(tilesY, 1.0f - tilesY));
        float groove = Smoothstep(0.0f, 0.025f, seam);

        float stain = FbmTile(u, v, 8.0f);
        float speck = FbmTile(u, v, 48.0f);
        float c = (0.54f + 0.09f * stain + 0.05f * speck) * (0.80f + 0.20f * groove);

        r = ToU8(c * 1.02f); g = ToU8(c * 1.00f); b = ToU8(c * 0.95f);
        h = groove * 0.50f + speck * 0.35f + stain * 0.15f;
        rough = Lerp(0.88f, 0.72f + 0.12f * stain, groove);
        metal = 0.0f;
        ao = 0.76f + 0.24f * groove;
        emR = emG = emB = 0;
    }
};

class GlassFacadeSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        int gx = static_cast<int>(floorf(u * 8.0f));
        int gy = static_cast<int>(floorf(v * 6.0f));
        float fx = fmodf(u * 8.0f, 1.0f);
        float fy = fmodf(v * 6.0f, 1.0f);

        bool floorSlab   = (fy < 0.12f || fy > 0.92f);
        bool vertMullion = (fx < 0.045f || fx > 0.955f);

        if (floorSlab) {
            float m = 0.16f + 0.05f * FbmTile(u, v, 24.0f);
            r = ToU8(m * 0.94f); g = ToU8(m * 0.98f); b = ToU8(m * 1.08f);
            h = 0.92f;
            rough = 0.38f;
            metal = 0.85f;
            ao = 0.78f;
            emR = emG = emB = 0;
        } else if (vertMullion) {
            r = 38; g = 42; b = 50;
            h = 0.80f;
            rough = 0.26f;
            metal = 0.92f;
            ao = 0.74f;
            emR = emG = emB = 0;
        } else {
            float roomHash = Hash01(gx * 19 + 5, gy * 37 + 11, 1024);
            float var = 0.12f + 0.06f * SmoothNoiseTile(u, v, 12.0f);
            r = ToU8(var * 0.65f);
            g = ToU8(var * 0.96f);
            b = ToU8(var * 1.45f);
            h = 0.16f;
            rough = 0.03f;
            metal = 0.10f;
            ao = 0.98f;
            if (roomHash > 0.56f) {
                float warm = (roomHash - 0.56f) / 0.44f;
                float grad = 0.62f + 0.38f * (1.0f - fy);
                emR = ToU8(0.92f * warm * grad);
                emG = ToU8(Lerp(0.68f, 0.88f, warm) * grad);
                emB = ToU8(Lerp(0.36f, 0.72f, warm) * grad);
            } else {
                emR = emG = emB = 0;
            }
        }
    }
};

class TowerConcreteSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        int floorIdx = static_cast<int>(floorf(v * 6.0f));
        int bayIdx   = static_cast<int>(floorf(u * 6.0f));
        float fy = fmodf(v * 6.0f, 1.0f);
        float fx = fmodf(u * 6.0f, 1.0f);

        bool concreteSpandrel = (fy < 0.22f || fy > 0.91f);
        bool structuralColumn = (fx < 0.07f || fx > 0.93f) && (bayIdx % 2 == 0);
        bool innerMullion     = (fx > 0.485f && fx < 0.515f);
        float noise = FbmTile(u, v, 24.0f);

        if (concreteSpandrel || structuralColumn) {
            float c = 0.68f + 0.09f * noise + (concreteSpandrel ? 0.04f : -0.02f);
            r = ToU8(c * 1.03f); g = ToU8(c * 1.00f); b = ToU8(c * 0.94f);
            h = concreteSpandrel ? (0.80f + 0.14f * noise) : (0.72f + 0.14f * noise);
            rough = 0.76f;
            metal = 0.0f;
            ao = 0.86f + 0.14f * noise;
            emR = emG = emB = 0;
        } else if (innerMullion) {
            r = 40; g = 44; b = 52;
            h = 0.50f;
            rough = 0.30f;
            metal = 0.88f;
            ao = 0.74f;
            emR = emG = emB = 0;
        } else {
            float rh = Hash01(bayIdx * 17 + 13, floorIdx * 23 + 29, 1024);
            float tint = 0.08f + 0.05f * rh;
            r = ToU8(tint * 0.78f); g = ToU8(tint * 1.02f); b = ToU8(tint * 1.32f);
            h = 0.12f;
            rough = 0.04f;
            metal = 0.12f;
            ao = 0.94f;
            if (rh > 0.56f) {
                float w = (rh - 0.56f) / 0.44f;
                emR = ToU8(0.94f * w); emG = ToU8(0.76f * w); emB = ToU8(0.48f * w);
            } else {
                emR = emG = emB = 0;
            }
        }
    }
};

class CommercialBrickSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float fyFloor = fmodf(v * 4.0f, 1.0f);
        float fxBay   = fmodf(u * 4.0f, 1.0f);
        bool window = (fyFloor > 0.24f && fyFloor < 0.80f && fxBay > 0.18f && fxBay < 0.82f);
        bool sill   = (fyFloor >= 0.18f && fyFloor <= 0.24f && fxBay > 0.14f && fxBay < 0.86f);

        if (window) {
            r = 22; g = 30; b = 42;
            h = 0.10f;
            rough = 0.05f;
            metal = 0.12f;
            ao = 0.86f;
            float rh = Hash01(static_cast<int>(floorf(u * 4.0f)) + 7, static_cast<int>(floorf(v * 4.0f)) + 19, 1024);
            if (rh > 0.50f) { emR = 230; emG = 182; emB = 105; }
            else { emR = emG = emB = 0; }
            return;
        }
        if (sill) {
            r = 165; g = 158; b = 148;
            h = 0.88f;
            rough = 0.78f;
            metal = 0.0f;
            ao = 0.90f;
            emR = emG = emB = 0;
            return;
        }

        float rowF = v * 24.0f;
        int row = static_cast<int>(floorf(rowF));
        float colF = u * 12.0f + ((row & 1) ? 0.5f : 0.0f);
        float fy = fmodf(rowF, 1.0f);
        float fx = fmodf(colF, 1.0f);
        bool mortar = (fx < 0.07f || fx > 0.93f || fy < 0.10f || fy > 0.90f);
        float var = Hash01(static_cast<int>(floorf(colF)), row, 1024);
        float grain = FbmTile(u, v, 32.0f);

        if (mortar) {
            float c = 0.54f + 0.07f * grain;
            r = ToU8(c); g = ToU8(c * 0.96f); b = ToU8(c * 0.90f);
            h = 0.25f;
            rough = 0.92f;
            ao = 0.68f;
        } else {
            float cr = 0.48f + 0.15f * var + 0.06f * grain;
            float cg = 0.23f + 0.08f * var + 0.04f * grain;
            float cb = 0.15f + 0.04f * var;
            r = ToU8(cr); g = ToU8(cg); b = ToU8(cb);
            h = 0.72f + 0.18f * grain;
            rough = 0.84f;
            ao = 0.92f;
        }
        metal = 0.0f;
        emR = emG = emB = 0;
    }
};

class BridgeSteelSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float fx = fmodf(u * 4.0f, 1.0f);
        float fy = fmodf(v * 4.0f, 1.0f);
        float edge = std::min(std::min(fx, 1.0f - fx), std::min(fy, 1.0f - fy));
        float seam = Smoothstep(0.0f, 0.04f, edge);
        float brush = FbmTile(u * 2.0f, v * 0.5f, 16.0f);
        float c = (0.34f + 0.12f * brush) * (0.76f + 0.24f * seam);
        r = ToU8(c * 0.96f); g = ToU8(c * 1.00f); b = ToU8(c * 1.08f);
        h = 0.55f * seam + 0.25f * brush;
        rough = Lerp(0.62f, 0.34f + 0.14f * brush, seam);
        metal = 0.82f;
        ao = 0.70f + 0.30f * seam;
        emR = emG = emB = 0;
    }
};

class SeawallSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float n1 = FbmTile(u, v, 8.0f);
        float n2 = FbmTile(u, v, 32.0f);
        float wetBand = 1.0f - Smoothstep(0.55f, 0.95f, v) * 0.35f;
        float c = (0.48f + 0.16f * n1 + 0.08f * n2) * wetBand;
        r = ToU8(c * 0.96f); g = ToU8(c * 0.98f); b = ToU8(c * 0.96f);
        h = 0.5f * n1 + 0.5f * n2;
        rough = Lerp(0.88f, 0.40f, 1.0f - wetBand);
        metal = 0.0f;
        ao = 0.78f + 0.22f * n1;
        emR = emG = emB = 0;
    }
};

class UrbanGrassSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float patch = FbmTile(u, v, 8.0f);
        float blades = FbmTile(u, v, 48.0f);
        r = ToU8(0.14f + 0.08f * patch + 0.04f * blades);
        g = ToU8(0.32f + 0.18f * patch + 0.10f * blades);
        b = ToU8(0.09f + 0.05f * patch);
        h = 0.4f * patch + 0.6f * blades;
        rough = 0.88f;
        metal = 0.0f;
        ao = 0.72f + 0.28f * blades;
        emR = emG = emB = 0;
    }
};

class StorefrontNeonSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        int bay = static_cast<int>(floorf(u * 4.0f));
        float fx = fmodf(u * 4.0f, 1.0f);
        bool pilaster = (fx < 0.055f || fx > 0.945f);
        bool kickplate = (v > 0.88f);
        bool signBand  = (v < 0.22f);

        if (pilaster) {
            r = 42; g = 46; b = 54;
            h = 0.88f;
            rough = 0.28f;
            metal = 0.88f;
            ao = 0.78f;
            emR = emG = emB = 0;
            return;
        }
        if (kickplate) {
            float n = FbmTile(u, v, 24.0f);
            float c = 0.12f + 0.04f * n;
            r = ToU8(c); g = ToU8(c * 1.02f); b = ToU8(c * 1.06f);
            h = 0.75f;
            rough = 0.34f;
            metal = 0.05f;
            ao = 0.82f;
            emR = emG = emB = 0;
            return;
        }
        if (signBand) {
            // Sleek dark marquee box + vibrant glowing neon shop sign graphic inside
            bool inner = (v > 0.045f && v < 0.175f && fx > 0.09f && fx < 0.91f);
            if (inner) {
                float sx = (fx - 0.09f) / 0.82f;
                float sy = (v - 0.045f) / 0.130f;
                bool border = (sy < 0.10f || sy > 0.90f || sx < 0.025f || sx > 0.975f);
                int glyphCell = static_cast<int>(floorf(sx * 14.0f));
                float glyphHash = Hash01(bay * 29 + glyphCell, 17, 1024);
                bool textStroke = (sy > 0.26f && sy < 0.74f && glyphHash > 0.32f && fmodf(sx * 14.0f, 1.0f) < 0.72f);

                float p = Hash01(bay * 11 + 3, 5, 1024);
                float nr = (p < 0.33f) ? 0.18f : ((p < 0.66f) ? 1.00f : 0.98f);
                float ng = (p < 0.33f) ? 0.90f : ((p < 0.66f) ? 0.36f : 0.78f);
                float nb = (p < 0.33f) ? 1.00f : ((p < 0.66f) ? 0.72f : 0.20f);

                if (border || textStroke) {
                    float boost = textStroke ? 1.0f : 0.75f;
                    r = ToU8(nr); g = ToU8(ng); b = ToU8(nb);
                    emR = ToU8(nr * boost); emG = ToU8(ng * boost); emB = ToU8(nb * boost);
                    h = 0.92f;
                    rough = 0.18f;
                    metal = 0.0f;
                    ao = 1.0f;
                } else {
                    r = 20; g = 24; b = 34;
                    h = 0.65f;
                    rough = 0.25f;
                    metal = 0.15f;
                    ao = 0.90f;
                    emR = ToU8(nr * 0.18f); emG = ToU8(ng * 0.18f); emB = ToU8(nb * 0.18f);
                }
            } else {
                r = 32; g = 34; b = 40;
                h = 0.85f;
                rough = 0.42f;
                metal = 0.72f;
                ao = 0.80f;
                emR = emG = emB = 0;
            }
            return;
        }

        // Plate-glass display window + double glass entrance door
        bool doorMullion = (fabsf(fx - 0.36f) < 0.015f || fabsf(fx - 0.64f) < 0.015f || fabsf(fx - 0.50f) < 0.010f) && v > 0.34f;
        bool transom     = (fabsf(v - 0.34f) < 0.016f);
        if (doorMullion || transom) {
            r = 55; g = 60; b = 68;
            h = 0.72f;
            rough = 0.26f;
            metal = 0.92f;
            ao = 0.82f;
            emR = emG = emB = 0;
        } else {
            // Smooth reflective display glass + inviting warm/cool shop interior glow
            float bayVar = Hash01(bay * 31 + 9, 41, 1024);
            bool neonTrimStrip = (v > 0.22f && v < 0.245f);
            r = 34; g = 48; b = 64;
            h = 0.16f;
            rough = 0.035f;
            metal = 0.10f;
            ao = 0.98f;
            if (neonTrimStrip) {
                emR = 235; emG = 195; emB = 135;
            } else {
                float grad = 0.45f + 0.55f * (1.0f - (v - 0.22f) / 0.66f);
                if (bayVar > 0.50f) {
                    emR = ToU8(0.85f * grad); emG = ToU8(0.62f * grad); emB = ToU8(0.32f * grad);
                } else {
                    emR = ToU8(0.38f * grad); emG = ToU8(0.68f * grad); emB = ToU8(0.82f * grad);
                }
            }
        }
    }
};

class BillboardSignSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        bool frame = (u < 0.035f || u > 0.965f || v < 0.055f || v > 0.945f);
        if (frame) {
            r = 36; g = 40; b = 48;
            h = 0.92f;
            rough = 0.34f;
            metal = 0.88f;
            ao = 0.74f;
            emR = emG = emB = 0;
            return;
        }

        // Graphic Vice-City / Miami LED Billboard
        float sx = (u - 0.035f) / 0.93f;
        float sy = (v - 0.055f) / 0.89f;
        float ledGrid = 0.92f + 0.08f * sinf(sx * 160.0f) * sinf(sy * 90.0f);

        // Diagonal sunset gradient backdrop (magenta -> coral -> golden -> teal)
        float diag = Clamp(sx * 0.35f + sy * 0.75f, 0.0f, 1.0f);
        float cr = Lerp(0.95f, 0.14f, Smoothstep(0.45f, 0.95f, diag));
        float cg = Lerp(0.22f, 0.78f, Smoothstep(0.15f, 0.85f, diag));
        float cb = Lerp(0.76f, 0.96f, Smoothstep(0.20f, 0.90f, diag));

        // Glowing golden retro sun disc on left side
        float dx = (sx - 0.24f) * 1.6f;
        float dy = (sy - 0.45f);
        float sunDist = sqrtf(dx * dx + dy * dy);
        if (sunDist < 0.26f && (sy < 0.46f || fmodf(sy * 28.0f, 1.0f) > 0.32f)) {
            cr = 1.00f; cg = Lerp(0.88f, 0.35f, sy); cb = 0.18f;
        }

        // Stylized skyline silhouette at bottom of billboard
        int colIdx = static_cast<int>(floorf(sx * 18.0f));
        float bH = 0.14f + 0.18f * Hash01(colIdx, 7, 1024);
        if (sy > 1.0f - bH) {
            cr *= 0.22f; cg *= 0.22f; cb *= 0.34f;
        }

        // Crisp stylized headline typography bars on right side
        if (sx > 0.44f && sx < 0.90f && sy > 0.20f && sy < 0.66f) {
            bool stripe1 = (sy > 0.22f && sy < 0.35f && fmodf(sx * 14.0f, 1.0f) < 0.78f);
            bool stripe2 = (sy > 0.42f && sy < 0.51f && sx < 0.84f && fmodf(sx * 18.0f, 1.0f) < 0.75f);
            bool accentBar = (sy > 0.56f && sy < 0.63f && sx < 0.76f);
            if (stripe1 || stripe2) {
                cr = 0.98f; cg = 0.98f; cb = 1.00f;
            } else if (accentBar) {
                cr = 0.16f; cg = 0.96f; cb = 0.98f;
            }
        }

        cr *= ledGrid; cg *= ledGrid; cb *= ledGrid;
        r = ToU8(cr); g = ToU8(cg); b = ToU8(cb);
        emR = r; emG = g; emB = b;
        h = 0.45f;
        rough = 0.16f;
        metal = 0.05f;
        ao = 1.0f;
    }
};

class NeonTrimSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float ex = std::min(u, 1.0f - u);
        float ey = std::min(v, 1.0f - v);
        float edgeGlow = Lerp(0.84f, 1.0f, Smoothstep(0.0f, 0.18f, std::min(ex, ey)));
        uint8_t c = ToU8(edgeGlow);
        r = c; g = c; b = ToU8(std::min(1.0f, edgeGlow * 1.02f));
        emR = r; emG = g; emB = b;
        h = 0.65f * edgeGlow;
        rough = 0.15f;
        metal = 0.0f;
        ao = 1.0f;
    }
};

class BeachSandSampler : public ProcSamplerBase {
public:
    void Sample(float u, float v, int, int, int,
                uint8_t& r, uint8_t& g, uint8_t& b,
                float& h, float& rough, float& metal, float& ao,
                uint8_t& emR, uint8_t& emG, uint8_t& emB) const override {
        float n1 = FbmTile(u, v, 8.0f);
        float grain = FbmTile(u, v, 64.0f);
        float ripple = 0.5f + 0.5f * sinf((u * 18.0f + v * 10.0f + n1 * 2.5f) * 6.28318f);
        float shade = 0.88f + 0.08f * ripple + 0.06f * grain;
        r = ToU8(0.88f * shade);
        g = ToU8(0.76f * shade);
        b = ToU8(0.54f * shade);
        h = 0.45f * ripple + 0.35f * n1 + 0.20f * grain;
        rough = 0.88f;
        metal = 0.0f;
        ao = 0.84f + 0.16f * ripple;
        emR = emG = emB = 0;
    }
};

} // namespace

void TexturePack::Release() {
    if (albedo)   { albedo->Release(); albedo = nullptr; }
    if (normal)   { normal->Release(); normal = nullptr; }
    if (orm)      { orm->Release(); orm = nullptr; }
    if (emissive) { emissive->Release(); emissive = nullptr; }
}

bool TextureFactory::Init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    m_dev = dev;
    m_ctx = ctx;

    const uint8_t white[4]  = {255, 255, 255, 255};
    const uint8_t flatN[4]  = {128, 128, 255, 255};
    const uint8_t defOrm[4] = {255, 140, 0, 255};
    const uint8_t black[4]  = {0, 0, 0, 255};

    m_white      = CreateFromRGBA(white,  1, 1, false);
    m_flatNormal = CreateFromRGBA(flatN,  1, 1, false);
    m_defaultOrm = CreateFromRGBA(defOrm, 1, 1, false);
    m_black      = CreateFromRGBA(black,  1, 1, false);

    m_packs[static_cast<int>(ProcMatId::AsphaltRoad)]      = BuildHeightPBRPack(512, 0.24f, AsphaltSampler{});
    m_packs[static_cast<int>(ProcMatId::SidewalkConcrete)] = BuildHeightPBRPack(512, 0.42f, SidewalkSampler{});
    m_packs[static_cast<int>(ProcMatId::SkyscraperGlass)]  = BuildHeightPBRPack(512, 0.55f, GlassFacadeSampler{});
    m_packs[static_cast<int>(ProcMatId::TowerConcrete)]    = BuildHeightPBRPack(512, 0.75f, TowerConcreteSampler{});
    m_packs[static_cast<int>(ProcMatId::CommercialBrick)]  = BuildHeightPBRPack(512, 1.15f, CommercialBrickSampler{});
    m_packs[static_cast<int>(ProcMatId::BridgeSteel)]      = BuildHeightPBRPack(256, 1.25f, BridgeSteelSampler{});
    m_packs[static_cast<int>(ProcMatId::SeawallConcrete)]  = BuildHeightPBRPack(256, 1.10f, SeawallSampler{});
    m_packs[static_cast<int>(ProcMatId::UrbanGrass)]       = BuildHeightPBRPack(256, 0.90f, UrbanGrassSampler{});
    m_packs[static_cast<int>(ProcMatId::StorefrontNeon)]   = BuildHeightPBRPack(512, 0.60f, StorefrontNeonSampler{});
    m_packs[static_cast<int>(ProcMatId::BillboardSign)]    = BuildHeightPBRPack(512, 0.35f, BillboardSignSampler{});
    m_packs[static_cast<int>(ProcMatId::NeonTrim)]         = BuildHeightPBRPack(128, 0.20f, NeonTrimSampler{});
    m_packs[static_cast<int>(ProcMatId::BeachSand)]        = BuildHeightPBRPack(256, 0.65f, BeachSandSampler{});

    Log::Info("TextureFactory initialized 12 procedural PBR material packs.");
    return (m_white != nullptr);
}

void TextureFactory::Shutdown() {
    for (auto& p : m_packs) p.Release();
    if (m_white)      { m_white->Release(); m_white = nullptr; }
    if (m_flatNormal) { m_flatNormal->Release(); m_flatNormal = nullptr; }
    if (m_defaultOrm) { m_defaultOrm->Release(); m_defaultOrm = nullptr; }
    if (m_black)      { m_black->Release(); m_black = nullptr; }
}

ID3D11ShaderResourceView* TextureFactory::CreateFromRGBA(const uint8_t* rgba, int w, int h, bool generateMips) {
    if (!m_dev || !m_ctx || !rgba || w <= 0 || h <= 0) return nullptr;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = generateMips ? 0 : 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (generateMips ? D3D11_BIND_RENDER_TARGET : 0);
    td.MiscFlags = generateMips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &tex)) || !tex) return nullptr;
    m_ctx->UpdateSubresource(tex, 0, nullptr, rgba, static_cast<UINT>(w) * 4, 0);

    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = generateMips ? static_cast<UINT>(-1) : 1;

    ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(m_dev->CreateShaderResourceView(tex, &sd, &srv)) && srv && generateMips) {
        m_ctx->GenerateMips(srv);
    }
    tex->Release();
    return srv;
}

ID3D11ShaderResourceView* TextureFactory::CreateFromEncodedMemory(const uint8_t* bytes, size_t len, int maxDim) {
    if (!bytes || len == 0) return nullptr;
    int w = 0, h = 0, comp = 0;
    uint8_t* decoded = stbi_load_from_memory(bytes, static_cast<int>(len), &w, &h, &comp, 4);
    if (!decoded || w <= 0 || h <= 0) {
        if (decoded) stbi_image_free(decoded);
        return nullptr;
    }

    std::vector<uint8_t> cur(decoded, decoded + static_cast<size_t>(w) * h * 4);
    stbi_image_free(decoded);

    while (w > maxDim || h > maxDim) {
        int nw = std::max(1, w / 2);
        int nh = std::max(1, h / 2);
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4);
        for (int y = 0; y < nh; ++y) {
            int sy = std::min(y * 2, h - 1);
            int sy1 = std::min(sy + 1, h - 1);
            for (int x = 0; x < nw; ++x) {
                int sx = std::min(x * 2, w - 1);
                int sx1 = std::min(sx + 1, w - 1);
                for (int c = 0; c < 4; ++c) {
                    int s = cur[(sy * w + sx) * 4 + c]
                          + cur[(sy * w + sx1) * 4 + c]
                          + cur[(sy1 * w + sx) * 4 + c]
                          + cur[(sy1 * w + sx1) * 4 + c];
                    next[(y * nw + x) * 4 + c] = static_cast<uint8_t>(s / 4);
                }
            }
        }
        cur.swap(next);
        w = nw;
        h = nh;
    }

    return CreateFromRGBA(cur.data(), w, h, true);
}

TexturePack TextureFactory::BuildHeightPBRPack(int size, float normalStrength, const ProcSamplerBase& sampler) {
    size_t count = static_cast<size_t>(size) * size;
    std::vector<uint8_t> alb(count * 4, 255);
    std::vector<uint8_t> orm(count * 4, 255);
    std::vector<uint8_t> nrm(count * 4, 255);
    std::vector<uint8_t> ems(count * 4, 0);
    std::vector<float>   heights(count, 0.0f);
    bool hasEmissive = false;

    for (int y = 0; y < size; ++y) {
        float v = static_cast<float>(y) / static_cast<float>(size);
        for (int x = 0; x < size; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(size);
            size_t idx = static_cast<size_t>(y) * size + x;
            uint8_t r = 0, g = 0, b = 0, eR = 0, eG = 0, eB = 0;
            float h = 0.0f, rough = 0.6f, metal = 0.0f, ao = 1.0f;
            sampler.Sample(u, v, x, y, size, r, g, b, h, rough, metal, ao, eR, eG, eB);

            alb[idx * 4 + 0] = r; alb[idx * 4 + 1] = g; alb[idx * 4 + 2] = b; alb[idx * 4 + 3] = 255;
            orm[idx * 4 + 0] = ToU8(ao);
            orm[idx * 4 + 1] = ToU8(rough);
            orm[idx * 4 + 2] = ToU8(metal);
            orm[idx * 4 + 3] = 255;
            ems[idx * 4 + 0] = eR; ems[idx * 4 + 1] = eG; ems[idx * 4 + 2] = eB; ems[idx * 4 + 3] = 255;
            if (eR > 0 || eG > 0 || eB > 0) hasEmissive = true;
            heights[idx] = h;
        }
    }

    for (int y = 0; y < size; ++y) {
        int ym = (y - 1 + size) % size;
        int yp = (y + 1) % size;
        for (int x = 0; x < size; ++x) {
            int xm = (x - 1 + size) % size;
            int xp = (x + 1) % size;
            float dhdx = (heights[static_cast<size_t>(y) * size + xp] - heights[static_cast<size_t>(y) * size + xm]) * normalStrength;
            float dhdy = (heights[static_cast<size_t>(yp) * size + x]  - heights[static_cast<size_t>(ym) * size + x]) * normalStrength;
            Vec3 n = Normalize({-dhdx, -dhdy, 1.0f});
            size_t idx = static_cast<size_t>(y) * size + x;
            nrm[idx * 4 + 0] = ToU8(n.x * 0.5f + 0.5f);
            nrm[idx * 4 + 1] = ToU8(n.y * 0.5f + 0.5f);
            nrm[idx * 4 + 2] = ToU8(n.z * 0.5f + 0.5f);
            nrm[idx * 4 + 3] = 255;
        }
    }

    TexturePack tp;
    tp.albedo   = CreateFromRGBA(alb.data(), size, size, true);
    tp.normal   = CreateFromRGBA(nrm.data(), size, size, true);
    tp.orm      = CreateFromRGBA(orm.data(), size, size, true);
    if (hasEmissive) {
        tp.emissive = CreateFromRGBA(ems.data(), size, size, true);
    }
    return tp;
}

PbrMaterial TextureFactory::MakeProceduralMaterial(ProcMatId id) const {
    const TexturePack& tp = GetPack(id);
    PbrMaterial m;
    m.albedo   = tp.albedo ? tp.albedo : m_white;
    m.normal   = tp.normal ? tp.normal : m_flatNormal;
    m.orm      = tp.orm ? tp.orm : m_defaultOrm;
    m.emissive = tp.emissive ? tp.emissive : m_black;
    m.metallic = 1.0f;
    m.roughness = 1.0f;
    m.aoStrength = 1.0f;
    m.flags = MAT_HAS_ALBEDO_TEX | MAT_HAS_NORMAL_TEX | MAT_HAS_ORM_TEX;
    if (tp.emissive) {
        m.flags |= MAT_HAS_EMISSIVE_TEX;
    }

    if (id == ProcMatId::AsphaltRoad) {
        m.flags |= MAT_WET_ASPHALT;
    } else if (id == ProcMatId::SkyscraperGlass || id == ProcMatId::TowerConcrete || id == ProcMatId::CommercialBrick) {
        m.flags |= MAT_BUILDING_EMISSIVE | MAT_GLASS_FACADE;
        m.emissiveBoost = 1.15f;
    } else if (id == ProcMatId::StorefrontNeon) {
        m.flags |= MAT_GLASS_FACADE | MAT_NEON_EMISSIVE;
        m.emissiveBoost = 1.25f;
    } else if (id == ProcMatId::BillboardSign) {
        m.flags |= MAT_NEON_EMISSIVE;
        m.emissiveBoost = 1.45f;
        m.clearcoat = 0.35f;
    } else if (id == ProcMatId::NeonTrim) {
        m.flags |= MAT_NEON_EMISSIVE;
        m.emissiveBoost = 1.85f;
    } else if (id == ProcMatId::BridgeSteel) {
        m.clearcoat = 0.25f;
    }
    return m;
}

} // namespace eng