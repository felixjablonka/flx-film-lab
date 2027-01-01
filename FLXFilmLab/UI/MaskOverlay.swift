import AppKit
import SwiftUI

/// On-canvas mask editing: draw the outline, drag the control points.
/// Points are stored normalised, so a mask drawn on the proxy applies unchanged
/// to the full-resolution export. The exposure gradients are edited here too,
/// sharing the selection: identifiers are unique across both.
///
/// Points belong to the frame, not to the print: on a turned, levelled or
/// cropped print they are drawn and dragged through `map`, where the image on
/// screen comes from in the frame.
struct MaskOverlay: View {
    @Binding var masks: [LocalMask]
    @Binding var gradients: [ExposureGradient]
    @Binding var selected: UUID?
    let frame: CGRect
    var map: GeometryMap? = nil
    /// A white outline vanishes on a white surround, so it flips to dark.
    var onLightBackground: Bool = false
    /// The lines hidden, to see the print without them: the masks and
    /// gradients still act, and nothing can be dragged (ContentView).
    var linesHidden: Bool = false

    /// Drag locations have to be read in the overlay's own space.
    ///
    /// `.position()` re-roots a view's coordinate space on itself, so a plain
    /// `DragGesture` on a positioned handle reports a location inside the 9-point
    /// circle rather than on the canvas — every drag normalised to roughly zero
    /// and threw the control point into the top-left corner. Naming the space
    /// and asking the gesture for that space is the fix.
    private static let space = "maskCanvas"

    /// Where a drag started, so a handle moves by the drag's translation instead
    /// of jumping its centre to the cursor.
    @State private var dragOrigin: [String: CGPoint] = [:]
    /// A gradient's handles at the start of a drag: the middle one moves both.
    @State private var gradientDragOrigin: [CGPoint]?
    /// A point being drawn out of a polygon's edge: the mask, the point it
    /// comes after, where the edge was, and the press that began it.
    @State private var adding: (mask: UUID, after: Int, start: CGPoint, press: CGPoint)?
    /// A polygon being moved whole: its points and its middle as the drag began.
    @State private var moving: (mask: UUID, points: [CGPoint], middle: CGPoint)?

    var body: some View {
        if linesHidden {
            Color.clear.allowsHitTesting(false)
        } else {
            overlay
        }
    }

    private var overlay: some View {
        ZStack {
            ForEach(masks) { mask in
                if mask.enabled {
                    outline(for: mask)
                        .stroke(style: StrokeStyle(lineWidth: mask.id == selected ? 1.5 : 1,
                                                   dash: mask.stops >= 0 ? [] : [4, 3]))
                        .foregroundStyle(mask.id == selected
                                         ? Color.accentColor
                                         : (onLightBackground ? Color.black.opacity(0.45)
                                                              : Color.white.opacity(0.45)))
                        .shadow(color: (onLightBackground ? Color.white : Color.black).opacity(0.6),
                                radius: 1)
                }
            }
            ForEach(gradients) { g in
                if g.enabled, g.points.count >= (g.isOval ? 3 : 2) {
                    let colour = g.id == selected
                        ? Color.accentColor
                        : (onLightBackground ? Color.black.opacity(0.45) : Color.white.opacity(0.45))
                    let width: CGFloat = g.id == selected ? 1.5 : 1
                    let lines = g.isOval ? ovalLines(g) : gradientLines(g)
                    // Solid where the compensation is full, dashed where it has
                    // faded out, so the direction reads at a glance. Clipped to
                    // the frame: there is nothing to act on past it.
                    lines.full.stroke(style: StrokeStyle(lineWidth: width))
                        .foregroundStyle(colour)
                        .shadow(color: (onLightBackground ? Color.white : Color.black).opacity(0.6), radius: 1)
                        .clipped()
                    lines.none.stroke(style: StrokeStyle(lineWidth: width, dash: [6, 4]))
                        .foregroundStyle(colour)
                        .shadow(color: (onLightBackground ? Color.white : Color.black).opacity(0.6), radius: 1)
                        .clipped()
                }
            }
            if let selected, let index = masks.firstIndex(where: { $0.id == selected }) {
                handles(maskIndex: index)
            } else if let selected, let index = gradients.firstIndex(where: { $0.id == selected }) {
                if gradients[index].isOval, gradients[index].points.count >= 3 {
                    // The centre carries the oval; each axis end shapes it.
                    gradientHandle(id: selected, pointIndex: 0, movesAll: true)
                    gradientHandle(id: selected, pointIndex: 1)
                    gradientHandle(id: selected, pointIndex: 2)
                } else if gradients[index].points.count >= 2 {
                    gradientHandle(id: selected, pointIndex: 0)
                    gradientHandle(id: selected, pointIndex: 1)
                    gradientHandle(id: selected, pointIndex: nil, movesAll: true)
                }
            }
        }
        .coordinateSpace(name: Self.space)
        .allowsHitTesting(selected != nil)
    }

    /// A point of the frame, normalised, on the canvas.
    private func point(_ p: CGPoint) -> CGPoint {
        guard let map, !map.isIdentity else { return CGPoint(x: p.x * frame.width, y: p.y * frame.height) }
        let o = map.outputPoint(fromNormalised: p)
        return CGPoint(x: o.x / CGFloat(map.outputWidth) * frame.width,
                       y: o.y / CGFloat(map.outputHeight) * frame.height)
    }

    /// A point on the canvas in the frame, normalised.
    private func normalized(_ p: CGPoint) -> CGPoint {
        var n = CGPoint(x: p.x / max(frame.width, 1), y: p.y / max(frame.height, 1))
        if let map, !map.isIdentity {
            n = map.normalisedSource(fromOutput: CGPoint(x: n.x * CGFloat(map.outputWidth),
                                                         y: n.y * CGFloat(map.outputHeight)))
        }
        return CGPoint(x: min(max(n.x, -0.5), 1.5), y: min(max(n.y, -0.5), 1.5))
    }

    /// Where `start` goes when dragged by `translation` on the canvas.
    private func dragged(_ start: CGPoint, by translation: CGSize) -> CGPoint {
        let p = point(start)
        return normalized(CGPoint(x: p.x + translation.width, y: p.y + translation.height))
    }

    private func outline(for mask: LocalMask) -> Path {
        var path = Path()
        let pts = mask.points.map(point)
        guard !pts.isEmpty else { return path }
        switch mask.shape {
        case .polygon:
            // The mask's own edge, which bows out between its points.
            guard pts.count >= LocalMask.fewestPoints else { return path }
            path.addLines(MaskRasterizer.polygonOutline(mask.points).map(point))
            path.closeSubpath()
        case .oval:
            guard pts.count >= 3 else { return path }
            let c = pts[0]
            let u = CGPoint(x: pts[1].x - c.x, y: pts[1].y - c.y)
            let v = CGPoint(x: pts[2].x - c.x, y: pts[2].y - c.y)
            for i in 0...64 {
                let t = 2 * CGFloat.pi * CGFloat(i) / 64
                let p = CGPoint(x: c.x + u.x * cos(t) + v.x * sin(t),
                                y: c.y + u.y * cos(t) + v.y * sin(t))
                if i == 0 { path.move(to: p) } else { path.addLine(to: p) }
            }
        case .gradient:
            guard pts.count >= 2 else { return path }
            // The two card edges, perpendicular to the handle direction
            let a = pts[0], b = pts[1]
            let d = CGPoint(x: b.x - a.x, y: b.y - a.y)
            let length = max(sqrt(d.x * d.x + d.y * d.y), 1)
            let n = CGPoint(x: -d.y / length, y: d.x / length)
            let reach = max(frame.width, frame.height)
            for anchor in [a, b] {
                path.move(to: CGPoint(x: anchor.x - n.x * reach, y: anchor.y - n.y * reach))
                path.addLine(to: CGPoint(x: anchor.x + n.x * reach, y: anchor.y + n.y * reach))
            }
            path.move(to: a); path.addLine(to: b)
        }
        return path
    }

    @ViewBuilder
    private func handles(maskIndex: Int) -> some View {
        // Re-check the index on every access: a mask can be deleted while its
        // handles are on screen.
        if masks.indices.contains(maskIndex) {
            let mask = masks[maskIndex]
            if mask.shape == .polygon, mask.enabled {
                let middles = MaskRasterizer.polygonMiddles(mask.points)
                ForEach(middles.indices, id: \.self) { i in
                    addingDot(mask: mask, after: i, at: middles[i])
                }
            }
            ForEach(mask.points.indices, id: \.self) { i in
                handle(maskIndex: maskIndex, pointIndex: i, isCentre: mask.shape == .oval && i == 0)
            }
            if mask.shape == .polygon, mask.enabled, mask.points.count >= LocalMask.fewestPoints {
                middleHandle(mask: mask)
            }
        }
    }

    /// Between a polygon's points, on its edge: dragged, it is another point.
    /// Not where the two are so close that their own handles meet. The one
    /// being dragged stays, unseen, or its drag would end with it.
    private func addingDot(mask: LocalMask, after i: Int, at middle: CGPoint) -> some View {
        let a = point(mask.points[i]), b = point(mask.points[(i + 1) % mask.points.count])
        let isAdding = adding?.mask == mask.id && adding?.after == i
        let shows = hypot(b.x - a.x, b.y - a.y) > 44 && !isAdding

        return Circle()
            .fill(Color.white.opacity(0.9))
            .overlay(Circle().stroke(Color.accentColor, lineWidth: 1.2))
            .frame(width: 7, height: 7)
            .contentShape(Circle().inset(by: -6))
            .opacity(shows ? 1 : 0)
            .position(point(middle))
            .gesture(
                // A click alone adds nothing.
                DragGesture(minimumDistance: 3, coordinateSpace: .named(Self.space))
                    .onChanged { value in
                        guard let index = masks.firstIndex(where: { $0.id == mask.id }),
                              masks[index].points.indices.contains(i) else { return }
                        if adding?.mask != mask.id || adding?.after != i || adding?.press != value.startLocation {
                            adding = (mask.id, i, middle, value.startLocation)
                            masks[index].points.insert(dragged(middle, by: value.translation), at: i + 1)
                        } else if let start = adding?.start, masks[index].points.indices.contains(i + 1) {
                            masks[index].points[i + 1] = dragged(start, by: value.translation)
                        }
                    }
                    .onEnded { _ in adding = nil }
            )
            .allowsHitTesting(shows || isAdding)
    }

    /// In a polygon's middle, as an oval's centre: it carries the whole.
    private func middleHandle(mask: LocalMask) -> some View {
        let middle = MaskRasterizer.polygonCentre(mask.points), at = point(middle)
        // In a small mask, no nearer to a point than halfway: the press goes
        // to the handle it is closest to.
        let nearest = mask.points.map(point).map { hypot($0.x - at.x, $0.y - at.y) }.min() ?? 0
        return Circle()
            .fill(Color.white)
            .overlay(Circle().stroke(Color.accentColor, lineWidth: 1.4))
            .frame(width: 11, height: 11)
            .contentShape(Circle().inset(by: 5.5 - min(14.5, nearest / 2)))
            .position(at)
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .named(Self.space))
                    .onChanged { value in
                        guard let index = masks.firstIndex(where: { $0.id == mask.id }) else { return }
                        if moving?.mask != mask.id { moving = (mask.id, masks[index].points, middle) }
                        guard let start = moving, start.points.count == masks[index].points.count else { return }
                        let to = value.translation == .zero ? start.middle : dragged(start.middle, by: value.translation)
                        let moved = start.points.map {
                            CGPoint(x: $0.x + (to.x - start.middle.x), y: $0.y + (to.y - start.middle.y))
                        }
                        if moved != masks[index].points { masks[index].points = moved }
                    }
                    .onEnded { _ in moving = nil }
            )
    }

    private func removePoint(_ i: Int, of id: UUID) {
        guard let index = masks.firstIndex(where: { $0.id == id }), masks[index].canLosePoint,
              masks[index].points.indices.contains(i) else { return }
        // The points after it go by other numbers now.
        dragOrigin = [:]
        masks[index].points.remove(at: i)
    }

    private func handle(maskIndex: Int, pointIndex: Int, isCentre: Bool) -> some View {
        let position = masks.indices.contains(maskIndex)
            && masks[maskIndex].points.indices.contains(pointIndex)
            ? point(masks[maskIndex].points[pointIndex]) : .zero
        let mask = masks.indices.contains(maskIndex) ? masks[maskIndex] : LocalMask(shape: .oval)

        return Circle()
            .fill(isCentre ? Color.white : Color.accentColor)
            .overlay(Circle().stroke(isCentre ? Color.accentColor : .white, lineWidth: 1.4))
            .frame(width: isCentre ? 11 : 9, height: isCentre ? 11 : 9)
            // A 9-point target is hard to hit; the padding is invisible but grabbable.
            .contentShape(Circle().inset(by: -9))
            .overlay {
                if mask.shape == .polygon {
                    HandleMenu(title: "Delete Point", isEnabled: mask.canLosePoint) {
                        removePoint(pointIndex, of: mask.id)
                    }
                    .frame(width: 27, height: 27)
                }
            }
            .position(position)
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .named(Self.space))
                    .onChanged { value in
                        guard masks.indices.contains(maskIndex),
                              masks[maskIndex].points.indices.contains(pointIndex) else { return }

                        let key = "\(masks[maskIndex].id)-\(pointIndex)"
                        let start = dragOrigin[key] ?? masks[maskIndex].points[pointIndex]
                        if dragOrigin[key] == nil { dragOrigin[key] = start }

                        // A press alone moves nothing, not even by a rounding.
                        let moved = value.translation == .zero ? start : dragged(start, by: value.translation)
                        guard moved != masks[maskIndex].points[pointIndex] else { return }

                        if isCentre {
                            // An oval's axes are stored relative to its centre, so
                            // moving the centre alone would reshape it rather than
                            // move it. Carry the axis handles along.
                            let shift = CGPoint(x: moved.x - masks[maskIndex].points[0].x,
                                                y: moved.y - masks[maskIndex].points[0].y)
                            for j in masks[maskIndex].points.indices {
                                masks[maskIndex].points[j].x += shift.x
                                masks[maskIndex].points[j].y += shift.y
                            }
                        } else {
                            masks[maskIndex].points[pointIndex] = moved
                        }
                    }
                    .onEnded { _ in
                        guard masks.indices.contains(maskIndex) else { return }
                        dragOrigin["\(masks[maskIndex].id)-\(pointIndex)"] = nil
                    }
            )
            .simultaneousGesture(TapGesture(count: 2).onEnded { removePoint(pointIndex, of: mask.id) },
                                 including: mask.shape == .polygon ? .all : .subviews)
    }

    // MARK: - Exposure gradient

    /// The full-compensation edge with the handle line, and the edge where it
    /// has faded out, each drawn right across the frame.
    private func gradientLines(_ g: ExposureGradient) -> (full: Path, none: Path) {
        let a = point(g.points[0]), b = point(g.points[1])
        let d = CGPoint(x: b.x - a.x, y: b.y - a.y)
        let length = max(sqrt(d.x * d.x + d.y * d.y), 1)
        let n = CGPoint(x: -d.y / length, y: d.x / length)
        let reach = max(frame.width, frame.height) * 2
        var full = Path(), none = Path()
        full.move(to: CGPoint(x: a.x - n.x * reach, y: a.y - n.y * reach))
        full.addLine(to: CGPoint(x: a.x + n.x * reach, y: a.y + n.y * reach))
        full.move(to: a); full.addLine(to: b)
        none.move(to: CGPoint(x: b.x - n.x * reach, y: b.y - n.y * reach))
        none.addLine(to: CGPoint(x: b.x + n.x * reach, y: b.y + n.y * reach))
        return (full, none)
    }

    /// An oval gradient's two outlines, each the oval scaled about its centre:
    /// the oval itself, where its compensation has faded out, and the oval
    /// shrunk by its feather, inside which it is full; swapped when it acts
    /// outside. Drawn as the linear gradient's lines are, solid where the
    /// compensation is full and dashed where it is none.
    private func ovalLines(_ g: ExposureGradient) -> (full: Path, none: Path) {
        let c = g.points[0]
        let u = CGPoint(x: g.points[1].x - c.x, y: g.points[1].y - c.y)
        let v = CGPoint(x: g.points[2].x - c.x, y: g.points[2].y - c.y)
        func ellipse(_ scale: CGFloat) -> Path {
            // Through `point` a sample at a time, so a turned or levelled print
            // draws it where the frame's pixels went.
            var path = Path()
            for i in 0...96 {
                let t = 2 * CGFloat.pi * CGFloat(i) / 96
                let p = point(CGPoint(x: c.x + scale * (u.x * cos(t) + v.x * sin(t)),
                                      y: c.y + scale * (u.y * cos(t) + v.y * sin(t))))
                if i == 0 { path.move(to: p) } else { path.addLine(to: p) }
            }
            return path
        }
        let outer = ellipse(1), inner = ellipse(CGFloat(1 - min(max(g.featherAmount, 0), 1)))
        return g.isInverted ? (outer, inner) : (inner, outer)
    }

    /// One of a gradient's handles, or (`pointIndex` nil) the one between a
    /// linear gradient's two. A handle that `movesAll` carries the whole
    /// gradient: the middle one slides the transition without changing its
    /// angle or width, an oval's centre moves the oval. Found by identifier on
    /// every access, so deleting the gradient while it is being dragged is
    /// harmless.
    private func gradientHandle(id: UUID, pointIndex: Int?, movesAll: Bool = false) -> some View {
        let points = gradients.first(where: { $0.id == id })?.points ?? []
        let position: CGPoint
        if points.count >= 2 {
            position = pointIndex.map { points.indices.contains($0) ? point(points[$0]) : .zero }
                ?? point(CGPoint(x: (points[0].x + points[1].x) / 2, y: (points[0].y + points[1].y) / 2))
        } else {
            position = .zero
        }
        let isMiddle = movesAll

        return Circle()
            .fill(isMiddle ? Color.white : Color.accentColor)
            .overlay(Circle().stroke(isMiddle ? Color.accentColor : .white, lineWidth: 1.4))
            .frame(width: isMiddle ? 11 : 9, height: isMiddle ? 11 : 9)
            .contentShape(Circle().inset(by: -9))
            .position(position)
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .named(Self.space))
                    .onChanged { value in
                        guard let index = gradients.firstIndex(where: { $0.id == id }),
                              gradients[index].points.count >= 2 else { return }
                        let start = gradientDragOrigin ?? gradients[index].points
                        if gradientDragOrigin == nil { gradientDragOrigin = start }
                        if movesAll {
                            gradients[index].points = start.map { dragged($0, by: value.translation) }
                        } else if let i = pointIndex, start.indices.contains(i) {
                            gradients[index].points[i] = dragged(start[i], by: value.translation)
                        }
                    }
                    .onEnded { _ in gradientDragOrigin = nil }
            )
    }
}

/// A handle's right-click menu, of one command. AppKit's: SwiftUI's
/// `contextMenu` does not open on a view that can also be dragged. Laid over
/// the handle, it takes the right-click (or Control-click) and nothing else.
private struct HandleMenu: NSViewRepresentable {
    let title: String
    let isEnabled: Bool
    let action: () -> Void

    final class Catcher: NSView {
        var title = "", isEnabled = true, action: () -> Void = {}

        override func hitTest(_ point: NSPoint) -> NSView? {
            guard let event = NSApp.currentEvent,
                  event.type == .rightMouseDown
                    || (event.type == .leftMouseDown && event.modifierFlags.contains(.control)) else { return nil }
            return super.hitTest(point)
        }

        override func menu(for event: NSEvent) -> NSMenu? {
            let menu = NSMenu()
            menu.autoenablesItems = false
            let item = NSMenuItem(title: title, action: #selector(choose), keyEquivalent: "")
            item.target = self
            item.isEnabled = isEnabled
            menu.addItem(item)
            return menu
        }

        // Only a Control-click comes here (hitTest).
        override func mouseDown(with event: NSEvent) {
            if let menu = menu(for: event) { NSMenu.popUpContextMenu(menu, with: event, for: self) }
        }

        @objc private func choose() { action() }
    }

    func makeNSView(context: Context) -> Catcher { Catcher() }

    func updateNSView(_ view: Catcher, context: Context) {
        view.title = title
        view.isEnabled = isEnabled
        view.action = action
    }
}
