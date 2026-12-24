import Foundation
import CoreGraphics
import ImageIO
@testable import FLXCore

// Drives DocumentModel the way the app does — open, edit, open another,
// go back, fail to open, switch fast, export mid-load — and checks the state
// after each step. Uses generated images, so it runs anywhere.

var failures = 0
func check(_ ok: Bool, _ message: String) {
    print("   \(ok ? "ok  " : "FAIL") \(message)")
    if !ok { failures += 1 }
}

@MainActor
func waitUntil(timeout: Double = 15, _ condition: () -> Bool) async -> Bool {
    let deadline = Date().addingTimeInterval(timeout)
    while Date() < deadline {
        if condition() { return true }
        try? await Task.sleep(for: .milliseconds(20))
    }
    return condition()
}

/// Nothing decoding, nothing rendering, nothing pending.
@MainActor
func settle(_ m: DocumentModel) async -> Bool {
    // Give a just-scheduled decode its settle delay before judging.
    try? await Task.sleep(for: .milliseconds(200))
    return await waitUntil { !m.isDecoding && !m.isRendering && m.pendingURL == nil }
}

func writeImage(_ url: URL, width: Int, height: Int, colour: (Float, Float, Float)) throws {
    var px = [Float](repeating: 1, count: width * height * 4)
    for y in 0..<height { for x in 0..<width {
        let ramp = 0.03 + 0.5 * Float(x) / Float(width) * (0.6 + 0.4 * Float(y) / Float(height))
        let o = (y * width + x) * 4
        px[o] = ramp * colour.0; px[o + 1] = ramp * colour.1; px[o + 2] = ramp * colour.2
    }}
    try Exporter.write(linear: px, width: width, height: height, to: url, format: .tiff16, colorSpace: "sRGB")
}

/// Where the tests keep their libraries and the sidebar's prints, never in
/// the app's own.
let scratch = FileManager.default.temporaryDirectory.appendingPathComponent("flx-apptest-scratch-\(getpid())")

/// A library of its own for each model, so no test sees another's kept
/// settings.
@MainActor func scratchLibrary(_ defaults: UserDefaults = .standard) -> ImageLibrary {
    let library = ImageLibrary(directory: scratch.appendingPathComponent("library-\(UUID().uuidString)"),
                               defaults: defaults)
    library.saveDelay = .milliseconds(50)
    return library
}

func size(_ image: CGImage?) -> String { image.map { "\($0.width)x\($0.height)" } ?? "none" }

/// Mean of the display image's pixels in rows `rows` (fractions of the height), as 0...1 luminance.
func meanLuminance(_ image: CGImage?, rows: ClosedRange<Double>, columns: ClosedRange<Double> = 0...1) -> Double {
    guard let image else { return -1 }
    let w = image.width, h = image.height
    var buffer = [UInt8](repeating: 0, count: w * h * 4)
    guard let ctx = CGContext(data: &buffer, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4,
                              space: CGColorSpaceCreateDeviceRGB(),
                              bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return -1 }
    ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
    var sum = 0.0, n = 0.0
    // A bitmap context's memory starts at the top row, like the fractions.
    for y in Int(rows.lowerBound * Double(h))..<max(Int(rows.upperBound * Double(h)), 1) {
        let row = min(y, h - 1) * w * 4
        for x in Int(columns.lowerBound * Double(w))..<max(Int(columns.upperBound * Double(w)), 1) {
            let o = row + min(x, w - 1) * 4
            sum += (0.2126 * Double(buffer[o]) + 0.7152 * Double(buffer[o + 1]) + 0.0722 * Double(buffer[o + 2])) / 255
            n += 1
        }
    }
    return sum / max(n, 1)
}

/// A small JPEG carrying a camera's metadata, written with ImageIO directly so
/// the export code under test has no hand in making it.
func writePhoto(_ url: URL, width: Int, height: Int, properties: [CFString: Any]) throws {
    let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8, bytesPerRow: 0,
                            space: CGColorSpace(name: CGColorSpace.sRGB)!,
                            bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
    context.setFillColor(CGColor(red: 0.6, green: 0.5, blue: 0.4, alpha: 1))
    context.fill(CGRect(x: 0, y: 0, width: width, height: height))
    let destination = CGImageDestinationCreateWithURL(url as CFURL, "public.jpeg" as CFString, 1, nil)!
    CGImageDestinationAddImage(destination, context.makeImage()!, properties as CFDictionary)
    guard CGImageDestinationFinalize(destination) else { throw CocoaError(.fileWriteUnknown) }
}

@MainActor
func run() async throws {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-apptest-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    let a = dir.appendingPathComponent("A.tif"), b = dir.appendingPathComponent("B.tif")
    let c = dir.appendingPathComponent("C.tif"), bad = dir.appendingPathComponent("broken.tif")
    try writeImage(a, width: 600, height: 400, colour: (1.2, 1.0, 0.8))
    try writeImage(b, width: 300, height: 450, colour: (0.8, 1.0, 1.2))
    try writeImage(c, width: 500, height: 500, colour: (1.0, 1.0, 1.0))
    try Data("not an image".utf8).write(to: bad)

    let m = DocumentModel(library: scratchLibrary())

    print("open an image")
    m.open(url: a)
    check(await settle(m) && m.fileURL == a && size(m.displayImage) == "600x400",
          "A is on screen at \(size(m.displayImage))")

    print("edit it")
    var r = m.recipe
    r.filmStock = "kodak_ektar_100"
    r.brightness = 0.1
    var mask = LocalMask()
    mask.shape = .oval
    mask.points = [CGPoint(x: 0.5, y: 0.5), CGPoint(x: 0.7, y: 0.5), CGPoint(x: 0.5, y: 0.7)]
    mask.stops = 0.5
    r.masks = [mask]
    var gradient = ExposureGradient()
    gradient.exposureEV = -1
    r.gradients = [gradient]
    m.recipe = r
    m.whiteBalance = .custom
    m.customTemperature = 4000
    check(await settle(m) && m.resolvedRecipe?.brightness == 0.1 && m.resolvedRecipe?.masks.count == 1
              && m.resolvedRecipe?.gradients.count == 1,
          "A renders with its edits (brightness, one mask, a gradient, custom white balance)")

    print("drop a different image")
    m.open(url: b)
    check(m.fileURL == a && m.pendingURL == b && !m.canExport,
          "while B decodes, A stays on screen and export waits")
    check(await settle(m), "B finishes loading")
    check(m.fileURL == b && size(m.displayImage) == "300x450", "B is on screen at \(size(m.displayImage))")
    check(m.recipe.filmStock == "kodak_ektar_100", "B keeps the look: film is still Ektar 100")
    check(m.recipe.brightness == 0 && m.recipe.masks.isEmpty && m.recipe.gradients.isEmpty,
          "B starts without A's adjustments (brightness \(m.recipe.brightness), \(m.recipe.masks.count) masks, \(m.recipe.gradients.count) gradients)")
    check(m.whiteBalance == .filmReference, "B starts at film-reference white balance, not A's 4000 K")

    print("a new image starts with the default autos, whatever the last one had")
    var rb = m.recipe
    rb.autoExposure = false
    rb.autoDensity = true
    rb.autoGrade = true
    rb.shadows = 0.3
    m.recipe = rb
    _ = await settle(m)
    m.open(url: c)
    check(await settle(m) && m.fileURL == c, "C is on screen")
    check(m.recipe.autoExposure && !m.recipe.autoDensity && !m.recipe.autoGrade && m.meteredExposureEV != nil,
          "C opens with Auto Exposure on, metered at \(m.meteredExposureEV.map { String(format: "%+.2f EV", $0) } ?? "-"), and Auto Brightness and Auto Contrast off, though B had them the other way round")

    print("go back to the first image")
    m.open(url: a)
    check(await settle(m) && m.fileURL == a && size(m.displayImage) == "600x400", "A is back on screen")
    check(m.recipe.brightness == 0.1 && m.recipe.masks.count == 1 && m.recipe.masks.first?.id == mask.id
              && m.recipe.gradients.first?.id == gradient.id,
          "A's own edits are restored, mask and gradient included")
    check(m.whiteBalance == .custom && m.customTemperature == 4000, "A's custom 4000 K white balance is restored")
    m.open(url: b)
    check(await settle(m) && m.recipe.shadows == 0.3 && m.recipe.autoGrade,
          "B's edits survived the round trip too (shadows \(m.recipe.shadows))")

    print("graduated exposure changes its own side of the frame and nothing else")
    // With every auto on: the meters read the frame as if the gradient were
    // not there, so neither the exposure nor the print moves outside it.
    m.open(url: c)
    _ = await settle(m)
    let cBefore = m.recipe
    var rc = m.recipe
    rc.autoExposure = true
    rc.autoGrade = true
    rc.autoDensity = true
    rc.gradients = []
    m.recipe = rc
    _ = await settle(m)
    let meteredBare = (m.meteredExposureEV, m.meteredGrade, m.meteredBrightness)
    let topBare = meanLuminance(m.displayImage, rows: 0.0...0.2)
    let bottomBare = meanLuminance(m.displayImage, rows: 0.8...1.0)
    for ev in [-2.0, 1.0] {
        var g = ExposureGradient()
        g.points = [CGPoint(x: 0.5, y: 0.3), CGPoint(x: 0.5, y: 0.6)]
        g.exposureEV = ev
        rc.gradients = [g]
        m.recipe = rc
        _ = await settle(m)
        let top = meanLuminance(m.displayImage, rows: 0.0...0.2)
        let bottom = meanLuminance(m.displayImage, rows: 0.8...1.0)
        let metered = (m.meteredExposureEV, m.meteredGrade, m.meteredBrightness)
        check((ev < 0 ? top < topBare - 0.1 : top > topBare + 0.05) && abs(bottom - bottomBare) < 0.002
                  && metered == meteredBare,
              String(format: "%+.0f EV: top %.3f -> %.3f, bottom %.3f -> %.3f, meters unchanged: %@",
                     ev, topBare, top, bottomBare, bottom, metered == meteredBare ? "yes" : "no"))
    }
    // Two -1 EV gradients over the same side print exactly like one at -2 EV.
    var single = ExposureGradient()
    single.points = [CGPoint(x: 0.5, y: 0.3), CGPoint(x: 0.5, y: 0.6)]
    single.exposureEV = -2
    rc.gradients = [single]
    m.recipe = rc
    _ = await settle(m)
    let topSingle = meanLuminance(m.displayImage, rows: 0.0...0.2)
    var half = single
    half.exposureEV = -1
    var otherHalf = half
    otherHalf.id = UUID()
    rc.gradients = [half, otherHalf]
    m.recipe = rc
    _ = await settle(m)
    let topStacked = meanLuminance(m.displayImage, rows: 0.0...0.2)
    let bottomStacked = meanLuminance(m.displayImage, rows: 0.8...1.0)
    check(abs(topStacked - topSingle) < 0.002 && abs(bottomStacked - bottomBare) < 0.002
              && (m.meteredExposureEV, m.meteredGrade, m.meteredBrightness) == meteredBare,
          String(format: "two -1 EV gradients stack to one -2 EV: top %.3f against %.3f, bottom %.3f",
                 topStacked, topSingle, bottomStacked))
    // An oval darkens its middle and leaves the edges, inverted the other way
    // round, and the meters see neither. The middle is well inside the full
    // compensation, the top band well outside the oval.
    func middle() -> Double { meanLuminance(m.displayImage, rows: 0.4...0.6, columns: 0.35...0.65) }
    rc.gradients = []
    m.recipe = rc
    _ = await settle(m)
    let middleBare = middle()
    for inverted in [false, true] {
        var oval = ExposureGradient()
        oval.shape = .oval
        oval.points = [CGPoint(x: 0.5, y: 0.5), CGPoint(x: 0.85, y: 0.5), CGPoint(x: 0.5, y: 0.75)]
        oval.featherAmount = 0.3
        oval.isInverted = inverted
        oval.exposureEV = -2
        rc.gradients = [oval]
        m.recipe = rc
        _ = await settle(m)
        let (top, mid) = (meanLuminance(m.displayImage, rows: 0.0...0.2), middle())
        let metered = (m.meteredExposureEV, m.meteredGrade, m.meteredBrightness)
        check((inverted ? abs(mid - middleBare) < 0.002 && top < topBare - 0.1
                        : mid < middleBare - 0.1 && abs(top - topBare) < 0.002) && metered == meteredBare,
              String(format: "an oval at -2 EV%@: middle %.3f -> %.3f, top %.3f -> %.3f, meters unchanged: %@",
                     inverted ? ", inverted" : "", middleBare, mid, topBare, top, metered == meteredBare ? "yes" : "no"))
    }
    m.recipe = cBefore
    _ = await settle(m)

    print("drop a file that is not an image")
    m.open(url: a)
    _ = await settle(m)
    m.open(url: bad)
    _ = await settle(m)
    check(m.fileURL == a && size(m.displayImage) == "600x400" && m.recipe.brightness == 0.1,
          "A stays on screen with its edits")
    check(m.errorMessage?.contains("broken.tif") == true, "and the error says which file: \(m.errorMessage ?? "none")")
    check(m.canExport, "export still works for A")

    print("switch quickly")
    m.open(url: b)
    m.open(url: c)
    check(await settle(m) && m.fileURL == c && size(m.displayImage) == "500x500",
          "the last image asked for wins (C, \(size(m.displayImage)))")
    m.open(url: b)
    m.open(url: c)
    check(await settle(m) && m.fileURL == c, "going to B and straight back leaves C on screen")

    print("drag a slider fast")
    for i in 0..<60 {
        var rr = m.recipe
        rr.brightness = Double(i) / 300
        m.recipe = rr
    }
    check(await settle(m) && m.resolvedRecipe?.brightness == 59.0 / 300,
          "the frame on screen is the last value, not a queued one")

    // The paper as a film is picked (Settings, General), in both rules. This
    // model keeps its settings in the test's own standard defaults: the rule
    // and the papers remembered start clean, and are cleared after.
    let standardPrefs = UserDefaults.standard
    func pickFrom(_ film: String, _ paper: String) {
        var r = m.recipe
        r.filmStock = film
        r.printStock = paper
        m.recipe = r
    }

    print("the paper follows the film")
    standardPrefs.removeObject(forKey: PaperMemory.key)
    standardPrefs.set(PaperRule.followsFilm.rawValue, forKey: PaperRule.key)
    pickFrom("kodak_portra_400", "kodak_portra_endura")
    m.selectFilm("kodak_gold_200")
    check(m.recipe.printStock == "kodak_ektacolor_edge", "Gold 200 brings its own paper, Ektacolor Edge (\(m.recipe.printStock))")
    m.selectFilm("kodak_tri_x_400")
    check(m.recipe.printStock == "ilford_multigrade_rc_deluxe", "Tri-X its own, Multigrade (\(m.recipe.printStock))")
    m.selectPaper("kodak_portra_endura")
    m.selectFilm("ilford_hp5_plus")
    check(m.recipe.printStock == "ilford_multigrade_rc_deluxe",
          "HP5 its own again, whatever was chosen for Tri-X (\(m.recipe.printStock))")
    m.selectFilm("kodak_exr_200t")
    check(m.recipe.printStock == "fujifilm_fcp_3519", "EXR 200T moves the print onto F-CP 3519 (\(m.recipe.printStock))")
    m.selectFilm("fujifilm_eterna_500t")
    check(m.recipe.printStock == "fujifilm_fcp_3510", "Eterna 500T onto its own, F-CP 3510")
    m.selectFilm("kodak_5251_50t")
    check(m.recipe.printStock == "kodak_5385", "5251 onto its companion print film, 5385 (\(m.recipe.printStock))")
    m.selectFilm("kodak_double_x_5222")
    check(m.recipe.printStock == "kodak_2302", "Double-X onto its silver release print film, 2302 (\(m.recipe.printStock))")
    m.selectPaper("kodak_2393")
    m.selectFilm("kodak_vision3_250d")
    check(m.recipe.printStock == "kodak_2383", "Vision3 250D onto 2383, from a print film chosen by hand too")
    m.selectFilm("kodak_portra_400")
    check(m.recipe.printStock == "kodak_portra_endura", "a still film leaves the print film for its own paper")
    check(await settle(m) && m.displayImage != nil, "and it renders")

    print("the paper stays with the kind of film")
    standardPrefs.removeObject(forKey: PaperMemory.key)
    standardPrefs.set(PaperRule.staysWithKind.rawValue, forKey: PaperRule.key)
    pickFrom("kodak_portra_400", "kodak_portra_endura")
    m.selectFilm("kodak_gold_200")
    check(m.recipe.printStock == "kodak_portra_endura", "Gold 200 stays on the colour paper Portra 400 was on")
    m.selectFilm("kodak_tri_x_400")
    check(m.recipe.printStock == "ilford_multigrade_rc_deluxe",
          "Tri-X, the first black-and-white film, its own paper (\(m.recipe.printStock))")
    m.selectFilm("ilford_hp5_plus")
    check(m.recipe.printStock == "ilford_multigrade_rc_deluxe", "another black-and-white film keeps the paper")
    m.selectPaper("kodak_portra_endura")
    m.selectFilm("kodak_tri_x_400")
    check(m.recipe.printStock == "kodak_portra_endura", "a colour paper chosen for a silver film stays with the next one")
    m.selectPaper("ilford_multigrade_rc_deluxe")
    m.selectFilm("kodak_portra_400")
    check(m.recipe.printStock == "kodak_portra_endura", "back to colour film, back to the colour paper it was on")
    m.selectPaper("fujifilm_crystal_archive_typeii")
    m.selectFilm("kodak_tri_x_400")
    check(m.recipe.printStock == "ilford_multigrade_rc_deluxe", "back to black and white, back to its paper")
    m.selectFilm("kodak_gold_200")
    check(m.recipe.printStock == "fujifilm_crystal_archive_typeii",
          "and to colour again, the colour paper picked last (\(m.recipe.printStock))")
    m.selectFilm("kodak_exr_200t")
    check(m.recipe.printStock == "fujifilm_fcp_3519", "the first motion picture film, its own print film, F-CP 3519")
    m.selectFilm("fujifilm_eterna_500t")
    check(m.recipe.printStock == "fujifilm_fcp_3519", "another motion picture film keeps the print film")
    m.selectPaper("kodak_2393")
    m.selectFilm("kodak_vision3_250d")
    check(m.recipe.printStock == "kodak_2393", "a print film chosen by hand stays (\(m.recipe.printStock))")
    m.selectFilm("kodak_double_x_5222")
    check(m.recipe.printStock == "kodak_2302", "Double-X, the first silver motion picture film, its own print film, 2302")
    m.selectFilm("kodak_vision3_500t")
    check(m.recipe.printStock == "kodak_2393", "back to colour motion picture film, back to its print film (\(m.recipe.printStock))")
    m.selectFilm("kodak_portra_400")
    check(m.recipe.printStock == "fujifilm_crystal_archive_typeii", "a still film leaves the print film for its colour paper")
    m.selectPaper("kodak_2383")
    m.selectFilm("kodak_gold_200")
    check(m.recipe.printStock == "kodak_2383", "a print film chosen for a still film stays")
    m.selectFilm("fujifilm_provia_100f")
    check(m.recipe.printStock == "kodak_2383", "a slide, seen on the light table, leaves the paper as it was")
    m.selectFilm("kodak_portra_400")
    check(m.recipe.printStock == "kodak_2383", "and the colour negative after it keeps it")
    m.selectPaper("kodak_portra_endura")
    check(await settle(m) && m.displayImage != nil, "and it renders")
    standardPrefs.removeObject(forKey: PaperMemory.key)
    standardPrefs.removeObject(forKey: PaperRule.key)

    print("pick a slide after setting \"Print on paper\" by hand")
    // Set by hand on a negative, it stayed pinned, and every slide picked
    // afterwards printed on RA-4 paper, as a negative.
    var pinned = m.recipe
    pinned.filmStock = "kodak_portra_400"
    pinned.scanFilm = false
    m.recipe = pinned
    m.selectFilm("fujifilm_velvia_50")
    check(m.isTransparency && m.recipe.scanFilm == nil, "the slide goes on the light table, as its stock does")
    var printedSlide = m.recipe
    printedSlide.scanFilm = false
    m.recipe = printedSlide
    m.selectFilm("kodak_ektachrome_100")
    check(!m.isTransparency, "slides printed on paper by choice: another slide is printed too")
    m.selectFilm("polaroid_polacolor_559")
    check(m.isTransparency && m.recipe.scanFilm == false,
          "an instant print after them is the print, seen as it is, whatever the slides were set to")
    m.selectFilm("kodak_ektachrome_100")
    m.selectFilm("kodak_portra_400")
    check(!m.isTransparency && m.recipe.scanFilm == nil, "and a negative after it prints, as its stock does")
    check(await settle(m) && m.displayImage != nil, "and it renders")

    print("a camera filter goes when the new film has none like it")
    var filtered = m.recipe
    filtered.filmStock = "kodak_tri_x_400"
    filtered.printStock = "ilford_multigrade_rc_deluxe"
    filtered.lensFilter = "red"
    m.recipe = filtered
    m.selectFilm("fujifilm_velvia_50")
    check(m.recipe.lensFilter == nil, "Tri-X's red filter is not carried to a slide")
    var warmed = m.recipe
    warmed.lensFilter = "812"
    m.recipe = warmed
    m.selectFilm("fujifilm_provia_100f")
    check(m.recipe.lensFilter == "812", "a slide's warming filter stays on another slide")
    m.selectFilm("kodak_portra_400")
    check(m.recipe.lensFilter == "812", "and on a colour negative, which takes Tiffen's filters too")
    check(await settle(m) && m.displayImage != nil, "and it renders")
    var converted = m.recipe
    converted.lensFilter = "85b"
    m.recipe = converted
    m.selectFilm("kodak_exr_200t")
    check(m.recipe.lensFilter == "85b", "an 85B stays on a motion picture stock")
    m.selectFilm("kodak_tri_x_400")
    check(m.recipe.lensFilter == nil, "and goes on black and white, whose filters are Wratten's")
    check(await settle(m) && m.displayImage != nil, "and it renders")

    print("Phoenix opens a little softer, at Contrast -30 on its own scale")
    // Its curves print 2.2 times as hard as Portra 400's; it opens at R200.5
    // (Felix's pick), and Reset goes back there. A grade left at a film's own
    // default moves with the film; one set by hand stays.
    var neutral = m.recipe
    neutral.filmStock = "kodak_portra_400"
    neutral.grade = Double(Constants.gradeReference)
    m.recipe = neutral
    m.selectFilm("harman_phoenix_200")
    check(m.recipe.grade == 200.5, String(format: "an untouched grade moves to Phoenix's R%.1f", m.recipe.grade))
    m.selectFilm("kodak_gold_200")
    check(m.recipe.grade == Double(Constants.gradeReference), "and back to R115 on the next film")
    var handSet = m.recipe
    handSet.grade = 130
    m.recipe = handSet
    m.selectFilm("harman_phoenix_200")
    check(m.recipe.grade == 130, "a grade set by hand stays")
    m.resetTone()
    check(m.recipe.grade == 200.5 && m.recipe.carryingLook().grade == 200.5,
          "Reset, and the next image, open Phoenix at R200.5")
    check(await settle(m) && m.displayImage != nil, "and it renders")
    m.selectFilm("kodak_portra_400")

    print("motion picture stocks have a group of their own")
    func stocks(_ groups: [(title: String, entries: [PackIndexEntry])], _ title: String) -> [String] {
        groups.first { $0.title == title }?.entries.map { $0.stock } ?? []
    }
    let filmGroups = PackIndexEntry.groups(PackLibrary.shared.filmStocks, films: true)
    let titles = filmGroups.map { $0.title }
    check(titles == ["Colour negative", "Motion picture", "Colour slide", "Black and white", "Instant print"]
              && stocks(filmGroups, "Instant print") == ["polaroid_polacolor_559", "polaroid_polapan_pro_100", "polaroid_553"]
              && !stocks(filmGroups, "Black and white").contains("polaroid_553"),
          "films: \(titles.joined(separator: ", ")); Polaroid's prints apart from the films they are not")
    // A maker's line together, the lower speed first (Felix, 2026-11-11).
    let all = PackLibrary.shared.filmStocks.map(\.stock)
    let lines = [["fujifilm_velvia_50", "fujifilm_velvia_100"],
                 ["kodak_elite_chrome_extra_color_100", "kodak_elite_chrome_200"],
                 ["kodak_vision3_50d", "kodak_vision3_200t", "kodak_vision3_250d", "kodak_vision3_500t"],
                 ["kodak_exr_50d", "kodak_exr_200t"], ["fujifilm_eterna_vivid_160t", "fujifilm_eterna_500t"],
                 ["kodak_kodachrome_25", "kodak_kodachrome_64", "kodak_kodachrome_200"],
                 ["kodak_portra_800", "kodak_portra_800_push1", "kodak_portra_800_push2"],
                 ["polaroid_polapan_pro_100", "polaroid_553"]]
    let misordered = lines.filter { line in
        let at = line.compactMap { all.firstIndex(of: $0) }
        return at.count != line.count || at != at.sorted() || at.last! - at.first! != line.count - 1
    }
    check(misordered.isEmpty, "each line of films together, slowest first\(misordered.isEmpty ? "" : ": not \(misordered)")")
    let cine = stocks(filmGroups, "Motion picture"), negatives = stocks(filmGroups, "Colour negative")
    check(cine.contains("kodak_vision3_500t") && !negatives.contains("kodak_vision3_500t")
          && negatives.contains("kodak_portra_400"),
          "Vision3 sits under Motion picture, Portra under Colour negative (\(cine.count) motion picture stocks)")
    let paperGroups = PackIndexEntry.groups(PackLibrary.shared.printStocks, films: false)
    let printFilms = stocks(paperGroups, "Motion picture")
    check(["kodak_2383", "kodak_2393", "fujifilm_fcp_3519", "fujifilm_fcp_3510", "fujifilm_eterna_cp_3513di",
           "kodak_5385"].allSatisfy(printFilms.contains),
          "Kodak's and Fujifilm's print films sit under Motion picture among the papers (\(printFilms.count))")
    check(cine.contains("fujifilm_eterna_500t") && !negatives.contains("fujifilm_eterna_500t"),
          "Fujifilm's Eterna stocks sit under Motion picture too")
    let eterna = try PackLibrary.shared.pack("fujifilm_eterna_500t").targetPrint
    let exr = try PackLibrary.shared.pack("kodak_exr_200t").targetPrint
    check(eterna == "fujifilm_fcp_3510" && exr == "fujifilm_fcp_3519",
          "Fujifilm's motion picture negatives print on F-CP 3510, Kodak's EXR on F-CP 3519 (\(eterna ?? "-"), \(exr ?? "-"))")

    print("a file opened from Finder goes to the mode that reads it")
    let routes: [(String, AppMode)] = [("clip.mov", .motion), ("clip.mp4", .motion), ("frame.NEF", .stills),
                                       ("frame.dng", .stills), ("print.tif", .stills), ("photo.jpg", .stills)]
    for (name, want) in routes {
        let got = AppMode.opening(URL(fileURLWithPath: "/tmp/\(name)"))
        check(got == want, "\(name) opens in \(got.rawValue)")
    }

    print("export while a new image loads")
    let out = dir.appendingPathComponent("out.tif")
    m.open(url: a)
    await m.export(to: out, format: .tiff16)
    check(!FileManager.default.fileExists(atPath: out.path), "export refuses mid-load instead of mixing images")
    _ = await settle(m)
    await m.export(to: out, format: .tiff16)
    let written = CGImageSourceCreateWithURL(out as CFURL, nil).flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(written?.width == 600 && written?.height == 400, "after loading, A exports at \(size(written))")

    print("export at a long edge")
    let atLongEdge = dir.appendingPathComponent("smaller.jpg")
    await m.export(to: atLongEdge, format: .jpeg, longEdge: 300)
    let small = CGImageSourceCreateWithURL(atLongEdge as CFURL, nil).flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(size(small) == "300x200", "a long edge of 300 px writes A at \(size(small))")
    check(m.status == "Exported smaller.jpg, 300 × 200", "and the status line says how large: \(m.status)")
    let larger = dir.appendingPathComponent("larger.jpg")
    await m.export(to: larger, format: .jpeg, longEdge: 4000)
    let notEnlarged = CGImageSourceCreateWithURL(larger as CFURL, nil).flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(size(notEnlarged) == "600x400", "a long edge beyond the picture's leaves it at its own size: \(size(notEnlarged))")

    print("export keeps the photograph's metadata")
    // Stored 300x200 and marked to be turned a quarter (orientation 6), as a
    // camera held upright writes it.
    let shot = dir.appendingPathComponent("camera.jpg")
    try writePhoto(shot, width: 300, height: 200, properties: [
        kCGImagePropertyOrientation: 6,
        kCGImagePropertyTIFFDictionary: [
            kCGImagePropertyTIFFMake: "NIKON CORPORATION", kCGImagePropertyTIFFModel: "NIKON Z f",
            kCGImagePropertyTIFFOrientation: 6, kCGImagePropertyTIFFDateTime: "2026:10:14 13:15:13",
            kCGImagePropertyTIFFSoftware: "Ver.02.00"],
        kCGImagePropertyExifDictionary: [
            kCGImagePropertyExifDateTimeOriginal: "2026:10:14 13:15:13",
            kCGImagePropertyExifSubsecTimeOriginal: "28",
            kCGImagePropertyExifOffsetTimeOriginal: "+02:00",
            kCGImagePropertyExifLensMake: "NIKON",
            kCGImagePropertyExifLensModel: "NIKKOR Z 24-200mm f/4-6.3 VR",
            kCGImagePropertyExifFNumber: 9, kCGImagePropertyExifExposureTime: 0.002,
            kCGImagePropertyExifISOSpeedRatings: [100], kCGImagePropertyExifFocalLength: 24],
        kCGImagePropertyGPSDictionary: [
            kCGImagePropertyGPSLatitude: 48.1374, kCGImagePropertyGPSLatitudeRef: "N",
            kCGImagePropertyGPSLongitude: 11.5755, kCGImagePropertyGPSLongitudeRef: "E",
            kCGImagePropertyGPSStatus: "A"],
    ])
    m.open(url: shot)
    _ = await settle(m)
    let print1 = dir.appendingPathComponent("print.jpg")
    await m.export(to: print1, format: .jpeg)
    let meta = RawLoader.metadata(of: print1) ?? [:]
    let exif = meta[kCGImagePropertyExifDictionary] as? [CFString: Any] ?? [:]
    let tiff = meta[kCGImagePropertyTIFFDictionary] as? [CFString: Any] ?? [:]
    let gps = meta[kCGImagePropertyGPSDictionary] as? [CFString: Any] ?? [:]
    check(exif[kCGImagePropertyExifDateTimeOriginal] as? String == "2026:10:14 13:15:13"
          && exif[kCGImagePropertyExifSubsecTimeOriginal] as? String == "28"
          && exif[kCGImagePropertyExifOffsetTimeOriginal] as? String == "+02:00",
          "when it was taken, to the hundredth and with the time zone")
    check(tiff[kCGImagePropertyTIFFMake] as? String == "NIKON CORPORATION"
          && tiff[kCGImagePropertyTIFFModel] as? String == "NIKON Z f", "the camera")
    check(exif[kCGImagePropertyExifLensModel] as? String == "NIKKOR Z 24-200mm f/4-6.3 VR"
          && exif[kCGImagePropertyExifLensMake] as? String == "NIKON", "the lens")
    check(exif[kCGImagePropertyExifFNumber] as? Double == 9 && exif[kCGImagePropertyExifExposureTime] as? Double == 0.002
          && exif[kCGImagePropertyExifISOSpeedRatings] as? [Int] == [100]
          && exif[kCGImagePropertyExifFocalLength] as? Double == 24, "aperture, shutter, ISO and focal length")
    check((gps[kCGImagePropertyGPSLatitude] as? Double).map { abs($0 - 48.1374) < 1e-4 } == true
          && (gps[kCGImagePropertyGPSLongitude] as? Double).map { abs($0 - 11.5755) < 1e-4 } == true,
          "where it was taken")
    let upright = CGImageSourceCreateWithURL(print1 as CFURL, nil).flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(meta[kCGImagePropertyOrientation] as? Int == 1 && upright?.width == 200 && upright?.height == 300,
          "upright pixels, marked as needing no turn (\(size(upright)))")
    check(tiff[kCGImagePropertyTIFFSoftware] as? String == "FLX Film Lab"
          && exif[kCGImagePropertyExifPixelXDimension] as? Int == 200
          && exif[kCGImagePropertyExifPixelYDimension] as? Int == 300,
          "FLX Film Lab as the software (its version in the app), and the export's own size")
    let filmName = (try? PackLibrary.shared.pack(m.recipe.filmStock))?.name ?? "?"
    let paperName = (try? PackLibrary.shared.pack(m.recipe.printStock))?.name ?? "?"
    let said = "Edited with FLX Film Lab. Film profile: \(filmName); paper: \(paperName)"
    check(exif[kCGImagePropertyExifUserComment] as? String == said
          && tiff[kCGImagePropertyTIFFImageDescription] as? String == said,
          "the film and the paper, in the user comment and the description: \(exif[kCGImagePropertyExifUserComment] ?? "-")")

    // A camera's own comment and description stay, the film after the comment.
    let commented = dir.appendingPathComponent("commented.jpg")
    try writePhoto(commented, width: 300, height: 200, properties: [
        kCGImagePropertyTIFFDictionary: [kCGImagePropertyTIFFImageDescription: "Harbour, early"],
        kCGImagePropertyExifDictionary: [kCGImagePropertyExifUserComment: "Roll 12"],
    ])
    m.open(url: commented)
    _ = await settle(m)
    var bw = m.recipe
    bw = bw.loadingFilm("kodak_tri_x_400")
    bw.lensFilter = "red"
    m.recipe = bw
    _ = await settle(m)
    for format in [Exporter.Format.jpeg, .tiff16, .png] {
        let out = dir.appendingPathComponent("commented print.\(format.utType.preferredFilenameExtension ?? "img")")
        await m.export(to: out, format: format)
        let meta = RawLoader.metadata(of: out) ?? [:]
        let exif = meta[kCGImagePropertyExifDictionary] as? [CFString: Any] ?? [:]
        let tiff = meta[kCGImagePropertyTIFFDictionary] as? [CFString: Any] ?? [:]
        let comment = exif[kCGImagePropertyExifUserComment] as? String ?? "-"
        let iptc = meta[kCGImagePropertyIPTCDictionary] as? [CFString: Any] ?? [:]
        let description = tiff[kCGImagePropertyTIFFImageDescription] ?? iptc[kCGImagePropertyIPTCCaptionAbstract]
        let filter = (try? PackLibrary.shared.pack("kodak_tri_x_400"))?.lensFilter("red")?.designation ?? "?"
        check(comment.hasPrefix("Roll 12\nEdited with FLX Film Lab. Film profile: Kodak Tri-X 400; camera filter: \(filter); paper: ")
              && description as? String == "Harbour, early"
              && tiff[kCGImagePropertyTIFFSoftware] as? String == "FLX Film Lab",
              "\(format.utType.preferredFilenameExtension ?? "?"): the camera's comment and description stay, the film, its filter and the paper follow: \(comment.replacingOccurrences(of: "\n", with: " / "))")
    }
    var slide = m.recipe.loadingFilm("fujifilm_provia_100f")
    slide.scanFilm = nil
    check(Exporter.Provenance(recipe: slide).description == "Edited with FLX Film Lab. Film profile: Fujifilm Provia 100F",
          "a slide viewed as one names no paper: \(Exporter.Provenance(recipe: slide).description)")
    slide.lensFilter = "81c"
    let warming = (try? PackLibrary.shared.pack("fujifilm_provia_100f"))?.lensFilter("81c")?.designation ?? "?"
    check(Exporter.Provenance(recipe: slide).description
              == "Edited with FLX Film Lab. Film profile: Fujifilm Provia 100F; camera filter: \(warming)",
          "and goes from the film straight to its camera filter: \(Exporter.Provenance(recipe: slide).description)")
    var instant = m.recipe.loadingFilm("polaroid_polacolor_559")
    instant.scanFilm = false
    instant.processingTemperature = 35
    check(Exporter.Provenance(recipe: instant).description == "Edited with FLX Film Lab. Film profile: Polaroid Polacolor 559",
          "an instant print, the print itself, names no paper: \(Exporter.Provenance(recipe: instant).description)")
    // A motion picture film on its print film names the print film; the
    // comment says what Settings ticks, and with nothing ticked, nothing.
    let cineRecipe = m.recipe.loadingFilm("kodak_vision3_250d")
    let cineName = (try? PackLibrary.shared.pack(cineRecipe.filmStock))?.name ?? "?"
    let printName = (try? PackLibrary.shared.pack(cineRecipe.printStock))?.name ?? "?"
    check(cineRecipe.printStock == "kodak_2383"
          && Exporter.Provenance(recipe: cineRecipe).description
              == "Edited with FLX Film Lab. Film profile: \(cineName); print film: \(printName)",
          "a motion picture film names its print film: \(Exporter.Provenance(recipe: cineRecipe).description)")
    var redTriX = m.recipe.loadingFilm("kodak_tri_x_400")
    redTriX.lensFilter = "red"
    let paperOf = (try? PackLibrary.shared.pack(redTriX.printStock))?.name ?? "?"
    check(Exporter.Provenance(recipe: redTriX, comment: .init(film: true, paper: false, filter: false)).description
              == "Edited with FLX Film Lab. Film profile: Kodak Tri-X 400"
          && Exporter.Provenance(recipe: redTriX, comment: .init(film: false, paper: true, filter: false)).description
              == "Edited with FLX Film Lab. Paper: \(paperOf)"
          && Exporter.Provenance(recipe: redTriX, comment: .init(film: false, paper: false, filter: true)).description
              .hasPrefix("Edited with FLX Film Lab. Camera filter: ")
          && Exporter.Provenance(recipe: redTriX, comment: .none).description.isEmpty,
          "the comment names what is ticked, each alone, and nothing when nothing is")
    let redFilter = (try? PackLibrary.shared.pack("kodak_tri_x_400"))?.lensFilter("red")?.designation ?? "?"
    check(Exporter.Provenance(recipe: redTriX, comment: .init(editedWith: false)).description
              == "Film profile: Kodak Tri-X 400; camera filter: \(redFilter); paper: \(paperOf)"
          && Exporter.Provenance(recipe: redTriX, comment: .init(editedWith: false, film: false, paper: true, filter: false))
              .description == "Paper: \(paperOf)"
          && Exporter.Provenance(recipe: redTriX, comment: .init(editedWith: true, film: false, paper: false, filter: false))
              .description == "Edited with FLX Film Lab.",
          "without the credit it starts at the film, and the credit alone stands alone: \(Exporter.Provenance(recipe: redTriX, comment: .init(editedWith: false)).description)")
    UserDefaults.standard.set(false, forKey: Exporter.ExportComment.editedWithKey)
    let uncredited = dir.appendingPathComponent("uncredited print.jpg")
    await m.export(to: uncredited, format: .jpeg)
    UserDefaults.standard.removeObject(forKey: Exporter.ExportComment.editedWithKey)
    let uncreditedExif = (RawLoader.metadata(of: uncredited) ?? [:])[kCGImagePropertyExifDictionary] as? [CFString: Any] ?? [:]
    let uncreditedComment = uncreditedExif[kCGImagePropertyExifUserComment] as? String ?? "-"
    check(uncreditedComment.hasPrefix("Roll 12\nFilm profile: Kodak Tri-X 400; camera filter: ")
          && !uncreditedComment.contains("Edited with"),
          "Settings' credit switched off, the comment names the film alone: \(uncreditedComment.replacingOccurrences(of: "\n", with: " / "))")
    for key in Exporter.ExportComment.keys {
        UserDefaults.standard.set(false, forKey: key)
    }
    let silent = dir.appendingPathComponent("silent print.jpg")
    await m.export(to: silent, format: .jpeg)
    for key in Exporter.ExportComment.keys {
        UserDefaults.standard.removeObject(forKey: key)
    }
    let silentMeta = RawLoader.metadata(of: silent) ?? [:]
    let silentExif = silentMeta[kCGImagePropertyExifDictionary] as? [CFString: Any] ?? [:]
    let silentTiff = silentMeta[kCGImagePropertyTIFFDictionary] as? [CFString: Any] ?? [:]
    let silentIptc = silentMeta[kCGImagePropertyIPTCDictionary] as? [CFString: Any] ?? [:]
    check((silentExif[kCGImagePropertyExifUserComment] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) == "Roll 12"
          && (silentTiff[kCGImagePropertyTIFFImageDescription] ?? silentIptc[kCGImagePropertyIPTCCaptionAbstract]) as? String
              == "Harbour, early"
          && silentTiff[kCGImagePropertyTIFFSoftware] as? String == "FLX Film Lab",
          "with nothing ticked, the camera's comment and description alone, FLX Film Lab still the software: \(silentExif[kCGImagePropertyExifUserComment] ?? "-")")

    // A manual lens Nikon names only in its maker notes, and the GPS block a
    // Leica M writes without a fix.
    let manual = dir.appendingPathComponent("manual.jpg")
    try writePhoto(manual, width: 300, height: 200, properties: [
        kCGImagePropertyExifAuxDictionary: [kCGImagePropertyExifAuxLensModel: "90.0 mm f/2.8"],
        kCGImagePropertyGPSDictionary: [
            kCGImagePropertyGPSLatitude: 0, kCGImagePropertyGPSLatitudeRef: "N",
            kCGImagePropertyGPSLongitude: 0, kCGImagePropertyGPSLongitudeRef: "E",
            kCGImagePropertyGPSStatus: "V"],
    ])
    m.open(url: manual)
    _ = await settle(m)
    let print2 = dir.appendingPathComponent("manual print.jpg")
    await m.export(to: print2, format: .jpeg)
    let manualMeta = RawLoader.metadata(of: print2) ?? [:]
    check((manualMeta[kCGImagePropertyExifDictionary] as? [CFString: Any])?[kCGImagePropertyExifLensModel] as? String
          == "90.0 mm f/2.8", "a manual lens is named in the standard lens tag")
    check(manualMeta[kCGImagePropertyGPSDictionary] == nil, "a GPS block without a fix is left out, not placed at 0°, 0°")

    print("copy one image's settings and paste them onto another")
    check(!m.canPasteSettings, "nothing to paste before anything is copied")
    m.open(url: a)
    _ = await settle(m)
    var source = m.recipe
    source.filmStock = "fujifilm_pro_400h"
    source.printStock = "fujifilm_crystal_archive_typeii"
    source.brightness = 0.07
    source.autoExposure = false
    source.exposureEV = 0.6
    var sourceMask = LocalMask()
    sourceMask.shape = .oval
    sourceMask.points = [CGPoint(x: 0.3, y: 0.3), CGPoint(x: 0.4, y: 0.3), CGPoint(x: 0.3, y: 0.4)]
    source.masks = [sourceMask]
    m.recipe = source
    m.whiteBalance = .custom
    m.customTemperature = 3800
    _ = await settle(m)
    m.copySettings()
    m.open(url: b)
    _ = await settle(m)
    var own = LocalMask()
    own.shape = .oval
    own.points = [CGPoint(x: 0.6, y: 0.6), CGPoint(x: 0.7, y: 0.6), CGPoint(x: 0.6, y: 0.7)]
    var target = m.recipe
    target.masks = [own]
    m.recipe = target
    _ = await settle(m)
    m.pasteSettings()
    check(await settle(m) && m.fileURL == b && m.recipe.filmStock == "fujifilm_pro_400h"
              && m.recipe.printStock == "fujifilm_crystal_archive_typeii" && m.recipe.brightness == 0.07
              && !m.recipe.autoExposure && m.recipe.exposureEV == 0.6,
          "B takes A's film, paper, sliders and autos")
    check(m.whiteBalance == .custom && m.customTemperature == 3800, "and its white balance, 3800 K")
    check(m.recipe.masks.map(\.id) == [own.id], "but keeps its own mask, not A's")
    check(m.displayImage != nil && m.resolvedRecipe?.filmStock == "fujifilm_pro_400h", "and renders with them")

    print("crop, turn and level a print")
    m.open(url: a)
    _ = await settle(m)
    var auto = m.recipe
    auto.autoExposure = true
    auto.masks = []
    m.recipe = auto
    m.setCropAspect(.fiveFour)
    check(await settle(m) && size(m.displayImage) == "500x400", "5:4 on A's 3:2 frame is \(size(m.displayImage))")
    m.swapCropOrientation()
    check(await settle(m) && size(m.displayImage) == "320x400", "stood upright, \(size(m.displayImage))")
    m.turn(clockwise: true)
    check(await settle(m) && size(m.displayImage) == "400x320",
          "turned a quarter, the crop turns with the picture: \(size(m.displayImage))")
    let cropped = dir.appendingPathComponent("cropped.tif")
    await m.export(to: cropped, format: .tiff16)
    let croppedImage = CGImageSourceCreateWithURL(cropped as CFURL, nil).flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(croppedImage?.width == 400 && croppedImage?.height == 320, "and exports so: \(size(croppedImage))")

    // A brightens to the right, so a crop of its right side meters darker.
    m.isCropping = true
    check(await settle(m) && size(m.displayImage) == "400x600", "cropping shows the whole turned frame, \(size(m.displayImage))")
    let before = m.meteredExposureEV
    m.editGeometry { g, f in
        g.setAspect(.free, frame: f)
        g.setCrop(CGRect(x: 0, y: 400, width: 400, height: 200), frame: f)   // the frame's right side, turned
    }
    check(await settle(m) && m.meteredExposureEV == before, "the meters hold their reading while the crop is drawn")
    m.endCropping(keep: true)
    check(await settle(m) && size(m.displayImage) == "400x200" && (m.meteredExposureEV ?? 0) < (before ?? 0) - 0.1,
          String(format: "and read only the crop once it is done: %+.2f EV, from %+.2f",
                 m.meteredExposureEV ?? .nan, before ?? .nan))
    let kept = m.recipe.geometry
    m.isCropping = true
    m.setStraighten(20)
    m.endCropping(keep: false)
    check(await settle(m) && m.recipe.geometry == kept && size(m.displayImage) == "400x200",
          "Cancel goes back to the crop there was")

    var oval = LocalMask()
    oval.shape = .oval
    oval.points = m.framePoints([CGPoint(x: 0.5, y: 0.5), CGPoint(x: 0.72, y: 0.5), CGPoint(x: 0.5, y: 0.72)])
    check(abs(oval.points[0].x - 5.0 / 6) < 1e-9 && abs(oval.points[0].y - 0.5) < 1e-9,
          String(format: "a new mask starts in the middle of the print, on the frame at (%.3f, %.3f)",
                 oval.points[0].x, oval.points[0].y))

    m.copySettings()
    m.open(url: c)
    _ = await settle(m)
    m.pasteSettings()
    check(await settle(m) && m.recipe.frameGeometry == nil && size(m.displayImage) == "500x500",
          "pasted settings leave C uncropped, \(size(m.displayImage))")
    let d = dir.appendingPathComponent("D.tif")
    try writeImage(d, width: 640, height: 480, colour: (1.0, 1.0, 1.0))
    m.open(url: a)
    _ = await settle(m)
    m.open(url: d)
    check(await settle(m) && m.recipe.frameGeometry == nil && size(m.displayImage) == "640x480",
          "an image opened for the first time starts uncropped, \(size(m.displayImage))")
    m.open(url: a)
    check(await settle(m) && size(m.displayImage) == "400x200", "and going back to A, its crop is still there")

    print("save settings as a preset, and put it on an image in a later session")
    // The suite's own folder, and deletes that do not go to the Trash.
    var store = PresetStore(directory: dir.appendingPathComponent("Presets"))
    store.discard = { try FileManager.default.removeItem(at: $0) }
    let first = DocumentModel(presetStore: store, library: scratchLibrary())
    check(first.presets.isEmpty, "no presets to begin with")
    first.open(url: b)
    _ = await settle(first)
    var look = first.recipe
    look.filmStock = "kodak_ektar_100"
    look.printStock = "kodak_portra_endura"
    look.brightness = 0.05
    look.autoGrade = true
    var dodge = LocalMask()
    dodge.shape = .oval
    dodge.points = [CGPoint(x: 0.4, y: 0.4), CGPoint(x: 0.5, y: 0.4), CGPoint(x: 0.4, y: 0.5)]
    look.masks = [dodge]
    first.recipe = look
    first.whiteBalance = .custom
    first.customTemperature = 4200
    first.setCropAspect(.fourThree)
    _ = await settle(first)
    first.savePreset(named: "  Ektar, warm  ")
    let file = dir.appendingPathComponent("Presets/Ektar, warm.json")
    check(first.presets.map(\.name) == ["Ektar, warm"] && FileManager.default.fileExists(atPath: file.path),
          "saved under its name, as a file: \(first.presets.map(\.name))")
    check(first.presets.first.map { $0.recipe.masks.isEmpty && $0.recipe.frameGeometry == nil } == true,
          "without the mask or the crop")

    let later = DocumentModel(presetStore: store, library: scratchLibrary())
    check(later.presets.map(\.name) == ["Ektar, warm"], "a new session finds it")
    later.open(url: c)
    _ = await settle(later)
    var withBurn = later.recipe
    var burn = LocalMask()
    burn.shape = .oval
    burn.points = [CGPoint(x: 0.7, y: 0.7), CGPoint(x: 0.8, y: 0.7), CGPoint(x: 0.7, y: 0.8)]
    withBurn.masks = [burn]
    later.recipe = withBurn
    later.turn(clockwise: true)
    _ = await settle(later)
    later.applyPreset(later.presets[0])
    check(await settle(later) && later.recipe.filmStock == "kodak_ektar_100"
              && later.recipe.printStock == "kodak_portra_endura" && later.recipe.brightness == 0.05
              && later.recipe.autoGrade && later.whiteBalance == .custom && later.customTemperature == 4200,
          "C takes the preset's film, paper, sliders, autos and white balance")
    check(later.recipe.masks.map(\.id) == [burn.id] && later.recipe.geometry.quarterTurns == 1
              && later.resolvedRecipe?.filmStock == "kodak_ektar_100",
          "keeps its own mask and its turn, and renders with the preset")
    later.recipe.brightness = 0.1
    later.savePreset(named: "Ektar, warm")
    let files = (try? FileManager.default.contentsOfDirectory(atPath: dir.appendingPathComponent("Presets").path)) ?? []
    check(later.presets.count == 1 && later.presets[0].recipe.brightness == 0.1 && files.count == 1,
          "saving under the same name replaces it")
    later.deletePreset(later.presets[0])
    check(later.presets.isEmpty && !FileManager.default.fileExists(atPath: file.path), "and Delete takes it away")

    print("the preview size is kept between launches")
    // Preferences of the suite's own, not the app's.
    let suite = "flx-apptest-\(getpid())"
    let prefs = UserDefaults(suiteName: suite)!
    defer { prefs.removePersistentDomain(forName: suite) }
    let launched = DocumentModel(presetStore: store, defaults: prefs, library: scratchLibrary())
    check(launched.proxyMaxDimension == 2560, "2560 to begin with")
    let big = dir.appendingPathComponent("big.tif")
    try writeImage(big, width: 4600, height: 3000, colour: (1.0, 1.0, 1.0))
    launched.open(url: big)
    check(await settle(launched) && size(launched.displayImage) == "2560x1669", "so a large image previews at \(size(launched.displayImage))")
    launched.proxyMaxDimension = 4096
    check(await settle(launched) && size(launched.displayImage) == "4096x2671", "and at \(size(launched.displayImage)) once 4096 is chosen")
    let smaller = dir.appendingPathComponent("smaller.tif")
    try writeImage(smaller, width: 3000, height: 2000, colour: (1.0, 1.0, 1.0))
    launched.open(url: smaller)
    check(await settle(launched) && size(launched.displayImage) == "3000x2000",
          "a file smaller than that previews at its own size, \(size(launched.displayImage)), never enlarged")
    let relaunched = DocumentModel(presetStore: store, defaults: prefs, library: scratchLibrary())
    check(relaunched.proxyMaxDimension == 4096, "which is still the choice after a relaunch")
    prefs.set(5000, forKey: "previewSize")
    check(DocumentModel(presetStore: store, defaults: prefs, library: scratchLibrary()).proxyMaxDimension == 2560,
          "and a size the app does not offer goes back to 2560")
}

/// The 8-bit pixels of `image` in `window` (in its pixels, top row first),
/// drawn into an sRGB context.
func pixels(_ image: CGImage, window: CGRect) -> [UInt8] {
    let w = Int(window.width), h = Int(window.height)
    var buffer = [UInt8](repeating: 0, count: w * h * 4)
    let ctx = CGContext(data: &buffer, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4,
                        space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
    ctx.interpolationQuality = .none
    ctx.draw(image, in: CGRect(x: -window.minX, y: -(CGFloat(image.height) - window.maxY),
                               width: CGFloat(image.width), height: CGFloat(image.height)))
    return buffer
}

@MainActor
func loupe() async throws {
    print("the loupe shows the print at 100%, as the export has it")
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-apptest-loupe-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    // Larger than the preview, with fine texture and points of light, so the
    // loupe's part has grain, halation and couplers reaching across it.
    let w = 4600, h = 3000
    var px = [Float](repeating: 1, count: w * h * 4)
    var state: UInt32 = 99
    for y in 0..<h { for x in 0..<w {
        state = state &* 1664525 &+ 1013904223
        let n = Float(state >> 8) / 16777216
        let v = 0.03 + 0.4 * Float(x) / Float(w) + ((x / 37 + y / 53) % 2 == 0 ? 0.1 : 0) + 0.05 * n
        let o = (y * w + x) * 4
        px[o] = v * 1.1; px[o + 1] = v; px[o + 2] = v * 0.9
        if (x - 1400) * (x - 1400) + (y - 1800) * (y - 1800) < 64 { px[o] = 1; px[o + 1] = 1; px[o + 2] = 1 }
    }}
    let big = dir.appendingPathComponent("big.tif")
    try Exporter.write(linear: px, width: w, height: h, to: big, format: .tiff16, colorSpace: "sRGB")

    let m = DocumentModel(presetStore: PresetStore(directory: dir.appendingPathComponent("presets")),
                          defaults: UserDefaults(suiteName: "flx-apptest-loupe-\(getpid())")!,
                          library: scratchLibrary())
    m.open(url: big)
    let settled = await settle(m)
    check(settled && size(m.displayImage).hasPrefix("2560x"),
          "a picture larger than the preview (\(size(m.displayImage)) on screen)")
    m.setLoupeSize(width: 400, height: 300)
    m.loupeOn = true
    check(await waitUntil(timeout: 60) { !m.loupeBusy && m.loupeImage != nil } && size(m.loupeImage) == "400x300",
          "the loupe reads it at full size and shows a part of it (\(size(m.loupeImage)))")

    func compare(_ name: String, centre: CGPoint) async throws {
        m.moveLoupe(to: centre)
        _ = await settle(m)
        _ = await waitUntil(timeout: 30) { !m.loupeBusy }
        let out = dir.appendingPathComponent("export \(name).tif")
        await m.export(to: out, format: .tiff16)
        guard let shown = m.loupeImage,
              let file = CGImageSourceCreateWithURL(out as CFURL, nil).flatMap({ CGImageSourceCreateImageAtIndex($0, 0, nil) })
        else { check(false, "\(name): the loupe and the export both made a picture"); return }
        let ow = file.width, oh = file.height
        let x = min(max(Int((centre.x * CGFloat(ow) - 200).rounded()), 0), ow - 400)
        let y = min(max(Int((centre.y * CGFloat(oh) - 150).rounded()), 0), oh - 300)
        let a = pixels(shown, window: CGRect(x: 0, y: 0, width: 400, height: 300))
        let b = pixels(file, window: CGRect(x: x, y: y, width: 400, height: 300))
        var worst = 0, mean = 0.0
        for i in 0..<a.count where i % 4 != 3 {
            let d = abs(Int(a[i]) - Int(b[i]))
            worst = max(worst, d)
            mean += Double(d)
        }
        check(worst <= 1, String(format: "%@: the loupe's pixels are the export's there, to %d of 255 (mean %.3f)",
                                 name, worst, mean / Double(a.count * 3 / 4)))
    }
    try await compare("as it comes", centre: CGPoint(x: 0.31, y: 0.6))
    try await compare("at a corner", centre: CGPoint(x: 0.99, y: 0.02))
    var shaped = m.recipe
    var g = FrameGeometry()
    g.turn(clockwise: false)
    g.setStraighten(-1.8)
    shaped.geometry = g
    var curves = PrintCurves()
    curves.rgb = [CurvePoint(x: 0, y: 0.03), CurvePoint(x: 0.4, y: 0.33), CurvePoint(x: 0.75, y: 0.82), CurvePoint(x: 1, y: 1)]
    shaped.curves = curves
    m.recipe = shaped
    try await compare("turned, levelled and curved", centre: CGPoint(x: 0.45, y: 0.4))
    m.loupeOn = false
    check(m.loupeImage == nil && !m.loupeBusy, "put away, the loupe lets the picture at full size go")
}

/// The folder in the sidebar: what it lists, decoding ahead, flags, settings
/// kept between launches and beside the pictures, a read-only folder, a moved
/// folder, Paste Settings to Selected, Export Selected, and how many undo
/// histories are kept.
/// A folder lists its RAW files, which the film is made from, and not the
/// JPEGs and TIFFs beside them: a user's folder of NEFs with Photoshop TIFFs
/// beside them stuck at "decoding…" (2.0.0). The listing goes by file type, so
/// empty files stand in for the pictures.
func rawOnlyListing() throws {
    print("a folder lists its RAW files only")
    let dir = scratch.appendingPathComponent("mixed")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    for name in ["Z9Z_0486.NEF", "Z9Z_0486-Edit.tif", "R0000320.DNG", "export.jpg", "DSC00012.ARW", "scan.png",
                 "IMG_0001.CR3", "DSCF1234.RAF", "notes.txt"] {
        try Data().write(to: dir.appendingPathComponent(name))
    }
    let listed = FolderBrowser.listing(dir).map(\.name)
    check(listed == ["DSC00012.ARW", "DSCF1234.RAF", "IMG_0001.CR3", "R0000320.DNG", "Z9Z_0486.NEF"],
          "the NEF, DNG, ARW, CR3 and RAF, not the TIFF, JPEG or PNG: \(listed)")
}

/// A folder in the order its pictures were shot: the camera's date and time,
/// to the hundredth and in its time zone where it records them; a picture
/// with none by when its file was made. One setting for both sidebars, the
/// View menu's and theirs.
@MainActor
func folderOrder() async throws {
    print("a folder by the date its pictures were shot")
    let dir = scratch.appendingPathComponent("by date")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    func shot(_ name: String, _ original: String?, subseconds: String? = nil, offset: String? = nil) throws {
        var exif: [CFString: Any] = [:]
        if let original { exif[kCGImagePropertyExifDateTimeOriginal] = original }
        if let subseconds { exif[kCGImagePropertyExifSubsecTimeOriginal] = subseconds }
        if let offset { exif[kCGImagePropertyExifOffsetTimeOriginal] = offset }
        try writePhoto(dir.appendingPathComponent(name), width: 60, height: 40,
                       properties: [kCGImagePropertyExifDictionary: exif])
    }
    try shot("A.jpg", "2026:10:14 13:15:13", subseconds: "50")
    try shot("B.jpg", "2026:10:14 13:15:13", subseconds: "20")      // the same second, earlier in it
    try shot("C.jpg", "2026:10:14 12:00:00", offset: "+02:00")      // 10:00 UTC
    try shot("D.jpg", nil)                                           // none: when its file was made, today
    try shot("E.jpg", "2025:01:01 08:00:00")
    UserDefaults.standard.removeObject(forKey: FolderBrowser.Order.key)
    defer { UserDefaults.standard.removeObject(forKey: FolderBrowser.Order.key) }
    let browser = FolderBrowser(), clips = FolderBrowser(kind: .clips)
    browser.show(dir, items: FolderBrowser.listing(dir), records: [:])
    let byName = ["A.jpg", "B.jpg", "C.jpg", "D.jpg", "E.jpg"]
    check(browser.order == .name && browser.items.map(\.name) == byName,
          "by file name unless set otherwise: \(browser.items.map(\.name))")
    browser.setOrder(.dateShot)
    check(browser.items.map(\.name) == ["E.jpg", "C.jpg", "B.jpg", "A.jpg", "D.jpg"],
          "by date shot: to the hundredth, in its time zone, the one without a date by its file, last: \(browser.items.map(\.name))")
    check(await waitUntil { clips.order == .dateShot }, "the other mode's sidebar follows the setting")
    let again = FolderBrowser()
    again.show(dir, items: FolderBrowser.listing(dir), records: [:])
    check(again.items.map(\.name) == ["E.jpg", "C.jpg", "B.jpg", "A.jpg", "D.jpg"], "and a folder opened later opens in it")
    browser.setOrder(.name)
    check(browser.items.map(\.name) == byName, "back to file names")
    check(defaultsSetWhileMainWaits(),
          "a default set on another thread while the main one waits for it (Apple's RAW library, reading the first RAW) does not hang")

    var utc = Calendar(identifier: .gregorian)
    utc.timeZone = .gmt
    let expected = utc.date(from: DateComponents(year: 2026, month: 10, day: 14, hour: 11, minute: 15, second: 13))!
    let read = FolderBrowser.exifDate("2026:10:14 13:15:13", subseconds: "28", offset: "+02:00")
    check(read.map { abs($0.timeIntervalSince(expected) - 0.28) < 1e-6 } == true
          && FolderBrowser.exifDate("0000:00:00 00:00:00", subseconds: nil, offset: nil) == nil,
          "EXIF's date, hundredths and offset read as one time; a blank date as none")
}

/// Whether defaults registered on another thread are, while the main thread
/// waits for that thread, as `FolderBrowser.shotDates` has it wait. The
/// sidebars above are listening for changed defaults.
@MainActor
func defaultsSetWhileMainWaits() -> Bool {
    let done = DispatchSemaphore(value: 0)
    DispatchQueue.global().async {
        UserDefaults.standard.register(defaults: ["flxApptestRegistered": true])
        done.signal()
    }
    return done.wait(timeout: .now() + 5) == .success
}

@MainActor
func folders() async throws {
    let fm = FileManager.default
    let root = scratch.appendingPathComponent("folders")
    let dir = root.appendingPathComponent("Roll 1")
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    let names = ["A.tif", "B.tif", "C.tif", "D.tif", "E.tif"]
    let urls = names.map { dir.appendingPathComponent($0) }
    for (i, url) in urls.enumerated() {
        try writeImage(url, width: 360 + 20 * i, height: 240, colour: (1.0 + 0.05 * Float(i), 1.0, 0.9))
    }
    try Data("notes".utf8).write(to: dir.appendingPathComponent("notes.txt"))
    try Data("hidden".utf8).write(to: dir.appendingPathComponent(".hidden.tif"))
    let (a, b, c, d, e) = (urls[0], urls[1], urls[2], urls[3], urls[4])
    let suite = "flx-apptest-folders-\(getpid())"
    let defaults = UserDefaults(suiteName: suite)!
    defaults.removePersistentDomain(forName: suite)
    let libraryDir = scratch.appendingPathComponent("folders-library")
    func model() -> DocumentModel {
        let library = ImageLibrary(directory: libraryDir, defaults: defaults)
        library.saveDelay = .milliseconds(50)
        return DocumentModel(presetStore: PresetStore(directory: scratch.appendingPathComponent("folders-presets")),
                             defaults: defaults, library: library)
    }
    /// The model's changes on disk: recorded once settled, then written.
    func written(_ m: DocumentModel) async {
        try? await Task.sleep(for: .milliseconds(1000))
        m.library.save(wait: true)
        m.library.finishWriting()
    }
    func writeSidecar(_ record: ImageLibrary.Record, for url: URL) throws {
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .iso8601
        try encoder.encode(record).write(to: ImageLibrary.sidecar(for: url))
    }

    print("open a folder")
    let m = model()
    m.openFolder(dir)
    check(await settle(m) && m.browser.items.map(\.name) == names && m.fileURL == a && m.browser.selection == [a],
          "its pictures by name and nothing else, the first on screen: \(m.browser.items.map(\.name))")
    check(await waitUntil { m.prefetchedPictures.contains(b) },
          "the next picture is decoded ahead: \(m.prefetchedPictures.map(\.lastPathComponent).sorted())")
    m.showNeighbour(1)
    check(await settle(m) && m.fileURL == b && m.browser.current == b && m.browser.selection == [b], "⌘↓ steps to it")
    check(await waitUntil { m.prefetchedPictures.contains(a) && m.prefetchedPictures.contains(c) },
          "and its own neighbours either side are decoded ahead")
    // Nothing of a load shows for a picture decoded ahead: the toolbar's
    // buttons, the status line and the white balance's note stay as they are.
    var showedLoad = false
    m.showNeighbour(1)
    for _ in 0..<50 {
        showedLoad = showedLoad || m.isBusy || m.status.hasPrefix("Opening") || m.whiteBalanceSummary == "decoding…"
        try? await Task.sleep(for: .milliseconds(10))
    }
    check(m.fileURL == c && !showedLoad, "stepping to a picture decoded ahead never shows a load")
    m.showNeighbour(-1)
    check(await settle(m) && m.fileURL == b, "and back")
    // Decoding the pictures either side waits for a moving slider to pause,
    // but not for the picture's own first frame to be half a second old:
    // stepping on a second later found the next one not decoded yet (2.1.0).
    check(!m.holdsDecodesAhead, "a picture's first frame does not hold back decoding its neighbours")

    print("settings of its own, kept")
    m.recipe.shadows = 0.3
    check(await settle(m) && m.holdsDecodesAhead, "an edit's frame does, as a moving slider's do")
    await written(m)
    check(m.browser.edited == [b] && m.library.record(for: b)?.edits?.recipe.shadows == 0.3
              && m.library.record(for: a) == nil,
          "a picture changed keeps its settings, one only looked at none: \(m.browser.edited.map(\.lastPathComponent))")

    print("flags")
    m.browser.selection = [c, d]
    m.flagSelection(.reject)
    m.browser.selection = [e]
    m.flagSelection(.pick)
    check(m.browser.flags[c] == .reject && m.browser.flags[d] == .reject && m.browser.flags[e] == .pick,
          "X rejects and P picks what is selected")
    m.browser.filter = .withoutRejects
    check(m.browser.shown.map(\.name) == ["A.tif", "B.tif", "E.tif"], "No Rejects hides the rejects: \(m.browser.shown.map(\.name))")
    m.browser.filter = .picks
    check(m.browser.shown.map(\.name) == ["E.tif"], "Picks shows the picks")
    m.browser.filter = .all
    m.browser.selection = [d]
    m.flagSelection(nil)
    check(m.browser.flags[d] == nil, "U unflags")
    await written(m)

    print("kept between launches")
    let m2 = model()
    m2.openFolder(dir)
    check(await settle(m2) && m2.browser.edited == [b] && m2.browser.flags[c] == .reject
              && m2.browser.flags[e] == .pick && m2.browser.flags[d] == nil,
          "a new session finds the settings and the flags")
    m2.open(url: b)
    check(await settle(m2) && m2.recipe.shadows == 0.3, "B opens with its own settings")

    print("beside the pictures")
    check(!fm.fileExists(atPath: ImageLibrary.sidecar(for: b).path), "no sidecar while the setting is off")
    m2.browser.savesSidecars = true
    m2.library.finishWriting()
    let besideB = ImageLibrary.readSidecar(ImageLibrary.sidecar(for: b))
    check(besideB?.edits?.recipe.shadows == 0.3 && ImageLibrary.readSidecar(ImageLibrary.sidecar(for: c))?.flag == .reject,
          "turned on, each picture kept gets one: B's settings, C's reject")
    // Settings made elsewhere: a newer sidecar for D, an older one for B.
    let triX = DocumentModel.ImageEdits(recipe: Recipe().loadingFilm("kodak_tri_x_400"), whiteBalance: .filmReference,
                                        customTemperature: 5500, customTint: 0)
    try writeSidecar(.init(modified: Date().addingTimeInterval(60), flag: .pick, edits: triX), for: d)
    if var older = besideB {
        older.modified = Date().addingTimeInterval(-3600)
        older.edits?.recipe.shadows = -0.4
        try writeSidecar(older, for: b)
    }
    let m3 = model()
    m3.openFolder(dir)
    check(await settle(m3) && m3.browser.flags[d] == .pick && m3.browser.edited.contains(d),
          "a newer sidecar counts over the library: D picked, with settings")
    m3.open(url: d)
    check(await settle(m3) && m3.recipe.filmStock == "kodak_tri_x_400", "D opens on the film its sidecar gives")
    m3.open(url: b)
    check(await settle(m3) && m3.recipe.shadows == 0.3, "an older one does not: B keeps the library's settings")

    print("a folder that cannot be written")
    let locked = root.appendingPathComponent("Locked")
    try fm.createDirectory(at: locked, withIntermediateDirectories: true)
    let f = locked.appendingPathComponent("F.tif")
    try writeImage(f, width: 300, height: 200, colour: (1, 1, 1))
    try fm.setAttributes([.posixPermissions: 0o555], ofItemAtPath: locked.path)
    m3.openFolder(locked)
    _ = await settle(m3)
    m3.recipe.highlights = -0.2
    await written(m3)
    check(m3.fileURL == f && m3.library.record(for: f)?.edits?.recipe.highlights == -0.2
              && !fm.fileExists(atPath: ImageLibrary.sidecar(for: f).path),
          "with nowhere beside it to write, a picture's settings stay in the library")
    try fm.setAttributes([.posixPermissions: 0o755], ofItemAtPath: locked.path)

    print("a folder moved")
    let moved = root.appendingPathComponent("Roll 1 moved")
    try fm.moveItem(at: dir, to: moved)
    for file in try fm.contentsOfDirectory(at: moved, includingPropertiesForKeys: nil) where file.pathExtension == "flx" {
        try fm.removeItem(at: file)
    }
    let (movedA, movedB, movedC, movedD, movedE) = (moved.appendingPathComponent("A.tif"),
        moved.appendingPathComponent("B.tif"), moved.appendingPathComponent("C.tif"),
        moved.appendingPathComponent("D.tif"), moved.appendingPathComponent("E.tif"))
    let m4 = model()
    m4.openFolder(moved)
    check(await settle(m4) && m4.browser.edited.contains(movedB) && m4.browser.flags[movedC] == .reject
              && m4.browser.flags[movedD] == .pick,
          "the library finds it again by its pictures' names and sizes, without the sidecars")

    print("paste settings to the selection")
    m4.open(url: movedB)
    _ = await settle(m4)
    m4.recipe.grade = 95
    m4.copySettings()
    m4.browser.selection = [movedA, movedC, movedE]
    m4.pasteSettingsToSelected()
    await written(m4)
    check(m4.library.record(for: movedA)?.edits?.recipe.grade == 95
              && m4.library.record(for: movedE)?.edits?.recipe.grade == 95
              && m4.library.record(for: movedC)?.edits == nil,
          "each picture selected gets them, but the reject")
    m4.open(url: movedA)
    check(await settle(m4) && m4.recipe.grade == 95 && m4.history.undoName == "Paste Settings",
          "the paste a step of the picture's own history")
    m4.history.undo()
    check(m4.recipe.grade == m4.recipe.defaultGrade, "which ⌘Z takes off")

    print("export the selection")
    let g = moved.appendingPathComponent("G.tif")
    try writeImage(g, width: 320, height: 200, colour: (0.9, 1.0, 1.1))
    m4.openFolder(moved)
    _ = await settle(m4)
    m4.selectFilm("fujifilm_provia_100f")
    _ = await settle(m4)
    let out = scratch.appendingPathComponent("folders-out")
    try fm.createDirectory(at: out, withIntermediateDirectories: true)
    m4.browser.selection = [movedA, movedC, movedD, g]
    m4.exportSelected(to: out, format: .jpeg)
    check(m4.browser.batch?.total == 3, "three to print: the reject left out")
    check(await waitUntil(timeout: 60) { m4.browser.batch == nil }, "the batch finishes")
    let made = ((try? fm.contentsOfDirectory(atPath: out.path)) ?? []).sorted()
    check(made == ["A_FujifilmProvia100F.jpg", "D_KodakTri-X400.jpg", "G_FujifilmProvia100F.jpg"],
          "each with its own film, the one never opened with the look on screen: \(made)")
    let printed = CGImageSourceCreateWithURL(out.appendingPathComponent("G_FujifilmProvia100F.jpg") as CFURL, nil)
        .flatMap { CGImageSourceCreateImageAtIndex($0, 0, nil) }
    check(size(printed) == "320x200", "at full size: \(size(printed))")
    let outSmall = scratch.appendingPathComponent("folders-out-small")
    try fm.createDirectory(at: outSmall, withIntermediateDirectories: true)
    m4.exportSelected(to: outSmall, format: .jpeg, longEdge: 160)
    check(await waitUntil(timeout: 60) { m4.browser.batch == nil }, "a batch at a long edge finishes")
    // each the shape of its full-size print, with its long edge 160 px
    func image(_ url: URL) -> CGImage? {
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }
    var smallSizes: [String] = [], wanted: [String] = []
    var allLong = true
    for name in made {
        let full = image(out.appendingPathComponent(name))
        let want = Resampler.size(width: full?.width ?? 0, height: full?.height ?? 0, longEdge: 160)
        wanted.append("\(want.width)x\(want.height)")
        if want.width != 160 { allLong = false }
        smallSizes.append(size(image(outSmall.appendingPathComponent(name))))
    }
    check(!made.isEmpty && smallSizes == wanted && allLong, "each at the long edge, 160 px, in its own shape: \(smallSizes)")

    print("undo histories, the latest pictures'")
    let many = root.appendingPathComponent("Many")
    try fm.createDirectory(at: many, withIntermediateDirectories: true)
    for i in 0..<34 {
        try writeImage(many.appendingPathComponent(String(format: "P%02d.tif", i)), width: 48, height: 32, colour: (1, 1, 1))
    }
    let m5 = model()
    m5.openFolder(many)
    _ = await settle(m5)
    for _ in 0..<33 {
        m5.recipe.shadows += 0.01
        try? await Task.sleep(for: .milliseconds(30))
        m5.showNeighbour(1)
        _ = await settle(m5)
    }
    check(m5.historiesHeld <= DocumentModel.historiesKept && m5.historiesHeld >= DocumentModel.historiesKept - 1,
          "only the last \(DocumentModel.historiesKept) pictures visited keep their undo history: \(m5.historiesHeld)")
}

/// ⌘Z and ⇧⌘Z, through the model as the Edit menu drives it: one step per
/// gesture, a double-click reset joined to its clicks, named resets and
/// pastes, a history for each image, and a cancelled crop leaving none.
@MainActor
func undoRedo() async throws {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-undotest-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let suite = "flx-undotest-\(getpid())"
    let defaults = UserDefaults(suiteName: suite)!
    defer {
        try? FileManager.default.removeItem(at: dir)
        defaults.removePersistentDomain(forName: suite)
    }
    let a = dir.appendingPathComponent("A.tif"), b = dir.appendingPathComponent("B.tif")
    try writeImage(a, width: 600, height: 400, colour: (1.2, 1.0, 0.8))
    try writeImage(b, width: 300, height: 450, colour: (0.8, 1.0, 1.2))
    let m = DocumentModel(presetStore: PresetStore(directory: dir.appendingPathComponent("Presets")),
                          defaults: defaults, library: scratchLibrary())
    var mouseDown = false
    m.history.mouseIsDown = { mouseDown }
    m.history.joinInterval = 0.3
    func pause(_ ms: Int) async { try? await Task.sleep(for: .milliseconds(ms)) }
    /// After an action, until the app's run loop has closed its step, at most
    /// two seconds. A fixed 150 ms ran short on GitHub's runners, whose main
    /// actor took longer to get to it (1.5.0's CI).
    func stepClosed() async {
        await pause(20)
        var waited = 20
        while m.history.isStepOpen && waited < 2000 {
            await pause(10)
            waited += 10
        }
    }
    /// A slider dragged through `values`, from press to release, as the
    /// inspector's binding sets it.
    func drag(_ values: [Double], _ set: (inout Recipe, Double) -> Void) async {
        mouseDown = true
        for v in values {
            var r = m.recipe
            set(&r, v)
            m.recipe = r
            await pause(40)
        }
        mouseDown = false
        await stepClosed()
    }
    let names = { m.history.stacks.undo.map(\.name) }

    print("undo and redo")
    m.open(url: a)
    check(await settle(m) && m.history.undoName == nil && m.history.redoName == nil,
          "an image opens with nothing to undo or redo")

    mouseDown = true
    for ev in [0.3, 0.6, 0.9] {
        var r = m.recipe
        r.exposureEV = ev
        r.autoExposure = false
        m.recipe = r
        await pause(40)
    }
    check(m.history.undoName == nil, "while the slider is held, the step stays open")
    mouseDown = false
    await stepClosed()
    check(names() == ["Exposure"], "a slider dragged from press to release is one step: \(names())")
    m.history.undo()
    check(m.recipe.exposureEV == 0 && m.recipe.autoExposure && m.history.undoName == nil
              && m.history.redoName == "Exposure",
          "⌘Z puts it back where it was before the drag, its auto on again")
    check(await settle(m) && m.resolvedRecipe?.autoExposure == true, "and the print follows")
    m.history.redo()
    check(m.recipe.exposureEV == 0.9 && !m.recipe.autoExposure && m.history.undoName == "Exposure"
              && m.history.redoName == nil, "⇧⌘Z does it again")

    m.recipe.grainEnabled = false
    await stepClosed()
    m.recipe.halationEnabled = false
    await stepClosed()
    check(names() == ["Exposure", "Grain", "Halation"], "each click is a step of its own: \(names())")

    // A double-click on a slider: the slider takes both clicks as moves, and
    // the reset follows the second.
    await drag([0.2]) { $0.brightness = $1 }
    await drag([0.25]) { $0.brightness = $1 }
    m.recipe.brightness = 0
    await stepClosed()
    check(names() == ["Exposure", "Grain", "Halation"],
          "a double-click that resets a slider already at its default leaves nothing to undo")
    await drag([0.3, 0.4]) { $0.brightness = $1 }
    try? await Task.sleep(for: .milliseconds(400))
    await drag([0.2]) { $0.brightness = $1 }
    await drag([0.25]) { $0.brightness = $1 }
    m.recipe.brightness = 0
    await stepClosed()
    check(names() == ["Exposure", "Grain", "Halation", "Brightness", "Brightness"]
              && m.history.stacks.undo.last?.before.recipe.brightness == 0.4,
          "a double-click reset is one step with its clicks: \(names())")
    m.history.undo()
    check(m.recipe.brightness == 0.4, "so ⌘Z takes the slider back to where it was before both clicks")
    m.history.redo()

    m.turn(clockwise: true)
    m.history.finish()
    m.turn(clockwise: true)
    await stepClosed()
    check(names().suffix(2) == ["Turn", "Turn"], "two quick turns by key are two steps: \(names().suffix(2))")
    m.history.undo()
    check(m.recipe.geometry.quarterTurns == 1, "so ⌘Z undoes one of them")
    m.history.undo()
    m.resetTone()
    check(m.history.undoName == "Brightness", "a reset that changes nothing leaves nothing to undo")
    m.recipe.highlights = -0.2
    await stepClosed()
    m.resetTone()
    check(m.history.undoName == "Reset Tone" && m.recipe.highlights == 0 && !m.recipe.grainEnabled,
          "a reset is a step of its own, called by its name")
    m.resetExposure()
    check(names().suffix(2) == ["Reset Tone", "Reset Exposure"] && m.recipe.autoExposure,
          "Reset Exposure is one step though it sets four things")
    m.history.undo()
    check(m.recipe.exposureEV == 0.9 && !m.recipe.autoExposure, "and one ⌘Z undoes all four")

    m.whiteBalance = .custom
    await stepClosed()
    await pause(400)
    mouseDown = true
    m.customTemperature = 4500
    await pause(40)
    m.customTemperature = 4000
    mouseDown = false
    await stepClosed()
    check(names().suffix(2) == ["White Balance", "White Balance"],
          "choosing a white balance and dragging its temperature are two steps")
    _ = await settle(m)
    m.history.undo()
    m.history.undo()
    check(m.whiteBalance == .filmReference && m.customTemperature == 5500,
          "undone, the white balance is the film's again")
    check(await settle(m) && m.whiteBalanceSummary.hasPrefix("D55") && m.displayImage != nil,
          "and the picture is decoded for it again: \(m.whiteBalanceSummary)")
    check(m.history.redoName == "White Balance", "with both to redo")
    m.recipe.snap = 0.1
    await stepClosed()
    check(m.history.redoName == nil && m.history.undoName == "Midtone Contrast",
          "a new change after undoing leaves nothing to redo: \(m.history.undoName ?? "-")")

    var mask = LocalMask()
    mask.shape = .oval
    mask.points = [CGPoint(x: 0.5, y: 0.5), CGPoint(x: 0.7, y: 0.5), CGPoint(x: 0.5, y: 0.7)]
    m.recipe.masks.append(mask)
    await stepClosed()
    mouseDown = true
    for dx in [0.01, 0.02, 0.05] {
        m.recipe.masks[0].points[1].x = 0.7 + dx
        await pause(40)
    }
    mouseDown = false
    await stepClosed()
    m.recipe.masks.removeAll()
    await stepClosed()
    check(names().suffix(3) == ["Add Mask", "Mask", "Delete Mask"], "masks: \(names().suffix(3))")
    var oval = ExposureGradient()
    oval.shape = .oval
    oval.points = [CGPoint(x: 0.5, y: 0.5), CGPoint(x: 0.7, y: 0.5), CGPoint(x: 0.5, y: 0.7)]
    m.recipe.gradients.append(oval)
    await stepClosed()
    m.recipe.gradients[0].isInverted = true
    await stepClosed()
    m.recipe.gradients.append(ExposureGradient())
    await stepClosed()
    let gradientSteps = names().suffix(3)
    m.history.undo()
    m.history.undo()
    m.history.undo()
    check(gradientSteps == ["Add Oval", "Oval", "Add Gradient"] && m.recipe.gradients.isEmpty,
          "an oval and a gradient: \(gradientSteps), undone to none")
    // An instant print's processing temperature is a step of its own, and a
    // new picture keeps it, as it keeps the film.
    let filmBefore = m.recipe.filmStock
    m.selectFilm("polaroid_polapan_pro_100")
    await stepClosed()
    m.recipe.processingTemperature = 35
    await stepClosed()
    let processingStep = m.history.undoName
    let carried = m.recipe.carryingLook().processingTemperature
    m.history.undo()
    m.history.undo()
    check(processingStep == "Processing Temperature" && carried == 35 && m.recipe.processingTemperature == nil
              && m.recipe.filmStock == filmBefore,
          "a processing temperature is its own step (\(processingStep ?? "-")), carried to a new picture, undone")
    m.history.undo()
    check(m.recipe.masks.first?.points[1].x == 0.7 + 0.05, "undoing the delete brings the mask back as it was")
    m.history.undo()
    check(m.recipe.masks.first?.points[1].x == 0.7, "undoing the drag puts its point back")
    m.history.undo()
    check(m.recipe.masks.isEmpty, "and undoing the add takes it away")
    m.history.redo()
    m.history.redo()
    m.history.redo()

    mouseDown = true
    m.recipe.toe = 0.2
    m.history.undo()
    mouseDown = false
    check(m.recipe.toe == 0 && m.history.redoName == "Blacks", "⌘Z during a drag undoes the drag so far")
    m.history.redo()

    defaults.set(Vocabulary.darkroom.rawValue, forKey: "vocabulary")
    m.recipe.density = 0.1
    await stepClosed()
    check(m.history.undoName == "Density", "the Edit menu uses the darkroom names when the controls do")
    defaults.set(Vocabulary.photographic.rawValue, forKey: "vocabulary")
    m.recipe.density = 0.2
    await pause(400)
    m.recipe.density = 0.3
    await stepClosed()
    check(m.history.undoName == "Print Exposure", "and the photographic ones otherwise")

    print("undo with several images")
    let aSteps = names()
    m.open(url: b)
    check(await settle(m) && m.fileURL == b && m.history.undoName == nil, "B starts with nothing to undo")
    m.recipe.shadows = 0.3
    await stepClosed()
    m.open(url: a)
    check(await settle(m) && names() == aSteps, "A keeps its own history: \(names().count) steps")
    m.history.undo()
    check(m.recipe.density == 0.2, "and ⌘Z on A undoes A's last change")
    m.history.redo()
    m.copySettings()
    m.open(url: b)
    check(await settle(m) && names() == ["Shadows"], "B keeps its own: \(names())")
    m.pasteSettings()
    check(await settle(m) && m.history.undoName == "Paste Settings" && m.recipe.density == 0.3,
          "a paste is one step, Paste Settings")
    m.history.undo()
    check(await settle(m) && m.recipe.density == 0 && m.recipe.shadows == 0.3 && m.recipe.autoExposure
              && m.whiteBalance == .filmReference,
          "and undoing it gives B its own settings back")

    print("undo while cropping")
    m.open(url: a)
    _ = await settle(m)
    m.recipe.glareEnabled = false
    await stepClosed()
    m.history.undo()
    let last = m.history.undoName, redo = m.history.redoName
    m.isCropping = true
    m.setStraighten(2)
    await stepClosed()
    m.editGeometry { g, f in g.setCrop(CGRect(x: 100, y: 50, width: 300, height: 200), frame: f) }
    await stepClosed()
    check(names().suffix(2) == ["Straighten", "Crop"], "each change to the crop is a step: \(names().suffix(2))")
    m.history.undo()
    check(m.recipe.geometry.straighten == 2 && m.recipe.geometry.crop == nil && m.isCropping,
          "⌘Z while cropping undoes the last change to the crop")
    m.history.redo()
    m.endCropping(keep: false)
    check(m.recipe.geometry == .identity && m.history.undoName == last && m.history.redoName == redo,
          "a cancelled crop leaves no steps behind: \(last ?? "-") to undo and \(redo ?? "-") to redo, as before")
    m.isCropping = true
    m.setStraighten(1.5)
    await stepClosed()
    m.recipe.shadows = 0.2
    await stepClosed()
    m.endCropping(keep: false)
    check(m.recipe.geometry == .identity && m.recipe.shadows == 0.2 && m.history.undoName == "Cancel Crop",
          "with another change made meanwhile, going back is a step of its own")
    m.history.undo()
    check(m.recipe.geometry.straighten == 1.5, "which ⌘Z undoes")
    m.history.undo()
    m.history.undo()
    m.isCropping = true
    m.setStraighten(-1)
    await stepClosed()
    m.endCropping(keep: true)
    check(m.history.undoName == "Straighten", "Done keeps the crop's steps")
    m.history.undo()
    check(await settle(m) && m.recipe.geometry == .identity && size(m.displayImage) == "600x400",
          "and ⌘Z afterwards undoes them: \(size(m.displayImage))")
}

/// Settings, Films: the films the Film menu leaves out, in Stills and
/// Motion. The one in use stays listed; a film the app gains later shows.
@MainActor
func filmMenu() {
    print("the film menu leaves out the films Settings hides")
    let all = PackLibrary.shared.filmStocks
    check(FilmMenu.shown(all, hidden: "", inUse: "kodak_portra_400").count == all.count,
          "nothing hidden: all \(all.count) films listed")
    let hidden = FilmMenu.stored(["kodak_vision3_500t", "agfa_apx_25", "fujifilm_neopan_1600"])
    check(hidden == "agfa_apx_25,fujifilm_neopan_1600,kodak_vision3_500t" && FilmMenu.hidden(hidden).count == 3,
          "the setting keeps the hidden films' names: \(hidden)")
    let shown = FilmMenu.shown(all, hidden: hidden, inUse: "kodak_portra_400").map(\.stock)
    check(shown.count == all.count - 3 && !shown.contains("agfa_apx_25") && !shown.contains("kodak_vision3_500t"),
          "three hidden: \(shown.count) of \(all.count) listed")
    check(shown == all.map(\.stock).filter { !FilmMenu.hidden(hidden).contains($0) },
          "the rest keep the menu's order")
    let inUse = FilmMenu.shown(all, hidden: hidden, inUse: "agfa_apx_25").map(\.stock)
    check(inUse.contains("agfa_apx_25") && inUse.count == all.count - 2,
          "a hidden film in use stays listed")
    let groups = PackIndexEntry.groups(FilmMenu.shown(all, hidden: hidden, inUse: "kodak_portra_400"), films: true)
    let motion = groups.first { $0.title == "Motion picture" }?.entries.map(\.stock) ?? []
    check(!motion.contains("kodak_vision3_500t") && motion.contains("kodak_vision3_250d"),
          "the menu's groups list what is left: \(motion.count) motion picture films")
    for stock in ["agfa_apx_100", "agfa_apx_400", "fujifilm_neopan_100_acros_ii"] {
        check(all.contains { $0.stock == stock && $0.isMonochrome }, "\(stock) is a black-and-white film in the menu")
    }
}

/// What a picture with no settings of its own opens with (Settings, General):
/// the look of the picture before, or the default film and paper; the first
/// one after launch the defaults either way, and one with settings of its own
/// those.
@MainActor
func newPictures() async throws {
    print("new pictures: the look before, or the default film and paper")
    let dir = scratch.appendingPathComponent("new-pictures")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let urls = (0..<6).map { dir.appendingPathComponent("P\($0).tif") }
    for url in urls { try writeImage(url, width: 300, height: 200, colour: (1, 1, 1)) }
    let suite = "flx-apptest-new-pictures-\(getpid())"
    let prefs = UserDefaults(suiteName: suite)!
    prefs.removePersistentDomain(forName: suite)
    defer { prefs.removePersistentDomain(forName: suite) }
    func model() -> DocumentModel {
        let library = ImageLibrary(directory: dir.appendingPathComponent("library"), defaults: prefs)
        library.saveDelay = .milliseconds(50)
        return DocumentModel(presetStore: PresetStore(directory: dir.appendingPathComponent("presets")),
                             defaults: prefs, library: library)
    }

    let before = model()
    before.open(url: urls[0])
    _ = await settle(before)
    check(before.recipe.filmStock == "kodak_portra_400" && before.recipe.printStock == "kodak_portra_endura",
          "with nothing set, the first picture opens on Portra 400 and its paper, as before")
    before.selectFilm("kodak_gold_200")
    before.recipe.brightness = 0.2
    _ = await settle(before)
    before.open(url: urls[1])
    _ = await settle(before)
    check(before.recipe.filmStock == "kodak_gold_200" && before.recipe.brightness == 0,
          "the next one, the look of the one before, its tone fresh")
    try? await Task.sleep(for: .milliseconds(1000))
    before.library.save(wait: true)
    before.library.finishWriting()

    prefs.set("kodak_tri_x_400", forKey: NewPictures.filmKey)
    prefs.set("ilford_multigrade_rc_deluxe", forKey: NewPictures.paperKey)
    let launched = model()
    launched.open(url: urls[2])
    _ = await settle(launched)
    check(launched.recipe.filmStock == "kodak_tri_x_400" && launched.recipe.printStock == "ilford_multigrade_rc_deluxe",
          "with a default film and paper set, the first picture after launch opens with them")
    launched.selectFilm("kodak_portra_400")
    launched.recipe.filmFormat = .thirtyFiveMM
    _ = await settle(launched)
    launched.open(url: urls[3])
    _ = await settle(launched)
    check(launched.recipe.filmStock == "kodak_portra_400" && launched.recipe.filmFormat == .thirtyFiveMM,
          "the next one, the look of the one before, as before")
    prefs.set(NewPictures.defaultStocks.rawValue, forKey: NewPictures.key)
    launched.open(url: urls[4])
    _ = await settle(launched)
    check(launched.recipe.filmStock == "kodak_tri_x_400" && launched.recipe.printStock == "ilford_multigrade_rc_deluxe"
          && launched.recipe.filmFormat == Recipe().filmFormat,
          "set to the defaults, the next one opens with the default film and paper, the rest at its default")
    launched.open(url: urls[0])
    _ = await settle(launched)
    check(launched.recipe.filmStock == "kodak_gold_200" && launched.recipe.brightness == 0.2,
          "a picture with settings of its own opens with them (\(launched.recipe.filmStock))")
    prefs.set("fujifilm_provia_100f", forKey: NewPictures.filmKey)
    prefs.removeObject(forKey: NewPictures.paperKey)
    launched.open(url: urls[5])
    _ = await settle(launched)
    check(launched.recipe.filmStock == "fujifilm_provia_100f" && launched.recipe.scanFilm == nil
          && (try? PackLibrary.shared.pack("fujifilm_provia_100f"))?.isViewedDirectly(scanFilm: launched.recipe.scanFilm) == true,
          "a default slide opens on the light table")
    prefs.set("not_a_film", forKey: NewPictures.filmKey)
    check(NewPictures.starting(prefs).filmStock == "kodak_portra_400",
          "a default film no longer in the app falls back to Portra 400")
}

/// Where Export and Export Selected first offer to save (ExportDestination):
/// the picture's folder, a duplicate's its file's, the folder on show for
/// Export Selected; or a folder of one's own, while it is there.
@MainActor
func exportFolders() async throws {
    print("export folders: the picture's, or one's own")
    let fm = FileManager.default
    let dir = scratch.appendingPathComponent("export-folders/Roll")
    let own = scratch.appendingPathComponent("export-folders/Exports")
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    try fm.createDirectory(at: own, withIntermediateDirectories: true)
    let urls = ["A.tif", "B.tif"].map { dir.appendingPathComponent($0) }
    for url in urls { try writeImage(url, width: 300, height: 200, colour: (1, 0.9, 0.8)) }
    let suite = "flx-apptest-export-folders-\(getpid())"
    let prefs = UserDefaults(suiteName: suite)!
    prefs.removePersistentDomain(forName: suite)
    defer { prefs.removePersistentDomain(forName: suite) }
    let library = ImageLibrary(directory: dir.deletingLastPathComponent().appendingPathComponent("library"), defaults: prefs)
    library.saveDelay = .milliseconds(50)
    let m = DocumentModel(presetStore: PresetStore(directory: dir.deletingLastPathComponent().appendingPathComponent("presets")),
                          defaults: prefs, library: library)
    func path(_ url: URL?) -> String? { url?.resolvingSymlinksInPath().path }
    m.openFolder(dir)
    _ = await settle(m)

    m.askToExport()
    check(m.showsExportPanel && path(m.exportPanelFolder) == path(dir) && path(m.exportSelectedFolder) == path(dir),
          "as before, Export and Export Selected open in the picture's folder: \(m.exportPanelFolder?.path ?? "none")")
    m.showsExportPanel = false
    m.duplicate()
    _ = await settle(m)
    m.askToExport()
    check(m.fileURL?.isDuplicate == true && path(m.exportPanelFolder) == path(dir),
          "a duplicate's in its file's folder: \(m.fileURL?.itemName ?? "none")")
    m.showsExportPanel = false

    prefs.set(ExportDestination.ownFolder.rawValue, forKey: ExportDestination.key)
    m.askToExport()
    let noneYet = path(m.exportPanelFolder) == path(dir)
    m.showsExportPanel = false
    prefs.set(own.path, forKey: ExportDestination.folderKey)
    m.askToExport()
    check(noneYet && path(m.exportPanelFolder) == path(own) && path(m.exportSelectedFolder) == path(own),
          "with a folder of one's own set, both open there; chosen with none set, still the picture's")
    m.showsExportPanel = false
    try fm.removeItem(at: own)
    m.askToExport()
    check(path(m.exportPanelFolder) == path(dir) && path(m.exportSelectedFolder) == path(dir),
          "a folder of one's own that is not there gives way to the picture's")
    m.showsExportPanel = false
    m.library.save(wait: true)
    m.library.finishWriting()
}

/// Duplicates (Duplicates.swift): a second edit of a picture, listed right
/// after it, with settings, a flag and an undo history of its own and no
/// second file; kept in the library and in a sidecar of its own; its export
/// named apart; deleted, it stays deleted.
@MainActor
func duplicates() async throws {
    print("duplicates")
    let fm = FileManager.default
    let dir = scratch.appendingPathComponent("duplicates/Roll")
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    let files = ["A.tif", "B.tif"].map { dir.appendingPathComponent($0) }
    for (i, url) in files.enumerated() {
        try writeImage(url, width: 360 + 20 * i, height: 240, colour: (1.0, 1.0 - 0.05 * Float(i), 0.9))
    }
    let a = FolderBrowser.canonical(files[0]), b = FolderBrowser.canonical(files[1])
    let a2 = a.duplicate(2), a3 = a.duplicate(3)
    let suite = "flx-apptest-duplicates-\(getpid())"
    let defaults = UserDefaults(suiteName: suite)!
    defaults.removePersistentDomain(forName: suite)
    defaults.set(true, forKey: ImageLibrary.sidecarsKey)
    func model(_ library: String) -> DocumentModel {
        let kept = ImageLibrary(directory: scratch.appendingPathComponent(library), defaults: defaults)
        kept.saveDelay = .milliseconds(50)
        return DocumentModel(presetStore: PresetStore(directory: scratch.appendingPathComponent("duplicates-presets")),
                             defaults: defaults, library: kept)
    }
    func written(_ m: DocumentModel) async {
        try? await Task.sleep(for: .milliseconds(1000))
        m.library.save(wait: true)
        m.library.finishWriting()
    }
    func names(_ m: DocumentModel) -> [String] { m.browser.items.map(\.name) }

    check(a2.itemFile == a && a2.itemName == "A.tif 2" && a2.recordName == "A.tif#2" && a2.exportStem == "A-2"
          && FolderBrowser.canonical(a2) == a2 && Duplicates.item(named: "A.tif#2", in: dir.standardizedFileURL) == a2
          && ImageLibrary.sidecar(for: a2).lastPathComponent == "A.tif.2.flx" && !a.isDuplicate,
          "a duplicate is its file's URL with its number: named A.tif 2, kept as A.tif#2 and in A.tif.2.flx, exported as A-2")

    let m = model("duplicates-library")
    m.openFolder(dir)
    _ = await settle(m)
    m.recipe.exposureEV = 0.5
    _ = await settle(m)
    m.flagSelection(.pick)
    m.duplicate()
    check(await settle(m) && m.fileURL == a2 && names(m) == ["A.tif", "A.tif 2", "B.tif"] && m.recipe.exposureEV == 0.5
          && m.browser.flags[a2] == .pick && m.browser.selection == [a2] && m.history.undoName == nil,
          "Duplicate lists A.tif 2 after A.tif with its settings and flag, and opens it: \(names(m))")
    m.recipe.exposureEV = -0.5
    _ = await settle(m)
    m.flagSelection(nil)
    await written(m)
    check(m.library.record(for: a2)?.edits?.recipe.exposureEV == -0.5 && m.library.record(for: a)?.edits?.recipe.exposureEV == 0.5
          && m.browser.flags[a] == .pick && m.browser.flags[a2] == nil,
          "the duplicate keeps settings and a flag of its own, the file its own")
    let sidecarA = ImageLibrary.readSidecar(dir.appendingPathComponent("A.tif.flx"))
    let sidecarA2 = ImageLibrary.readSidecar(dir.appendingPathComponent("A.tif.2.flx"))
    check(sidecarA?.edits?.recipe.exposureEV == 0.5 && sidecarA2?.edits?.recipe.exposureEV == -0.5,
          "its settings in A.tif.2.flx beside A.tif.flx, which stays the file's")
    m.open(url: a)
    check(await settle(m) && m.fileURL == a && m.recipe.exposureEV == 0.5, "the file opens with its own settings")
    m.showNeighbour(1)
    check(await settle(m) && m.fileURL == a2 && m.recipe.exposureEV == -0.5 && m.history.undoName != nil,
          "Next in Folder steps to the duplicate, its own history with it")
    m.history.undo()
    check(await settle(m) && m.recipe.exposureEV == 0.5, "its undo takes back its own step")
    m.recipe.exposureEV = -0.5
    _ = await settle(m)
    m.duplicate()
    check(await settle(m) && m.fileURL == a3 && names(m) == ["A.tif", "A.tif 2", "A.tif 3", "B.tif"]
          && m.recipe.exposureEV == -0.5,
          "a duplicate of a duplicate is A.tif 3, after it: \(names(m))")

    let out = scratch.appendingPathComponent("duplicates-prints")
    try fm.createDirectory(at: out, withIntermediateDirectories: true)
    m.browser.selection = [a, a2, a3]
    m.exportSelected(to: out, format: .jpeg, longEdge: 160)
    check(await waitUntil(timeout: 60) { m.browser.batch == nil }, "a batch of the file and its duplicates finishes")
    let made = ((try? fm.contentsOfDirectory(atPath: out.path)) ?? []).sorted()
    check(made.count == 3 && made.filter { $0.hasPrefix("A_") }.count == 1 && made.filter { $0.hasPrefix("A-2_") }.count == 1
          && made.filter { $0.hasPrefix("A-3_") }.count == 1,
          "each printed apart, the duplicates' names numbered: \(made)")
    await written(m)

    let again = model("duplicates-library")
    again.openFolder(dir)
    _ = await settle(again)
    check(names(again) == ["A.tif", "A.tif 2", "A.tif 3", "B.tif"]
          && again.library.record(for: a3)?.edits?.recipe.exposureEV == -0.5,
          "kept in the library: the next launch lists them again")
    let fromSidecars = model("duplicates-library-elsewhere")
    fromSidecars.openFolder(dir)
    _ = await settle(fromSidecars)
    check(names(fromSidecars) == ["A.tif", "A.tif 2", "A.tif 3", "B.tif"]
          && fromSidecars.library.record(for: a2)?.edits?.recipe.exposureEV == -0.5,
          "and found from their sidecars alone, as on another Mac: \(names(fromSidecars))")

    m.deleteDuplicates([a2, b])
    await written(m)
    check(names(m) == ["A.tif", "A.tif 3", "B.tif"] && m.library.record(for: a2)?.removed == true
          && ImageLibrary.readSidecar(dir.appendingPathComponent("A.tif.2.flx"))?.removed == true
          && fm.fileExists(atPath: a.path) && fm.fileExists(atPath: b.path) && m.library.record(for: a)?.edits != nil,
          "Delete Duplicate takes A.tif 2 alone, never a file: \(names(m))")
    let afterDelete = model("duplicates-library-elsewhere-2")
    afterDelete.openFolder(dir)
    _ = await settle(afterDelete)
    check(names(afterDelete) == ["A.tif", "A.tif 3", "B.tif"] && m.library.nextDuplicateNumber(of: a) == 4,
          "deleted, it stays deleted, and its number is not taken again: \(names(afterDelete))")
    m.open(url: a3)
    _ = await settle(m)
    m.deleteDuplicates([a3])
    check(await settle(m) && m.fileURL == a && names(m) == ["A.tif", "B.tif"] && m.recipe.exposureEV == 0.5,
          "a duplicate on screen deleted gives way to its file")
    defaults.removePersistentDomain(forName: suite)
}

/// The grid's pictures (FolderGrid): a store of their own at 768 px, its
/// prints kept apart from the sidebar's; an edited picture shows the
/// sidebar's print at once while its own is made; all let go when the grid
/// closes, the sidebar's staying.
@MainActor
func gridPictures() async throws {
    print("the grid's pictures")
    let fm = FileManager.default
    let dir = scratch.appendingPathComponent("grid/Roll")
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    let files = ["A.tif", "B.tif"].map { dir.appendingPathComponent($0) }
    for (i, url) in files.enumerated() {
        try writeImage(url, width: 1200, height: 800, colour: (1.0, 0.9 + 0.05 * Float(i), 0.8))
    }
    let suite = "flx-apptest-grid-\(getpid())"
    let defaults = UserDefaults(suiteName: suite)!
    defaults.removePersistentDomain(forName: suite)
    let library = ImageLibrary(directory: scratch.appendingPathComponent("grid-library"), defaults: defaults)
    library.saveDelay = .milliseconds(50)
    let m = DocumentModel(presetStore: PresetStore(directory: scratch.appendingPathComponent("grid-presets")),
                          defaults: defaults, library: library)
    m.openFolder(dir)
    _ = await settle(m)
    m.recipe.exposureEV = 0.4
    _ = await settle(m)
    try? await Task.sleep(for: .milliseconds(1000))
    let a = FolderBrowser.canonical(files[0]), b = FolderBrowser.canonical(files[1])
    let browser = m.browser
    check(browser.edited.contains(a) && browser.gridThumbnails.side == 768 && browser.thumbnails.side == 256,
          "the grid's store makes 768 px pictures, the sidebar's 256")
    browser.requestThumbnail(a)
    check(await waitUntil(timeout: 60) { browser.thumbnails.images[a] != nil }, "the sidebar's print of the edited picture")
    let small = browser.thumbnails.images[a]?.width ?? 0
    browser.requestGridThumbnail(a)
    check(browser.gridThumbnails.images[a]?.width == small && small > 0 && small <= 256,
          "the grid shows it at once, \(small) px, while its own is made")
    check(await waitUntil(timeout: 90) { (browser.gridThumbnails.images[a]?.width ?? 0) > 256 },
          "then its own print, \(browser.gridThumbnails.images[a]?.width ?? 0) px")
    browser.requestGridThumbnail(b)
    check(await waitUntil(timeout: 30) { browser.gridThumbnails.images[b]?.width == 768 },
          "a picture with no settings of its own: the file's own picture at 768 px")
    let edits = DocumentModel.ImageEdits(recipe: m.recipe, whiteBalance: m.whiteBalance,
                                         customTemperature: m.customTemperature, customTint: m.customTint)
    check(ThumbnailStore.printKey(a, edits: edits, side: 768) != ThumbnailStore.printKey(a, edits: edits)
              && ThumbnailStore.printKey(a, edits: edits, side: 768).split(separator: "/").first
              != ThumbnailStore.printKey(a, edits: edits).split(separator: "/").first,
          "its prints cached apart from the sidebar's, so neither clears the other's")
    browser.closeGrid()
    check(browser.gridThumbnails.images.isEmpty && browser.thumbnails.images[a] != nil,
          "closing the grid lets its pictures go; the sidebar's stay")
    defaults.removePersistentDomain(forName: suite)
}

/// A picture's print across an update: the print made before, by another
/// version or with other settings, stands in until the new one is made; and
/// a print waits while the picture being edited opens, renders or changes.
@MainActor func printsKept() async throws {
    print("prints kept across updates, and made after the picture being edited")
    check(ThumbnailStore.renderFingerprint == Exporter.Provenance.software,
          "without the app's bundle, prints are keyed on the version (the app's on build.sh's render fingerprint)")
    let fm = FileManager.default
    let dir = scratch.appendingPathComponent("kept/Roll")
    try fm.createDirectory(at: dir, withIntermediateDirectories: true)
    let file = dir.appendingPathComponent("A.tif")
    try writeImage(file, width: 1200, height: 800, colour: (0.9, 0.8, 0.7))
    let url = FolderBrowser.canonical(file)
    var recipe = Recipe()
    recipe.filmStock = "kodak_portra_400"
    var before = DocumentModel.ImageEdits(recipe: recipe, whiteBalance: .filmReference, customTemperature: 5500, customTint: 0)
    before.recipe.exposureEV = -1
    var after = before
    after.recipe.exposureEV = 1
    // the print an earlier version made, black as no print of this picture is,
    // cached under its own key
    let earlier = CGContext(data: nil, width: 256, height: 171, bitsPerComponent: 8, bytesPerRow: 0,
                            space: CGColorSpace(name: CGColorSpace.sRGB)!,
                            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    earlier.setFillColor(CGColor(red: 0, green: 0, blue: 0, alpha: 1))
    earlier.fill(CGRect(x: 0, y: 0, width: 256, height: 171))
    ThumbnailStore.saveCached(earlier.makeImage()!, key: ThumbnailStore.printKey(url, edits: before))
    let store = ThumbnailStore()
    let gate = AheadGate()
    store.printGate = gate
    gate.set(rendering: true)
    store.request(url, edits: after)
    check(meanLuminance(store.images[url], rows: 0...1) < 0.02,
          "the earlier print shows at once (\(size(store.images[url]))), not the file's own picture")
    try? await Task.sleep(for: .milliseconds(1500))
    let key = ThumbnailStore.printKey(url, edits: after)
    check(ThumbnailStore.loadCached(key) == nil && meanLuminance(store.images[url], rows: 0...1) < 0.02,
          "while the picture being edited renders, the new print waits")
    gate.set(rendering: false)
    check(await waitUntil(timeout: 60) { ThumbnailStore.loadCached(key) != nil },
          "then it is made, and cached")
    check(await waitUntil(timeout: 10) { meanLuminance(store.images[url], rows: 0...1) > 0.05 },
          "and shown in the earlier one's place")
    gate.set(lastFrame: Date())
    var third = after
    third.recipe.exposureEV = 0
    store.request(url, edits: third)
    try? await Task.sleep(for: .milliseconds(200))
    check(ThumbnailStore.loadCached(ThumbnailStore.printKey(url, edits: third)) == nil,
          "a slider's frame holds the next print half a second")
    check(await waitUntil(timeout: 60) { ThumbnailStore.loadCached(ThumbnailStore.printKey(url, edits: third)) != nil },
          "then it goes")
}

/// Check for Updates without the network: GitHub's answer for releases/latest
/// read (its disk image the download), versions compared number by number,
/// a check due a week after the last, Skip This Version passed over by the
/// automatic check only, and the notes' blocks.
@MainActor func updateCheck() throws {
    print("check for updates")
    let answer = #"""
    {"tag_name": "v2.10.0", "name": "FLX Film Lab 2.10.0", "draft": false, "prerelease": false,
     "html_url": "https://github.com/felixjablonka/flx-film-lab/releases/tag/v2.10.0",
     "body": "Version 2.10 adds things.\r\n\r\n### New\r\n- **A thing** that works.\r\n\r\n    xattr -cr app\r\n",
     "assets": [{"name": "FLX.Film.Lab.2.10.0.Setup.exe", "browser_download_url": "https://example.invalid/setup.exe"},
                {"name": "FLX.Film.Lab.dmg", "browser_download_url": "https://example.invalid/FLX.Film.Lab.dmg"},
                {"name": "FLX.Film.Lab.dmg.sha256", "browser_download_url": "https://example.invalid/FLX.Film.Lab.dmg.sha256"}]}
    """#
    let release = try UpdateCheck.parse(Data(answer.utf8))
    check(release.version == "2.10.0" && release.title == "FLX Film Lab 2.10.0"
          && release.download?.lastPathComponent == "FLX.Film.Lab.dmg"
          && release.page.absoluteString.hasSuffix("/releases/tag/v2.10.0"),
          "GitHub's latest release read: its version, title, page and disk image (\(release.download?.lastPathComponent ?? "none"))")
    check((try? UpdateCheck.parse(Data("{\"message\": \"Not Found\"}".utf8))) == nil,
          "an answer that is not a release is refused")

    let newer = UpdateCheck.isNewer("2.10.0", than: "2.9.1") && UpdateCheck.isNewer("v3.0.0", than: "2.99.99")
    let notNewer = !UpdateCheck.isNewer("2.2.0", than: "2.2.0") && !UpdateCheck.isNewer("2.2", than: "2.2.0")
        && !UpdateCheck.isNewer("2.1.9", than: "2.2.0")
    check(newer && notNewer, "versions compared number by number: 2.10.0 after 2.9.1, 2.2 the same as 2.2.0")

    let now = Date()
    let day: TimeInterval = 24 * 60 * 60
    let due = UpdateCheck.isDue(lastCheck: nil, now: now) && UpdateCheck.isDue(lastCheck: now - 7 * day, now: now)
        && UpdateCheck.isDue(lastCheck: now + day, now: now)
    check(due && !UpdateCheck.isDue(lastCheck: now - 6 * day, now: now),
          "an automatic check is due a week after the last one, or never checked, not after six days")

    let shownAutomatic = UpdateCheck.offer(release, current: "2.2.0", skipped: nil, manual: false)
    let skippedAutomatic = UpdateCheck.offer(release, current: "2.2.0", skipped: "2.10.0", manual: false)
    let skippedManual = UpdateCheck.offer(release, current: "2.2.0", skipped: "2.10.0", manual: true)
    check(shownAutomatic == .newer(release, current: "2.2.0") && skippedAutomatic == nil
          && skippedManual == .newer(release, current: "2.2.0"),
          "a newer version is offered; once skipped, only a check asked for offers it")
    check(UpdateCheck.offer(release, current: "2.10.0", skipped: nil, manual: false) == nil
          && UpdateCheck.offer(release, current: "2.10.0", skipped: nil, manual: true) == .upToDate("2.10.0"),
          "the newest version says nothing by itself, and so when asked")

    let suite = "flx.updatecheck.test"
    let prefs = UserDefaults(suiteName: suite)!
    prefs.removePersistentDomain(forName: suite)
    let updates = UpdateCheck(defaults: prefs)
    updates.state = .newer(release, current: "2.2.0")
    updates.skip(release)
    check(updates.state == nil && prefs.string(forKey: UpdateCheck.skippedKey) == "2.10.0" && updates.automatic
          && updates.lastCheck == nil,
          "Skip This Version keeps the version and closes; checking is on until Settings turns it off")
    prefs.set(false, forKey: UpdateCheck.automaticKey)
    check(!updates.automatic, "and Settings turns it off")
    prefs.removePersistentDomain(forName: suite)

    let kinds = ReleaseNotesView.blocks(release.notes).map(\.kind)
    check(kinds == [.paragraph, .heading, .bullet, .code],
          "the notes in blocks: a paragraph, a heading, a bullet and code (\(kinds))")
}

ThumbnailStore.cacheDirectoryOverride = scratch.appendingPathComponent("thumbnails")
filmMenu()
try updateCheck()
try rawOnlyListing()
// the folder tests' pictures are TIFFs they write: listed as every image is
FolderBrowser.listsEveryImage = true
try await folderOrder()
try await folders()
try await duplicates()
try await gridPictures()
try await printsKept()
try await undoRedo()
try await loupe()
try await newPictures()
try await exportFolders()
try await run()
try? FileManager.default.removeItem(at: scratch)
print(failures == 0 ? "\nall app checks passed" : "\n\(failures) app check(s) failed")
exit(failures == 0 ? 0 : 1)
