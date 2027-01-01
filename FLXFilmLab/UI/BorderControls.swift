import SwiftUI
import AppKit

/// The inspector's Border: whether there is one, the canvas's proportions,
/// its colour and how wide it is. The canvas shows it as it is set.
struct BorderControls: View {
    @Binding var border: PrintBorder
    let picture: URL?
    /// Custom chosen for this picture: its sides show, to be typed, also
    /// while they are ones the menu has.
    @State private var typesCanvas = false
    /// The last colour of one's own, for every picture ("0.85 0.81 0.75").
    @AppStorage("borderColour") private var storedColour = ""

    var body: some View {
        VStack(alignment: .leading, spacing: pt(5)) {
            ToggleRow(title: "Add a border", isOn: $border.enabled,
                      help: "A border round the picture, on screen and in the files Export writes. It is outside the picture: the film, the meters and the histogram do not see it.")
            if border.enabled { controls }
        }
        .onChange(of: picture) { typesCanvas = false }
    }

    @ViewBuilder private var controls: some View {
        Picker("Canvas", selection: canvas) {
            ForEach(BorderCanvas.allCases) { Text($0.rawValue).tag($0) }
        }
        .controlSize(.panel(.small)).font(.panel(11))
        .help("The proportions of the picture with its border, width to height. Even all round is as wide on every side; any other is wider on two of them, so the whole picture fits, uncut.")

        if canvas.wrappedValue == .custom {
            HStack(spacing: 4) {
                TextField("Width", value: side(\.width), format: .number).frame(width: pt(52))
                Text(":").foregroundStyle(.secondary)
                TextField("Height", value: side(\.height), format: .number).frame(width: pt(52))
                Spacer()
            }
            .textFieldStyle(.roundedBorder).controlSize(.panel(.small)).font(.panel(11))
        }

        HStack(spacing: 7) {
            Text("Colour").font(.panel(11))
            swatch(.white, "White")
            swatch(.black, "Black")
            ColourWell(colour: own) { colour in
                storedColour = "\(colour.red) \(colour.green) \(colour.blue)"
                border.colour = colour
            }
            .frame(width: pt(38), height: pt(18))
            .padding(2)
            .overlay(RoundedRectangle(cornerRadius: 6)
                .strokeBorder(isOwn ? Color.accentColor : .clear, lineWidth: 1.5))
            .help("A colour of your own. The panel's eyedropper takes one from the picture.")
        }

        ParamSlider(title: "Width",
                    value: Binding(get: { border.width * 100 }, set: { border.width = $0 / 100 }),
                    range: PrintBorder.widths.lowerBound * 100...PrintBorder.widths.upperBound * 100,
                    defaultValue: PrintBorder.standardWidth * 100, decimals: 1, unit: " %",
                    help: "How wide the border is where it is narrowest, as a share of the picture's short edge. At 0 % a canvas of another shape than the picture adds only the two bars it needs.",
                    isFinerLow: true)
    }

    private var canvas: Binding<BorderCanvas> {
        Binding(get: { BorderCanvas(border, typing: typesCanvas) },
                set: { choice in
                    typesCanvas = choice == .custom
                    border.canvas = choice == .custom ? border.canvas ?? .init(width: 1, height: 1) : choice.proportion
                })
    }

    private func side(_ side: WritableKeyPath<PrintBorder.Proportion, Double>) -> Binding<Double> {
        Binding(get: { (border.canvas ?? .init(width: 1, height: 1))[keyPath: side] },
                set: { value in
                    guard value > 0 else { return }
                    typesCanvas = true
                    var canvas = border.canvas ?? .init(width: 1, height: 1)
                    canvas[keyPath: side] = value
                    border.canvas = canvas
                })
    }

    /// Neither white nor black.
    private var isOwn: Bool { border.colour != .white && border.colour != .black }

    /// What the well shows: this border's own colour, else the last chosen.
    private var own: PrintBorder.Colour {
        if isOwn { return border.colour }
        let v = storedColour.split(separator: " ").compactMap { Double($0) }
        return v.count == 3 ? .init(red: v[0], green: v[1], blue: v[2]) : .standard
    }

    private func swatch(_ colour: PrintBorder.Colour, _ name: String) -> some View {
        Button {
            ColourWell.finish()
            border.colour = colour
        } label: {
            Circle()
                .fill(colour == .white ? Color.white : .black)
                .overlay(Circle().strokeBorder(Color.gray.opacity(0.7), lineWidth: 0.5))
                .frame(width: pt(16), height: pt(16))
                .padding(3)
                .overlay(Circle().strokeBorder(border.colour == colour ? Color.accentColor : .clear, lineWidth: 1.5))
                .contentShape(Circle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(name)
        .accessibilityAddTraits(border.colour == colour ? .isSelected : [])
        .help(name)
    }
}

/// The system's colour well: a click chooses its colour and opens the colour
/// panel, and what is picked there comes back as it is dragged.
///
/// SwiftUI's ColorPicker says nothing until the colour changes, so a click on
/// it could not take up the colour it shows.
private struct ColourWell: NSViewRepresentable {
    let colour: PrintBorder.Colour
    let choose: (PrintBorder.Colour) -> Void

    final class Well: NSColorWell {
        var choose: ((PrintBorder.Colour) -> Void)?
        /// The colour it was given, as it was given: the panel rounds.
        var given = PrintBorder.Colour.white {
            didSet { color = NSColor(colorSpace: .extendedSRGB, components: [given.red, given.green, given.blue, 1], count: 4) }
        }

        /// The one the colour panel is open for.
        static weak var picking: Well?

        override func activate(_ exclusive: Bool) {
            super.activate(exclusive)
            Self.picking = self
            choose?(given)
        }

        @objc func picked() {
            guard let c = color.usingColorSpace(.extendedSRGB) else { return }
            let now = PrintBorder.Colour(red: c.redComponent, green: c.greenComponent, blue: c.blueComponent)
            guard !now.isNear(given) else { return }
            choose?(now)
        }
    }

    func makeNSView(context: Context) -> Well {
        let well = Well()
        well.colorWellStyle = .default
        well.supportsAlpha = false
        well.target = well
        well.action = #selector(Well.picked)
        well.setAccessibilityLabel("Own colour")
        well.choose = choose
        well.given = colour
        return well
    }

    func updateNSView(_ well: Well, context: Context) {
        well.choose = choose
        if well.given != colour { well.given = colour }
    }

    /// The panel goes with the controls, or it would stay open with nothing to
    /// colour.
    static func dismantleNSView(_ well: Well, coordinator: ()) {
        if well === Well.picking { finish() }
    }

    /// White or black chosen instead: no more picking, the panel put away.
    static func finish() {
        guard let well = Well.picking, well.isActive else { return }
        well.deactivate()
        Well.picking = nil
        NSColorPanel.shared.orderOut(nil)
    }
}

private extension PrintBorder.Colour {
    /// The same to a sixteen-bit file, near enough.
    func isNear(_ other: Self) -> Bool {
        abs(red - other.red) < 2e-5 && abs(green - other.green) < 2e-5 && abs(blue - other.blue) < 2e-5
    }
}
