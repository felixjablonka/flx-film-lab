#pragma once

#include <QJsonObject>

#include <array>
#include <optional>
#include <string>
#include <utility>

// A border round the finished print (the Mac's PrintBorder): the canvas the
// picture is laid on, in the middle, its colour, and how wide the border is.
//
// It is outside the picture. The film, the meters, the grain, the effects and
// the histogram never see it: it is drawn round the print on screen, and laid
// round its pixels as a file is written (writeExport).
struct PrintBorder {
    // The canvas's sides to each other.
    struct Proportion {
        double width = 1, height = 1;
        bool operator==(const Proportion &) const = default;
    };
    // A colour as sRGB encodes it, beyond 0 to 1 for one sRGB cannot hold.
    struct Colour {
        double red = 1, green = 1, blue = 1;
        bool operator==(const Colour &) const = default;
        static Colour white() { return {1, 1, 1}; }
        static Colour black() { return {0, 0, 0}; }
        // the colour of one's own until another is chosen: a warm light grey
        static Colour standard() { return {216.0 / 255, 207.0 / 255, 192.0 / 255}; }
    };
    static constexpr double kStandardWidth = 0.05;
    static constexpr double kNarrowest = 0, kWidest = 0.5;
    // The longest side of a file, what a JPEG holds, and the most pixels, so
    // that a 16-bit TIFF stays under the 4 GB it can be.
    static constexpr int kLongestSide = 65500;
    static constexpr int kMostPixels = 600000000;

    // Off keeps the rest, to come back to.
    bool enabled = true;
    // The canvas's proportions; none is a border as wide on every side.
    std::optional<Proportion> canvas;
    Colour colour;
    // How wide the border is where it is narrowest, as a share of the
    // picture's short edge.
    double width = kStandardWidth;

    bool operator==(const PrintBorder &) const = default;

    // The canvas of a picture w x h, which lies in its middle: the smallest of
    // its proportions that leaves the border its width on every side.
    std::pair<double, double> canvasOf(double w, double h) const;

    // Where a picture lies on its canvas, in pixels.
    struct Layout {
        int width = 0, height = 0;                  // the canvas, and the file
        int pictureWidth = 0, pictureHeight = 0;    // the picture on it
        int x = 0, y = 0;                           // and its top left corner
        bool operator==(const Layout &) const = default;
    };
    // canvasOf in whole pixels, for a file. `longEdge` is the canvas's, its
    // picture made smaller to fit (0: the full size); a picture is never
    // enlarged. A border as wide all round is so to the pixel, and a canvas of
    // a proportion has it to the pixel, the picture then at most half a pixel
    // off its middle.
    Layout layout(int w, int h, int longEdge = 0) const;

    // The colour as a file in this output space holds it, each channel 0 to 1:
    // one the space cannot hold is clipped to it, on screen as in the file.
    std::array<double, 3> components(const std::string &colorSpace) const;

    // Nearer white than black, for what is drawn over it.
    bool isLight() const;

private:
    std::optional<double> ratio() const;
    double share() const;
};

// The Mac's Codable form. Whatever is missing is as it starts: a border saved
// by another version never costs a picture its settings.
PrintBorder printBorderFromJson(const QJsonObject &json);
QJsonObject printBorderToJson(const PrintBorder &border);
