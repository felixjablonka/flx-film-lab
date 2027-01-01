#include "PrintBorder.h"

#include "Resampler.h"

#include <algorithm>
#include <cmath>

namespace {

using Vec = std::array<double, 3>;
using Matrix = std::array<Vec, 3>;      // rows

Vec times(const Matrix &m, const Vec &v)
{
    Vec out{};
    for (size_t r = 0; r < 3; ++r)
        out[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2];
    return out;
}

Matrix times(const Matrix &a, const Matrix &b)
{
    Matrix out{};
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c)
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
    return out;
}

Matrix inverse(const Matrix &m)
{
    const auto minor = [&](size_t r, size_t c) {
        const size_t r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
        return m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1];
    };
    const double d = m[0][0] * minor(0, 0) + m[0][1] * minor(0, 1) + m[0][2] * minor(0, 2);
    Matrix out{};
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c)
            out[c][r] = minor(r, c) / d;
    return out;
}

struct Chromaticity {
    double x, y;
    Vec xyz() const { return {x / y, 1, (1 - x - y) / y}; }
};

constexpr Chromaticity kD65{0.3127, 0.3290}, kD50{0.34567, 0.35850};

// Linear light of these primaries and this white to XYZ under D50, as an ICC
// profile holds it: the white moved by Bradford's cone responses.
Matrix toConnection(Chromaticity r, Chromaticity g, Chromaticity b, Chromaticity white)
{
    const Vec R = r.xyz(), G = g.xyz(), B = b.xyz(), W = white.xyz();
    const Matrix primaries{{{R[0], G[0], B[0]}, {R[1], G[1], B[1]}, {R[2], G[2], B[2]}}};
    const Vec s = times(inverse(primaries), W);
    Matrix m = primaries;
    for (Vec &row : m)
        for (size_t c = 0; c < 3; ++c)
            row[c] *= s[c];
    const Matrix bradford{{{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
    const Vec from = times(bradford, W), to = times(bradford, kD50.xyz());
    Matrix scale{};
    for (size_t i = 0; i < 3; ++i)
        scale[i][i] = to[i] / from[i];
    return times(inverse(bradford), times(scale, times(bradford, m)));
}

Matrix connection(const std::string &space)
{
    if (space == "Display P3")
        return toConnection({0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, kD65);
    if (space == "ITU-R BT.2020")
        return toConnection({0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}, kD65);
    if (space == "ProPhoto RGB")
        return toConnection({0.734699, 0.265301}, {0.159597, 0.840403}, {0.036598, 0.000105}, kD50);
    return toConnection({0.640, 0.330}, {0.300, 0.600}, {0.150, 0.060}, kD65);
}

} // namespace

// The canvas's width to its height, none for a border as wide all round.
std::optional<double> PrintBorder::ratio() const
{
    if (!canvas || !(canvas->width > 0) || !(canvas->height > 0))
        return std::nullopt;
    const double r = canvas->width / canvas->height;
    return std::isfinite(r) ? std::optional(std::clamp(r, 0.01, 100.0)) : std::nullopt;
}

double PrintBorder::share() const
{
    return std::isfinite(width) ? std::clamp(width, kNarrowest, kWidest) : kStandardWidth;
}

std::pair<double, double> PrintBorder::canvasOf(double pictureWidth, double pictureHeight) const
{
    const double border = share() * std::min(pictureWidth, pictureHeight);
    const double w = pictureWidth + 2 * border, h = pictureHeight + 2 * border;
    const std::optional<double> r = ratio();
    if (!r || !(w > 0) || !(h > 0))
        return {w, h};
    return w < h * *r ? std::pair(h * *r, h) : std::pair(w, w / *r);
}

PrintBorder::Layout PrintBorder::layout(int w, int h, int longEdge) const
{
    const double border = std::round(share() * double(std::min(w, h)));
    double cw = double(w) + 2 * border, ch = double(h) + 2 * border;
    const std::optional<double> r = ratio();
    if (r) {
        if (cw < ch * *r)
            cw = std::round(ch * *r);
        else
            ch = std::round(cw / *r);
    }
    const double longSide = std::max(cw, ch);
    const double limit = std::min(double(longEdge > 0 ? longEdge : kLongestSide), double(kLongestSide));
    const double scale = std::min({1.0, limit / longSide, std::sqrt(double(kMostPixels) / (cw * ch))});
    const auto placed = [](int width, int height, int pw, int ph) {
        return Layout{width, height, pw, ph, (width - pw) / 2, (height - ph) / 2};
    };
    if (!(scale < 1))
        return placed(int(cw), int(ch), w, h);
    const int edge = std::max(1, int(std::round(longSide * scale)));
    const auto scaled = [&](int side) { return std::max(1, int(std::round(double(side) * scale))); };
    if (!r) {
        const int b = int(std::round(border * scale));
        const int inside = std::max(1, edge - 2 * b);
        const int across = std::max(1, int(std::round(double(inside) * double(std::min(w, h)) / double(std::max(w, h)))));
        const int pw = w >= h ? inside : across, ph = w >= h ? across : inside;
        return placed(pw + 2 * b, ph + 2 * b, pw, ph);
    }
    const auto [fw, fh] = resampler::exportSize(int(cw), int(ch), edge);
    return placed(fw, fh, std::min(fw, scaled(w)), std::min(fh, scaled(h)));
}

std::array<double, 3> PrintBorder::components(const std::string &space) const
{
    Vec v{colour.red, colour.green, colour.blue};
    for (double &c : v)
        c = std::isfinite(c) ? c : 0;
    if (space != "sRGB") {
        // each curve mirrored below black, for a colour sRGB cannot hold
        const auto decode = [](double c) {
            const double a = std::abs(c);
            return std::copysign(a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4), c);
        };
        const bool proPhoto = space == "ProPhoto RGB";
        const auto encode = [&](double c) {
            const double a = std::abs(c);
            return std::copysign(proPhoto ? std::pow(a, 1 / 1.80078125)
                                          : a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1 / 2.4) - 0.055, c);
        };
        static const Matrix fromSrgb = connection("sRGB");
        v = times(times(inverse(connection(space)), fromSrgb), Vec{decode(v[0]), decode(v[1]), decode(v[2])});
        for (double &c : v)
            c = encode(c);
    }
    // white and black to the last bit, whatever the conversion rounds
    for (double &c : v)
        c = c > 1 - 1e-4 ? 1 : (c < 1e-4 ? 0 : c);
    return v;
}

bool PrintBorder::isLight() const
{
    return 0.2126 * colour.red + 0.7152 * colour.green + 0.0722 * colour.blue > 0.5;
}

PrintBorder printBorderFromJson(const QJsonObject &o)
{
    PrintBorder b;
    b.enabled = o.value("enabled").toBool(b.enabled);
    b.width = o.value("width").toDouble(b.width);
    if (const QJsonValue v = o.value("canvas"); v.isObject()) {
        const QJsonObject c = v.toObject();
        b.canvas = PrintBorder::Proportion{c.value("width").toDouble(), c.value("height").toDouble()};
    }
    if (const QJsonValue v = o.value("colour"); v.isObject()) {
        const QJsonObject c = v.toObject();
        b.colour = {c.value("red").toDouble(1), c.value("green").toDouble(1), c.value("blue").toDouble(1)};
    }
    return b;
}

QJsonObject printBorderToJson(const PrintBorder &b)
{
    QJsonObject o{{"enabled", b.enabled},
                  {"colour", QJsonObject{{"red", b.colour.red}, {"green", b.colour.green}, {"blue", b.colour.blue}}},
                  {"width", b.width}};
    if (b.canvas)
        o.insert("canvas", QJsonObject{{"width", b.canvas->width}, {"height", b.canvas->height}});
    return o;
}
