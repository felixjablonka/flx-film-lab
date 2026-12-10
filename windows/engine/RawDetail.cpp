#include "RawDetail.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <mutex>
#include <thread>

namespace {

constexpr float kR = 0.2627f, kG = 0.6780f, kB = 0.0593f;     // Rec.2020's luminance

float luminance(const float3 &p) { return kR * p.x + kG * p.y + kB * p.z; }

// Cube roots in double, rounded to float: the Mac's and Windows's
// libraries round these differently in float, and alike once in double, so
// the two decode alike
float cubeRoot(float v) { return float(std::cbrt(double(v))); }

// n items split over the cores.
void parallel(int n, const std::function<void(int, int)> &body)
{
    const int threads = std::max(1, int(std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    const int chunk = (n + threads - 1) / threads;
    for (int t = 0; t < threads; ++t) {
        const int begin = t * chunk, end = std::min(n, begin + chunk);
        if (begin < end)
            pool.emplace_back(body, begin, end);
    }
    for (std::thread &t : pool)
        t.join();
}

// The mean over the (2r + 1)^2 square around each pixel, the square cut to
// the picture at its edges: running sums along the rows, then down strips
// of columns.
std::vector<float> boxMean(const std::vector<float> &in, int w, int h, int r)
{
    std::vector<float> rows(in.size()), out(in.size());
    parallel(h, [&](int begin, int end) {
        for (int y = begin; y < end; ++y) {
            const float *src = &in[size_t(y) * w];
            float *dst = &rows[size_t(y) * w];
            double sum = 0;
            for (int x = 0; x <= std::min(r, w - 1); ++x)
                sum += src[x];
            for (int x = 0; x < w; ++x) {
                dst[x] = float(sum / (std::min(w - 1, x + r) - std::max(0, x - r) + 1));
                if (x + r + 1 < w)
                    sum += src[x + r + 1];
                if (x - r >= 0)
                    sum -= src[x - r];
            }
        }
    });
    const int strip = 64;
    parallel((w + strip - 1) / strip, [&](int begin, int end) {
        for (int s = begin; s < end; ++s) {
            const int x0 = s * strip, x1 = std::min(w, x0 + strip);
            std::vector<double> sum(size_t(x1 - x0));
            for (int y = 0; y <= std::min(r, h - 1); ++y)
                for (int x = x0; x < x1; ++x)
                    sum[size_t(x - x0)] += rows[size_t(y) * w + x];
            for (int y = 0; y < h; ++y) {
                const double count = std::min(h - 1, y + r) - std::max(0, y - r) + 1;
                for (int x = x0; x < x1; ++x) {
                    double &v = sum[size_t(x - x0)];
                    out[size_t(y) * w + x] = float(v / count);
                    if (y + r + 1 < h)
                        v += rows[size_t(y + r + 1) * w + x];
                    if (y - r >= 0)
                        v -= rows[size_t(y - r) * w + x];
                }
            }
        }
    });
    return out;
}

// A Gaussian blur of a w x h plane, edges clamped.
void gaussian(const float *in, float *out, float *scratch, int w, int h, const std::vector<float> &kernel)
{
    const int r = int(kernel.size() / 2);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float sum = 0;
            for (int i = -r; i <= r; ++i)
                sum += kernel[size_t(i + r)] * in[size_t(y) * w + std::clamp(x + i, 0, w - 1)];
            scratch[size_t(y) * w + x] = sum;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float sum = 0;
            for (int i = -r; i <= r; ++i)
                sum += kernel[size_t(i + r)] * scratch[size_t(std::clamp(y + i, 0, h - 1)) * w + x];
            out[size_t(y) * w + x] = sum;
        }
}

std::vector<float> gaussianKernel(float sigma)
{
    const int r = std::max(1, int(std::ceil(3 * sigma)));
    std::vector<float> k(size_t(2 * r + 1));
    float total = 0;
    for (int i = -r; i <= r; ++i)
        total += k[size_t(i + r)] = float(std::exp(-double(i * i) / (2.0 * sigma * sigma)));
    for (float &v : k)
        v /= total;
    return k;
}

} // namespace

std::vector<float> detailGaussian(float sigma) { return gaussianKernel(sigma); }

float Noise::variance(float y) const { return float(std::max(1e-12, a * std::max(double(y), 0.0) + b)); }

void noiseSamples(const std::vector<float> &y, int w, int h, std::vector<float2> &samples)
{
    const std::vector<float> mean = boxMean(y, w, h, 1);
    samples.clear();
    for (int j = 1; j + 1 < h; j += kNoiseStep)
        for (int i = 1; i + 1 < w; i += kNoiseStep) {
            const size_t k = size_t(j) * w + i;
            samples.push_back({mean[k], std::abs(y[k] - mean[k])});
        }
}

Noise fitNoise(std::vector<float2> &samples)
{
    constexpr int kBins = 48;                   // thirds of a stop, from 2^-14 to 2^2
    std::vector<std::vector<float>> detail(kBins);
    for (const float2 &s : samples) {
        if (s.x <= 0)
            continue;
        const int bin = int(std::floor((std::log2(double(s.x)) + 14) * 3));
        if (bin >= 0 && bin < kBins)
            detail[size_t(bin)].push_back(s.y);
    }
    // the variance of a pixel less its 3x3 mean is 8/9 of the noise's;
    // weighted least squares on relative errors
    double s00 = 0, s01 = 0, s11 = 0, t0 = 0, t1 = 0;
    std::vector<std::pair<double, double>> points;
    for (int b = 0; b < kBins; ++b) {
        std::vector<float> &d = detail[size_t(b)];
        if (d.size() < 200)
            continue;
        std::nth_element(d.begin(), d.begin() + long(d.size() / 2), d.end());
        const double sigma = 1.4826 * d[d.size() / 2], variance = sigma * sigma * 9 / 8;
        const double level = std::exp2((b + 0.5) / 3 - 14);
        // a level whose pixels hardly differ is flat, clipped highlights
        // most often, with no noise to measure: it would pull the fit to
        // nought (and on a GPU it differs by the rounding of a mean)
        if (sigma < 1e-5 * level)
            continue;
        points.emplace_back(level, variance);
        const double weight = double(d.size()) / (variance * variance);
        s00 += weight * level * level;
        s01 += weight * level;
        s11 += weight;
        t0 += weight * level * variance;
        t1 += weight * variance;
    }
    Noise noise;
    const double det = s00 * s11 - s01 * s01;
    if (points.empty())
        return noise;
    if (det > 0) {
        noise.a = (t0 * s11 - t1 * s01) / det;
        noise.b = (s00 * t1 - s01 * t0) / det;
    }
    // either term negative: the other alone
    if (det <= 0 || noise.a < 0 || noise.b < 0) {
        const double a = s00 > 0 ? t0 / s00 : 0, b = s11 > 0 ? t1 / s11 : 0;
        double ea = 0, eb = 0;
        for (const auto &[level, variance] : points) {
            ea += std::pow(std::log(std::max(a * level, 1e-30) / variance), 2);
            eb += std::pow(std::log(std::max(b, 1e-30) / variance), 2);
        }
        noise.a = ea < eb ? a : 0;
        noise.b = ea < eb ? 0 : b;
    }
    return noise;
}

PictureNoise measureNoise(const std::vector<float3> &rgb, int w, int h)
{
    const size_t n = size_t(w) * h;
    std::vector<float> y(n);
    for (size_t i = 0; i < n; ++i)
        y[i] = luminance(rgb[i]);
    PictureNoise noise;
    std::vector<float2> samples;
    noiseSamples(y, w, h, samples);
    noise.full = fitNoise(samples);
    // the 2x2 means, as the colour noise's guide is made
    const int sw = (w + 1) / 2, sh = (h + 1) / 2;
    std::vector<float> half(size_t(sw) * sh);
    for (int j = 0; j < sh; ++j)
        for (int i = 0; i < sw; ++i) {
            float sum = 0;
            int count = 0;
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx)
                    if (2 * i + dx < w && 2 * j + dy < h) {
                        sum += y[size_t(2 * j + dy) * w + 2 * i + dx];
                        ++count;
                    }
            half[size_t(j) * sw + i] = sum / float(count);
        }
    noiseSamples(half, sw, sh, samples);
    noise.half = fitNoise(samples);
    return noise;
}

namespace {

// The median of nine.
float median9(float *v)
{
    std::nth_element(v, v + 4, v + 9);
    return v[4];
}

} // namespace

void repairOvershoot(std::vector<float3> &rgb, int w, int h, const Noise &noise)
{
    const size_t n = size_t(w) * h;
    std::vector<float> y(n);
    for (size_t i = 0; i < n; ++i)
        y[i] = luminance(rgb[i]);
    // the pixels to repair, and what they become, found first and then
    // written, so a repair does not feed the next
    std::vector<std::pair<size_t, float3>> repairs;
    std::mutex lock;
    parallel(h, [&](int begin, int end) {
        std::vector<std::pair<size_t, float3>> found;
        float l[8], c[3][8];
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < w; ++i) {
                const size_t k = size_t(j) * w + i;
                // without light, or with a channel below black: beside a
                // bright light the demosaic's lobes take one channel under
                // (DSC_0805's lamps: blue to -0.8) while the luminance stays
                const float3 &p = rgb[k];
                const float lowestChannel = std::min({p.x, p.y, p.z});
                if (y[k] > 0 && lowestChannel >= 0)
                    continue;
                int m = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy)
                            continue;
                        const size_t q = size_t(std::clamp(j + dy, 0, h - 1)) * w + std::clamp(i + dx, 0, w - 1);
                        l[m] = y[q];
                        for (int ch = 0; ch < 3; ++ch)
                            c[ch][m] = rgb[q][ch];
                        ++m;
                    }
                std::nth_element(l, l + 4, l + 8);
                const float median = l[4];
                const float sigma = std::sqrt(noise.variance(median));
                if (median <= 4 * sigma)
                    continue;                   // in the shadows' noise: left as it is
                // A channel within four times the noise of black is the
                // noise's: a saturated colour's weakest channel goes under
                // by chance, and taking those too changed a tenth of a
                // picture. Beyond it, the changes brought the port nearer
                // Apple's decode at three in four of the pixels they moved.
                if (y[k] > 0 && lowestChannel > -4 * sigma)
                    continue;
                float3 v;
                for (int ch = 0; ch < 3; ++ch) {
                    std::nth_element(c[ch], c[ch] + 4, c[ch] + 8);
                    v[ch] = c[ch][4];
                }
                found.emplace_back(k, v);
            }
        const std::scoped_lock hold(lock);
        repairs.insert(repairs.end(), found.begin(), found.end());
    });
    for (const auto &[k, v] : repairs)
        rgb[k] = v;
}

void suppressFalseColour(std::vector<float3> &rgb, int w, int h)
{
    const size_t n = size_t(w) * h;
    std::vector<float> rg(n), bg(n);
    for (size_t i = 0; i < n; ++i) {
        rg[i] = rgb[i].x - rgb[i].y;
        bg[i] = rgb[i].z - rgb[i].y;
    }
    parallel(h, [&](int begin, int end) {
        float a[9], b[9];
        for (int y = begin; y < end; ++y)
            for (int x = 0; x < w; ++x) {
                int k = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx, ++k) {
                        const size_t i = size_t(std::clamp(y + dy, 0, h - 1)) * w + std::clamp(x + dx, 0, w - 1);
                        a[k] = rg[i];
                        b[k] = bg[i];
                    }
                float3 &p = rgb[size_t(y) * w + x];
                p.x = p.y + median9(a);
                p.z = p.y + median9(b);
            }
    });
}

namespace {

// The guided filter's slopes and offsets for the two chroma planes over
// their guide, at half size (He and Sun's fast form), each then the mean over
// the window again, with the share of what the fit leaves that is kept.
// A window's slope is drawn towards the window's own colour, its mean chroma
// over its mean light, by the edge threshold: as far as the guide varies
// within its noise, the colour stays the window's and only the light varies
// pixel to pixel. Drawn towards none (He's), the slope flattened a warm
// colour's chroma, which falls as the light rises, so a window's dark pixels
// took its bright pixels' chroma: DSC_3708's darkest areas lost 8% of their
// blue at ISO 3200. The colour is trusted as far as the window's light stands
// above three times its noise.
struct ChromaFit {
    std::vector<float> a1, b1, a2, b2;
    std::vector<float> keep1, keep2;
};

ChromaFit fitChroma(const std::vector<float> &guide, const std::vector<float> &c1, const std::vector<float> &c2,
                    int sw, int sh, int r, const PictureNoise &noise)
{
    const size_t sn = size_t(sw) * sh;
    const std::vector<float> meanI = boxMean(guide, sw, sh, r);
    std::vector<float> scratch(sn);
    for (size_t k = 0; k < sn; ++k)
        scratch[k] = guide[k] * guide[k];
    const std::vector<float> meanII = boxMean(scratch, sw, sh, r);
    ChromaFit fit;
    for (int channel = 0; channel < 2; ++channel) {
        const std::vector<float> &p = channel == 0 ? c1 : c2;
        const std::vector<float> meanP = boxMean(p, sw, sh, r);
        for (size_t k = 0; k < sn; ++k)
            scratch[k] = p[k] * guide[k];
        const std::vector<float> meanIP = boxMean(scratch, sw, sh, r);
        for (size_t k = 0; k < sn; ++k)
            scratch[k] = p[k] * p[k];
        const std::vector<float> meanPP = boxMean(scratch, sw, sh, r);
        std::vector<float> a(sn), b(sn), keep(sn);
        for (size_t k = 0; k < sn; ++k) {
            const float level = meanI[k], var = noise.half.variance(level);
            const float varI = std::max(0.0f, meanII[k] - level * level);
            const float cov = meanIP[k] - level * meanP[k];
            const float varP = std::max(0.0f, meanPP[k] - meanP[k] * meanP[k]);
            const float epsilon = kChromaEdge * var;
            const float trust = level > 0 ? level * level / (level * level + 9 * var) : 0.0f;
            const float own = level > 0 ? meanP[k] / level * trust : 0.0f;
            a[k] = (cov + epsilon * own) / (varI + epsilon);
            b[k] = meanP[k] - a[k] * level;
            // what the fit leaves in the window against the colour noise there
            const float left = std::max(varP - 2 * a[k] * cov + a[k] * a[k] * varI, 1e-20f);
            keep[k] = std::max(0.0f, 1 - kChromaKeep * noise.chroma[channel] * var / left);
        }
        (channel == 0 ? fit.a1 : fit.a2) = boxMean(a, sw, sh, r);
        (channel == 0 ? fit.b1 : fit.b2) = boxMean(b, sw, sh, r);
        (channel == 0 ? fit.keep1 : fit.keep2) = boxMean(keep, sw, sh, r);
    }
    return fit;
}

// A plane of half another's size, brought up to that size's pixel (x, y):
// bilinear, the larger's pixel centre at (x - 0.5) / 2 in the smaller.
float upAt(const std::vector<float> &v, int sw, int sh, int x, int y)
{
    const float sy = std::clamp((y - 0.5f) / 2, 0.0f, float(sh - 1));
    const int y0 = int(sy), y1 = std::min(y0 + 1, sh - 1);
    const float fy = sy - float(y0);
    const float sx = std::clamp((x - 0.5f) / 2, 0.0f, float(sw - 1));
    const int x0 = int(sx), x1 = std::min(x0 + 1, sw - 1);
    const float fx = sx - float(x0);
    const float top = v[size_t(y0) * sw + x0] * (1 - fx) + v[size_t(y0) * sw + x1] * fx;
    const float bottom = v[size_t(y1) * sw + x0] * (1 - fx) + v[size_t(y1) * sw + x1] * fx;
    return top * (1 - fy) + bottom * fy;
}

} // namespace

void reduceColourNoise(std::vector<float3> &rgb, int w, int h, const PictureNoise &noise)
{
    // the guide and the chroma at half size (the fast guided filter, He and
    // Sun): their means over 2 x 2
    const int sw = (w + 1) / 2, sh = (h + 1) / 2;
    const size_t sn = size_t(sw) * sh;
    std::vector<float> guide(sn), c1(sn), c2(sn);
    parallel(sh, [&](int begin, int end) {
        for (int y = begin; y < end; ++y)
            for (int x = 0; x < sw; ++x) {
                float g = 0, a = 0, b = 0;
                int count = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const int fx = 2 * x + dx, fy = 2 * y + dy;
                        if (fx >= w || fy >= h)
                            continue;
                        const float3 &p = rgb[size_t(fy) * w + fx];
                        const float i = luminance(p);
                        g += i;
                        a += p.x - i;
                        b += p.z - i;
                        ++count;
                    }
                const size_t k = size_t(y) * sw + x;
                guide[k] = g / float(count);
                c1[k] = a / float(count);
                c2[k] = b / float(count);
            }
    });

    // a window of 7 x 7 at half size, some 14 x 14 at full size, on a picture
    // 6000 wide, and as large on others: wider takes the colour of small
    // details with the noise; narrower left blotches of its size at ISO 3200
    const int r = std::max(1, int(std::lround(3.0 * std::max(w, h) / 6000)));
    const ChromaFit fit = fitChroma(guide, c1, c2, sw, sh, r, noise);

    // at full size: a and b brought up, applied to the pixel's own luminance,
    // which stays as it is
    parallel(h, [&](int begin, int end) {
        for (int y = begin; y < end; ++y) {
            for (int x = 0; x < w; ++x) {
                float3 &p = rgb[size_t(y) * w + x];
                const float i = luminance(p);
                // The chroma may move a pixel's colour, never take a channel
                // below black or below where the pixel had it, beyond three
                // times the noise there: beside a bright light of one colour,
                // the light's chroma came onto a dark pixel and took a channel
                // far under (DSC_0805's lamps: blue to -7.8, magenta specks in
                // the print). So it is drawn in towards the pixel's grey, i,
                // until none goes lower. The noise's own excursions below
                // black are left to it: held at black, a dark area's weakest
                // channel was lifted on average (DSC_3708's shadows, blue by
                // 1.4%).
                const float lowest = std::min({0.0f, p.x, p.y, p.z}) - 3 * std::sqrt(noise.full.variance(i));
                float dr = upAt(fit.a1, sw, sh, x, y) * i + upAt(fit.b1, sw, sh, x, y);
                float db = upAt(fit.a2, sw, sh, x, y) * i + upAt(fit.b2, sw, sh, x, y);
                // the colour detail kept: of what the pixel's chroma has beyond the fit
                dr += upAt(fit.keep1, sw, sh, x, y) * (p.x - i - dr);
                db += upAt(fit.keep2, sw, sh, x, y) * (p.z - i - db);
                const float dg = -(kR * dr + kB * db) / kG;
                float t = 1;
                for (const float d : {dr, dg, db})
                    if (d < 0)
                        t = std::min(t, (i - lowest) / -d);
                const float red = i + t * dr, blue = i + t * db;
                p = {red, (i - kR * red - kB * blue) / kG, blue};
            }
        }
    });
}

namespace {

// A picture's 4x4 block means (the last row or column of blocks shorter
// where the picture does not divide), then their 3x3 means (the GPU's
// boxMean of radius 1).
std::vector<float3> regionalMeans(const std::vector<float3> &rgb, int w, int h)
{
    const int qw = (w + 3) / 4, qh = (h + 3) / 4;
    std::vector<float3> blocks(size_t(qw) * qh), out(blocks.size());
    parallel(qh, [&](int begin, int end) {
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < qw; ++i) {
                float3 sum;
                int count = 0;
                for (int y = 4 * j; y < std::min(h, 4 * j + 4); ++y)
                    for (int x = 4 * i; x < std::min(w, 4 * i + 4); ++x) {
                        sum += rgb[size_t(y) * w + x];
                        ++count;
                    }
                blocks[size_t(j) * qw + i] = sum * (1.0f / float(count));
            }
    });
    parallel(qh, [&](int begin, int end) {
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < qw; ++i) {
                // the window cut to the picture at its edges, as boxMean's
                float3 sum;
                int count = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (j + dy >= 0 && j + dy < qh && i + dx >= 0 && i + dx < qw) {
                            sum += blocks[size_t(j + dy) * qw + i + dx];
                            ++count;
                        }
                out[size_t(j) * qw + i] = sum * (1.0f / float(count));
            }
    });
    return out;
}

// A quarter-size plane at a full-size pixel: bilinear, the full-size pixel's
// centre at (x + 0.5) / 4 - 0.5 in the quarter's.
float3 quarterAt(const std::vector<float3> &v, int qw, int qh, int x, int y)
{
    const float sx = std::clamp((x + 0.5f) / 4 - 0.5f, 0.0f, float(qw - 1)), sy = std::clamp((y + 0.5f) / 4 - 0.5f, 0.0f, float(qh - 1));
    const int x0 = int(sx), y0 = int(sy), x1 = std::min(x0 + 1, qw - 1), y1 = std::min(y0 + 1, qh - 1);
    const float fx = sx - float(x0), fy = sy - float(y0);
    const float3 top = v[size_t(y0) * qw + x0] * (1 - fx) + v[size_t(y0) * qw + x1] * fx;
    const float3 bottom = v[size_t(y1) * qw + x0] * (1 - fx) + v[size_t(y1) * qw + x1] * fx;
    return top * (1 - fy) + bottom * fy;
}

} // namespace

void sharpenCapture(std::vector<float3> &rgb, int w, int h, const PictureNoise &noise)
{
    const size_t n = size_t(w) * h;
    std::vector<float> y(n), fine(n), wide(n), level(n), scratch(n);
    parallel(h, [&](int begin, int end) {
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < w; ++i)
                y[size_t(j) * w + i] = luminance(rgb[size_t(j) * w + i]);
    });
    auto blur = [&](const std::vector<float> &in, std::vector<float> &out, const std::vector<float> &taps) {
        // along the rows, then down the columns, the edges clamped
        const int r = int(taps.size() / 2);
        parallel(h, [&](int begin, int end) {
            for (int j = begin; j < end; ++j)
                for (int i = 0; i < w; ++i) {
                    float sum = 0;
                    for (int t = -r; t <= r; ++t)
                        sum += taps[size_t(t + r)] * in[size_t(j) * w + std::clamp(i + t, 0, w - 1)];
                    scratch[size_t(j) * w + i] = sum;
                }
        });
        parallel(h, [&](int begin, int end) {
            for (int j = begin; j < end; ++j)
                for (int i = 0; i < w; ++i) {
                    float sum = 0;
                    for (int t = -r; t <= r; ++t)
                        sum += taps[size_t(t + r)] * scratch[size_t(std::clamp(j + t, 0, h - 1)) * w + i];
                    out[size_t(j) * w + i] = sum;
                }
        });
    };
    blur(y, fine, gaussianKernel(kSharpenFine));
    blur(y, wide, gaussianKernel(kSharpenWide));
    blur(y, level, gaussianKernel(kSharpenLevel));
    const std::vector<float3> before = regionalMeans(rgb, w, h);
    parallel(h, [&](int begin, int end) {
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < w; ++i) {
                const size_t k = size_t(j) * w + i;
                if (!(y[k] > 1e-6f))
                    continue;
                const float v = noise.full.variance(level[k]);
                auto core = [&](float d, float share) {
                    return d * d * d / (d * d + kSharpenCore * kSharpenCore * share * v + 1e-30f);
                };
                const float sharpened = std::max(
                    y[k] + kSharpenAmount * (core(y[k] - fine[k], noise.bands[0]) + core(fine[k] - wide[k], noise.bands[1])),
                    kSharpenFloor * y[k]);
                rgb[k] *= sharpened / y[k];
            }
    });
    // each channel's regional average put back
    const std::vector<float3> after = regionalMeans(rgb, w, h);
    const int qw = (w + 3) / 4, qh = (h + 3) / 4;
    parallel(h, [&](int begin, int end) {
        for (int j = begin; j < end; ++j)
            for (int i = 0; i < w; ++i) {
                const float3 b = quarterAt(before, qw, qh, i, j), a = quarterAt(after, qw, qh, i, j);
                float3 &p = rgb[size_t(j) * w + i];
                for (int c = 0; c < 3; ++c)
                    if (b[c] > 1e-7f && a[c] > 1e-7f)
                        p[c] *= std::clamp(b[c] / a[c], 0.5f, 2.0f);
            }
    });
}

void scaleNoise(PictureNoise &noise, const double (&scale)[2])
{
    noise.full.a *= scale[0];
    noise.full.b *= scale[0];
    noise.half.a *= scale[1];
    noise.half.b *= scale[1];
}

Noise cappedNoise(const Noise &measured, const Noise &model)
{
    constexpr float kLevel = 0.1f;
    const double ceiling = kSensorNoiseCap * model.variance(kLevel), at = measured.variance(kLevel);
    if (!(model.variance(kLevel) > 1e-12f) || at <= ceiling)
        return measured;
    // the picture's own curve, scaled down to the ceiling: a model's shape
    // is not to be trusted (darktable's read noise runs low on some cameras)
    Noise held;
    held.a = measured.a * ceiling / at;
    held.b = measured.b * ceiling / at;
    return held;
}
