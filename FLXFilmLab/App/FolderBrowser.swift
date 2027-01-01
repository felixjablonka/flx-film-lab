import Foundation
import os
import AVFoundation
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers
import CryptoKit

/// The folder in the sidebar: its pictures, which of them are selected, and
/// how each is flagged. The image on screen is the document's own
/// (`DocumentModel.fileURL`); the selection is what batch actions act on.
///
/// Its own object, which only the sidebar watches: a slider dragged changes
/// the document every tick, and the sidebar must not be laid out again for
/// that (1.4.0's lesson, README *Performance*).
@MainActor
final class FolderBrowser: ObservableObject {
    /// What a folder is read for: the Stills mode's pictures, or the Motion
    /// mode's clips.
    enum Kind {
        case pictures, clips
        var noun: String { self == .pictures ? "picture" : "clip" }
    }

    let kind: Kind

    init(kind: Kind = .pictures) {
        self.kind = kind
        thumbnails = ThumbnailStore(kind: kind)
        // The order is one setting for Stills and Motion, set from either
        // sidebar or the View menu: each follows it wherever it is set. With no
        // queue, and followed a moment later: given the main queue, whoever
        // changes a default waits there until this has run. Apple's RAW library
        // registers defaults of its own as it reads a process's first RAW, on
        // the thread that reads it, and where that was one of `shotDates`', the
        // main thread was waiting for it: a folder opened first, sorted by date
        // shot, hung the app (2.2.0 to 2.5.0).
        defaultsObserver = NotificationCenter.default.addObserver(
            forName: UserDefaults.didChangeNotification, object: nil, queue: nil) { [weak self] _ in
            Task { @MainActor [weak self] in self?.followStoredOrder() }
        }
    }

    /// How the sidebar orders a folder: by name as Finder sorts them, or by
    /// when each was shot (the camera's own date and time, to the hundredth
    /// where it records them; a movie's creation time; for a file with
    /// neither, when the file was made), names in order where those agree.
    enum Order: String, CaseIterable, Identifiable {
        case name
        case dateShot
        var id: String { rawValue }
        var title: String { self == .name ? "File Name" : "Date Shot" }

        static let key = "folderOrder"
        static var stored: Order { Order(rawValue: UserDefaults.standard.string(forKey: key) ?? "") ?? .name }
    }

    @Published private(set) var order: Order = .stored
    /// When each picture or clip of the folder was shot, once read.
    private var shotDates: [URL: Date] = [:]
    private var defaultsObserver: NSObjectProtocol?

    /// Sorts the folder by `order`, here and in the other mode's sidebar.
    func setOrder(_ order: Order) {
        UserDefaults.standard.set(order.rawValue, forKey: Order.key)
        followStoredOrder()
    }

    private func followStoredOrder() {
        let stored = Order.stored
        guard stored != order else { return }
        order = stored
        items = ordered(items)
    }

    /// `items` in the sidebar's order, the dates read that are not yet.
    private func ordered(_ items: [Item]) -> [Item] {
        switch order {
        case .name:
            return items.sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
        case .dateShot:
            let unread = items.map(\.url).filter { shotDates[$0] == nil }
            if !unread.isEmpty { shotDates.merge(Self.shotDates(unread, kind: kind)) { _, new in new } }
            return items.sorted { a, b in
                let first = shotDates[a.url] ?? .distantFuture, second = shotDates[b.url] ?? .distantFuture
                if first != second { return first < second }
                return a.name.localizedStandardCompare(b.name) == .orderedAscending
            }
        }
    }

    /// A picture or clip of the folder: a file, or a duplicate of one
    /// (Duplicates.swift), "DSC_0871.NEF 2", listed right after it.
    struct Item: Identifiable, Hashable {
        let url: URL
        let size: Int64
        var id: URL { url }
        var name: String { url.itemName }
    }

    /// Which pictures the sidebar lists.
    enum Filter: String, CaseIterable, Identifiable {
        case all = "All"
        case picks = "Picks"
        case withoutRejects = "No Rejects"
        var id: String { rawValue }
    }

    @Published private(set) var folder: URL?
    @Published private(set) var items: [Item] = []
    @Published var selection: Set<URL> = []
    @Published private(set) var flags: [URL: ImageLibrary.Flag] = [:]
    /// The pictures with settings of their own; the others open with the look
    /// on screen.
    @Published private(set) var edited: Set<URL> = []
    @Published var filter: Filter = .all
    /// The image on screen, for the sidebar to mark.
    @Published var current: URL?
    /// Whether there are settings copied, for Paste Settings to Selected.
    @Published var hasCopiedSettings = false
    /// The batch export under way, if one is.
    @Published var batch: BatchProgress? {
        didSet {
            if batch != nil, oldValue == nil, result != nil { result = nil }
            awake.isOn = batch != nil
        }
    }
    /// How the last export ended, until the next begins.
    @Published var result: BatchResult?
    private let awake = StayAwake()
    /// How many files are on their way to the Trash (Delete Rejected): some
    /// 10 ms each from iCloud Drive, 0.3 from the Mac's own disk.
    @Published var deleting = 0
    let thumbnails: ThumbnailStore
    /// The grid's larger pictures (FolderGrid), 768 px on the long side, sharp
    /// in its widest cells on a Retina screen, some 1.5 MB each: made when the
    /// grid first shows, at most 200 kept, let go when it closes.
    private(set) lazy var gridThumbnails: ThumbnailStore = {
        let store = ThumbnailStore(kind: kind, side: Self.gridSide)
        store.limit = 200
        store.printGate = printGate
        return store
    }()
    /// What the prints wait for: the picture being edited, its decode and
    /// frames (DocumentModel's gate), set by the model.
    var printGate: AheadGate? {
        didSet {
            thumbnails.printGate = printGate
            if gridMade { gridThumbnails.printGate = printGate }
        }
    }
    nonisolated static let gridSide = 768
    private var gridMade = false
    /// Where the flags and settings are kept, and the Save Settings Beside
    /// Images preference.
    weak var library: ImageLibrary? {
        didSet { savesSidecars = library?.savesSidecars ?? false }
    }
    /// A picture's own settings, if it has any (`DocumentModel.ownEdits`).
    var ownEdits: (URL) -> DocumentModel.ImageEdits? = { _ in nil }
    /// A clip's own grade, if it has one (`ClipModel.ownGrade`).
    var ownGrade: (URL) -> MotionLook? = { _ in nil }
    /// What Paste does to the selection: Paste Settings, or for clips Paste
    /// Look, if the mode has it.
    var pasteName = "Paste Settings"

    /// Save Settings Beside Images: each picture's settings and flag also in
    /// a file beside it (`ImageLibrary`).
    @Published var savesSidecars = false {
        didSet {
            if library?.savesSidecars != savesSidecars { library?.savesSidecars = savesSidecars }
        }
    }

    /// A row has come into view: its picture, the print if it has settings
    /// of its own.
    func requestThumbnail(_ url: URL) {
        switch kind {
        case .pictures: thumbnails.request(url, edits: ownEdits(url))
        case .clips: thumbnails.requestClip(url, grade: ownGrade(url))
        }
    }

    /// A cell of the grid has come into view: its picture at the grid's size,
    /// the sidebar's meanwhile, so an edited picture shows its print at once.
    func requestGridThumbnail(_ url: URL) {
        gridMade = true
        let interim = thumbnails.images[url]
        switch kind {
        case .pictures: gridThumbnails.request(url, edits: ownEdits(url), interim: interim)
        case .clips: gridThumbnails.requestClip(url, grade: ownGrade(url), interim: interim)
        }
    }

    /// The grid has closed: its pictures go, and nothing more is read for it.
    func closeGrid() {
        if gridMade { gridThumbnails.forgetAll() }
    }

    /// The pictures the sidebar lists, in its order.
    var shown: [Item] { filter == .all ? items : items.filter { lists($0.url) } }

    private func lists(_ url: URL) -> Bool {
        switch filter {
        case .all: return true
        case .picks: return flags[url] == .pick
        case .withoutRejects: return flags[url] != .reject
        }
    }

    /// The selection in the sidebar's order, rejects left out: what a batch
    /// action acts on.
    var selectedForBatch: [URL] {
        items.map(\.url).filter { selection.contains($0) && flags[$0] != .reject }
    }

    /// How many of the selection are rejects, which batch actions leave out.
    var selectedRejects: Int { selection.filter { flags[$0] == .reject }.count }

    /// How many of the folder are rejects, whatever the filter shows.
    var rejects: Int { flags.values.filter { $0 == .reject }.count }

    /// The folder in one line, for the heads of the sidebar and the grid.
    var summary: String {
        if deleting > 0 { return "Moving \(deleting) to the Trash…" }
        let shown = shown.count, all = items.count
        let picks = flags.values.filter { $0 == .pick }.count
        var parts = [shown == all ? "\(all) \(kind.noun)\(all == 1 ? "" : "s")" : "\(shown) of \(all)"]
        if picks > 0 { parts.append("\(picks) picked") }
        if rejects > 0 { parts.append("\(rejects) rejected") }
        return parts.joined(separator: " · ")
    }

    /// What Delete Rejected would do: the whole folder's rejects, not the
    /// selection's alone.
    var rejectedPlan: RejectedPlan { RejectedPlan(items: items.map(\.url), flags: flags) }

    /// What to show in the place of `url` once `gone` are off the list: the
    /// next after it that stays, else the nearest before it, of those the
    /// filter shows, else of all. None when nothing stays.
    func survivor(of url: URL, leaving gone: Set<URL>) -> URL? {
        let all = items.map(\.url)
        let at = all.firstIndex(of: url) ?? 0
        let order = Array(all[at...]) + all[..<at].reversed()
        let listed = Set(shown.map(\.url))
        return order.first { !gone.contains($0) && listed.contains($0) } ?? order.first { !gone.contains($0) }
    }

    /// The picture `offset` places from `url` among those listed.
    func neighbour(of url: URL, offset: Int) -> URL? {
        let list = shown
        guard let j = place(from: url, offset: offset) else { return list.first?.url }
        return list.indices.contains(j) ? list[j].url : nil
    }

    /// Where `offset` places from `url` is among those listed, which may be
    /// past either end; none if the folder has no such picture. One the filter
    /// has just left out, rejected under No Rejects, is stepped from where it
    /// was: the next listed after it has moved up into its place, and is one
    /// step on; a row up or down is counted from there.
    func place(from url: URL, offset: Int) -> Int? {
        guard let i = items.firstIndex(where: { $0.url == url }) else { return nil }
        let at = items[..<i].reduce(0) { $0 + (lists($1.url) ? 1 : 0) }
        return !lists(url) && offset == 1 ? at : at + offset
    }

    /// The folder's files, `items`, and their duplicates that `records` keep
    /// and have not deleted, each with its flag and whether it has settings
    /// of its own.
    func show(_ folder: URL, items: [Item], records: [URL: ImageLibrary.Record]) {
        if folder != self.folder { shotDates = [:] }
        self.folder = folder
        var all = items
        var sizes: [URL: Int64] = [:]
        for item in items { sizes[item.url] = item.size }
        var kept: [URL: ImageLibrary.Record] = [:]
        for (url, record) in records where record.removed != true {
            if url.isDuplicate {
                guard let size = sizes[url.itemFile] else { continue }
                all.append(Item(url: url, size: size))
            }
            kept[url] = record
        }
        self.items = ordered(all)
        flags = kept.compactMapValues(\.flag)
        // A picture's settings of its own, a clip's look.
        edited = Set(kept.filter { kind == .pictures ? $0.value.edits != nil : $0.value.look != nil }.keys)
        selection = selection.filter { url in all.contains { $0.url == url } }
        thumbnails.forgetAll()
        closeGrid()
    }

    // MARK: Where an export starts

    /// The days `shotDays` found for these files, for the next export.
    private var daysShot: (files: [URL], days: (first: ExportSubfolder.Day, last: ExportSubfolder.Day)?)?
    private var isStartingExport = false

    /// Where the panel of an export from `source` opens, given to `then`: the
    /// folder Settings has exports start in, or the sub-folder of it that they
    /// name (`ExportDestination`, `ExportSubfolder`), made if it is not there.
    /// At once, unless the sub-folder's name needs the days the folder's first
    /// and last were shot or the camera: these are read off the main thread, half
    /// a millisecond a picture, `slow` called if it takes longer than one waits
    /// for unawares. `item` is what is exported, for a folder with nothing
    /// listed in it; `one` its film and how to read its camera, nil for Export
    /// Selected, which finds each its own sub-folder (`ExportStart.each`).
    func startExport(from source: URL?, item: URL?, one: (film: String?, camera: @Sendable () -> ExportCamera)?,
                     _ defaults: UserDefaults, slow: @escaping @MainActor @Sendable () -> Void = {},
                     then: @escaping @MainActor @Sendable (ExportStart) -> Void) {
        guard !isStartingExport else { return }
        let base = ExportDestination.start(for: source, defaults)
        var naming = ExportSubfolder.Naming(defaults, source: source)
        naming.film = one?.film
        let sorts = one == nil && !naming.subfolder.kinds.isEmpty
        let start: @Sendable (ExportSubfolder.Naming) -> ExportStart = {
            sorts ? ExportStart(each: $0, in: base) : ExportStart($0, in: base)
        }
        let listed = source?.standardizedFileURL == folder?.standardizedFileURL
            ? items.map(\.url).filter { !$0.isDuplicate } : []
        var unread = naming.subfolder.readsShot ? source : nil
        if let daysShot, !listed.isEmpty, daysShot.files == listed {
            (naming.shot, naming.last) = (daysShot.days?.first, daysShot.days?.last)
            unread = nil
        }
        let camera = naming.subfolder.namesCamera ? one?.camera : nil
        guard unread != nil || camera != nil else { return then(start(naming)) }
        isStartingExport = true
        let kind = kind
        let waiting = Task {
            try? await Task.sleep(for: .milliseconds(300))
            if !Task.isCancelled { slow() }
        }
        Task { [naming, unread] in
            let read = await Task.detached(priority: .userInitiated) {
                var naming = naming
                if let unread {
                    var files = listed.isEmpty ? Self.listing(unread, kind: kind).map(\.url) : listed
                    if files.isEmpty, let item { files = [item.itemFile] }
                    let days = Self.shotDays(of: files, kind: kind)
                    (naming.shot, naming.last) = (days?.first, days?.last)
                }
                if let camera { naming.camera = camera() }
                return naming
            }.value
            waiting.cancel()
            if unread != nil, !listed.isEmpty {
                daysShot = (listed, read.shot.flatMap { first in read.last.map { (first, $0) } })
            }
            // the panel from the run loop, not from within this task: a modal
            // one would hold up every other the main thread has to run
            RunLoop.main.perform {
                MainActor.assumeIsolated {
                    self.isStartingExport = false
                    then(start(read))
                }
            }
        }
    }

    func setFlag(_ flag: ImageLibrary.Flag?, for url: URL) { flags[url] = flag }

    func markEdited(_ url: URL) {
        if !edited.contains(url) { edited.insert(url) }
    }

    /// A duplicate just made: listed after its file and the file's other
    /// duplicates, with the flag and the settings it was given.
    func add(duplicate url: URL, flag: ImageLibrary.Flag?, edited hasEdits: Bool) {
        guard let file = items.first(where: { $0.url == url.itemFile }), !items.contains(where: { $0.url == url })
        else { return }
        flags[url] = flag
        if hasEdits { edited.insert(url) }
        items = ordered(items + [Item(url: url, size: file.size)])
    }

    /// Duplicates deleted, or files gone to the Trash with theirs: out of the
    /// list, the selection and the flags.
    func remove(_ urls: Set<URL>) {
        items.removeAll { urls.contains($0.url) }
        selection.subtract(urls)
        for url in urls {
            flags[url] = nil
            edited.remove(url)
        }
        // never nothing selected with a picture on screen
        if selection.isEmpty, let current, items.contains(where: { $0.url == current }) { selection = [current] }
    }

    /// One spelling for each file: absolute, with no base URL and no `.` or
    /// `..`, so the same picture reached from the sidebar, an Open panel,
    /// Finder or a drop compares equal. A listing's URLs are relative to the
    /// folder's, which `==` tells apart from the same file's absolute URL.
    nonisolated static func canonical(_ url: URL) -> URL {
        let file = URL(fileURLWithPath: url.absoluteURL.standardizedFileURL.path)
        return url.isDuplicate ? file.duplicate(url.duplicateNumber) : file
    }

    /// Every image type for `listing`'s pictures, not only RAW files: for the
    /// app's tests, whose pictures are TIFFs they write.
    nonisolated(unsafe) static var listsEveryImage = false

    /// A folder's pictures, by name as Finder sorts them: its RAW files, which
    /// the film is made from. A JPEG or TIFF beside them, often an export or a
    /// Photoshop edit of one, is left out (it still opens on its own), as is a
    /// hidden file. Sidecars (`.flx`) are not images. For `.clips`, its movies.
    nonisolated static func listing(_ folder: URL, kind: Kind = .pictures) -> [Item] {
        let keys: Set<URLResourceKey> = [.fileSizeKey, .contentTypeKey, .isRegularFileKey]
        let urls = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: Array(keys),
                                                                 options: [.skipsHiddenFiles])) ?? []
        return urls.compactMap { url -> Item? in
            guard let values = try? url.resourceValues(forKeys: keys), values.isRegularFile == true,
                  let type = values.contentType ?? UTType(filenameExtension: url.pathExtension) else { return nil }
            switch kind {
            case .pictures where listsEveryImage:
                guard type.conforms(to: .image), !type.conforms(to: .svg), !type.conforms(to: .movie) else { return nil }
            case .pictures:
                guard RawLoader.isRawFile(url) else { return nil }
            case .clips:
                guard type.conforms(to: .movie) else { return nil }
            }
            return Item(url: canonical(url), size: Int64(values.fileSize ?? 0))
        }
        .sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
    }

    /// When each of `urls` was shot, for `Order.dateShot`: a picture's EXIF
    /// date and time of the original, a movie's creation time, and for a file
    /// that records neither, when the file was made. Read side by side, about
    /// half a millisecond a NEF on an M4 Pro (4 ms one after another).
    nonisolated static func shotDates(_ urls: [URL], kind: Kind) -> [URL: Date] {
        var found = [Date?](repeating: nil, count: urls.count)
        found.withUnsafeMutableBufferPointer { buffer in
            // each iteration writes its own slot, and none reads another's
            nonisolated(unsafe) let slots = buffer
            DispatchQueue.concurrentPerform(iterations: urls.count) { i in
                // a duplicate was shot when its file was
                let file = urls[i].itemFile
                slots[i] = (kind == .pictures ? photoDate(file) : movieDate(file))
                    ?? madeDate(file)
            }
        }
        var dates: [URL: Date] = [:]
        for (i, url) in urls.enumerated() {
            if let date = found[i] { dates[url] = date }
        }
        return dates
    }

    /// The days the first and the last of `files` were shot, a folder's, for a
    /// sub-folder named after them (`ExportSubfolder`): a picture's as its
    /// camera's clock had it, wherever it has travelled since; a clip's here, as
    /// movies record a moment and no zone. A file iCloud keeps only in the cloud
    /// goes by when it was made: reading it would wait for its download.
    nonisolated static func shotDays(of files: [URL], kind: Kind) -> (first: ExportSubfolder.Day, last: ExportSubfolder.Day)? {
        let away = Set(files.filter(isInCloudOnly))
        var dates = shotDates(files.filter { !away.contains($0) }, kind: kind)
        for file in away { dates[file] = madeDate(file) }
        func day(_ shot: (key: URL, value: Date)) -> ExportSubfolder.Day {
            if kind == .pictures, !away.contains(shot.key), let day = photoDay(shot.key) { return day }
            return .init(shot.value)
        }
        let byTime: ((key: URL, value: Date), (key: URL, value: Date)) -> Bool = { ($0.value, $0.key.path) < ($1.value, $1.key.path) }
        guard let first = dates.min(by: byTime), let last = dates.max(by: byTime) else { return nil }
        return (day(first), day(last))
    }

    /// Whether only `url`'s name and size are on this Mac, its contents in
    /// iCloud (Optimise Mac Storage).
    nonisolated static func isInCloudOnly(_ url: URL) -> Bool {
        var info = stat()
        return lstat(url.path, &info) == 0 && info.st_flags & UInt32(SF_DATALESS) != 0
    }

    nonisolated private static func madeDate(_ url: URL) -> Date? {
        (try? url.resourceValues(forKeys: [.creationDateKey]))?.creationDate
    }

    /// The day in the text `photoDate` reads: the camera's own, not this
    /// Mac's at that moment.
    nonisolated static func photoDay(_ url: URL) -> ExportSubfolder.Day? {
        let options = [kCGImageSourceShouldCache: false] as CFDictionary
        guard let source = CGImageSourceCreateWithURL(url as CFURL, options),
              let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, options) as? [CFString: Any] else {
            return nil
        }
        let exif = properties[kCGImagePropertyExifDictionary] as? [CFString: Any]
        let tiff = properties[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        let texts = [exif?[kCGImagePropertyExifDateTimeOriginal], exif?[kCGImagePropertyExifDateTimeDigitized],
                     tiff?[kCGImagePropertyTIFFDateTime]]
        for case let text as String in texts where exifDate(text, subseconds: nil, offset: nil) != nil {
            let numbers = text.split { !$0.isNumber }.compactMap { Int($0) }
            return .init(year: numbers[0], month: numbers[1], day: numbers[2])
        }
        return nil
    }

    /// A picture's EXIF date and time of the original, with its hundredths
    /// and its time zone where the camera wrote them; else when it was
    /// digitised, or the TIFF date.
    nonisolated static func photoDate(_ url: URL) -> Date? {
        let options = [kCGImageSourceShouldCache: false] as CFDictionary
        guard let source = CGImageSourceCreateWithURL(url as CFURL, options),
              let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, options) as? [CFString: Any] else {
            return nil
        }
        let exif = properties[kCGImagePropertyExifDictionary] as? [CFString: Any]
        if let original = exif?[kCGImagePropertyExifDateTimeOriginal] as? String,
           let date = exifDate(original, subseconds: exif?[kCGImagePropertyExifSubsecTimeOriginal] as? String,
                               offset: exif?[kCGImagePropertyExifOffsetTimeOriginal] as? String) {
            return date
        }
        if let digitized = exif?[kCGImagePropertyExifDateTimeDigitized] as? String,
           let date = exifDate(digitized, subseconds: exif?[kCGImagePropertyExifSubsecTimeDigitized] as? String,
                               offset: exif?[kCGImagePropertyExifOffsetTimeDigitized] as? String) {
            return date
        }
        let tiff = properties[kCGImagePropertyTIFFDictionary] as? [CFString: Any]
        return (tiff?[kCGImagePropertyTIFFDateTime] as? String).flatMap { exifDate($0, subseconds: nil, offset: nil) }
    }

    /// "2026:10:14 13:15:13", its hundredths ("28") and its offset ("+02:00")
    /// as a date. Without an offset the time is read as UTC, so pictures of
    /// one camera keep their order among themselves.
    nonisolated static func exifDate(_ text: String, subseconds: String?, offset: String?) -> Date? {
        let numbers = text.split { !$0.isNumber }.compactMap { Int($0) }
        guard numbers.count >= 6, numbers[0] > 0, numbers[1] > 0, numbers[2] > 0 else { return nil }
        var seconds = 0
        if let offset, offset.count >= 6, let sign = offset.first, sign == "+" || sign == "-" {
            let parts = offset.dropFirst().split(separator: ":").compactMap { Int($0) }
            if parts.count == 2 { seconds = (sign == "-" ? -1 : 1) * (parts[0] * 3600 + parts[1] * 60) }
        }
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = TimeZone(secondsFromGMT: seconds) ?? .gmt
        let parts = DateComponents(year: numbers[0], month: numbers[1], day: numbers[2],
                                   hour: numbers[3], minute: numbers[4], second: numbers[5])
        guard let date = calendar.date(from: parts) else { return nil }
        let digits = subseconds?.filter(\.isNumber) ?? ""
        return date.addingTimeInterval(digits.isEmpty ? 0 : Double("0." + digits) ?? 0)
    }

    /// A movie's creation time, from its movie header (`moov`'s `mvhd`):
    /// seconds since 1904, which cameras set to when they began recording.
    /// Only box headers are read, wherever in the file the movie box lies.
    nonisolated static func movieDate(_ url: URL) -> Date? {
        guard let file = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? file.close() }
        guard let size = try? file.seekToEnd() else { return nil }
        func be(_ data: Data, _ at: Int, _ count: Int) -> UInt64 {
            data[at..<(at + count)].reduce(0) { $0 << 8 | UInt64($1) }
        }
        func box(at offset: UInt64, reading count: Int) -> (length: UInt64, header: UInt64, type: String, data: Data)? {
            guard (try? file.seek(toOffset: offset)) != nil,
                  let data = try? file.read(upToCount: count), data.count >= 8 else { return nil }
            var length = be(data, 0, 4), header: UInt64 = 8
            if length == 1 {
                guard data.count >= 16 else { return nil }
                length = be(data, 8, 8)
                header = 16
            } else if length == 0 {
                length = size - offset
            }
            guard length >= header else { return nil }
            return (length, header, String(decoding: data[4..<8], as: UTF8.self), data)
        }
        var at: UInt64 = 0
        while at + 8 <= size, let top = box(at: at, reading: 16) {
            if top.type == "moov" {
                var child = at + top.header
                while child + 8 <= at + top.length, let inner = box(at: child, reading: 28) {
                    if inner.type == "mvhd", inner.data.count >= 28 {
                        let body = Int(inner.header)
                        let created = inner.data[body] == 1 ? be(inner.data, body + 4, 8) : be(inner.data, body + 4, 4)
                        return created > 0 ? Date(timeIntervalSince1970: TimeInterval(created) - 2_082_844_800) : nil
                    }
                    child += inner.length
                }
                return nil
            }
            at += top.length
        }
        return nil
    }
}

/// The sidebar's pictures, 256 px on the long side.
///
/// A picture with no settings of its own shows the camera's preview, read out
/// of the file (about 25 ms for a NEF). One with settings of its own shows its
/// print: from the preview on screen when it was last there, from the disk
/// cache, or made in the background, one at a time (about 0.45 s, nearly all
/// of it the RAW's decode). Only the rows on screen ask, a few files at a
/// time, and at most `limit` pictures are kept in memory.
@MainActor
final class ThumbnailStore: ObservableObject {
    /// The sidebar's long side; the grid's store asks for larger (`side`).
    nonisolated static let size = 256
    /// Pictures or clips: a clip's thumbnail is a frame of it, as QuickTime
    /// shows it, log footage and all.
    let kind: FolderBrowser.Kind
    /// The long side of this store's pictures, px.
    let side: Int

    init(kind: FolderBrowser.Kind = .pictures, side: Int = ThumbnailStore.size) {
        self.kind = kind
        self.side = side
    }
    @Published private(set) var images: [URL: CGImage] = [:]
    /// The print each picture shows, by its key; none for a camera preview.
    private var shownPrint: [URL: String] = [:]
    private var reading: Set<URL> = []
    private var lastUsed: [URL: Int] = [:]
    private var clock = 0
    var limit = 400
    private let previews: OperationQueue = {
        let q = OperationQueue()
        q.maxConcurrentOperationCount = 3
        q.qualityOfService = .utility
        return q
    }()
    private let printer = PrintThumbnailMaker()
    /// Each print waits while the editor is busy (`AheadGate.waitWhileBusy`).
    var printGate: AheadGate? {
        get { printer.gate }
        set { printer.gate = newValue }
    }
    private let clipMaker = ClipPrintMaker()
    private var printing: Set<String> = []
    /// What `forgetAll` has let go: a preview read before it lands nowhere.
    private var round = 0

    /// Where the tests keep their prints instead.
    nonisolated(unsafe) static var cacheDirectoryOverride: URL?

    nonisolated static var cacheDirectory: URL {
        if let override = cacheDirectoryOverride { return override }
        return FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("lab.flx.FLXFilmLab", isDirectory: true)
            .appendingPathComponent("Thumbnails", isDirectory: true)
    }

    /// The key of a picture's print: the file as it is on disk, the settings
    /// it is printed with, and the app that prints it. A border is not in
    /// it: the small pictures are shown without.
    nonisolated static func printKey(_ url: URL, edits: DocumentModel.ImageEdits, side: Int = size) -> String {
        var edits = edits
        edits.recipe.border = nil
        return printKey(url, settings: json(edits), side: side)
    }

    /// A clip's graded frame, by its grade.
    nonisolated static func printKey(_ url: URL, grade: MotionLook, side: Int = size) -> String {
        printKey(url, settings: json(grade), side: side)
    }

    nonisolated private static func json<T: Encodable>(_ value: T) -> String {
        let encoder = JSONEncoder()
        encoder.outputFormatting = .sortedKeys
        return (try? encoder.encode(value)).map { String(decoding: $0, as: UTF8.self) } ?? ""
    }

    /// What renders the prints, as build.sh hashes it into the app: its
    /// engine, shaders and packs. An update that changes none of them keeps
    /// every print; without a bundle (the tests, the tools), the version.
    nonisolated static let renderFingerprint: String =
        Bundle.main.object(forInfoDictionaryKey: "FLXRenderFingerprint") as? String ?? Exporter.Provenance.software
    /// How PrintThumbnailMaker makes a print: raised when that changes, as
    /// the fingerprint changes with the engine. 2: decoded near its size.
    nonisolated static let printMethod = 2

    nonisolated private static func printKey(_ url: URL, settings: String, side: Int) -> String {
        let values = try? url.itemFile.resourceValues(forKeys: [.contentModificationDateKey, .fileSizeKey])
        let made = "\(renderFingerprint)|\(printMethod)|\(values?.contentModificationDate?.timeIntervalSince1970 ?? 0)|"
            + "\(values?.fileSize ?? 0)|\(settings)"
        // one folder an item and a size: a duplicate's print never clears its
        // file's, nor the grid's the sidebar's
        var item = url.isDuplicate ? "\(url.path)#\(url.duplicateNumber)" : url.path
        if side != size { item += "@\(side)" }
        return hash(item) + "/" + hash(made)
    }

    nonisolated private static func hash(_ text: String) -> String {
        SHA256.hash(data: Data(text.utf8)).prefix(16).map { String(format: "%02x", $0) }.joined()
    }

    /// Show `url`'s picture: its print, when it has settings of its own
    /// (`edits`), otherwise the camera's preview; until its print is made,
    /// `interim` if given (the sidebar's smaller one, for the grid).
    func request(_ url: URL, edits: DocumentModel.ImageEdits?, interim: CGImage? = nil) {
        clock += 1
        lastUsed[url] = clock
        guard let edits else {
            if shownPrint[url] != nil { shownPrint[url] = nil; images[url] = nil }
            readPreview(url)
            return
        }
        let key = Self.printKey(url, edits: edits, side: side)
        if shownPrint[url] == key { return }
        if let cached = Self.loadCached(key) {
            put(cached, for: url, print: key)
            return
        }
        if images[url] == nil {
            // until its print is made: the one made before, by another version
            // or with other settings, else the smaller one, else the camera's
            if let earlier = Self.loadEarlier(key) { put(earlier, for: url, print: nil) }
            else if let interim { put(interim, for: url, print: nil) } else { readPreview(url) }
        }
        makePrint(url, edits: edits, key: key)
    }

    /// The print on screen, shrunk, for the picture it is of: no render of
    /// its own. Kept in the disk cache too.
    func setPrint(_ image: CGImage, for url: URL, edits: DocumentModel.ImageEdits) {
        guard let small = Self.shrink(image, to: side) else { return }
        let key = Self.printKey(url, edits: edits, side: side)
        put(small, for: url, print: key)
        DispatchQueue.global(qos: .utility).async { Self.saveCached(small, key: key) }
    }

    /// Make the prints of `jobs` in the background, after their settings were
    /// changed elsewhere than on screen (Paste Settings to Selected).
    func refresh(_ jobs: [(url: URL, edits: DocumentModel.ImageEdits)]) {
        for job in jobs where lastUsed[job.url] != nil { request(job.url, edits: job.edits) }
    }

    /// Show a clip's frame: graded with its own look, if it has one, made in
    /// the background and cached as a picture's print is; the frame as
    /// QuickTime shows it meanwhile, and for a clip with no look of its own.
    func requestClip(_ url: URL, grade: MotionLook?, interim: CGImage? = nil) {
        clock += 1
        lastUsed[url] = clock
        guard let grade else {
            if shownPrint[url] != nil { shownPrint[url] = nil; images[url] = nil }
            readPreview(url)
            return
        }
        let key = Self.printKey(url, grade: grade, side: side)
        if shownPrint[url] == key { return }
        if let cached = Self.loadCached(key) {
            put(cached, for: url, print: key)
            return
        }
        if images[url] == nil {
            if let earlier = Self.loadEarlier(key) { put(earlier, for: url, print: nil) }
            else if let interim { put(interim, for: url, print: nil) } else { readPreview(url) }
        }
        guard !printing.contains(key) else { return }
        printing.insert(key)
        let maker = clipMaker, round = clipMaker.round, side = side
        Task { [weak self] in
            let image = await maker.make(url.itemFile, grade: grade, round: round, side: side)
            guard let self else { return }
            self.printing.remove(key)
            guard let image, let small = Self.shrink(image, to: side) else { return }
            DispatchQueue.global(qos: .utility).async { Self.saveCached(small, key: key) }
            self.put(small, for: url, print: key)
        }
    }

    /// The graded frames of clips whose look changed elsewhere than on screen
    /// (Paste Look to Selected), or on screen (the clip's look, once settled).
    func refreshClips(_ jobs: [(url: URL, grade: MotionLook)]) {
        for job in jobs where lastUsed[job.url] != nil { requestClip(job.url, grade: job.grade) }
    }

    func forgetAll() {
        round += 1
        previews.cancelAllOperations()
        printer.cancelAll()
        clipMaker.cancelAll()
        images = [:]
        shownPrint = [:]
        reading = []
        lastUsed = [:]
        printing = []
    }

    /// Short of memory: keep only the most recently shown.
    func trim(keeping count: Int = 60) {
        let keep = Set(lastUsed.sorted { $0.value > $1.value }.prefix(count).map(\.key))
        for url in images.keys where !keep.contains(url) {
            images[url] = nil
            shownPrint[url] = nil
            lastUsed[url] = nil
        }
    }

    private func put(_ image: CGImage, for url: URL, print key: String?) {
        images[url] = image
        shownPrint[url] = key
        if images.count > limit { trim(keeping: limit * 3 / 4) }
    }

    private func readPreview(_ url: URL) {
        guard images[url] == nil, !reading.contains(url) else { return }
        reading.insert(url)
        let kind = self.kind, side = side, round = round
        previews.addOperation { [weak self] in
            let thumb = kind == .clips ? Self.clipFrame(url.itemFile, side: side) : Self.cameraPreview(url.itemFile, side: side)
            Task { @MainActor in
                // one read before forgetAll goes nowhere
                guard let self, self.round == round else { return }
                self.reading.remove(url)
                // A print that came in meanwhile stays.
                if let thumb, self.shownPrint[url] == nil { self.put(thumb, for: url, print: nil) }
            }
        }
    }

    private func makePrint(_ url: URL, edits: DocumentModel.ImageEdits, key: String) {
        guard !printing.contains(key) else { return }
        printing.insert(key)
        let side = side
        printer.make(url.itemFile, edits: edits, side: side) { [weak self] image in
            Task { @MainActor in
                guard let self else { return }
                self.printing.remove(key)
                guard let image, let small = Self.shrink(image, to: side) else { return }
                DispatchQueue.global(qos: .utility).async { Self.saveCached(small, key: key) }
                self.put(small, for: url, print: key)
            }
        }
    }

    /// The camera's own preview of a file, from its embedded JPEG where it has
    /// one, upright.
    nonisolated static func cameraPreview(_ url: URL, side: Int = size) -> CGImage? {
        guard let source = CGImageSourceCreateWithURL(url as CFURL, [kCGImageSourceShouldCache: false] as CFDictionary)
        else { return nil }
        let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageIfAbsent: true,
                                        kCGImageSourceThumbnailMaxPixelSize: side,
                                        kCGImageSourceCreateThumbnailWithTransform: true,
                                        kCGImageSourceShouldCacheImmediately: true]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
    }

    /// A frame of a clip a tenth of the way in (at most a second), upright, as
    /// AVFoundation shows it: log footage looks flat, as in QuickTime.
    nonisolated static func clipFrame(_ url: URL, side: Int = size) -> CGImage? {
        let asset = AVURLAsset(url: url)
        let generator = AVAssetImageGenerator(asset: asset)
        generator.appliesPreferredTrackTransform = true
        generator.maximumSize = CGSize(width: side, height: side)
        let done = DispatchSemaphore(value: 0)
        nonisolated(unsafe) var frame: CGImage?
        Task.detached {
            let duration = (try? await asset.load(.duration)).map(CMTimeGetSeconds) ?? 0
            let at = CMTime(seconds: min(1, max(0, duration / 10)), preferredTimescale: 600)
            frame = try? await generator.image(at: at).image
            done.signal()
        }
        done.wait()
        return frame
    }

    /// `image` at `size` px on its long side, in its own colour space.
    nonisolated static func shrink(_ image: CGImage, to size: Int = ThumbnailStore.size) -> CGImage? {
        let scale = min(1, Double(size) / Double(max(image.width, image.height)))
        let w = max(1, Int((Double(image.width) * scale).rounded())), h = max(1, Int((Double(image.height) * scale).rounded()))
        let space = image.colorSpace ?? CGColorSpace(name: CGColorSpace.sRGB)!
        guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0, space: space,
                                  bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue
                                      | CGBitmapInfo.byteOrder32Little.rawValue) else { return nil }
        ctx.interpolationQuality = .high
        ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
        return ctx.makeImage()
    }

    // MARK: The disk cache: one print a picture, the newest

    nonisolated private static func cacheFile(_ key: String) -> URL {
        cacheDirectory.appendingPathComponent(key + ".jpg")
    }

    nonisolated static func loadCached(_ key: String) -> CGImage? {
        let file = cacheFile(key)
        // asked of every row: a miss is no error for ImageIO to log
        guard FileManager.default.fileExists(atPath: file.path),
              let source = CGImageSourceCreateWithURL(file as CFURL, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }

    /// The print kept for the same picture under another key: made by an
    /// earlier version, or with settings since changed. Each picture's folder
    /// holds its latest print only (`saveCached`).
    nonisolated static func loadEarlier(_ key: String) -> CGImage? {
        let folder = cacheFile(key).deletingLastPathComponent()
        guard let files = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil),
              let file = files.first(where: { $0.pathExtension == "jpg" }),
              let source = CGImageSourceCreateWithURL(file as CFURL, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }

    nonisolated static func saveCached(_ image: CGImage, key: String) {
        let file = cacheFile(key)
        let folder = file.deletingLastPathComponent()
        let fm = FileManager.default
        // The print before goes: nothing asks for it unless its settings come back.
        if let old = try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil) {
            for f in old where f.lastPathComponent != file.lastPathComponent { try? fm.removeItem(at: f) }
        }
        try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
        guard let dest = CGImageDestinationCreateWithURL(file as CFURL, UTType.jpeg.identifier as CFString, 1, nil)
        else { return }
        CGImageDestinationAddImage(dest, image, [kCGImageDestinationLossyCompressionQuality: 0.85] as CFDictionary)
        CGImageDestinationFinalize(dest)
    }
}

/// Makes the sidebar's prints off the main thread, one after another at
/// utility priority, on a renderer of its own, so the picture on screen
/// prints as fast as before. Each is metered on its own small decode, as the
/// picture would be on screen.
final class PrintThumbnailMaker: @unchecked Sendable {
    private let queue = DispatchQueue(label: "lab.flx.FLXFilmLab.thumbnail-prints", qos: .utility)
    private var renderer: Renderer?
    private let lock = NSLock()
    private var generation = 0

    /// The editor's gate, which each print waits at: set once, before the
    /// first print.
    var gate: AheadGate?

    func make(_ url: URL, edits: DocumentModel.ImageEdits, side: Int = ThumbnailStore.size,
              done: @escaping @Sendable (CGImage?) -> Void) {
        lock.lock(); let mine = generation; lock.unlock()
        queue.async {
            let current = { self.lock.lock(); defer { self.lock.unlock() }; return mine == self.generation }
            guard current() else { return done(nil) }
            // the picture being edited first: its decode, its frames
            self.gate?.waitWhileBusy { !current() }
            guard current() else { return done(nil) }
            done(autoreleasepool { self.render(url, edits: edits, side: side) })
        }
    }

    func cancelAll() {
        lock.lock(); generation += 1; lock.unlock()
    }

    private func render(_ url: URL, edits: DocumentModel.ImageEdits, side: Int) -> CGImage? {
        do {
            if renderer == nil { renderer = try Renderer() }
            guard let renderer else { return nil }
            let film = try? PackLibrary.shared.pack(edits.recipe.filmStock)
            let options = RawLoader.Options(whiteBalance: edits.whiteBalance,
                                            filmReference: film?.referenceIlluminant ?? "D55",
                                            temperature: edits.customTemperature, tint: edits.customTint,
                                            maxDimension: max(512, side), nearSize: true)
            let decoded = try RawLoader.load(url: url, options: options)
            let resolved = try RenderEngine.resolved(edits.recipe, pixels: decoded.pixels,
                                                     width: decoded.width, height: decoded.height)
            // A new image clears the last one's dodge and burn.
            renderer.setImage(decoded.pixels, width: decoded.width, height: decoded.height)
            renderer.grainSeed = Renderer.grainSeed(for: url)
            let setup = try RenderSetupBuilder.build(recipe: resolved, exposureEV: Float(resolved.exposureEV))
            let masks = resolved.masks.filter(\.enabled)
            if !masks.isEmpty {
                renderer.setDodgeBurnMap(MaskRasterizer.rasterize(masks: masks, width: decoded.width, height: decoded.height))
            }
            _ = try renderer.render(setup: setup, recipe: resolved)
            return renderer.makeDisplayImage(colorSpaceName: resolved.outputColorSpace)
        } catch {
            return nil
        }
    }
}

/// Grades the sidebar's clip frames off the main thread, one at a time, in
/// the order asked: the frame the thumbnail shows, read as the preview reads
/// it, metered for the stock as Auto exposure meters the clip, its look baked
/// and the frame graded with it, effects and all.
actor ClipPrintMaker {
    private var pipeline: FramePipeline?
    private var baker: LookBakeEngine?
    /// The job asked for last; each waits for the one before it.
    private var last: Task<Void, Never>?
    private var waiting = 0
    private var release: Task<Void, Never>?
    nonisolated private let generation = OSAllocatedUnfairLock(initialState: 0)

    /// The jobs asked for now; `cancelAll` drops them, and those not started
    /// give nothing.
    nonisolated var round: Int { generation.withLock { $0 } }
    nonisolated func cancelAll() { generation.withLock { $0 += 1 } }
    nonisolated private func isCurrent(_ round: Int) -> Bool { generation.withLock { $0 == round } }

    func make(_ url: URL, grade: MotionLook, round: Int, side: Int = ThumbnailStore.size) async -> CGImage? {
        release?.cancel()
        waiting += 1
        let before = last
        let job = Task { () -> CGImage? in
            await before?.value
            guard self.isCurrent(round) else { return nil }
            return await self.render(url, grade: grade, round: round, side: side)
        }
        last = Task { _ = await job.value }
        let image = await job.value
        waiting -= 1
        if waiting == 0 { releaseWhenIdle() }
        return image
    }

    /// The pipeline and the baker hold some 60 MB: let them go once the
    /// sidebar has had its frames a while.
    private func releaseWhenIdle() {
        release = Task {
            try? await Task.sleep(for: .seconds(10))
            guard !Task.isCancelled else { return }
            pipeline = nil
            baker = nil
        }
    }

    private func render(_ url: URL, grade: MotionLook, round: Int, side: Int) async -> CGImage? {
        do {
            let info = try await ClipInfo.load(url)
            var settings = grade.input
            settings.format = grade.input.format ?? info.detectedFormat
            var look = grade
            if look.recipe.autoExposure, let film = try? PackLibrary.shared.pack(look.recipe.filmStock),
               let luminance = try await ClipMeter.highlight(of: info, settings: settings) {
                look.recipe.exposureEV = Double(ClipMeter.exposure(highlight: luminance, film: film))
            }
            guard isCurrent(round), let frame = try await Self.frame(of: info) else { return nil }
            let baker = self.baker ?? LookBakeEngine()
            self.baker = baker
            let lut = try await baker.bake(look.recipe, input: (settings.format ?? .nlog).lutInput)
            if pipeline == nil { pipeline = try FramePipeline() }
            guard let pipeline, isCurrent(round) else { return nil }
            pipeline.setLUT(lut)
            let w = CVPixelBufferGetWidth(frame), h = CVPixelBufferGetHeight(frame)
            let scale = min(1, Double(side) / Double(max(w, h)))
            return try pipeline.thumbnail(frame, width: max(1, Int((Double(w) * scale).rounded())),
                                          height: max(1, Int((Double(h) * scale).rounded())),
                                          effects: look.effectsAsPrinted, settings: settings,
                                          quarterTurns: info.quarterTurns)
        } catch {
            return nil
        }
    }

    /// The frame the thumbnail shows, a tenth of the way in (at most a
    /// second), decoded as the preview decodes it.
    private static func frame(of info: ClipInfo) async throws -> CVPixelBuffer? {
        let asset = AVURLAsset(url: info.url)
        guard let track = try await asset.loadTracks(withMediaType: .video).first else { return nil }
        let reader = try AVAssetReader(asset: asset)
        let at = min(1, max(0, info.durationSeconds / 10))
        reader.timeRange = CMTimeRange(start: CMTime(seconds: at, preferredTimescale: 600),
                                       duration: CMTime(seconds: 1, preferredTimescale: 600))
        let output = AVAssetReaderTrackOutput(track: track, outputSettings: info.decodeAttributes)
        output.alwaysCopiesSampleData = false
        reader.add(output)
        defer { reader.cancelReading() }
        guard reader.startReading(), let sample = output.copyNextSampleBuffer() else { return nil }
        return CMSampleBufferGetImageBuffer(sample)
    }
}
