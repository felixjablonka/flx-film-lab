import Foundation
import CoreImage
import CoreGraphics
import UniformTypeIdentifiers
import os

/// RAW decode via Core Image.
///
/// macOS's own RAW pipeline reads Nikon NEF and Leica DNG (and the rest of
/// Adobe's DNG variants) natively and on the GPU, so the app ships no LibRaw.
/// The decode is configured scene-referred and linear — no tone curve, no
/// highlight boost, no gamut mapping — because everything after this point is
/// the film's job.
enum RawLoader {

    enum WhiteBalance: String, Codable, CaseIterable, Identifiable {
        /// Balance the decode for the illuminant the *film* is balanced for.
        ///
        /// This is the default, and it is what makes the simulation mean
        /// anything under mixed light. A daylight stock shot under tungsten
        /// really does go orange — that is the film reacting to light it was
        /// not designed for. Decoding "as shot" lets the camera neutralise the
        /// illuminant before the film ever sees it, which quietly throws that
        /// away and makes every stock behave as if the light were perfect.
        case filmReference = "Film reference"
        case asShot = "As shot"
        case daylightD55 = "Daylight D55"
        /// Stored as "Daylight", as presets saved before D55 joined it name it.
        case daylight = "Daylight"
        /// A 3200 K lamp, the light tungsten film is balanced for.
        case tungsten3200 = "Tungsten 3200 K"
        /// A household bulb, 2850 K. Stored as "Tungsten", as presets saved
        /// before 3200 K joined it name it.
        case tungsten = "Tungsten"
        case custom = "Custom"
        var id: String { rawValue }

        /// What the menu shows.
        var label: String {
            switch self {
            case .daylight: return "Daylight D65"
            case .tungsten: return "Tungsten 2850 K"
            default: return rawValue
            }
        }
    }

    /// Correlated colour temperature of the illuminants the profiles name.
    static func referenceTemperature(_ illuminant: String) -> Double {
        switch illuminant {
        case "BB3200": return 3200     // a 3200 K lamp, the tungsten stocks' reference
        case "T": return 2856          // agx's household bulb, read as CIE A
        case "TH-KG3", "TH-KG3-L": return 3400
        case "D50": return 5003
        case "D65": return 6504
        case "K75P": return 5400
        default: return 5503           // D55, what most daylight stocks are balanced for
        }
    }

    /// CIE 1931 chromaticity of the illuminants that are not blackbodies.
    ///
    /// Core Image reads a temperature with tint 0 as a blackbody — a lamp of
    /// that colour — and the CIE daylights sit well off that line, at tint +10
    /// on its scale. Balancing a daylight stock's decode for "5503 K" therefore
    /// neutralised a pinker light than D55, and every daylight frame decoded
    /// green-yellow: a* -1.9, b* +1.5 on a mid-grey, which a slide film then
    /// steepened to a* -2.0, b* +1.4 through Provia and more through Velvia.
    /// The chromaticity is the illuminant itself, the same for every camera.
    static func referenceChromaticity(_ illuminant: String) -> CGPoint? {
        switch illuminant {
        case "D50": return CGPoint(x: 0.34567, y: 0.35850)
        case "D55": return CGPoint(x: 0.33242, y: 0.34743)
        case "D65": return CGPoint(x: 0.31271, y: 0.32902)
        // The Planckian 3200 K, where agx and the CIE put it. Core Image's own
        // "3200 K" at tint 0 sits 14 K off it, and reads this as 3186 K, tint -0.4.
        case "BB3200": return CGPoint(x: 0.42336, y: 0.39895)
        default: return nil            // CIE A and the printing lamps: Core Image's own temperatures
        }
    }

    struct Options {
        var whiteBalance: WhiteBalance = .filmReference
        /// The illuminant the stock is balanced for, used by `.filmReference`.
        var filmReference: String = "D55"
        var temperature: Double = 5500
        var tint: Double = 0
        /// Longest edge of the decoded image. The interactive path renders a
        /// proxy; export decodes at native size.
        var maxDimension: Int?
        /// Decoded near `maxDimension` by the RAW decoder itself (its scale
        /// factor, `nearSizeFactor` times the size), then shrunk as any decode
        /// is: a print for the sidebar or the grid. Shrunk from full size, a
        /// frame held every pixel to its neighbourhood's light over a window
        /// tens of pixels wide (37 at 512 from 45 MP): dearer than the
        /// preview's decode, and on iPhone DNGs a lighter rectangle in places.
        var nearSize = false
    }

    struct Decoded {
        var pixels: [Float]      // RGBA32F, row-major
        var width: Int
        var height: Int
        var isRaw: Bool
        var cameraMake: String?
        var cameraModel: String?
        /// As the file's EXIF says: mm, seconds, ISO.
        var focalLength: Double? = nil
        var exposureTime: Double? = nil
        var iso: Double? = nil
    }

    enum LoadError: Error, LocalizedError {
        case unreadable(URL)
        case renderFailed
        var errorDescription: String? {
            switch self {
            case .unreadable(let url): return "Could not read \(url.lastPathComponent)."
            case .renderFailed: return "Could not render the decoded image."
            }
        }
    }

    /// The engine's working space: linear Rec.2020, matching the
    /// `WORKING_COLOR_SPACE` the packs and the parity references were baked in.
    static let workingColorSpace: CGColorSpace =
        CGColorSpace(name: CGColorSpace.extendedLinearITUR_2020)
        ?? CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!

    /// How every decode's context is made: linear Rec.2020 in 32-bit float.
    static var contextOptions: [CIContextOption: Any] {
        [.workingColorSpace: workingColorSpace, .workingFormat: CIFormat.RGBAf, .cacheIntermediates: false]
    }

    private static let context = CIContext(options: contextOptions)

    /// For a decode `nearSize`: how many times the size asked for the
    /// decoder makes, the rest shrunk as any decode is, its light held. Four
    /// times costs no more than once (the decoder's own work is most of it)
    /// and keeps the highlights the metering reads: on 54 prints, sidebar
    /// and grid, the exposure metered stayed within 0.044 EV of the decode
    /// shrunk from full size (0.19 EV made at its size) and the colour
    /// within 0.06 ΔE2000 (median, 9 x 9 means).
    static let nearSizeFactor = 4

    static func isRawFile(_ url: URL) -> Bool {
        guard let type = UTType(filenameExtension: url.pathExtension.lowercased()) else {
            // Leica .RWL and some Nikon variants may not resolve to a UTType
            return ["nef", "nrw", "dng", "rwl", "raw", "arw", "cr2", "cr3", "raf", "orf", "rw2"]
                .contains(url.pathExtension.lowercased())
        }
        return type.conforms(to: .rawImage) || url.pathExtension.lowercased() == "dng"
    }

    /// Decode `url` as `options` say. With `between`, the picture is rendered
    /// in `strips` bands of rows, top to bottom, and `between` is asked before
    /// each whether to go on: a decode ahead waits in it while the picture on
    /// screen is being edited, so a slider's frame waits for one band at most,
    /// not the whole decode, and stops (CancellationError) when no longer
    /// wanted. Four bands decode the same pixels as one, to the byte, on the
    /// Z 7, iPhone, Leica and Ricoh files tried; eight differed by up to 2e-4.
    static func load(url: URL, options: Options, strips: Int = 4,
                     between: (() -> Bool)? = nil, context given: CIContext? = nil) throws -> Decoded {
        let context = given ?? Self.context
        let image: CIImage
        let isRaw = isRawFile(url)

        if isRaw, let filter = CIRAWFilter(imageURL: url) {
            // The sidebar's and the grid's prints keep Apple's amount: at their
            // size neither the noise nor the smear it leaves shows.
            if !options.nearSize {
                filter.colorNoiseReductionAmount = colourNoiseReduction(of: filter, url: url, context: context)
            }
            configure(filter, options: options)
            var size: CGSize?
            if options.nearSize, let maxDimension = options.maxDimension, maxDimension > 0,
               let full = filter.outputImage?.extent.size {
                let long = max(full.width, full.height)
                let decodeLong = CGFloat(maxDimension * nearSizeFactor)
                if long > decodeLong {
                    let scale = decodeLong / long
                    filter.scaleFactor = Float(scale)
                    // whole pixels only: the decoder's last row and column
                    // are partly empty when the scaled size is fractional
                    size = CGSize(width: (full.width * scale).rounded(.down), height: (full.height * scale).rounded(.down))
                }
            }
            guard var output = filter.outputImage else { throw LoadError.unreadable(url) }
            if let size { output = output.cropped(to: CGRect(origin: .zero, size: size)) }
            image = output
        } else if let loaded = CIImage(contentsOf: url, options: [.applyOrientationProperty: true]) {
            image = loaded
        } else {
            throw LoadError.unreadable(url)
        }

        let scaled = downscale(image, maxDimension: options.maxDimension)
        let extent = scaled.extent.integral
        let width = Int(extent.width), height = Int(extent.height)
        guard width > 0, height > 0 else { throw LoadError.renderFailed }

        var pixels = [Float](repeating: 0, count: width * height * 4)
        var stopped = false
        pixels.withUnsafeMutableBytes { raw in
            guard let between, strips > 1 else {
                context.render(scaled,
                               toBitmap: raw.baseAddress!,
                               rowBytes: width * 16,
                               bounds: extent,
                               format: .RGBAf,
                               colorSpace: workingColorSpace)
                return
            }
            // The bitmap's first row is the top of `bounds`; Core Image's y
            // runs up from the bottom.
            let rows = (height + strips - 1) / strips
            var y = 0
            while y < height {
                let band = min(rows, height - y)
                guard between() else {
                    stopped = true
                    return
                }
                context.render(scaled,
                               toBitmap: raw.baseAddress! + y * width * 16,
                               rowBytes: width * 16,
                               bounds: CGRect(x: extent.minX, y: extent.maxY - CGFloat(y + band),
                                              width: extent.width, height: CGFloat(band)),
                               format: .RGBAf,
                               colorSpace: workingColorSpace)
                y += band
            }
        }
        if stopped { throw CancellationError() }

        let properties = metadata(of: url)
        let tiff = properties?[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        let exif = properties?[kCGImagePropertyExifDictionary] as? [CFString: Any]

        return Decoded(pixels: pixels, width: width, height: height, isRaw: isRaw,
                       cameraMake: tiff?[kCGImagePropertyTIFFMake] as? String,
                       cameraModel: tiff?[kCGImagePropertyTIFFModel] as? String,
                       focalLength: (exif?[kCGImagePropertyExifFocalLength] as? NSNumber)?.doubleValue,
                       exposureTime: (exif?[kCGImagePropertyExifExposureTime] as? NSNumber)?.doubleValue,
                       iso: ((exif?[kCGImagePropertyExifISOSpeedRatings] as? [NSNumber])?.first)?.doubleValue)
    }

    // MARK: - Colour noise reduction

    /// The ISO from which a picture's colour noise is measured. Below it
    /// Apple's amount stays: on 64 files of 19 cameras under ISO 800 it moved
    /// no colour that was there.
    static let measuredFromISO = 800.0
    /// The amounts tried, below Apple's own.
    static let noiseReductionAmounts: [Float] = [0.05, 0.1, 0.2, 0.3]
    /// The share of what Apple's amount takes away that is enough.
    static let enoughNoiseReduction = 0.9

    /// How much of Apple's colour noise reduction this picture needs.
    ///
    /// Core Image sets 0.5 for every camera and ISO, but the scale is not the
    /// same for all: on a Lumix S9 at ISO 4000 0.05 takes the colour noise away
    /// and the rest only smears colour, over tens of pixels, between things
    /// about as light as each other: a grey wall into the edge of a head in
    /// front of it, skin into an iris, at ISO 6400 a lit window into its wall.
    /// A Z 7 smears from ISO 1400; a Leica M (Typ 240) or a D700 at ISO 800
    /// gets nothing from 0.1 and needs 0.2 or 0.3, a D700 at 1600 all of it. No
    /// one number does for all, so the noise is measured in the picture, and
    /// it gets the least amount that takes away nine tenths of what Apple's
    /// does, never more than Apple's. About 0.1 s, once a file: the preview, a
    /// new white balance and the export share it.
    static func colourNoiseReduction(of filter: CIRAWFilter, url: URL, context: CIContext) -> Float {
        let apples = filter.colorNoiseReductionAmount
        let exif = filter.properties[kCGImagePropertyExifDictionary] as? [CFString: Any]
        guard let iso = (exif?[kCGImagePropertyExifISOSpeedRatings] as? [NSNumber])?.first?.doubleValue,
              iso >= measuredFromISO else { return apples }
        let values = try? url.resourceValues(forKeys: [.contentModificationDateKey, .fileSizeKey])
        let file = "\(url.path)|\(values?.contentModificationDate?.timeIntervalSince1970 ?? 0)|\(values?.fileSize ?? 0)"
        if let known = measuredAmounts.withLock({ $0[file] }) { return known }

        // Measured as shot, so that it is the same whatever white balance the
        // decode asks for, and without the steps that change no colour.
        let sharpness = filter.sharpnessAmount
        configure(filter, options: Options(whiteBalance: .asShot))
        filter.sharpnessAmount = 0
        filter.isLensCorrectionEnabled = false
        let amounts = noiseReductionAmounts.filter { $0 < apples }
        var decodes: [CIImage] = []
        for amount in [0] + amounts + [apples] {
            filter.colorNoiseReductionAmount = amount
            if let decode = filter.outputImage { decodes.append(decode) }
        }
        filter.sharpnessAmount = sharpness
        filter.colorNoiseReductionAmount = apples

        guard decodes.count == amounts.count + 2, let noise = colourNoise(in: decodes, context: context) else { return apples }
        let amount = leastNoiseReduction(amounts: amounts + [apples], noise: Array(noise.dropFirst()), without: noise[0])
        measuredAmounts.withLock { $0[file] = amount }
        return amount
    }

    /// The amounts measured, by file: pictures are decoded on threads of their
    /// own (the editor's, a decode ahead's, an export's).
    private static let measuredAmounts = OSAllocatedUnfairLock(initialState: [String: Float]())

    /// The least of `amounts`, rising, that takes away `enoughNoiseReduction`
    /// of what the last takes away: `noise` is what each leaves of `without`.
    static func leastNoiseReduction(amounts: [Float], noise: [Double], without: Double) -> Float {
        let enough = without - enoughNoiseReduction * max(without - noise[noise.count - 1], 0)
        for i in 0..<(amounts.count - 1) where noise[i] <= enough { return amounts[i] }
        return amounts[amounts.count - 1]
    }

    /// The colour noise in each of `decodes`, one picture decoded several ways:
    /// how far red and blue stray from green about their mean in blocks of
    /// 8 x 8 pixels, over the light there, in the median of the blocks but the
    /// darkest three tenths. Read from nine patches of 128 x 128 pixels spread
    /// over the frame, all of them in one render, in which Core Image shares
    /// the work the decodes have in common: half the time of one after another.
    static func colourNoise(in decodes: [CIImage], context: CIContext) -> [Double]? {
        let patch = 128, across = 3, block = 8
        let side = patch * across, height = side * decodes.count
        var patches = CIImage.empty()
        for (k, decode) in decodes.enumerated() {
            let frame = decode.extent
            guard !frame.isInfinite, frame.width >= CGFloat(side), frame.height >= CGFloat(side) else { return nil }
            for row in 0..<across {
                for column in 0..<across {
                    let x = (frame.minX + frame.width * (CGFloat(column) + 0.5) / CGFloat(across) - CGFloat(patch) / 2).rounded()
                    let y = (frame.minY + frame.height * (CGFloat(row) + 0.5) / CGFloat(across) - CGFloat(patch) / 2).rounded()
                    let move = CGAffineTransform(translationX: CGFloat(column * patch) - x,
                                                 y: CGFloat(row * patch + k * side) - y)
                    patches = decode
                        .cropped(to: CGRect(x: x, y: y, width: CGFloat(patch), height: CGFloat(patch)))
                        .transformed(by: move)
                        .composited(over: patches)
                }
            }
        }
        var pixels = [Float](repeating: 0, count: side * height * 4)
        pixels.withUnsafeMutableBytes { raw in
            context.render(patches, toBitmap: raw.baseAddress!, rowBytes: side * 16,
                           bounds: CGRect(x: 0, y: 0, width: side, height: height), format: .RGBAf,
                           colorSpace: workingColorSpace)
        }
        // The bitmap's first row is the top, Core Image's y runs up: the last
        // decode comes first.
        var noise: [Double] = []
        for k in 0..<decodes.count {
            noise.append(colourNoise(pixels, width: side, rows: ((decodes.count - 1 - k) * side)..<((decodes.count - k) * side),
                                     block: block))
        }
        return noise
    }

    private static func colourNoise(_ pixels: [Float], width: Int, rows: Range<Int>, block: Int) -> Double {
        var light: [Double] = [], stray: [Double] = []
        for top in stride(from: rows.lowerBound, to: rows.upperBound, by: block) {
            for left in stride(from: 0, to: width, by: block) {
                var sum = 0.0, red = 0.0, red2 = 0.0, blue = 0.0, blue2 = 0.0
                for y in top..<(top + block) {
                    for x in left..<(left + block) {
                        let i = (y * width + x) * 4
                        let r = Double(pixels[i]), g = Double(pixels[i + 1]), b = Double(pixels[i + 2])
                        sum += r + g + b
                        red += r - g
                        red2 += (r - g) * (r - g)
                        blue += b - g
                        blue2 += (b - g) * (b - g)
                    }
                }
                let n = Double(block * block)
                let level = sum / (3 * n)
                let redVariance = max(red2 / n - (red / n) * (red / n), 0)
                let blueVariance = max(blue2 / n - (blue / n) * (blue / n), 0)
                light.append(level)
                stray.append((redVariance.squareRoot() + blueVariance.squareRoot()) / 2 / (max(level, 0) + 0.002))
            }
        }
        // the darkest three tenths left out, by the order of their light
        let order = light.indices.sorted { light[$0] < light[$1] }
        var lit: [Double] = []
        for i in order.dropFirst(light.count * 3 / 10) { lit.append(stray[i]) }
        lit.sort()
        return lit[lit.count / 2]
    }

    // MARK: - The original

    private static let displayContext = CIContext(options: [.cacheIntermediates: false])
    private static let displaySpace = CGColorSpace(name: CGColorSpace.displayP3) ?? CGColorSpace(name: CGColorSpace.sRGB)!

    /// The picture before film and paper (Original, \): the RAW as macOS
    /// renders it by default, as Preview and Photos show it, as shot, its long
    /// side `longEdge`. A picture already rendered is itself. Its lens is
    /// corrected, as the film's decode corrects it, so the two frames match.
    /// About 0.07-0.4 s at 2560 px on an M4 Pro.
    static func original(url: URL, longEdge: Int) -> CGImage? {
        var image: CIImage
        if isRawFile(url), let filter = CIRAWFilter(imageURL: url) {
            filter.isLensCorrectionEnabled = true
            let native = max(filter.nativeSize.width, filter.nativeSize.height)
            if native > 0 { filter.scaleFactor = Float(min(1, CGFloat(longEdge) / native)) }
            guard let output = filter.outputImage else { return nil }
            image = output
        } else if let loaded = CIImage(contentsOf: url, options: [.applyOrientationProperty: true]) {
            image = loaded
        } else {
            return nil
        }
        let long = max(image.extent.width, image.extent.height)
        if long > CGFloat(longEdge) {
            let scale = CGFloat(longEdge) / long
            image = image.applyingFilter("CILanczosScaleTransform",
                                         parameters: [kCIInputScaleKey: scale, kCIInputAspectRatioKey: 1])
        }
        let extent = image.extent.integral
        return displayContext.createCGImage(image, from: extent, format: .RGBA8, colorSpace: displaySpace)
    }

    /// `original` in the print's place: scaled to the decode the print was
    /// made from, then turned, mirrored, levelled and cropped as the print is
    /// (`map`), so a toggle between the two moves nothing.
    static func placed(_ original: CGImage, on map: GeometryMap) -> CGImage? {
        let source = CIImage(cgImage: original)
        let w = map.sourceSize.width, h = map.sourceSize.height
        let fit = CGAffineTransform(scaleX: w / source.extent.width, y: h / source.extent.height)
        // the map's pixels run down from the top, Core Image's up from the bottom
        let downSource = CGAffineTransform(a: 1, b: 0, c: 0, d: -1, tx: 0, ty: h)
        let upOutput = CGAffineTransform(a: 1, b: 0, c: 0, d: -1, tx: 0, ty: CGFloat(map.outputHeight))
        let transform = fit.concatenating(downSource).concatenating(map.sourceToOutput).concatenating(upOutput)
        let out = CGRect(x: 0, y: 0, width: map.outputWidth, height: map.outputHeight)
        let placed = source.clampedToExtent().transformed(by: transform).cropped(to: out)
        // where levelling leaves the corners of the whole frame empty, they are empty
        let frame = CIImage(color: .white).cropped(to: source.extent).transformed(by: transform)
        let masked = placed.applyingFilter("CIBlendWithMask", parameters: [
            kCIInputBackgroundImageKey: CIImage(color: .clear).cropped(to: out),
            kCIInputMaskImageKey: frame.cropped(to: out),
        ])
        return displayContext.createCGImage(map.isIdentity ? placed : masked, from: out, format: .RGBA8,
                                            colorSpace: original.colorSpace ?? displaySpace)
    }

    /// What the file says about the photograph, as ImageIO reads it: EXIF,
    /// TIFF, GPS and the rest. The export carries it over (`Exporter.write`).
    static func metadata(of url: URL) -> [CFString: Any]? {
        CGImageSourceCreateWithURL(url as CFURL, nil)
            .flatMap { CGImageSourceCopyPropertiesAtIndex($0, 0, nil) as? [CFString: Any] }
    }

    // MARK: - Core Image's RAW decoder version

    /// The version of Core Image's RAW decoder the film decode stays on.
    /// macOS 27 brings a version 9 for some cameras (so far the Ricoh GR IIIx's
    /// and Leica M's DNGs and the Fujifilm X-T3's RAFs), but Core Image still
    /// picks 8 for them. Set up as the film decode is, 9 decoded those files
    /// cyan: red at a quarter of 8's or below zero, a median ΔE of 17-22 from
    /// 8. At Apple's own defaults the two look alike. The Windows app's colour
    /// is measured from 8's decode as well. So where Core Image's default is
    /// newer, the decode asks for 8, or the newest version before it that the
    /// file offers (Apple's RAW update of 2026-11-24 gave the Nikon D700 a 9
    /// beside its 6 and 7, and no 8); a camera that only a newer version reads
    /// keeps that. Moving on is a step taken on purpose: the checks fail the
    /// day Core Image's default for a sample raw passes 8.
    /// The Original (`original`) stays on Core Image's default: it shows what
    /// macOS shows.
    static let filmDecoderVersion = 8

    /// A decoder version's number: "8" and "8.dng" are both 8.
    static func number(of version: CIRAWDecoderVersion) -> Int? {
        Int(version.rawValue.prefix(while: \.isNumber))
    }

    /// Keeps `filter` on `filmDecoderVersion`, or the newest version before it
    /// that the file offers, where Core Image's default is newer.
    static func keepDecoderVersion(_ filter: CIRAWFilter) {
        guard let current = number(of: filter.decoderVersion), current > filmDecoderVersion else { return }
        var kept: (version: CIRAWDecoderVersion, number: Int)?
        for version in filter.supportedDecoderVersions {
            guard let n = number(of: version), n <= filmDecoderVersion, n > (kept?.number ?? Int.min) else { continue }
            kept = (version, n)
        }
        if let kept { filter.decoderVersion = kept.version }
    }

    static func configure(_ filter: CIRAWFilter, options: Options) {
        // The version first: choosing one puts its shadow boost and shadow bias
        // back to their defaults (0.9 and 5.0 on a Ricoh or Leica DNG), so the
        // settings below come after it.
        keepDecoderVersion(filter)
        // Scene-referred and linear: the film model wants the light the sensor
        // actually recorded, not a rendered picture.
        filter.boostAmount = 0                 // no default tone curve
        filter.boostShadowAmount = 0
        // Apple subtracts a camera-specific "shadow bias" from the linear data
        // to hide noise: 3.0 on a Nikon Z 7 or Z f at any ISO, 5.0 on a Leica M
        // (Typ 240). That pushed the darkest light the sensor recorded below
        // zero, which exposes the film to nothing, so no Exposure could bring
        // it back: the left side of DSC_0871 (+18 DN over black on the sensor)
        // decoded at a median of -0.003. With none, the decode is the sensor's
        // own black-subtracted signal, as Capture One reads it.
        filter.shadowBias = 0
        // No luminance noise reduction: the film's own grain is the texture,
        // and Apple's smoothing (0.36-0.40 on a Z f) would sit under it.
        // Sharpening stays at Apple's default for the camera, which adds a third
        // to the detail. Colour noise reduction is set apart from the rest, by
        // what the picture needs (`colourNoiseReduction`).
        filter.luminanceNoiseReductionAmount = 0
        filter.isGamutMappingEnabled = false
        filter.isLensCorrectionEnabled = true
        filter.localToneMapAmount = 0
        filter.extendedDynamicRangeAmount = 2  // keep highlights above 1.0

        switch options.whiteBalance {
        case .filmReference:
            if let xy = referenceChromaticity(options.filmReference) {
                filter.neutralChromaticity = xy
            } else {
                filter.neutralTemperature = Float(referenceTemperature(options.filmReference))
                filter.neutralTint = 0
            }
        case .asShot:
            break                               // leave the camera's own neutral point
        case .daylightD55:
            filter.neutralChromaticity = referenceChromaticity("D55")!
        case .daylight:
            filter.neutralChromaticity = referenceChromaticity("D65")!
        case .tungsten3200:
            filter.neutralChromaticity = referenceChromaticity("BB3200")!
        case .tungsten:
            filter.neutralTemperature = 2850
            filter.neutralTint = 0
        case .custom:
            filter.neutralTemperature = Float(options.temperature)
            filter.neutralTint = Float(options.tint)
        }
    }

    /// The decode at the preview's size: Core Image's Lanczos, each channel
    /// held to the light under the filter's main lobe, as `Resampler` holds
    /// the export's. Lanczos rings at a hard edge, and here, before the film,
    /// the dark side of a bright light rang below black: no exposure at all,
    /// which the film printed as a black speck. DSC_0805's lit facades and
    /// the branches against the sun in DSC_0871 had five to six times as many
    /// pixels below -0.005 as at full size, down to -0.16. The bounds are the
    /// darkest and the lightest light within a reduction's width, and a pixel
    /// more, of each pixel's centre.
    private static func downscale(_ image: CIImage, maxDimension: Int?) -> CIImage {
        guard let maxDimension, maxDimension > 0 else { return image }
        let longEdge = max(image.extent.width, image.extent.height)
        guard longEdge > CGFloat(maxDimension) else { return image }
        let scale = CGFloat(maxDimension) / longEdge
        let filter = CIFilter(name: "CILanczosScaleTransform")!
        filter.setValue(image, forKey: kCIInputImageKey)
        filter.setValue(scale, forKey: kCIInputScaleKey)
        filter.setValue(1.0, forKey: kCIInputAspectRatioKey)
        let lanczos = filter.outputImage ?? image
        // The main lobe reaches 1/scale pixels of the decode either side of a
        // pixel's centre; the bound is read at the decode's pixel nearest it.
        let side = 2 * (Int((1 / scale).rounded(.up)) + 1) + 1
        func bound(_ name: String) -> CIImage {
            image.clampedToExtent()
                .applyingFilter(name, parameters: ["inputWidth": side, "inputHeight": side])
                .cropped(to: image.extent)
                .samplingNearest()
                .transformed(by: CGAffineTransform(scaleX: scale, y: scale))
        }
        let held = lanczos
            .applyingFilter("CIMaximumCompositing",
                            parameters: [kCIInputBackgroundImageKey: bound("CIMorphologyRectangleMinimum")])
            .applyingFilter("CIMinimumCompositing",
                            parameters: [kCIInputBackgroundImageKey: bound("CIMorphologyRectangleMaximum")])
        return held.clampedToExtent()
            .cropped(to: CGRect(x: 0, y: 0,
                                width: (image.extent.width * scale).rounded(.down),
                                height: (image.extent.height * scale).rounded(.down)))
    }
}

/// The photograph in one line, as the status under the print shows it: the
/// camera, its focal length, the shutter speed and the ISO, "Nikon Z f  ·
/// 35 mm  ·  1/250 s  ·  ISO 400", leaving out what the file does not say.
/// The Windows app's `photoLine` writes the same.
enum PhotoLine {
    static func text(camera: String, focalLength: Double?, shutter: Double?, iso: Double?) -> String {
        var parts: [String] = []
        if !camera.isEmpty { parts.append(camera) }
        if let f = focalLength, f > 0 {
            parts.append(f < 10 ? String(format: "%.1f mm", f) : "\(Int(f.rounded())) mm")
        }
        if let t = shutter, t > 0 { parts.append(shutterSpeed(t)) }
        if let iso, iso > 0 { parts.append("ISO \(Int(iso.rounded()))") }
        return parts.joined(separator: "  ·  ")
    }

    /// As cameras show it: 1/250 s, 1/2 s, 0.6 s, 2 s, 1.3 s.
    static func shutterSpeed(_ t: Double) -> String {
        if t < 1 {
            let under = (1 / t).rounded()
            if under >= 1, abs(1 / under - t) / t < 0.05 { return "1/\(Int(under)) s" }
            return String(format: "%.1f s", t)
        }
        if abs(t - t.rounded()) < 0.05 { return "\(Int(t.rounded())) s" }
        return String(format: "%.1f s", t)
    }

    /// The camera as people name it: its maker's name as a brand, not the
    /// company's (NIKON CORPORATION is Nikon), and the model without the
    /// maker's name again in front (NIKON Z 7 is Z 7).
    static func camera(make: String?, model: String?) -> String {
        let brands = [("NIKON", "Nikon"), ("CANON", "Canon"), ("SONY", "Sony"), ("FUJIFILM", "Fujifilm"),
                      ("RICOH", "Ricoh"), ("PENTAX", "Pentax"), ("LEICA", "Leica"), ("OLYMPUS", "Olympus"),
                      ("OM DIGITAL", "OM System"), ("PANASONIC", "Panasonic"), ("HASSELBLAD", "Hasselblad"),
                      ("SIGMA", "Sigma"), ("APPLE", "Apple"), ("GOOGLE", "Google"), ("SAMSUNG", "Samsung"),
                      ("PHASE ONE", "Phase One"), ("DJI", "DJI")]
        let maker = (make ?? "").trimmingCharacters(in: .whitespaces)
        var name = (model ?? "").trimmingCharacters(in: .whitespaces)
        let brand = brands.first { maker.uppercased().hasPrefix($0.0) }?.1 ?? maker
        for (key, _) in brands where name.uppercased().hasPrefix(key + " ") {
            name = String(name.dropFirst(key.count + 1))
            break
        }
        return [brand, name].filter { !$0.isEmpty }.joined(separator: " ")
    }
}
