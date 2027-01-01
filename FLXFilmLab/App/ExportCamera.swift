import Foundation
import ImageIO

/// The camera a picture or clip was taken with, as a folder is named after it
/// (`ExportSubfolder`): its brand and its model apart, each nil where the file
/// does not say. The Windows app's `ExportCamera` gives the same names.
struct ExportCamera: Equatable, Sendable {
    var brand: String?
    var model: String?

    init() {}

    /// From what the file says, "NIKON CORPORATION" and "NIKON Z 7": the maker
    /// as a brand and the model without it, as the status names them
    /// (`PhotoLine`). A model that begins with a brand is that brand's, whoever
    /// makes it now: Ricoh's "PENTAX K-3" is a Pentax.
    init(make: String?, model: String?) {
        func trimmed(_ text: String?) -> String {
            (text ?? "").trimmingCharacters(in: .whitespacesAndNewlines.union(.controlCharacters))
        }
        let maker = trimmed(make), full = trimmed(model)
        let named = Self.brand(startingIn: full, asWord: true)
        var brand = named?.name ?? Self.brand(startingIn: maker, asWord: false)?.name ?? maker
        var rest = named.map { String(full.dropFirst($0.length)).trimmingCharacters(in: .whitespaces) } ?? full
        if named == nil, !maker.isEmpty, full.lowercased().hasPrefix(maker.lowercased() + " ") {
            rest = String(full.dropFirst(maker.count + 1)).trimmingCharacters(in: .whitespaces)
        }
        if rest.hasPrefix("iPhone") || rest.hasPrefix("iPad") {
            if brand.isEmpty { brand = "Apple" }
            // some apps write the lens after it, "iPhone 15 Pro 24mm": one phone still
            if let lens = rest.range(of: " [0-9.]+ ?mm$", options: .regularExpression) { rest.removeSubrange(lens) }
        }
        self.brand = brand.isEmpty ? nil : brand
        self.model = rest.isEmpty ? nil : rest
    }

    /// Makers as they write themselves in files, by how that begins, and the
    /// brand each is known by; one that begins as another does, first.
    private static let brands = [
        ("NIKON", "Nikon"), ("CANON", "Canon"), ("SONY", "Sony"), ("FUJIFILM", "Fujifilm"), ("RICOH", "Ricoh"),
        ("PENTAX", "Pentax"), ("LEICA", "Leica"), ("OLYMPUS", "Olympus"), ("OM DIGITAL", "OM System"),
        ("OM SYSTEM", "OM System"), ("PANASONIC", "Panasonic"), ("HASSELBLAD", "Hasselblad"), ("SIGMA", "Sigma"),
        ("APPLE", "Apple"), ("GOOGLE", "Google"), ("SAMSUNG", "Samsung"), ("PHASE ONE", "Phase One"), ("DJI", "DJI"),
        ("EASTMAN KODAK", "Kodak"), ("KODAK", "Kodak"), ("KONICA MINOLTA", "Konica Minolta"), ("MINOLTA", "Minolta"),
        ("SEIKO EPSON", "Epson"), ("EPSON", "Epson"), ("CASIO", "Casio"), ("LEAF", "Leaf"), ("MAMIYA", "Mamiya"),
        ("GOPRO", "GoPro"), ("INSTA360", "Insta360"), ("ARASHI VISION", "Insta360"),
        ("BLACKMAGIC", "Blackmagic"), ("XIAOMI", "Xiaomi"), ("HUAWEI", "Huawei"), ("ONEPLUS", "OnePlus"),
        ("MOTOROLA", "Motorola"),
    ]

    /// The brand `text` begins with, and the length of it there; `asWord` with
    /// something after it, a space between.
    private static func brand(startingIn text: String, asWord: Bool) -> (name: String, length: Int)? {
        let upper = text.uppercased()
        return brands.first { upper.hasPrefix($0.0 + (asWord ? " " : "")) }.map { ($0.1, $0.0.count) }
    }

    /// A picture's, from its file.
    static func of(picture url: URL) -> ExportCamera {
        let tiff = RawLoader.metadata(of: url)?[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        return ExportCamera(make: tiff?[kCGImagePropertyTIFFMake] as? String,
                            model: tiff?[kCGImagePropertyTIFFModel] as? String)
    }

    /// A clip's, from its file: as QuickTime or a Sony camera has it (`tags`),
    /// else what Nikon writes in a block of its own ('NCTG'), or the EXIF of
    /// the small picture that Lumix cameras and others keep beside the film.
    /// Many clips name none.
    static func of(clip url: URL, tags: CameraTags) -> ExportCamera {
        var camera = ExportCamera(make: tags.make, model: tags.model)
        if camera.model == nil, let found = inHeader(of: url) {
            camera = ExportCamera(make: found.make ?? tags.make, model: found.model)
        }
        if camera.brand == nil, tags.panasonic { camera.brand = "Panasonic" }
        return camera
    }

    /// The maker and model in the boxes at the top of a movie file, other than
    /// the media data. Only box headers are read on the way, so a long clip
    /// costs no more than a short one.
    private static func inHeader(of url: URL) -> (make: String?, model: String?)? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        guard let end = try? handle.seekToEnd() else { return nil }
        var offset: UInt64 = 0
        while offset + 8 <= end {
            guard (try? handle.seek(toOffset: offset)) != nil,
                  let header = try? handle.read(upToCount: 16), header.count >= 8 else { return nil }
            let bytes = [UInt8](header)
            var size = bytes[0..<4].reduce(UInt64(0)) { $0 << 8 | UInt64($1) }
            let type = String(decoding: bytes[4..<8], as: UTF8.self)
            if size == 1, bytes.count >= 16 { size = bytes[8..<16].reduce(UInt64(0)) { $0 << 8 | UInt64($1) } }
            if size == 0 { size = end - offset }
            guard size >= 8 else { return nil }
            if !["mdat", "free", "skip", "wide"].contains(type), size <= 64 << 20,
               (try? handle.seek(toOffset: offset)) != nil,
               let data = try? handle.read(upToCount: Int(size)), let found = nikon(data) ?? exif(data) {
                return found
            }
            guard size <= end - offset else { return nil }
            offset += size
        }
        return nil
    }

    /// Nikon's block: entries of a number, a type (2 is text), a count and the
    /// value; the maker is 1 and the model 2, the first two.
    static func nikon(_ data: Data) -> (make: String?, model: String?)? {
        guard let block = data.range(of: Data("NCTG".utf8)) else { return nil }
        let bytes = [UInt8](data[block.upperBound..<min(block.upperBound + 512, data.endIndex)])
        var found: (make: String?, model: String?) = (nil, nil), at = 0
        while at + 8 <= bytes.count {
            let number = bytes[at..<at + 4].reduce(0) { $0 << 8 | Int($1) }
            let type = Int(bytes[at + 4]) << 8 | Int(bytes[at + 5]), count = Int(bytes[at + 6]) << 8 | Int(bytes[at + 7])
            guard type == 2, number == 1 || number == 2, at + 8 + count <= bytes.count else { break }
            let text = String(decoding: bytes[at + 8..<at + 8 + count].prefix { $0 != 0 }, as: UTF8.self)
            if number == 1 { found.make = text } else { found.model = text }
            at += 8 + count
        }
        return found.model == nil ? nil : found
    }

    /// The first EXIF block that names a camera: a TIFF header after "Exif",
    /// whose first directory has the maker (271) and the model (272) as text.
    static func exif(_ data: Data) -> (make: String?, model: String?)? {
        let marker = Data("Exif\0\0".utf8)
        var from = data.startIndex
        while let hit = data.range(of: marker, in: from..<data.endIndex) {
            from = hit.upperBound
            let tiff = [UInt8](data[from..<min(from + 65536, data.endIndex)])
            guard tiff.count >= 8 else { return nil }
            let little = tiff[0] == 0x49 && tiff[1] == 0x49
            guard little || (tiff[0] == 0x4D && tiff[1] == 0x4D) else { continue }
            func number(_ at: Int, _ length: Int) -> Int? {
                guard at >= 0, at + length <= tiff.count else { return nil }
                let bytes = tiff[at..<at + length]
                return (little ? Array(bytes.reversed()) : Array(bytes)).reduce(0) { $0 << 8 | Int($1) }
            }
            guard number(2, 2) == 42, let directory = number(4, 4), let entries = number(directory, 2) else { continue }
            var found: (make: String?, model: String?) = (nil, nil)
            for i in 0..<min(entries, 128) {
                let entry = directory + 2 + i * 12
                guard let tag = number(entry, 2), tag == 271 || tag == 272, number(entry + 2, 2) == 2,
                      let count = number(entry + 4, 4), count > 0,
                      let start = count <= 4 ? entry + 8 : number(entry + 8, 4), start + count <= tiff.count else { continue }
                let text = String(decoding: tiff[start..<start + count].prefix { $0 != 0 }, as: UTF8.self)
                if tag == 271 { found.make = text } else { found.model = text }
            }
            if found.model != nil { return found }
        }
        return nil
    }
}
