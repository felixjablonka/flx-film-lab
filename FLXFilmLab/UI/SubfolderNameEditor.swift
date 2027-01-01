import SwiftUI

/// The name of the exports' sub-folder, put together by hand: the parts in it
/// as pieces to drag into order, over every part there is to add with a click.
struct SubfolderNameEditor: View {
    typealias Part = ExportSubfolder.Part

    @Binding var subfolder: ExportSubfolder
    @State private var frames: [Part: CGRect] = [:]
    @State private var drag: Drag?

    /// A piece on its way: where it was taken hold of, where it is, and the
    /// place it would take, which the others leave free.
    private struct Drag {
        let part: Part, grip: CGSize
        var at: CGPoint, place: Int
    }

    /// The parts as they would be if a piece on its way were let go of.
    private var shown: [Part] {
        guard let drag else { return subfolder.parts }
        var moved = subfolder
        moved.move(drag.part, to: drag.place)
        return moved.parts
    }

    private static let space = "subfolder name", gap: CGFloat = 6

    var body: some View {
        VStack(alignment: .leading, spacing: 9) {
            Wrap(gap: Self.gap) {
                if subfolder.parts.isEmpty {
                    Text("No sub-folder. Click a part to begin its name.")
                        .foregroundStyle(.secondary)
                        .frame(height: 22)
                }
                ForEach(shown) { piece($0) }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .coordinateSpace(.named(Self.space))
            .padding(6)
            .background {
                RoundedRectangle(cornerRadius: 7).fill(.black.opacity(0.22))
                RoundedRectangle(cornerRadius: 7).strokeBorder(.separator)
            }
            .accessibilityElement(children: .contain)
            .accessibilityLabel("Name of the sub-folder")
            Wrap(gap: Self.gap) {
                ForEach(Part.allCases) { part in
                    let isIn = subfolder.parts.contains(part)
                    Button { change { $0.add(part) } } label: {
                        Label(part.title, systemImage: isIn ? "checkmark" : "plus").labelStyle(Close())
                    }
                    .disabled(isIn)
                    .help(isIn ? "In the name" : "Add to the name")
                }
            }
            .controlSize(.small)
        }
    }

    private func piece(_ part: Part) -> some View {
        let index = subfolder.parts.firstIndex(of: part) ?? 0, moving = drag?.part == part
        return HStack(spacing: 5) {
            Text(part.title).lineLimit(1).fixedSize()
            Button { change { $0.remove(part) } } label: {
                Image(systemName: "xmark").font(.system(size: 8, weight: .bold)).frame(width: 12, height: 14)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .foregroundStyle(.secondary)
            .help("Take out of the name")
            .accessibilityLabel("Take out \(part.title)")
        }
        .padding(.leading, 9).padding(.trailing, 5)
        .frame(height: 22)
        .background(Color.accentColor.opacity(moving ? 1 : 0.45), in: RoundedRectangle(cornerRadius: 5))
        .shadow(color: .black.opacity(moving ? 0.45 : 0), radius: 4, y: 1)
        .contentShape(Rectangle())
        .onGeometryChange(for: CGRect.self) { $0.frame(in: .named(Self.space)) } action: { frames[part] = $0 }
        .gesture(DragGesture(minimumDistance: 3, coordinateSpace: .named(Self.space))
            .onChanged { move in
                let origin = frames[part]?.origin ?? .zero, others = subfolder.parts.filter { $0 != part }.compactMap { frames[$0] }
                let grip = drag?.grip ?? CGSize(width: move.startLocation.x - origin.x, height: move.startLocation.y - origin.y)
                let at = CGPoint(x: move.location.x - grip.width, y: move.location.y - grip.height)
                let place = Self.place(at: move.location, among: others)
                if drag?.place == place { drag?.at = at } else {
                    withAnimation(.easeOut(duration: 0.15)) { drag = Drag(part: part, grip: grip, at: at, place: place) }
                }
            }
            .onEnded { _ in
                withAnimation(.easeOut(duration: 0.15)) {
                    if let drag { subfolder.move(part, to: drag.place) }
                    drag = nil
                }
            })
        .contextMenu {
            Button("Move Left") { change { $0.move(part, to: index - 1) } }.disabled(index == 0)
            Button("Move Right") { change { $0.move(part, to: index + 1) } }.disabled(index == subfolder.parts.count - 1)
            Divider()
            Button("Take Out") { change { $0.remove(part) } }
        }
        .accessibilityAction(named: "Move Left") { change { $0.move(part, to: index - 1) } }
        .accessibilityAction(named: "Move Right") { change { $0.move(part, to: index + 1) } }
        .zIndex(moving ? 1 : 0)
        .layoutValue(key: Held.self, value: moving ? drag?.at : nil)
    }

    /// How many of the other pieces, which run in lines, come before `point`.
    static func place(at point: CGPoint, among others: [CGRect]) -> Int {
        others.filter { point.y > $0.maxY + gap / 2 || (point.y >= $0.minY - gap / 2 && point.x > $0.midX) }.count
    }

    private func change(_ edit: (inout ExportSubfolder) -> Void) {
        var next = subfolder
        edit(&next)
        withAnimation(.easeOut(duration: 0.15)) { subfolder = next }
    }

    /// A button's mark close to its word.
    private struct Close: LabelStyle {
        func makeBody(configuration: Configuration) -> some View {
            HStack(spacing: 4) { configuration.icon.font(.system(size: 9, weight: .semibold)); configuration.title }
        }
    }
}

/// Where a view in a `Wrap` is held, its place among the others left free.
private struct Held: LayoutValueKey {
    static let defaultValue: CGPoint? = nil
}

/// Views side by side, on as many lines as they need.
private struct Wrap: Layout {
    let gap: CGFloat

    private func places(_ subviews: Subviews, _ width: CGFloat) -> (origins: [CGPoint], size: CGSize) {
        var origins: [CGPoint] = [], at = CGPoint.zero, line: CGFloat = 0, widest: CGFloat = 0
        for view in subviews {
            let size = view.sizeThatFits(.unspecified)
            if at.x > 0, at.x + size.width > width { at = CGPoint(x: 0, y: at.y + line + gap); line = 0 }
            origins.append(at)
            widest = max(widest, at.x + size.width)
            at.x += size.width + gap
            line = max(line, size.height)
        }
        return (origins, CGSize(width: widest, height: at.y + line))
    }

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        places(subviews, proposal.width ?? .infinity).size
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        for (view, place) in zip(subviews, places(subviews, bounds.width).origins) {
            var at = place
            if let held = view[Held.self] {   // within the lines
                let size = view.sizeThatFits(.unspecified)
                at = CGPoint(x: max(0, min(held.x, bounds.width - size.width)), y: max(0, min(held.y, bounds.height - size.height)))
            }
            view.place(at: CGPoint(x: bounds.minX + at.x, y: bounds.minY + at.y), proposal: .unspecified)
        }
    }
}
