#include "FolderGrid.h"
#include "PlaceList.h"

#include "AppSettings.h"
#include "Duplicates.h"
#include "Icons.h"
#include "Theme.h"
#include "Thumbnails.h"
#include "Widgets.h"

#include <QAbstractListModel>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <set>

namespace {

constexpr int kSpacing = 12;            // between cells, and round them
constexpr int kName = 22;               // the name's line under a picture
constexpr int kButton = 22;             // a cell's pick and reject buttons

// A cell's picture well: its width, three quarters of it high.
QRectF wellOf(const QRect &cell)
{
    const QRectF inner = QRectF(cell).adjusted(kSpacing / 2.0, kSpacing / 2.0, -kSpacing / 2.0, -kSpacing / 2.0);
    return QRectF(inner.left(), inner.top(), inner.width(), inner.width() * 0.75);
}

// The pick and reject buttons in a well's top right corner, shown while the
// pointer is over the cell.
QRectF buttonRect(const QRectF &well, ImageLibrary::Flag kind)
{
    const QRectF reject(well.right() - 8 - kButton, well.top() + 8, kButton, kButton);
    return kind == ImageLibrary::Flag::Reject ? reject : reject.translated(-kButton - 2, 0);
}

} // namespace

// The cells: the items the browser lists, in its order.
class GridModel : public QAbstractListModel
{
public:
    explicit GridModel(FolderBrowser &browser, QObject *parent = nullptr) : QAbstractListModel(parent), m_browser(browser)
    {
        reload();
    }

    void reload()
    {
        beginResetModel();
        m_rows = m_browser.shown();
        m_rowOf.clear();
        for (size_t i = 0; i < m_rows.size(); ++i)
            m_rowOf[m_rows[i].path] = int(i);
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= int(m_rows.size()))
            return {};
        if (role == Qt::DisplayRole)
            return m_rows[size_t(index.row())].name();
        if (role == Qt::UserRole)
            return m_rows[size_t(index.row())].path;
        return {};
    }
    QString path(int row) const { return row >= 0 && row < int(m_rows.size()) ? m_rows[size_t(row)].path : QString(); }
    int rowOf(const QString &path) const
    {
        const auto it = m_rowOf.find(path);
        return it == m_rowOf.end() ? -1 : it->second;
    }

private:
    FolderBrowser &m_browser;
    std::vector<FolderBrowser::Item> m_rows;
    std::map<QString, int> m_rowOf;
};

// One cell: the picture as large as the cell, its name under it, its flag in
// the corner; selected, an accent line round it, stronger on the one the keys
// move from. With the pointer over it, a pick and a reject button.
class GridDelegate : public QStyledItemDelegate
{
public:
    GridDelegate(FolderBrowser &browser, QObject *parent) : QStyledItemDelegate(parent), m_browser(browser) {}

    QSize cell;
    const QListView *view = nullptr;
    std::function<QPoint()> pointer;
    // a cell's picture is asked for once it is painted, until the grid closes
    // or the pictures kept change
    void forgetRequests() { m_requested.clear(); }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return cell; }

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        using Flag = ImageLibrary::Flag;
        const QString path = index.data(Qt::UserRole).toString();
        const bool selected = option.state & QStyle::State_Selected;
        const bool cursor = view && view->currentIndex() == index;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const auto flag = m_browser.flag(path);
        const bool own = m_browser.edited().count(path) > 0;
        const QRectF well = wellOf(option.rect);

        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        if (flag == Flag::Reject)
            p->setOpacity(0.4);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(255, 255, 255, selected ? 23 : 9));
        p->drawRoundedRect(well, 5, 5);
        const QImage image = m_browser.gridThumbnails().shown(path);
        if (image.isNull() && m_requested.insert(path).second)
            m_browser.requestGridThumbnail(path);
        if (!image.isNull()) {
            const QRectF room = well.adjusted(6, 6, -6, -6);
            const double scale = std::min(room.width() / image.width(), room.height() / image.height());
            const QSizeF size(image.width() * scale, image.height() * scale);
            p->drawImage(QRectF(room.center() - QPointF(size.width() / 2, size.height() / 2), size), image);
        }
        if (selected) {
            QColor line = theme::accent();
            line.setAlphaF(cursor ? 1.0 : 0.6);
            p->setPen(QPen(line, cursor ? 2.0 : 1.0));
            p->setBrush(Qt::NoBrush);
            const double inset = cursor ? 1.0 : 0.5;
            p->drawRoundedRect(well.adjusted(inset, inset, -inset, -inset), 5, 5);
        }

        // the name under it, the dot of settings of its own after it
        QFont font = theme::label();
        font.setPixelSize(11);
        p->setFont(font);
        const QFontMetricsF metrics(font);
        const QRectF line(well.left(), well.bottom() + 3, well.width(), kName - 4);
        const QString name = metrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle,
                                                std::max(0.0, line.width() - (own ? 10 : 0)));
        p->setPen(cursor ? theme::primary() : theme::secondary());
        p->drawText(line, Qt::AlignCenter, name);
        if (own) {
            const double x = line.center().x() + metrics.horizontalAdvance(name) / 2 + 6;
            p->setPen(Qt::NoPen);
            p->setBrush(theme::secondary());
            p->drawEllipse(QPointF(x, line.center().y()), 2, 2);
        }

        // the corner: the buttons while the pointer is over it, else the flag
        p->setOpacity(1);
        if (hovered) {
            const QPoint at = pointer ? pointer() : QPoint(-1, -1);
            for (Flag kind : {Flag::Pick, Flag::Reject}) {
                const QRectF r = buttonRect(well, kind);
                const bool on = flag == kind;
                p->setPen(Qt::NoPen);
                p->setBrush(QColor(30, 30, 30, r.contains(at) ? 230 : 190));
                p->drawRoundedRect(r, 5, 5);
                const QColor ink = on ? (kind == Flag::Pick ? theme::accent() : QColor(230, 80, 70))
                                      : QColor(220, 220, 220);
                icons::paint(*p, r.adjusted(3, 3, -3, -3),
                             kind == Flag::Reject ? icons::Icon::Reject : on ? icons::Icon::Picked : icons::Icon::Pick, ink);
            }
        } else if (flag) {
            const QRectF r = buttonRect(well, Flag::Reject);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(30, 30, 30, 170));
            p->drawRoundedRect(r, 5, 5);
            icons::paint(*p, r.adjusted(3, 3, -3, -3), *flag == Flag::Pick ? icons::Icon::Picked : icons::Icon::Reject,
                         *flag == Flag::Pick ? theme::accent() : QColor(230, 80, 70));
        }
        p->restore();
    }

private:
    FolderBrowser &m_browser;
    mutable std::set<QString> m_requested;
};

// The grid itself: P, X and U flag; Return and Space open; Esc closes; the
// cells' buttons flag their picture, or the selection it is in.
class GridList : public PlaceList
{
public:
    std::function<void(std::optional<ImageLibrary::Flag>)> flag;
    std::function<void(const QString &, std::optional<ImageLibrary::Flag>)> flagOne;
    std::function<void(const QString &)> open;
    std::function<void()> close;

    std::function<QString()> cursor;

    explicit GridList(QWidget *parent = nullptr) : PlaceList(parent)
    {
        setViewMode(QListView::IconMode);
        setMovement(QListView::Static);
        setResizeMode(QListView::Adjust);
        setFlow(QListView::LeftToRight);
        setWrapping(true);
        setUniformItemSizes(true);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFrameShape(QFrame::NoFrame);
        setContextMenuPolicy(Qt::CustomContextMenu);
        setSpacing(0);
        setViewportMargins(kSpacing / 2, kSpacing / 2, kSpacing / 2, kSpacing / 2);
        QPalette pal = palette();
        pal.setColor(QPalette::Base, theme::window());
        setPalette(pal);
        setMouseTracking(true);
        viewport()->setAttribute(Qt::WA_Hover);
    }

    QPoint pointer() const { return m_pointer; }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        const QString path = cursor();
        switch (event->key()) {
        case Qt::Key_P:
        case Qt::Key_X:
        case Qt::Key_U:
            if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
                break;
            if (flag)
                flag(event->key() == Qt::Key_P   ? std::optional(ImageLibrary::Flag::Pick)
                     : event->key() == Qt::Key_X ? std::optional(ImageLibrary::Flag::Reject)
                                                 : std::nullopt);
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            if (open && !path.isEmpty())
                open(path);
            return;
        case Qt::Key_Escape:
            if (close)
                close();
            return;
        default:
            break;
        }
        QListView::keyPressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        m_pointer = event->position().toPoint();
        viewport()->update();
        QListView::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_pointer = {-1, -1};
        viewport()->update();
        QListView::leaveEvent(event);
    }

    // a cell's button: its picture, or the selection it is in, flagged; the
    // selection as it is
    void mousePressEvent(QMouseEvent *event) override
    {
        const QPoint at = event->position().toPoint();
        const QModelIndex index = indexAt(at);
        if (index.isValid() && event->button() == Qt::LeftButton) {
            const QRectF well = wellOf(visualRect(index));
            for (ImageLibrary::Flag kind : {ImageLibrary::Flag::Pick, ImageLibrary::Flag::Reject})
                if (buttonRect(well, kind).contains(at)) {
                    const QString path = index.data(Qt::UserRole).toString();
                    if (flagOne)
                        flagOne(path, kind);
                    return;
                }
        }
        QListView::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        const QModelIndex index = indexAt(event->position().toPoint());
        if (index.isValid() && open) {
            open(index.data(Qt::UserRole).toString());
            return;
        }
        QListView::mouseDoubleClickEvent(event);
    }

private:
    QPoint m_pointer{-1, -1};
};

FolderGrid::FolderGrid(FolderBrowser &browser, QWidget *parent) : QWidget(parent), m_browser(browser)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(buildHead());
    auto *line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setStyleSheet(QStringLiteral("color: #333;"));
    column->addWidget(line);

    m_model = new GridModel(m_browser, this);
    m_delegate = new GridDelegate(m_browser, this);
    m_list = new GridList;
    m_list->setModel(m_model);
    m_list->setItemDelegate(m_delegate);
    m_delegate->view = m_list;
    m_delegate->pointer = [this] { return m_list->pointer(); };
    column->addWidget(m_list, 1);

    m_list->flag = [this](std::optional<ImageLibrary::Flag> f) { emit flagRequested(f); };
    m_list->flagOne = [this](const QString &path, std::optional<ImageLibrary::Flag> f) {
        // a button on a picture in the selection flags the selection; again, it unflags
        const std::optional<ImageLibrary::Flag> now = m_browser.flag(path) == f ? std::nullopt : f;
        if (m_browser.selection().count(path))
            emit flagRequested(now);
        else
            emit flagPathRequested(path, now);
    };
    m_list->open = [this](const QString &path) { emit openRequested(path); };
    m_list->close = [this] { emit closeRequested(); };
    m_list->cursor = [this] { return cursor(); };
    m_list->fromLeftOut = [this](int offset) -> std::optional<QModelIndex> {
        const auto to = m_leftOut.isEmpty() ? std::nullopt : m_browser.place(m_leftOut, offset);
        if (!to)
            return std::nullopt;
        return m_model->index(std::clamp(*to, 0, m_model->rowCount() - 1));
    };

    connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { selectionMoved(); });
    connect(m_list, &QListView::customContextMenuRequested, this, &FolderGrid::contextMenu);
    connect(&m_browser, &FolderBrowser::listChanged, this, &FolderGrid::listChanged);
    connect(&m_browser, &FolderBrowser::rowsChanged, m_list->viewport(), qOverload<>(&QWidget::update));
    connect(&m_browser, &FolderBrowser::selectionChanged, this, &FolderGrid::showSelection);
    connect(&m_browser, &FolderBrowser::stateChanged, this, &FolderGrid::stateChanged);
    connect(&m_browser.gridThumbnails(), &ThumbnailStore::imageChanged, this, [this](const QString &path) {
        if (const int row = m_model->rowOf(path); row >= 0)
            m_list->update(m_model->index(row));
    });
    connect(&m_browser.gridThumbnails(), &ThumbnailStore::trimmed, this, [this] {
        m_delegate->forgetRequests();
        m_list->viewport()->update();
    });
    setCellSize(appSettings().value(sizeKey, 220).toInt());
    listChanged();
}

QWidget *FolderGrid::buildHead()
{
    auto *head = new QWidget;
    auto *row = new QHBoxLayout(head);
    row->setContentsMargins(16, 10, 16, 10);
    row->setSpacing(14);
    auto *folderIcon = new QLabel;
    folderIcon->setPixmap(icons::icon(icons::Icon::Folder).pixmap(QSize(16, 16), 2.0));
    row->addWidget(folderIcon);
    m_folderName = new QLabel;
    QFont bold = theme::label();
    bold.setWeight(QFont::DemiBold);
    if (bold.pixelSize() > 0)
        bold.setPixelSize(qRound(bold.pixelSize() * 1.15));
    m_folderName->setFont(bold);
    row->addWidget(m_folderName);
    m_summary = new QLabel;
    m_summary->setFont(theme::label());
    QPalette secondary = m_summary->palette();
    secondary.setColor(QPalette::WindowText, theme::secondary());
    m_summary->setPalette(secondary);
    row->addWidget(m_summary);
    m_deleteRejected = new QPushButton(icons::icon(icons::Icon::Bin), QStringLiteral("Delete Rejected…"));
    m_deleteRejected->setObjectName(QStringLiteral("deleteRejected"));
    // always laid out, seen only with rejects: the grid stays where it is at
    // the first X
    QSizePolicy kept = m_deleteRejected->sizePolicy();
    kept.setRetainSizeWhenHidden(true);
    m_deleteRejected->setSizePolicy(kept);
    connect(m_deleteRejected, &QPushButton::clicked, this, [this] {
        emit deleteRejectedRequested();
        // the keys go on flagging
        m_list->setFocus();
    });
    row->addWidget(m_deleteRejected);
    row->addStretch(1);
    m_filter = new Segmented({QStringLiteral("All"), QStringLiteral("Picks"), QStringLiteral("No Rejects")});
    m_filter->setHelp(QStringLiteral("All the %1s, only the picks, or all but the rejects.").arg(m_browser.noun()));
    m_filter->setFixedWidth(240);
    connect(m_filter, &Segmented::chosen, this, [this](int i) {
        m_browser.setFilter(i == 1 ? FolderBrowser::Filter::Picks
                            : i == 2 ? FolderBrowser::Filter::WithoutRejects
                                     : FolderBrowser::Filter::All);
    });
    row->addWidget(m_filter);
    m_size = new QSlider(Qt::Horizontal);
    m_size->setRange(140, 380);
    m_size->setFixedWidth(130);
    m_size->setToolTip(QStringLiteral("The size of the %1s in the grid.").arg(m_browser.noun()));
    connect(m_size, &QSlider::valueChanged, this, [this](int value) {
        appSettings().setValue(sizeKey, value);
        layoutCells();
    });
    row->addWidget(m_size);
    auto *done = new QPushButton(QStringLiteral("Done"));
    done->setToolTip(QStringLiteral("Back to the editor (Esc), as it was. Return or a double click opens the %1 chosen "
                                    "in it.").arg(m_browser.noun()));
    connect(done, &QPushButton::clicked, this, [this] { emit closeRequested(); });
    row->addWidget(done);
    return head;
}

QListView *FolderGrid::list() const
{
    return m_list;
}

QString FolderGrid::cursor() const
{
    const QModelIndex index = m_list->currentIndex();
    return index.isValid() ? index.data(Qt::UserRole).toString() : m_leftOut;
}

void FolderGrid::setCellSize(int points)
{
    m_size->setValue(std::clamp(points, m_size->minimum(), m_size->maximum()));
    layoutCells();
}

void FolderGrid::listChanged()
{
    const QString was = cursor();
    std::vector<QString> before;
    for (int row = 0; row < m_model->rowCount(); ++row)
        before.push_back(m_model->path(row));
    const int scrolled = m_list->verticalScrollBar()->value();
    m_model->reload();
    m_delegate->forgetRequests();
    stateChanged();
    showSelection();
    stayInPlace(was, before);
    if (!m_leftOut.isEmpty()) {
        m_list->doItemsLayout();
        m_list->verticalScrollBar()->setValue(scrolled);
    }
}

void FolderGrid::stayInPlace(const QString &was, const std::vector<QString> &before)
{
    m_leftOut.clear();
    if (was.isEmpty() || !isVisible())
        return;
    QString now = m_model->rowOf(was) >= 0 ? was : QString();
    const auto &items = m_browser.items();
    if (now.isEmpty()) {
        if (std::any_of(items.begin(), items.end(), [&](const FolderBrowser::Item &i) { return i.path == was; })) {
            m_leftOut = was;
            return;
        }
        const auto listed = [this](const QString &path) { return m_model->rowOf(path) >= 0; };
        const auto at = std::find(before.begin(), before.end(), was);
        if (const auto next = std::find_if(at, before.end(), listed); next != before.end())
            now = *next;
        else if (const auto last = std::find_if(std::make_reverse_iterator(at), before.rend(), listed);
                 last != before.rend())
            now = *last;
        else if (listed(m_browser.current()))
            now = m_browser.current();
        else
            now = m_model->path(0);
        if (now.isEmpty())
            return;
        if (!m_browser.selection().count(now))
            m_browser.setSelection({now});
    }
    const QModelIndex index = m_model->index(m_model->rowOf(now));
    m_list->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    m_list->scrollTo(index);
}

void FolderGrid::stateChanged()
{
    m_folderName->setText(QFileInfo(m_browser.folder()).fileName());
    m_summary->setText(m_browser.summary());
    const int rejects = m_browser.deleting() > 0 ? 0 : m_browser.rejects();
    const QString noun = m_browser.noun();
    m_deleteRejected->setVisible(rejects > 0);
    m_deleteRejected->setToolTip(QStringLiteral("Move the %1 of this folder to the Recycle Bin. It asks first.")
                                     .arg(rejects == 1 ? QStringLiteral("rejected ") + noun
                                                       : QStringLiteral("%1 rejected %2s").arg(rejects).arg(noun)));
    m_filter->setCurrent(m_browser.filter() == FolderBrowser::Filter::Picks            ? 1
                         : m_browser.filter() == FolderBrowser::Filter::WithoutRejects ? 2
                                                                                       : 0);
}

// As many columns as the slider's size allows, widened to fill the window.
void FolderGrid::layoutCells()
{
    const int room = std::max(1, m_list->viewport()->width());
    const int count = std::max(1, room / (m_size->value() + kSpacing));
    const int width = std::max(80, room / count - kSpacing);
    m_cellWidth = width;
    m_delegate->cell = QSize(width + kSpacing, int(width * 0.75) + kName + kSpacing);
    m_list->setGridSize(m_delegate->cell);
    m_list->doItemsLayout();
}

void FolderGrid::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    layoutCells();
}

void FolderGrid::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // the picture on screen, the keys moving from it
    m_leftOut.clear();
    const QString start = !m_browser.current().isEmpty() ? m_browser.current()
                          : !m_browser.shown().empty()   ? m_browser.shown().front().path
                                                         : QString();
    if (const int row = m_model->rowOf(start); row >= 0) {
        if (!m_browser.selection().count(start))
            m_browser.setSelection({start});
        showSelection();
        m_list->selectionModel()->setCurrentIndex(m_model->index(row), QItemSelectionModel::NoUpdate);
        m_list->scrollTo(m_model->index(row), QAbstractItemView::PositionAtCenter);
    }
    layoutCells();
    m_list->setFocus();
}

void FolderGrid::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_browser.closeGrid();
    m_delegate->forgetRequests();
}

void FolderGrid::showSelection()
{
    m_syncing = true;
    QItemSelection selection;
    for (const QString &path : m_browser.selection())
        if (const int row = m_model->rowOf(path); row >= 0)
            selection.select(m_model->index(row), m_model->index(row));
    m_list->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    m_syncing = false;
    m_list->viewport()->update();
}

void FolderGrid::selectionMoved()
{
    if (m_syncing)
        return;
    std::set<QString> chosen;
    for (const QModelIndex &index : m_list->selectionModel()->selectedIndexes())
        chosen.insert(index.data(Qt::UserRole).toString());
    m_syncing = true;
    m_browser.setSelection(std::move(chosen));
    m_syncing = false;
}

std::vector<QString> FolderGrid::targets(const QString &path) const
{
    if (!m_browser.selection().count(path))
        return {path};
    std::vector<QString> out;
    for (const FolderBrowser::Item &item : m_browser.items())
        if (m_browser.selection().count(item.path))
            out.push_back(item.path);
    return out;
}

void FolderGrid::contextMenu(const QPoint &at)
{
    const QModelIndex index = m_list->indexAt(at);
    if (!index.isValid())
        return;
    const QString path = index.data(Qt::UserRole).toString();
    if (!m_browser.selection().count(path)) {
        m_browser.setSelection({path});
        showSelection();
    }
    QMenu menu(this);
    menu.addAction(QStringLiteral("Open in Editor"), this, [this, path] { emit openRequested(path); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Pick"), this, [this] { emit flagRequested(ImageLibrary::Flag::Pick); });
    menu.addAction(QStringLiteral("Reject"), this, [this] { emit flagRequested(ImageLibrary::Flag::Reject); });
    menu.addAction(QStringLiteral("Unflag"), this, [this] { emit flagRequested(std::nullopt); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Duplicate"), this, [this, path] { emit duplicateRequested(targets(path)); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Show in Explorer"), this, [path] {
        const QString file = duplicates::file(path);
#if defined(Q_OS_WIN)
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(file)});
#elif defined(Q_OS_MACOS)
        QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), file});
#else
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
#endif
    });
    menu.exec(m_list->viewport()->mapToGlobal(at));
}
