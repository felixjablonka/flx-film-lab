import Foundation

/// The sub-folder Export and Export Selected offer in the folder
/// `ExportDestination` has them start in, put together in Settings and kept
/// between launches: none, or one named after the parts chosen, in their
/// order. Under the port's names and values, "shot+make+model".
struct ExportSubfolder: RawRepresentable, Equatable, Sendable {
    /// What its name can be made of, each once.
    enum Part: String, CaseIterable, Identifiable, Sendable {
        /// The days the first and the last picture or clip of its folder were
        /// shot: the folder's, not the export's, so that whatever is exported
        /// from a shoot, and whenever, goes by the same.
        case shot, last
        /// The day of the export.
        case exported
        /// The folder the picture or clip is in.
        case source
        /// The camera each was taken with, its brand and its model.
        case make, model
        /// The film each is on.
        case film
        /// Words of the person's own (`nameKey`).
        case own = "name"

        var id: String { rawValue }

        var title: String {
            switch self {
            case .shot: "Date of first shot"
            case .last: "Date of last shot"
            case .source: "Source folder"
            case .exported: "Date of export"
            case .make: "Camera brand"
            case .model: "Camera model"
            case .film: "Film"
            case .own: "Your own text"
            }
        }
    }

    private(set) var parts: [Part]

    static let key = "exportSubfolder"
    static let nameKey = "exportSubfolderName"
    static let none = ExportSubfolder([])

    /// Each part once, where it comes first.
    init(_ parts: [Part]) {
        self.parts = parts.reduce(into: []) { if !$0.contains($1) { $0.append($1) } }
    }

    /// A part this version does not know is left out.
    init(rawValue: String) { self.init(rawValue.split(separator: "+").compactMap { Part(rawValue: String($0)) }) }
    var rawValue: String { parts.isEmpty ? "none" : parts.map(\.rawValue).joined(separator: "+") }

    static func current(_ defaults: UserDefaults) -> ExportSubfolder {
        ExportSubfolder(rawValue: defaults.string(forKey: key) ?? "")
    }

    /// Puts `part` at the end of the name, if it is not in it.
    mutating func add(_ part: Part) { if !parts.contains(part) { parts.append(part) } }

    mutating func remove(_ part: Part) { parts.removeAll { $0 == part } }

    /// Moves `part` to the place `place` has among all of them afterwards.
    mutating func move(_ part: Part, to place: Int) {
        guard let from = parts.firstIndex(of: part) else { return }
        parts.remove(at: from)
        parts.insert(part, at: min(max(place, 0), parts.count))
    }

    /// After Export Selected's words for what it writes and where: what the
    /// panel cannot show, that each goes into a sub-folder of its own.
    static func phrase(_ defaults: UserDefaults) -> String {
        let kinds = current(defaults).kinds
        return kinds.isEmpty ? "" : ", each in the sub-folder for its \(kinds.joined(separator: " and "))"
    }

    /// Whether the name has a day in it, written as `DateStyle` says.
    var namesDay: Bool { parts.contains(.exported) || readsShot }
    /// Whether the folder's pictures have to be read for it.
    var readsShot: Bool { parts.contains(.shot) || parts.contains(.last) }
    /// Whether it says from when to when the folder was shot, and whether the
    /// person's own words stand between the two, "to".
    var namesSpan: Bool { parts.contains(.shot) && parts.contains(.last) }
    var joinsSpan: Bool {
        guard let own = parts.firstIndex(of: .own), own > 0, own + 1 < parts.count else { return false }
        return Set([parts[own - 1], parts[own + 1]]) == [.shot, .last]
    }
    /// Whether it depends on the camera, which the file is read for.
    var namesCamera: Bool { parts.contains(.make) || parts.contains(.model) }
    /// What it goes by that is not the same for every picture or clip of a
    /// folder: Export Selected sorts by these.
    var kinds: [String] {
        (namesCamera ? ["camera"] : []) + (parts.contains(.film) ? ["film"] : [])
    }

    /// A day of the calendar, as a camera's clock or this Mac's has it.
    struct Day: Equatable, Sendable {
        var year: Int, month: Int, day: Int

        init(year: Int, month: Int, day: Int) {
            (self.year, self.month, self.day) = (year, month, day)
        }

        /// The day `date` falls on here.
        init(_ date: Date, in zone: TimeZone = .current) {
            var calendar = Calendar(identifier: .gregorian)
            calendar.timeZone = zone
            let parts = calendar.dateComponents([.year, .month, .day], from: date)
            self.init(year: parts.year ?? 0, month: parts.month ?? 0, day: parts.day ?? 0)
        }
    }

    /// How a day is written: the year first, which sorts by date, unless set.
    enum DateStyle: String, CaseIterable, Identifiable, Sendable {
        case compact = "YYYYMMDD"
        case dashed = "YYYY-MM-DD"
        case underscored = "YYYY_MM_DD"
        case short = "YYMMDD"
        case dayFirst = "DD-MM-YYYY"
        case dayFirstDotted = "DD.MM.YYYY"
        case monthFirst = "MM-DD-YYYY"
        /// The month alone: what is shot in it goes together.
        case month = "YYYYMM"

        var id: String { rawValue }
        static let key = "exportSubfolderDate"

        static func current(_ defaults: UserDefaults) -> DateStyle {
            DateStyle(rawValue: defaults.string(forKey: key) ?? "") ?? .compact
        }

        func text(_ day: Day) -> String {
            let year = String(format: "%04d", day.year)
            return rawValue.replacingOccurrences(of: "YYYY", with: year)
                .replacingOccurrences(of: "YY", with: String(year.suffix(2)))
                .replacingOccurrences(of: "MM", with: String(format: "%02d", day.month))
                .replacingOccurrences(of: "DD", with: String(format: "%02d", day.day))
        }
    }

    /// What goes between the parts: a space unless set.
    enum Separator: String, CaseIterable, Identifiable, Sendable {
        case space, hyphen, underscore

        var id: String { rawValue }
        static let key = "exportSubfolderSeparator"

        static func current(_ defaults: UserDefaults) -> Separator {
            Separator(rawValue: defaults.string(forKey: key) ?? "") ?? .space
        }

        var text: String {
            switch self {
            case .space: " "
            case .hyphen: "-"
            case .underscore: "_"
            }
        }
    }

    /// The parts chosen and what each says for one export; nil for what is not
    /// known.
    struct Naming: Equatable, Sendable {
        var subfolder: ExportSubfolder
        var style = DateStyle.compact
        var separator = Separator.space
        /// The folder the pictures or clips are in.
        var source: URL?
        /// The days its first and its last were shot.
        var shot: Day?, last: Day?
        var exported = Day(Date())
        var camera = ExportCamera()
        var film: String?
        var own: String?

        init(_ subfolder: ExportSubfolder) { self.subfolder = subfolder }

        /// As Settings has it now, for what is in `source`.
        init(_ defaults: UserDefaults, source: URL?) {
            self.init(.current(defaults))
            style = .current(defaults)
            separator = .current(defaults)
            self.source = source
            own = defaults.string(forKey: ExportSubfolder.nameKey)
        }

        /// The sub-folder's name; nil where there is none to make: no parts
        /// chosen, or nothing known of any. What is not known is left out, and
        /// so is what would be said twice: a date that the source folder's name
        /// begins with, or the same words again. From when to when is said
        /// whole, or, shot on one day, as that day, without the words between.
        var name: String? {
            let folder = clean(source?.lastPathComponent)
            func text(_ day: Day) -> String? {
                if subfolder.parts.contains(.source), let folder, begins(folder, with: day, written: style) { return nil }
                return style.text(day)
            }
            var spans = false
            if subfolder.namesSpan, let shot, let last { spans = style.text(shot) != style.text(last) }
            var words: [String] = []
            for part in subfolder.parts {
                if spans, part == .shot || part == .last, let day = part == .shot ? shot : last {
                    words.append(style.text(day))
                    continue
                }
                if part == .own, subfolder.joinsSpan, !spans { continue }
                let word: String? = switch part {
                case .shot: shot.flatMap(text)
                case .last: last.flatMap(text)
                case .source: folder
                case .exported: text(exported)
                case .make: clean(camera.brand)
                case .model: clean(camera.model)
                case .film: clean(film)
                case .own: clean(own)
                }
                if let word, !words.contains(word) { words.append(word) }
            }
            return usable(words.joined(separator: separator.text))
        }

        /// The sub-folder in `base`; nil where there is none to make, as for
        /// pictures that are in a folder of that name already, `base`.
        func folder(in base: URL) -> URL? {
            guard let name else { return nil }
            if let source, base.standardizedFileURL.path == source.standardizedFileURL.path,
               name == usable(source.lastPathComponent) { return nil }
            return base.appendingPathComponent(name, isDirectory: true)
        }
    }

    /// Whether `name` already begins with what `style` says of `day`, however
    /// it is written: not said twice then. Any day of a month says the month;
    /// the month alone does not say the day.
    static func begins(_ name: String, with day: Day, written style: DateStyle) -> Bool {
        let days = style == .month ? (1...31).map { Day(year: day.year, month: day.month, day: $0) } : [day]
        return DateStyle.allCases.contains { other in
            (other != .month || style == .month) && days.contains {
                let date = other.text($0)
                return name.hasPrefix(date) && name.dropFirst(date.count).first?.isNumber != true
            }
        }
    }

    /// `name` as a folder can be called on a Mac, on Windows and on a drive
    /// they share: "/" and the characters Windows keeps for itself made "-",
    /// and no space at either end, nor a ".", which would hide it or, on
    /// Windows, be dropped. Nil if nothing is left.
    static func clean(_ name: String?) -> String? {
        guard let name else { return nil }
        let kept = String(name.map { c in
            "/\\:*?\"<>|".contains(c) || c.unicodeScalars.contains { $0.value < 32 } ? "-" : c
        })
        let trimmed = kept.trimmingCharacters(in: CharacterSet(charactersIn: " .").union(.whitespacesAndNewlines))
        return trimmed.isEmpty ? nil : trimmed
    }

    /// `clean`, with "_" before the name of a device of Windows', "CON".
    static func usable(_ name: String?) -> String? {
        guard let name = clean(name) else { return nil }
        let device = name.prefix { $0 != "." }.uppercased()
        let isDevice = ["CON", "PRN", "AUX", "NUL"].contains(device)
            || (device.count == 4 && (device.hasPrefix("COM") || device.hasPrefix("LPT")) && device.last?.isNumber == true)
        return (isDevice ? "_" : "") + name
    }
}

/// Where an export's panel opens: a folder, and the one made for it, taken
/// away again if nothing came to be in it.
struct ExportStart: Equatable, Sendable {
    private(set) var folder: URL?
    /// `folder`, where it was not there before.
    private(set) var made: URL?
    /// What names each picture's or clip's own sub-folder, for Export Selected
    /// where that is not the same for all: by film or camera
    /// (`ExportSubfolder.kinds`). The panel then opens in the folder they are in.
    private(set) var each: ExportSubfolder.Naming?

    init() {}

    /// The sub-folder `naming` gives in `base`, made if it is not there; `base`
    /// itself where there is none, and where it cannot be made, on a drive that
    /// cannot be written to.
    init(_ naming: ExportSubfolder.Naming, in base: URL?) {
        folder = base
        guard let base, ExportDestination.isFolder(base), let sub = naming.folder(in: base) else { return }
        if ExportDestination.isFolder(sub) {
            folder = sub
        } else if (try? FileManager.default.createDirectory(at: sub, withIntermediateDirectories: false)) != nil {
            folder = sub
            made = sub
        }
    }

    /// `base`, each picture or clip to go into a sub-folder of its own there.
    init(each naming: ExportSubfolder.Naming, in base: URL?) {
        folder = base
        each = naming
    }

    /// Where in `chosen`, the folder chosen in the panel, one on `film` from
    /// `camera` goes: its own sub-folder, or `chosen` itself.
    func folder(in chosen: URL, film: String?, camera: ExportCamera) -> URL {
        guard var naming = each else { return chosen }
        naming.film = film
        naming.camera = camera
        return naming.folder(in: chosen) ?? chosen
    }

    /// `folder` there to write into, made if it is not.
    static func making(_ folder: URL) throws -> ExportStart {
        var start = ExportStart()
        start.folder = folder
        if !ExportDestination.isFolder(folder) {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
            start.made = folder
        }
        return start
    }

    /// The file `stem` in `folder`, numbered after `mark` where one of that name
    /// is there or among `taken`, paths in small letters.
    static func unused(_ stem: String, _ mark: String, _ suffix: String, in folder: URL, besides taken: Set<String>) -> URL {
        var file = folder.appendingPathComponent(stem + "." + suffix), n = 2
        while taken.contains(file.path.lowercased()) || FileManager.default.fileExists(atPath: file.path) {
            file = folder.appendingPathComponent("\(stem)\(mark)\(n).\(suffix)")
            n += 1
        }
        return file
    }

    /// Takes the folder made for the panel away again if it is empty: the
    /// panel was cancelled, another folder chosen, or nothing written. `rmdir`
    /// refuses a folder with anything in it.
    func tidy() {
        if let made { rmdir(made.path) }
    }
}
