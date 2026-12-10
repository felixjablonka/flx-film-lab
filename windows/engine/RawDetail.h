#pragma once

#include "Mat3.h"

#include <vector>

// The decode's detail steps, after the demosaic and the colour transform, as
// raw developers default to them and as the Mac app has Apple's decoder do
// in principle: false colour suppressed, colour noise reduced, the capture's
// softness sharpened, and no luminance noise reduction (the film's grain is
// the texture). Each works on linear Rec.2020, w x h, and is the port's own
// implementation of a published method. The noise they adapt to is the
// picture's own (measureNoise).

// The picture's noise: the variance of its luminance against the level,
// a Y + b (shot noise and read noise), fitted to the median variance of the
// fine detail, a pixel less its 3x3 mean, at each level. Most of a picture is
// smooth enough at any level that the median there is the noise's; where a
// picture is all texture, it reads more noise than there is, and the steps
// act more gently.
struct Noise {
    double a = 0, b = 0;
    float variance(float y) const;
};
// Measured once, after the colour transform: of the luminance at full size,
// and of its 2x2 means, which the colour noise is reduced at.
struct PictureNoise {
    Noise full, half;
    // The half size's colour noise, R - Y and B - Y as 2x2 means: its
    // variance over the half size's luminance measure at the level. The
    // sensor's own noise through the decode's white balance, demosaic and
    // colour (frameNoiseRatios measures it); about 1.25 and 2.6 on a Z f.
    float chroma[2] = {1.25f, 2.6f};
    // The sharpening's two bands, the finest and the middle: their noise's
    // variance over the full size's luminance measure at the level (the
    // sensor's own noise through the decode, as chroma).
    float bands[2] = {1.0f, 0.8f};
};
PictureNoise measureNoise(const std::vector<float3> &rgb, int w, int h);
// What a fit takes, from every fourth pixel of a luminance plane each way
// (from (1, 1), short of the last row and column): its 3x3 mean and its
// distance from it. A GPU gathers the same and the CPU fits them.
constexpr int kNoiseStep = 4;
void noiseSamples(const std::vector<float> &y, int w, int h, std::vector<float2> &samples);
Noise fitNoise(std::vector<float2> &samples);

// A pixel without light amid well-lit ones, or with a channel more than four
// times the noise below black, as the demosaic leaves beside a point of light
// (its interpolation's negative lobes): it takes its eight neighbours'
// median, channel by channel. The colour steps would otherwise take its false
// colour and leave it black, or spread it. Where the neighbours' median is
// within four times the noise, the shadows' noise, nothing is touched.
void repairOvershoot(std::vector<float3> &rgb, int w, int h, const Noise &noise);

// False colour from the demosaic, moiré's colour: the colour differences
// R - G and B - G each through a 3x3 median, once (Freeman's method, as
// dcraw's median filter).
void suppressFalseColour(std::vector<float3> &rgb, int w, int h);

// Colour noise: the chroma, R - Y and B - Y in linear light, smoothed by a
// guided filter (He, Sun and Tang) whose guide is the luminance Y, so that
// the chroma keeps to the luminance's edges and is evened out between them,
// over some 14 x 14 pixels on a 24 MP picture. Each window's fit keeps the
// window's mean, so in linear light an area keeps its average colour (the
// cube roots it was once reduced in did not: their mean is not the light's,
// and a noisy or textured area's blue fell by up to 6%). An edge is where
// the guide's variance exceeds kChromaEdge times the noise's at the level;
// short of one, a window's slope is drawn towards its own colour, so its
// colour stays and only its light varies. What of a window's chroma the fit
// does not explain is colour detail where it stands above the colour noise
// expected there, and kept by as much (Wiener's weight, 1 - kChromaKeep
// noise / what is left): at base ISO nearly all of it, so a picture's colours
// stay as they were (DSC_0805 at ISO 100: the 99th percentile of the change
// over 32 px, 0.95 dE to 0.24); in a noisy flat area none. A pixel's channel
// goes no lower than black or where it was, less three times the noise there
// (a demosaic's lobe beside a lamp, far under black, would take a whole
// colour), the colour drawn in towards its grey first. The threshold matches
// Apple's decode at ISO 3200 on DSC_3708 (the chroma left on a brick wall).
constexpr float kChromaEdge = 2.0f, kChromaKeep = 1.0f;
void reduceColourNoise(std::vector<float3> &rgb, int w, int h, const PictureNoise &noise);

// Capture sharpening, as Apple's decode sharpens (measured on detail: an
// unsharp mask of sigma 1.15 px, amount 1, at ISO 100, 800 and 3200 alike,
// that moves no area's average): the luminance's mask in two bands, the
// finest (Y less its blur of sigma kSharpenFine) and the middle (that blur
// less one of kSharpenWide), each cored against its own noise,
// d^3 / (d^2 + (kSharpenCore sigma)^2), so a flat area's grain is hardly
// sharpened and the finest band, mostly noise at high ISO, is held back where
// the middle band's detail is not; kSharpenAmount times them added back. In
// linear light, so an area's light stays (on a perceptual scale, a textured
// area grew lighter: the forest of DSC_0086 by 7%); no pixel darkened below
// kSharpenFloor of its own light (beside a bright point the mask's undershoot
// took its neighbours under black). Applied as a ratio to all three
// channels, so a pixel's colour stays, and then each channel's regional
// average (over some 12 x 12 px) put back: a bright gap of blue sky in dark
// leaves, raised, had moved the area's colour towards blue by 1.5%. No clamp
// to the neighbours' range: one to the 3x3 held every peak of a texture where
// it was and left the decode a fifth softer than Apple's. Its overshoot at
// edges is under half of Apple's.
constexpr float kSharpenFine = 0.6f, kSharpenWide = 1.15f, kSharpenCore = 2.0f, kSharpenLevel = 2.0f,
                kSharpenAmount = 1.1f, kSharpenFloor = 0.4f;
void sharpenCapture(std::vector<float3> &rgb, int w, int h, const PictureNoise &noise);
// A Gaussian's taps for the detail steps, from -radius (ceil(3 sigma)), for the GPU's
std::vector<float> detailGaussian(float sigma);

// The picture's measure held to kSensorNoiseCap times a model's at a middle
// level (0.1): where it is above, its curve scaled down to that, else as it
// is. A ceiling, not a value: darktable's profiles sit on a scale that
// varies with the camera and the ISO (on flat areas of their files, 7 to 40
// times through the decode, some outliers over 100), so only a measure well
// beyond its camera's noise, a picture all texture, is brought down; at 3
// the forests of DSC_9469 and DSC_0086 come out as at 2, and no camera's
// smooth pictures are touched.
constexpr double kSensorNoiseCap = 3.0;
Noise cappedNoise(const Noise &measured, const Noise &model);
// A model's frame multiplied to stand for the port's measure (DecodePlan's sensorNoiseScale).
void scaleNoise(PictureNoise &noise, const double (&scale)[2]);
