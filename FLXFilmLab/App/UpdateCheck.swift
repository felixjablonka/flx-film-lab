import AppKit
import Foundation
import SwiftUI

/// Check for Updates: whether a newer FLX Film Lab has been released. Once a
/// week at launch, unless Settings turns it off, and from the app menu at any
/// time. It asks GitHub's API for the latest published release of the public
/// repository, one HTTPS request that carries nothing but the app's version,
/// and offers that release's disk image to download. The app installs
/// nothing itself.
@MainActor
final class UpdateCheck: ObservableObject {
    static let shared = UpdateCheck()

    /// Settings' switch, on unless turned off.
    nonisolated static let automaticKey = "checkForUpdates"
    nonisolated static let lastCheckKey = "lastUpdateCheck"
    /// The version Skip This Version passed over: automatic checks leave it.
    nonisolated static let skippedKey = "skippedUpdate"
    /// How long after the last check an automatic one waits: a week.
    nonisolated static let interval: TimeInterval = 7 * 24 * 60 * 60
    nonisolated static let latestURL = URL(string: "https://api.github.com/repos/felixjablonka/flx-film-lab/releases/latest")!
    /// How long after launch the automatic check waits, so it never competes
    /// with opening a picture.
    nonisolated static let launchDelay: Duration = .seconds(15)

    /// A published release, as GitHub's API describes it.
    struct Release: Equatable, Sendable {
        var version: String        // "2.3.0"
        var title: String          // "FLX Film Lab 2.3.0"
        var notes: String          // the release text, in GitHub's Markdown
        var page: URL              // the release on GitHub
        var download: URL?         // its disk image
    }

    /// What the update window shows.
    enum State: Equatable {
        case checking
        case newer(Release, current: String)
        case upToDate(String)
        case failed(String)
    }

    enum CheckError: LocalizedError {
        case status(Int)
        case unreadable

        var errorDescription: String? {
            switch self {
            case .status(let code): return "GitHub answered with status \(code). Try again later."
            case .unreadable: return "GitHub's answer could not be read."
            }
        }
    }

    @Published var state: State?
    @Published private(set) var lastCheck: Date?
    private let defaults: UserDefaults
    private var launched = false

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        lastCheck = defaults.object(forKey: Self.lastCheckKey) as? Date
    }

    /// The running app's version, from its bundle; tools and tests have none.
    nonisolated static var currentVersion: String? {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String
    }

    var automatic: Bool { defaults.object(forKey: Self.automaticKey) as? Bool ?? true }

    /// Once, when the window first appears: a check after a while, if one is due.
    func scheduleLaunchCheck() {
        guard !launched else { return }
        launched = true
        Task {
            try? await Task.sleep(for: Self.launchDelay)
            await checkIfDue()
        }
    }

    /// An automatic check: only with Settings' switch on, a week after the
    /// last one, and silent unless there is a newer version not skipped. A
    /// check that could not reach GitHub is tried again at the next launch.
    func checkIfDue(now: Date = Date()) async {
        guard automatic, let current = Self.currentVersion, Self.isDue(lastCheck: lastCheck, now: now) else { return }
        guard let release = try? await Self.fetchLatest(current: current) else { return }
        recordCheck(now)
        if let shown = Self.offer(release, current: current, skipped: defaults.string(forKey: Self.skippedKey),
                                  manual: false) {
            state = shown
        }
    }

    /// Check for Updates…: now, whatever the setting, the week and the
    /// version skipped, saying what it found.
    func checkNow() {
        guard state != .checking else { return }
        guard let current = Self.currentVersion else {
            state = .failed("This build of the app has no version to compare.")
            return
        }
        state = .checking
        Task {
            do {
                let release = try await Self.fetchLatest(current: current)
                recordCheck(Date())
                state = Self.offer(release, current: current, skipped: nil, manual: true)
            } catch {
                state = .failed(error.localizedDescription)
            }
        }
    }

    /// Skip This Version: automatic checks pass over it from now on.
    func skip(_ release: Release) {
        defaults.set(release.version, forKey: Self.skippedKey)
        state = nil
    }

    func dismiss() {
        state = nil
    }

    private func recordCheck(_ date: Date) {
        defaults.set(date, forKey: Self.lastCheckKey)
        lastCheck = date
    }

    // MARK: - Deciding

    /// What a check that found `release` shows: a newer version, unless an
    /// automatic check finds the one skipped; that this version is the newest,
    /// for a check asked for; otherwise nothing.
    nonisolated static func offer(_ release: Release, current: String, skipped: String?, manual: Bool) -> State? {
        if isNewer(release.version, than: current) {
            if !manual && release.version == skipped { return nil }
            return .newer(release, current: current)
        }
        return manual ? .upToDate(current) : nil
    }

    /// Whether an automatic check is due: never checked, a week since the
    /// last one, or the clock moved back past it.
    nonisolated static func isDue(lastCheck: Date?, now: Date) -> Bool {
        guard let lastCheck else { return true }
        return now.timeIntervalSince(lastCheck) >= interval || now < lastCheck
    }

    /// Whether `version` comes after `current`, number by number: 2.10.0
    /// after 2.9.1, 2.2 the same as 2.2.0.
    nonisolated static func isNewer(_ version: String, than current: String) -> Bool {
        let a = numbers(version), b = numbers(current)
        var i = 0
        while i < max(a.count, b.count) {
            let x = i < a.count ? a[i] : 0
            let y = i < b.count ? b[i] : 0
            if x != y { return x > y }
            i += 1
        }
        return false
    }

    nonisolated static func numbers(_ version: String) -> [Int] {
        var text = Substring(version)
        if text.first == "v" || text.first == "V" { text = text.dropFirst() }
        var out: [Int] = []
        for part in text.split(separator: ".") {
            out.append(Int(part.prefix(while: { $0.isNumber })) ?? 0)
        }
        return out
    }

    // MARK: - Asking GitHub

    private struct GitHubRelease: Decodable {
        struct Asset: Decodable {
            let name: String
            let browserDownloadUrl: URL
        }
        let tagName: String
        let name: String?
        let body: String?
        let htmlUrl: URL
        let assets: [Asset]
    }

    /// The release in GitHub's answer for releases/latest.
    nonisolated static func parse(_ data: Data) throws -> Release {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        guard let release = try? decoder.decode(GitHubRelease.self, from: data) else { throw CheckError.unreadable }
        let version = numbers(release.tagName).map { String($0) }.joined(separator: ".")
        var download: URL?
        for asset in release.assets where asset.name.lowercased().hasSuffix(".dmg") {
            download = asset.browserDownloadUrl
        }
        return Release(version: version, title: release.name ?? "FLX Film Lab \(version)",
                       notes: release.body ?? "", page: release.htmlUrl, download: download)
    }

    /// The latest published release: an ephemeral session, so nothing is
    /// cached or kept, and a user agent naming the app and its version.
    nonisolated static func fetchLatest(current: String) async throws -> Release {
        var request = URLRequest(url: latestURL, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 20)
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        request.setValue("FLX-Film-Lab/\(current)", forHTTPHeaderField: "User-Agent")
        let session = URLSession(configuration: .ephemeral)
        defer { session.finishTasksAndInvalidate() }
        let (data, response) = try await session.data(for: request)
        let status = (response as? HTTPURLResponse)?.statusCode ?? 0
        guard status == 200 else { throw CheckError.status(status) }
        return try parse(data)
    }
}

// MARK: - The window

/// Opens the update window whenever a check has something to show. A view of
/// its own behind the window's content, so a check never lays out the rest.
struct UpdateWindowOpener: View {
    @ObservedObject var updates: UpdateCheck
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Color.clear
            .frame(width: 0, height: 0)
            .onChange(of: updates.state == nil) { _, closed in
                if !closed { openWindow(id: UpdateWindow.id) }
            }
    }
}

/// Software Update: checking, a newer version with its release notes, this
/// one the newest, or why the check failed.
struct UpdateWindow: View {
    static let id = "update"
    @ObservedObject var updates: UpdateCheck
    @Environment(\.dismissWindow) private var dismissWindow

    var body: some View {
        content
            .padding(20)
            .frame(width: 540)
            .fixedSize(horizontal: false, vertical: true)
            .preferredColorScheme(.dark)
            .onChange(of: updates.state == nil) { _, closed in
                if closed { dismissWindow(id: Self.id) }
            }
            .onDisappear { updates.dismiss() }
    }

    @ViewBuilder
    private var content: some View {
        switch updates.state {
        case .checking?:
            message("Checking for updates…", detail: nil, spinning: true)
        case .newer(let release, let current)?:
            NewerRelease(release: release, current: current, updates: updates)
        case .upToDate(let current)?:
            message("FLX Film Lab \(current) is the newest version.", detail: nil, spinning: false)
        case .failed(let why)?:
            message("Could not check for updates.", detail: why, spinning: false)
        case nil:
            Color.clear.frame(height: 1)
        }
    }

    private func message(_ title: String, detail: String?, spinning: Bool) -> some View {
        HStack(alignment: .top, spacing: 16) {
            Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 56, height: 56)
            VStack(alignment: .leading, spacing: 6) {
                Text(title).font(.headline)
                if let detail { Text(detail).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
                HStack {
                    if spinning { ProgressView().controlSize(.small) }
                    Spacer()
                    if !spinning {
                        Button("OK") { updates.dismiss() }.keyboardShortcut(.defaultAction)
                    }
                }
            }
        }
    }
}

private struct NewerRelease: View {
    let release: UpdateCheck.Release
    let current: String
    let updates: UpdateCheck

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(alignment: .top, spacing: 16) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 56, height: 56)
                VStack(alignment: .leading, spacing: 4) {
                    Text("FLX Film Lab \(release.version) is available").font(.headline)
                    Text("You have \(current). Download the new version, then replace the app in Applications with it.")
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            ScrollView {
                ReleaseNotesView(text: release.notes)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(12)
            }
            .frame(height: 280)
            .background(RoundedRectangle(cornerRadius: 6).fill(Color.black.opacity(0.25)))
            HStack {
                Button("Skip This Version") { updates.skip(release) }
                Link("Release Page", destination: release.page).padding(.leading, 8)
                Spacer()
                Button("Remind Me Later") { updates.dismiss() }
                Button("Download") {
                    NSWorkspace.shared.open(release.download ?? release.page)
                    updates.dismiss()
                }
                .keyboardShortcut(.defaultAction)
            }
        }
    }
}

/// A release's notes as they are written on GitHub: "### " headings, "- "
/// bullets with **bold** leads, paragraphs and indented code, each line's
/// emphasis and code shown as such.
struct ReleaseNotesView: View {
    let text: String

    enum Kind: Equatable { case heading, bullet, code, paragraph }

    struct Block: Identifiable, Equatable {
        let id: Int
        let kind: Kind
        let text: String
    }

    /// The notes' lines, one block each; blank lines separate nothing more.
    static func blocks(_ text: String) -> [Block] {
        var out: [Block] = []
        for raw in text.replacingOccurrences(of: "\r\n", with: "\n").components(separatedBy: "\n") {
            if raw.trimmingCharacters(in: .whitespaces).isEmpty { continue }
            let kind: Kind
            let body: String
            if raw.hasPrefix("    ") || raw.hasPrefix("\t") {
                kind = .code
                body = raw.trimmingCharacters(in: .whitespaces)
            } else if raw.hasPrefix("#") {
                kind = .heading
                body = String(raw.drop(while: { $0 == "#" })).trimmingCharacters(in: .whitespaces)
            } else if raw.hasPrefix("- ") || raw.hasPrefix("* ") {
                kind = .bullet
                body = String(raw.dropFirst(2))
            } else {
                kind = .paragraph
                body = raw
            }
            out.append(Block(id: out.count, kind: kind, text: body))
        }
        return out
    }

    static func inline(_ text: String) -> AttributedString {
        let options = AttributedString.MarkdownParsingOptions(interpretedSyntax: .inlineOnlyPreservingWhitespace)
        return (try? AttributedString(markdown: text, options: options)) ?? AttributedString(text)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            ForEach(Self.blocks(text)) { block in
                switch block.kind {
                case .heading:
                    Text(Self.inline(block.text)).font(.headline).padding(.top, block.id == 0 ? 0 : 6)
                case .bullet:
                    HStack(alignment: .firstTextBaseline, spacing: 6) {
                        Text("•")
                        Text(Self.inline(block.text)).fixedSize(horizontal: false, vertical: true)
                    }
                case .code:
                    Text(block.text).font(.system(.body, design: .monospaced)).textSelection(.enabled)
                case .paragraph:
                    Text(Self.inline(block.text)).fixedSize(horizontal: false, vertical: true)
                }
            }
        }
    }
}
