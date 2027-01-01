import SwiftUI
import AppKit

/// Export, at the end of the toolbar, for both halves. It writes what is
/// selected: the picture or clip on screen, or, with several selected, those,
/// their number a badge on its corner; a click then opens a menu with them and
/// with only the one on screen. While an export of several runs, or a clip's, a
/// ring round it fills, and a click opens a panel with how far it is and Stop.
///
/// Whatever it shows, it is the same button at the same width: the toolbar is
/// nearly full in the smallest window, and a wider button would push others
/// out of it. The badge is the system's, which alone may reach over the edge
/// of the button's glass; one drawn over the button was cut off there.
///
/// Equal to itself while nothing it shows changes, as its documents change
/// with every tick of a slider.
struct ExportButton: View, Equatable {
    nonisolated static func == (a: ExportButton, b: ExportButton) -> Bool {
        MainActor.assumeIsolated {
            a.browser === b.browser && a.inGrid == b.inGrid && a.ready == b.ready && a.clip == b.clip && a.part == b.part
        }
    }

    @ObservedObject var browser: FolderBrowser
    let inGrid: Bool
    /// Whether the one on screen can be exported now.
    let ready: Bool
    /// One clip's export, which is no batch.
    var clip: FolderBrowser.BatchProgress?
    /// How much of the clip being written now is done.
    var part = 0.0
    let help: String
    let export: () -> Void
    /// Only the one on screen, whatever else is selected.
    let exportThis: () -> Void
    let stop: () -> Void
    @State private var showsPanel = false
    @State private var menu = ExportMenu()

    private var noun: String { browser.kind.noun }

    var body: some View {
        let progress = browser.batch ?? clip
        let target = browser.exportTarget(inGrid: inGrid)
        Button {
            if progress != nil {
                showsPanel.toggle()
            } else if browser.exportAsks(inGrid: inGrid), case .selection(let count) = target {
                menu.open(count: count, noun: noun, ready: ready, selected: export, this: exportThis)
            } else {
                export()
            }
        } label: {
            Label(title(target, progress), systemImage: "square.and.arrow.up")
        }
        .disabled(progress == nil && (target == .onScreen ? !ready : target == .selection(0)))
        .overlay {
            if let progress { ExportRing(fraction: progress.fraction(part: part)) }
        }
        .badge(progress == nil ? badge(target) : nil)
        .help(help(target, progress))
        .popover(isPresented: $showsPanel, arrowEdge: .bottom) {
            ExportPanel(noun: noun, progress: progress, part: part, result: browser.result, stop: stop)
        }
        .onChange(of: progress == nil) { _, ended in
            // open, the panel stays to say how it went; with nothing to say it goes
            if ended, browser.result == nil { showsPanel = false }
        }
        .onChange(of: browser.result) { _, result in
            // the editor says what could not be exported; the grid has no place for it
            if inGrid, let result, !result.failures.isEmpty { showsPanel = true }
        }
    }

    private func badge(_ target: FolderBrowser.ExportTarget) -> Text? {
        guard case .selection(let count) = target, count > 0, browser.selection.count > 1 else { return nil }
        return Text(verbatim: count > 999 ? "999+" : "\(count)")
    }

    private func title(_ target: FolderBrowser.ExportTarget, _ progress: FolderBrowser.BatchProgress?) -> String {
        if progress != nil { return "Export Progress" }
        if case .selection(let count) = target, !browser.exportAsks(inGrid: inGrid) { return "Export \(count) Selected" }
        return "Export"
    }

    private func help(_ target: FolderBrowser.ExportTarget, _ progress: FolderBrowser.BatchProgress?) -> String {
        if let progress {
            return progress.total == 1 ? "Exporting \(progress.current). Click to see how far it is, or to stop it."
                : "Exporting \(progress.done + 1) of \(progress.total). Click to see how far it is, or to stop it."
        }
        guard case .selection(let count) = target else { return help }
        let rejects = browser.selectedRejects
        if count == 0 {
            return rejects == 1 ? "The \(noun) selected is rejected: U unflags it." : "The \(noun)s selected are all rejected: U unflags them."
        }
        return (count == 1 ? "Export the \(noun) selected into a folder" : "Export the \(count) \(noun)s selected into a folder, one after another, each with its own \(browser.kind == .pictures ? "settings" : "look")")
            + ", in the format beside this (⇧⌘E)"
            + (rejects > 0 ? "; \(rejects) rejected, left out" : "")
            + (browser.exportAsks(inGrid: inGrid) ? ", or only the \(noun) on screen (⌘E): a click asks which" : "")
            + ". A \(noun) never opened gets the look on screen, metered for itself."
    }
}

/// The menu under the button with several selected: those, or only the one on
/// screen, with the keys that do the same without it.
///
/// AppKit's own, opened from the button: a SwiftUI Menu in the button's place
/// would be another item of the toolbar, its width and badge laid out again
/// with every change of the selection.
@MainActor
final class ExportMenu: NSObject {
    private var menu: NSMenu?
    private var chosen: (() -> Void)?
    private var actions: [() -> Void] = []

    func open(count: Int, noun: String, ready: Bool, selected: @escaping () -> Void, this: @escaping () -> Void) {
        menu = items(count: count, noun: noun, ready: ready, selected: selected, this: this)
        // Once the click that opens it is over. From the run loop, not the main
        // queue: a block of the queue holds up all others until it returns, and
        // this one waits for the menu and then for the save panel.
        RunLoop.main.perform { [self] in
            MainActor.assumeIsolated { show() }
        }
    }

    private func show() {
        guard let menu else { return }
        self.menu = nil
        // under the button, the toolbar's last; in the » menu it has no place
        if let window = NSApp.keyWindow, let toolbar = window.toolbar, let item = toolbar.items.last,
           toolbar.visibleItems?.contains(item) == true, let button = item.view, button.window != nil {
            menu.popUp(positioning: nil, at: NSPoint(x: 0, y: button.isFlipped ? button.bounds.maxY + 6 : -6), in: button)
        } else {
            menu.popUp(positioning: nil, at: NSEvent.mouseLocation, in: nil)
        }
        let choice = chosen
        chosen = nil
        actions = []
        choice?()
    }

    func items(count: Int, noun: String, ready: Bool, selected: @escaping () -> Void, this: @escaping () -> Void) -> NSMenu {
        let menu = NSMenu()
        menu.autoenablesItems = false
        actions = [selected, this]
        for (index, title) in ["Export \(count) Selected…", "Export Only This \(noun.capitalized)…"].enumerated() {
            let item = NSMenuItem(title: title, action: #selector(choose), keyEquivalent: "e")
            item.keyEquivalentModifierMask = index == 0 ? [.command, .shift] : .command
            item.target = self
            item.tag = index
            // loading still, there is nothing to print of it yet
            item.isEnabled = index == 0 || ready
            menu.addItem(item)
        }
        return menu
    }

    @objc private func choose(_ item: NSMenuItem) {
        chosen = actions.indices.contains(item.tag) ? actions[item.tag] : nil
    }
}

/// Keeps Export in the toolbar where the window is too narrow for all of it:
/// macOS moves items into the » menu from the right, Export first, and it is
/// the one way to a selection's export in the window. SwiftUI has no word for
/// it, so it is told the toolbar's last item itself, whenever items are added,
/// and again when SwiftUI puts it back, as it does at every switch of the half.
struct ExportStaysInToolbar: NSViewRepresentable {
    func makeNSView(context: Context) -> NSView { Keeper() }
    func updateNSView(_ view: NSView, context: Context) {}

    private final class Keeper: NSView {
        private var added: NSObjectProtocol?
        private var kept: (item: NSToolbarItem, watch: NSKeyValueObservation)?

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if let added { NotificationCenter.default.removeObserver(added) }
            added = nil
            kept = nil
            guard window != nil else { return }
            added = NotificationCenter.default.addObserver(forName: NSToolbar.willAddItemNotification, object: nil,
                                                           queue: nil) { [weak self] _ in
                // once it is in
                DispatchQueue.main.async { self?.keep() }
            }
            keep()
        }

        private func keep() {
            guard let items = window?.toolbar?.items, let export = items.last, items.count > 1,
                  export !== kept?.item else { return }
            kept = nil
            for item in items.dropLast() where item.visibilityPriority == .high { item.visibilityPriority = .standard }
            export.visibilityPriority = .high
            kept = (export, export.observe(\.visibilityPriority) { item, _ in
                MainActor.assumeIsolated {
                    if item.visibilityPriority != .high { item.visibilityPriority = .high }
                }
            })
        }
    }
}

/// How far an export is, round the button: inside the edge of its glass, which
/// cuts off what goes over it.
private struct ExportRing: View {
    let fraction: Double

    var body: some View {
        ZStack {
            Circle().stroke(.primary.opacity(0.2), lineWidth: 2.5)
            Circle().trim(from: 0, to: max(fraction, 0.02))
                .stroke(Color.accentColor, style: .init(lineWidth: 2.5, lineCap: .round))
                .rotationEffect(.degrees(-90))
        }
        .padding(1.5)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }
}

/// The panel under the button: the export under way, and how it ended if the
/// panel is still open then.
struct ExportPanel: View {
    let noun: String
    let progress: FolderBrowser.BatchProgress?
    let part: Double
    let result: FolderBrowser.BatchResult?
    let stop: () -> Void
    @State private var stopping = false

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            if let progress {
                HStack(alignment: .firstTextBaseline) {
                    Text(progress.total == 1 ? "Exporting" : "Exporting \(progress.done + 1) of \(progress.total)").font(.headline)
                    Spacer(minLength: 12)
                    Text(stopping ? "Stopping…" : progress.timeLeft(part: part) ?? "")
                        .font(.callout).foregroundStyle(.secondary).monospacedDigit()
                }
                ProgressView(value: progress.fraction(part: part))
                HStack(spacing: 8) {
                    Text(progress.current).font(.callout).foregroundStyle(.secondary)
                        .lineLimit(1).truncationMode(.middle)
                    Spacer(minLength: 8)
                    show(progress.folder)
                    Button("Stop") { stopping = true; stop() }
                        .disabled(stopping)
                        .help(noun == "clip" ? "Stop now: the clip being written is not kept, those done are."
                                             : "Stop after the picture being written now; those done are kept.")
                }
            } else if let result {
                Text(result.title).font(.headline).fixedSize(horizontal: false, vertical: true)
                if !result.failures.isEmpty {
                    Text(result.failures.prefix(5).joined(separator: "\n") + (result.failures.count > 5 ? "\n…" : ""))
                        .font(.callout).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                HStack { Spacer(); show(result.folder) }
            }
        }
        .controlSize(.small)
        .padding(16)
        .frame(width: 330)
    }

    private func show(_ folder: URL) -> some View {
        Button("Show in Finder") { NSWorkspace.shared.open(folder) }
            .help("Open \(folder.lastPathComponent), where they go.")
    }
}
