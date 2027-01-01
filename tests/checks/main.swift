import Foundation
import CoreGraphics
import ImageIO
import CoreImage
import simd
@testable import FLXCore

// Invariant checks for the paths the parity harness cannot see.
//
// Parity runs agx's own configuration — exposure 0, no light-table white
// balance, no gamut compression, sRGB out — so it stayed green while the app's
// defaults were wrong in each of those places. Each check here pins one of
// them down with a property that has to hold whatever the stocks look like.

var failures = 0
func check(_ ok: Bool, _ message: String) {
    print("   \(ok ? "ok  " : "FAIL") \(message)")
    if !ok { failures += 1 }
}

func lab(_ c: SIMD3<Float>) -> SIMD3<Float> {
    let r = max(c.x, 0), g = max(c.y, 0), b = max(c.z, 0)
    let x = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b
    let y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b
    let z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b
    func f(_ t: Float) -> Float { t > 0.008856 ? cbrt(t) : (7.787 * t + 16.0 / 116.0) }
    let fx = f(x / 0.95047), fy = f(y), fz = f(z / 1.08883)
    return SIMD3(116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz))
}

/// One row of scene greys, `stops` relative to 18%.
func greyWedge(_ stops: [Float]) -> [Float] {
    var px = [Float](repeating: 1, count: stops.count * 4)
    for (i, s) in stops.enumerated() {
        let v = RenderSetupBuilder.midgrayValue * pow(2, s)
        px[i * 4] = v; px[i * 4 + 1] = v; px[i * 4 + 2] = v
    }
    return px
}

func render(_ renderer: Renderer, _ recipe: Recipe, exposureEV: Float? = nil) throws -> [SIMD3<Float>] {
    let setup = try RenderSetupBuilder.build(recipe: recipe, exposureEV: exposureEV)
    _ = try renderer.render(setup: setup, recipe: recipe)
    let out = renderer.readLinear()!
    return (0..<(out.count / 4)).map { SIMD3(out[$0 * 4], out[$0 * 4 + 1], out[$0 * 4 + 2]) }
}

func baseRecipe(film: String) throws -> Recipe {
    var r = Recipe()
    // The sheets' MTF and granularity are measured on 35 mm, and the checks
    // that compare against them work out their pixel pitch for it.
    r.filmFormat = .thirtyFiveMM
    r.filmStock = film
    if let target = try PackLibrary.shared.pack(film).targetPrint { r.printStock = target }
    r.autoExposure = false
    r.grainEnabled = false
    r.halationEnabled = false
    return r
}

// What the check of renderers made at once (below) starts, a fresh process each
// time: 16 renderers and clip pipelines at once, before this one's first.
if CommandLine.arguments.contains("--renderers-at-once") {
    DispatchQueue.concurrentPerform(iterations: 16) { i in
        if i % 4 == 3 { _ = try! FramePipeline() } else { _ = try! Renderer() }
    }
    exit(ShaderLibrary.loadedAhead == ["flx", "motion"] ? 0 : 1)
}

let renderer = try Renderer()
let stops: [Float] = [-2, -1, 0, 1, 2, 8]   // the last one is clear film / paper white
renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
let mid = 2, clear = 5

print("the shaders run as the app ships them")
do {
    // compiled ahead when the build could (build.sh, with the Metal compiler),
    // so these checks run what the app runs; else from source, as before
    let ahead = FileManager.default.fileExists(atPath: "build/shaders/flx.metallib")
        && ProcessInfo.processInfo.environment["FLX_COMPILE_SHADERS"] != "1"
    check(ShaderLibrary.loadedAhead.contains("flx") == ahead,
          ahead ? "the engine's shaders load compiled ahead (build/shaders/flx.metallib)"
                : "the engine's shaders compile from source (no library compiled ahead)")
}

print("renderers made at once, as the app makes the editor's, the sidebar's and a clip's")
if ShaderLibrary.loadedAhead.contains("flx") {
    // In processes of their own, for a library is noted (`loadedAhead`) as a
    // process first loads it, which this one has: here, no number of renderers
    // would do it again. Noted without a lock, as in 2.1 to 2.4, two at the
    // same moment crashed ("Duplicate elements of type 'String' were found in
    // a Set").
    let starts = 40
    var failed = 0
    for _ in 0..<starts {
        let child = Process()
        child.executableURL = Bundle.main.executableURL
        child.arguments = ["--renderers-at-once"]
        child.standardError = FileHandle.nullDevice
        try child.run()
        let limit = DispatchWorkItem { child.terminate() }
        DispatchQueue.global().asyncAfter(deadline: .now() + 60, execute: limit)
        child.waitUntilExit()
        limit.cancel()
        if child.terminationReason != .exit || child.terminationStatus != 0 { failed += 1 }
    }
    check(failed == 0, "16 at once in \(starts) fresh processes: \(failed) of them failed")
} else {
    print("   skip no library compiled ahead")
}

print("exposure reaches the film stage")
do {
    let r = try baseRecipe(film: "kodak_portra_400")
    _ = try render(renderer, r, exposureEV: 0)
    let at0 = renderer.readTap("log_e_film")!
    _ = try render(renderer, r, exposureEV: 1.5)
    let at15 = renderer.readTap("log_e_film")!
    let shift = at15[mid * 4 + 1] - at0[mid * 4 + 1]
    check(abs(shift - 1.5 * log10(2)) < 1e-4,
          String(format: "+1.5 EV moves mid-grey log exposure by %.4f (want %.4f)", shift, 1.5 * log10(2)))
}

// Kodak's ELITE Chrome sheets (E-126E, E-148E) draw the blue layer reaching a
// density of 1.0 0.10 (Extra Color) and 0.07 (200) decades before the green, and
// their spectral sensitivities put it there too in daylight: built as drawn
// (`build_profiles.Build.as_drawn`), their greys view blue, mid-grey b* -11.3 and
// -7.7, where a slide's base, white-pointed, is otherwise grey to 3. Polaroid's
// Polacolor sheet draws its print's green 0.1 to 0.4 denser than its red and
// blue: as drawn, on the dyes that view it most neutral (no sheet gives its
// own), its greys run magenta, a* +5.7 at mid-grey (`build_instant_profiles`),
// the magenta shadows the film is known for.
let slidesAsDrawn: [String: (a: Float, b: Float)] = [
    "kodak_elite_chrome_extra_color_100": (3, 12), "kodak_elite_chrome_200": (3, 8.5),
    "polaroid_polacolor_559": (6.5, 3.5),
]

print("slides are white-balanced on their base")
for entry in PackLibrary.shared.filmStocks where entry.type == "positive" {
    let r = try baseRecipe(film: entry.stock)
    let out = try render(renderer, r).map(lab)
    let g = out[mid], w = out[clear]
    let limit = slidesAsDrawn[entry.stock] ?? (3, 3)
    check(abs(g.y) < limit.a && abs(g.z) < limit.b,
          String(format: "%@ mid-grey a* %+.1f b* %+.1f", entry.stock, g.y, g.z))
    check(w.x > 99 && abs(w.y) < 1 && abs(w.z) < 1,
          String(format: "%@ clear base L* %.1f a* %+.1f b* %+.1f", entry.stock, w.x, w.y, w.z))
}

print("instant prints: processed at their sheets' temperatures, on their own frame, as sharp as their sheets")
// Polaroid's peel-apart films (tools/bake/build_instant_profiles.py) are the
// print: a positive seen as it is, never printed on paper, laid on its 4x5
// frame whatever the recipe's format, and processed at one of the three
// temperatures its sheet plots, each its own curves and nothing between.
do {
    let size = 64
    var px = [Float](repeating: 1, count: size * size * 4)
    for i in 0..<(size * size) { for c in 0..<3 { px[i * 4 + c] = RenderSetupBuilder.midgrayValue } }
    for stock in ["polaroid_553", "polaroid_polapan_pro_100", "polaroid_polacolor_559"] {
        let pack = try PackLibrary.shared.pack(stock)
        guard let p = pack.processing else { check(false, "\(stock): no processing curves"); continue }
        let worst = { (a: [Float], b: [Float]) in zip(a, b).map { abs($0 - $1) }.max() ?? .infinity }
        check(p.temperaturesC.count == 3 && pack.processed(atC: nil).densityCurves == pack.densityCurves
              && worst(pack.processed(atC: Double(p.normalC)).densityCurves, pack.densityCurves) < 1e-5
              && pack.processed(atC: 13).densityCurves == p.densityCurves[0]
              && pack.processed(atC: 35).densityCurves == p.densityCurves[2]
              && pack.processed(atC: 27).densityCurves == p.densityCurves[1],
              String(format: "%@: the sheet's three prints, %.1f, %.1f and %.1f C, and nothing between", stock,
                     p.temperaturesC[0], p.temperaturesC[1], p.temperaturesC[2]))

        // Rendered: hot and cold processing move the print, and back at normal
        // it is the normal print again (the film stage is not reused across them).
        renderer.setImage(px, width: size, height: size)
        var r = try baseRecipe(film: stock)
        let normal = try render(renderer, r).map(lab)[0]
        r.processingTemperature = 35
        let hot = try render(renderer, r).map(lab)[0]
        r.processingTemperature = 12.78
        let cold = try render(renderer, r).map(lab)[0]
        r.processingTemperature = nil
        let again = try render(renderer, r).map(lab)[0]
        r.scanFilm = false
        let printed = try render(renderer, r).map(lab)[0]
        check(abs(hot.x - normal.x) > 1 && abs(cold.x - normal.x) > 1 && simd_length(again - normal) < 1e-3
                  && simd_length(printed - normal) < 1e-3,
              String(format: "%@: a grey card prints L* %.1f at 70 F, %.1f at 95 F, %.1f at 55 F; never on paper", stock,
                     normal.x, hot.x, cold.x))

        let frame = pack.frame(.thirtyFiveMM)
        check(abs(frame.long - 117.5) < 0.01 && abs(frame.short - 88.9) < 0.01
                  && Renderer.pixelSizeUm(width: 6000, height: 4000, frame: frame) > 19,
              String(format: "%@: laid on its own %.1f x %.1f mm print, not the recipe's format", stock, frame.long, frame.short))
    }
    // The print's MTF, on the print: the green record's density modulation for
    // a small sinusoidal exposure against a large step of the same size, as
    // the slides' are measured below, on the print's own frame. Polacolor's
    // is Type 553's moved along frequency as far as the black-and-white
    // sheets show a print's MTF moves with resolving power (9 against 13.5
    // line pairs/mm: to 0.80 times), an estimate.
    let side = 6048, rows = 8, m = 0.02
    let printSheets: [(film: String, f: [Double], mtf: [Double])] = [
        ("polaroid_553", [0.5, 1, 2, 3, 4], [96.9, 89.8, 70.4, 52.1, 36.8]),
        ("polaroid_polapan_pro_100", [0.5, 1, 2, 3, 4], [97.7, 94.0, 81.4, 65.1, 50.3]),
        ("polaroid_polacolor_559", [0.5, 1, 2, 3], [95.2, 85.6, 60.8, 40.2]),
    ]
    for (film, frequencies, sheet) in printSheets {
        var r = try baseRecipe(film: film)
        r.halationEnabled = true          // the scatter lives in the halation stage
        let pitchMM = Double(Renderer.pixelSizeUm(width: side, height: rows,
                                                  frame: try PackLibrary.shared.pack(film).frame(r.filmFormat))) / 1000
        func green(_ pattern: (Int) -> Double) throws -> [Double] {
            var px = [Float](repeating: 1, count: side * rows * 4)
            for x in 0..<side {
                let v = RenderSetupBuilder.midgrayValue * Float(pow(10, pattern(x)))
                for yy in 0..<rows { let o = (yy * side + x) * 4; px[o] = v; px[o + 1] = v; px[o + 2] = v }
            }
            renderer.setImage(px, width: side, height: rows)
            _ = try render(renderer, r)
            let density = renderer.readTap("cmy_film")!
            return (0..<side).map { Double(density[((rows / 2) * side + $0) * 4 + 1]) }
        }
        let large = abs(try green { _ in m }[side / 2] - green { _ in -m }[side / 2]) / 2
        let got = try frequencies.map { f -> Double in
            let w = 2 * Double.pi * f * pitchMM
            let l = try green { m * sin(w * (Double($0) + 0.5)) }
            let span = (side / 5)..<(4 * side / 5)
            let mean = span.map { l[$0] }.reduce(0, +) / Double(span.count)
            var sn = 0.0, cs = 0.0, s2 = 0.0, c2 = 0.0
            for x in span {
                let a = w * (Double(x) + 0.5)
                sn += (l[x] - mean) * sin(a); cs += (l[x] - mean) * cos(a); s2 += sin(a) * sin(a); c2 += cos(a) * cos(a)
            }
            return 100 * hypot(sn / s2, cs / c2) / large
        }
        check(zip(got, sheet).allSatisfy { abs($0 - $1) < 2 },
              "\(film): \(got.map { String(format: "%.1f", $0) }.joined(separator: ", "))% at \(frequencies.map { String(format: "%g", $0) }.joined(separator: ", ")) cycles/mm on the print (sheet \(sheet.map { String(format: "%.1f", $0) }.joined(separator: ", ")))")
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)

    // A recipe saved before processing existed has no such key.
    var dict = try JSONSerialization.jsonObject(with: JSONEncoder().encode(Recipe())) as! [String: Any]
    dict.removeValue(forKey: "processingTemperature")
    let old = try JSONDecoder().decode(Recipe.self, from: JSONSerialization.data(withJSONObject: dict))
    check(old.processingTemperature == nil, "a recipe saved without a processing temperature loads at the normal one")
}

print("graduated exposure changes what the film receives, and only where it covers")
// Where the gradient is at full strength the film must receive exactly what
// that much more or less exposure gives it, where it has faded out exactly
// what it got without one, and in between what the CPU copy of the profile
// says.
do {
    let size = 64
    var px = [Float](repeating: 1, count: size * size * 4)
    for i in 0..<(size * size) {
        px[i * 4] = RenderSetupBuilder.midgrayValue
        px[i * 4 + 1] = RenderSetupBuilder.midgrayValue
        px[i * 4 + 2] = RenderSetupBuilder.midgrayValue
    }
    renderer.setImage(px, width: size, height: size)
    var r = try baseRecipe(film: "fujifilm_provia_100f")
    _ = try render(renderer, r, exposureEV: 0)
    let plain = renderer.readTap("log_e_film")!
    let decade = log10(Float(2))
    for ev in [-2.0, 1.0] {
        var g = ExposureGradient()
        g.points = [CGPoint(x: 0.3, y: 0.25), CGPoint(x: 0.3, y: 0.75)]
        g.exposureEV = ev
        r.gradients = [g]
        _ = try render(renderer, r, exposureEV: 0)
        let graded = renderer.readTap("log_e_film")!
        var worst: Float = 0
        for row in 0..<size {
            let o = (row * size + size / 2) * 4 + 1
            let want = g.exposureEV(atX: Float(size / 2) + 0.5, y: Float(row) + 0.5,
                                    width: Float(size), height: Float(size)) * decade
            worst = max(worst, abs((graded[o] - plain[o]) - want))
        }
        let top = graded[(size / 2) * 4 + 1] - plain[(size / 2) * 4 + 1]
        let bottom = graded[((size - 1) * size + size / 2) * 4 + 1] - plain[((size - 1) * size + size / 2) * 4 + 1]
        check(abs(top - Float(ev) * decade) < 1e-4 && abs(bottom) < 1e-5 && worst < 1e-4,
              String(format: "%+.0f EV: full side %+.4f (want %+.4f), faded side %+.5f, worst row off by %.5f",
                     ev, top, Float(ev) * decade, bottom, worst))
    }

    // A stack adds up: one from the top at -2 EV crossed with one from the
    // left at +1 EV, checked over the whole frame.
    var fromTop = ExposureGradient()
    fromTop.points = [CGPoint(x: 0.5, y: 0.2), CGPoint(x: 0.5, y: 0.7)]
    fromTop.exposureEV = -2
    var fromLeft = ExposureGradient()
    fromLeft.points = [CGPoint(x: 0.1, y: 0.5), CGPoint(x: 0.8, y: 0.6)]
    fromLeft.exposureEV = 1
    r.gradients = [fromTop, fromLeft]
    _ = try render(renderer, r, exposureEV: 0)
    let stacked = renderer.readTap("log_e_film")!
    var worstStack: Float = 0
    for y in stride(from: 0, to: size, by: 3) {
        for x in stride(from: 0, to: size, by: 3) {
            let o = (y * size + x) * 4 + 1
            let want = ExposureGradient.exposureEV(r.gradients, atX: Float(x) + 0.5, y: Float(y) + 0.5,
                                                   width: Float(size), height: Float(size)) * decade
            worstStack = max(worstStack, abs((stacked[o] - plain[o]) - want))
        }
    }
    check(worstStack < 1e-4, String(format: "two stacked gradients add up: worst pixel off by %.5f", worstStack))

    // An oval, tilted and sheared, inside and inverted: full at its centre
    // (or none), none in the frame's corners (or full), and what the CPU copy
    // says everywhere, crossed with a linear gradient.
    for inverted in [false, true] {
        var oval = ExposureGradient()
        oval.shape = .oval
        oval.points = [CGPoint(x: 0.45, y: 0.5), CGPoint(x: 0.75, y: 0.62), CGPoint(x: 0.38, y: 0.8)]
        oval.exposureEV = 1.5
        oval.featherAmount = 0.4
        oval.isInverted = inverted
        r.gradients = [oval, fromTop]
        _ = try render(renderer, r, exposureEV: 0)
        let graded = renderer.readTap("log_e_film")!
        var worst: Float = 0
        for y in 0..<size {
            for x in 0..<size {
                let o = (y * size + x) * 4 + 1
                let want = ExposureGradient.exposureEV(r.gradients, atX: Float(x) + 0.5, y: Float(y) + 0.5,
                                                       width: Float(size), height: Float(size)) * decade
                worst = max(worst, abs((graded[o] - plain[o]) - want))
            }
        }
        let alone = oval.exposureEV(atX: 0.45 * Float(size), y: 0.5 * Float(size), width: Float(size), height: Float(size))
        let corner = oval.exposureEV(atX: 0.5, y: 0.5, width: Float(size), height: Float(size))
        check(worst < 1e-4 && abs(alone - (inverted ? 0 : 1.5)) < 1e-6 && abs(corner - (inverted ? 1.5 : 0)) < 1e-6,
              String(format: "an oval%@ crossed with a gradient: centre %+.2f EV, corner %+.2f EV, worst pixel off by %.5f",
                     inverted ? ", inverted," : "", alone, corner, worst))
    }

    // Saved recipes from before the gradients existed have no such key.
    let encoded = try JSONEncoder().encode(Recipe())
    var dict = try JSONSerialization.jsonObject(with: encoded) as! [String: Any]
    dict.removeValue(forKey: "exposureGradients")
    let old = try JSONDecoder().decode(Recipe.self, from: JSONSerialization.data(withJSONObject: dict))
    let roundTrip = try JSONDecoder().decode(Recipe.self, from: JSONEncoder().encode(r))
    check(old.gradients.isEmpty && roundTrip.gradients == r.gradients,
          "a recipe saved without gradients loads, and one with them round-trips")
    // Gradients saved before ovals existed have no shape, feather or side.
    var linear = try JSONSerialization.jsonObject(with: JSONEncoder().encode(fromTop)) as! [String: Any]
    for key in ["shape", "feather", "inverted"] { linear.removeValue(forKey: key) }
    let older = try JSONDecoder().decode(ExposureGradient.self, from: JSONSerialization.data(withJSONObject: linear))
    check(older == fromTop && !older.isOval, "a gradient saved before ovals loads as the linear gradient it was")
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("Temperature and Tint move print and slide the same way")
for film in ["kodak_portra_400", "fujifilm_provia_100f"] {
    var r = try baseRecipe(film: film)
    let neutral = lab(try render(renderer, r)[mid])
    r.filterShiftY = Controls.temperature.toPhysical(50)
    let warm = lab(try render(renderer, r)[mid])
    r.filterShiftY = 0
    r.filterShiftM = Controls.tint.toPhysical(50)
    let magenta = lab(try render(renderer, r)[mid])
    check(warm.z - neutral.z > 5, String(format: "%@ Temperature +50: b* %+.1f", film, warm.z - neutral.z))
    check(magenta.y - neutral.y > 5, String(format: "%@ Tint +50: a* %+.1f", film, magenta.y - neutral.y))
}

print("gamut compression leaves in-gamut colour alone and keeps the rest inside")
do {
    var r = try baseRecipe(film: "kodak_portra_400")
    r.gamutCompress = false
    let plain = try render(renderer, r)
    r.gamutCompress = true
    let compressed = try render(renderer, r)
    let worst = zip(plain, compressed).map { simd_length($0 - $1) }.max() ?? 0
    check(worst < 1e-5, String(format: "neutral wedge unchanged (max |diff| %.2g)", worst))

    // Saturated scene colours through Velvia overshoot sRGB by a wide margin.
    var px: [Float] = []
    for hue in 0..<24 {
        let a = Float(hue) / 24 * 2 * .pi
        let c = SIMD3<Float>(cos(a), cos(a - 2.094), cos(a + 2.094)) * 0.5 + 0.5
        let v = simd_max(c * c * c, SIMD3(repeating: 0.002)) * 0.4
        px += [v.x, v.y, v.z, 1]
    }
    renderer.setImage(px, width: 24, height: 1)
    var v = try baseRecipe(film: "fujifilm_velvia_50")
    v.gamutCompress = false
    let raw = try render(renderer, v)
    v.gamutCompress = true
    let inside = try render(renderer, v)
    let outsideBefore = raw.filter { $0.min() < 0 || $0.max() > 1 }.count
    let outsideAfter = inside.filter { $0.min() < -1e-4 || $0.max() > 1 + 1e-4 }.count
    check(outsideBefore > 0 && outsideAfter == 0,
          "\(outsideBefore)/24 saturated patches outside sRGB before, \(outsideAfter) after")

    // Pulled in along their own hue line, not clipped per channel.
    func oklabHue(_ c: SIMD3<Float>) -> Float {
        let l = 0.4122214708 * c.x + 0.5363325363 * c.y + 0.0514459929 * c.z
        let m = 0.2119034982 * c.x + 0.6806995451 * c.y + 0.1073969566 * c.z
        let s = 0.0883024619 * c.x + 0.2817188376 * c.y + 0.6299787005 * c.z
        let lc = cbrt(l), mc = cbrt(m), sc = cbrt(s)
        let a = 1.9779984951 * lc - 2.4285922050 * mc + 0.4505937099 * sc
        let b = 0.0259040371 * lc + 0.7827717662 * mc - 0.8086757660 * sc
        return atan2(b, a) * 180 / .pi
    }
    var worstHue: Float = 0
    for (before, after) in zip(raw, inside) where before.min() < 0 || before.max() > 1 {
        var d = abs(oklabHue(before) - oklabHue(after))
        if d > 180 { d = 360 - d }
        worstHue = max(worstHue, d)
    }
    check(worstHue < 0.5, String(format: "out-of-gamut patches keep their hue (worst %.2f deg)", worstHue))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("Brightness, Shadows and Highlights stay in their own band")
do {
    let fine = stride(from: Float(-7), through: 5, by: 0.25).map { $0 }
    renderer.setImage(greyWedge(fine), width: fine.count, height: 1)
    let midIndex = fine.firstIndex(of: 0)!
    let base = try baseRecipe(film: "kodak_portra_400")
    let neutral = try render(renderer, base).map { lab($0).x }
    func change(_ apply: (inout Recipe) -> Void) throws -> [Float] {
        var r = base
        apply(&r)
        return zip(try render(renderer, r).map { lab($0).x }, neutral).map { $0 - $1 }
    }
    let ends: (([Float]) -> Float) = { max(abs($0.first!), abs($0.last!)) }

    let brighter = try change { $0.brightness = Controls.brightness.toPhysical(100) }
    check(brighter[midIndex] > 12 && ends(brighter) < 1,
          String(format: "Brightness +100: mid-grey %+.1f L*, paper black/white within %.2f", brighter[midIndex], ends(brighter)))
    // Shadows and Highlights act hardest near their own end of the scale,
    // not at the quarter tones, and leave mid-grey and the endpoints alone.
    func peak(_ d: [Float]) -> (change: Float, at: Float) {
        let i = d.indices.max(by: { abs(d[$0]) < abs(d[$1]) })!
        return (d[i], neutral[i])
    }
    for (label, value, apply) in [
        ("Shadows +100", Float(1), { (r: inout Recipe) in r.shadows = Controls.shadows.toPhysical(100) }),
        ("Shadows -100", Float(1), { (r: inout Recipe) in r.shadows = Controls.shadows.toPhysical(-100) }),
        ("Highlights +100", Float(0), { (r: inout Recipe) in r.highlights = Controls.highlights.toPhysical(100) }),
        ("Highlights -100", Float(0), { (r: inout Recipe) in r.highlights = Controls.highlights.toPhysical(-100) }),
    ] as [(String, Float, (inout Recipe) -> Void)] {
        let d = try change(apply)
        let p = peak(d)
        let nearItsEnd = value == 1 ? p.at < 25 : p.at > 75
        // The darkest tone a negative can print (its base, L* ~4) sits a
        // little above the paper's own black, inside the shadow band's foot.
        check(abs(p.change) > 4 && nearItsEnd && abs(d[midIndex]) < 0.5 && ends(d) < 3,
              String(format: "%@: peak %+.1f L* at L* %.0f, mid-grey %+.2f, ends within %.2f",
                     label, p.change, p.at, d[midIndex], ends(d)))
    }

    // No combination may fold the curve back on itself (a tone reversal).
    var worstDrop: Float = 0
    for b in [-100.0, 0, 100] { for s in [-100.0, 0, 100] { for h in [-100.0, 0, 100] { for grade in [50.0, 115, 180] {
        var r = base
        r.brightness = Controls.brightness.toPhysical(b)
        r.shadows = Controls.shadows.toPhysical(s)
        r.highlights = Controls.highlights.toPhysical(h)
        r.grade = grade
        let l = try render(renderer, r).map { lab($0).x }
        for i in 1..<l.count { worstDrop = max(worstDrop, l[i - 1] - l[i]) }
    }}}}
    check(worstDrop < 0.05, String(format: "81 extreme combinations stay monotone (worst step back %.3f L*)", worstDrop))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("Auto Contrast fits the frame instead of crushing it")
do {
    // A textured scene spanning `stops` stops around mid-grey: a ramp with a
    // fine checker on top, so the texture gate lets every part of it vote.
    func scene(stops span: Float) -> (pixels: [Float], width: Int, height: Int) {
        let w = 512, h = 128
        var px = [Float](repeating: 1, count: w * h * 4)
        for y in 0..<h { for x in 0..<w {
            let ramp = (Float(x) / Float(w - 1) - 0.5) * span
            let checker: Float = ((x / 4 + y / 4) % 2 == 0) ? 0.3 : -0.3
            let v = RenderSetupBuilder.midgrayValue * pow(2, ramp + checker)
            let o = (y * w + x) * 4
            px[o] = v; px[o + 1] = v; px[o + 2] = v
        }}
        return (px, w, h)
    }
    func crushedShare(_ r: Recipe, _ s: (pixels: [Float], width: Int, height: Int)) throws -> Float {
        renderer.setImage(s.pixels, width: s.width, height: s.height)
        let out = try render(renderer, r)
        return Float(out.filter { lab($0).x < 6 }.count) / Float(out.count)
    }
    var r = try baseRecipe(film: "kodak_portra_400")
    let wide = scene(stops: 13)
    let atReference = try crushedShare(r, wide)
    r.autoGrade = true
    let auto = try RenderSetupBuilder.resolveAuto(recipe: r, pixels: wide.pixels, width: wide.width,
                                                  height: wide.height, exposureEV: 0).recipe
    let fitted = try crushedShare(auto, wide)
    check(auto.grade > 140 && fitted < atReference / 2,
          String(format: "13-stop scene: R%.0f, crushed %.0f%% -> %.0f%% of the frame", auto.grade, atReference * 100, fitted * 100))

    let flat = scene(stops: 2)
    let flatGrade = try RenderSetupBuilder.resolveAuto(recipe: r, pixels: flat.pixels, width: flat.width,
                                                       height: flat.height, exposureEV: 0).recipe.grade
    check(flatGrade >= 92, String(format: "2-stop scene hardens only to R%.0f (never past R92)", flatGrade))

    // HARMAN Phoenix 200 prints 2.2 times as hard as Portra 400 about
    // mid-grey, so its grades reach R400 (`gradeSoftest`) where every other
    // film's stop at R180, with the Contrast slider mapped as it always was.
    // A 6-stop scene loses its shadows on Phoenix at R115; Auto Contrast goes
    // past R180 to keep them.
    let phoenix = try PackLibrary.shared.pack("harman_phoenix_200")
    let usualRange = try PackLibrary.shared.filmStocks.filter { $0.stock != phoenix.stock }
        .allSatisfy { try PackLibrary.shared.pack($0.stock).softestGrade == Constants.gradeMax }
    check(phoenix.softestGrade == 400 && usualRange,
          String(format: "Phoenix's softest grade R%.0f; every other film's R%.0f", phoenix.softestGrade, Constants.gradeMax))
    let usual = Controls.contrast, phoenixScale = Controls.contrast(softest: 400)
    let unchanged = stride(from: -100.0, through: 100, by: 10).allSatisfy {
        abs(usual.toPhysical($0) - (Double(Constants.gradeReference) - $0 * 0.65)) < 1e-9
            && abs(usual.fromPhysical(usual.toPhysical($0)) - $0) < 1e-9
    }
    check(unchanged && phoenixScale.toPhysical(-100) == 400 && phoenixScale.toPhysical(100) == usual.toPhysical(100)
          && abs(phoenixScale.fromPhysical(phoenixScale.toPhysical(-37)) + 37) < 1e-9,
          String(format: "Contrast -100 is R%.0f on Phoenix, R%.0f elsewhere; the hard half the same",
                 phoenixScale.toPhysical(-100), usual.toPhysical(-100)))
    // It opens at Contrast -30 on that scale (Felix's pick); every other film at 0.
    let usualDefault = try PackLibrary.shared.filmStocks.filter { $0.stock != phoenix.stock }
        .allSatisfy { try PackLibrary.shared.pack($0.stock).defaultGrade == Constants.gradeReference }
    check(abs(phoenixScale.fromPhysical(Double(phoenix.defaultGrade)) + 30) < 1e-9 && usualDefault,
          String(format: "Phoenix opens at R%.1f, Contrast %.0f on its scale; every other film at R115",
                 phoenix.defaultGrade, phoenixScale.fromPhysical(Double(phoenix.defaultGrade))))
    var p = try baseRecipe(film: phoenix.stock)
    let six = scene(stops: 6)
    let phoenixReference = try crushedShare(p, six)
    p.autoGrade = true
    let phoenixAuto = try RenderSetupBuilder.resolveAuto(recipe: p, pixels: six.pixels, width: six.width,
                                                         height: six.height, exposureEV: 0).recipe
    let phoenixFitted = try crushedShare(phoenixAuto, six)
    check(phoenixAuto.grade > 180 && phoenixFitted < phoenixReference / 2,
          String(format: "harman_phoenix_200, 6-stop scene: R%.0f, crushed %.0f%% -> %.0f%% of the frame",
                 phoenixAuto.grade, phoenixReference * 100, phoenixFitted * 100))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("grain adds texture, not a colour shift, at any resolution")
do {
    // A colourful gradient with grain as loud per pixel as in a full-size
    // export: 4x the grain size at 1600 px puts as few silver grains in each
    // pixel as an 6400 px export has. With grain on, the frame must average to
    // the grain-free colour — otherwise the export drifts from the preview.
    // The bottom quarter is a saturated teal whose red prints dark: where
    // taking the grain's average back out once pushed pixels below zero, and
    // every file clipped them back up.
    let w = 1600, h = 800, tealFrom = h * 3 / 4
    var px = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h { for x in 0..<w {
        let u = Float(x) / Float(w - 1), v = Float(y) / Float(h - 1)
        let tone = RenderSetupBuilder.midgrayValue * pow(2, (u - 0.5) * 6)
        let o = (y * w + x) * 4
        if y >= tealFrom {
            px[o] = tone * 0.04; px[o + 1] = tone; px[o + 2] = tone * 1.1
        } else {
            px[o] = tone * (0.7 + 0.6 * v); px[o + 1] = tone; px[o + 2] = tone * (1.3 - 0.6 * v)
        }
    }}
    renderer.setImage(px, width: w, height: h)
    var r = try baseRecipe(film: "kodak_portra_400")
    r.grainScale = 4
    r.grainEnabled = false
    let clean = try render(renderer, r)
    r.grainEnabled = true
    let grainy = try render(renderer, r)
    // Compare what an eye sees: the colour of the averaged light, region by
    // region — not the average of per-pixel L*a*b*, which a cube root biases
    // for any noisy image. The grainy side is clipped at zero, as a file is.
    var shift = SIMD3<Float>.zero
    let bands = 8
    for rows in [0..<tealFrom, tealFrom..<h] { for b in 0..<bands {
        var sumClean = SIMD3<Float>.zero, sumGrainy = SIMD3<Float>.zero
        for y in rows { for x in (b * w / bands)..<((b + 1) * w / bands) {
            sumClean += clean[y * w + x]; sumGrainy += simd_max(grainy[y * w + x], .zero)
        }}
        let count = Float(rows.count * w / bands)
        let local = lab(sumGrainy / count) - lab(sumClean / count)
        if simd_reduce_max(simd_abs(local)) > simd_reduce_max(simd_abs(shift)) { shift = local }
    }}
    let spread = zip(grainy, clean).map { simd_length(lab($0) - lab($1)) }.reduce(0, +) / Float(clean.count)
    let negative = grainy.filter { simd_reduce_min($0) < 0 }.count
    check(simd_reduce_max(simd_abs(shift)) < 0.3 && spread > 1 && negative == 0,
          String(format: "export-size grain: worst regional shift L* %+.2f a* %+.2f b* %+.2f, grain texture %.1f dE per pixel, %d pixels below zero",
                 shift.x, shift.y, shift.z, spread, negative))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("a picture is laid on the film frame as large as it fits")
do {
    // 36 x 24 mm on 35 mm, 84 x 56 mm (6x9) on 120: a 3:2 picture fills the
    // frame, a 4:3 one (Fuji GFX, Micro Four Thirds) spans its short side, a
    // square one makes a 6x6 on 120, and one wider than 3:2 spans the long side.
    let cases: [(String, Int, Int, FilmFormat, Double)] = [
        ("3:2 Zf on 35 mm", 6048, 4032, .thirtyFiveMM, 36.0 / 6048),
        ("3:2 Zf, upright, on 35 mm", 4032, 6048, .thirtyFiveMM, 36.0 / 6048),
        ("3:2 Zf on 120", 6048, 4032, .mediumFormat, 84.0 / 6048),
        ("4:3 Micro Four Thirds on 35 mm", 5184, 3888, .thirtyFiveMM, 24.0 / 3888),
        ("4:3 GFX on 120", 11648, 8736, .mediumFormat, 56.0 / 8736),
        ("square on 120", 4000, 4000, .mediumFormat, 56.0 / 4000),
        ("16:9 on 35 mm", 6000, 3375, .thirtyFiveMM, 36.0 / 6000),
    ]
    for (name, w, h, format, mmPerPixel) in cases {
        let pitch = Double(Renderer.pixelSizeUm(width: w, height: h, format: format))
        let frame = format.frameMM
        let long = Double(max(w, h)) * pitch / 1000, short = Double(min(w, h)) * pitch / 1000
        check(abs(pitch / (1000 * mmPerPixel) - 1) < 1e-5 && long <= frame.long * (1 + 1e-5) && short <= frame.short * (1 + 1e-5),
              String(format: "%@: %.2f um a pixel, %.1f x %.1f mm on the film", name, pitch, long, short))
    }
}

print("Camera sharpness keeps the file's detail and the film's colour")
do {
    // With the switch on, no scatter in the emulsion and no development edge
    // effects: a small sinusoidal exposure across a 24 MP frame comes out
    // at its large-area modulation at every frequency up to the pixels'
    // limit, and a flat colour prints exactly as it does with the film's own
    // sharpness (both act only on detail). Halation stays on.
    let side = 6048, rows = 8, m = 0.04
    func logLuminance(_ r: Recipe, _ pattern: (Int) -> Double) throws -> [Double] {
        var px = [Float](repeating: 1, count: side * rows * 4)
        for x in 0..<side {
            let v = RenderSetupBuilder.midgrayValue * Float(pow(10, pattern(x)))
            for yy in 0..<rows { let o = (yy * side + x) * 4; px[o] = v; px[o + 1] = v; px[o + 2] = v }
        }
        renderer.setImage(px, width: side, height: rows)
        let out = try render(renderer, r)
        return (0..<side).map { log10(Double(simd_dot(out[(rows / 2) * side + $0], SIMD3(0.2126, 0.7152, 0.0722))) + 1e-9) }
    }
    func response(_ r: Recipe, cyclesPerPixel f: Double) throws -> Double {
        let large = (try logLuminance(r) { _ in m }[side / 2] - logLuminance(r) { _ in -m }[side / 2]) / 2
        let w = 2 * Double.pi * f
        let l = try logLuminance(r) { m * sin(w * (Double($0) + 0.5)) }
        let span = (side / 5)..<(4 * side / 5)
        let mean = span.map { l[$0] }.reduce(0, +) / Double(span.count)
        var s = 0.0, c = 0.0, s2 = 0.0, c2 = 0.0
        for x in span {
            let a = w * (Double(x) + 0.5)
            s += (l[x] - mean) * sin(a); c += (l[x] - mean) * cos(a); s2 += sin(a) * sin(a); c2 += cos(a) * cos(a)
        }
        return 100 * hypot(s / s2, c / c2) / large
    }
    for film in ["kodak_portra_400", "fujifilm_provia_100f", "kodak_tri_x_400"] {
        var r = try baseRecipe(film: film)
        r.halationEnabled = true
        r.keepsCameraSharpness = true
        let got = try [0.05, 0.1, 0.2, 0.3, 0.45].map { try response(r, cyclesPerPixel: $0) }
        let worst = got.map { abs($0 - 100) }.max() ?? .infinity
        check(worst < 3, String(format: "%@: %.0f%%, %.0f%%, %.0f%%, %.0f%%, %.0f%% of the file's detail at 0.05 to 0.45 cycles a pixel",
                                film, got[0], got[1], got[2], got[3], got[4]))
        // a flat colour, with the switch on and off
        renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
        let sharp = try render(renderer, r).map(lab)
        r.keepsCameraSharpness = false
        let filmic = try render(renderer, r).map(lab)
        let shift = zip(sharp, filmic).map { simd_length($0 - $1) }.max() ?? .infinity
        check(shift < 0.05, String(format: "%@: a flat grey wedge prints the same with it on, %.3f dE apart", film, shift))
    }
    // Saved before the switch existed, a recipe still loads, as it off;
    // saved with it on, it comes back on.
    var plain = try JSONSerialization.jsonObject(with: JSONEncoder().encode(Recipe())) as! [String: Any]
    plain.removeValue(forKey: "cameraSharpness")
    let old = try? JSONDecoder().decode(Recipe.self, from: JSONSerialization.data(withJSONObject: plain))
    var on = Recipe()
    on.keepsCameraSharpness = true
    let back = try? JSONDecoder().decode(Recipe.self, from: JSONEncoder().encode(on))
    check(old?.keepsCameraSharpness == false && back?.keepsCameraSharpness == true,
          "a recipe saved without the switch loads with it off; one saved with it on comes back on")
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("each stock, and each picture, draws its own grain")
do {
    // The grain was seeded by pixel alone, so every stock drew the same
    // grain, only scaled: HP5, Tri-X and Neopan 1600 side by side looked like
    // one film. The stock seeds it now, and the picture's file
    // (`Renderer.grainSeed`): the same file on the same stock always grains
    // the same, anything else differently. A flat grey, the developed
    // negative's grain compared pixel by pixel.
    let w = 600, h = 200, grey = RenderSetupBuilder.midgrayValue
    var px = [Float](repeating: 1, count: w * h * 4)
    for i in 0..<(w * h) { px[i * 4] = grey; px[i * 4 + 1] = grey; px[i * 4 + 2] = grey }
    renderer.setImage(px, width: w, height: h)
    func grain(_ film: String, seed: UInt32) throws -> [Double] {
        renderer.grainSeed = seed
        var r = try baseRecipe(film: film)
        r.grainEnabled = true
        _ = try render(renderer, r)
        let negative = renderer.readTap("cmy_film")!
        let values = (0..<(w * h)).map { Double(negative[$0 * 4]) }
        let mean = values.reduce(0, +) / Double(values.count)
        return values.map { $0 - mean }
    }
    func correlation(_ a: [Double], _ b: [Double]) -> Double {
        zip(a, b).map(*).reduce(0, +) / sqrt(a.map { $0 * $0 }.reduce(0, +) * b.map { $0 * $0 }.reduce(0, +))
    }
    let trix = try grain("kodak_tri_x_400", seed: 7), again = try grain("kodak_tri_x_400", seed: 7)
    let hp5 = try grain("ilford_hp5_plus", seed: 7), neopan = try grain("fujifilm_neopan_1600", seed: 7)
    let otherPicture = try grain("kodak_tri_x_400", seed: 8)
    let across = [correlation(trix, hp5), correlation(trix, neopan), correlation(hp5, neopan)].map(abs).max()!
    check(correlation(trix, again) > 0.9999 && across < 0.05 && abs(correlation(trix, otherPicture)) < 0.05,
          String(format: "the same stock and picture grain alike (%.4f); Tri-X, HP5 and Neopan 1600 at most %.3f alike; another picture %.3f",
                 correlation(trix, again), across, correlation(trix, otherPicture)))
    renderer.grainSeed = 0
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("grain is the film's size, not the pixels'")
do {
    // Grain is drawn at the film's scale: seen at the same size, a full-size
    // export and the preview must carry the same grain, and the finished
    // print must keep the negative's coarse grain — the mottle a print shows
    // at arm's length. 1.0-1.1 drew it per pixel with agx's fixed 0.65 px
    // softening, so the export seen at the preview's size had a third more
    // grain than the preview, and the colour safety step took 40% of the
    // grain out at 0.1 mm, leaving a fizz. A flat mid-grey, read in L*.
    let grey = RenderSetupBuilder.midgrayValue
    func flat(_ w: Int, _ h: Int) -> [Float] {
        var px = [Float](repeating: 1, count: w * h * 4)
        for i in 0..<(w * h) { px[i * 4] = grey; px[i * 4 + 1] = grey; px[i * 4 + 2] = grey }
        return px
    }
    // the standard deviation of L* averaged over squares of `side` pixels
    func boxed(_ l: [Float], _ w: Int, _ h: Int, _ side: Int) -> Double {
        var means: [Double] = []
        var y = 0
        while y + side <= h {
            var x = 0
            while x + side <= w {
                var sum = 0.0
                for yy in y..<(y + side) { for xx in x..<(x + side) { sum += Double(l[yy * w + xx]) } }
                means.append(sum / Double(side * side))
                x += side
            }
            y += side
        }
        let m = means.reduce(0, +) / Double(means.count)
        return sqrt(means.map { ($0 - m) * ($0 - m) }.reduce(0, +) / Double(means.count - 1))
    }
    for film in ["kodak_portra_400", "fujifilm_provia_100f", "kodak_tri_x_400"] {
        var r = try baseRecipe(film: film)
        r.grainEnabled = true
        // a 35 mm frame 6000 px wide (6 um pixels) and 2000 px wide (18 um)
        renderer.setImage(flat(6000, 360), width: 6000, height: 360)
        let big = try render(renderer, r).map { lab($0).x }
        let bigNegative = renderer.readTap("cmy_film")!.enumerated().filter { $0.offset % 4 == 1 }.map(\.element)
        renderer.setImage(flat(2000, 120), width: 2000, height: 120)
        let small = try render(renderer, r).map { lab($0).x }
        let atSmall = boxed(small, 2000, 120, 1), bigAtSmall = boxed(big, 6000, 360, 3)
        check(abs(bigAtSmall / atSmall - 1) < 0.1,
              String(format: "%@: grain at 18 um, export %.2f L* against preview %.2f", film, bigAtSmall, atSmall))
        // the print's grain at 0.1 mm against 24 um, as the negative's
        let print = boxed(big, 6000, 360, 16) / boxed(big, 6000, 360, 4)
        let negative = boxed(bigNegative, 6000, 360, 16) / boxed(bigNegative, 6000, 360, 4)
        check(abs(print / negative - 1) < 0.15,
              String(format: "%@: from 24 um to 0.1 mm the print keeps %.0f%% of its grain, the negative %.0f%%",
                     film, 100 * print, 100 * negative))
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("black-and-white stocks print in silver")
do {
    let bw = ["kodak_tri_x_400", "kodak_tri_x_400_push2", "ilford_hp5_plus", "fujifilm_neopan_1600", "agfa_apx_25",
              "kodak_t_max_100", "kodak_double_x_5222", "agfa_apx_100", "agfa_apx_400", "fujifilm_neopan_100_acros_ii",
              "kodak_t_max_p3200", "ilford_delta_3200"]
    let paper = "ilford_multigrade_rc_deluxe"
    // Double-X prints on its own release print film, 2302, a silver film too.
    let ownPrint = ["kodak_double_x_5222": "kodak_2302"]
    let ownSheet = ["agfa_apx_25", "kodak_t_max_100", "kodak_double_x_5222", "agfa_apx_100", "agfa_apx_400",
                    "fujifilm_neopan_100_acros_ii", "kodak_t_max_p3200", "ilford_delta_3200"]

    // A colourful chart, hue around and exposure across, grain on: on a
    // silver paper every pixel must come out neutral, grain included —
    // the three channels are one layer, drawn from one random field.
    let w = 256, h = 128
    var chart = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h { for x in 0..<w {
        let hue = Float(x) / Float(w) * 2 * .pi
        let v = RenderSetupBuilder.midgrayValue * pow(2, (Float(y) / Float(h) - 0.5) * 6)
        let o = (y * w + x) * 4
        chart[o] = v * (1 + 0.8 * cos(hue)); chart[o + 1] = v * (1 + 0.8 * cos(hue - 2.094))
        chart[o + 2] = v * (1 + 0.8 * cos(hue + 2.094))
    }}
    renderer.setImage(chart, width: w, height: h)
    for film in bw {
        var r = try baseRecipe(film: film)
        r.grainEnabled = true
        r.halationEnabled = true
        let out = try render(renderer, r)
        let worst = out.map { simd_length(SIMD2(lab($0).y, lab($0).z)) }.max() ?? .infinity
        check(r.printStock == (ownPrint[film] ?? paper) && worst < 0.1,
              String(format: "%@ on %@: worst pixel chroma %.3f, grain, halation and edge effects on", film, r.printStock, worst))
    }

    // Sharpness as Kodak measures it (F-4017, Tri-X 400 in D-76): a small
    // sinusoidal exposure, its modulation in the print against a large-area
    // step of the same size. Above 100% at coarse detail is development's
    // edge effect; without it, and with a colour film's scatter, Tri-X once
    // read 36% at 24 cycles/mm where Kodak measures 101%.
    do {
        let side = 6048, rows = 8, m = 0.04
        let pitchMM = Double(Renderer.pixelSizeUm(width: side, height: rows, format: .thirtyFiveMM)) / 1000
        func logLuminance(_ r: Recipe, _ pattern: (Int) -> Double) throws -> [Double] {
            var px = [Float](repeating: 1, count: side * rows * 4)
            for x in 0..<side {
                let v = RenderSetupBuilder.midgrayValue * Float(pow(10, pattern(x)))
                for yy in 0..<rows { let o = (yy * side + x) * 4; px[o] = v; px[o + 1] = v; px[o + 2] = v }
            }
            renderer.setImage(px, width: side, height: rows)
            let out = try render(renderer, r)
            return (0..<side).map { log10(Double(simd_dot(out[(rows / 2) * side + $0], SIMD3(0.2126, 0.7152, 0.0722))) + 1e-9) }
        }
        func response(_ r: Recipe, at f: Double, offset: Double = 0) throws -> Double {
            let large = (try logLuminance(r) { _ in offset + m }[side / 2] - logLuminance(r) { _ in offset - m }[side / 2]) / 2
            let w = 2 * Double.pi * f * pitchMM
            let l = try logLuminance(r) { offset + m * sin(w * (Double($0) + 0.5)) }
            let span = (side / 5)..<(4 * side / 5)
            let mean = span.map { l[$0] }.reduce(0, +) / Double(span.count)
            var s = 0.0, c = 0.0, s2 = 0.0, c2 = 0.0
            for x in span {
                let a = w * (Double(x) + 0.5)
                s += (l[x] - mean) * sin(a); c += (l[x] - mean) * cos(a); s2 += sin(a) * sin(a); c2 += cos(a) * cos(a)
            }
            return 100 * hypot(s / s2, c / c2) / large
        }
        let kodak: [(f: Double, response: Double)] = [(8, 112.0), (24, 100.6), (50, 54.7)]
        for film in bw where !ownSheet.contains(film) {
            var r = try baseRecipe(film: film)
            r.halationEnabled = true          // the scatter lives in the halation stage
            let got = try kodak.map { try response(r, at: $0.f) }
            check(zip(got, kodak).allSatisfy { abs($0 - $1.response) < 5 },
                  String(format: "%@: response %.0f%% at 8, %.0f%% at 24, %.0f%% at 50 cycles/mm (Kodak's Tri-X 112, 101, 55)",
                         film, got[0], got[1], got[2]))
            var plain = r
            plain.couplersEnabled = false
            let flat = try response(plain, at: 8)
            check(flat < 100 && got[0] > flat + 10,
                  String(format: "%@: without edge effects %.0f%% at 8 cycles/mm, below 100%% as scatter alone gives", film, flat))
        }

        // Agfa publishes APX 25's own curve, which it is fitted to instead. Its
        // scatter core is half a pixel at this pitch, too fine to be drawn
        // exactly, so finer than 30 cycles/mm the frame renders it sharper than
        // Agfa measures (77% at 50 against 71).
        do {
            var r = try baseRecipe(film: "agfa_apx_25")
            r.halationEnabled = true
            let agfa: [(f: Double, response: Double)] = [(5, 105.0), (20, 99.0), (30, 90.0)]
            let got = try agfa.map { try response(r, at: $0.f) }
            check(zip(got, agfa).allSatisfy { abs($0 - $1.response) < 5 },
                  String(format: "agfa_apx_25: response %.0f%% at 5, %.0f%% at 20, %.0f%% at 30 cycles/mm (Agfa's 105, 99, 90)",
                         got[0], got[1], got[2]))
        }
        // Kodak F-4016 gives T-Max 100 its own curve (D-76), far sharper than
        // Tri-X's: 109% at 5 cycles/mm, 114% at 20 and still 112% at 30.
        do {
            var r = try baseRecipe(film: "kodak_t_max_100")
            r.halationEnabled = true
            let kodak: [(f: Double, response: Double)] = [(5, 109.0), (20, 114.0), (30, 112.0)]
            let got = try kodak.map { try response(r, at: $0.f) }
            check(zip(got, kodak).allSatisfy { abs($0 - $1.response) < 5 },
                  String(format: "kodak_t_max_100: response %.0f%% at 5, %.0f%% at 20, %.0f%% at 30 cycles/mm (Kodak's 109, 114, 112)",
                         got[0], got[1], got[2]))
        }
        // Kodak F-4001 gives T-Max P3200 its own curve (D-76, tungsten): 111%
        // at 5 cycles/mm, 99% at 20, 88% at 30. Delta 3200, for which Ilford
        // publishes none, takes it too (its class's Kodak film), so on its own
        // curve's slope it should come out the same.
        for film in ["kodak_t_max_p3200", "ilford_delta_3200"] {
            var r = try baseRecipe(film: film)
            r.halationEnabled = true
            let kodak: [(f: Double, response: Double)] = [(5, 111.0), (20, 99.0), (30, 88.0)]
            let got = try kodak.map { try response(r, at: $0.f) }
            check(zip(got, kodak).allSatisfy { abs($0 - $1.response) < 5 },
                  String(format: "%@: response %.0f%% at 5, %.0f%% at 20, %.0f%% at 30 cycles/mm (Kodak's P3200 111, 99, 88)",
                         film, got[0], got[1], got[2]))
        }
        // Kodak H-1-5222 gives Double-X its own curve (D-96, tungsten): a broad
        // edge-effect hump, 126% at 5 cycles/mm, falling to 92% at 20 and 68%
        // at 30, which takes the scatter's tail as well as its core.
        do {
            var r = try baseRecipe(film: "kodak_double_x_5222")
            r.halationEnabled = true
            let kodak: [(f: Double, response: Double)] = [(5, 126.0), (20, 92.5), (30, 67.8)]
            let got = try kodak.map { try response(r, at: $0.f) }
            check(zip(got, kodak).allSatisfy { abs($0 - $1.response) < 5 },
                  String(format: "kodak_double_x_5222: response %.0f%% at 5, %.0f%% at 20, %.0f%% at 30 cycles/mm (Kodak's 126, 92, 68)",
                         got[0], got[1], got[2]))
        }
        // Agfa's own 1995 sheets give APX 100 and 400 their curves (the 1998
        // range sheet repeats APX 100's for APX 400); Fujifilm publishes none
        // for Acros II, which takes T-Max 100's, whose resolving power it has.
        for (film, points, whose) in [
            ("agfa_apx_100", [(5.0, 112.0), (20.0, 95.0), (30.0, 79.0)], "Agfa's"),
            ("agfa_apx_400", [(5.0, 107.0), (20.0, 83.0), (30.0, 65.0)], "Agfa's"),
            ("fujifilm_neopan_100_acros_ii", [(5.0, 109.0), (20.0, 114.0), (30.0, 112.0)], "T-Max 100's"),
        ] {
            var r = try baseRecipe(film: film)
            r.halationEnabled = true
            let got = try points.map { try response(r, at: $0.0) }
            check(zip(got, points).allSatisfy { abs($0 - $1.1) < 5 },
                  String(format: "%@: response %.0f%% at 5, %.0f%% at 20, %.0f%% at 30 cycles/mm (%@ %.0f, %.0f, %.0f)",
                         film, got[0], got[1], got[2], whose, points[0].1, points[1].1, points[2].1))
        }

        // Fujifilm measures no edge effect for Provia 400X (AF3-0213E). On
        // 100F's couplers and its own steeper curve it read 200% at 10
        // cycles/mm two stops down, a bright rim along dark mid-tone edges.
        print("Provia 400X is as sharp as Fujifilm measures it")
        var provia = try baseRecipe(film: "fujifilm_provia_400x")
        provia.halationEnabled = true
        let fuji: [(f: Double, response: Double)] = [(5, 100.6), (10, 92.2), (20, 73.9)]
        let atGrey = try fuji.map { try response(provia, at: $0.f) }
        check(zip(atGrey, fuji).allSatisfy { abs($0 - $1.response) < 6 },
              String(format: "Provia 400X: response %.0f%% at 5, %.0f%% at 10, %.0f%% at 20 cycles/mm (Fujifilm's 101, 92, 74)",
                     atGrey[0], atGrey[1], atGrey[2]))
        let down = try [5.0, 10, 15].map { try response(provia, at: $0, offset: -0.6) }
        check(down.allSatisfy { $0 < 104 },
              String(format: "Provia 400X two stops down: %.0f%% at 5, %.0f%% at 10, %.0f%% at 15 cycles/mm, no edge rim",
                     down[0], down[1], down[2]))
        renderer.setImage(chart, width: w, height: h)
    }
    // A colour negative on the silver paper is neutral too, and on the silver
    // print film.
    for print in [paper, "ilford_multigrade_fb_classic", "kodak_2302"] {
        var r = try baseRecipe(film: "kodak_portra_400")
        r.printStock = print
        let worst = try render(renderer, r).map { simd_length(SIMD2(lab($0).y, lab($0).z)) }.max() ?? .infinity
        check(worst < 0.1, String(format: "Portra 400 on %@: worst pixel chroma %.3f", print, worst))
    }

    // On colour paper there is no table entry for a silver negative; the
    // solved filtration has to print its mid-grey neutral.
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
    for film in bw {
        var r = try baseRecipe(film: film)
        r.printStock = "kodak_portra_endura"
        let g = lab(try render(renderer, r)[mid])
        check(abs(g.y) < 0.5 && abs(g.z) < 0.5,
              String(format: "%@ on Portra Endura: mid-grey a* %+.2f b* %+.2f", film, g.y, g.z))
    }

    // Panchromatic, and bluer than the eye: an unfiltered silver film renders
    // a blue sky lighter and a red darker than their luminance, which is
    // what yellow and red filters are for. Two patches of equal luminance.
    // HARMAN plots Delta 3200 as sensitive at 670 nm as at 550 (the same
    // spectrogram in its 2002, 2010 and 2018 sheets, and Delta 400's in
    // 2018), so it sees red further than the eye does: there the red patch
    // prints the lighter.
    let y = RenderSetupBuilder.midgrayValue
    let redPatch = SIMD3<Float>(0.8, 0.1, 0.1), bluePatch = SIMD3<Float>(0.1, 0.2, 0.8)
    func scaled(_ c: SIMD3<Float>) -> SIMD3<Float> { c * (y / simd_dot(c, SIMD3(0.2627, 0.6780, 0.0593))) }
    let rr = scaled(redPatch), bb = scaled(bluePatch)
    renderer.setImage([rr.x, rr.y, rr.z, 1, bb.x, bb.y, bb.z, 1], width: 2, height: 1)
    let redder: Set<String> = ["ilford_delta_3200"]
    for film in bw {
        let out = try render(renderer, try baseRecipe(film: film)).map { lab($0).x }
        check(redder.contains(film) ? out[0] > out[1] + 2 : out[1] > out[0] + 2,
              String(format: "%@: equal-luminance blue prints L* %.1f, red L* %.1f", film, out[1], out[0]))
    }

    // A colour outside the xy triangle (negative Z: demosaicing noise in a
    // deep red shadow, here the inside of an ear) once landed on the
    // LUT's clamped edge, and Tri-X printed it lighter than the skin around
    // it. Scaled up five stops so the difference shows: it must not print
    // lighter than the same red brought inside the triangle (its negative
    // component taken off, at the same luminance). On most films that red
    // prints darker than a grey of its luminance; Acros II sees red up to 650
    // nm about as strongly as green, and prints it a little lighter.
    let ear = SIMD3<Float>(0.0131, 0.0004, -0.0024) * 32
    let earLuminance = simd_dot(ear, SIMD3(0.2627, 0.6780, 0.0593))
    var inside = simd_max(ear, SIMD3<Float>(repeating: 0))
    inside *= earLuminance / simd_dot(inside, SIMD3(0.2627, 0.6780, 0.0593))
    renderer.setImage([ear.x, ear.y, ear.z, 1, inside.x, inside.y, inside.z, 1,
                       earLuminance, earLuminance, earLuminance, 1], width: 3, height: 1)
    for film in bw {
        let out = try render(renderer, try baseRecipe(film: film)).map { lab($0).x }
        check(out[0] < out[1] + 2,
              String(format: "%@: a chromaticity outside the triangle prints L* %.1f, the same red inside it %.1f, a grey of its luminance %.1f",
                     film, out[0], out[1], out[2]))
    }

    // Camera filters. Exposure opens up by the filter factor, so a grey card
    // prints the same through every one; a red filter lightens red and
    // darkens blue, a blue filter the reverse.
    renderer.setImage([y, y, y, 1, rr.x, rr.y, rr.z, 1, bb.x, bb.y, bb.z, 1], width: 3, height: 1)
    for film in bw {
        var r = try baseRecipe(film: film)
        let plain = try render(renderer, r).map { lab($0).x }
        var greys: [Float] = []
        for filter in try PackLibrary.shared.pack(film).lensFilters ?? [] {
            r.lensFilter = filter.id
            let out = try render(renderer, r).map { lab($0).x }
            greys.append(abs(out[0] - plain[0]))
            if filter.id == "red" {
                check(out[1] > plain[1] + 3 && out[2] < plain[2] - 3,
                      String(format: "%@ through red: red L* %.1f -> %.1f, blue %.1f -> %.1f", film, plain[1], out[1], plain[2], out[2]))
            }
            if filter.id == "blue" {
                check(out[1] < plain[1] - 3 && out[2] > plain[2] + 3,
                      String(format: "%@ through blue: red L* %.1f -> %.1f, blue %.1f -> %.1f", film, plain[1], out[1], plain[2], out[2]))
            }
        }
        check(greys.count == 5 && (greys.max() ?? 1) < 0.5,
              String(format: "%@: a grey card prints within %.2f L* through all %d filters", film, greys.max() ?? 0, greys.count))
    }
    // Kodak F-4017's daylight filter factors for Tri-X 400: No. 8 yellow 2,
    // No. 25 red 8, No. 47 blue 6. (No. 58 green: 6; the model gives 9.9.)
    let factors = Dictionary(uniqueKeysWithValues: (try PackLibrary.shared.pack("kodak_tri_x_400").lensFilters ?? []).map { ($0.id, $0.factor) })
    check(abs((factors["red"] ?? 0) / 8 - 1) < 0.15 && abs((factors["blue"] ?? 0) / 6 - 1) < 0.15
          && abs((factors["yellow"] ?? 0) / 2 - 1) < 0.25,
          String(format: "Tri-X filter factors: yellow %.1f (Kodak 2), red %.1f (8), blue %.1f (6)",
                 factors["yellow"] ?? 0, factors["red"] ?? 0, factors["blue"] ?? 0))
    // Fujifilm AF3-608E's daylight factors for Neopan 1600: No. 8 yellow 2,
    // No. 21 orange 4 (the app's orange is the deeper No. 22), No. 25 red 8.
    let neopan = Dictionary(uniqueKeysWithValues: (try PackLibrary.shared.pack("fujifilm_neopan_1600").lensFilters ?? []).map { ($0.id, $0.factor) })
    check(abs((neopan["red"] ?? 0) / 8 - 1) < 0.15 && abs((neopan["yellow"] ?? 0) / 2 - 1) < 0.35
          && (neopan["orange"] ?? 0) > 4,
          String(format: "Neopan 1600 filter factors: yellow %.1f (Fujifilm 2), orange %.1f (No. 21: 4), red %.1f (8)",
                 neopan["yellow"] ?? 0, neopan["orange"] ?? 0, neopan["red"] ?? 0))

    // Grain sized to the datasheet, every stock: diffuse RMS granularity
    // through a 48 um aperture, at the density the sheet reads it at — a
    // visual density of 1.0 over the minimum (Fujifilm, Agfa; Kodak's colour
    // negatives through their Print Grain Index), a gross visual 1.0 (Kodak's
    // slides), a net silver density of 1.0 (black-and-white); see
    // tools/bake/grain.py. A flat field of the neutral that develops to it,
    // read off the developed negative and averaged over squares of the
    // aperture's area, at 6 um pixels; the records weighted by how much
    // each moves the visual density there.
    for entry in PackLibrary.shared.filmStocks {
        let pack = try PackLibrary.shared.pack(entry.stock)
        guard let sheet = pack.defaults.grain?.sheet else { check(false, "\(entry.stock) has no grain"); continue }
        let v = RenderSetupBuilder.midgrayValue * pow(10, Float(sheet.logExposure))
        let side = 6000, rows = 288
        renderer.setImage([Float](repeating: v, count: side * rows * 4).enumerated().map { $0.offset % 4 == 3 ? 1 : $0.element },
                          width: side, height: rows)
        var r = try baseRecipe(film: entry.stock)
        r.grainEnabled = true
        _ = try render(renderer, r)
        let negative = renderer.readTap("cmy_film")!
        let pitch = Renderer.pixelSizeUm(width: side, height: rows,
                                         frame: try PackLibrary.shared.pack(r.filmStock).frame(r.filmFormat))
        let box = max(Int((sqrt(Float.pi) * 24 / pitch).rounded()), 1)
        var variance = 0.0
        var densities = [Double](repeating: 0, count: 3)
        for c in 0..<3 {
            var means: [Double] = []
            var y0 = 0
            while y0 + box <= rows {
                var x0 = 0
                while x0 + box <= side {
                    var sum = 0.0
                    for yy in y0..<(y0 + box) { for xx in x0..<(x0 + box) { sum += Double(negative[(yy * side + xx) * 4 + c]) } }
                    means.append(sum / Double(box * box))
                    x0 += box
                }
                y0 += box
            }
            let mean = means.reduce(0, +) / Double(means.count)
            densities[c] = mean
            // the box is not exactly the aperture's area: granularity goes as 1/sqrt(area)
            let sd = sqrt(means.map { ($0 - mean) * ($0 - mean) }.reduce(0, +) / Double(means.count - 1))
                * Double(Float(box) * pitch) / Double(sqrt(Float.pi) * 24)
            variance += pow(sheet.weights[c] * sd, 2)
        }
        let granularity = 1000 * sqrt(variance)
        check(abs(granularity - sheet.rms) < 0.1 * sheet.rms,
              String(format: "%@: RMS granularity %.1f at %@ density 1.0 (sheet %.1f; densities %.2f %.2f %.2f, the bake's %.2f %.2f %.2f)",
                     entry.stock, granularity, sheet.basis, sheet.rms, densities[0], densities[1], densities[2],
                     sheet.point[0], sheet.point[1], sheet.point[2]))
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("colour films take warming, cooling and conversion filters")
do {
    // Kodak's Wratten 81C, 82A, 82C, 85 and 85B and Tiffen's 812, read off
    // their makers' transmission curves, on every colour film. One filter
    // factor opens up for the green-sensitive layer: the 81C, 812 and 82A by
    // about half a stop (each is rated a third), the 82C by about three
    // quarters, the 85 and 85B, which pass under half the green, by about one
    // (their rated two thirds is a meter's reading).
    let colour = PackLibrary.shared.filmStocks.filter { $0.channelModel != "bw" }.map(\.stock)
    for film in colour {
        let filters = try PackLibrary.shared.pack(film).lensFilters ?? []
        let opened = Dictionary(uniqueKeysWithValues: filters.map { ($0.id, log2($0.factor)) })
        let third = ["81c", "812", "82a"].allSatisfy { (0.3...0.7).contains(opened[$0] ?? 0) }
        let twoThirds = (0.6...1.0).contains(opened["82c"] ?? 0)
            && ["85", "85b"].allSatisfy { (0.7...1.4).contains(opened[$0] ?? 0) }
        check(filters.map(\.id) == ["81c", "812", "82a", "82c", "85", "85b"] && third && twoThirds,
              String(format: "%@: %@, opened %@ stops", film, filters.map(\.name).joined(separator: ", "),
                     filters.map { String(format: "%.2f", log2($0.factor)) }.joined(separator: ", ")))
    }

    // On a slide a grey card keeps its lightness while it warms: the 81C a
    // plain amber, the 812 with half the yellow and nearer pink, as the two
    // look on film. Not on Polaroid's prints: Polacolor's own green layer
    // leaves the 812 no pinker than the 81C, and the black-and-white ones take
    // the black-and-white filters.
    let slides = PackLibrary.shared.filmStocks.filter { $0.type == "positive" && !$0.isInstantPrint }.map(\.stock)
    let g = RenderSetupBuilder.midgrayValue
    renderer.setImage([g, g, g, 1], width: 1, height: 1)
    func hue(_ c: SIMD3<Float>) -> Float { atan2(c.z, c.y) * 180 / .pi }
    for film in slides {
        var r = try baseRecipe(film: film)
        let plain = lab(try render(renderer, r)[0])
        var casts: [String: SIMD3<Float>] = [:]
        for f in ["81c", "812"] {
            r.lensFilter = f
            casts[f] = lab(try render(renderer, r)[0]) - plain
        }
        let amber = casts["81c"] ?? .zero, pinker = casts["812"] ?? .zero
        check(abs(amber.x) < 2 && abs(pinker.x) < 2 && amber.z > 7 && pinker.z > 3 && pinker.z < amber.z
              && hue(amber) > hue(pinker) + 5,
              String(format: "%@: a grey through the 81C a* %+.1f b* %+.1f, through the 812 a* %+.1f b* %+.1f, %.0f° nearer pink; L* within %.1f",
                     film, amber.y, amber.z, pinker.y, pinker.z, hue(amber) - hue(pinker),
                     max(abs(amber.x), abs(pinker.x))))
        // The 82A and 82C cool it as the 81C warms it: the 82C about as far as
        // the 81C goes, the 82A under half as far (Kodak's curves shift a
        // lamp -19 and -48 mired, the 81C +35), and it keeps its lightness.
        for f in ["82a", "82c"] {
            r.lensFilter = f
            casts[f] = lab(try render(renderer, r)[0]) - plain
        }
        let cooler = casts["82a"] ?? .zero, coolest = casts["82c"] ?? .zero
        check(cooler.z < -3 && (0.3...0.6).contains(cooler.z / coolest.z) && (0.8...1.5).contains(-coolest.z / amber.z)
              && abs(cooler.x) < 2.5 && abs(coolest.x) < 2.5,
              String(format: "%@: a grey through the 82A a* %+.1f b* %+.1f, through the 82C a* %+.1f b* %+.1f (the 81C's b* %+.1f); L* within %.1f",
                     film, cooler.y, cooler.z, coolest.y, coolest.z, amber.z, max(abs(cooler.x), abs(coolest.x))))
    }

    // A tungsten film, balanced for a 3200 K lamp, prints daylight blue. The 85
    // and 85B cut the blue and some of the green before the film's layers see
    // them: rated 5500 K to 3400 K and to 3200 K, as Kodak measures them to
    // about 3300 K and 2800 K. Through the 85B a daylight grey then prints warm,
    // through the 85 (Kodak's pick for these stocks) cool, and on the VISION3
    // stocks nearer neutral; what remains a lab takes out in printing. Their
    // factor and the print time are set in daylight, so through the 85B the
    // daylight grey prints about as light as the film prints a grey in its own
    // light: set in the film's own light it printed 5 to 7 L* light. (As the
    // print time balances the three layers' exposure, not lightness, the 85B's
    // warmth leaves it a little lighter, the 85's coolness a little darker.)
    // A daylight grey as Film reference
    // presents it to a tungsten film is D55 read against the film's own light:
    // its XYZ through the film's RGB-to-XYZ, inverted.
    let tungsten = PackLibrary.shared.filmStocks
        .filter { $0.channelModel != "bw" && (try? PackLibrary.shared.pack($0.stock).referenceIlluminant) == "BB3200" }
        .map(\.stock)
    check(Set(tungsten) == ["kodak_vision3_200t", "kodak_vision3_500t", "kodak_exr_200t", "fujifilm_eterna_500t",
                            "fujifilm_eterna_vivid_160t", "kodak_5251_50t"],
          "the tungsten stocks are balanced for a 3200 K lamp, as their sheets are: " + tungsten.sorted().joined(separator: ", "))
    // A light the decode did not know would decode as D55, its default.
    let lights = Set(PackLibrary.shared.filmStocks.compactMap { try? PackLibrary.shared.pack($0.stock).referenceIlluminant })
    check(lights.allSatisfy { $0 == "D55" || RawLoader.referenceChromaticity($0) != nil || RawLoader.referenceTemperature($0) != 5503 },
          "every film's light is one Film reference decodes for: " + lights.sorted().joined(separator: ", "))
    for film in tungsten {
        var r = try baseRecipe(film: film)
        renderer.setImage([g, g, g, 1], width: 1, height: 1)
        let balanced = lab(try render(renderer, r)[0])
        let x: Float = 0.33242, y: Float = 0.34743
        let blue = try PackLibrary.shared.pack(film).rgbToXYZMatrix.inverse * (SIMD3(x / y, 1, (1 - x - y) / y) * g)
        renderer.setImage([blue.x, blue.y, blue.z, 1], width: 1, height: 1)
        let bare = lab(try render(renderer, r)[0]) - balanced
        r.lensFilter = "85b"
        let b85b = lab(try render(renderer, r)[0]) - balanced
        r.lensFilter = "85"
        let b85 = lab(try render(renderer, r)[0]) - balanced
        let cast = { (c: SIMD3<Float>) in (c.y * c.y + c.z * c.z).squareRoot() }
        let tinted = bare.z < -10 && b85b.z > 2 && b85.z < 0 && max(cast(b85b), cast(b85)) < 0.7 * cast(bare)
        let asLight = abs(b85b.x) < 2.5
        check(tinted && asLight,
              String(format: "%@ in daylight: a* %+.1f b* %+.1f bare, a* %+.1f b* %+.1f L* %+.1f through the 85B, a* %+.1f b* %+.1f L* %+.1f through the 85, against its own light",
                     film, bare.y, bare.z, b85b.y, b85b.z, b85b.x, b85.y, b85.z, b85.x))
        // Under a lamp warmer than its own, the film prints a grey warm. The
        // 82A takes a 3000 K lamp to 3200 K (Tiffen's rating), and the 82C,
        // twice the 82A (Fujifilm's LBB-4 against LBB-2), a 2800 K one:
        // through each the grey prints near neutral. The lamps are the
        // Planckian 3000 K and 2800 K, read against the film's own light as
        // daylight is above.
        for (filter, kelvin, x, y) in [("82a", 3000, Float(0.43693), Float(0.40408)),
                                       ("82c", 2800, Float(0.45186), Float(0.40863))] {
            var lamp = try baseRecipe(film: film)
            let warm = try PackLibrary.shared.pack(film).rgbToXYZMatrix.inverse * (SIMD3(x / y, 1, (1 - x - y) / y) * g)
            renderer.setImage([warm.x, warm.y, warm.z, 1], width: 1, height: 1)
            let underLamp = lab(try render(renderer, lamp)[0]) - balanced
            lamp.lensFilter = filter
            let through = lab(try render(renderer, lamp)[0]) - balanced
            check(underLamp.z > 3 && abs(through.z) < 3 && cast(through) < 0.4 * cast(underLamp) && abs(through.x) < 3,
                  String(format: "%@ under a %d K lamp: a* %+.1f b* %+.1f bare, a* %+.1f b* %+.1f L* %+.1f through the %@, against its own light",
                         film, kelvin, underLamp.y, underLamp.z, through.y, through.z, through.x, filter.uppercased()))
        }
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("slides, and the negatives whose sheets plot an MTF, are as sharp as their sheets, and grey")
// Each slide's scatter and spreading inhibition are fitted to its datasheet's
// MTF (tools/bake/slide_mtf.py), and so are those of the colour negatives
// whose sheets plot one (Vericolor III, EXR 50D and 200T), one stop under
// mid-grey: the green layer's
// density modulation for a small sinusoidal exposure against a large-area
// step of the same size. Deeper down the edge effect must not run away — on
// agx's couplers Provia 400X read 200% at 10 cycles/mm two stops down — and
// every slide's grey wedge must view grey.
do {
    let sheets: [(film: String, mtf: [Double])] = [      // 5, 10, 20, 30 cycles/mm, green
        ("fujifilm_provia_100f", [115, 113, 92, 70]), ("fujifilm_provia_400x", [101, 92, 74, 61]),
        ("fujifilm_astia_100f", [102, 93, 74, 58]),
        ("fujifilm_velvia_50", [117, 122, 105, 81]), ("fujifilm_velvia_100", [109, 106, 84, 66]),
        ("kodak_ektachrome_100", [97, 91, 81, 63]),
        ("kodak_elite_chrome_extra_color_100", [105, 103, 85, 69]), ("kodak_elite_chrome_200", [93, 78, 64, 53]),
        ("kodak_kodachrome_25", [131, 138, 110, 79]),
        ("kodak_kodachrome_64", [119, 123, 93, 69]), ("kodak_kodachrome_200", [119, 123, 93, 69]),
        ("kodak_vericolor_iii_160", [114, 114, 95, 76]),
        ("kodak_exr_50d", [103, 106, 102, 93]), ("kodak_exr_200t", [106, 109, 109, 92]),
        // the BBC's film-only measurement, one curve for the film (kodak_1962_sheets.negative_mtf)
        ("kodak_5251_50t", [93, 85, 58, 35]),
    ]
    let frequencies = [5.0, 10, 20, 30]
    let side = 6048, rows = 8, m = 0.02
    let pitchMM = Double(Renderer.pixelSizeUm(width: side, height: rows, format: .thirtyFiveMM)) / 1000
    func green(_ r: Recipe, ev: Double, _ pattern: (Int) -> Double) throws -> [Double] {
        var px = [Float](repeating: 1, count: side * rows * 4)
        for x in 0..<side {
            let v = RenderSetupBuilder.midgrayValue * Float(pow(2, ev) * pow(10, pattern(x)))
            for yy in 0..<rows { let o = (yy * side + x) * 4; px[o] = v; px[o + 1] = v; px[o + 2] = v }
        }
        renderer.setImage(px, width: side, height: rows)
        _ = try render(renderer, r)
        let density = renderer.readTap("cmy_film")!
        return (0..<side).map { Double(density[((rows / 2) * side + $0) * 4 + 1]) }
    }
    func responses(_ r: Recipe, ev: Double) throws -> [Double] {
        let large = abs(try green(r, ev: ev) { _ in m }[side / 2] - green(r, ev: ev) { _ in -m }[side / 2]) / 2
        return try frequencies.map { f in
            let w = 2 * Double.pi * f * pitchMM
            let l = try green(r, ev: ev) { m * sin(w * (Double($0) + 0.5)) }
            let span = (side / 5)..<(4 * side / 5)
            let mean = span.map { l[$0] }.reduce(0, +) / Double(span.count)
            var s = 0.0, c = 0.0, s2 = 0.0, c2 = 0.0
            for x in span {
                let a = w * (Double(x) + 0.5)
                s += (l[x] - mean) * sin(a); c += (l[x] - mean) * cos(a); s2 += sin(a) * sin(a); c2 += cos(a) * cos(a)
            }
            return 100 * hypot(s / s2, c / c2) / large
        }
    }
    for (film, sheet) in sheets {
        var r = try baseRecipe(film: film)
        r.halationEnabled = true          // the scatter lives in the halation stage
        let got = try responses(r, ev: -1)
        check(zip(got, sheet).allSatisfy { abs($0 - $1) < 6 },
              String(format: "%@ one stop down: %.0f%%, %.0f%%, %.0f%%, %.0f%% at 5, 10, 20, 30 cycles/mm (sheet %.0f, %.0f, %.0f, %.0f)",
                     film, got[0], got[1], got[2], got[3], sheet[0], sheet[1], sheet[2], sheet[3]))
        let deeper = try [-2.0, -3].map { try responses(r, ev: $0) }
        let rise = deeper.flatMap { zip($0, got).map { $0 - $1 } }.max() ?? .infinity
        check(rise < 20, String(format: "%@ two and three stops down: at most %+.0f points over one stop down", film, rise))
    }
    let wedge: [Float] = [-3, -2, -1, 0, 1, 2]
    renderer.setImage(greyWedge(wedge), width: wedge.count, height: 1)
    // Astia 100F's sheet draws green 0.03-0.07 below red where the density is
    // 2 to 3, and three stops down its grey views a* -3.1 as drawn. A motion
    // picture print film runs a little off grey at its ends in agx's model
    // (VISION3's greys reach b* +5 two stops over on 2383, +8.6 on F-CP 3519,
    // whose curves print highlights warmer): EXR's go at most 1.5 further from
    // grey on their own print film, F-CP 3519, than agx's own VISION3 of the
    // same balance prints on it (EXR 200T b* 9.7, VISION3 200T 8.6). Kisner's
    // paper draws 5251's blue layer steeper than its green and red where
    // mid-grey prints (0.59 a decade against 0.56 and 0.54; 1962, Fig. 2), and
    // on its own print film, 5385, its grey runs b* -4.1 a stop over mid-grey
    // as drawn (on 2383 within VISION3 200T's own, |a*| 5.0 and |b*| 6.1
    // against 5.2 and 5.3).
    // Kodak's ELITE Chrome slides view blue as drawn (`slidesAsDrawn`, above):
    // Extra Color to b* -11.3, 200 to -7.9, from three stops under to two over.
    let drawn: [String: Float] = ["fujifilm_astia_100f": 3.5, "kodak_5251_50t": 4.5]
        .merging(slidesAsDrawn.mapValues { max($0.a, $0.b) }) { a, _ in a }
    let sister = ["kodak_exr_50d": "kodak_vision3_50d", "kodak_exr_200t": "kodak_vision3_200t"]
    func worst(_ film: String, on paper: String? = nil) throws -> (a: Float, b: Float) {
        var r = try baseRecipe(film: film)
        if let paper { r.printStock = paper }
        let out = try render(renderer, r).map(lab)
        return (out.map { abs($0.y) }.max() ?? .infinity, out.map { abs($0.z) }.max() ?? .infinity)
    }
    for (film, _) in sheets {
        let (a, b) = try worst(film)
        var limitA = drawn[film] ?? 3, limitB = drawn[film] ?? 3
        if let s = sister[film] {
            let v = try worst(s, on: try PackLibrary.shared.pack(film).targetPrint)
            limitA = max(limitA, v.a + 1.5)
            limitB = max(limitB, v.b + 1.5)
        }
        check(a < limitA && b < limitB,
              String(format: "%@: grey from -3 to +2 stops within |a*| %.1f |b*| %.1f%@", film, a, b,
                     sister[film].map { String(format: " (%@'s limits %.1f, %.1f)", $0, limitA, limitB) } ?? ""))
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("colour negatives built from datasheets print a full, grey range")
// Each one's mid-grey is placed on its own sheet (metered at its rating, at
// camera stop 0, or a decade over its speed point), and its filtration solved
// so mid-grey prints grey. Reala 500D, metered at EI 500 on its sheet's axis,
// once printed every shadow at L* 27: the axis does not place that rating.
do {
    let negatives = ["fujifilm_superia_1600", "fujifilm_superia_reala_100", "agfa_optima_ii_100", "agfa_portrait_xps_160",
                     "fujifilm_eterna_vivid_160t", "fujifilm_eterna_500t", "fujifilm_reala_500d", "kodak_royal_gold_100",
                     "kodak_vericolor_iii_160", "konica_centuria_super_100", "konica_centuria_super_1600",
                     "konica_impresa_50", "harman_phoenix_200"]
    let wedge: [Float] = [-3, -2, -1, 0, 1, 2]
    renderer.setImage(greyWedge(wedge), width: wedge.count, height: 1)
    for film in negatives {
        let out = try render(renderer, try baseRecipe(film: film)).map(lab)
        let rising = zip(out, out.dropFirst()).allSatisfy { $0.x < $1.x }
        check(rising && out[0].x < 15 && out[5].x > 75 && abs(out[3].y) < 1 && abs(out[3].z) < 1,
              String(format: "%@: L* %.0f to %.0f from -3 to +2 stops, mid-grey a* %+.1f b* %+.1f",
                     film, out[0].x, out[5].x, out[3].y, out[3].z))
    }
    // HARMAN Phoenix 200 runs without DIR couplers (its curves are too steep
    // for agx's), and without an orange mask needs about twice the usual
    // yellow: the bake solves its filtration for every colour paper, where the
    // engine's own solve, started at agx's default, misses it on most.
    let phoenix = try PackLibrary.shared.pack("harman_phoenix_200")
    check(phoenix.defaults.dirCouplers == nil, "harman_phoenix_200 carries no DIR couplers")
    for entry in PackLibrary.shared.printStocks where entry.channelModel != "bw" {
        var r = try baseRecipe(film: "harman_phoenix_200")
        r.printStock = entry.stock
        let grey = try render(renderer, r).map(lab)[3]
        check(abs(grey.y) < 1 && abs(grey.z) < 1,
              String(format: "harman_phoenix_200 on %@: mid-grey a* %+.1f b* %+.1f", entry.stock, grey.y, grey.z))
    }
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("the motion picture print films built here print any negative's greys; Fujifilm's less chroma than 2383")
// F-CP 3519, F-CP 3510 and ETERNA-CP 3513DI, built from their own sheets, and
// Kodak's 5385 of 1962, from the paper that introduced it
// (tools/bake/build_print_profiles.py), placed as agx places 2383, print a
// full grey range with mid-grey neutral by the engine's own solve. Fujifilm's
// dyes absorb more outside their bands than 2383's, so the same negative
// prints with less chroma: 0.8-0.9 of 2383's on these patches.
do {
    let prints = ["fujifilm_fcp_3519", "fujifilm_fcp_3510", "fujifilm_eterna_cp_3513di"]
    let wedge: [Float] = [-3, -2, -1, 0, 1, 2]
    renderer.setImage(greyWedge(wedge), width: wedge.count, height: 1)
    for paper in prints + ["kodak_5385"] {
        let entry = PackLibrary.shared.printStocks.first { $0.stock == paper }
        check(entry?.isMotionPicture == true, "\(paper) is a motion picture print stock")
        for film in ["kodak_vision3_250d", "kodak_vision3_500t", "fujifilm_eterna_500t", "kodak_exr_200t",
                     "kodak_5251_50t"] {
            var r = try baseRecipe(film: film)
            r.printStock = paper
            let out = try render(renderer, r).map(lab)
            let rising = zip(out, out.dropFirst()).allSatisfy { $0.x < $1.x }
            check(rising && out[0].x < 15 && out[5].x > 72 && abs(out[3].y) < 1 && abs(out[3].z) < 1,
                  String(format: "%@ on %@: L* %.0f to %.0f from -3 to +2 stops, mid-grey a* %+.1f b* %+.1f",
                         film, paper, out[0].x, out[5].x, out[3].y, out[3].z))
        }
    }
    // Skin, sky, foliage, and a red, green and blue, in the working space.
    let colours: [SIMD3<Float>] = [SIMD3(0.40, 0.25, 0.18), SIMD3(0.15, 0.22, 0.35), SIMD3(0.10, 0.17, 0.06),
                                   SIMD3(0.42, 0.08, 0.06), SIMD3(0.08, 0.30, 0.10), SIMD3(0.06, 0.08, 0.35)]
    var px = [Float]()
    for c in colours { px += [c.x, c.y, c.z, 1] }
    renderer.setImage(px, width: colours.count, height: 1)
    func chroma(_ paper: String) throws -> Float {
        var r = try baseRecipe(film: "kodak_vision3_250d")
        r.printStock = paper
        let out = try render(renderer, r).map(lab)
        return out.map { hypot($0.y, $0.z) }.reduce(0, +) / Float(out.count)
    }
    let kodak = try chroma("kodak_2383")
    for paper in prints {
        let ratio = try chroma(paper) / kodak
        check(ratio > 0.75 && ratio < 0.95,
              String(format: "Vision3 250D on %@: %.2f of the chroma it prints on 2383", paper, ratio))
    }
    let ratio5385 = try chroma("kodak_5385") / kodak
    check(ratio5385 > 0.6 && ratio5385 < 1.3,
          String(format: "Vision3 250D on kodak_5385: %.2f of the chroma it prints on 2383", ratio5385))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("the Fujifilm papers built here print any negative's greys, their blacks as Fujifilm aims them")
// Crystal Archive Type CA, DP II and Maxima (tools/bake/build_paper_profiles.py)
// print a full grey range with mid-grey neutral by the bake's solved
// filtration. One curve shape, DP II's, scaled to each paper's D-max aim:
// Type CA's black is the lightest, Maxima's the deepest.
do {
    let papers = ["fujifilm_crystal_archive_type_ca", "fujifilm_crystal_archive_dpii", "fujifilm_crystal_archive_maxima"]
    let wedge: [Float] = [-3, -2, -1, 0, 1, 2, -12]
    renderer.setImage(greyWedge(wedge), width: wedge.count, height: 1)
    var blacks = [Float]()
    for paper in papers {
        for film in ["kodak_portra_400", "kodak_ektar_100", "fujifilm_pro_400h", "kodak_gold_200"] {
            var r = try baseRecipe(film: film)
            r.printStock = paper
            let out = try render(renderer, r).map(lab)
            let rising = zip(out.prefix(6), out.prefix(6).dropFirst()).allSatisfy { $0.x < $1.x }
            check(rising && out[0].x < 20 && out[5].x > 70 && abs(out[3].y) < 1 && abs(out[3].z) < 1,
                  String(format: "%@ on %@: L* %.0f to %.0f from -3 to +2 stops, mid-grey a* %+.1f b* %+.1f",
                         film, paper, out[0].x, out[5].x, out[3].y, out[3].z))
            if film == "kodak_portra_400" { blacks.append(out[6].x) }
        }
    }
    check(blacks[0] > blacks[1] + 0.5 && blacks[1] > blacks[2] + 0.3,
          String(format: "Portra 400's black prints L* %.1f on Type CA, %.1f on DP II, %.1f on Maxima",
                 blacks[0], blacks[1], blacks[2]))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("bloom and glow land on the print where the light is")
do {
    // A bright square on a dark ground. Glow's effects run in Core Image on
    // the renderer's own texture; a round trip through Core Image can flip an
    // image, and the sizes must be fractions of the frame, not pixels.
    func scene(_ w: Int, _ h: Int) -> [Float] {
        var px = [Float](repeating: 0, count: w * h * 4)
        for i in 0..<(w * h) { px[i * 4] = 0.03; px[i * 4 + 1] = 0.03; px[i * 4 + 2] = 0.03; px[i * 4 + 3] = 1 }
        let x0 = w / 5, y0 = h / 5, side = w / 40
        for y in y0..<(y0 + side) { for x in x0..<(x0 + side) {
            let o = (y * w + x) * 4
            px[o] = 40; px[o + 1] = 40; px[o + 2] = 40
        }}
        return px
    }
    func luminance(_ out: [SIMD3<Float>], _ w: Int, _ x: Int, _ y: Int) -> Float {
        simd_dot(out[y * w + x], SIMD3(0.2126, 0.7152, 0.0722))
    }
    var bloom = GlowLook.off
    bloom.bloom.enabled = true
    bloom.glow.enabled = true
    var r = Recipe()
    r.autoExposure = false
    r.grainEnabled = false
    r.halationEnabled = false

    let w = 600, h = 400
    renderer.setImage(scene(w, h), width: w, height: h)
    let plain = try render(renderer, r)
    r.effects = .off
    check(try render(renderer, r) == plain, "all effects off renders exactly as no effects")
    r.effects = bloom
    let small = try render(renderer, r)
    var cx = 0.0, cy = 0.0, total = 0.0
    for y in 0..<h { for x in 0..<w {
        let added = Double(luminance(small, w, x, y) - luminance(plain, w, x, y))
        if added > 0 { cx += added * Double(x); cy += added * Double(y); total += added }
    }}
    let centre = (Double(w / 5 + w / 80), Double(h / 5 + w / 80))
    check(total > 0 && abs(cx / total - centre.0) < 3 && abs(cy / total - centre.1) < 3,
          String(format: "the added light is centred on the highlight (%.1f, %.1f), not mirrored (%.0f, %.0f)",
                 cx / total, cy / total, centre.0, centre.1))

    // Three times the size: the same bloom three times as wide.
    let W = w * 3, H = h * 3
    renderer.setImage(scene(W, H), width: W, height: H)
    r.effects = nil
    let plainBig = try render(renderer, r)
    r.effects = bloom
    let big = try render(renderer, r)
    // The bloom's profile beside the square, at distances that scale with
    // the frame (its sigma here is a few pixels), against the strongest it gets.
    var profile: [(Float, Float)] = []
    // (A small pixel x covers big pixels 3x...3x+2, so it is matched with 3x+1.)
    for d in stride(from: 1, through: 10, by: 1) {
        let x = w / 5 + w / 40 + d, y = h / 5 + w / 80
        let a = luminance(small, w, x, y) - luminance(plain, w, x, y)
        let b = luminance(big, W, 3 * x + 1, 3 * y + 1) - luminance(plainBig, W, 3 * x + 1, 3 * y + 1)
        profile.append((a, b))
    }
    let peak = profile.map { max($0.0, $0.1) }.max() ?? 0
    let worst = profile.map { abs($0.0 - $0.1) }.max() ?? .infinity
    check(peak > 0.005 && worst < 0.1 * peak,
          String(format: "a frame three times the size blooms the same: profile within %.1f%% of its peak", 100 * worst / max(peak, 1e-9)))
    renderer.setImage(greyWedge(stops), width: stops.count, height: 1)
}

print("the raw decode keeps the darkest light the sensor recorded")
// Apple subtracts a "shadow bias" (3.0 on Nikon Z, 5.0 on a Leica M) unless
// it is set to none, which put this frame's foliage below zero: no Exposure
// could lift it. On the sensor it sits a median 8 DN over black. Uses a
// sample raw that is not in the repository, so it is skipped without one.
do {
    let sample = URL(fileURLWithPath: "Test Files/Test RAW files/DSC_0871.NEF")
    if FileManager.default.fileExists(atPath: sample.path) {
        let d = try RawLoader.load(url: sample, options: RawLoader.Options(whiteBalance: .daylight, maxDimension: 2000))
        var y: [Float] = []
        for row in (d.height / 10)..<(d.height * 9 / 10) {
            for x in 0..<(d.width / 4) {
                let o = (row * d.width + x) * 4
                y.append(0.2627 * d.pixels[o] + 0.6780 * d.pixels[o + 1] + 0.0593 * d.pixels[o + 2])
            }
        }
        y.sort()
        let below = Float(y.filter { $0 <= 0 }.count) / Float(y.count)
        check(y[y.count / 2] > 0 && below < 0.01,
              String(format: "DSC_0871's dark left side decodes at %.5f, %.2f%% at or below zero", y[y.count / 2], 100 * below))
    } else {
        print("   skip DSC_0871.NEF not present")
    }
}

print("daylight white balances are the CIE daylights, and 3200 K the Planckian 3200 K")
// Core Image reads a temperature with tint 0 as a blackbody, and puts D55 and
// D65 at tint +10. Balanced for "5503 K", a daylight frame decoded green-yellow
// (a* -1.9, b* +1.5 on a mid-grey). Each mode is compared with the same frame
// balanced on the temperature and tint Core Image itself reports for that
// daylight's chromaticity. Same sample raw as above.
do {
    let sample = URL(fileURLWithPath: "Test Files/Test RAW files/DSC_0871.NEF")
    if FileManager.default.fileExists(atPath: sample.path) {
        func meanRatio(_ a: RawLoader.Decoded, _ b: RawLoader.Decoded) -> SIMD3<Double> {
            var sum = SIMD3<Double>(repeating: 0), n = 0.0
            for i in stride(from: 0, to: a.pixels.count, by: 4) {
                let pa = SIMD3(Double(a.pixels[i]), Double(a.pixels[i + 1]), Double(a.pixels[i + 2]))
                let pb = SIMD3(Double(b.pixels[i]), Double(b.pixels[i + 1]), Double(b.pixels[i + 2]))
                guard pa.min() > 0.01, pb.min() > 0.01, pa.max() < 0.9, pb.max() < 0.9 else { continue }
                sum += pa / pb; n += 1
            }
            return sum / max(n, 1)
        }
        for (mode, light, label, temperature, tint) in [
            (RawLoader.WhiteBalance.filmReference, "D55", "Film reference (D55)", 5501.0, 10.01),
            (.daylightD55, "D55", "Daylight D55", 5501.0, 10.01),
            (.daylight, "D55", "Daylight D65", 6503.0, 9.79),
            // The tungsten stocks' 3200 K lamp, the Planckian 3200 K: Core Image's
            // own 3200 K at tint 0 is 14 K off it.
            (.filmReference, "BB3200", "Film reference (3200 K tungsten)", 3186.0, -0.39),
            (.tungsten3200, "D55", "Tungsten 3200 K", 3186.0, -0.39),
        ] {
            let decoded = try RawLoader.load(url: sample, options: RawLoader.Options(whiteBalance: mode, filmReference: light,
                                                                                      maxDimension: 600))
            let reference = try RawLoader.load(url: sample, options: RawLoader.Options(whiteBalance: .custom, temperature: temperature,
                                                                                        tint: tint, maxDimension: 600))
            let r = meanRatio(decoded, reference)
            check(abs(r.x - 1) < 0.002 && abs(r.y - 1) < 0.002 && abs(r.z - 1) < 0.002,
                  String(format: "%@ decodes like %.0f K tint %+.2f: channel ratios %.4f %.4f %.4f",
                         label, temperature, tint, r.x, r.y, r.z))
        }
    } else {
        print("   skip DSC_0871.NEF not present")
    }
}

print("the film decode stays on Core Image's RAW decoder 8 until a newer one is checked")
// macOS 27 offers a decoder version 9 for some cameras but still picks 8 for
// them; set up as the film decode is, 9 decoded them cyan
// (RawLoader.filmDecoderVersion). The first check is a tripwire: it fails the
// day Core Image's default for one of the sample raws (one per camera; not in
// the repository, so skipped without them) passes 8, so a move to 9 is made on
// purpose, with the Windows app's colour measured again. The second runs the
// film decode's setup on each camera's default, and as if the newest version a
// file offers were the default: it has to keep the first, and step back from
// the second to 8, or the newest version before it that the file offers (the
// D700's are 6, 7 and 9), with the decode still linear (choosing a version puts
// its shadow bias back).
do {
    let folder = URL(fileURLWithPath: "Test Files/Test RAW files")
    var cameras: [String: URL] = [:]
    for url in ((try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? [])
        .filter({ RawLoader.isRawFile($0) }).sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
        let tiff = RawLoader.metadata(of: url)?[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        let model = (tiff?[kCGImagePropertyTIFFModel] as? String)?.trimmingCharacters(in: .whitespaces)
            ?? url.lastPathComponent
        if cameras[model] == nil { cameras[model] = url }
    }
    if cameras.isEmpty {
        print("   skip no sample raws present")
    } else {
        let kept = RawLoader.filmDecoderVersion
        let options = RawLoader.Options(whiteBalance: .daylight)
        var defaults: [String] = [], newer: [String] = [], steppedBack: [String] = [], wrong: [String] = []
        for (model, url) in cameras.sorted(by: { $0.key < $1.key }) {
            guard let filter = CIRAWFilter(imageURL: url), let version = RawLoader.number(of: filter.decoderVersion) else {
                wrong.append("\(url.lastPathComponent) does not open"); continue
            }
            let byDefault = filter.decoderVersion
            defaults.append("\(model) \(byDefault.rawValue)")
            if version > kept { newer.append("\(model) (\(url.lastPathComponent)) \(byDefault.rawValue)") }
            RawLoader.configure(filter, options: options)
            if version <= kept, filter.decoderVersion != byDefault {
                wrong.append("\(model) moved from \(byDefault.rawValue) to \(filter.decoderVersion.rawValue)")
            }
            // as if the newest version the file offers were Core Image's default
            guard let newest = filter.supportedDecoderVersions.max(by: {
                      (RawLoader.number(of: $0) ?? 0) < (RawLoader.number(of: $1) ?? 0) }),
                  (RawLoader.number(of: newest) ?? 0) > kept, let fresh = CIRAWFilter(imageURL: url) else { continue }
            fresh.decoderVersion = newest
            RawLoader.configure(fresh, options: options)
            let offered = filter.supportedDecoderVersions.compactMap { RawLoader.number(of: $0) }
            let below = offered.filter { $0 <= kept }.max()
            if let below, RawLoader.number(of: fresh.decoderVersion) == below, fresh.shadowBias == 0,
               fresh.boostShadowAmount == 0 {
                steppedBack.append("\(model) \(newest.rawValue) to \(fresh.decoderVersion.rawValue)")
            } else {
                wrong.append(String(format: "%@ from %@: version %@, shadow bias %.1f, shadow boost %.2f", model,
                                    newest.rawValue, fresh.decoderVersion.rawValue, fresh.shadowBias, fresh.boostShadowAmount))
            }
        }
        check(newer.isEmpty, newer.isEmpty
              ? "Core Image's default RAW decoder is \(kept) or older for every sample camera: \(defaults.joined(separator: ", "))"
              : "Core Image's default RAW decoder is past \(kept) for \(newer.joined(separator: "; ")): check the film decode "
                + "on it, measure the Windows app's colour again, then raise RawLoader.filmDecoderVersion")
        check(wrong.isEmpty, "the film decode keeps Core Image's default where it is \(kept) or older"
              + (steppedBack.isEmpty ? "" : ", and steps back to \(kept) or the newest before it, still linear, where it is newer: "
                 + steppedBack.joined(separator: ", "))
              + (wrong.isEmpty ? "" : ": " + wrong.joined(separator: "; ")))
    }
}

print("exported files decode back to what was rendered")
do {
    let levels: [Float] = [0.01, 0.05, 0.184, 0.5, 0.9]
    var px: [Float] = []
    for l in levels { px += [l, l, l, 1] }
    let linearTwin: [String: CFString] = [
        "sRGB": CGColorSpace.extendedLinearSRGB,
        "Display P3": CGColorSpace.extendedLinearDisplayP3,
        "ITU-R BT.2020": CGColorSpace.extendedLinearITUR_2020,
    ]
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    for (space, twin) in linearTwin.sorted(by: { $0.key < $1.key }) {
        let url = dir.appendingPathComponent("ramp.tif")
        try Exporter.write(linear: px, width: levels.count, height: 1, to: url,
                           format: .tiff16, colorSpace: space)
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
            check(false, "\(space): could not read the export back")
            continue
        }
        var back = [Float](repeating: 0, count: levels.count * 4)
        let context = CGContext(data: &back, width: levels.count, height: 1, bitsPerComponent: 32,
                                bytesPerRow: levels.count * 16, space: CGColorSpace(name: twin)!,
                                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
                                    | CGBitmapInfo.floatComponents.rawValue
                                    | CGBitmapInfo.byteOrder32Little.rawValue)!
        context.draw(image, in: CGRect(x: 0, y: 0, width: levels.count, height: 1))
        let worst = levels.indices.map { abs(log2(back[$0 * 4 + 1] / levels[$0])) }.max() ?? .infinity
        check(worst < 0.02, String(format: "%@ 16-bit TIFF round trip within %.3f stops", space, worst))
    }
}

print("a print's decode near its size: as large, as coloured and as metered as one shrunk from full size")
// The sidebar's and the grid's prints have the RAW decoder make four times
// their size and shrink that (RawLoader.Options.nearSize); shrunk from full
// size, a 45 MP frame held its light over windows 37 pixels wide. One raw per
// camera of the sample raws (not in the repository: skipped without them).
do {
    let folder = URL(fileURLWithPath: "Test Files/Test RAW files")
    var cameras: [String: URL] = [:]
    for url in ((try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? [])
        .filter({ RawLoader.isRawFile($0) }).sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
        let tiff = RawLoader.metadata(of: url)?[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        let model = (tiff?[kCGImagePropertyTIFFModel] as? String)?.trimmingCharacters(in: .whitespaces)
            ?? url.lastPathComponent
        if cameras[model] == nil { cameras[model] = url }
    }
    if cameras.isEmpty {
        print("   skip no sample raws present")
    } else {
        var recipe = Recipe()
        recipe.filmStock = "kodak_portra_400"
        for (model, url) in cameras.sorted(by: { $0.key < $1.key }) {
            for side in [512, 768] {
                let plain = try RawLoader.load(url: url, options: RawLoader.Options(maxDimension: side))
                var options = RawLoader.Options(maxDimension: side)
                options.nearSize = true
                let near = try RawLoader.load(url: url, options: options)
                // the colour of the mid-tones, as the plain decode has them: red and
                // blue over green, compared; the brightness is the metering's to
                // match (the near decode of a Z 7 runs 3-5% darker, metered 0.04 EV up)
                var sum = SIMD3<Double>(repeating: 0), plainSum = SIMD3<Double>(repeating: 0), n = 0.0
                for y in 0..<min(near.height, plain.height) {
                    for x in 0..<min(near.width, plain.width) {
                        let i = (y * plain.width + x) * 4, j = (y * near.width + x) * 4
                        let b = SIMD3(Double(plain.pixels[i]), Double(plain.pixels[i + 1]), Double(plain.pixels[i + 2]))
                        guard b.min() > 0.02, b.max() < 0.8 else { continue }
                        sum += SIMD3(Double(near.pixels[j]), Double(near.pixels[j + 1]), Double(near.pixels[j + 2]))
                        plainSum += b
                        n += 1
                    }
                }
                let redOverGreen = (sum.x / sum.y) / (plainSum.x / plainSum.y)
                let blueOverGreen = (sum.z / sum.y) / (plainSum.z / plainSum.y)
                let ev = try RenderEngine.resolved(recipe, pixels: near.pixels, width: near.width, height: near.height).exposureEV
                    - RenderEngine.resolved(recipe, pixels: plain.pixels, width: plain.width, height: plain.height).exposureEV
                // the plain decode's floor can lose the long side's last pixel (5976 x 768/5976 = 767.99...)
                check(abs(near.width - plain.width) <= 1 && abs(near.height - plain.height) <= 1 && n > 1000
                          && abs(redOverGreen - 1) < 0.015 && abs(blueOverGreen - 1) < 0.015 && abs(ev) < 0.06,
                      String(format: "%@ at %d: %dx%d as %dx%d, red/green %.4f, blue/green %.4f, metered %+.3f EV",
                             model, side, near.width, near.height, plain.width, plain.height, redOverGreen, blueOverGreen, ev))
            }
        }
    }
}

print("an export writes every pixel as one loop over them wrote it")
do {
    let w = 333, h = 211
    var state: UInt32 = 7
    func noise() -> Float { state = state &* 1664525 &+ 1013904223; return Float(state >> 8) / 16777216 }
    var px = [Float](repeating: 1, count: w * h * 4)
    for i in 0..<(w * h) { for c in 0..<3 { px[i * 4 + c] = noise() * 1.4 - 0.2 } }
    func srgb(_ v: Float) -> Float { v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055 }
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-encode-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    for (format, bits) in [(Exporter.Format.png, 8), (.tiff16, 16)] {
        let url = dir.appendingPathComponent("noise.\(format.fileExtension)")
        try Exporter.write(linear: px, width: w, height: h, to: url, format: format, colorSpace: "sRGB")
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil),
              let data = image.dataProvider?.data, let bytes = CFDataGetBytePtr(data) else {
            check(false, "the \(bits)-bit export could not be read back"); continue
        }
        let step = image.bitsPerPixel / 8, row = image.bytesPerRow
        var wrong = 0
        for y in 0..<h { for x in 0..<w { for c in 0..<3 {
            let v = min(max(srgb(max(px[(y * w + x) * 4 + c], 0)), 0), 1)
            let at = bytes + y * row + x * step + c * (bits / 8)
            let got = bits == 8 ? Int(at.pointee)
                : Int(UInt16(at.pointee) | UInt16((at + 1).pointee) << 8)
            if got != (bits == 8 ? Int(UInt8(v * 255 + 0.5)) : Int(UInt16(v * 65535 + 0.5))) { wrong += 1 }
        } } }
        check(wrong == 0, "the \(bits)-bit export: \(wrong) of \(w * h * 3) values unlike one loop's")
    }
}

print("a full-size export prints the same with its decode let go before the render")
// printFullSize decodes in a Core Image context of its own, lets the pixels
// go once uploaded and the renderer before the file is written; the same
// picture made with everything held to the end, through the shared context,
// writes the same bytes. Same sample raw as above.
do {
    let sample = URL(fileURLWithPath: "Test Files/Test RAW files/DSC_0871.NEF")
    if FileManager.default.fileExists(atPath: sample.path) {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-export-\(getpid())")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        var recipe = Recipe()
        recipe.filmStock = "kodak_portra_400"
        var options = RawLoader.Options(maxDimension: 2560)
        let proxy = try RawLoader.load(url: sample, options: options)
        let resolved = try RenderEngine.resolved(recipe, pixels: proxy.pixels, width: proxy.width, height: proxy.height)
        options.maxDimension = nil
        let made = dir.appendingPathComponent("made.tif"), held = dir.appendingPathComponent("held.tif")
        try DocumentModel.printFullSize(sample, options: options, resolved: resolved, to: made, format: .tiff16)
        try autoreleasepool {
            let full = try RawLoader.load(url: sample, options: options)
            let renderer = try Renderer()
            renderer.setImage(full.pixels, width: full.width, height: full.height)
            renderer.grainSeed = Renderer.grainSeed(for: sample)
            _ = try renderer.render(setup: RenderSetupBuilder.build(recipe: resolved, exposureEV: Float(resolved.exposureEV)),
                                    recipe: resolved)
            _ = try Exporter.write(linear: renderer.readLinear()!, width: Int(renderer.outputSize.width),
                                   height: Int(renderer.outputSize.height), to: held, format: .tiff16,
                                   colorSpace: resolved.outputColorSpace, metadata: RawLoader.metadata(of: sample),
                                   provenance: Exporter.Provenance(recipe: resolved))
        }
        check(FileManager.default.contentsEqual(atPath: made.path, andPath: held.path),
              "the export's file is the one made with everything held")
    } else {
        print("   skip DSC_0871.NEF not present")
    }
}

print("a polygon mask: its edge as drawn, and points added on it")
do {
    let shapes: [[CGPoint]] = [
        [(0.35, 0.35), (0.65, 0.35), (0.65, 0.65), (0.35, 0.65)],
        [(0.2, 0.7), (0.5, 0.1), (0.9, 0.6)],
        [(0.1, 0.2), (0.4, 0.35), (0.7, 0.1), (0.9, 0.5), (0.6, 0.55), (0.75, 0.9), (0.4, 0.7), (0.15, 0.85), (0.3, 0.5)],
    ].map { $0.map { CGPoint(x: $0.0, y: $0.1) } }
    let w = 600, h = 400
    func covered(_ points: [CGPoint]) -> [Float] {
        var mask = LocalMask()
        mask.points = points
        mask.feather = 0
        return MaskRasterizer.coverage(of: mask, mapWidth: w, mapHeight: h)
    }
    // The canvas draws the edge through the points in the frame's own
    // coordinates; the mask fills it in the map's. They have to be one line.
    var off = 0, all = 0, through = true
    for points in shapes {
        let outline = MaskRasterizer.polygonOutline(points)
        through = through && points.indices.allSatisfy { outline[$0 * MaskRasterizer.samplesPerSegment] == points[$0] }
        let drawn = CGMutablePath()
        drawn.addLines(between: outline.map { CGPoint(x: $0.x * CGFloat(w), y: $0.y * CGFloat(h)) })
        drawn.closeSubpath()
        let alpha = covered(points)
        for y in 0..<h {
            for x in 0..<w {
                let inside = drawn.contains(CGPoint(x: Double(x) + 0.5, y: Double(y) + 0.5), using: .evenOdd)
                all += 1
                if inside != (alpha[y * w + x] > 0.5) { off += 1 }
            }
        }
    }
    check(through && Double(off) / Double(all) < 0.0005,
          "the line on the canvas goes through every point and is the mask's own edge: \(off) of \(all) pixels on its other side")
    // A point added where one is offered, on the edge, changes the mask less
    // than one on the straight line between the two would.
    var most = 0.0, mostStraight = 0.0
    var middles = true, less = true
    for points in shapes {
        let before = covered(points)
        let area = Double(before.reduce(0, +))
        let offered = MaskRasterizer.polygonMiddles(points)
        middles = middles && offered.count == points.count
        func change(_ point: CGPoint, after i: Int) -> Double {
            var more = points
            more.insert(point, at: i + 1)
            return Double(zip(before, covered(more)).filter { $0 != $1 }.count) / area
        }
        for i in points.indices {
            let next = points[(i + 1) % points.count]
            let onEdge = change(offered[i], after: i)
            let onLine = change(CGPoint(x: (points[i].x + next.x) / 2, y: (points[i].y + next.y) / 2), after: i)
            less = less && onEdge < onLine
            most = max(most, onEdge)
            mostStraight = max(mostStraight, onLine)
        }
    }
    check(middles && less, String(format: "a point added on it changes at most %.1f %% of the mask, on a straight line %.1f %%",
                                  most * 100, mostStraight * 100))
    check(MaskRasterizer.polygonMiddles(Array(shapes[1].prefix(2))).isEmpty, "none offered on fewer than three")
    // Its middle, which carries the whole: inside whatever the shape, even one
    // bent round its centre or crossed over itself, and moving with it exactly.
    let bent: [CGPoint] = [(0.2, 0.2), (0.8, 0.2), (0.8, 0.3), (0.3, 0.32), (0.3, 0.68), (0.8, 0.7), (0.8, 0.8), (0.2, 0.8)]
        .map { CGPoint(x: $0.0, y: $0.1) }
    let crossed: [CGPoint] = [(0.2, 0.2), (0.8, 0.8), (0.8, 0.2), (0.2, 0.8)].map { CGPoint(x: $0.0, y: $0.1) }
    let held = (shapes + [bent, crossed]).allSatisfy { points in
        let middle = MaskRasterizer.polygonCentre(points)
        let edge = CGMutablePath()
        edge.addLines(between: MaskRasterizer.polygonOutline(points))
        edge.closeSubpath()
        let there = MaskRasterizer.polygonCentre(points.map { CGPoint(x: $0.x + 0.125, y: $0.y - 0.25) })
        return edge.contains(middle, using: .evenOdd)
            && abs(there.x - middle.x - 0.125) < 1e-9 && abs(there.y - middle.y + 0.25) < 1e-9
    }
    let square = MaskRasterizer.polygonCentre(shapes[0])
    check(held && hypot(square.x - 0.5, square.y - 0.5) < 1e-9, "its middle is inside it, whatever the shape, and moves with it")
    // Kept and read as before: any number of points is what a mask always held.
    var many = LocalMask()
    many.points = shapes[2]
    let back = try JSONDecoder().decode(LocalMask.self, from: JSONEncoder().encode(many))
    var three = many, oval = many
    three.points = shapes[1]
    oval.shape = .oval
    check(back == many && many.canLosePoint && !three.canLosePoint && !oval.canLosePoint,
          "nine points are saved and read back; points go down to three, and an oval's stay")
}

print("a border round the print: its canvas, its colour, and the picture inside untouched")
do {
    typealias L = PrintBorder.Layout
    func border(_ sides: (Double, Double)?, _ width: Double, _ colour: PrintBorder.Colour = .white) -> PrintBorder {
        PrintBorder(canvas: sides.map { .init(width: $0.0, height: $0.1) }, colour: colour, width: width)
    }
    let layouts: [(String, PrintBorder, (Int, Int, Int?), L)] = [
        ("even", border(nil, 0.05), (6000, 4000, nil), L(width: 6400, height: 4400, pictureWidth: 6000, pictureHeight: 4000, x: 200, y: 200)),
        ("even, upright", border(nil, 0.05), (4000, 6000, nil), L(width: 4400, height: 6400, pictureWidth: 4000, pictureHeight: 6000, x: 200, y: 200)),
        ("square, no width", border((1, 1), 0), (6000, 4000, nil), L(width: 6000, height: 6000, pictureWidth: 6000, pictureHeight: 4000, x: 0, y: 1000)),
        ("4:5", border((4, 5), 0.05), (6000, 4000, nil), L(width: 6400, height: 8000, pictureWidth: 6000, pictureHeight: 4000, x: 200, y: 2000)),
        ("16:9 of an upright", border((16, 9), 0.1), (4000, 6000, nil), L(width: 12089, height: 6800, pictureWidth: 4000, pictureHeight: 6000, x: 4044, y: 400)),
        ("none at all", border(nil, 0), (6000, 4000, nil), L(width: 6000, height: 4000, pictureWidth: 6000, pictureHeight: 4000, x: 0, y: 0)),
        ("even at 2200 px", border(nil, 0.05), (6000, 4000, 2200), L(width: 2200, height: 1513, pictureWidth: 2062, pictureHeight: 1375, x: 69, y: 69)),
        ("square at 1000 px", border((1, 1), 0), (6000, 4000, 1000), L(width: 1000, height: 1000, pictureWidth: 1000, pictureHeight: 667, x: 0, y: 166)),
        ("a long edge it is under", border((1, 1), 0.05), (600, 400, 4000), L(width: 640, height: 640, pictureWidth: 600, pictureHeight: 400, x: 20, y: 120)),
    ]
    var wrong: [String] = []
    for (name, border, of, want) in layouts {
        let got = border.layout(width: of.0, height: of.1, longEdge: of.2)
        if got != want { wrong.append("\(name): \(got)") }
    }
    check(wrong.isEmpty, "the canvas in whole pixels, its long edge the file's, a picture never enlarged"
          + (wrong.isEmpty ? "" : ": " + wrong.joined(separator: "; ")))

    // Every canvas, width, shape and long edge: the proportion held, the
    // border its width on the narrow sides, nothing outside the canvas.
    var tried = 0, off: [String] = []
    for sides in [nil, (1.0, 1.0), (4, 5), (5, 4), (2, 3), (3, 2), (9, 16), (16, 9), (7, 5)] as [(Double, Double)?] {
        for width in [0, 0.013, 0.05, 0.31, 0.5] {
            for (w, h) in [(8256, 5504), (4024, 6048), (2731, 2731), (6048, 2233), (601, 401)] {
                for long in [nil, 2048, 333] as [Int?] {
                    let b = border(sides, width), l = b.layout(width: w, height: h, longEdge: long)
                    tried += 1
                    let left = l.x, right = l.width - l.x - l.pictureWidth
                    let top = l.y, bottom = l.height - l.y - l.pictureHeight
                    // from the longer side, which rounding to a pixel moves least
                    let scale = w >= h ? Double(l.pictureWidth) / Double(w) : Double(l.pictureHeight) / Double(h)
                    let share = width * Double(min(w, h)) * scale
                    var good = min(left, right, top, bottom) >= 0 && abs(left - right) <= 1 && abs(top - bottom) <= 1
                    good = good && abs(Double(min(left, right, top, bottom)) - share) <= 1.5
                    good = good && abs(Double(l.pictureHeight) - Double(h) * scale) <= 1
                    good = good && abs(Double(l.pictureWidth) - Double(w) * scale) <= 1
                    good = good && scale <= 1 && max(l.width, l.height) <= long ?? .max
                    if let sides {
                        // to the pixel of the shorter side
                        let ratio = sides.0 / sides.1, exact = Double(l.height) * ratio
                        good = good && abs(Double(l.width) - exact) <= max(1, ratio) / 2 + 0.5
                    } else {
                        good = good && left == right && top == bottom && left == top
                    }
                    // the canvas drawn on screen is the same shape
                    let shown = b.canvas(of: CGSize(width: w, height: h))
                    let here = Double(shown.width / shown.height), there = Double(l.width) / Double(l.height)
                    good = good && abs(here / there - 1) < 2 / Double(min(l.width, l.height)) + 2e-3
                    if !good { off.append("\(sides.map { "\($0.0):\($0.1)" } ?? "even") \(width) of \(w)x\(h) at \(long.map(String.init) ?? "full"): \(l)") }
                }
            }
        }
    }
    check(off.isEmpty, "\(tried) canvases hold their proportion and the border its width" + (off.isEmpty ? "" : ": " + off.prefix(4).joined(separator: "; ")))
    let huge = border((1, 40), 0.5).layout(width: 11648, height: 8736)
    check(huge.height <= 65_500 && huge.width * huge.height <= 600_000_000, "never larger than a file can be: \(huge.width)x\(huge.height)")

    // The files: what is inside is, sample for sample, the file without one.
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-border-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    func samples(_ url: URL) -> (px: [UInt16], w: Int, h: Int, space: String)? {
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil), let data = image.dataProvider?.data as Data? else { return nil }
        let per = image.bitsPerPixel / image.bitsPerComponent, row = image.bytesPerRow
        var px: [UInt16] = []
        for y in 0..<image.height { for x in 0..<image.width { for c in 0..<3 {
            if image.bitsPerComponent == 16 {
                let o = y * row + (x * per + c) * 2, big = image.bitmapInfo.contains(.byteOrder16Little) == false
                px.append(big ? UInt16(data[o]) << 8 | UInt16(data[o + 1]) : UInt16(data[o + 1]) << 8 | UInt16(data[o]))
            } else { px.append(UInt16(data[y * row + x * per + c])) }
        } } }
        return (px, image.width, image.height, image.colorSpace?.name as String? ?? "")
    }
    let w = 47, h = 31
    var picture = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h { for x in 0..<w { for c in 0..<3 { picture[(y * w + x) * 4 + c] = Float((x * 7 + y * 13 + c * 29) % 101) / 90 } } }
    let red = PrintBorder.Colour(red: 200.0 / 255, green: 40.0 / 255, blue: 30.0 / 255)
    var bad: [String] = []
    for (format, ext, top) in [(Exporter.Format.tiff16, "tif", 65535), (.png, "png", 255)] {
        for space in ["sRGB", "Display P3", "ITU-R BT.2020", "ProPhoto RGB"] {
            let plain = dir.appendingPathComponent("plain.\(ext)"), framed = dir.appendingPathComponent("framed.\(ext)")
            try Exporter.write(linear: picture, width: w, height: h, to: plain, format: format, colorSpace: space)
            for (name, colour) in [("white", PrintBorder.Colour.white), ("black", .black), ("red", red)] {
                let b = border((4, 5), 0.1, colour), l = b.layout(width: w, height: h)
                let said = try Exporter.write(linear: picture, width: w, height: h, to: framed, format: format, colorSpace: space, border: b)
                guard let one = samples(plain), let two = samples(framed) else { bad.append("\(ext) \(space) unread"); continue }
                var inside = true, round = true
                let made = b.components(in: Renderer.cgColorSpace(named: space)).map { Int($0 * Double(top) + 0.5) }
                for y in 0..<two.h { for x in 0..<two.w { for c in 0..<3 {
                    let v = two.px[(y * two.w + x) * 3 + c], px = x - l.x, py = y - l.y
                    if (0..<w).contains(px), (0..<h).contains(py) {
                        if v != one.px[(py * w + px) * 3 + c] { inside = false }
                    } else if Int(v) != made[c] { round = false }
                } } }
                if !inside || !round || two.w != l.width || two.h != l.height || said.width != l.width || said.height != l.height || one.space != two.space {
                    bad.append("\(ext) \(space) \(name): inside \(inside), round it \(round), \(two.w)x\(two.h)")
                }
                if name == "white", made != [top, top, top] { bad.append("white is \(made) in \(space)") }
                if name == "black", made != [0, 0, 0] { bad.append("black is \(made) in \(space)") }
                if name == "red", space == "sRGB", top == 255, made != [200, 40, 30] { bad.append("the red is \(made)") }
                // the same colour in every space: read back through ColorSync
                if name == "red", let back = CGColor(colorSpace: Renderer.cgColorSpace(named: space), components: b.components(in: Renderer.cgColorSpace(named: space)).map { CGFloat($0) } + [1])?
                    .converted(to: CGColorSpace(name: CGColorSpace.sRGB)!, intent: .relativeColorimetric, options: nil)?.components {
                    let far = zip(back, [red.red, red.green, red.blue]).map { abs(Double($0) - $1) }.max() ?? 1
                    if far > 0.004 { bad.append("the red comes back \(far) off from \(space)") }
                }
            }
        }
    }
    check(bad.isEmpty, "TIFF and PNG in every output space: the picture's samples as without a border, the colour exact round them"
          + (bad.isEmpty ? "" : ": " + bad.prefix(5).joined(separator: "; ")))
    let small = dir.appendingPathComponent("small.jpg")
    let said = try Exporter.write(linear: picture, width: w, height: h, to: small, format: .jpeg, colorSpace: "sRGB", longEdge: 40, border: border((1, 1), 0.05))
    let exif = CGImageSourceCreateWithURL(small as CFURL, nil).flatMap { CGImageSourceCopyPropertiesAtIndex($0, 0, nil) as? [CFString: Any] }?[kCGImagePropertyExifDictionary] as? [CFString: Any]
    check(said == (40, 40) && samples(small).map { $0.w == 40 && $0.h == 40 } == true && exif?[kCGImagePropertyExifPixelXDimension] as? Int == 40,
          "a long edge is the whole file's, border and all, and its EXIF says so: \(said.width)x\(said.height)")

    // Settings saved before there were borders, by a later version, or damaged.
    let before = Recipe()
    let text = String(decoding: try JSONEncoder().encode(before), as: UTF8.self)
    var framed = before
    framed.border = border((7, 5), 0.123, red)
    let back = try JSONDecoder().decode(Recipe.self, from: JSONEncoder().encode(framed))
    let bare = try JSONDecoder().decode(PrintBorder.self, from: Data(#"{"later":[1,2],"width":0.2}"#.utf8))
    check(!text.contains("border") && back == framed && bare == PrintBorder(width: 0.2),
          "a recipe without one says nothing of borders, one with it comes back whole, and what is missing is as it starts")
    let odd = PrintBorder(canvas: .init(width: -3, height: 0), width: .nan).layout(width: 600, height: 400)
    check(odd == border(nil, 0.05).layout(width: 600, height: 400), "impossible sides and widths are the standard border")
    check(framed.withoutBorder == before && LookBaker.perPixel(framed) == LookBaker.perPixel(before) && framed.carryingLook().border == nil,
          "no LUT and no newly opened picture takes one along")
}

print("a print exported with a long edge: made smaller in linear light, never enlarged, without ringing")
do {
    let sizes: [(given: (Int, Int, Int?), want: (Int, Int))] = [
        ((8256, 5504, 2048), (2048, 1365)), ((4032, 6048, 2048), (1365, 2048)), ((5000, 5000, 1000), (1000, 1000)),
        ((6000, 4000, 6000), (6000, 4000)), ((6000, 4000, 8000), (6000, 4000)), ((6000, 4000, nil), (6000, 4000)),
        ((3, 1000, 100), (1, 100)),
    ]
    var wrongSizes: [String] = []
    for (given, want) in sizes {
        let got = Resampler.size(width: given.0, height: given.1, longEdge: given.2)
        if got.width != want.0 || got.height != want.1 {
            wrongSizes.append("\(given.0)x\(given.1) at \(given.2.map(String.init) ?? "full size") gave \(got.width)x\(got.height)")
        }
    }
    check(wrongSizes.isEmpty, "the long edge as set, the short edge in proportion, never enlarged"
          + (wrongSizes.isEmpty ? "" : ": " + wrongSizes.joined(separator: "; ")))

    let grey = Resampler.shrink([Float](repeating: 0.18, count: 50 * 30 * 4), width: 50, height: 30, to: (20, 12))
    check(grey.count == 20 * 12 * 4 && grey.allSatisfy { abs($0 - 0.18) < 1e-6 }, "an even grey stays that grey")

    // A dark half and a light one, each with noise, from a hash the Windows
    // port's checks share; the numbers are the reference resampler's
    // (scratch Python, float64), which these must match.
    func noise(_ x: Int, _ y: Int, _ c: Int) -> Float {
        var h = UInt32(truncatingIfNeeded: x &* 73856093) ^ UInt32(truncatingIfNeeded: y &* 19349663)
            ^ UInt32(truncatingIfNeeded: c &* 83492791)
        h ^= h >> 13
        h = h &* 0x5bd1e995
        h ^= h >> 15
        return Float(h & 0xFFFF) / 65535
    }
    let w = 37, h = 23
    var edge = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h {
        for x in 0..<w {
            for c in 0..<3 { edge[(y * w + x) * 4 + c] = (x < 18 ? 0.02 : 0.85) + 0.1 * noise(x, y, c) }
        }
    }
    let size = Resampler.size(width: w, height: h, longEdge: 16)
    let small = Resampler.shrink(edge, width: w, height: h, to: size)
    // Plain loops and short expressions: GitHub's compiler gave up
    // type-checking the closures these were first written with.
    func rgbOf(_ pixels: [Float]) -> [Float] {
        var out: [Float] = []
        for i in 0..<pixels.count where i % 4 != 3 { out.append(pixels[i]) }
        return out
    }
    let smallRGB = rgbOf(small), edgeRGB = rgbOf(edge)
    var sum: Float = 0
    for v in smallRGB { sum += v }
    let reference: [(x: Int, y: Int, rgb: [Float])] = [
        (0, 0, [0.065790, 0.074713, 0.064486]), (7, 4, [0.254365, 0.255605, 0.272681]),
        (8, 5, [0.945933, 0.944476, 0.942113]), (15, 9, [0.881864, 0.890139, 0.900597]),
    ]
    var worst: Float = 0
    for p in reference {
        for c in 0..<3 {
            let got: Float = small[(p.y * size.width + p.x) * 4 + c]
            worst = max(worst, abs(got - p.rgb[c]))
        }
    }
    let sizeRight = size.width == 16 && size.height == 10
    let sumRight = abs(sum - 238.163512) < 1e-3
    check(sizeRight && sumRight && worst < 1e-5,
          String(format: "Lanczos-3 in linear light, as the reference makes it: %dx%d, sum %.6f (238.163512), worst pixel off by %.1e",
                 size.width, size.height, sum, worst))
    let darkest: Float = edgeRGB.min() ?? 0, lightest: Float = edgeRGB.max() ?? 0
    let low: Float = smallRGB.min() ?? 0, high: Float = smallRGB.max() ?? 0
    check(low >= darkest && high <= lightest,
          String(format: "no ringing past the light that was there: %.4f to %.4f in %.4f to %.4f (the bare filter rings to 0.0119)",
                 low, high, darkest, lightest))
    var edgeSum: Float = 0
    for v in edgeRGB { edgeSum += v }
    let meanIn: Float = edgeSum / Float(w * h * 3)
    let meanOut: Float = sum / Float(size.width * size.height * 3)
    check(abs(meanOut - meanIn) < 1e-3, String(format: "the light kept: mean %.5f from %.5f", meanOut, meanIn))

    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-size-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    let url = dir.appendingPathComponent("small.jpg")
    let written = try Exporter.write(linear: [Float](repeating: 0.18, count: 64 * 40 * 4), width: 64, height: 40,
                                     to: url, format: .jpeg, colorSpace: "sRGB", longEdge: 32)
    var fileWidth = 0, fileHeight = 0, exifWidth = 0, exifHeight = 0
    if let source = CGImageSourceCreateWithURL(url as CFURL, nil) {
        if let image = CGImageSourceCreateImageAtIndex(source, 0, nil) {
            fileWidth = image.width
            fileHeight = image.height
        }
        let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any]
        let exif = properties?[kCGImagePropertyExifDictionary] as? [CFString: Any]
        exifWidth = exif?[kCGImagePropertyExifPixelXDimension] as? Int ?? 0
        exifHeight = exif?[kCGImagePropertyExifPixelYDimension] as? Int ?? 0
    }
    let toldRight = written.width == 32 && written.height == 20
    let fileRight = fileWidth == 32 && fileHeight == 20
    let exifRight = exifWidth == 32 && exifHeight == 20
    check(toldRight && fileRight && exifRight,
          "the file is written at the long edge, and its EXIF says so: \(fileWidth)x\(fileHeight)")

    let suite = "flx-checks-export-size-\(getpid())"
    let defaults = UserDefaults(suiteName: suite)!
    defer { defaults.removePersistentDomain(forName: suite) }
    let fresh = ExportSize.current(defaults)
    ExportSize(isFullSize: false, longEdge: 3000).save(defaults)
    let set = ExportSize.current(defaults)
    ExportSize(isFullSize: true, longEdge: 3000).save(defaults)
    let backToFull = ExportSize.current(defaults)
    defaults.set(10, forKey: ExportSize.longEdgeKey)
    let tooSmall = ExportSize.current(defaults)
    let freshRight = fresh == ExportSize(isFullSize: true, longEdge: 2048)
    let setRight = set.limit == 3000
    let backRight = backToFull.limit == nil && backToFull.longEdge == 3000
    let tooSmallRight = tooSmall.longEdge == ExportSize.standardLongEdge
    check(freshRight && setRight && backRight && tooSmallRight,
          "the export size kept between launches: full size first, a long edge set, kept while full size is chosen")

    // Where Export and Export Selected first offer to save (ExportDestination).
    let pictures = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("flx-checks-roll-\(getpid())")
    let own = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("flx-checks-exports-\(getpid())")
    try? FileManager.default.createDirectory(at: own, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: own) }
    let byPicture = ExportDestination.start(for: pictures, defaults) == pictures
        && ExportDestination.current(defaults) == .pictureFolder
    defaults.set(ExportDestination.ownFolder.rawValue, forKey: ExportDestination.key)
    let noneSet = ExportDestination.start(for: pictures, defaults) == pictures
    defaults.set(own.path, forKey: ExportDestination.folderKey)
    let ownSet = ExportDestination.start(for: pictures, defaults)?.path == own.path
    let gone = own.appendingPathComponent("taken away")
    defaults.set(gone.path, forKey: ExportDestination.folderKey)
    let goneFalls = ExportDestination.start(for: pictures, defaults) == pictures
    defaults.set(own.path, forKey: ExportDestination.folderKey)
    defaults.set(ExportDestination.pictureFolder.rawValue, forKey: ExportDestination.key)
    let backToPicture = ExportDestination.start(for: pictures, defaults) == pictures
        && ExportDestination.ownFolder(defaults)?.path == own.path
    check(byPicture && noneSet && ownSet && goneFalls && backToPicture,
          "Export first offers the picture's folder, or a folder of one's own while it is there, kept while the picture's is chosen")

    // The sub-folder it offers there (ExportSubfolder), by its parts.
    let eve = ExportSubfolder.Day(year: 2026, month: 12, day: 24), later = ExportSubfolder.Day(year: 2027, month: 1, day: 5)
    func named(_ parts: String, _ source: String? = "Christmas", shot: ExportSubfolder.Day? = eve, last: ExportSubfolder.Day? = nil, own: String? = "Web",
               camera: ExportCamera = .init(make: "NIKON CORPORATION", model: "NIKON Z f"),
               style: ExportSubfolder.DateStyle = .compact, separator: ExportSubfolder.Separator = .space) -> String {
        var naming = ExportSubfolder.Naming(ExportSubfolder(rawValue: parts))
        naming.source = source.map { URL(fileURLWithPath: "/Pictures/" + $0, isDirectory: true) }
        (naming.shot, naming.last, naming.exported, naming.film, naming.own) = (shot, last, later, "Kodak Portra 400", own)
        (naming.camera, naming.style, naming.separator) = (camera, style, separator)
        return naming.name ?? "none"
    }
    // as 2.5.1's builds kept them, and what each part says
    let each = ["none", "source", "exported", "shot", "shot+source", "film", "name", "make", "model"].map { named($0) }
    check(each == ["none", "Christmas", "20270105", "20261224", "20261224 Christmas", "Kodak Portra 400", "Web", "Nikon", "Z f"]
          && ExportSubfolder.current(defaults) == .none && ExportSubfolder.DateStyle.current(defaults) == .compact
          && ExportSubfolder.Separator.current(defaults) == .space,
          "a sub-folder by each of its parts, none unless set: \(each)")
    let joined = [named("shot+make+model"), named("make+model+shot", style: .dashed, separator: .underscore), named("film+model", separator: .hyphen),
                  named("model+source+name+exported"), named("make+model", camera: .init()), named("shot+model", camera: .init()),
                  named("name+source", "Web")]
    check(joined == ["20261224 Nikon Z f", "Nikon_Z f_2026-12-24", "Kodak Portra 400-Z f", "Z f Christmas Web 20270105", "none",
                     "20261224", "Web"],
          "put together in any order, what is not known or said already left out: \(joined)")
    let kept = ["shot+make+model", "shot+shot+lens+film", "", "none"].map { ExportSubfolder(rawValue: $0).rawValue }
    check(kept == ["shot+make+model", "shot+film", "none", "none"], "kept by its parts, each once, one not known left out: \(kept)")
    var chosen = ExportSubfolder.none, steps: [String] = []
    for edit in [{ $0.add(.model) }, { $0.add(.shot) }, { $0.add(.make) }, { $0.add(.shot) }, { $0.move(.shot, to: 0) },
                 { $0.move(.model, to: 2) }, { $0.move(.shot, to: 9) }, { $0.move(.film, to: 0) }, { $0.remove(.make) }, { $0.remove(.film) },
                 { $0.move(.shot, to: -1) }, { $0.remove(.shot) }, { $0.remove(.model) }] as [(inout ExportSubfolder) -> Void] {
        edit(&chosen)
        steps.append(chosen.rawValue)
    }
    check(steps == ["model", "model+shot", "model+shot+make", "model+shot+make", "shot+model+make", "shot+make+model", "make+model+shot",
                    "make+model+shot", "model+shot", "model+shot", "shot+model", "model", "none"],
          "Settings adds parts, moves them and takes them out: \(steps)")
    let dayTexts = ExportSubfolder.DateStyle.allCases.map { $0.text(later) }
    check(dayTexts == ["20270105", "2027-01-05", "2027_01_05", "270105", "05-01-2027", "05.01.2027", "01-05-2027", "202701"],
          "a day as each format writes it: \(dayTexts)")
    let dated = ["20261224 Christmas", "2026-12-24_Christmas", "261224", "20261225 Boxing Day", "202612241"].map { named("shot+source", $0) }
    check(dated == ["20261224 Christmas", "2026-12-24_Christmas", "261224", "20261224 20261225 Boxing Day", "20261224 202612241"]
          && named("shot+source", shot: nil) == "Christmas" && named("shot+source", nil, style: .dashed) == "2026-12-24"
          && named("shot", shot: nil) == "none" && named("make+source+shot", "20261224 Christmas") == "Nikon 20261224 Christmas",
          "a date the folder's name begins with is not said twice, and one not known is left out: \(dated)")
    let monthly = ["Christmas", "202612 Christmas", "20261224 Christmas", "26.12.2026 Christmas", "202611 Autumn"]
        .map { named("shot+source", $0, style: .month) }
    check(monthly == ["202612 Christmas", "202612 Christmas", "20261224 Christmas", "26.12.2026 Christmas", "202612 202611 Autumn"]
          && named("shot+source", "202612 Christmas") == "20261224 202612 Christmas"
          && named("shot+exported+model", style: .month) == "202612 202701 Z f",
          "by the month alone, which any day of it says, and which says no day: \(monthly)")
    let after = ExportSubfolder.Day(year: 2026, month: 12, day: 26)
    let spans = [named("shot+last", last: after), named("shot+name+last+model", last: after, own: "to"),
                 named("shot+name+last+model", last: eve, own: "to"), named("name+shot+last", last: eve), named("last+make", last: after),
                 named("shot+last+source", "20261224 Christmas", last: after), named("shot+last+source", "20261224 Christmas", last: eve),
                 named("shot+name+last", last: after, own: "to", style: .month), named("exported+shot+last", last: later),
                 named("shot+last+exported", last: later), named("shot+name+last", shot: nil, own: "to")]
    check(spans == ["20261224 20261226", "20261224 to 20261226 Z f", "20261224 Z f", "Web 20261224", "20261226 Nikon",
                    "20261224 20261226 20261224 Christmas", "20261224 Christmas", "202612", "20270105 20261224 20270105",
                    "20261224 20270105", "none"],
          "from the first day to the last, said whole, or as one day without the words between: \(spans)")
    // Cameras as they write themselves, the names the port gives them too.
    let cameras = [("NIKON CORPORATION", "NIKON Z 7"), ("Canon", "Canon EOS R5"), ("SONY", "ILCE-7M4"), ("FUJIFILM", "X-T5"),
                   ("RICOH IMAGING COMPANY, LTD.  ", "RICOH GR IIIx      "), ("RICOH IMAGING COMPANY, LTD.", "PENTAX K-3 Mark III"),
                   ("Leica Camera AG", "LEICA M (Typ 240)"), ("LEICA CAMERA AG", "LEICA Q3"), ("OM Digital Solutions", "OM-1"),
                   ("OLYMPUS IMAGING CORP.", "E-M5"), ("Panasonic", "DC-S9"), ("Apple", "iPhone 17 Pro"), ("", "Apple iPhone 15 Pro 24mm"),
                   ("", "iPhone 15"), ("EASTMAN KODAK COMPANY", "KODAK EASYSHARE Z981"), ("Minolta Co., Ltd.", "DiMAGE 7"),
                   ("Phase One A/S", "IQ4 150MP"), ("Hasselblad", "X2D 100C"), ("Acme", "Acme One"), ("Acme", ""), ("", "\0")]
        .map { ExportCamera(make: $0.0, model: $0.1) }.map { "\($0.brand ?? "-")|\($0.model ?? "-")" }
    check(cameras == ["Nikon|Z 7", "Canon|EOS R5", "Sony|ILCE-7M4", "Fujifilm|X-T5", "Ricoh|GR IIIx", "Pentax|K-3 Mark III",
                      "Leica|M (Typ 240)", "Leica|Q3", "OM System|OM-1", "Olympus|E-M5", "Panasonic|DC-S9", "Apple|iPhone 17 Pro",
                      "Apple|iPhone 15 Pro", "Apple|iPhone 15", "Kodak|EASYSHARE Z981", "Minolta|DiMAGE 7", "Phase One|IQ4 150MP",
                      "Hasselblad|X2D 100C", "Acme|One", "Acme|-", "-|-"],
          "a camera's brand and model as people name them: \(cameras)")
    // A clip's header: Nikon's own block, and an EXIF block, either byte order.
    func be(_ n: Int, _ length: Int) -> [UInt8] { (0..<length).reversed().map { UInt8(n >> ($0 * 8) & 255) } }
    func text(_ s: String, _ length: Int) -> [UInt8] { Array(s.utf8) + [UInt8](repeating: 0, count: length - s.utf8.count) }
    let nctg = Data(text("....NCTG", 8) + be(1, 4) + be(2, 2) + be(18, 2) + text("NIKON CORPORATION", 18)
                    + be(2, 4) + be(2, 2) + be(16, 2) + text("NIKON Z f", 16) + be(3, 4))
    func exif(little: Bool) -> Data {
        func n(_ v: Int, _ length: Int) -> [UInt8] { little ? be(v, length).reversed() : be(v, length) }
        let tiff = text(little ? "II" : "MM", 2) + n(42, 2) + n(8, 4) + n(2, 2)
            + n(271, 2) + n(2, 2) + n(10, 4) + n(38, 4) + n(272, 2) + n(2, 2) + n(7, 4) + n(48, 4) + n(0, 4)
            + text("Panasonic", 10) + text("DC-S1H", 7)
        return Data(text("junk", 5) + text("Exif", 6) + text("Exif", 6) + tiff)
    }
    let read = [ExportCamera.nikon(nctg), ExportCamera.exif(exif(little: true)), ExportCamera.exif(exif(little: false))]
        .map { "\($0?.make ?? "-")|\($0?.model ?? "-")" }
    let cut = (0..<nctg.count).allSatisfy { ExportCamera.nikon(nctg.prefix($0)).map { $0.make == "NIKON CORPORATION" } ?? true }
        && (0..<exif(little: true).count).allSatisfy { ExportCamera.exif(exif(little: true).prefix($0)) == nil }
    check(read == ["NIKON CORPORATION|NIKON Z f", "Panasonic|DC-S1H", "Panasonic|DC-S1H"] && cut,
          "a clip's camera from Nikon's block or an EXIF block, and none from one cut short: \(read)")
    let usable = ["Web / 2048", " .hidden. ", "a:b\\c*d?e\"f<g>h|i", "Ausflüge été", "Con", "lpt1.old", "Contax", "..", "  ", ""].map { ExportSubfolder.usable($0) ?? "none" }
    check(usable == ["Web - 2048", "hidden", "a-b-c-d-e-f-g-h-i", "Ausflüge été", "_Con", "_lpt1.old", "Contax", "none", "none", "none"],
          "names as a Mac and Windows can both have them, never a way out of the folder: \(usable)")
}

print("the preview's decode keeps to the light that was there")
do {
    // A dark frame with a bright block and a line of one pixel: Lanczos rang
    // below the dark beside them, a negative exposure the film printed black.
    let w = 400, h = 300
    var px = [Float](repeating: 0, count: w * h * 4)
    for y in 0..<h {
        for x in 0..<w {
            let lit = (x >= 150 && x < 250 && y >= 100 && y < 200) || x == 320
            for c in 0..<3 { px[(y * w + x) * 4 + c] = lit ? 1.0 : 0.02 }
            px[(y * w + x) * 4 + 3] = 1
        }
    }
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("flx-checks-decode-\(getpid())")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    let url = dir.appendingPathComponent("edge.tif")
    try Exporter.write(linear: px, width: w, height: h, to: url, format: .tiff16, colorSpace: "sRGB")
    let full = try RawLoader.load(url: url, options: RawLoader.Options(maxDimension: nil))
    let small = try RawLoader.load(url: url, options: RawLoader.Options(maxDimension: 97))
    // Plain loops: GitHub's compiler gives up on chains of closures.
    func range(_ d: RawLoader.Decoded) -> (low: Float, high: Float) {
        var low = Float.infinity, high = -Float.infinity
        for i in 0..<d.pixels.count where i % 4 != 3 {
            low = min(low, d.pixels[i])
            high = max(high, d.pixels[i])
        }
        return (low, high)
    }
    let whole = range(full), shrunk = range(small)
    let within = shrunk.low >= whole.low - 1e-4 && shrunk.high <= whole.high + 1e-4
    check(small.width == 97 && within,
          String(format: "at %dx%d, %.4f to %.4f, within the full size's %.4f to %.4f", small.width, small.height,
                 shrunk.low, shrunk.high, whole.low, whole.high))
    // and Lanczos still shrinks it: the line, a pixel at full size, shows
    var line: Float = 0
    for y in 0..<small.height {
        for x in 76...79 { line = max(line, small.pixels[(y * small.width + x) * 4 + 1]) }
    }
    check(line > whole.low + 0.05, String(format: "the line of one pixel still shows: %.4f over %.4f", line, whole.low))

    // A decode ahead is rendered in bands, asked between each whether to go
    // on: the same pixels as one render, and it can be stopped.
    var asked = 0
    let banded = try RawLoader.load(url: url, options: RawLoader.Options(maxDimension: 97), between: {
        asked += 1
        return true
    })
    let same = banded.width == small.width && banded.height == small.height && banded.pixels == small.pixels
    check(same && asked == 4, "a decode in four bands is the same as in one, pixel for pixel (asked \(asked) times)")
    var stoppedAt = 0
    var threw = false
    do {
        _ = try RawLoader.load(url: url, options: RawLoader.Options(maxDimension: 97), between: {
            stoppedAt += 1
            return stoppedAt < 3
        })
    } catch is CancellationError {
        threw = true
    }
    check(threw && stoppedAt == 3, "and stops at the band it is told to")
}

print("a picture gets the least colour noise reduction that does what Apple's does")
do {
    // As measured: a Lumix S9 at ISO 4000, a Leica M at 800, a D700 at 1600,
    // and a picture Apple's amount takes nothing from.
    let amounts: [Float] = [0.05, 0.1, 0.2, 0.3, 0.5]
    let s9 = RawLoader.leastNoiseReduction(amounts: amounts, noise: [0.011, 0.010, 0.010, 0.010, 0.010], without: 0.080)
    let leica = RawLoader.leastNoiseReduction(amounts: amounts, noise: [0.047, 0.047, 0.018, 0.0054, 0.005], without: 0.047)
    let d700 = RawLoader.leastNoiseReduction(amounts: amounts, noise: [0.229, 0.229, 0.107, 0.093, 0.026], without: 0.229)
    let clean = RawLoader.leastNoiseReduction(amounts: amounts, noise: [0.02, 0.02, 0.02, 0.02, 0.02], without: 0.02)
    check(s9 == 0.05 && leica == 0.3 && d700 == 0.5 && clean == 0.05,
          "0.05 where that is all it takes, 0.3 or Apple's 0.5 where less leaves the noise (\(s9), \(leica), \(d700), \(clean))")

    // The measure: noise of a known size in red and blue, the same in every
    // block whatever its light, and read from the right decode of several.
    func flat(_ spread: Float) -> CIImage {
        let w = 480, h = 420
        var px = [Float](repeating: 1, count: w * h * 4)
        for y in 0..<h {
            for x in 0..<w {
                let level: Float = x < w / 2 ? 0.1 : 0.4
                let sign: Float = (x + y) % 2 == 0 ? 1 : -1
                let i = (y * w + x) * 4
                px[i] = level * (1 + sign * spread)
                px[i + 1] = level
                px[i + 2] = level * (1 - sign * spread)
            }
        }
        let data = px.withUnsafeBufferPointer { Data(buffer: $0) }
        return CIImage(bitmapData: data, bytesPerRow: w * 16, size: CGSize(width: w, height: h), format: .RGBAf,
                       colorSpace: RawLoader.workingColorSpace)
    }
    let context = CIContext(options: RawLoader.contextOptions)
    let measured = RawLoader.colourNoise(in: [flat(0.2), flat(0.05), flat(0)], context: context) ?? []
    check(measured.count == 3 && abs(measured[0] - 0.2) < 0.005 && abs(measured[1] - 0.05) < 0.002 && measured[2] < 1e-4,
          "the colour noise measured is the noise put in, decode by decode: \(measured.map { String(format: "%.4f", $0) })")
    let small = CIImage(color: .gray).cropped(to: CGRect(x: 0, y: 0, width: 300, height: 300))
    check(RawLoader.colourNoise(in: [small], context: context) == nil, "a picture too small to measure is left alone")

    // On the sample raws, one per camera from ISO 800 and one below it: never
    // more than Apple's amount, nothing changed below ISO 800, and the filter
    // handed back as it came. (Not in the repository: skipped without them.)
    let folder = URL(fileURLWithPath: "Test Files/Test RAW files")
    var chosen: [String: URL] = [:]
    for url in ((try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? [])
        .filter({ RawLoader.isRawFile($0) }).sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
        let properties = RawLoader.metadata(of: url)
        let tiff = properties?[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        let exif = properties?[kCGImagePropertyExifDictionary] as? [CFString: Any]
        guard let iso = (exif?[kCGImagePropertyExifISOSpeedRatings] as? [NSNumber])?.first?.doubleValue else { continue }
        let model = (tiff?[kCGImagePropertyTIFFModel] as? String)?.trimmingCharacters(in: .whitespaces) ?? "?"
        let key = model + (iso >= RawLoader.measuredFromISO ? " from ISO 800" : " below")
        if chosen[key] == nil { chosen[key] = url }
    }
    if chosen.isEmpty { print("   skip no sample raws present") }
    var told: [String] = [], wrong: [String] = []
    for (key, url) in chosen.sorted(by: { $0.key < $1.key }) {
        guard let filter = CIRAWFilter(imageURL: url) else { continue }
        let apples = filter.colorNoiseReductionAmount, sharpness = filter.sharpnessAmount
        let amount = RawLoader.colourNoiseReduction(of: filter, url: url, context: context)
        if key.hasSuffix("from ISO 800") { told.append("\(key.replacingOccurrences(of: " from ISO 800", with: "")) \(amount)") }
        if amount > apples || (key.hasSuffix("below") && amount != apples)
            || filter.colorNoiseReductionAmount != apples || filter.sharpnessAmount != sharpness {
            wrong.append("\(key) \(url.lastPathComponent): \(amount) of \(apples)")
        }
    }
    if !chosen.isEmpty {
        check(wrong.isEmpty, wrong.isEmpty ? "never more than Apple's, and Apple's own below ISO 800: \(told.joined(separator: ", "))"
              : "wrong amounts: \(wrong.joined(separator: "; "))")
    }
}

print("a decode ahead waits for a slider to pause, and stops when no longer wanted")
do {
    let gate = AheadGate()
    let first = gate.issue()
    let idle = gate.proceed(first)
    gate.set(rendering: true)
    gate.hurry(first)
    let hurried = gate.proceed(first)
    let second = gate.issue()
    let hurriedStill = gate.proceed(first)
    gate.set(rendering: false)
    let next = gate.proceed(second)
    gate.dropAll()
    let dropped = !gate.proceed(second)
    check(idle && hurried && hurriedStill && next && dropped,
          "goes on when idle; a step waiting for one never holds or stops it; dropped, it stops")
    // An edit's frame just now: the next band waits until it is half a second old.
    let third = gate.issue()
    gate.set(lastFrame: Date())
    let start = Date()
    let went = gate.proceed(third)
    let waited = Date().timeIntervalSince(start)
    check(went && waited >= 0.45 && waited < 5, String(format: "waits after an edit's frame: %.2f s", waited))
}

print("the print is turned, mirrored, levelled and cropped as it is, pixel for pixel")
do {
    // Lopsided in every direction, so a turn or a mirror the wrong way shows.
    // The expressions here are kept short: GitHub's older compiler gave up
    // type-checking the long ones.
    let w = 48, h = 32
    var px = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h { for x in 0..<w {
        let o = (y * w + x) * 4
        let fx = Float(x) / Float(w), fy = Float(y) / Float(h)
        px[o] = 0.04 + 0.4 * fx
        px[o + 1] = 0.04 + 0.3 * fy
        px[o + 2] = 0.06 + 0.3 * fx * fy
    }}
    renderer.setImage(px, width: w, height: h)
    let plain = try baseRecipe(film: "kodak_portra_400")
    let base = try render(renderer, plain)
    func shaped(_ recipe: Recipe? = nil, _ edit: (inout FrameGeometry, CGSize) -> Void) throws
        -> (pixels: [SIMD3<Float>], width: Int, height: Int) {
        var r = recipe ?? plain
        var g = r.geometry
        edit(&g, g.turnedSize(width: Double(w), height: Double(h)))
        r.geometry = g
        let out = try render(renderer, r)
        return (out, Int(renderer.outputSize.width), Int(renderer.outputSize.height))
    }
    /// Whether the print `p`, `pw` x `ph`, holds at each pixel the pixel of
    /// `q`, `qw` wide, that `from` names: pixels moved, none changed.
    func moved(_ p: [SIMD3<Float>], _ pw: Int, _ ph: Int, from q: [SIMD3<Float>], _ qw: Int,
               _ from: (Int, Int) -> (Int, Int)) -> Bool {
        for y in 0..<ph {
            for x in 0..<pw {
                let (qx, qy) = from(x, y)
                if p[y * pw + x] != q[qy * qw + qx] { return false }
            }
        }
        return true
    }

    var turned4 = FrameGeometry.identity
    for _ in 0..<4 { turned4.turn(clockwise: true) }
    var mirrored2 = FrameGeometry.identity
    mirrored2.flip(horizontal: true)
    mirrored2.flip(horizontal: true)
    var none = plain
    none.geometry = turned4
    check(none.frameGeometry == nil && turned4 == .identity && mirrored2 == .identity,
          "four quarter turns, or two mirrors, are no change at all, and are stored as none")

    let right = try shaped { g, _ in g.turn(clockwise: true) }
    let rightTurned = moved(right.pixels, h, w, from: base, w) { x, y in (y, h - 1 - x) }
    check(right.width == h && right.height == w && rightTurned,
          "a quarter turn to the right is the frame turned, exactly (\(right.width)x\(right.height))")
    let left = try shaped { g, _ in g.turn(clockwise: false) }
    check(moved(left.pixels, h, w, from: base, w) { x, y in (w - 1 - y, x) }, "and to the left")
    let across = try shaped { g, _ in g.flip(horizontal: true) }
    check(moved(across.pixels, w, h, from: base, w) { x, y in (w - 1 - x, y) }, "a mirror left to right is exact")
    let down = try shaped { g, _ in g.turn(clockwise: true); g.flip(horizontal: false) }
    check(moved(down.pixels, h, w, from: base, w) { x, y in (w - 1 - y, h - 1 - x) },
          "and top to bottom, of the turned frame")

    // A burn on the frame's left side stays on it: turned, the print is the
    // unturned print turned, burn and all.
    var burn = LocalMask()
    burn.shape = .polygon
    burn.points = [CGPoint(x: 0, y: 0), CGPoint(x: 0.3, y: 0), CGPoint(x: 0.3, y: 1), CGPoint(x: 0, y: 1)]
    burn.stops = 1
    var burnRecipe = plain
    burnRecipe.masks = [burn]
    renderer.setDodgeBurnMap(MaskRasterizer.rasterize(masks: [burn], width: w, height: h))
    let burnt = try render(renderer, burnRecipe)
    let burntRight = try shaped(burnRecipe) { g, _ in g.turn(clockwise: true) }
    renderer.clearDodgeBurn()
    let middle = w * (h / 2)
    let darker = burnt[middle + 2].y < base[middle + 2].y
    let untouched = burnt[middle + w - 3] == base[middle + w - 3]
    check(darker && untouched, "(the burn darkens the frame's left side, and only that)")
    check(moved(burntRight.pixels, h, w, from: burnt, w) { x, y in (y, h - 1 - x) },
          "a burn stays where it was drawn on the frame: turned, the print is the burnt print turned")

    let crop = CGRect(x: 10, y: 6, width: 20, height: 14)
    let cut = try shaped { g, f in g.setAspect(.free, frame: f); g.setCrop(crop, frame: f) }
    let cropped = moved(cut.pixels, 20, 14, from: base, w) { x, y in (10 + x, 6 + y) }
    check(cut.width == 20 && cut.height == 14 && cropped,
          "a crop is those pixels of the print, at their own size (\(cut.width)x\(cut.height))")

    let developed = renderer.readTap("cmy_film")!
    let level = try shaped { g, _ in g.setStraighten(9) }
    let map = GeometryMap(FrameGeometry(straighten: 9), sourceWidth: w, sourceHeight: h)
    let largest = FrameGeometry.largestCentred(ratio: Double(w) / Double(h), frame: CGSize(width: w, height: h),
                                               degrees: 9)
    // Every pixel's centre at least half a pixel inside the levelled frame.
    var inside = true
    for y in 0..<level.height {
        for x in 0..<level.width {
            let s = CGPoint(x: Double(x) + 0.5, y: Double(y) + 0.5).applying(map.outputToSource)
            let margin: CGFloat = min(min(s.x, s.y), min(CGFloat(w) - s.x, CGFloat(h) - s.y))
            if margin < 0.5 { inside = false }
        }
    }
    let largestWidth = Int(largest.width), largestHeight = Int(largest.height)
    let wideEnough = (largestWidth - 2...largestWidth).contains(level.width)
    let tallEnough = (largestHeight - 2...largestHeight).contains(level.height)
    check(wideEnough && tallEnough && inside,
          "levelled 9°, the print is the largest crop of the frame's shape inside the picture, " +
          "nothing empty (\(level.width)x\(level.height))")
    // The developed negative, sampled where each levelled pixel comes from as
    // apply_geometry does: Catmull-Rom, kept within the four nearest pixels.
    let shapedNegative = renderer.readTap("shaped_cmy")!
    func weights(_ t: Float) -> [Float] {
        let t2 = t * t, t3 = t2 * t
        let w0: Float = (2 * t2 - t3 - t) / 2
        let w1: Float = (3 * t3 - 5 * t2 + 2) / 2
        let w2: Float = (4 * t2 - 3 * t3 + t) / 2
        let w3: Float = (t3 - t2) / 2
        return [w0, w1, w2, w3]
    }
    func density(_ x: Int, _ y: Int) -> SIMD3<Float> {
        let o = (min(max(y, 0), h - 1) * w + min(max(x, 0), w - 1)) * 4
        return SIMD3(developed[o], developed[o + 1], developed[o + 2])
    }
    var worst: Float = 0
    for y in 0..<level.height {
        for x in 0..<level.width {
            let s = CGPoint(x: Double(x) + 0.5, y: Double(y) + 0.5).applying(map.outputToSource)
            let px = Float(s.x) - 0.5, py = Float(s.y) - 0.5
            let fx = Int(px.rounded(.down)), fy = Int(py.rounded(.down))
            let wx = weights(px - Float(fx)), wy = weights(py - Float(fy))
            var want = SIMD3<Float>.zero
            for j in 0..<4 {
                for i in 0..<4 {
                    let weight: Float = wx[i] * wy[j]
                    want += weight * density(fx - 1 + i, fy - 1 + j)
                }
            }
            let a = density(fx, fy), b = density(fx + 1, fy), c = density(fx, fy + 1), d = density(fx + 1, fy + 1)
            let lowest = simd_min(simd_min(a, b), simd_min(c, d))
            let highest = simd_max(simd_max(a, b), simd_max(c, d))
            want = simd_clamp(want, lowest, highest)
            let o = (y * level.width + x) * 4
            let got = SIMD3<Float>(shapedNegative[o], shapedNegative[o + 1], shapedNegative[o + 2])
            let scale = simd_max(abs(want), SIMD3<Float>(repeating: 1e-3))
            let error: SIMD3<Float> = abs(got - want) / scale
            worst = max(worst, error.max())
        }
    }
    check(worst < 1e-4, String(format: "and the negative it is printed from is the frame's, levelled, within %.4f%%",
                               worst * 100))
    var whole = plain
    whole.geometry = FrameGeometry(straighten: 9)
    _ = try renderer.render(setup: try RenderSetupBuilder.build(recipe: whole), recipe: whole, wholeFrame: true)
    let screen = renderer.makeDisplayImage(colorSpaceName: "sRGB")!
    let bytes = CFDataGetBytePtr(screen.dataProvider!.data)!
    let centre = ((h / 2) * w + w / 2) * 4 + 3
    let emptyCorner = bytes[3] == 0, fullCentre = bytes[centre] == 255
    check(screen.width == w && screen.alphaInfo == .premultipliedFirst && emptyCorner && fullCentre,
          "drawing the crop, the whole frame shows, its corners empty where levelling leaves them")
}

print("levelled, the print's grain is drawn on its own pixels")
do {
    // A flat grey, so nothing but the grain varies. Levelled 2.5°, the print's
    // pixels fall at every position between the frame's; grain drawn on the
    // frame and levelled with it came out 37% weaker halfway between pixels
    // than on them, a faint grid every 23 pixels.
    let w = 1200, h = 800
    var px = [Float](repeating: 1, count: w * h * 4)
    for i in 0..<(w * h) { px[i * 4] = 0.06; px[i * 4 + 1] = 0.06; px[i * 4 + 2] = 0.06 }
    renderer.setImage(px, width: w, height: h)
    var r = Recipe()
    r.autoExposure = false
    r.halationEnabled = false
    var g = FrameGeometry()
    g.setStraighten(2.5)
    r.geometry = g
    let out = try render(renderer, r)
    let ow = Int(renderer.outputSize.width), oh = Int(renderer.outputSize.height)
    let map = GeometryMap(g, sourceWidth: w, sourceHeight: h)
    var sum = [Double](repeating: 0, count: 4), squares = sum, count = sum
    for y in 2..<(oh - 2) {
        for x in 2..<(ow - 2) {
            var m: Float = 0
            for j in -1...1 { for i in -1...1 { m += out[(y + j) * ow + x + i].y } }
            let grain = Double(out[y * ow + x].y - m / 9)
            let s = CGPoint(x: Double(x) + 0.5, y: Double(y) + 0.5).applying(map.outputToSource)
            let sx = Double(s.x) - 0.5, sy = Double(s.y) - 0.5
            let fx = sx - sx.rounded(.down), fy = sy - sy.rounded(.down)
            // On the frame's pixels, or halfway between them, in each direction.
            var bin = 0
            if abs(fx - 0.5) < 0.25 { bin += 1 }
            if abs(fy - 0.5) < 0.25 { bin += 2 }
            sum[bin] += grain
            squares[bin] += grain * grain
            count[bin] += 1
        }
    }
    var deviation: [Double] = []
    for bin in 0..<4 {
        let mean = sum[bin] / count[bin]
        deviation.append(sqrt(squares[bin] / count[bin] - mean * mean))
    }
    let spread = (deviation.max() ?? 0) / max(deviation.min() ?? 1, 1e-12)
    check(spread < 1.05, String(format: "as strong on the frame's pixels as between them: %.1f%% apart", (spread - 1) * 100))
}

print("the crop holds its shape, and stays inside the picture")
do {
    let proxy = CGSize(width: 2048, height: 1365)
    func close(_ a: Double, _ b: Double, within tolerance: Double) -> Bool { abs(a - b) < tolerance }
    func ratio(_ r: CGRect) -> Double { Double(r.width) / Double(r.height) }
    var g = FrameGeometry()
    g.setAspect(.fiveFour, frame: proxy)
    g.swapOrientation(frame: proxy)
    let upright = g.cropRect(frame: proxy)
    let fullHeight = close(Double(upright.height), Double(proxy.height), within: 1e-6)
    check(fullHeight && close(ratio(upright), 0.8, within: 1e-9),
          String(format: "5:4 stood upright is the frame's full height at 4:5 (%.0f x %.0f)",
                 upright.width, upright.height))
    var moved = g
    let leftward = upright.offsetBy(dx: -300, dy: 0)
    moved.setCrop(leftward.scaled(by: 0.6, about: leftward.centre), frame: proxy)
    let full = GeometryMap(moved, sourceWidth: 6048, sourceHeight: 4032)
    let fullRatio = Double(full.outputWidth) / Double(full.outputHeight)
    let onePixel = 0.5 / Double(full.outputHeight)
    check(abs(fullRatio - 0.8) <= onePixel,
          "drawn on the proxy, it is 4:5 in whole pixels at full size too (\(full.outputWidth)x\(full.outputHeight))")
    for aspect in [CropAspect.threeTwo, .fourThree, .panoramic] {
        var a = FrameGeometry()
        a.setAspect(aspect, frame: proxy)
        a.setStraighten(-14)
        let r = a.cropRect(frame: proxy)
        let kept = close(ratio(r), aspect.longOverShort!, within: 1e-9)
        check(a.contains(r, frame: proxy) && kept,
              "\(aspect.rawValue), levelled -14°, keeps its proportions inside the picture")
    }
    var custom = FrameGeometry()
    custom.customWidth = 7
    custom.customHeight = 5
    custom.setAspect(.custom, frame: proxy)
    let seven = custom.cropRect(frame: proxy)
    custom.swapOrientation(frame: proxy)
    let five = custom.cropRect(frame: proxy)
    custom.turn(clockwise: true)
    let turnedFrame = custom.turnedSize(width: proxy.width, height: proxy.height)
    let turnedFive = custom.cropRect(frame: turnedFrame)
    let laidDown = close(ratio(seven), 1.4, within: 1e-9)
    let stoodUp = close(ratio(five), 5.0 / 7.0, within: 1e-9)
    let readsAgain = custom.customWidth == 7 && custom.customHeight == 5
    let turnedBack = close(ratio(turnedFive), 1.4, within: 1e-9)
    check(laidDown && stoodUp && readsAgain && turnedBack,
          "a custom 7:5 stands up as 5:7, and turned with its picture it reads 7:5 again")

    var drawn = FrameGeometry()
    drawn.setAspect(.free, frame: proxy)
    let corner = CGRect(x: 40, y: 30, width: 900, height: 700)
    drawn.setCrop(corner, frame: proxy)
    drawn.setStraighten(12)
    let shrunk = drawn.cropRect(frame: proxy)
    drawn.setStraighten(0)
    let back = drawn.cropRect(frame: proxy)
    let shrank = shrunk.width < corner.width && drawn.contains(shrunk, frame: proxy)
    let sameCorner = close(Double(back.minX), Double(corner.minX), within: 1e-6)
        && close(Double(back.maxY), Double(corner.maxY), within: 1e-6)
    let sameSize = close(Double(back.width), Double(corner.width), within: 1e-6)
        && close(Double(back.height), Double(corner.height), within: 1e-6)
    check(shrank && sameCorner && sameSize, "levelling shrinks a crop as far as it must, and levelling back gives it back")
    var turned = drawn
    turned.turn(clockwise: true)
    turned.flip(horizontal: true)
    check(turned.upright == drawn, "a crop turned and mirrored with its picture is still the same crop")
}

print("the meters read only what the crop keeps")
do {
    // Dark on the left, light on the right.
    let w = 120, h = 80
    var px = [Float](repeating: 1, count: w * h * 4)
    for y in 0..<h { for x in 0..<w {
        let side: Float = x < w / 2 ? 0.01 : 0.3
        let ripple: Float = 1 + 0.2 * Float(y % 7) / 7
        let o = (y * w + x) * 4
        px[o] = side * ripple; px[o + 1] = side * ripple; px[o + 2] = side * ripple
    }}
    let film = try PackLibrary.shared.pack("kodak_portra_400")
    func ev(_ g: FrameGeometry) -> Float {
        let area = g.metered(px, width: w, height: h)
        return RenderSetupBuilder.autoExposureEV(pixels: area.pixels, width: area.width, height: area.height, film: film)
    }
    var lightHalf = FrameGeometry()
    lightHalf.setAspect(.free, frame: CGSize(width: w, height: h))
    lightHalf.setCrop(CGRect(x: 60, y: 0, width: 60, height: 80), frame: CGSize(width: w, height: h))
    var half: [Float] = []
    for y in 0..<h {
        let row = y * w * 4
        half.append(contentsOf: px[(row + 60 * 4)..<(row + w * 4)])
    }
    let alone = RenderSetupBuilder.autoExposureEV(pixels: half, width: 60, height: h, film: film)
    let cropped = ev(lightHalf), whole = ev(.identity)
    check(cropped == alone && cropped < whole - 0.5,
          String(format: "cropped to the light half, they read it as if it were the whole frame: %+.2f EV, not %+.2f",
                 cropped, whole))
    var turned = lightHalf
    turned.turn(clockwise: true)
    turned.flip(horizontal: false)
    check(ev(turned) == cropped, "turning or mirroring the print does not move them")
    var quarter = FrameGeometry.identity
    quarter.turn(clockwise: false)
    check(ev(quarter) == whole, "nor does turning a print that is not cropped")
}

print("curves pass through their points, never overshoot, and reach the file and the histogram")
do {
    // The straight curve's table is the identity, to the float.
    let straight = PrintCurves().table()
    let n = PrintCurves.tableSize
    let worst = (0..<n).map { abs(Double(straight[$0]) - Double($0) / Double(n - 1)) }.max() ?? 1
    check(PrintCurves().isIdentity && worst < 1e-6,
          String(format: "the straight curve gives every value back (off by %.1e at most)", worst))

    // An S-curve through its points, flat beyond its ends, inside 0...1, and
    // rising wherever its points rise.
    let s = [CurvePoint(x: 0.05, y: 0), CurvePoint(x: 0.25, y: 0.18), CurvePoint(x: 0.5, y: 0.5),
             CurvePoint(x: 0.75, y: 0.84), CurvePoint(x: 1, y: 0.97)]
    let spline = PrintCurves.Spline(s)
    let through = s.map { abs(spline($0.x) - $0.y) }.max() ?? 1
    let samples = (0...1000).map { spline(Double($0) / 1000) }
    let rising = zip(samples, samples.dropFirst()).allSatisfy { $0 <= $1 + 1e-12 }
    check(through < 1e-12 && rising && samples.allSatisfy { (0...1).contains($0) }
          && spline(0.01) == 0 && spline(1) == 0.97,
          "an S-curve passes through its points, rises with them, stays within 0...1 and is flat past its ends")
    // A peak in the points is a peak in the curve, not an overshoot past it.
    let peak = PrintCurves.Spline([CurvePoint(x: 0, y: 0), CurvePoint(x: 0.4, y: 0.9),
                                   CurvePoint(x: 0.6, y: 0.9), CurvePoint(x: 1, y: 0.2)])
    let top = (0...1000).map { peak(Double($0) / 1000) }.max() ?? 2
    check(abs(top - 0.9) < 1e-9, String(format: "a plateau at 0.9 tops out at %.6f", top))

    // On the GPU: a grey wedge printed with curves comes out of the export's
    // read as the curves give its encoded values, and straight curves change
    // nothing at all.
    func srgb(_ v: Float) -> Float { v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055 }
    let wedgeStops: [Float] = [-4, -3, -2, -1, -0.5, 0, 0.5, 1, 2, 3]
    let wedge = try Renderer()
    wedge.measuresHistogram = true
    wedge.setImage(greyWedge(wedgeStops), width: wedgeStops.count, height: 1)
    let plain = try baseRecipe(film: "kodak_portra_400")
    let before = try render(wedge, plain)
    let plainBins = wedge.histogram
    var curved = plain
    var c = PrintCurves()
    c.rgb = [CurvePoint(x: 0, y: 0.04), CurvePoint(x: 0.5, y: 0.62), CurvePoint(x: 1, y: 0.96)]
    c.red = [CurvePoint(x: 0, y: 0), CurvePoint(x: 0.5, y: 0.45), CurvePoint(x: 1, y: 1)]
    curved.curves = c
    let after = try render(wedge, curved)
    let curvedBins = wedge.histogram
    let all = PrintCurves.Spline(c.rgb), red = PrintCurves.Spline(c.red), plainSpline = PrintCurves.Spline(PrintCurves.straight)
    var off: Float = 0
    for (b, a) in zip(before, after) {
        for ch in 0..<3 {
            let given = Double(min(max(srgb(max(b[ch], 0)), 0), 1))
            let want = (ch == 0 ? red : plainSpline)(all(given))
            off = max(off, abs(srgb(a[ch]) - Float(want)))
        }
    }
    check(off < 2e-4, String(format: "the print's encoded values follow the curves within %.1e (RGB lifted, red lowered)", off))
    var same = plain
    same.curves = PrintCurves()
    let unchanged = try render(wedge, same)
    check(zip(before, unchanged).allSatisfy { $0 == $1 }, "straight curves leave the print bit for bit as it was")

    // The histogram counts every pixel once per channel, and under curves
    // keeps the print as they were given it.
    let counted = (0..<3).map { ch in (0..<256).reduce(0) { $0 + Int(curvedBins?.after[ch * 256 + $1] ?? 0) } }
    check(counted == [wedgeStops.count, wedgeStops.count, wedgeStops.count] && plainBins?.before == nil,
          "the histogram counts each pixel once in each channel")
    check(curvedBins?.before == plainBins?.after && curvedBins?.after != plainBins?.after,
          "under curves it is taken twice: of the print as given, and as finished")
    let mid = Int((srgb(after[5].y) * 255).rounded())
    check((curvedBins?.after[256 + mid] ?? 0) >= 1,
          "the finished print's mid-grey lands in the bin its 8-bit value falls in")

    // A recipe saved before there were curves still opens, with none.
    var old = try JSONSerialization.jsonObject(with: JSONEncoder().encode(plain)) as! [String: Any]
    old.removeValue(forKey: "curves")
    let reopened = try JSONDecoder().decode(Recipe.self, from: JSONSerialization.data(withJSONObject: old))
    check(reopened.curves == nil && reopened == plain, "a recipe saved before curves existed opens without any")
}

print("the loupe's part of a frame prints as the whole print does there")
do {
    // A frame with texture, hard edges and points of light far past white,
    // so halation, the couplers, the grain and the effects all reach across
    // the part's edges.
    let fw = 1500, fh = 1000
    var frame = [Float](repeating: 1, count: fw * fh * 4)
    var state: UInt32 = 12345
    func noise() -> Float { state = state &* 1664525 &+ 1013904223; return Float(state >> 8) / 16777216 }
    for y in 0..<fh {
        for x in 0..<fw {
            let i = (y * fw + x) * 4
            let base: Float = 0.04 + 0.25 * Float(x) / Float(fw) + ((x / 60 + y / 60) % 2 == 0 ? 0.08 : 0)
            frame[i] = base * (0.9 + 0.2 * noise())
            frame[i + 1] = base * (0.85 + 0.2 * noise())
            frame[i + 2] = base * (0.8 + 0.25 * noise())
        }
    }
    for (cx, cy) in [(700, 420), (760, 610), (300, 300), (1180, 200), (40, 900)] {
        for y in (cy - 6)...(cy + 6) {
            for x in (cx - 6)...(cx + 6) {
                let i = (y * fw + x) * 4
                frame[i] = 40; frame[i + 1] = 36; frame[i + 2] = 30
            }
        }
    }
    func encoded(_ v: Float) -> Float {
        let c = max(v, 0)
        return min(c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055, 1)
    }

    let whole = try Renderer(), loupe = try Renderer()
    whole.grainSeed = 7
    loupe.grainSeed = 7
    whole.setImage(frame, width: fw, height: fh)
    loupe.holdFrame(frame, width: fw, height: fh)
    check(loupe.holdsFrame, "the frame is held at full size")

    /// The worst difference, in the file's values, between the whole print
    /// and the loupe's part over each window.
    func worst(_ recipe: Recipe, windows: [CGRect], beyond: CIImage? = nil) throws -> Float {
        let setup = try RenderSetupBuilder.build(recipe: recipe, exposureEV: Float(recipe.exposureEV))
        let masks = recipe.masks.filter(\.enabled)
        if masks.isEmpty { whole.clearDodgeBurn(); loupe.clearDodgeBurn() } else {
            let map = MaskRasterizer.rasterize(masks: masks, width: fw, height: fh)
            whole.setDodgeBurnMap(map)
            loupe.setDodgeBurnMap(map)
        }
        _ = try whole.render(setup: setup, recipe: recipe)
        let all = whole.readLinear()!
        let ow = Int(whole.outputSize.width)
        let map = GeometryMap(recipe.geometry, sourceWidth: fw, sourceHeight: fh)
        let reach = Renderer.reach(setup: setup, recipe: recipe, frameWidth: fw, frameHeight: fh,
                                   shaped: !map.isIdentity)
        var off: Float = 0
        for window in windows {
            let (part, box) = Renderer.loupeRegions(window: window, map: map, reach: reach)
            guard loupe.setWindow(x: Int(box.minX), y: Int(box.minY), width: Int(box.width), height: Int(box.height))
            else { return .infinity }
            _ = try loupe.render(setup: setup, recipe: recipe, part: Renderer.Part(rect: part, beyond: beyond))
            let made = loupe.madeRect, piece = loupe.readLinear()!
            let mw = Int(made.width)
            for y in Int(window.minY)..<Int(window.maxY) {
                for x in Int(window.minX)..<Int(window.maxX) {
                    let a = (y * ow + x) * 4, b = ((y - Int(made.minY)) * mw + (x - Int(made.minX))) * 4
                    for c in 0..<3 { off = max(off, abs(encoded(all[a + c]) - encoded(piece[b + c]))) }
                }
            }
        }
        return off
    }

    // Everything the film stage spreads, at its widest.
    var r = try baseRecipe(film: "kodak_portra_400")
    r.grainEnabled = true
    r.halationEnabled = true
    r.halationScale = 4
    r.halationAmount = 2
    r.couplersDiffusion = 3
    r.grainScale = 4
    let windows = [CGRect(x: 600, y: 330, width: 200, height: 180), CGRect(x: 0, y: 820, width: 160, height: 180),
                   CGRect(x: 1340, y: 0, width: 160, height: 140)]
    let setup = try RenderSetupBuilder.build(recipe: r, exposureEV: 0)
    let reach = Renderer.reach(setup: setup, recipe: r, frameWidth: fw, frameHeight: fh, shaped: false)
    let flat = try worst(r, windows: windows)
    check(flat < 1e-4, String(format: "unshaped, with halation, couplers and grain at their widest (a %d px reach): off by %.1e at most", reach.film, flat))

    // Turned, mirrored, levelled and cropped, with a mask and a gradient on
    // the frame.
    var shapedRecipe = r
    var g = FrameGeometry()
    g.turn(clockwise: true)
    g.flip(horizontal: true)
    g.setStraighten(3.2)
    g.setAspect(.free, frame: CGSize(width: fh, height: fw))
    g.setCrop(CGRect(x: 80, y: 120, width: 760, height: 1180), frame: CGSize(width: fh, height: fw))
    shapedRecipe.geometry = g
    var mask = LocalMask()
    mask.points = [CGPoint(x: 0.35, y: 0.3), CGPoint(x: 0.6, y: 0.32), CGPoint(x: 0.55, y: 0.6), CGPoint(x: 0.33, y: 0.55)]
    mask.stops = 0.8
    shapedRecipe.masks = [mask]
    var gradient = ExposureGradient()
    gradient.points = [CGPoint(x: 0.5, y: 0.2), CGPoint(x: 0.5, y: 0.5)]
    gradient.exposureEV = -1.5
    shapedRecipe.gradients = [gradient]
    let shapedMap = GeometryMap(g, sourceWidth: fw, sourceHeight: fh)
    let sw = shapedMap.outputWidth, sh = shapedMap.outputHeight
    let shapedWindows = [CGRect(x: sw / 2 - 100, y: sh / 2 - 90, width: 200, height: 180),
                         CGRect(x: 0, y: 0, width: 150, height: 150),
                         CGRect(x: sw - 170, y: sh - 160, width: 170, height: 160)]
    let shaped = try worst(shapedRecipe, windows: shapedWindows)
    check(shaped < 1e-4, String(format: "turned, mirrored, levelled and cropped, with a mask and a gradient: off by %.1e at most", shaped))

    // Bloom & Glow reach past any part: the light beyond it comes from the
    // preview's print, made here at half the frame's size.
    var glowing = r
    var look = GlowLook.off
    look.bloom.enabled = true
    look.bloom.amount = 60
    look.bloom.size = 90
    look.bloom.haze = 60
    look.glow.enabled = true
    look.glow.amount = 60
    look.glow.size = 85
    glowing.effects = look
    let preview = try Renderer()
    preview.grainSeed = 7
    preview.keepsPrintBeforeEffects = true
    var half = [Float](repeating: 1, count: (fw / 2) * (fh / 2) * 4)
    for y in 0..<(fh / 2) {
        for x in 0..<(fw / 2) {
            for c in 0..<3 {
                var sum: Float = 0
                for (dx, dy) in [(0, 0), (1, 0), (0, 1), (1, 1)] { sum += frame[((2 * y + dy) * fw + 2 * x + dx) * 4 + c] }
                half[(y * (fw / 2) + x) * 4 + c] = sum / 4
            }
        }
    }
    preview.setImage(half, width: fw / 2, height: fh / 2)
    _ = try preview.render(setup: try RenderSetupBuilder.build(recipe: glowing, exposureEV: 0), recipe: glowing)
    let far = preview.printBeforeEffects.flatMap {
        CIImage(mtlTexture: $0, options: [.colorSpace: CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!])
    }
    let withFar = try worst(glowing, windows: windows, beyond: far)
    let without = try worst(glowing, windows: windows)
    check(far != nil && withFar < 2e-3 && withFar < without / 2,
          String(format: "Bloom & Glow at their widest, the light beyond the part from the preview: off by %.1e at most (%.1e from the part alone)",
                 withFar, without))
}

print("the print's exposure, kept between renders, prints what a fresh render does")
do {
    // Edits made one after another on one renderer, as a slider's ticks are:
    // where only the controls after the enlarger's light moved, the print is
    // made from the exposure the render before kept (`keptExposure`), and
    // wherever the light or the negative changed, it must not be. Each print
    // is compared with the same recipe printed by a renderer of its own; a
    // kept exposure gone stale would be off by far more than rounding.
    let fw = 720, fh = 480
    var frame = [Float](repeating: 1, count: fw * fh * 4)
    var state: UInt32 = 54321
    func noise() -> Float { state = state &* 1664525 &+ 1013904223; return Float(state >> 8) / 16777216 }
    for y in 0..<fh {
        for x in 0..<fw {
            let i = (y * fw + x) * 4, v = Float(y) / Float(fh)
            let base: Float = 0.03 + 0.4 * Float(x) / Float(fw) + ((x / 48 + y / 48) % 2 == 0 ? 0.05 : 0)
            frame[i] = base * (0.7 + 0.6 * v) * (0.9 + 0.2 * noise())
            frame[i + 1] = base * (0.9 + 0.2 * noise())
            frame[i + 2] = base * (1.2 - 0.6 * v) * (0.9 + 0.2 * noise())
        }
    }
    var recipe = Recipe()
    recipe.autoExposure = false
    recipe.autoGrade = false
    recipe.autoDensity = false
    let otherPaper = PackLibrary.shared.printStocks.first { $0.stock != recipe.printStock }!.stock
    var seed: UInt32 = 11
    func renderer() throws -> Renderer {
        let r = try Renderer()
        r.setImage(frame, width: fw, height: fh)
        r.grainSeed = seed
        return r
    }
    func printed(_ r: Renderer, _ recipe: Recipe) throws -> [Float] {
        let masks = recipe.masks.filter(\.enabled)
        if masks.isEmpty { r.clearDodgeBurn() } else {
            r.setDodgeBurnMap(MaskRasterizer.rasterize(masks: masks, width: fw, height: fh))
        }
        _ = try r.render(setup: try RenderSetupBuilder.build(recipe: recipe, exposureEV: Float(recipe.exposureEV)),
                         recipe: recipe)
        return r.readLinear()!
    }
    let ticking = try renderer()
    let steps: [(String, Bool, (inout Recipe) -> Void)] = [
        ("opened", false, { _ in }),
        ("Brightness", true, { $0.brightness = 0.1 }),
        ("Density", true, { $0.density = 0.3 }),
        ("Contrast", true, { $0.grade -= 1 }),
        ("Shadows and Highlights", true, { $0.shadows = 0.2; $0.highlights = -0.2 }),
        ("preflash", true, { $0.preflashExposure = 0.1 }),
        ("Temperature", false, { $0.filterShiftY += 5 }),
        ("Brightness after it", true, { $0.brightness = 0 }),
        ("exposure", false, { $0.exposureEV += 0.3 }),
        ("cropped and levelled", false, { var g = $0.geometry; g.crop = CGRect(x: 0.1, y: 0.1, width: 0.7, height: 0.6)
                                          g.straighten = 3; $0.geometry = g }),
        ("Brightness, cropped", true, { $0.brightness = 0.05 }),
        ("a mask", true, { var m = LocalMask(); m.points = [CGPoint(x: 0.2, y: 0.2), CGPoint(x: 0.6, y: 0.2),
                                                             CGPoint(x: 0.5, y: 0.7)]; m.stops = 0.5; $0.masks = [m] }),
        ("the mask's grade", true, { $0.masks[0].grade = 1.5 }),
        ("another paper", false, { $0.printStock = otherPaper }),
        ("no grain", false, { $0.grainEnabled = false }),
        ("Brightness, no grain", true, { $0.brightness = -0.05 }),
        ("uncropped, another grain seed", false, { $0.geometry = .identity; $0.masks = []; $0.grainEnabled = true }),
    ]
    for (name, kept, change) in steps {
        change(&recipe)
        if name.hasPrefix("uncropped") { seed &+= 1; ticking.grainSeed = seed }
        let got = try printed(ticking, recipe)
        let reused = ticking.printedFromKeptExposure
        let fresh = try printed(try renderer(), recipe)
        let off = zip(got, fresh).reduce(Float(0)) { max($0, abs($1.0 - $1.1)) }
        check(reused == kept && off <= 1e-5,
              "\(name): \(reused ? "from the kept exposure" : "exposed again"), "
              + (off == 0 ? "the same as a fresh render" : String(format: "off by %.1e from a fresh render", off)))
    }
    let plain = try renderer()
    plain.keepsPrintExposure = false
    let off = zip(try printed(plain, recipe), try printed(try renderer(), recipe)).reduce(Float(0)) { max($0, abs($1.0 - $1.1)) }
    check(off <= 1e-5, off == 0 ? "the plain kernel prints the same"
                                : String(format: "the plain kernel prints the same, to %.1e", off))
}

print(failures == 0 ? "\nall checks passed" : "\n\(failures) check(s) failed")
exit(failures == 0 ? 0 : 1)
