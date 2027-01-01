import Foundation
import ImageIO
import CoreGraphics
import UniformTypeIdentifiers

/// Writes the rendered print out, with the output profile embedded so the file
/// means the same thing everywhere it lands.
enum Exporter {

    enum Format: String, CaseIterable, Identifiable {
        case tiff16 = "TIFF (16-bit)"
        case jpeg = "JPEG"
        case png = "PNG"
        var id: String { rawValue }

        var fileExtension: String {
            switch self {
            case .tiff16: return "tif"
            case .jpeg: return "jpg"
            case .png: return "png"
            }
        }

        var utType: UTType {
            switch self {
            case .tiff16: return .tiff
            case .jpeg: return .jpeg
            case .png: return .png
            }
        }

        var isSixteenBit: Bool { self == .tiff16 }
    }

    enum ExportError: Error, LocalizedError {
        case renderFailed
        case destinationFailed
        var errorDescription: String? {
            switch self {
            case .renderFailed: return "The full-resolution render did not complete."
            case .destinationFailed: return "Could not create the output file."
            }
        }
    }

    /// What made a file, for its metadata: FLX Film Lab and its version as
    /// the software, and in words the film, its camera filter and the paper
    /// it was printed on (a slide or an instant print, seen as it is, has
    /// none).
    struct Provenance: Equatable {
        var software: String
        var description: String

        /// "FLX Film Lab 1.4.0": the app's version, from its bundle. A tool
        /// built without one names the app alone.
        static var software: String {
            let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String
            return version.map { "FLX Film Lab \($0)" } ?? "FLX Film Lab"
        }

        /// "Edited with FLX Film Lab. Film profile: Kodak Tri-X 400; camera
        /// filter: Red, Wratten 25; paper: Ilford Multigrade RC Deluxe", in the
        /// names the pickers show, saying what `comment` asks for: a print on
        /// a motion picture print film names its print film; a film seen as
        /// it is, a slide on the light table or an instant print, names no
        /// paper. Without the credit it starts at the first part asked for,
        /// "Film profile: Kodak Tri-X 400; …". Empty when `comment` asks for
        /// nothing, and then nothing is written. Plain ASCII, which every
        /// reader of the tags takes.
        init(recipe: Recipe, comment: ExportComment = .current, software: String = Provenance.software) {
            let film = try? PackLibrary.shared.pack(recipe.filmStock)
            var parts: [String] = []
            if comment.film {
                parts.append("Film profile: \(film?.name ?? recipe.filmStock)")
            }
            if comment.filter, let filter = film?.lensFilter(recipe.lensFilter) {
                parts.append("camera filter: \(filter.designation)")
            }
            // A slide on the light table and an instant print, the print
            // itself, are seen as they are: no paper to name.
            if comment.paper, !(film?.isViewedDirectly(scanFilm: recipe.scanFilm) ?? (recipe.scanFilm ?? false)) {
                let print = try? PackLibrary.shared.pack(recipe.printStock)
                let kind = print?.isMotionPicture == true ? "print film" : "paper"
                parts.append("\(kind): \(print?.name ?? recipe.printStock)")
            }
            self.software = software
            if let first = parts.first {
                parts[0] = first.prefix(1).uppercased() + first.dropFirst()
            }
            let named = parts.isEmpty ? nil : parts.joined(separator: "; ")
            description = [comment.editedWith ? "Edited with FLX Film Lab." : nil, named]
                .compactMap { $0 }.joined(separator: " ")
        }
    }

    /// What the comment in an exported picture or clip says (Settings,
    /// General): "Edited with FLX Film Lab.", then the film profile, the
    /// paper or print film (a slide or an instant print has none), the camera
    /// filter. All four unless set otherwise; with none, nothing is written
    /// there, and a camera's own comment and description stay as they were.
    struct ExportComment: Equatable, Sendable {
        var editedWith = true
        var film = true
        var paper = true
        var filter = true

        static let editedWithKey = "exportCommentEditedWith"
        static let filmKey = "exportCommentFilm"
        static let paperKey = "exportCommentPaper"
        static let filterKey = "exportCommentFilter"
        static let keys = [editedWithKey, filmKey, paperKey, filterKey]

        static let none = ExportComment(editedWith: false, film: false, paper: false, filter: false)

        /// As Settings has it.
        static var current: ExportComment {
            let defaults = UserDefaults.standard
            func on(_ key: String) -> Bool { defaults.object(forKey: key) as? Bool ?? true }
            return ExportComment(editedWith: on(editedWithKey), film: on(filmKey), paper: on(paperKey),
                                 filter: on(filterKey))
        }
    }

    /// `linear` is RGBA float in the output colour space, straight off the GPU.
    /// `metadata` is the source file's (`RawLoader.metadata(of:)`); what in it
    /// describes the photograph is written into the file too, and with
    /// `provenance`, what made the print. With `longEdge`, the print is shrunk
    /// to that long edge first (`Resampler`), unless it is no larger. With
    /// `border`, it is laid on its canvas, and the long edge is the canvas's.
    /// Returns the size written.
    @discardableResult
    static func write(linear full: [Float], width fullWidth: Int, height fullHeight: Int, to url: URL,
                      format: Format, colorSpace: String,
                      metadata: [CFString: Any]? = nil, provenance: Provenance? = nil,
                      longEdge: Int? = nil, border: PrintBorder? = nil) throws -> (width: Int, height: Int) {
        let bare = Resampler.size(width: fullWidth, height: fullHeight, longEdge: longEdge)
        let layout = border?.layout(width: fullWidth, height: fullHeight, longEdge: longEdge)
            ?? PrintBorder.Layout(width: bare.width, height: bare.height,
                                  pictureWidth: bare.width, pictureHeight: bare.height, x: 0, y: 0)
        let picture = (width: layout.pictureWidth, height: layout.pictureHeight)
        let (width, height) = (layout.width, layout.height)
        let linear = picture.width == fullWidth && picture.height == fullHeight
            ? full : Resampler.shrink(full, width: fullWidth, height: fullHeight, to: picture)
        let cs = Renderer.cgColorSpace(named: colorSpace)
        let paper = border?.components(in: cs).map { Float($0) } ?? [0, 0, 0]
        let encode = transferFunction(for: colorSpace)

        let image: CGImage
        if format.isSixteenBit {
            var pixels = [UInt16](repeating: 0, count: width * height * 3)
            func whole(_ v: Float) -> UInt16 { UInt16(min(max(v, 0), 1) * 65535 + 0.5) }
            encodeRows(linear, into: &pixels, layout: layout, border: paper.map(whole)) { v in whole(encode(v)) }
            image = try makeImage(pixels: &pixels, width: width, height: height,
                                  bitsPerComponent: 16, colorSpace: cs)
        } else {
            var pixels = [UInt8](repeating: 0, count: width * height * 3)
            func whole(_ v: Float) -> UInt8 { UInt8(min(max(v, 0), 1) * 255 + 0.5) }
            encodeRows(linear, into: &pixels, layout: layout, border: paper.map(whole)) { v in whole(encode(v)) }
            image = try makeImage(pixels: &pixels, width: width, height: height,
                                  bitsPerComponent: 8, colorSpace: cs)
        }

        guard let destination = CGImageDestinationCreateWithURL(
            url as CFURL, format.utType.identifier as CFString, 1, nil) else {
            throw ExportError.destinationFailed
        }
        var properties = exportProperties(source: metadata, width: width, height: height,
                                          colorSpace: colorSpace, provenance: provenance)
        if format == .jpeg { properties[kCGImageDestinationLossyCompressionQuality] = 0.95 }
        CGImageDestinationAddImage(destination, image, properties as CFDictionary)
        guard CGImageDestinationFinalize(destination) else { throw ExportError.destinationFailed }
        return (width, height)
    }

    /// The source's description of the photograph, for the exported file:
    /// when it was taken, with which camera and lens, at what settings, where.
    ///
    /// EXIF, its auxiliary lens data, GPS and IPTC come along whole, and from
    /// TIFF the camera, the time and the credits. Works the same for any file
    /// ImageIO reads: NEF, DNG and the other raw formats, TIFF, JPEG. What
    /// described the raw file itself — its compression and pixel layout, the
    /// maker's private notes — does not describe the print and stays behind.
    /// The pixels were turned upright on decode, so the orientation is reset;
    /// the size and colour space are the export's own.
    ///
    /// The software is FLX Film Lab, with its version. `provenance` adds the
    /// film, its filter and the paper: to the EXIF user comment, after a
    /// comment the camera wrote, and as the image description when the camera
    /// left that blank, which is where Photos and Lightroom find a caption.
    static func exportProperties(source: [CFString: Any]?, width: Int, height: Int,
                                 colorSpace: String, provenance: Provenance? = nil) -> [CFString: Any] {
        var exif = source?[kCGImagePropertyExifDictionary] as? [CFString: Any] ?? [:]
        for key in [kCGImagePropertyExifMakerNote, kCGImagePropertyExifCFAPattern,
                    kCGImagePropertyExifComponentsConfiguration,
                    kCGImagePropertyExifCompressedBitsPerPixel] {
            exif[key] = nil
        }
        exif[kCGImagePropertyExifPixelXDimension] = width
        exif[kCGImagePropertyExifPixelYDimension] = height
        // EXIF can name one colour space, sRGB. For any other the tag is left
        // out (ImageIO will not write "uncalibrated" anyway), and the embedded
        // profile says which it is.
        exif[kCGImagePropertyExifColorSpace] = colorSpace == "sRGB" ? 1 : nil
        // A Nikon body names a lens without a CPU (manual or adapted) only in
        // its maker notes, which ImageIO reads into the auxiliary dictionary.
        // The standard tag is where Photos and Lightroom look for it.
        let aux = source?[kCGImagePropertyExifAuxDictionary] as? [CFString: Any]
        if exif[kCGImagePropertyExifLensModel] == nil,
           let lens = aux?[kCGImagePropertyExifAuxLensModel] as? String {
            exif[kCGImagePropertyExifLensModel] = lens
        }

        var tiff: [CFString: Any] = [kCGImagePropertyTIFFOrientation: 1,
                                     kCGImagePropertyTIFFSoftware: provenance?.software ?? Provenance.software]
        let sourceTIFF = source?[kCGImagePropertyTIFFDictionary] as? [CFString: Any] ?? [:]
        for key in [kCGImagePropertyTIFFMake, kCGImagePropertyTIFFModel, kCGImagePropertyTIFFDateTime,
                    kCGImagePropertyTIFFArtist, kCGImagePropertyTIFFCopyright,
                    kCGImagePropertyTIFFImageDescription] {
            if let value = sourceTIFF[key] { tiff[key] = value }
        }
        if let provenance, !provenance.description.isEmpty {
            // Cameras fill both with spaces, or NULs (a Nikon's comment is 36),
            // when there is nothing to say.
            func said(_ value: Any?) -> String? {
                let blank = CharacterSet.whitespacesAndNewlines.union(.controlCharacters)
                let text = (value as? String)?.trimmingCharacters(in: blank) ?? ""
                return text.isEmpty ? nil : text
            }
            // ImageIO reads a JPEG's or a TIFF's description as its IPTC caption.
            let caption = (source?[kCGImagePropertyIPTCDictionary] as? [CFString: Any])?[kCGImagePropertyIPTCCaptionAbstract]
            if said(tiff[kCGImagePropertyTIFFImageDescription]) == nil, said(caption) == nil {
                tiff[kCGImagePropertyTIFFImageDescription] = provenance.description
            }
            exif[kCGImagePropertyExifUserComment] = said(exif[kCGImagePropertyExifUserComment])
                .map { $0 + "\n" + provenance.description } ?? provenance.description
        }

        var properties: [CFString: Any] = [kCGImagePropertyOrientation: 1,
                                           kCGImagePropertyExifDictionary: exif,
                                           kCGImagePropertyTIFFDictionary: tiff]
        for key in [kCGImagePropertyExifAuxDictionary, kCGImagePropertyIPTCDictionary] {
            if let value = source?[key] { properties[key] = value }
        }
        if let gps = source?[kCGImagePropertyGPSDictionary] as? [CFString: Any], hasPosition(gps) {
            properties[kCGImagePropertyGPSDictionary] = gps
        }
        return properties
    }

    /// Whether a GPS block records where the picture was taken. A Leica M
    /// (Typ 240) without a GPS fix still writes one: status V (void), latitude
    /// and longitude 0 — which a photo library would place off West Africa.
    static func hasPosition(_ gps: [CFString: Any]) -> Bool {
        guard let latitude = (gps[kCGImagePropertyGPSLatitude] as? NSNumber)?.doubleValue,
              let longitude = (gps[kCGImagePropertyGPSLongitude] as? NSNumber)?.doubleValue else {
            return false
        }
        if (gps[kCGImagePropertyGPSStatus] as? String) == "V" { return false }
        return latitude != 0 || longitude != 0
    }

    private static func makeImage<T>(pixels: inout [T], width: Int, height: Int,
                                     bitsPerComponent: Int, colorSpace: CGColorSpace) throws -> CGImage {
        let bytesPerComponent = bitsPerComponent / 8
        let bytesPerRow = width * 3 * bytesPerComponent
        let data = pixels.withUnsafeBytes { Data($0) }
        guard let provider = CGDataProvider(data: data as CFData) else { throw ExportError.renderFailed }
        var info = CGBitmapInfo(rawValue: CGImageAlphaInfo.none.rawValue)
        // The samples are written in host order, which is little-endian on every
        // Mac this runs on. Declaring big-endian here byte-swapped every 16-bit
        // sample, which is what turned 16-bit TIFF exports into noise.
        if bitsPerComponent == 16 { info.insert(.byteOrder16Little) }
        guard let image = CGImage(width: width, height: height,
                                  bitsPerComponent: bitsPerComponent,
                                  bitsPerPixel: bitsPerComponent * 3,
                                  bytesPerRow: bytesPerRow, space: colorSpace,
                                  bitmapInfo: info, provider: provider, decode: nil,
                                  shouldInterpolate: false, intent: .defaultIntent) else {
            throw ExportError.renderFailed
        }
        return image
    }

    /// The picture's RGBA pixels, `linear`, each channel above black encoded
    /// by `value` into three of `pixels`, on its canvas as `layout` has it,
    /// `border` round it: in bands of rows over the cores, each pixel as one
    /// loop would write it (a 45 MP picture took 0.2 s on one).
    private static func encodeRows<T>(_ linear: [Float], into pixels: inout [T], layout: PrintBorder.Layout,
                                      border: [T], _ value: @escaping (Float) -> T) {
        let (width, height) = (layout.width, layout.height)
        let across = layout.x..<(layout.x + layout.pictureWidth), down = layout.y..<(layout.y + layout.pictureHeight)
        let bands = max(1, min(64, height, width * height / 65_536))
        linear.withUnsafeBufferPointer { source in
            pixels.withUnsafeMutableBufferPointer { target in
                // each band writes its own rows, and none reads another's
                nonisolated(unsafe) let source = source, target = target, border = border, value = value
                DispatchQueue.concurrentPerform(iterations: bands) { band in
                    func paint(_ y: Int, _ columns: Range<Int>) {
                        for x in columns {
                            for c in 0..<3 { target[(y * width + x) * 3 + c] = border[c] }
                        }
                    }
                    for y in (height * band / bands)..<(height * (band + 1) / bands) {
                        guard down.contains(y) else { paint(y, 0..<width); continue }
                        paint(y, 0..<across.lowerBound)
                        let from = (y - down.lowerBound) * across.count * 4, to = (y * width + across.lowerBound) * 3
                        for i in 0..<across.count {
                            for c in 0..<3 { target[to + i * 3 + c] = value(max(source[from + i * 4 + c], 0)) }
                        }
                        paint(y, across.upperBound..<width)
                    }
                }
            }
        }
    }

    /// The output space's OETF. sRGB and Display P3 share the sRGB piecewise
    /// curve; Rec.2020 files are written with the same one and tagged with the
    /// sRGB-gamma variant of the Rec.2020 profile, so they round-trip through
    /// the CGColorSpace that carries them.
    private static func transferFunction(for colorSpace: String) -> (Float) -> Float {
        if colorSpace == "ProPhoto RGB" {
            return { pow($0, 1 / 1.80078125) }
        }
        return { v in
            v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055
        }
    }
}
