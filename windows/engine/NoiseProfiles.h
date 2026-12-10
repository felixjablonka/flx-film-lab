#pragma once

#include <string>

// darktable's camera noise profiles (third_party/darktable/noiseprofiles.json,
// GPL-3.0 as the port), read by the port itself: for a camera and an ISO,
// darktable's model of its sensor's noise, the green channel's variance
// a x + b of a value x from black 0 to white 1, white balance unity, in
// darktable's own measure (its profiling tool's: the median of a 2x2 Haar
// detail of a demosaiced frame, over 0.6745, squared).
struct NoiseProfileMatch {
    bool found = false;
    double a = 0, b = 0;            // b held at 0 and above: darktable's fits go under in deep shadow
    std::string camera;             // the profile's maker and model, as the file has them
};

// As darktable finds a profile: the file's maker within the camera's (any
// case), the model exactly (RawSpeed's names, which darktable's are), else
// without regard to case, spaces and punctuation; profiles marked skip left
// out; between the two ISOs around, a and b linear in the ISO, as darktable
// interpolates; the lowest or highest beyond them. The file is read once.
NoiseProfileMatch darktableNoiseProfile(const std::string &path, const std::string &make, const std::string &model,
                                        double iso);

// darktable's measure against the port's own, through the decode: the Haar
// detail of a demosaiced channel holds a fraction of the noise (a quarter of
// a single pixel's, less as the demosaic averages neighbours), and a raw
// file's noise is coarser than the white noise sensorNoise draws, so its half
// size holds more. Measured as the port's own estimate over the profile on
// smooth pictures and flat areas: at full size 12 to 17 on a Nikon Z f, Z 7
// and Leica M (Typ 240), but 5 to 46 over 59 Bayer files from seven cameras
// and 32 X-Trans files from nine (eight newer Fujifilms from raw.pixls.us),
// with the camera and the ISO (a Ricoh GR IIIx's to over 100 in places); at
// half size up to 50 on Bayer, 73 on X-Trans. darktable's profiles were made
// over the years with its tools and demosaics changing. So a profile is a
// ceiling (kSensorNoiseCap times it), set so no tested camera's own noise
// is above it, and not the noise: per size, Bayer then X-Trans.
constexpr double kDarktableFull[2] = {14, 16}, kDarktableHalf[2] = {20, 25};
// A raw value's own variance (a DNG's NoiseProfile) through the decode: at
// full size as it is; at half size the files' coarser noise, as on Bayer.
constexpr double kRawFull = 1, kRawHalf = 1.4;
