#include "FolderBrowser.h"

#include "AppSettings.h"
#include "Duplicates.h"
#include "MotionDocument.h"
#include "RawUnpack.h"
#include "Thumbnails.h"

#include <QCollator>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>
#include <atomic>
#include <limits>
#include <thread>
#include <tuple>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// words of ours that windows.h makes macros of
#undef near
#undef far
#elif defined(Q_OS_MACOS)
#include <sys/stat.h>
#endif

namespace {

// The RAW files the decoders read, which the film is made from: what a folder
// lists (FolderBrowser.listing). A JPEG or TIFF beside them, often an export
// or a Photoshop edit of one, is left out; the Open dialog still offers it on
// its own.
const QStringList &pictureSuffixes()
{
    static const QStringList suffixes{
        "3fr", "ari", "arw", "bay", "cap", "cr2", "cr3", "crw", "dcr", "dcs", "dng", "drf", "eip", "erf", "fff",
        "iiq", "k25", "kdc", "mdc", "mef", "mos", "mrw", "nef", "nrw", "orf", "ori", "pef", "ptx", "raf", "raw",
        "rw2", "rwl", "rwz", "sr2", "srf", "srw", "x3f"};
    return suffixes;
}

// Every sidebar alive, for the order they share (main thread only).
std::vector<FolderBrowser *> &browsers()
{
    static std::vector<FolderBrowser *> all;
    return all;
}

QCollator byName()
{
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

} // namespace

QString FolderBrowser::Item::name() const
{
    return duplicates::name(path);
}

FolderBrowser::FolderBrowser(Kind kind, const AppData &data, QObject *parent)
    : QObject(parent), m_kind(kind), m_order(foldersByDateShot() ? Order::DateShot : Order::Name),
      m_thumbnails(std::make_unique<ThumbnailStore>(kind, data)), m_data(data)
{
    browsers().push_back(this);
}

FolderBrowser::~FolderBrowser()
{
    auto &all = browsers();
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
}

void FolderBrowser::setOrder(Order order)
{
    setFoldersByDateShot(order == Order::DateShot);
    for (FolderBrowser *browser : browsers())
        browser->applyOrder(order);
}

void FolderBrowser::applyOrder(Order order)
{
    if (order == m_order)
        return;
    m_order = order;
    m_items = ordered(std::move(m_items));
    emit listChanged();
    emit orderChanged();
}

std::vector<FolderBrowser::Item> FolderBrowser::ordered(std::vector<Item> items)
{
    QCollator collator = byName();
    if (m_order == Order::Name) {
        std::stable_sort(items.begin(), items.end(),
                         [&](const Item &a, const Item &b) { return collator.compare(a.name(), b.name()) < 0; });
        return items;
    }
    std::vector<QString> unread;
    for (const Item &item : items)
        if (!m_shotDates.count(item.path))
            unread.push_back(item.path);
    if (!unread.empty())
        for (const auto &[path, when] : shotDates(unread, m_kind))
            m_shotDates[path] = when;
    const auto when = [this](const Item &item) {
        const auto it = m_shotDates.find(item.path);
        return it == m_shotDates.end() ? std::numeric_limits<qint64>::max() : it->second;
    };
    std::stable_sort(items.begin(), items.end(), [&](const Item &a, const Item &b) {
        const qint64 first = when(a), second = when(b);
        if (first != second)
            return first < second;
        return collator.compare(a.name(), b.name()) < 0;
    });
    return items;
}

std::map<QString, qint64> FolderBrowser::shotDates(const std::vector<QString> &paths, Kind kind)
{
    std::vector<qint64> found(paths.size(), 0);
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t i = next++; i < paths.size(); i = next++) {
            // a duplicate was shot when its file was
            const QString path = duplicates::file(paths[i]);
            qint64 when = 0;
            if (kind == Kind::Pictures)
                when = captureTimeWithLibRaw(path.toStdString());
            else if (const std::optional<qint64> made = movieDate(path))
                when = *made;
            if (when <= 0) {
                const QFileInfo info(path);
                const QDateTime born = info.birthTime();
                when = (born.isValid() ? born : info.lastModified()).toSecsSinceEpoch();
            }
            found[i] = when;
        }
    };
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
    std::vector<std::thread> pool;
    for (int t = 1; t < threads && size_t(t) < paths.size(); ++t)
        pool.emplace_back(work);
    work();
    for (std::thread &th : pool)
        th.join();
    std::map<QString, qint64> dates;
    for (size_t i = 0; i < paths.size(); ++i)
        dates[paths[i]] = found[i];
    return dates;
}

bool FolderBrowser::isInCloudOnly(const QString &path)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(path);
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<const wchar_t *>(native.utf16()));
    // FILE_ATTRIBUTE_RECALL_ON_OPEN and _ON_DATA_ACCESS, which older headers lack
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_OFFLINE | 0x00040000 | 0x00400000));
#elif defined(Q_OS_MACOS)
    struct stat info;
    return lstat(QFile::encodeName(path).constData(), &info) == 0 && (info.st_flags & SF_DATALESS);
#else
    Q_UNUSED(path);
    return false;
#endif
}

std::pair<QDate, QDate> FolderBrowser::shotDays(const std::vector<QString> &files, Kind kind)
{
    std::vector<QString> here;
    std::optional<qint64> first, last;
    const auto count = [&](qint64 when) {
        first = std::min(first.value_or(when), when);
        last = std::max(last.value_or(when), when);
    };
    for (const QString &file : files) {
        if (!isInCloudOnly(file)) {
            here.push_back(file);
            continue;
        }
        // copied, a file on Windows is made anew but keeps when it was written
        const QFileInfo info(file);
        const qint64 written = info.lastModified().toSecsSinceEpoch();
        const qint64 made = info.birthTime().isValid() ? info.birthTime().toSecsSinceEpoch() : written;
        count(std::min(made, written));
    }
    for (const auto &[path, when] : shotDates(here, kind))
        count(when);
    // LibRaw reads the camera's clock as this PC's time, so its day is the
    // camera's own
    if (!first)
        return {};
    return {QDateTime::fromSecsSinceEpoch(*first).date(), QDateTime::fromSecsSinceEpoch(*last).date()};
}

ExportCamera FolderBrowser::pictureCamera(const QString &path)
{
    const auto [make, model] = cameraWithLibRaw(path.toStdString());
    return ExportCamera::named(QString::fromStdString(make), QString::fromStdString(model));
}

ExportStart FolderBrowser::startExport(const QString &source, const QString &item, const std::optional<One> &one)
{
    const QString base = exportStartFolder(source);
    SubfolderNaming naming = SubfolderNaming::current(source);
    if (one)
        naming.film = one->film;
    std::vector<QString> files;
    const bool needsShot = naming.subfolder.readsShot() && !source.isEmpty();
    if (needsShot) {
        const std::vector<Item> listed = source == m_folder && !m_items.empty() ? m_items : listing(source, m_kind);
        for (const Item &i : listed)
            if (duplicates::file(i.path) == i.path)
                files.push_back(i.path);
        if (files.empty() && !item.isEmpty())
            files.push_back(duplicates::file(item));
    }
    const bool readsShot = needsShot && (!m_daysShot || m_daysShot->first != files);
    const bool readsCamera = one && one->camera && naming.subfolder.namesCamera();
    if (readsShot || readsCamera) {
        std::pair<QDate, QDate> days;
        QEventLoop loop;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        std::thread reader([&] {
            if (readsShot)
                days = shotDays(files, m_kind);
            if (readsCamera)
                naming.camera = one->camera();
            QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
        });
        loop.exec(QEventLoop::ExcludeUserInputEvents);
        reader.join();
        QGuiApplication::restoreOverrideCursor();
        if (readsShot)
            m_daysShot.emplace(files, days);
    }
    if (needsShot)
        std::tie(naming.shot, naming.last) = m_daysShot->second;
    return !one && !naming.subfolder.kinds().isEmpty() ? ExportStart::sorting(naming, base) : ExportStart(naming, base);
}

std::optional<qint64> FolderBrowser::movieDate(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const qint64 size = file.size();
    const auto be = [](const QByteArray &d, int at, int count) {
        quint64 v = 0;
        for (int i = 0; i < count; ++i)
            v = v << 8 | quint8(d[at + i]);
        return v;
    };
    struct Box {
        qint64 length, header;
        QByteArray type, data;
    };
    // the box at `offset`, its first `count` bytes read
    const auto box = [&](qint64 offset, int count) -> std::optional<Box> {
        if (!file.seek(offset))
            return std::nullopt;
        const QByteArray d = file.read(count);
        if (d.size() < 8)
            return std::nullopt;
        qint64 length = qint64(be(d, 0, 4)), header = 8;
        if (length == 1) {
            if (d.size() < 16)
                return std::nullopt;
            length = qint64(be(d, 8, 8));
            header = 16;
        } else if (length == 0) {
            length = size - offset;
        }
        if (length < header)
            return std::nullopt;
        return Box{length, header, d.mid(4, 4), d};
    };
    for (qint64 at = 0; at + 8 <= size;) {
        const std::optional<Box> top = box(at, 16);
        if (!top)
            return std::nullopt;
        if (top->type == "moov") {
            for (qint64 child = at + top->header; child + 8 <= at + top->length;) {
                const std::optional<Box> inner = box(child, 28);
                if (!inner)
                    return std::nullopt;
                if (inner->type == "mvhd" && inner->data.size() >= 28) {
                    const int body = int(inner->header);
                    const quint64 created = quint8(inner->data[body]) == 1 ? be(inner->data, body + 4, 8)
                                                                           : be(inner->data, body + 4, 4);
                    // seconds since 1904
                    return created > 0 ? std::optional(qint64(created) - 2'082'844'800) : std::nullopt;
                }
                child += inner->length;
            }
            return std::nullopt;
        }
        at += top->length;
    }
    return std::nullopt;
}

bool FolderBrowser::isPicture(const QString &path)
{
    return pictureSuffixes().contains(QFileInfo(path).suffix().toLower());
}

void FolderBrowser::setSelection(std::set<QString> selection)
{
    if (selection == m_selection)
        return;
    m_selection = std::move(selection);
    emit selectionChanged();
    emit stateChanged();
}

std::optional<FolderBrowser::Flag> FolderBrowser::flag(const QString &path) const
{
    const auto it = m_flags.find(path);
    return it == m_flags.end() ? std::nullopt : std::optional(it->second);
}

void FolderBrowser::setFilter(Filter filter)
{
    if (filter == m_filter)
        return;
    m_filter = filter;
    emit listChanged();
}

void FolderBrowser::setCurrent(const QString &path)
{
    if (path == m_current)
        return;
    m_current = path;
    emit selectionChanged();
}

void FolderBrowser::setHasCopiedSettings(bool copied)
{
    if (copied == m_hasCopied)
        return;
    m_hasCopied = copied;
    emit stateChanged();
}

void FolderBrowser::setBatch(std::optional<Batch> batch)
{
    if (batch == m_batch)
        return;
    if (batch && !m_batch)
        m_result.reset();
    m_batch = std::move(batch);
    m_awake.set(m_batch.has_value());
    emit stateChanged();
}

void FolderBrowser::advanceBatch(int done, const QString &current)
{
    if (!m_batch)
        return;
    Batch next = *m_batch;
    next.done = done;
    next.current = current;
    setBatch(next);
}

void FolderBrowser::setResult(std::optional<ExportResult> result)
{
    if (result == m_result)
        return;
    m_result = std::move(result);
    emit stateChanged();
}

void FolderBrowser::setDeleting(int files)
{
    if (files == m_deleting)
        return;
    m_deleting = files;
    emit stateChanged();
}

int FolderBrowser::rejects() const
{
    return int(std::count_if(m_flags.begin(), m_flags.end(), [](const auto &f) { return f.second == Flag::Reject; }));
}

QString FolderBrowser::summary() const
{
    if (m_deleting > 0)
        return QStringLiteral("Moving %1 to the Recycle Bin…").arg(m_deleting);
    const int all = int(m_items.size()), listed = int(shown().size()), rejected = rejects();
    const int picked = int(m_flags.size()) - rejected;
    QStringList parts{listed == all ? QStringLiteral("%1 %2%3").arg(all).arg(noun(), all == 1 ? "" : "s")
                                    : QStringLiteral("%1 of %2").arg(listed).arg(all)};
    if (picked > 0)
        parts << QStringLiteral("%1 picked").arg(picked);
    if (rejected > 0)
        parts << QStringLiteral("%1 rejected").arg(rejected);
    return parts.join(QStringLiteral(" · "));
}

RejectedPlan FolderBrowser::rejectedPlan() const
{
    std::vector<QString> paths;
    paths.reserve(m_items.size());
    for (const Item &item : m_items)
        paths.push_back(item.path);
    return RejectedPlan(paths, m_flags);
}

std::optional<QString> FolderBrowser::survivor(const QString &path, const std::set<QString> &gone) const
{
    const auto at = std::find_if(m_items.begin(), m_items.end(), [&](const Item &i) { return i.path == path; });
    const size_t from = at == m_items.end() ? 0 : size_t(at - m_items.begin());
    std::vector<QString> order;
    for (size_t i = from; i < m_items.size(); ++i)
        order.push_back(m_items[i].path);
    for (size_t i = from; i-- > 0;)
        order.push_back(m_items[i].path);
    std::erase_if(order, [&](const QString &p) { return gone.count(p) > 0; });
    std::set<QString> listed;
    for (const Item &item : shown())
        listed.insert(item.path);
    const auto near = std::find_if(order.begin(), order.end(), [&](const QString &p) { return listed.count(p) > 0; });
    if (near != order.end())
        return *near;
    return order.empty() ? std::nullopt : std::optional(order.front());
}

bool FolderBrowser::savesSidecars() const
{
    return library && library->savesSidecars();
}

void FolderBrowser::setSavesSidecars(bool on)
{
    if (!library || on == library->savesSidecars())
        return;
    library->setSavesSidecars(on);
    emit stateChanged();
}

void FolderBrowser::setPrintGate(std::shared_ptr<PrintGate> gate)
{
    m_printGate = std::move(gate);
    m_thumbnails->setPrintGate(m_printGate);
    if (m_gridThumbnails)
        m_gridThumbnails->setPrintGate(m_printGate);
}

ThumbnailStore &FolderBrowser::gridThumbnails()
{
    if (!m_gridThumbnails) {
        m_gridThumbnails = std::make_unique<ThumbnailStore>(m_kind, m_data, gridSide);
        m_gridThumbnails->limit = 200;
        m_gridThumbnails->setPrintGate(m_printGate);
    }
    return *m_gridThumbnails;
}

void FolderBrowser::requestGridThumbnail(const QString &path)
{
    const QImage interim = m_thumbnails->image(path);
    if (m_kind == Kind::Pictures)
        gridThumbnails().request(path, ownEdits(path), interim);
    else
        gridThumbnails().requestClip(path, ownGrade(path), interim);
}

void FolderBrowser::closeGrid()
{
    if (m_gridThumbnails)
        m_gridThumbnails->forgetAll();
}

void FolderBrowser::requestThumbnail(const QString &path)
{
    if (m_kind == Kind::Pictures)
        m_thumbnails->request(path, ownEdits(path));
    else
        m_thumbnails->requestClip(path, ownGrade(path));
}

std::vector<FolderBrowser::Item> FolderBrowser::shown() const
{
    if (m_filter == Filter::All)
        return m_items;
    std::vector<Item> out;
    for (const Item &item : m_items)
        if (lists(item.path))
            out.push_back(item);
    return out;
}

bool FolderBrowser::lists(const QString &path) const
{
    switch (m_filter) {
    case Filter::Picks:          return flag(path) == Flag::Pick;
    case Filter::WithoutRejects: return flag(path) != Flag::Reject;
    default:                     return true;
    }
}

std::vector<QString> FolderBrowser::selectedForBatch() const
{
    std::vector<QString> out;
    for (const Item &item : m_items)
        if (m_selection.count(item.path) && flag(item.path) != Flag::Reject)
            out.push_back(item.path);
    return out;
}

int FolderBrowser::selectedRejects() const
{
    return int(std::count_if(m_selection.begin(), m_selection.end(),
                             [this](const QString &p) { return flag(p) == Flag::Reject; }));
}

std::optional<int> FolderBrowser::exportTarget(bool inGrid) const
{
    if (m_selection.size() > 1 || (inGrid && m_selection.size() == 1 && *m_selection.begin() != m_current))
        return int(selectedForBatch().size());
    return std::nullopt;
}

bool FolderBrowser::exportAsks(bool inGrid) const
{
    if (inGrid || m_selection.size() < 2)
        return false;
    const std::vector<QString> meant = selectedForBatch();
    return !meant.empty() && meant != std::vector<QString>{m_current};
}

std::optional<QString> FolderBrowser::neighbour(const QString &path, int offset) const
{
    const std::vector<Item> list = shown();
    const auto j = place(path, offset);
    if (!j)
        return list.empty() ? std::nullopt : std::optional(list.front().path);
    return *j >= 0 && *j < int(list.size()) ? std::optional(list[size_t(*j)].path) : std::nullopt;
}

std::optional<int> FolderBrowser::place(const QString &path, int offset) const
{
    const auto it = std::find_if(m_items.begin(), m_items.end(), [&](const Item &i) { return i.path == path; });
    if (it == m_items.end())
        return std::nullopt;
    const int at = int(std::count_if(m_items.begin(), it, [this](const Item &i) { return lists(i.path); }));
    return !lists(path) && offset == 1 ? at : at + offset;
}

void FolderBrowser::show(const QString &folder, std::vector<Item> items,
                         const std::map<QString, ImageLibrary::Record> &records)
{
    if (folder != m_folder)
        m_shotDates.clear();
    m_folder = folder;
    // the files, and their duplicates the records keep and have not deleted
    std::map<QString, qint64> sizes;
    for (const Item &item : items)
        sizes[item.path] = item.size;
    for (const auto &[path, record] : records)
        if (duplicates::isDuplicate(path) && !record.removed)
            if (const auto file = sizes.find(duplicates::file(path)); file != sizes.end())
                items.push_back(Item{path, file->second});
    m_items = ordered(std::move(items));
    m_flags.clear();
    m_edited.clear();
    for (const auto &[path, record] : records) {
        if (record.removed)
            continue;
        if (record.flag)
            m_flags[path] = *record.flag;
        // a picture's settings of its own, a clip's look
        if (m_kind == Kind::Pictures ? record.edits.has_value() : record.look.has_value())
            m_edited.insert(path);
    }
    std::set<QString> kept;
    for (const QString &path : m_selection)
        if (std::any_of(m_items.begin(), m_items.end(), [&](const Item &i) { return i.path == path; }))
            kept.insert(path);
    m_selection = std::move(kept);
    m_thumbnails->forgetAll();
    closeGrid();
    emit listChanged();
    emit selectionChanged();
    emit stateChanged();
}

void FolderBrowser::setFlag(std::optional<Flag> flag, const QString &path)
{
    if (this->flag(path) == flag)
        return;
    if (flag)
        m_flags[path] = *flag;
    else
        m_flags.erase(path);
    // a filter may now leave it out, or take it in
    if (m_filter == Filter::All)
        emit rowsChanged();
    else
        emit listChanged();
    emit stateChanged();
}

void FolderBrowser::markEdited(const QString &path)
{
    if (m_edited.insert(path).second)
        emit rowsChanged();
}

void FolderBrowser::addDuplicate(const QString &item, std::optional<Flag> flag, bool edited)
{
    const auto file = std::find_if(m_items.begin(), m_items.end(),
                                   [&](const Item &i) { return i.path == duplicates::file(item); });
    if (file == m_items.end()
        || std::any_of(m_items.begin(), m_items.end(), [&](const Item &i) { return i.path == item; }))
        return;
    std::vector<Item> items = m_items;
    items.push_back(Item{item, file->size});
    if (flag)
        m_flags[item] = *flag;
    if (edited)
        m_edited.insert(item);
    m_items = ordered(std::move(items));
    emit listChanged();
    emit stateChanged();
}

void FolderBrowser::remove(const std::set<QString> &items)
{
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(), [&](const Item &i) { return items.count(i.path); }),
                  m_items.end());
    for (const QString &item : items) {
        m_selection.erase(item);
        m_flags.erase(item);
        m_edited.erase(item);
    }
    // never nothing selected with a picture on screen
    if (m_selection.empty()
        && std::any_of(m_items.begin(), m_items.end(), [&](const Item &i) { return i.path == m_current; }))
        m_selection = {m_current};
    emit listChanged();
    emit selectionChanged();
    emit stateChanged();
}

QString FolderBrowser::canonical(const QString &item)
{
    // a duplicate keeps its number on its file's spelling; a path that is on
    // disk as it is spelled is no duplicate
    if (duplicates::isDuplicate(item) && !QFileInfo::exists(item))
        return duplicates::of(canonical(duplicates::file(item)), duplicates::number(item));
    const QString &path = item;
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}

std::vector<FolderBrowser::Item> FolderBrowser::listing(const QString &folder, Kind kind)
{
    const QDir dir(canonical(folder));
    std::vector<Item> items;
    // the folder spelled once, its files' names as the listing spells them
    const QString base = dir.absolutePath();
    for (const QFileInfo &info : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::NoSort)) {
        const QString path = base + QLatin1Char('/') + info.fileName();
        if (kind == Kind::Pictures ? isPicture(path) : isMovie(path))
            items.push_back(Item{path, info.size()});
    }
    QCollator collator = byName();
    std::sort(items.begin(), items.end(),
              [&](const Item &a, const Item &b) { return collator.compare(a.name(), b.name()) < 0; });
    return items;
}
