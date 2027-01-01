#include "ExportButton.h"

#include "Icons.h"
#include "Theme.h"

#include <QDesktopServices>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// How many Export would write, on the button's corner.
class Badge : public QWidget
{
public:
    explicit Badge(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("exportBadge"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        QFont f = font();
        f.setPixelSize(10);
        f.setWeight(QFont::DemiBold);
        setFont(f);
    }
    void setText(const QString &text)
    {
        m_text = text;
        resize(std::max(16, fontMetrics().horizontalAdvance(text) + 9), 16);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        // a rim of the toolbar's colour, off the button behind it
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x2a, 0x2a, 0x2a));
        p.drawRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
        p.setBrush(theme::accent());
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), height() / 2.0 - 1, height() / 2.0 - 1);
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, m_text);
    }

private:
    QString m_text;
};

} // namespace

// The panel under the button: the export under way, and how it ended if the
// panel is still open then. It closes at a click beside it.
class ExportPanel : public QFrame
{
public:
    ExportPanel(QWidget *parent, std::function<void()> stop) : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint)
    {
        setObjectName(QStringLiteral("exportPanel"));
        setAttribute(Qt::WA_DeleteOnClose);
        // the click on the button that closes it does not open it again
        setAttribute(Qt::WA_NoMouseReplay);
        setStyleSheet(QStringLiteral("#exportPanel { background: #2c2c2c; border: 1px solid #484848; }"));
        setFixedWidth(330);
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(16, 14, 16, 14);
        column->setSpacing(10);
        auto *head = new QHBoxLayout;
        m_title = new QLabel;
        QFont bold = theme::label();
        bold.setPixelSize(13);
        bold.setWeight(QFont::DemiBold);
        m_title->setFont(bold);
        m_title->setWordWrap(true);
        m_time = quiet();
        head->addWidget(m_title, 1);
        head->addWidget(m_time);
        column->addLayout(head);
        m_bar = new QProgressBar;
        m_bar->setRange(0, 1000);
        m_bar->setTextVisible(false);
        m_bar->setFixedHeight(5);
        column->addWidget(m_bar);
        m_failures = quiet();
        m_failures->setWordWrap(true);
        column->addWidget(m_failures);
        auto *foot = new QHBoxLayout;
        foot->setSpacing(8);
        m_name = quiet();
        m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *show = new QPushButton(QStringLiteral("Show in Explorer"));
        show->setToolTip(QStringLiteral("Open the folder they go in."));
        connect(show, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_folder)); });
        m_stop = new QPushButton(QStringLiteral("Stop"));
        connect(m_stop, &QPushButton::clicked, this, [this, stop = std::move(stop)] {
            m_stopping = true;
            m_stop->setEnabled(false);
            m_time->setText(QStringLiteral("Stopping…"));
            stop();
        });
        foot->addWidget(m_name, 1);
        foot->addWidget(show);
        foot->addWidget(m_stop);
        column->addLayout(foot);
    }

    void setState(const ExportButton::State &state)
    {
        const bool running = state.progress.has_value();
        if (!running)
            m_stopping = false;
        m_bar->setVisible(running);
        m_time->setVisible(running);
        m_stop->setVisible(running);
        m_failures->setVisible(!running && state.result && !state.result->failures.isEmpty());
        if (running) {
            const ExportProgress &e = *state.progress;
            m_folder = e.folder;
            m_title->setText(e.total == 1 ? QStringLiteral("Exporting")
                                          : QStringLiteral("Exporting %1 of %2").arg(std::min(e.done + 1, e.total)).arg(e.total));
            m_time->setText(m_stopping ? QStringLiteral("Stopping…") : e.timeLeft(state.part));
            m_bar->setValue(int(e.fraction(state.part) * 1000));
            m_name->setText(m_name->fontMetrics().elidedText(e.current, Qt::ElideMiddle, 118));
            m_name->setToolTip(e.current);
            m_stop->setEnabled(!m_stopping);
            m_stop->setToolTip(state.clips
                                   ? QStringLiteral("Stop now: the clip being written is not kept, those done are.")
                                   : QStringLiteral("Stop after the picture being written now; those done are kept."));
        } else if (state.result) {
            const QStringList &failed = state.result->failures;
            m_folder = state.result->folder;
            m_title->setText(state.result->title);
            m_failures->setText(failed.mid(0, 5).join(QLatin1Char('\n')) + (failed.size() > 5 ? QStringLiteral("\n…") : QString()));
            m_name->clear();
        }
        // adjustSize would take the height of the text at the width it likes
        layout()->activate();
        resize(width(), layout()->totalHeightForWidth(width()));
    }

private:
    QLabel *quiet()
    {
        auto *label = new QLabel;
        label->setFont(theme::small());
        label->setStyleSheet(QStringLiteral("color: %1;").arg(theme::secondary().name()));
        return label;
    }

    QLabel *m_title, *m_time, *m_name, *m_failures;
    QProgressBar *m_bar;
    QPushButton *m_stop;
    QString m_folder;
    bool m_stopping = false;
};

QString ExportButton::State::badge() const
{
    if (progress || !target || *target <= 0 || selected < 2)
        return {};
    return *target > 999 ? QStringLiteral("999+") : QString::number(*target);
}

ExportButton::ExportButton(QWidget *parent) : QToolButton(parent)
{
    setObjectName(QStringLiteral("exportButton"));
    setIcon(icons::icon(icons::Icon::Export));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
    connect(this, &QToolButton::clicked, this, [this] {
        if (m_state.progress)
            openPanel();
        else if (m_state.asks)
            openMenu();
        else
            emit exportRequested();
    });
}

void ExportButton::putBadgeOver(QWidget *bar)
{
    m_badge = new Badge(bar);
    m_badge->hide();
    // it moves with the button, whatever between them is laid out again
    for (QWidget *w = this; w; w = w->parentWidget()) {
        w->installEventFilter(this);
        if (w == bar)
            break;
    }
}

bool ExportButton::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show)
        placeBadge();
    return QToolButton::eventFilter(object, event);
}

void ExportButton::placeBadge()
{
    if (!m_badge)
        return;
    const QPoint corner = mapTo(m_badge->parentWidget(), QPoint(width(), 0));
    m_badge->move(corner - QPoint(m_badge->width() - 6, 6));
}

void ExportButton::setState(const State &state)
{
    if (state == m_state)
        return;
    const std::optional<ExportResult> before = m_state.result;
    m_state = state;
    setEnabled(state.progress || (state.target ? *state.target > 0 : state.ready));
    setToolTip(tip());
    setAccessibleName(state.progress ? QStringLiteral("Export Progress")
                      : state.target && !state.asks ? QStringLiteral("Export %1 Selected").arg(*state.target)
                                     : QStringLiteral("Export"));
    if (m_badge) {
        const QString number = state.badge();
        m_badge->setVisible(!number.isEmpty());
        if (!number.isEmpty()) {
            static_cast<Badge *>(m_badge)->setText(number);
            placeBadge();
            m_badge->raise();
        }
    }
    if (m_panel) {
        // open, it stays to say how it went; with nothing to say it goes
        if (!state.progress && !state.result)
            m_panel->close();
        else
            m_panel->setState(state);
    } else if (state.inGrid && state.result && state.result != before && !state.result->failures.isEmpty()) {
        // the editor says what could not be exported; the grid has no place for it
        openPanel();
    }
    update();
}

QWidget *ExportButton::panel() const
{
    return m_panel;
}

void ExportButton::openPanel()
{
    if (m_panel)
        return;
    m_panel = new ExportPanel(this, [this] { emit stopRequested(); });
    m_panel->setState(m_state);
    m_panel->move(below(m_panel->width()));
    m_panel->show();
}

QPoint ExportButton::below(int width) const
{
    QPoint at = mapToGlobal(QPoint(this->width() - width, height() + 8));
    if (const QScreen *s = screen()) {
        const QRect room = s->availableGeometry();
        at.setX(std::clamp(at.x(), room.left(), std::max(room.left(), room.right() - width)));
    }
    return at;
}

// Those selected, or only the one on screen, with the keys that do the same
// without it: they are shown, the File menu's items hold them.
void ExportButton::openMenu()
{
    if (m_menu)
        return;
    m_menu = new QMenu(this);
    m_menu->setAttribute(Qt::WA_DeleteOnClose);
    // the click on the button that closes it does not open it again
    m_menu->setAttribute(Qt::WA_NoMouseReplay);
    QAction *those = m_menu->addAction(QStringLiteral("Export %1 Selected…\tCtrl+Shift+E").arg(*m_state.target));
    QAction *only = m_menu->addAction(m_state.clips ? QStringLiteral("Export Only This Clip…\tCtrl+E")
                                                    : QStringLiteral("Export Only This Picture…\tCtrl+E"));
    // loading still, there is nothing to print of it yet
    only->setEnabled(m_state.ready);
    // the save dialog after the menu is gone
    connect(those, &QAction::triggered, this, &ExportButton::exportRequested, Qt::QueuedConnection);
    connect(only, &QAction::triggered, this, &ExportButton::exportThisRequested, Qt::QueuedConnection);
    m_menu->popup(below(m_menu->sizeHint().width()));
}

QString ExportButton::tip() const
{
    const State &s = m_state;
    if (s.progress)
        return s.progress->total == 1
                   ? QStringLiteral("Exporting %1. Click to see how far it is, or to stop it.").arg(s.progress->current)
                   : QStringLiteral("Exporting %1 of %2. Click to see how far it is, or to stop it.")
                         .arg(std::min(s.progress->done + 1, s.progress->total)).arg(s.progress->total);
    if (!s.target)
        return s.help;
    if (*s.target == 0)
        return s.rejects == 1 ? QStringLiteral("The %1 selected is rejected: U unflags it.").arg(s.noun())
                              : QStringLiteral("The %1s selected are all rejected: U unflags them.").arg(s.noun());
    QString text = *s.target == 1
                       ? QStringLiteral("Export the %1 selected into a folder").arg(s.noun())
                       : QStringLiteral("Export the %1 %2s selected into a folder, one after another, each with its own %3")
                             .arg(*s.target).arg(s.noun(), s.clips ? QStringLiteral("look") : QStringLiteral("settings"));
    text += QStringLiteral(", in the format beside this (Ctrl+Shift+E)");
    if (s.rejects > 0)
        text += QStringLiteral("; %1 rejected, left out").arg(s.rejects);
    if (s.asks)
        text += QStringLiteral(", or only the %1 on screen (Ctrl+E): a click asks which").arg(s.noun());
    text += QStringLiteral(". A %1 never opened gets the look on screen, metered for itself.").arg(s.noun());
    return text;
}

void ExportButton::paintEvent(QPaintEvent *)
{
    // a group of the toolbar with one button in it, as MainWindow's are
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(rect());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x35, 0x35, 0x35));
    p.drawRoundedRect(r, 10, 10);
    const bool hovered = isEnabled() && underMouse();
    if (isDown() || hovered) {
        p.setBrush(isDown() ? QColor(0x4c, 0x4c, 0x4c) : QColor(0x42, 0x42, 0x42));
        p.drawRoundedRect(r.adjusted(3, 3, -3, -3), 8, 8);
    }
    const QSize icon(20, 20);
    this->icon().paint(&p, QRect(QPoint((width() - icon.width()) / 2, (height() - icon.height()) / 2), icon),
                       Qt::AlignCenter, !isEnabled() ? QIcon::Disabled : hovered ? QIcon::Active : QIcon::Normal);
    if (!m_state.progress)
        return;
    // how far the export is: a line round the group, from the middle of its
    // top, clockwise
    const QRectF line = r.adjusted(1.25, 1.25, -1.25, -1.25);
    const double round = 8.75, d = 2 * round;
    QPainterPath path;
    path.moveTo(line.center().x(), line.top());
    path.lineTo(line.right() - round, line.top());
    path.arcTo(QRectF(line.right() - d, line.top(), d, d), 90, -90);
    path.lineTo(line.right(), line.bottom() - round);
    path.arcTo(QRectF(line.right() - d, line.bottom() - d, d, d), 0, -90);
    path.lineTo(line.left() + round, line.bottom());
    path.arcTo(QRectF(line.left(), line.bottom() - d, d, d), 270, -90);
    path.lineTo(line.left(), line.top() + round);
    path.arcTo(QRectF(line.left(), line.top(), d, d), 180, -90);
    path.closeSubpath();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 50), 2.5));
    p.drawPath(path);
    const double share = std::clamp(m_state.progress->fraction(m_state.part), 0.02, 1.0);
    QPen filled(theme::accent(), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(filled);
    p.drawPath(share >= 1 ? path : path.trimmed(0, share));
}
