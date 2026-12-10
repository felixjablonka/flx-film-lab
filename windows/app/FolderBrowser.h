#pragma once

#include "ImageLibrary.h"
#include "RenderEngine.h"

#include <QObject>
#include <QString>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class ThumbnailStore;
class PrintGate;

// The folder in the sidebar: its pictures, which of them are selected, and
// how each is flagged (FolderBrowser.swift). The image on screen is the
// document's own; the selection is what batch actions act on.
//
// Its own object, which only the sidebar watches: a slider dragged changes
// the document every tick, and the sidebar must not be laid out again for
// that.
class FolderBrowser : public QObject
{
    Q_OBJECT
public:
    // What a folder is read for: the Stills mode's pictures, or the Motion
    // mode's clips.
    enum class Kind { Pictures, Clips };
    // Which pictures the sidebar lists.
    enum class Filter { All, Picks, WithoutRejects };
    // How the sidebar orders a folder (FolderBrowser.Order on the Mac): by
    // name as Explorer sorts them, or by when each was shot, names in order
    // where those agree. One setting for Stills and Motion, kept.
    enum class Order { Name, DateShot };
    using Flag = ImageLibrary::Flag;

    struct Item {
        QString path;           // canonical (FolderBrowser::canonical); a duplicate's "...#2" (Duplicates.h)
        qint64 size = 0;
        QString name() const;
        bool operator==(const Item &) const = default;
    };
    // The batch export under way.
    struct Batch {
        int done = 0, total = 0;
        QString current, folder;
        bool operator==(const Batch &) const = default;
    };

    FolderBrowser(Kind kind, const AppData &data, QObject *parent = nullptr);
    ~FolderBrowser() override;

    Kind kind() const { return m_kind; }
    QString noun() const { return m_kind == Kind::Pictures ? QStringLiteral("picture") : QStringLiteral("clip"); }

    const QString &folder() const { return m_folder; }
    const std::vector<Item> &items() const { return m_items; }
    const std::set<QString> &selection() const { return m_selection; }
    void setSelection(std::set<QString> selection);
    const std::map<QString, Flag> &flags() const { return m_flags; }
    std::optional<Flag> flag(const QString &path) const;
    // The pictures with settings of their own (a clip, a look of its own);
    // the others open with the look on screen.
    const std::set<QString> &edited() const { return m_edited; }
    Filter filter() const { return m_filter; }
    void setFilter(Filter filter);
    Order order() const { return m_order; }
    // Sorts the folder by `order`, here and in the other mode's sidebar, and
    // keeps it for folders opened later.
    void setOrder(Order order);
    // The image on screen, for the sidebar to mark.
    const QString &current() const { return m_current; }
    void setCurrent(const QString &path);
    // Whether there are settings copied, for Paste Settings to Selected.
    bool hasCopiedSettings() const { return m_hasCopied; }
    void setHasCopiedSettings(bool copied);
    const std::optional<Batch> &batch() const { return m_batch; }
    void setBatch(std::optional<Batch> batch);
    // Save Settings Beside Images (ImageLibrary).
    bool savesSidecars() const;
    void setSavesSidecars(bool on);
    // What Paste does to the selection: Paste Settings, or for clips Paste Look.
    QString pasteName = QStringLiteral("Paste Settings");

    ThumbnailStore &thumbnails() { return *m_thumbnails; }
    // The grid's larger pictures (FolderGrid), 768 px on the long side, some
    // 1.5 MB each: made when the grid first shows, at most 200 kept, let go
    // when it closes or the folder changes.
    ThumbnailStore &gridThumbnails();
    // What both stores' prints wait for: the picture being edited (the Document's).
    void setPrintGate(std::shared_ptr<PrintGate> gate);
    static constexpr int gridSide = 768;
    // A cell of the grid has come into view: its picture at the grid's size,
    // the sidebar's meanwhile, so an edited picture shows its print at once.
    void requestGridThumbnail(const QString &path);
    // The grid has closed: its pictures go, and nothing more is read for it.
    void closeGrid();
    // Where the flags and settings are kept.
    ImageLibrary *library = nullptr;
    // A picture's own settings, a clip's own grade, if it has one.
    std::function<std::optional<Look>(const QString &)> ownEdits = [](const QString &) { return std::nullopt; };
    std::function<std::optional<MotionLook>(const QString &)> ownGrade = [](const QString &) { return std::nullopt; };
    // A row has come into view: its picture, the print if it has settings of its own.
    void requestThumbnail(const QString &path);

    // The pictures the sidebar lists, in its order.
    std::vector<Item> shown() const;
    // The selection in the sidebar's order, rejects left out: what a batch
    // action acts on.
    std::vector<QString> selectedForBatch() const;
    // How many of the selection are rejects, which batch actions leave out.
    int selectedRejects() const;
    // The picture `offset` places from `path` among those listed.
    std::optional<QString> neighbour(const QString &path, int offset) const;

    void show(const QString &folder, std::vector<Item> items, const std::map<QString, ImageLibrary::Record> &records);
    void setFlag(std::optional<Flag> flag, const QString &path);
    void markEdited(const QString &path);
    // A duplicate just made (Duplicates.h): listed after its file and the
    // file's other duplicates, with the flag and the settings it was given.
    void addDuplicate(const QString &item, std::optional<Flag> flag, bool edited);
    // Duplicates deleted: out of the list, the selection and the flags.
    void removeDuplicates(const std::set<QString> &items);

    // One spelling for each file: absolute, cleaned, with its folders and
    // its name as the disk spells them, so the same picture reached from the
    // sidebar, an Open dialog, Explorer or a drop compares equal. A
    // duplicate keeps its number after its file's spelling.
    static QString canonical(const QString &item);
    // A folder's pictures (or its movies, for clips), by name as Explorer
    // sorts them: the RAW files the decoders read, not a JPEG or TIFF beside
    // them, none hidden; sidecars (.flx) are not pictures.
    static std::vector<Item> listing(const QString &folder, Kind kind);
    static bool isPicture(const QString &path);
    // When each of `paths` was shot, seconds since 1970, for Order::DateShot:
    // a RAW file's date and time of the original as LibRaw reads it (to the
    // second), a movie's creation time from its header, and for a file with
    // neither, when the file was made. Read side by side.
    static std::map<QString, qint64> shotDates(const std::vector<QString> &paths, Kind kind);
    // A movie's creation time from its movie header (moov's mvhd), as
    // AVFoundation reads it on the Mac; none where there is none.
    static std::optional<qint64> movieDate(const QString &path);

signals:
    // The folder, its pictures, the filter or the order: the rows themselves.
    void listChanged();
    // The order, for the menus that show it.
    void orderChanged();
    // The flags or the settings of their own: how rows look.
    void rowsChanged();
    // The selection, or the picture on screen.
    void selectionChanged();
    // The batch, Paste's state, the sidecar preference: the footer and the menu.
    void stateChanged();

private:
    // `items` in the order, the dates read that are not yet.
    std::vector<Item> ordered(std::vector<Item> items);
    void applyOrder(Order order);

    Kind m_kind;
    Order m_order = Order::Name;
    std::map<QString, qint64> m_shotDates;
    QString m_folder;
    std::vector<Item> m_items;
    std::set<QString> m_selection;
    std::map<QString, Flag> m_flags;
    std::set<QString> m_edited;
    Filter m_filter = Filter::All;
    QString m_current;
    bool m_hasCopied = false;
    std::optional<Batch> m_batch;
    std::unique_ptr<ThumbnailStore> m_thumbnails;
    std::unique_ptr<ThumbnailStore> m_gridThumbnails;
    std::shared_ptr<PrintGate> m_printGate;
    AppData m_data;
};
