#include "Relief.h"
#include <cmath>

namespace
{
constexpr float kNearWidth = 1.32f, kFarWidth = 1.10f;       // of a crest, relative to the window

float mixed (float a, float b, float t) { return a + (b - a) * t; }
juce::uint32 pack (juce::Colour c) { return c.getPixelARGB().getInARGBMaskOrder(); }

juce::uint32 blend (juce::uint32 under, juce::uint32 over, float alpha) noexcept   // both opaque
{
    const auto a = (juce::uint32) (juce::jlimit (0.0f, 1.0f, alpha) * 256.0f), b = 256u - a;
    const auto rb = (((under & 0x00ff00ffu) * b + (over & 0x00ff00ffu) * a) >> 8) & 0x00ff00ffu;
    const auto g  = (((under & 0x0000ff00u) * b + (over & 0x0000ff00u) * a) >> 8) & 0x0000ff00u;
    return 0xff000000u | rb | g;
}

float smooth (const Relief::Line& v, float at) noexcept      // Catmull-Rom
{
    const int last = Relief::kPoints - 1, i = juce::jlimit (0, last - 1, (int) at);
    const float t = juce::jlimit (0.0f, 1.0f, at - (float) i);
    const float a = v[(size_t) juce::jmax (0, i - 1)], b = v[(size_t) i], c = v[(size_t) i + 1], d = v[(size_t) juce::jmin (last, i + 2)];
    return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}
}

const Relief::Light& Relief::dusk()
{
    using C = juce::Colour;
    static const Light l { C (0xff141c2b), C (0xff2c3750), C (0xff6b5a73), C (0xffd58f76), C (0x8cffc496), C (0xffa3747b), C (0xff6c5a75), C (0xff35405f), C (0xff141d30),
                           C (0xffffd6be), C (0xffffa65c), C (0xffee7446), 0.50f };
    return l;
}

const Relief::Light& Relief::morning()
{
    using C = juce::Colour;
    static const Light l { C (0xffb9cfd6), C (0xffd3dcd9), C (0xffe6e2d6), C (0xfff3dcc4), C (0xe6fff4de), C (0xffc6cec9), C (0xff8fa9ad), C (0xff4f7580), C (0xff1f4351),
                           C (0xffffffff), C (0xffff5c2e), C (0xffe8481f), 0.70f };
    return l;
}

float Relief::place (float hz) noexcept
{
    const float p = std::log (hz / kLow) / std::log (kHigh / kLow);
    return 0.5f + (p - 0.5f) * kNearWidth;
}

void Relief::push (const Line& height, const Line& taken)
{
    for (size_t i = ridges.size() - 1; i > 0; --i) ridges[i] = ridges[i - 1];
    setFront (height, taken);
}

void Relief::setFront (const Line& height, const Line& taken) { ridges[0].height = height; ridges[0].taken = taken; }
void Relief::clear() { for (auto& r : ridges) r = {}; }

void Relief::draw (juce::Image& image, const Light& light, float step, float horizonY, float groundY, float scale)
{
    const int w = image.getWidth(), h = image.getHeight();
    if (w <= 0 || h <= 0) return;

    if (sky.getWidth() != w || sky.getHeight() != h || skyLight != &light || std::abs (skyHorizon - horizonY) > 0.5f)
    {
        sky = juce::Image (juce::Image::RGB, w, h, false, juce::SoftwareImageType());
        skyLight = &light;
        skyHorizon = horizonY;
        juce::Graphics g (sky);
        const float low = horizonY + (groundY - horizonY) * 0.45f;
        juce::ColourGradient air (light.skyTop, 0.0f, 0.0f, light.horizon, 0.0f, low, false);
        air.addColour (0.42, light.skyMiddle);
        air.addColour (0.75, light.skyLow);
        g.setGradientFill (air);
        g.fillAll();
        const float sx = 0.70f * (float) w, sy = horizonY * 0.96f;
        juce::ColourGradient glow (light.sun, sx, sy, light.sun.withAlpha (0.0f), sx + 0.40f * (float) w, sy, true);
        glow.addColour (0.5, light.sun.withMultipliedAlpha (0.36f));
        g.setGradientFill (glow);
        g.fillAll();

        // A grain finer than the eye, so that the sky has no steps in it.
        juce::Random grain (7);
        juce::Image::BitmapData d (sky, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                auto* p = d.getPixelPointer (x, y);
                const int n = grain.nextInt (5) - 2;
                for (int c = 0; c < 3; ++c) p[c] = (juce::uint8) juce::jlimit (0, 255, p[c] + n);
            }
    }

    // Where every crest passes in every column.
    const auto columns = (size_t) w;
    tops.resize (columns * (kRidges + 1));
    cuts.resize (tops.size());
    struct Look { float base, tall; juce::uint32 crown, foot, crest, ember, emberDeep; float crestAlpha; };
    std::array<Look, kRidges + 1> looks;
    int shown = 0;
    for (int k = 0; k <= kRidges; ++k)
    {
        const float back = ((float) k + step) / (float) kRidges;                      // 0: in front, 1: at the horizon
        if (back >= 1.0f) break;
        const float e = std::pow (1.0f - back, 1.55f);
        auto& l = looks[(size_t) k];
        l.base = mixed (horizonY, groundY, e);
        l.tall = (groundY - horizonY) * mixed (0.40f, 1.0f, e);
        const float width = mixed (kFarWidth, kNearWidth, e), perDb = (1.8f + 5.0f * e) * scale;
        const auto tone = e < 1.0f / 3.0f ? light.far.interpolatedWith (light.farMiddle, e * 3.0f)
                        : e < 2.0f / 3.0f ? light.farMiddle.interpolatedWith (light.nearMiddle, e * 3.0f - 1.0f)
                                          : light.nearMiddle.interpolatedWith (light.ground, e * 3.0f - 2.0f);
        l.crown = pack (tone.interpolatedWith (light.far, 0.10f));
        l.foot  = pack (tone.interpolatedWith (light.horizon, 0.16f * (1.0f - e)));
        l.crest = pack (light.crest);
        const float strength = 0.30f + 0.70f * e;
        l.ember     = pack (tone.interpolatedWith (light.ember, strength));
        l.emberDeep = pack (tone.interpolatedWith (light.emberDeep, strength));
        l.crestAlpha = light.crestAlpha * (0.35f + 0.65f * e);

        const auto& r = ridges[(size_t) k];
        float* top = tops.data() + (size_t) k * columns;
        float* cut = cuts.data() + (size_t) k * columns;
        const float first = (0.5f - 0.5f / width) * (float) (kPoints - 1), per = (float) (kPoints - 1) / (width * (float) w);
        for (int x = 0; x < w; ++x)
        {
            const float at = first + per * (float) x;
            const float height = juce::jmax (0.0f, smooth (r.height, at));
            top[x] = l.base - height * l.tall;
            cut[x] = top[x] - juce::jmax (0.0f, smooth (r.taken, at)) * juce::jmin (1.0f, height * 3.0f) * perDb;
        }
        shown = k + 1;
    }

    juce::Image::BitmapData from (sky, juce::Image::BitmapData::readOnly), to (image, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
    {
        const auto* s = from.getLinePointer (y);
        auto* d = reinterpret_cast<juce::uint32*> (to.getLinePointer (y));
        for (int x = 0; x < w; ++x, s += from.pixelStride) d[x] = reinterpret_cast<const juce::PixelRGB*> (s)->getInARGBMaskOrder() | 0xff000000u;
    }

    // From the back to the front, each crest down to where the next ones hide it.
    const int stride = to.lineStride / 4;
    auto* pixels = reinterpret_cast<juce::uint32*> (to.data);
    std::vector<float> hidden (columns, (float) h);           // the highest thing in front, per column
    std::vector<float> until (columns * (size_t) juce::jmax (1, shown));
    for (int k = 0; k < shown; ++k)
    {
        const float* cut = cuts.data() + (size_t) k * columns;
        float* limit = until.data() + (size_t) k * columns;
        for (size_t x = 0; x < columns; ++x) { limit[x] = hidden[x]; hidden[x] = juce::jmin (hidden[x], cut[x]); }
    }
    const float crestThick = juce::jmax (1.0f, 1.2f * scale);
    for (int k = shown; --k >= 0;)
    {
        const auto& l = looks[(size_t) k];
        const float* top = tops.data() + (size_t) k * columns;
        const float* cut = cuts.data() + (size_t) k * columns;
        const float* limit = until.data() + (size_t) k * columns;
        std::array<juce::uint32, 256> rock, fire;             // the shades of this mountain, and of what is taken from it
        for (size_t i = 0; i < 256; ++i) { rock[i] = blend (l.crown, l.foot, (float) i / 255.0f); fire[i] = blend (l.ember, l.emberDeep, (float) i / 255.0f); }
        const float shade = 1.0f / juce::jmax (1.0f, l.tall * 1.3f);
        for (int x = 0; x < w; ++x)
        {
            if (cut[x] >= limit[x]) continue;
            const int end = juce::jmin (h, (int) limit[x] + 1);
            const auto paint = [&] (float a, float b, const std::array<juce::uint32, 256>& shades, float zero, float slope)
            {
                const float start = juce::jmax (0.0f, a);
                int y = (int) start;
                const int last = juce::jmin (end, (int) std::ceil (b));
                if (y >= last) return;
                auto* p = pixels + (std::ptrdiff_t) y * stride + x;
                int at = (int) (((float) y - zero) * slope * 255.0f * 65536.0f);
                const int per = (int) (slope * 255.0f * 65536.0f);
                const auto shadeAt = [&shades] (int i) { return shades[(size_t) juce::jlimit (0, 255, i >> 16)]; };
                *p = blend (*p, shadeAt (at), 1.0f - (start - (float) y));   // the edge
                for (++y, p += stride, at += per; y < last; ++y, p += stride, at += per) *p = shadeAt (at);
            };
            if (top[x] - cut[x] > 0.15f) paint (cut[x], top[x] + 1.0f, fire, cut[x], 1.0f / juce::jmax (4.0f, top[x] - cut[x]));
            if (top[x] < limit[x])
            {
                paint (top[x], limit[x] + 1.0f, rock, l.base - l.tall, shade);
                const int y = (int) juce::jmax (0.0f, top[x]);   // light on the crest, as wide on a slope as on the flat
                const float steep = 0.5f * (top[juce::jmin (w - 1, x + 1)] - top[juce::jmax (0, x - 1)]);
                const float thick = juce::jmin (40.0f, crestThick * std::sqrt (1.0f + steep * steep));
                for (int i = 0; (float) i < thick + 1.0f && y + i < end; ++i)
                {
                    const float cover = juce::jlimit (0.0f, 1.0f, juce::jmin ((float) (y + i + 1), top[x] + thick) - juce::jmax ((float) (y + i), top[x]));
                    auto* p = pixels + (std::ptrdiff_t) (y + i) * stride + x;
                    *p = blend (*p, l.crest, cover * l.crestAlpha);
                }
            }
        }
    }
}
