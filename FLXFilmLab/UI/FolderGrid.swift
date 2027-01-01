import SwiftUI
import AppKit

/// The folder's pictures, or clips, filling the window to cull them (View >
/// Grid, ⌘G, or the sidebar's grid button): larger pictures in a grid, sized
/// by the slider in its head, selected and flagged as in the sidebar. Click,
/// ⌘- and ⇧-click select; the arrow keys move (⇧ extends); P, X and U flag
/// the selection; ⌘A selects all. Return, Space or a double-click opens one in
/// the editor; Esc goes back to the editor as it was. Selecting opens
/// nothing, so culling decodes nothing: only the cells in view read their
/// pictures, 768 px on the long side, from a store of their own that lets
/// them go when the grid closes (`FolderBrowser.gridThumbnails`).
struct FolderGrid: View {
    @ObservedObject var browser: FolderBrowser
    /// In the editor, the grid closed.
    let open: (URL) -> Void
    let close: () -> Void
    let flag: (ImageLibrary.Flag?) -> Void
    /// A cell's button on a picture not in the selection: that one alone.
    let flagOne: (URL, ImageLibrary.Flag?) -> Void
    let duplicate: ([URL]) -> Void
    /// The folder's rejects to the Trash, once confirmed (RejectPanels).
    let deleteRejected: () -> Void

    nonisolated static let sizeKey = "gridCellSize"
    @AppStorage(FolderGrid.sizeKey) private var cellSize = 220.0
    /// The picture the keys move from and Return opens: the one on screen at
    /// first, then the last one clicked or stepped to.
    @State private var cursor: URL?
    @State private var anchor: URL?
    @State private var columns = 1
    @FocusState private var focused: Bool

    private static let spacing: CGFloat = 12
    private var noun: String { browser.kind.noun }

    var body: some View {
        VStack(spacing: 0) {
            head
            Divider()
            if browser.shown.isEmpty {
                Text(browser.items.isEmpty ? "No \(noun)s in this folder" : "No \(noun)s to show")
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                grid
            }
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .onDisappear { browser.closeGrid() }
        .onChange(of: browser.items) { old, _ in stayInPlace(old) }
    }

    /// The picture the keys were on is gone (Delete Rejected, or another folder
    /// opened): on to the nearest one still listed, after it if there is one,
    /// so culling goes on where it was.
    private func stayInPlace(_ old: [FolderBrowser.Item]) {
        guard let was = cursor, !browser.items.contains(where: { $0.url == was }) else { return }
        let listed = Set(browser.shown.map(\.url)), before = old.map(\.url)
        let at = before.firstIndex(of: was) ?? 0
        let near = (Array(before[at...]) + before[..<at].reversed()).first { listed.contains($0) }
        cursor = near ?? browser.current ?? browser.shown.first?.url
        anchor = cursor
        if let cursor, !browser.selection.contains(cursor) { browser.selection = [cursor] }
    }

    // MARK: Head

    private var head: some View {
        HStack(spacing: 14) {
            Image(systemName: "folder").foregroundStyle(.secondary)
            Text(browser.folder?.lastPathComponent ?? "").font(.headline).lineLimit(1)
            Text(browser.summary).font(.callout).foregroundStyle(.secondary).lineLimit(1)
            // Always laid out, seen only with rejects: it is a point taller than
            // the rest of the head, and the grid must not move at the first X.
            let hasRejects = browser.rejects > 0 && browser.deleting == 0
            Button(action: deleteRejected) { Label("Delete Rejected…", systemImage: "trash") }
                .opacity(hasRejects ? 1 : 0)
                .disabled(!hasRejects)
                .accessibilityHidden(!hasRejects)
                .help("Move the \(browser.rejects == 1 ? "rejected \(noun)" : "\(browser.rejects) rejected \(noun)s") of this folder to the Trash. It asks first.")
            Spacer(minLength: 12)
            FilterPicker(filter: browser.filter, noun: noun, setFilter: { [browser] in browser.filter = $0 })
                .equatable()
                .frame(width: 220)
            HStack(spacing: 6) {
                Image(systemName: "photo").font(.system(size: 10))
                Slider(value: $cellSize, in: 140...380).frame(width: 130)
                Image(systemName: "photo").font(.system(size: 15))
            }
            .foregroundStyle(.secondary)
            .help("The size of the \(noun)s in the grid.")
            Button("Done", action: close)
                .help("Back to the editor (Esc), as it was. Return or a double-click opens the \(noun) chosen in it.")
        }
        .padding(.horizontal, 16).padding(.vertical, 10)
    }

    // MARK: Grid

    private var grid: some View {
        GeometryReader { space in
            // as many columns as the slider's size allows, widened to fill the window
            let room = max(0, space.size.width - 2 * Self.spacing)
            let count = max(1, Int((room + Self.spacing) / (cellSize + Self.spacing)))
            let width = (room - CGFloat(count - 1) * Self.spacing) / CGFloat(count)
            ScrollViewReader { proxy in
                ScrollView {
                    LazyVGrid(columns: Array(repeating: GridItem(.fixed(width), spacing: Self.spacing), count: count),
                              spacing: Self.spacing) {
                        ForEach(browser.shown) { item in
                            GridTile(item: item, thumbnails: browser.gridThumbnails, width: width,
                                     flag: browser.flags[item.url], ownSettings: browser.edited.contains(item.url),
                                     selected: browser.selection.contains(item.url), cursor: cursor == item.url,
                                     setFlag: { f in
                                         if browser.selection.contains(item.url) { flag(f) } else { flagOne(item.url, f) }
                                     })
                                .id(item.url)
                                .contentShape(Rectangle())
                                .onTapGesture { click(item.url) }
                                .contextMenu { menu(for: item.url) }
                                .onAppear { browser.requestGridThumbnail(item.url) }
                        }
                    }
                    .padding(Self.spacing)
                }
                .focusable()
                .focusEffectDisabled()
                .focused($focused)
                .modifier(HalfLetsGo(focused: $focused))
                .onAppear {
                    columns = count
                    cursor = browser.current ?? browser.shown.first?.url
                    if let cursor {
                        if !browser.selection.contains(cursor) { browser.selection = [cursor] }
                        proxy.scrollTo(cursor, anchor: .center)
                    }
                    focused = true
                }
                .onChange(of: count) { columns = count }
                .onChange(of: cursor) { _, url in
                    if let url { proxy.scrollTo(url) }
                }
                .onKeyPress(.leftArrow) { step(-1) }
                .onKeyPress(.rightArrow) { step(1) }
                .onKeyPress(.upArrow) { step(-columns) }
                .onKeyPress(.downArrow) { step(columns) }
                .onKeyPress(.return) { openCursor() }
                .onKeyPress(.space) { openCursor() }
                .onKeyPress(.escape) {
                    close()
                    return .handled
                }
                .onKeyPress(characters: CharacterSet(charactersIn: "pxuPXUa")) { press in
                    switch press.characters.lowercased() {
                    case "a":
                        guard press.modifiers.contains(.command) else { return .ignored }
                        browser.selection = Set(browser.shown.map(\.url))
                    case "p": flag(.pick)
                    case "x": flag(.reject)
                    default: flag(nil)
                    }
                    return .handled
                }
            }
        }
    }

    /// A click selects the picture alone; with ⌘ it joins the selection or
    /// leaves it, with ⇧ the selection runs to it. A double-click opens it.
    private func click(_ url: URL) {
        focused = true
        if (NSApp.currentEvent?.clickCount ?? 1) >= 2 {
            open(url)
            return
        }
        let keys = NSEvent.modifierFlags
        if keys.contains(.command) {
            if browser.selection.contains(url), browser.selection.count > 1 {
                browser.selection.remove(url)
            } else {
                browser.selection.insert(url)
            }
        } else if keys.contains(.shift), let from = anchor ?? cursor {
            browser.selection = Set(run(from: from, to: url))
        } else {
            browser.selection = [url]
            anchor = url
        }
        cursor = url
    }

    /// The arrow keys: `offset` places along the grid, a row up or down, the
    /// selection with it, or with ⇧ run to it.
    private func step(_ offset: Int) -> KeyPress.Result {
        let urls = browser.shown.map(\.url)
        guard !urls.isEmpty else { return .handled }
        let to = cursor.flatMap { browser.place(from: $0, offset: offset) } ?? 0
        let next = urls[min(max(to, 0), urls.count - 1)]
        if NSEvent.modifierFlags.contains(.shift) {
            browser.selection = Set(run(from: anchor ?? cursor ?? next, to: next))
        } else {
            browser.selection = [next]
            anchor = next
        }
        cursor = next
        return .handled
    }

    private func openCursor() -> KeyPress.Result {
        if let cursor { open(cursor) }
        return .handled
    }

    private func run(from a: URL, to b: URL) -> [URL] {
        let urls = browser.shown.map(\.url)
        guard let i = urls.firstIndex(of: a), let j = urls.firstIndex(of: b) else { return [b] }
        return Array(urls[min(i, j)...max(i, j)])
    }

    /// What a cell's menu acts on: the selection if it is in it, otherwise
    /// that picture alone.
    private func targets(of url: URL) -> [URL] {
        guard browser.selection.contains(url) else { return [url] }
        return browser.items.map(\.url).filter { browser.selection.contains($0) }
    }

    @ViewBuilder
    private func menu(for url: URL) -> some View {
        Button("Open in Editor") { open(url) }
        Divider()
        Button("Pick") { act(on: url) { flag(.pick) } }
        Button("Reject") { act(on: url) { flag(.reject) } }
        Button("Unflag") { act(on: url) { flag(nil) } }
        Divider()
        Button("Duplicate") { act(on: url) { duplicate(targets(of: url)) } }
        Divider()
        Button("Show in Finder") {
            var files: [URL] = []
            for item in targets(of: url) where !files.contains(item.itemFile) { files.append(item.itemFile) }
            NSWorkspace.shared.activateFileViewerSelecting(files)
        }
    }

    private func act(on url: URL, _ action: () -> Void) {
        if !browser.selection.contains(url) { browser.selection = [url] }
        action()
    }
}

/// One picture of the grid: as large as the slider says, its name under it,
/// its flag in the corner; selected, an accent line round it, stronger on the
/// one the keys move from. With the pointer over it, a pick and a reject
/// button, as in the sidebar.
private struct GridTile: View {
    let item: FolderBrowser.Item
    @ObservedObject var thumbnails: ThumbnailStore
    let width: CGFloat
    let flag: ImageLibrary.Flag?
    let ownSettings: Bool
    let selected: Bool
    let cursor: Bool
    let setFlag: (ImageLibrary.Flag?) -> Void
    @State private var hovering = false

    var body: some View {
        VStack(spacing: 5) {
            ZStack {
                RoundedRectangle(cornerRadius: 5, style: .continuous)
                    .fill(Color.white.opacity(selected ? 0.09 : 0.035))
                if let image = thumbnails.images[item.url] {
                    Image(decorative: image, scale: 1)
                        .resizable().interpolation(.high).aspectRatio(contentMode: .fit)
                        .padding(6)
                }
            }
            .frame(width: width, height: width * 0.75)
            .overlay(RoundedRectangle(cornerRadius: 5, style: .continuous)
                .strokeBorder(Color.accentColor.opacity(cursor ? 1 : 0.6), lineWidth: cursor ? 2 : 1)
                .opacity(selected ? 1 : 0))
            .overlay(alignment: .topTrailing) { corner.padding(8) }
            HStack(spacing: 4) {
                Text(item.name)
                    .font(.system(size: 11))
                    .foregroundStyle(cursor ? .primary : .secondary)
                    .lineLimit(1).truncationMode(.middle)
                if ownSettings {
                    Circle().fill(.tertiary).frame(width: 4, height: 4)
                }
            }
            .frame(width: width)
        }
        .opacity(flag == .reject ? 0.4 : 1)
        .onHover { hovering = $0 }
    }

    @ViewBuilder
    private var corner: some View {
        if hovering {
            HStack(spacing: 2) {
                flagButton(.pick)
                flagButton(.reject)
            }
            .padding(3)
            .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 5))
        } else if let flag {
            Image(systemName: flag == .pick ? "flag.fill" : "xmark")
                .font(.system(size: 11, weight: .bold))
                .foregroundStyle(flag == .pick ? Color.accentColor : Color.red.opacity(0.9))
                .padding(5)
                .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 5))
        }
    }

    private func flagButton(_ kind: ImageLibrary.Flag) -> some View {
        let on = flag == kind
        return Button { setFlag(on ? nil : kind) } label: {
            Image(systemName: kind == .pick ? (on ? "flag.fill" : "flag") : "xmark")
                .font(.system(size: 11, weight: .bold))
                .foregroundStyle(on ? (kind == .pick ? Color.accentColor : Color.red.opacity(0.9)) : Color.secondary)
                .frame(width: 22, height: 22)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .help(kind == .pick ? (on ? "Picked: click to unflag it (U)" : "Pick (P)")
                            : (on ? "Rejected: click to unflag it (U)" : "Reject (X)"))
    }
}
