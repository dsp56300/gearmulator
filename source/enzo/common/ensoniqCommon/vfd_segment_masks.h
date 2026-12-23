#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ensoniq::vfd
{
struct SegmentMaskCache
{
    int cellW = 0;
    int cellH = 0;
    int pad = 0;
    int spriteW = 0;
    int spriteH = 0;
    std::array<std::vector<uint8_t>, 16> coreAlpha{};
    std::array<std::vector<uint8_t>, 16> glowAlpha{};
};

inline constexpr std::array<uint16_t, 16> kSegmentBits = {
    0x0001, 0x0002, 0x0004, 0x0008,
    0x0010, 0x0020, 0x0040, 0x0080,
    0x0100, 0x0200, 0x0400, 0x0800,
    0x1000, 0x2000, 0x4000, 0x8000
};

namespace detail
{
struct Point
{
    float x = 0.0f;
    float y = 0.0f;
};

struct SegmentLine
{
    float x0, y0, x1, y1;
};

// Centre lines in glyph units, y down. The same table as the skin's Soniq Studio font
// (studioVfd.ttf), so the hardware display and the small readouts match.
// The underline sits closer to the glyph than in the font, inside the cell.
inline constexpr std::array<SegmentLine, 16> kSegmentLines = {{
    {-1.85f, -3.3f, 1.85f, -3.3f}, {2.0f, -3.1f, 2.0f, -0.18f}, {2.0f, 0.18f, 2.0f, 3.1f},
    {-1.85f, 3.3f, 1.85f, 3.3f}, {-2.0f, 0.18f, -2.0f, 3.1f}, {-2.0f, -3.1f, -2.0f, -0.18f},
    {-1.88f, 0.0f, -0.1f, 0.0f}, {0.1f, 0.0f, 1.88f, 0.0f},
    {0.0f, -3.15f, 0.0f, -0.18f}, {0.0f, 0.18f, 0.0f, 3.15f},
    {-1.73f, 2.93f, -0.1f, 0.12f}, {-1.73f, -2.93f, -0.1f, -0.12f},
    {0.1f, -0.12f, 1.73f, -2.93f}, {0.1f, 0.12f, 1.73f, 2.93f},
    {2.45f, 2.86f, 2.45f, 2.86f}, {-2.2f, 4.12f, 2.2f, 4.12f}
}};

inline constexpr float kStraightHalfWidth = 0.409f;
inline constexpr float kDiagonalHalfWidth = 0.358f;
inline constexpr float kUnderlineHalfWidth = 0.15f;
inline constexpr float kDotHalfSize = 0.45f;

// Glyph units to base cell units (24 x 35). Same aspect and slant as the font
// (105 x 108 font units per glyph unit, 8 font units of slant), sized to fill the cell.
inline constexpr float kBaseCellW = 24.0f;
inline constexpr float kBaseCellH = 35.0f;
inline constexpr float kGlyphScaleY = 4.233f;
inline constexpr float kGlyphScaleX = kGlyphScaleY * 105.0f / 108.0f;
inline constexpr float kGlyphSlant = kGlyphScaleY * 8.0f / 108.0f;
inline constexpr float kGlyphCenterX = 12.0f;
inline constexpr float kGlyphCenterY = 16.5f;

// Area of the convex polygon _poly inside the pixel [x, x + 1] x [y, y + 1].
inline float pixelCoverage(const std::vector<Point>& _poly, const float _x, const float _y)
{
    std::vector<Point> a(_poly);
    std::vector<Point> b;
    b.reserve(a.size() + 4);

    // Sutherland-Hodgman against the four pixel edges.
    const auto clip = [&](const auto& _inside, const auto& _intersect)
    {
        b.clear();
        for (size_t i = 0; i < a.size(); ++i)
        {
            const Point& p = a[i];
            const Point& q = a[(i + 1) % a.size()];
            const bool pIn = _inside(p);
            const bool qIn = _inside(q);
            if (pIn)
                b.push_back(p);
            if (pIn != qIn)
                b.push_back(_intersect(p, q));
        }
        std::swap(a, b);
    };

    const auto atX = [](const float _edge)
    {
        return [_edge](const Point& _p, const Point& _q)
        {
            const float t = (_edge - _p.x) / (_q.x - _p.x);
            return Point{_edge, _p.y + (_q.y - _p.y) * t};
        };
    };
    const auto atY = [](const float _edge)
    {
        return [_edge](const Point& _p, const Point& _q)
        {
            const float t = (_edge - _p.y) / (_q.y - _p.y);
            return Point{_p.x + (_q.x - _p.x) * t, _edge};
        };
    };

    const float x1 = _x + 1.0f;
    const float y1 = _y + 1.0f;
    clip([_x](const Point& _p) { return _p.x >= _x; }, atX(_x));
    if (a.empty())
        return 0.0f;
    clip([x1](const Point& _p) { return _p.x <= x1; }, atX(x1));
    if (a.empty())
        return 0.0f;
    clip([_y](const Point& _p) { return _p.y >= _y; }, atY(_y));
    if (a.empty())
        return 0.0f;
    clip([y1](const Point& _p) { return _p.y <= y1; }, atY(y1));
    if (a.size() < 3)
        return 0.0f;

    float area = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const Point& p = a[i];
        const Point& q = a[(i + 1) % a.size()];
        area += p.x * q.y - q.x * p.y;
    }
    return std::min(1.0f, std::abs(area) * 0.5f);
}

inline void fillPolygon(std::vector<uint8_t>& _mask, const int _w, const int _h, const std::vector<Point>& _poly)
{
    float minX = _poly[0].x, maxX = _poly[0].x, minY = _poly[0].y, maxY = _poly[0].y;
    for (const auto& p : _poly)
    {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }

    const int sx = std::max(0, static_cast<int>(std::floor(minX)));
    const int ex = std::min(_w - 1, static_cast<int>(std::floor(maxX)));
    const int sy = std::max(0, static_cast<int>(std::floor(minY)));
    const int ey = std::min(_h - 1, static_cast<int>(std::floor(maxY)));

    for (int y = sy; y <= ey; ++y)
    {
        for (int x = sx; x <= ex; ++x)
        {
            const float c = pixelCoverage(_poly, static_cast<float>(x), static_cast<float>(y));
            if (c <= 0.0f)
                continue;
            auto& dst = _mask[static_cast<size_t>(y) * static_cast<size_t>(_w) + static_cast<size_t>(x)];
            dst = static_cast<uint8_t>(std::min(255, dst + static_cast<int>(std::lround(c * 255.0f))));
        }
    }
}

// The cell's top left corner lands on sprite pixel (_originX, _originY), which may be fractional.
inline void drawSegmentMask(std::vector<uint8_t>& _mask,
                            const int _spriteW,
                            const int _spriteH,
                            const size_t _segment,
                            const float _cellW,
                            const float _cellH,
                            const float _originX,
                            const float _originY)
{
    const float sx = _cellW / kBaseCellW;
    const float sy = _cellH / kBaseCellH;

    const auto toPixel = [&](const float _gx, const float _gy)
    {
        const float bx = kGlyphCenterX + kGlyphScaleX * _gx - kGlyphSlant * _gy;
        const float by = kGlyphCenterY + kGlyphScaleY * _gy;
        return Point{_originX + bx * sx, _originY + by * sy};
    };

    // Stroke widths follow the mean scale so horizontal, vertical and diagonal strokes
    // stay equally thick when the cell is stretched.
    const float strokeScale = std::sqrt(kGlyphScaleX * sx * kGlyphScaleY * sy);

    const auto& line = kSegmentLines[_segment];
    const Point p0 = toPixel(line.x0, line.y0);
    std::vector<Point> poly;

    if (_segment == 14)
    {
        const float h = kDotHalfSize * strokeScale;
        poly = {{p0.x - h, p0.y - h}, {p0.x + h, p0.y - h}, {p0.x + h, p0.y + h}, {p0.x - h, p0.y + h}};
        fillPolygon(_mask, _spriteW, _spriteH, poly);
        return;
    }

    const Point p1 = toPixel(line.x1, line.y1);
    const float length = std::hypot(p1.x - p0.x, p1.y - p0.y);
    if (length <= 0.0f)
        return;

    const float dx = (p1.x - p0.x) / length;
    const float dy = (p1.y - p0.y) / length;
    const float halfWidth = (_segment == 15 ? kUnderlineHalfWidth
                             : _segment < 10 ? kStraightHalfWidth
                             : kDiagonalHalfWidth) * strokeScale;
    const float cut = _segment == 15 ? 0.0f : std::min(0.25f * strokeScale, length * 0.24f);

    // Bar with pointed ends, as in the font.
    const std::array<Point, 6> outline = {{
        {0.0f, 0.0f}, {cut, halfWidth}, {length - cut, halfWidth},
        {length, 0.0f}, {length - cut, -halfWidth}, {cut, -halfWidth}
    }};
    for (const auto& o : outline)
    {
        if (cut == 0.0f && o.y == 0.0f)
            continue;
        poly.push_back({p0.x + o.x * dx - o.y * dy, p0.y + o.x * dy + o.y * dx});
    }
    fillPolygon(_mask, _spriteW, _spriteH, poly);
}

inline void boxBlur(std::vector<uint8_t>& _data, const int _w, const int _h, const int _radius)
{
    std::vector<uint8_t> tmp(_data.size(), 0);
    const int window = _radius * 2 + 1;

    for (int y = 0; y < _h; ++y)
    {
        const auto* src = &_data[static_cast<size_t>(y) * static_cast<size_t>(_w)];
        auto* dst = &tmp[static_cast<size_t>(y) * static_cast<size_t>(_w)];
        int sum = 0;
        for (int x = -_radius; x <= _radius; ++x)
            sum += src[std::clamp(x, 0, _w - 1)];
        for (int x = 0; x < _w; ++x)
        {
            dst[x] = static_cast<uint8_t>((sum + window / 2) / window);
            sum += src[std::clamp(x + _radius + 1, 0, _w - 1)];
            sum -= src[std::clamp(x - _radius, 0, _w - 1)];
        }
    }

    for (int x = 0; x < _w; ++x)
    {
        int sum = 0;
        for (int y = -_radius; y <= _radius; ++y)
            sum += tmp[static_cast<size_t>(std::clamp(y, 0, _h - 1)) * static_cast<size_t>(_w) + static_cast<size_t>(x)];
        for (int y = 0; y < _h; ++y)
        {
            _data[static_cast<size_t>(y) * static_cast<size_t>(_w) + static_cast<size_t>(x)] = static_cast<uint8_t>((sum + window / 2) / window);
            sum += tmp[static_cast<size_t>(std::clamp(y + _radius + 1, 0, _h - 1)) * static_cast<size_t>(_w) + static_cast<size_t>(x)];
            sum -= tmp[static_cast<size_t>(std::clamp(y - _radius, 0, _h - 1)) * static_cast<size_t>(_w) + static_cast<size_t>(x)];
        }
    }
}

// Three box passes approximate a Gaussian with the spread of one box of _radius,
// which keeps the glow round instead of square.
inline void blurMask(std::vector<uint8_t>& _outBlurred,
                     const std::vector<uint8_t>& _inMask,
                     const int _w,
                     const int _h,
                     const int _radius)
{
    _outBlurred = _inMask;
    if (_radius <= 0)
        return;

    const float variance = static_cast<float>(_radius * (_radius + 1)) / 3.0f;
    const int passRadius = std::max(1, static_cast<int>(std::lround((std::sqrt(1.0f + 4.0f * variance) - 1.0f) * 0.5f)));
    for (int i = 0; i < 3; ++i)
        boxBlur(_outBlurred, _w, _h, passRadius);
}
} // namespace detail

// _offsetX/_offsetY place the cell at a fractional pixel position inside the sprite, for
// cells whose pitch is not a whole number of pixels. Draw the sprite at the integer part
// of the cell position minus pad.
inline SegmentMaskCache buildSegmentMaskCache(const float cellW,
                                              const float cellH,
                                              const int pad = 4,
                                              const int blurRadius = 3,
                                              const int coreSubtractDivisor = 3,
                                              const float offsetX = 0.0f,
                                              const float offsetY = 0.0f)
{
    SegmentMaskCache cache;
    cache.cellW = static_cast<int>(std::ceil(cellW));
    cache.cellH = static_cast<int>(std::ceil(cellH));

    if (cellW <= 0.0f || cellH <= 0.0f)
        return cache;

    // Keep glow appearance stable across different render resolutions by scaling
    // pad/blur from base-cell units to actual cell size.
    const float scaleX = cellW / detail::kBaseCellW;
    const float scaleY = cellH / detail::kBaseCellH;
    const float scale = std::max(0.1f, std::min(scaleX, scaleY));

    const int effectivePad = std::max(1, static_cast<int>(std::lround(static_cast<float>(pad) * scale)));
    const int effectiveBlurRadius = std::max(1, static_cast<int>(std::lround(static_cast<float>(blurRadius) * scale)));

    cache.pad = effectivePad;
    cache.spriteW = static_cast<int>(std::ceil(offsetX + cellW)) + (effectivePad * 2) + 1;
    cache.spriteH = static_cast<int>(std::ceil(offsetY + cellH)) + (effectivePad * 2) + 1;

    const float originX = static_cast<float>(effectivePad) + offsetX;
    const float originY = static_cast<float>(effectivePad) + offsetY;

    for (size_t seg = 0; seg < kSegmentBits.size(); ++seg)
    {
        auto& core = cache.coreAlpha[seg];
        core.assign(static_cast<size_t>(cache.spriteW) * static_cast<size_t>(cache.spriteH), 0);
        detail::drawSegmentMask(core, cache.spriteW, cache.spriteH, seg, cellW, cellH, originX, originY);

        std::vector<uint8_t> blurred;
        detail::blurMask(blurred, core, cache.spriteW, cache.spriteH, effectiveBlurRadius);

        auto& glow = cache.glowAlpha[seg];
        glow.resize(blurred.size());

        for (size_t i = 0; i < blurred.size(); ++i)
        {
            const int coreValue = core[i];
            const int glowValue = std::max(0, static_cast<int>(blurred[i]) - coreValue / std::max(1, coreSubtractDivisor));
            glow[i] = static_cast<uint8_t>(std::min(255, glowValue));
        }
    }

    return cache;
}
} // namespace ensoniq::vfd
