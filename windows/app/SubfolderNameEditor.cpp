#include "SubfolderNameEditor.h"

#include "Theme.h"

#include <QAbstractButton>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace {

constexpr int kGap = 6;             // between one and the next, and between lines
constexpr int kPad = 6;             // around the pieces
constexpr int kPieceHeight = 22, kButtonHeight = 21;
constexpr int kSettle = 150;        // ms

// Boxes side by side from the top left, on as many lines as they need.
std::vector<QRect> flow(const std::vector<QSize> &sizes, int width)
{
    std::vector<QRect> places;
    int x = 0, y = 0, line = 0;
    for (const QSize &size : sizes) {
        if (x > 0 && x + size.width() > width) {
            x = 0;
            y += line + kGap;
            line = 0;
        }
        places.emplace_back(QPoint(x, y), size);
        x += size.width() + kGap;
        line = std::max(line, size.height());
    }
    return places;
}

int bottomOf(const std::vector<QRect> &places)
{
    return places.empty() ? 0 : places.back().y() + places.back().height();
}

void drawLines(QPainter &p, const QColor &ink, qreal weight, const QList<QLineF> &lines)
{
    p.setPen(QPen(ink, weight, Qt::SolidLine, Qt::RoundCap));
    for (const QLineF &line : lines)
        p.drawLine(line);
}

} // namespace

// A part in the name: its title and the cross that takes it out.
class SubfolderNameEditor::Piece : public QWidget
{
public:
    Piece(SubfolderPart part, Field *field);

    const SubfolderPart part;
    QSize sizeHint() const override
    {
        return {9 + fontMetrics().horizontalAdvance(subfolderPartTitle(part)) + 5 + kCross + 5, kPieceHeight};
    }
    void glide(const QPoint &to, bool animate)
    {
        m_glide.stop();
        if (!animate || !isVisible() || pos() == to) {
            move(to);
            return;
        }
        m_glide.setEndValue(to);
        m_glide.start();
    }
    void hold() { m_glide.stop(); }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { hover(QPoint(-1, -1)); }
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    static constexpr int kCross = 12;
    bool onCross(const QPoint &p) const { return rect().contains(p) && p.x() >= width() - 5 - kCross - 2; }
    void hover(const QPoint &p)
    {
        const bool on = onCross(p);
        if (on != m_overCross) {
            m_overCross = on;
            setToolTip(on ? QStringLiteral("Take out of the name") : QString());
            update();
        }
        setCursor(on ? Qt::PointingHandCursor : Qt::OpenHandCursor);
    }

    Field *m_field;
    QPropertyAnimation m_glide;
    std::optional<QPoint> m_grip;       // where it is held, from its corner
    bool m_overCross = false, m_onCross = false;
};

// The name: its pieces on a darker ground.
class SubfolderNameEditor::Field : public QWidget
{
public:
    explicit Field(SubfolderNameEditor *editor) : QWidget(editor), m_editor(editor)
    {
        setFont(theme::label());
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setAccessibleName(QStringLiteral("Name of the sub-folder"));
        for (SubfolderPart part : subfolderParts()) {
            auto *piece = new Piece(part, this);
            piece->hide();
            m_pieces.push_back(piece);
        }
    }

    const ExportSubfolder &subfolder() const { return m_subfolder; }
    void set(const ExportSubfolder &subfolder)
    {
        if (subfolder == m_subfolder)
            return;
        m_held.reset();
        m_subfolder = subfolder;
        arrange(false);
    }
    // by hand: said to who listens
    void change(const std::function<void(ExportSubfolder &)> &edit)
    {
        ExportSubfolder next = m_subfolder;
        edit(next);
        if (next == m_subfolder)
            return;
        m_subfolder = next;
        arrange(true);
        emit m_editor->changed(next);
    }

    // The parts as they would be if the piece held were let go of.
    std::vector<SubfolderPart> shown() const
    {
        ExportSubfolder now = m_subfolder;
        if (m_held)
            now.move(m_held->part, m_held->place);
        return now.parts();
    }
    Piece *piece(SubfolderPart part) const
    {
        return *std::find_if(m_pieces.begin(), m_pieces.end(), [&](const Piece *p) { return p->part == part; });
    }

    bool holds(const Piece *piece) const { return m_held && m_held->part == piece->part; }
    // The piece held, its corner at `corner` and the pointer at `point`; let go
    // of; put back.
    void drag(Piece *piece, const QPoint &corner, const QPoint &point)
    {
        const QRect room = rect().adjusted(kPad, kPad, -kPad, -kPad);
        piece->hold();
        piece->move(std::clamp(corner.x(), room.left(), std::max(room.left(), room.right() + 1 - piece->width())),
                    std::clamp(corner.y(), room.top(), std::max(room.top(), room.bottom() + 1 - piece->height())));
        std::vector<QRect> others;
        for (size_t i = 0; i < m_order.size(); ++i)
            if (m_order[i] != piece->part)
                others.push_back(m_places[i]);
        const size_t place = placeAt(point, others);
        if (holds(piece) && m_held->place == place)
            return;
        m_held = Held{piece->part, place};
        piece->raise();
        piece->update();
        arrange(true);
    }
    void drop()
    {
        if (!m_held)
            return;
        const Held held = *m_held;
        m_held.reset();
        if (m_subfolder.parts() == movedParts(held))
            arrange(true);
        else
            change([&](ExportSubfolder &s) { s.move(held.part, held.place); });
        piece(held.part)->update();
    }
    void putBack()
    {
        if (!m_held)
            return;
        Piece *const held = piece(m_held->part);
        m_held.reset();
        arrange(true);
        held->update();
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        return std::max(kPieceHeight, bottomOf(flow(sizes(shown()), width - 2 * kPad))) + 2 * kPad;
    }
    QSize sizeHint() const override
    {
        const int wide = width() > 100 ? width() : 400;
        return {wide, heightForWidth(wide)};
    }
    QSize minimumSizeHint() const override { return {100, kPieceHeight + 2 * kPad}; }

protected:
    void resizeEvent(QResizeEvent *) override
    {
        if (width() != m_arrangedWidth)
            arrange(false);
    }
    void hideEvent(QHideEvent *) override { putBack(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(255, 255, 255, 28), 1));
        p.setBrush(QColor(0, 0, 0, 70));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6.5, 6.5);
        if (!m_subfolder.parts().empty())
            return;
        p.setPen(theme::secondary());
        p.drawText(rect().adjusted(kPad + 3, 0, -kPad, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("No sub-folder. Click a part to begin its name."));
    }

private:
    struct Held {
        SubfolderPart part;
        size_t place;
    };
    std::vector<SubfolderPart> movedParts(const Held &held) const
    {
        ExportSubfolder moved = m_subfolder;
        moved.move(held.part, held.place);
        return moved.parts();
    }
    std::vector<QSize> sizes(const std::vector<SubfolderPart> &parts) const
    {
        std::vector<QSize> sizes;
        for (SubfolderPart part : parts)
            sizes.push_back(piece(part)->sizeHint());
        return sizes;
    }
    void arrange(bool animate)
    {
        m_order = shown();
        m_places = flow(sizes(m_order), width() - 2 * kPad);
        for (QRect &place : m_places)
            place.translate(kPad, kPad);
        m_arrangedWidth = width();
        for (Piece *piece : m_pieces)
            if (!m_subfolder.has(piece->part))
                piece->hide();
        QWidget *before = nullptr;
        for (size_t i = 0; i < m_order.size(); ++i) {
            Piece *const piece = this->piece(m_order[i]);
            piece->resize(m_places[i].size());
            if (!holds(piece))
                piece->glide(m_places[i].topLeft(), animate);
            piece->show();
            piece->setAccessibleDescription(QStringLiteral("Part %1 of %2 of the name. Ctrl+Left and Ctrl+Right move it, "
                                                           "Delete takes it out.").arg(i + 1).arg(m_order.size()));
            if (before)
                setTabOrder(before, piece);
            before = piece;
        }
        const int needed = heightForWidth(width());
        if (std::exchange(m_height, needed) != needed) {
            updateGeometry();
            if (m_held)
                emit m_editor->linesChanged();
        }
        update();
    }

    SubfolderNameEditor *m_editor;
    std::vector<Piece *> m_pieces;      // one for every part, those in the name shown
    ExportSubfolder m_subfolder;
    std::optional<Held> m_held;
    std::vector<SubfolderPart> m_order;
    std::vector<QRect> m_places;        // where each goes, in m_order's order
    int m_arrangedWidth = -1, m_height = 0;
};

SubfolderNameEditor::Piece::Piece(SubfolderPart part, Field *field)
    : QWidget(field), part(part), m_field(field), m_glide(this, "pos")
{
    setFont(theme::label());
    setFocusPolicy(Qt::TabFocus);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);
    setAccessibleName(subfolderPartTitle(part));
    m_glide.setDuration(kSettle);
    m_glide.setEasingCurve(QEasingCurve::OutCubic);
}

void SubfolderNameEditor::Piece::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor ground = theme::accent();
    if (!m_field->holds(this))
        ground.setAlphaF(0.45f);
    p.setPen(hasFocus() ? QPen(QColor(255, 255, 255, 190), 1.5) : QPen(Qt::NoPen));
    p.setBrush(ground);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 5, 5);
    p.setPen(theme::primary());
    p.drawText(rect().adjusted(9, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, subfolderPartTitle(part));
    const QPointF c(width() - 5 - kCross / 2.0, height() / 2.0);
    const qreal r = 2.9;
    drawLines(p, m_overCross ? QColor(255, 255, 255) : QColor(255, 255, 255, 150), 1.5,
              {QLineF(c.x() - r, c.y() - r, c.x() + r, c.y() + r), QLineF(c.x() - r, c.y() + r, c.x() + r, c.y() - r)});
}

void SubfolderNameEditor::Piece::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_onCross = onCross(e->position().toPoint());
    if (!m_onCross) {
        m_grip = e->position().toPoint();
        setCursor(Qt::ClosedHandCursor);
    }
}

void SubfolderNameEditor::Piece::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint at = e->position().toPoint();
    if (!m_grip) {
        hover(at);
        return;
    }
    if (m_field->holds(this) || (at - *m_grip).manhattanLength() >= 3)
        m_field->drag(this, mapToParent(at) - *m_grip, mapToParent(at));
}

void SubfolderNameEditor::Piece::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const QPoint at = e->position().toPoint();
    m_grip.reset();
    if (std::exchange(m_onCross, false)) {
        if (onCross(at))
            m_field->change([this](ExportSubfolder &s) { s.remove(part); });
        return;
    }
    m_field->drop();
    hover(at);
}

void SubfolderNameEditor::Piece::contextMenuEvent(QContextMenuEvent *e)
{
    if (m_grip)
        return;
    const std::vector<SubfolderPart> &parts = m_field->subfolder().parts();
    const size_t index = size_t(std::find(parts.begin(), parts.end(), part) - parts.begin());
    QMenu menu(this);
    QAction *left = menu.addAction(QStringLiteral("Move Left"));
    QAction *right = menu.addAction(QStringLiteral("Move Right"));
    menu.addSeparator();
    QAction *out = menu.addAction(QStringLiteral("Take Out"));
    left->setEnabled(index > 0);
    right->setEnabled(index + 1 < parts.size());
    QAction *chosen = menu.exec(e->globalPos());
    if (chosen == left)
        m_field->change([&](ExportSubfolder &s) { s.move(part, index - 1); });
    else if (chosen == right)
        m_field->change([&](ExportSubfolder &s) { s.move(part, index + 1); });
    else if (chosen == out)
        m_field->change([&](ExportSubfolder &s) { s.remove(part); });
}

void SubfolderNameEditor::Piece::keyPressEvent(QKeyEvent *e)
{
    const std::vector<SubfolderPart> &parts = m_field->subfolder().parts();
    const size_t index = size_t(std::find(parts.begin(), parts.end(), part) - parts.begin());
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    if (e->key() == Qt::Key_Escape && m_field->holds(this)) {
        m_grip.reset();
        m_field->putBack();
    } else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
        const bool left = e->key() == Qt::Key_Left;
        if (left ? index == 0 : index + 1 >= parts.size())
            return;
        const size_t beside = left ? index - 1 : index + 1;
        if (ctrl)
            m_field->change([&](ExportSubfolder &s) { s.move(part, beside); });
        else
            m_field->piece(parts[beside])->setFocus(Qt::TabFocusReason);
    } else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
        m_field->change([&](ExportSubfolder &s) { s.remove(part); });
    } else {
        QWidget::keyPressEvent(e);
    }
}

// A part to add: a plus while it is not in the name, a tick and dim once it is.
class SubfolderNameEditor::AddButton : public QAbstractButton
{
public:
    AddButton(SubfolderPart part, QWidget *parent) : QAbstractButton(parent), part(part)
    {
        setText(subfolderPartTitle(part));
        setFont(theme::small());
        setFocusPolicy(Qt::TabFocus);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(QStringLiteral("Add %1 to the name").arg(subfolderPartTitle(part)));
    }
    const SubfolderPart part;
    QSize sizeHint() const override { return {9 + kMark + 4 + fontMetrics().horizontalAdvance(text()) + 10, kButtonHeight}; }

protected:
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool on = isEnabled();
        p.setPen(hasFocus() ? QPen(theme::accent(), 1.5) : QPen(Qt::NoPen));
        p.setBrush(!on ? QColor(0x30, 0x30, 0x30) : isDown() ? QColor(0x4a, 0x4a, 0x4a) : underMouse() ? QColor(0x44, 0x44, 0x44) : QColor(0x3a, 0x3a, 0x3a));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75), 5, 5);
        const QColor ink = on ? theme::primary() : theme::tertiary();
        const QPointF c(9 + kMark / 2.0, height() / 2.0);
        if (on)
            drawLines(p, ink, 1.4, {QLineF(c.x() - 3.4, c.y(), c.x() + 3.4, c.y()), QLineF(c.x(), c.y() - 3.4, c.x(), c.y() + 3.4)});
        else
            drawLines(p, ink, 1.4, {QLineF(c.x() - 3.4, c.y() + 0.4, c.x() - 1, c.y() + 2.8), QLineF(c.x() - 1, c.y() + 2.8, c.x() + 3.6, c.y() - 3)});
        p.setPen(ink);
        p.drawText(rect().adjusted(9 + kMark + 4, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
    }

private:
    static constexpr int kMark = 9;
};

// Every part there is, each keeping its place whether it is in the name or not.
class SubfolderNameEditor::AddButtons : public QWidget
{
public:
    explicit AddButtons(Field *field, QWidget *parent) : QWidget(parent)
    {
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        for (SubfolderPart part : subfolderParts()) {
            auto *button = new AddButton(part, this);
            connect(button, &QAbstractButton::clicked, field,
                    [field, part] { field->change([part](ExportSubfolder &s) { s.add(part); }); });
            m_buttons.push_back(button);
        }
    }
    void show(const ExportSubfolder &subfolder)
    {
        for (AddButton *button : m_buttons) {
            const bool isIn = subfolder.has(button->part);
            button->setEnabled(!isIn);
            button->setToolTip(isIn ? QStringLiteral("In the name") : QStringLiteral("Add to the name"));
        }
    }
    AddButton *button(SubfolderPart part) const
    {
        return *std::find_if(m_buttons.begin(), m_buttons.end(), [&](const AddButton *b) { return b->part == part; });
    }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return bottomOf(flow(sizes(), width)); }
    QSize sizeHint() const override
    {
        const int wide = width() > 100 ? width() : 400;
        return {wide, heightForWidth(wide)};
    }
    QSize minimumSizeHint() const override { return {100, kButtonHeight}; }

protected:
    void resizeEvent(QResizeEvent *) override
    {
        const std::vector<QRect> places = flow(sizes(), width());
        for (size_t i = 0; i < m_buttons.size(); ++i)
            m_buttons[i]->setGeometry(places[i]);
    }

private:
    std::vector<QSize> sizes() const
    {
        std::vector<QSize> sizes;
        for (const AddButton *button : m_buttons)
            sizes.push_back(button->sizeHint());
        return sizes;
    }
    std::vector<AddButton *> m_buttons;
};

SubfolderNameEditor::SubfolderNameEditor(QWidget *parent)
    : QWidget(parent)
{
    m_field = new Field(this);
    m_buttons = new AddButtons(m_field, this);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(9);
    layout->addWidget(m_field);
    layout->addWidget(m_buttons);
    connect(this, &SubfolderNameEditor::changed, m_buttons, [this](const ExportSubfolder &subfolder) { m_buttons->show(subfolder); });
}

void SubfolderNameEditor::setSubfolder(const ExportSubfolder &subfolder)
{
    m_field->set(subfolder);
    m_buttons->show(subfolder);
}

size_t SubfolderNameEditor::placeAt(const QPoint &point, const std::vector<QRect> &others)
{
    return size_t(std::count_if(others.begin(), others.end(), [&](const QRect &r) {
        const int top = r.y() - kGap / 2, bottom = r.y() + r.height() + kGap / 2;
        return point.y() > bottom || (point.y() >= top && point.x() > r.x() + r.width() / 2);
    }));
}

QStringList SubfolderNameEditor::shown() const
{
    QStringList titles;
    for (SubfolderPart part : m_field->shown())
        titles << subfolderPartTitle(part);
    return titles;
}

QWidget *SubfolderNameEditor::piece(SubfolderPart part) const { return m_field->piece(part); }
QAbstractButton *SubfolderNameEditor::button(SubfolderPart part) const { return m_buttons->button(part); }
