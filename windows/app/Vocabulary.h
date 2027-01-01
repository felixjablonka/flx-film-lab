#pragma once

#include "FrameGeometry.h"
#include "PrintBorder.h"

#include <QString>

#include <functional>
#include <optional>
#include <vector>

// Two names for the same control (ControlVocabulary.swift).
//
// The engine's parameters are darkroom quantities: print exposure in stops,
// contrast as an ISO range, density offsets, toe and shoulder. Most people
// come from Capture One or Lightroom, where the same operations are called
// Brightness, Contrast, Shadows, Highlights, Blacks and Whites, and where
// positive always means brighter. So the sliders are presented in that
// vocabulary and mapped onto the physical parameters here; the recipe keeps
// the physical quantities.
enum class Vocabulary { Photographic, Darkroom };

QString vocabularyName(Vocabulary v);

// A presented control: its two names, its range in presentation units, and
// the conversion to and from the physical parameter.
struct ControlSpec {
    QString photographicName, darkroomName;
    double low = -100, high = 100;
    int decimals = 0;
    QString unit;
    QString explanation;
    std::function<double(double)> toPhysical, fromPhysical;

    QString name(Vocabulary v) const { return v == Vocabulary::Photographic ? photographicName : darkroomName; }
    // The tooltip names the other vocabulary and the physical value, so the
    // friendly label never hides what is happening.
    QString help(Vocabulary v, double physical) const;
};

namespace controls {

extern const ControlSpec brightness, printExposure, shadowContrast, highlightContrast, shadows, highlights, blacks,
    whites, blacksRange, whitesRange, midtoneContrast, temperature, tint, highlightProtection, maskExposure,
    maskContrast;
// Contrast for a film whose softest grade is its own (ProfilePack.softestGrade).
ControlSpec contrast(float softest);

} // namespace controls

// The crop menu's proportions: those a crop is stored with (CropAspect), and
// 1:1, stored as the custom one of 1 to 1 it is (CropChoice on the Mac).
// Versions without 1:1 in the menu read it so.
struct CropChoice {
    QString name;
    CropAspect aspect;
    bool square = false;
};
const std::vector<CropChoice> &cropChoices();
// Which of them the menu shows for a crop. `typing`: Custom was chosen, or its
// sides are being typed, and it stays Custom while they are the same.
int cropChoice(const FrameGeometry &geometry, bool typing);

// The border's canvas menu (BorderCanvas on the Mac): as wide on every side,
// the proportions pictures are most often shown in, or any typed
// (PrintBorder::canvas).
struct BorderCanvas {
    QString name;
    std::optional<PrintBorder::Proportion> proportion;  // the sides it names; none for Even and Custom
    bool custom = false;
};
const std::vector<BorderCanvas> &borderCanvases();
// Which of them the menu shows for a border. `typing`: Custom was chosen, or
// its sides are being typed, and it stays Custom whatever they are.
int borderCanvas(const PrintBorder &border, bool typing);
