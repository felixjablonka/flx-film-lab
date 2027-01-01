import AppKit
import Foundation

/// An export of several, and of one clip: how far it is, what the toolbar's
/// Export would write next, and what keeps it going (`ExportButton` shows it).
extension FolderBrowser {
    struct BatchProgress: Equatable {
        var done: Int
        var total: Int
        var current: String
        var folder: URL
        /// How much work each is beside the others, a clip's file size. None:
        /// all the same, as pictures.
        var weights: [Double] = []
        /// When it began, by the clock that stands still while the Mac sleeps.
        var started = ProcessInfo.processInfo.systemUptime

        /// How much of it is done, `part` of the one being written included.
        func fraction(part: Double = 0) -> Double {
            guard total > 0 else { return 0 }
            let part = min(max(part, 0), 1), all = weights.reduce(0, +)
            guard weights.count == total, all > 0 else { return min((Double(done) + part) / Double(total), 1) }
            let now = done < total ? weights[done] * part : 0
            return min((weights.prefix(done).reduce(0, +) + now) / all, 1)
        }

        /// How long the rest takes at the pace so far, in words; nil while
        /// there is too little to go by.
        func timeLeft(part: Double = 0, now: TimeInterval = ProcessInfo.processInfo.systemUptime) -> String? {
            let done = fraction(part: part), gone = now - started
            guard done > 0, gone >= 3 else { return nil }
            return Self.words(secondsLeft: gone * (1 - done) / done)
        }

        static func words(secondsLeft seconds: Double) -> String {
            if seconds < 60 { return "Less than a minute left" }
            let minutes = Int((seconds / 60).rounded(.up))
            if minutes <= 90 { return "About \(minutes) min left" }
            let fives = Int((seconds / 300).rounded(.up)) * 5
            return "About \(fives / 60) h" + (fives % 60 == 0 ? "" : " \(fives % 60) min") + " left"
        }
    }

    /// How an export ended, for the panel under the button if it is open.
    struct BatchResult: Equatable {
        var title: String
        var folder: URL
        /// What could not be written, each with why.
        var failures: [String] = []

        init(title: String, folder: URL, failures: [String] = []) {
            self.title = title
            self.folder = folder
            self.failures = failures
        }

        /// A batch's.
        init(done: Int, total: Int, noun: String, cancelled: Bool, folder: URL, failures: [String]) {
            let title = cancelled ? "Export stopped after \(done) of \(total)"
                : failures.isEmpty ? "Exported \(total) \(noun)\(total == 1 ? "" : "s")"
                : "Exported \(total - failures.count) of \(total) \(noun)s"
            self.init(title: title, folder: folder, failures: failures)
        }
    }

    /// What Export in the toolbar writes: the picture or clip on screen, or,
    /// with several selected, those, the rejects left out.
    enum ExportTarget: Equatable {
        case onScreen
        case selection(Int)
    }

    /// The grid shows no one picture, so there the one selected is meant, even
    /// alone, and never one left open in the editor behind it.
    func exportTarget(inGrid: Bool) -> ExportTarget {
        if selection.count > 1 { return .selection(selectedForBatch.count) }
        if inGrid, let only = selection.first, only != current { return .selection(selectedForBatch.count) }
        return .onScreen
    }

    /// Whether Export in the toolbar asks which is meant: those selected, or
    /// only the one on screen among them. Not where that is the same one, and
    /// not in the grid, which shows no one picture.
    func exportAsks(inGrid: Bool) -> Bool {
        guard !inGrid, selection.count > 1 else { return false }
        let meant = selectedForBatch
        return !meant.isEmpty && meant != [current].compactMap { $0 }
    }

    /// The batch is at its `index`th.
    func advance(to index: Int, _ name: String) {
        guard var next = batch else { return }
        next.done = index
        next.current = name
        batch = next
    }
}

/// Keeps the Mac awake, and the app from being slowed down behind others,
/// while an export runs: it would stop where it was once the Mac went to sleep
/// by itself. The display still goes dark, and a closed lid still sleeps.
@MainActor
final class StayAwake {
    private var activity: NSObjectProtocol?

    var isOn: Bool {
        get { activity != nil }
        set {
            if newValue, activity == nil {
                activity = ProcessInfo.processInfo.beginActivity(options: .userInitiated, reason: "Exporting")
            } else if !newValue, let ending = activity {
                ProcessInfo.processInfo.endActivity(ending)
                activity = nil
            }
        }
    }
}

/// The exports of both halves, for quitting while one runs.
@MainActor
struct ExportsUnderWay {
    let stills: DocumentModel
    let motion: ClipModel

    var any: Bool { stills.browser.batch != nil || stills.isExportingOne || motion.isExporting }

    /// What to ask before quitting; nil with nothing that would be lost. One
    /// picture alone is not asked about: it is a few seconds, and finished.
    var question: (title: String, text: String)? {
        var titles: [String] = [], texts: [String] = []
        if let batch = stills.browser.batch {
            titles.append("Pictures are still being exported.")
            texts.append("\(batch.done) of \(batch.total) are done. If you quit, the picture being written now is finished, and the rest are not exported.")
        }
        if let batch = motion.browser.batch {
            titles.append("Clips are still being exported.")
            texts.append("\(batch.done) of \(batch.total) are done. If you quit, the clip being written now is not kept, and the rest are not exported.")
        } else if motion.isExporting {
            titles.append("A clip is still being exported.")
            texts.append("If you quit now, it is not kept.")
        }
        guard !titles.isEmpty else { return nil }
        return (titles.count == 1 ? titles[0] : "Pictures and clips are still being exported.", texts.joined(separator: "\n\n"))
    }

    func stop() {
        stills.cancelBatch()
        if motion.isExporting { motion.cancelExport() }
    }
}
