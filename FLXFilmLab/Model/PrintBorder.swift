import Foundation
import CoreGraphics

/// A border round the finished print: the canvas the picture is laid on, in
/// the middle, its colour, and how wide the border is.
///
/// It is outside the picture. The film, the meters, the grain, the effects
/// and the histogram never see it: it is drawn round the print on screen, and
/// laid round its pixels as a file is written (`Exporter.write`).
struct PrintBorder: Codable, Equatable {
    /// The canvas's sides to each other.
    struct Proportion: Codable, Equatable {
        var width: Double
        var height: Double
    }

    /// A colour as sRGB encodes it, beyond 0 to 1 for one sRGB cannot hold.
    struct Colour: Codable, Equatable {
        var red: Double
        var green: Double
        var blue: Double

        static let white = Colour(red: 1, green: 1, blue: 1)
        static let black = Colour(red: 0, green: 0, blue: 0)
        /// The colour of one's own until another is chosen: a warm light grey.
        static let standard = Colour(red: 216.0 / 255, green: 207.0 / 255, blue: 192.0 / 255)
    }

    /// Off keeps the rest, to come back to.
    var enabled = true
    /// The canvas's proportions; nil is a border as wide on every side.
    var canvas: Proportion? = nil
    var colour = Colour.white
    /// How wide the border is where it is narrowest, as a share of the
    /// picture's short edge.
    var width = PrintBorder.standardWidth

    static let standardWidth = 0.05
    static let widths = 0.0...0.5
    /// The longest side of a file, what a JPEG holds, and the most pixels, so
    /// that a 16-bit TIFF stays under the 4 GB it can be.
    static let longestSide = 65_500
    static let mostPixels = 600_000_000

    init(enabled: Bool = true, canvas: Proportion? = nil, colour: Colour = .white,
         width: Double = PrintBorder.standardWidth) {
        self.enabled = enabled
        self.canvas = canvas
        self.colour = colour
        self.width = width
    }

    private enum CodingKeys: String, CodingKey { case enabled, canvas, colour, width }

    /// Whatever is missing is as it starts: a border saved by another version
    /// never costs a picture its settings.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        enabled = try c.decodeIfPresent(Bool.self, forKey: .enabled) ?? true
        canvas = try c.decodeIfPresent(Proportion.self, forKey: .canvas)
        colour = try c.decodeIfPresent(Colour.self, forKey: .colour) ?? .white
        width = try c.decodeIfPresent(Double.self, forKey: .width) ?? Self.standardWidth
    }

    /// The canvas's width to its height, nil for a border as wide all round.
    private var ratio: Double? {
        guard let canvas, canvas.width > 0, canvas.height > 0 else { return nil }
        let r = canvas.width / canvas.height
        return r.isFinite ? min(max(r, 0.01), 100) : nil
    }

    private var share: Double {
        width.isFinite ? min(max(width, Self.widths.lowerBound), Self.widths.upperBound) : Self.standardWidth
    }

    /// The canvas of a picture of `size`, which lies in its middle: the
    /// smallest of its proportions that leaves the border its width on every
    /// side.
    func canvas(of size: CGSize) -> CGSize {
        let border = share * min(size.width, size.height)
        let w = size.width + 2 * border, h = size.height + 2 * border
        guard let ratio, w > 0, h > 0 else { return CGSize(width: w, height: h) }
        return w < h * ratio ? CGSize(width: h * ratio, height: h) : CGSize(width: w, height: w / ratio)
    }

    /// Where a picture lies on its canvas, in pixels.
    struct Layout: Equatable {
        /// The canvas, and the file.
        var width: Int
        var height: Int
        /// The picture on it, and its top left corner.
        var pictureWidth: Int
        var pictureHeight: Int
        var x: Int
        var y: Int
    }

    /// `canvas(of:)` in whole pixels, for a file. `longEdge` is the canvas's,
    /// its picture made smaller to fit; a picture is never enlarged. A border
    /// as wide all round is so to the pixel, and a canvas of a proportion has
    /// it to the pixel, the picture then at most half a pixel off its middle.
    func layout(width w: Int, height h: Int, longEdge: Int? = nil) -> Layout {
        let border = (share * Double(min(w, h))).rounded()
        var cw = Double(w) + 2 * border, ch = Double(h) + 2 * border
        if let ratio {
            if cw < ch * ratio { cw = (ch * ratio).rounded() } else { ch = (cw / ratio).rounded() }
        }
        let long = max(cw, ch)
        let limit = min(Double(longEdge.map { max($0, 1) } ?? Self.longestSide), Double(Self.longestSide))
        let scale = min(1, limit / long, (Double(Self.mostPixels) / (cw * ch)).squareRoot())
        func placed(_ width: Int, _ height: Int, _ pw: Int, _ ph: Int) -> Layout {
            Layout(width: width, height: height, pictureWidth: pw, pictureHeight: ph,
                   x: (width - pw) / 2, y: (height - ph) / 2)
        }
        guard scale < 1 else { return placed(Int(cw), Int(ch), w, h) }
        let edge = max(1, Int((long * scale).rounded()))
        func scaled(_ side: Int) -> Int { max(1, Int((Double(side) * scale).rounded())) }
        if ratio == nil {
            let b = Int((border * scale).rounded())
            let inside = max(1, edge - 2 * b)
            let across = max(1, Int((Double(inside) * Double(min(w, h)) / Double(max(w, h))).rounded()))
            let (pw, ph) = w >= h ? (inside, across) : (across, inside)
            return placed(pw + 2 * b, ph + 2 * b, pw, ph)
        }
        let size = Resampler.size(width: Int(cw), height: Int(ch), longEdge: edge)
        return placed(size.width, size.height, min(size.width, scaled(w)), min(size.height, scaled(h)))
    }

    /// The colour as a file in `space` holds it, each channel 0 to 1: one the
    /// space cannot hold is clipped to it, on screen as in the file.
    func components(in space: CGColorSpace) -> [Double] {
        let srgb = CGColorSpace(name: CGColorSpace.extendedSRGB)!
        let given = [colour.red, colour.green, colour.blue].map { $0.isFinite ? $0 : 0 }
        let colour = CGColor(colorSpace: srgb, components: given.map { CGFloat($0) } + [1])
        let made = colour?.converted(to: space, intent: .relativeColorimetric, options: nil)?.components ?? []
        return (made.count >= 3 ? made[0..<3].map { Double($0) } : given).map { v in
            // white and black to the last bit, whatever the conversion rounds
            v > 1 - 1e-4 ? 1 : (v < 1e-4 ? 0 : v)
        }
    }

    func cgColor(in space: CGColorSpace) -> CGColor {
        CGColor(colorSpace: space, components: components(in: space).map { CGFloat($0) } + [1])
            ?? CGColor(gray: 1, alpha: 1)
    }

    /// Nearer white than black, for what is drawn over it.
    var isLight: Bool { 0.2126 * colour.red + 0.7152 * colour.green + 0.0722 * colour.blue > 0.5 }
}
