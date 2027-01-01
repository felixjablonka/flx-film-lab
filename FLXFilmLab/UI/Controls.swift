import SwiftUI
import AppKit

/// How large the side panels are drawn: Settings' Text size. The inspectors
/// and the sidebar are laid out in panel points, `factor` screen points each
/// (text, controls, spacing and the panels' widths alike), so a larger size
/// makes them larger as a whole rather than crowding bigger text into the
/// same space. The toolbar keeps the system's size.
enum PanelScale: String, CaseIterable, Identifiable {
    case standard = "Standard"
    case larger = "Larger"
    case largest = "Largest"

    var id: String { rawValue }
    static let key = "textSize"

    var factor: CGFloat {
        switch self {
        case .standard: return 1
        case .larger: return 1.15
        case .largest: return 1.3
        }
    }

    /// The setting as it stands. The panels read it as they are drawn, and
    /// are made again when it changes (an `.id` where the window places them).
    static var current: PanelScale {
        UserDefaults.standard.string(forKey: key).flatMap(PanelScale.init) ?? .standard
    }
}

/// `points` panel points in screen points: a width, a height, a gap.
func pt(_ points: CGFloat) -> CGFloat { points * PanelScale.current.factor }

extension Font {
    /// A side panel's type: `size` points at the Standard text size.
    static func panel(_ size: CGFloat, weight: Font.Weight = .regular, design: Font.Design = .default) -> Font {
        .system(size: size * PanelScale.current.factor, weight: weight, design: design)
    }
}

extension ControlSize {
    /// A side panel's control: `base` at the Standard text size, a size up
    /// at the larger ones, so a control keeps up with its label.
    static func panel(_ base: ControlSize) -> ControlSize {
        guard PanelScale.current != .standard else { return base }
        switch base {
        case .mini: return .small
        case .small: return .regular
        default: return base
        }
    }
}

/// A labelled slider with a numeric readout, a tick at its default, and
/// double-click-to-reset. Every tone control in the inspector is one of these,
/// so "back to neutral" is always one gesture away.
struct ParamSlider: View {
    let title: String
    @Binding var value: Double
    var range: ClosedRange<Double>
    var defaultValue: Double = 0
    var decimals: Int = 2
    var unit: String = ""
    var help: String = ""
    /// Most of its way for the low values, where a small step matters most
    /// (`FinerLow`).
    var isFinerLow = false

    @State private var isHovering = false

    private var isModified: Bool { abs(value - defaultValue) > 1e-9 }

    /// Where the thumb is: the value itself, or its place along a finer way.
    private var place: Binding<Double> {
        guard isFinerLow else { return $value }
        return Binding(get: { FinerLow.place(of: value, in: range) },
                       set: { value = FinerLow.value(at: $0, in: range, decimals: decimals) })
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack(spacing: 4) {
                Text(title)
                    .font(.panel(11))
                    .foregroundStyle(isModified ? Color.primary : Color.secondary)
                if isModified {
                    Circle().frame(width: 3, height: 3).foregroundStyle(Color.accentColor)
                }
                Spacer(minLength: 4)
                // + 0 turns the -0 of a flipped scale (0 / -0.4) into 0.
                Text(String(format: "%@%.\(decimals)f%@", value > 0 && defaultValue == 0 ? "+" : "", value + 0, unit))
                    .font(.panel(10, design: .monospaced))
                    .foregroundStyle(.secondary)
                    // each value in place at once, in a reset's animation too:
                    // rolled or faded, -9 to -10 drew the minus over the 10
                    .transaction { $0.animation = nil }
            }
            ResettingSlider(value: place, range: isFinerLow ? 0...1 : range) {
                withAnimation(.easeOut(duration: 0.15)) { value = defaultValue }
            }
            .controlSize(.panel(.mini))
        }
        .help(help.isEmpty ? "Double-click the slider to reset" : help + "\n\nDouble-click the slider to reset.")
        .padding(.vertical, 1)
    }
}

/// Collapsible inspector section.
struct Section<Content: View>: View {
    let title: String
    var subtitle: String? = nil
    @State private var expanded: Bool
    @ViewBuilder let content: () -> Content

    init(_ title: String, subtitle: String? = nil, expanded: Bool = true,
         @ViewBuilder content: @escaping () -> Content) {
        self.title = title
        self.subtitle = subtitle
        self._expanded = State(initialValue: expanded)
        self.content = content
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Button {
                withAnimation(.easeOut(duration: 0.16)) { expanded.toggle() }
            } label: {
                HStack(spacing: 5) {
                    Image(systemName: "chevron.right")
                        .font(.panel(8, weight: .bold))
                        .rotationEffect(.degrees(expanded ? 90 : 0))
                        .foregroundStyle(.tertiary)
                    Text(title.uppercased())
                        .font(.panel(10, weight: .semibold))
                        .tracking(0.6)
                        .foregroundStyle(.secondary)
                    Spacer()
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .padding(.top, pt(10))
            .padding(.bottom, pt(expanded ? 6 : 2))

            if expanded {
                if let subtitle {
                    Text(subtitle)
                        .font(.panel(10))
                        .foregroundStyle(.tertiary)
                        .padding(.bottom, pt(6))
                        .fixedSize(horizontal: false, vertical: true)
                }
                VStack(alignment: .leading, spacing: pt(5)) { content() }
            }
            Divider().opacity(0.4).padding(.top, pt(8))
        }
    }
}

/// Global / R / G / B selector for the per-layer trims.
struct ChannelTrimRow: View {
    let title: String
    @Binding var trim: RGBTrim
    var range: ClosedRange<Double>
    var help: String = ""

    private let names = ["R", "G", "B"]
    private let tints: [Color] = [.red, .green, .blue]

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(title)
                .font(.panel(11))
                .foregroundStyle(trim.isZero ? Color.secondary : Color.primary)
            HStack(spacing: 6) {
                ForEach(0..<3, id: \.self) { i in
                    VStack(spacing: 1) {
                        ResettingSlider(value: Binding(get: { trim[i] }, set: { trim[i] = $0 }), range: range) {
                            trim[i] = 0
                        }
                        .controlSize(.panel(.mini))
                        .tint(tints[i])
                        Text(names[i])
                            .font(.panel(8, design: .monospaced))
                            .foregroundStyle(.tertiary)
                    }
                }
            }
        }
        .help(help)
        .padding(.vertical, 1)
    }
}

struct CMYRow: View {
    let title: String
    @Binding var offset: CMYOffset
    var range: ClosedRange<Double> = -20...20
    var help: String = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(title)
                .font(.panel(11))
                .foregroundStyle(offset.isZero ? Color.secondary : Color.primary)
            HStack(spacing: 6) {
                trim("C", .cyan, Binding(get: { offset.cyan }, set: { offset.cyan = $0 }))
                trim("M", Color(red: 1, green: 0.2, blue: 0.7), Binding(get: { offset.magenta }, set: { offset.magenta = $0 }))
                trim("Y", .yellow, Binding(get: { offset.yellow }, set: { offset.yellow = $0 }))
            }
        }
        .help(help)
        .padding(.vertical, 1)
    }

    private func trim(_ label: String, _ tint: Color, _ binding: Binding<Double>) -> some View {
        VStack(spacing: 1) {
            ResettingSlider(value: binding, range: range) { binding.wrappedValue = 0 }
                .controlSize(.panel(.mini)).tint(tint)
            Text(label).font(.panel(8, design: .monospaced)).foregroundStyle(.tertiary)
        }
    }
}

/// A slider that goes back to its neutral value on a double-click.
///
/// A slider tracks the mouse itself, and whether a SwiftUI gesture on it sees
/// the clicks depends on the SDK the app is built with: a tap gesture
/// alongside the slider's own worked built with the macOS 26 SDK, and not in
/// the 1.1.0 release, built with the macOS 15 SDK. Nor can an event monitor
/// find the slider: SwiftUI places the AppKit views inside a scroll view
/// where AppKit's own coordinates do not say where they are on screen. The
/// slider's own editing calls work with any of them: when editing starts on
/// the second click of a double-click, or ends on its mouse-up (AppKit counts
/// the clicks), the slider has taken both clicks as moves, and `reset` puts
/// it back once it ends. Either is enough, in case one is reported after a
/// later event.
struct ResettingSlider: View {
    @Binding var value: Double
    let range: ClosedRange<Double>
    let reset: () -> Void
    @State private var startedOnDoubleClick = false

    var body: some View {
        Slider(value: $value, in: range, onEditingChanged: { editing in
            let event = NSApp.currentEvent
            let isClick = event?.type == .leftMouseDown || event?.type == .leftMouseUp
            let doubleClick = isClick && (event?.clickCount ?? 0) >= 2
            if editing {
                startedOnDoubleClick = doubleClick
            } else if startedOnDoubleClick || doubleClick {
                startedOnDoubleClick = false
                reset()
            }
        })
    }
}

/// A toolbar control that shows its choice by name and lists the others when
/// clicked: a button that pops up a menu, the choice ticked.
///
/// A Menu or a Picker in the toolbar shows no text at all in an app built with
/// the macOS 26 SDK and run on macOS 27, as 1.1.1 was: a capsule with only its
/// chevron. A button's own label shows in either. The label is one text, the
/// chevron inside it: with an image beside the text, macOS 26 merged the
/// button with its neighbours into one capsule.
struct ToolbarChoice<Value: CaseIterable & Hashable & RawRepresentable>: View
    where Value.RawValue == String, Value.AllCases: RandomAccessCollection {
    @Binding var selection: Value
    /// The longest format, TIFF (16-bit), and no more: in the smallest window
    /// the toolbar has room for little else.
    var width: CGFloat = 98

    var body: some View {
        Button(action: popUp) {
            (Text(selection.rawValue + " ")
                + Text(Image(systemName: "chevron.down")).font(.system(size: 9, weight: .semibold)))
                .frame(width: width)
        }
    }

    /// The choices, the current one ticked and placed under the pointer, as a
    /// pop-up button places it.
    private func popUp() {
        let menu = NSMenu()
        let target = MenuTarget { selection = $0 }
        var current: NSMenuItem?
        for value in Value.allCases {
            let item = NSMenuItem(title: value.rawValue, action: #selector(MenuTarget<Value>.choose(_:)),
                                  keyEquivalent: "")
            item.target = target
            item.representedObject = value
            if value == selection {
                item.state = .on
                current = item
            }
            menu.addItem(item)
        }
        popUpUnderPointer(menu, positioning: current)
        withExtendedLifetime(target) {}
    }
}

/// `menu` popped up with `item` under the pointer, as a pop-up button places
/// its choice. Returns once the menu has closed.
@MainActor
private func popUpUnderPointer(_ menu: NSMenu, positioning item: NSMenuItem?) {
    if let event = NSApp.currentEvent, event.type == .leftMouseUp, let view = event.window?.contentView {
        menu.popUp(positioning: item, at: view.convert(event.locationInWindow, from: nil), in: view)
    } else {
        menu.popUp(positioning: item, at: NSEvent.mouseLocation, in: nil)
    }
}

/// How large Export writes the print, in the toolbar beside its format
/// (`ExportSize`): "Full Size" or the long edge set, "2048 px", as
/// `ToolbarChoice` shows a choice. Its menu has both, and Set Long Edge… for
/// another, which `setLongEdge` asks for.
struct ExportSizeChoice: View {
    @AppStorage(ExportSize.key) private var mode = ExportSize.fullSize
    @AppStorage(ExportSize.longEdgeKey) private var longEdge = ExportSize.standardLongEdge
    let setLongEdge: () -> Void
    var width: CGFloat = 80

    private enum Choice { case fullSize, longEdge, setLongEdge }

    var body: some View {
        Button(action: popUp) {
            (Text(ExportSize(stored: mode, longEdge: longEdge).title + " ")
                + Text(Image(systemName: "chevron.down")).font(.system(size: 9, weight: .semibold)))
                .frame(width: width)
        }
    }

    private func popUp() {
        let size = ExportSize(stored: mode, longEdge: longEdge)
        let menu = NSMenu()
        let target = MenuTarget<Choice> { choice in
            switch choice {
            case .fullSize: mode = ExportSize.fullSize
            case .longEdge: mode = ExportSize.limited
            case .setLongEdge: setLongEdge()
            }
        }
        func add(_ title: String, _ choice: Choice, on: Bool) -> NSMenuItem {
            let item = NSMenuItem(title: title, action: #selector(MenuTarget<Choice>.choose(_:)), keyEquivalent: "")
            item.target = target
            item.representedObject = choice
            item.state = on ? .on : .off
            menu.addItem(item)
            return item
        }
        let full = add("Full Size", .fullSize, on: size.isFullSize)
        let limited = add("\(size.longEdge) px Long Edge", .longEdge, on: !size.isFullSize)
        menu.addItem(.separator())
        _ = add("Set Long Edge…", .setLongEdge, on: false)
        popUpUnderPointer(menu, positioning: size.isFullSize ? full : limited)
        withExtendedLifetime(target) {}
    }
}

/// A toolbar pop-up's face: its title and a small chevron.
private func popUpFace(_ title: String, width: CGFloat) -> some View {
    (Text(title + " ") + Text(Image(systemName: "chevron.down")).font(.system(size: 9, weight: .semibold)))
        .frame(width: width)
}

/// A clip's codec, by its family's name: ProRes 422 or HEVC 10-bit. How hard
/// it compresses is beside it (`CompressionChoice`).
struct CodecChoice: View {
    @Binding var export: ExportSettings
    var width: CGFloat = 96

    var body: some View {
        Button(action: popUp) { popUpFace(export.codec.title, width: width) }
    }

    private func popUp() {
        let menu = NSMenu()
        let target = MenuTarget<ExportCodec> { export.codec = $0 }
        var current: NSMenuItem?
        for codec in ExportCodec.allCases {
            let item = NSMenuItem(title: codec.title, action: #selector(MenuTarget<ExportCodec>.choose(_:)),
                                  keyEquivalent: "")
            item.target = target
            item.representedObject = codec
            if codec == export.codec {
                item.state = .on
                current = item
            }
            menu.addItem(item)
        }
        popUpUnderPointer(menu, positioning: current)
        withExtendedLifetime(target) {}
    }
}

/// How hard a clip is compressed, each choice with the data rate it comes to
/// for `clip`, the one on screen: ProRes's flavours at Apple's target rates,
/// HEVC's levels, and a rate of its own, which `setRate` asks for.
struct CompressionChoice: View {
    @Binding var export: ExportSettings
    var clip: (width: Int, height: Int, frameRate: Double)?
    let setRate: () -> Void
    var width: CGFloat = 140

    private enum Choice { case flavour(ProResFlavour), level(HEVCLevel), setRate }

    var body: some View {
        Button(action: popUp) { popUpFace(title, width: width) }
    }

    private var title: String {
        guard let clip else { return export.compressionTitle }
        let rate = ExportSettings.rate(export.megabits(width: clip.width, height: clip.height, frameRate: clip.frameRate))
        return export.codec == .hevc10 && export.level == .custom ? rate : "\(export.compressionTitle) · \(rate)"
    }

    private func popUp() {
        let menu = NSMenu()
        let target = MenuTarget<Choice> { choice in
            switch choice {
            case .flavour(let flavour): export.proRes = flavour
            case .level(let level): export.hevcLevel = level
            case .setRate: setRate()
            }
        }
        var current: NSMenuItem?
        func add(_ title: String, _ choice: Choice, on: Bool) {
            let item = NSMenuItem(title: title, action: #selector(MenuTarget<Choice>.choose(_:)), keyEquivalent: "")
            item.target = target
            item.representedObject = choice
            if on {
                item.state = .on
                current = item
            }
            menu.addItem(item)
        }
        func rate(_ megabits: (Int, Int, Double) -> Double) -> String {
            clip.map { " · " + ExportSettings.rate(megabits($0.width, $0.height, $0.frameRate)) } ?? ""
        }
        switch export.codec {
        case .proRes422HQ:
            for flavour in ProResFlavour.allCases {
                add(flavour.title + rate(flavour.megabits), .flavour(flavour), on: flavour == export.flavour)
            }
        case .hevc10:
            for level in HEVCLevel.allCases {
                add(level.rawValue + rate { export.megabits(level, width: $0, height: $1, frameRate: $2) },
                    .level(level), on: level == export.level)
            }
            menu.addItem(.separator())
            add("Set Data Rate…", .setRate, on: false)
        }
        popUpUnderPointer(menu, positioning: current)
        withExtendedLifetime(target) {}
    }
}

private final class MenuTarget<Value>: NSObject {
    let chosen: (Value) -> Void
    init(_ chosen: @escaping (Value) -> Void) { self.chosen = chosen }
    @objc func choose(_ item: NSMenuItem) {
        if let value = item.representedObject as? Value { chosen(value) }
    }
}

struct ToggleRow: View {
    let title: String
    @Binding var isOn: Bool
    var help: String = ""

    var body: some View {
        Toggle(isOn: $isOn) {
            Text(title).font(.panel(11))
        }
        .toggleStyle(.switch)
        .controlSize(.panel(.mini))
        .help(help)
    }
}

/// A slider driven by a `ControlSpec`: presented in the chosen vocabulary,
/// stored as the physical parameter.
struct SpecSlider: View {
    let spec: ControlSpec
    @Binding var physical: Double
    let vocabulary: Vocabulary
    var defaultPhysical: Double = 0

    var body: some View {
        ParamSlider(title: spec.name(vocabulary),
                    value: spec.binding($physical),
                    range: spec.range,
                    defaultValue: spec.fromPhysical(defaultPhysical),
                    decimals: spec.decimals,
                    unit: spec.unit,
                    help: spec.help(vocabulary, physical: physical))
    }
}

/// A film or paper picker with its stocks grouped by kind
/// (`PackIndexEntry.groups`): colour negative, motion picture, colour slide and
/// black and white for films; colour, motion picture print film and black and
/// white for papers.
struct StockPicker: View {
    let title: String
    let entries: [PackIndexEntry]
    var films = true
    @Binding var selection: String

    var body: some View {
        LabeledContent {
            Picker("", selection: $selection) {
                ForEach(PackIndexEntry.groups(entries, films: films), id: \.title) { group in
                    SwiftUI.Section(group.title) {
                        ForEach(group.entries) { entry in
                            Text(entry.name).tag(entry.stock)
                        }
                    }
                }
            }
            .labelsHidden().controlSize(.panel(.small))
        } label: {
            Text(title).font(.panel(11)).foregroundStyle(.secondary)
        }
    }
}

/// The camera filters a stock carries (`ProfilePack.lensFilters`): Kodak's
/// Wratten filters on a black-and-white film, warming, cooling and conversion
/// filters on a colour one. Each shows how far it holds back a mid-grey.
struct LensFilterPicker: View {
    let filters: [LensFilterRef]
    @Binding var selection: String?

    var body: some View {
        Picker("Filter", selection: $selection) {
            Text("None").tag(String?.none)
            ForEach(filters) { filter in
                Text("\(filter.designation) · \(Self.factor(filter.factor))")
                    .tag(String?.some(filter.id))
            }
        }
        .controlSize(.panel(.small)).font(.panel(11))
        .help(filters.contains { $0.wratten != nil }
              ? "A coloured filter on the lens, measured from Kodak's Wratten data. It passes its own colour and holds back the rest: yellow, orange and red darken a blue sky progressively; red lightens skin and darkens foliage; green does the opposite; blue lightens skies and haze and deepens reds. Exposure is opened up by the filter factor shown, as a photographer would, so a grey card prints the same."
              : "A warming, cooling or conversion filter on the lens, measured from its maker's transmission curves (Kodak's Wratten 81C, 82A, 82C, 85 and 85B, Tiffen's 812): the film sees the scene through it, wavelength by wavelength, with its own sensitivities. The 81C holds back blue and some green, a plain amber warmth; the 812 holds back violet and a little blue and lets blue and green through alike, so its warmth leans pink: both for daylight film's cool shade, overcast light and flash. The 82A and 82C hold back red and some green, the 82C about twice as much: they cool warm light, morning and evening sun on daylight film, or lamps warmer than a tungsten film's 3200 K, the 82A taking 3000 K and the 82C 2800 K to about 3200 K. The 85 and 85B hold back blue and much of the green and pass the red: they convert daylight for tungsten film, rated 5500 K to 3400 K and to 3200 K. Measured, both go further than rated, to about 3300 K and 2800 K, and a tungsten film's own layers see the same: balanced for 3200 K, it takes daylight through the 85 a little cool and through the 85B a little warm. Kodak names the 85 for its tungsten stocks in daylight. On daylight film they warm strongly. Exposure is opened up by the filter factor shown, as a photographer would, so the picture keeps its brightness: for the 85 and 85B the factor in daylight, the light they are made for.")
    }

    /// "8.2×, 3.0 stops": how much the filter holds back from a mid-grey.
    static func factor(_ factor: Float) -> String {
        String(format: "%.1f×, %.1f stops", factor, log2(max(factor, 1)))
    }
}

/// What a view shows, compared value by value: the values may be of any
/// equatable types.
struct Inputs: Equatable {
    private let values: [any Equatable]

    init(_ values: any Equatable...) { self.values = values }

    static func == (a: Inputs, b: Inputs) -> Bool {
        a.values.count == b.values.count && zip(a.values, b.values).allSatisfy { $0.sameValue(as: $1) }
    }
}

private extension Equatable {
    func sameValue(as other: any Equatable) -> Bool { (other as? Self) == self }
}

/// `content`, made again only when `inputs` change. Its controls write to
/// the document as they would anyway; only remaking them waits for a change
/// in what they show, so `inputs` has to hold everything `content` reads.
struct Redrawn<Content: View>: View {
    let inputs: Inputs
    let content: () -> Content

    init(_ inputs: Inputs, @ViewBuilder content: @escaping () -> Content) {
        self.inputs = inputs
        self.content = content
    }

    var body: some View {
        Keyed(inputs: inputs, content: content).equatable()
    }

    private struct Keyed: View, Equatable {
        let inputs: Inputs
        let content: () -> Content
        static func == (a: Keyed, b: Keyed) -> Bool { a.inputs == b.inputs }
        var body: some View { content() }
    }
}
