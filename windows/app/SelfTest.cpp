#include "SelfTest.h"
#include "RawDecoder.h"
#include "PrintGate.h"
#include "RecycleBin.h"

#include "AppSettings.h"
#include "BorderControls.h"
#include "Canvas.h"
#include "DisplayColour.h"
#include "Document.h"
#include "Duplicates.h"
#include "ExportButton.h"
#include "Exporter.h"
#include "FolderGrid.h"
#include "FolderSidebar.h"
#include "HEVCLevels.h"
#include "Inspector.h"
#include "MainWindow.h"
#include "MaskRasterizer.h"
#include "MotionDocument.h"
#include "MotionInspector.h"
#include "RawUnpack.h"
#include "Resampler.h"
#include "SettingsDialog.h"
#include "SubfolderNameEditor.h"
#include "Theme.h"
#include "Thumbnails.h"
#include "UpdateCheck.h"
#include "Vocabulary.h"
#include "Widgets.h"

#include <QAction>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QProgressBar>
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QColorTransform>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHoverEvent>
#include <QImageReader>
#include <QMouseEvent>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QAbstractScrollArea>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QValidator>
#include <QWheelEvent>
#include <QThread>
#include <QTimeZone>
#include <QStorageInfo>

#if defined(Q_OS_WIN)
#define WIN32_LEAN_AND_MEAN
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <windows.h>
#undef near                                     // its leftovers, words used here
#undef far
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <set>

namespace {

int g_failures = 0;

void check(bool ok, const QString &what)
{
    std::printf("   %s %s\n", ok ? "ok  " : "FAIL", qPrintable(what));
    std::fflush(stdout);
    if (!ok)
        ++g_failures;
}

// The event loop turned until `condition` holds, for at most `ms`.
bool waitUntil(const std::function<bool()> &condition, int ms)
{
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return condition();
}

QStringList names(const std::vector<FolderBrowser::Item> &items)
{
    QStringList out;
    for (const auto &item : items)
        out << item.name();
    return out;
}

std::vector<std::pair<QString, qint64>> files(const std::vector<FolderBrowser::Item> &items)
{
    std::vector<std::pair<QString, qint64>> out;
    for (const auto &item : items)
        out.emplace_back(item.path, item.size);
    return out;
}

// Windows' own pointer in place of events made up here, in a window on a
// desktop and with FLX_SELF_TEST_POINTER set (masks and border take it). It
// presses only where this app is on top, and a move that is not its own ends
// the test: the mouse is somebody's.
#if defined(Q_OS_WIN)
bool realPointer()
{
    static const bool on = qEnvironmentVariableIsSet("FLX_SELF_TEST_POINTER")
                        && QGuiApplication::platformName() == QStringLiteral("windows");
    return on;
}

[[noreturn]] void pointerStops(const char *why)
{
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        INPUT up{};
        up.type = INPUT_MOUSE;
        up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
        SendInput(1, &up, sizeof up);
    }
    std::printf("   FAIL %s: stopped\n", why);
    std::fflush(stdout);
    std::_Exit(3);
}

void pointAt(QWidget *w, QEvent::Type type, QPointF at, bool right = false)
{
    static std::optional<POINT> last;
    static QElapsedTimer pressed;
    const bool press = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick;
    if (type == QEvent::MouseButtonPress) {
        // not the second half of a double-click
        const int apart = int(GetDoubleClickTime()) + 60;
        if (pressed.isValid() && pressed.elapsed() < apart)
            waitUntil([] { return false; }, apart - int(pressed.elapsed()));
        for (QWidget *up = w->parentWidget(); up; up = up->parentWidget())
            if (auto *area = qobject_cast<QScrollArea *>(up)) {
                area->ensureWidgetVisible(w);
                QCoreApplication::processEvents();
            }
    }
    QWidget *top = w->window();
    const QPointF in = w->mapTo(top, at) * top->devicePixelRatioF();
    POINT to{LONG(std::lround(in.x())), LONG(std::lround(in.y()))}, now{};
    ClientToScreen(reinterpret_cast<HWND>(top->winId()), &to);
    if (GetCursorPos(&now) && last && std::max(std::abs(now.x - last->x), std::abs(now.y - last->y)) > 2)
        pointerStops("somebody has the mouse");
    SetCursorPos(to.x, to.y);
    last = to;
    if (press) {
        DWORD owner = 0;
        GetWindowThreadProcessId(WindowFromPoint(to), &owner);
        if (owner != GetCurrentProcessId())
            pointerStops("another window is in front");
    }
    if (type != QEvent::MouseMove) {
        INPUT button{};
        button.type = INPUT_MOUSE;
        button.mi.dwFlags = right ? (press ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP)
                                  : (press ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
        SendInput(1, &button, sizeof button);
        if (press)
            pressed.start();
    }
    if (!right)
        waitUntil([] { return false; }, 12);
}

// The window in the corner and above all others, for as long as it is pointed at.
void bringUp(QWidget &window)
{
    if (!realPointer())
        return;
    window.move(0, 0);
    SetWindowPos(reinterpret_cast<HWND>(window.winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(reinterpret_cast<HWND>(window.winId()));
    waitUntil([] { return false; }, 500);
}
#else
bool realPointer()
{
    return false;
}

void pointAt(QWidget *, QEvent::Type, QPointF, bool = false)
{
}

void bringUp(QWidget &)
{
}
#endif

void pictureChecks(MainWindow &window, Document &doc, const QString &pictures, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    // four RAW files copied into a roll of their own, with a note beside them
    const QString roll = QDir(scratch).filePath(QStringLiteral("Roll"));
    QDir().mkpath(roll);
    QStringList copied;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures)) {
        if (copied.size() == 4)
            break;
        if (QFileInfo(item.path).suffix().compare(QStringLiteral("nef"), Qt::CaseInsensitive) != 0)
            continue;
        QFile::copy(item.path, QDir(roll).filePath(item.name()));
        copied << item.name();
    }
    QFile note(QDir(roll).filePath(QStringLiteral("notes.txt")));
    if (note.open(QIODevice::WriteOnly))
        note.write("notes");
    note.close();
    auto settled = [&] {
        return waitUntil([&] {
            return doc.hasImage() && !doc.isDecoding() && !doc.isRendering() && doc.browser().current() == doc.filePath()
                && !doc.displayImage().isNull();
        }, 60000);
    };

    std::printf("open a folder of pictures\n");
    window.openFile(roll);
    const auto items = doc.browser().items();
    check(window.mode() == MainWindow::Mode::Stills && names(items) == copied,
          QStringLiteral("its pictures by name, not its note, in the Stills half: %1").arg(names(items).join(", ")));
    if (items.size() < 4) {
        check(false, QStringLiteral("four RAW files to test with in %1").arg(pictures));
        return;
    }
    check(settled() && doc.filePath() == items[0].path && doc.browser().selection() == std::set<QString>{items[0].path},
          QStringLiteral("the first on screen and selected"));
    check(waitUntil([&] { return doc.prefetchedPictures().count(items[1].path) > 0; }, 30000),
          QStringLiteral("the next one decoded ahead"));
    bool flashed = false;
    doc.showNeighbour(1);
    waitUntil([&] {
        flashed = flashed || doc.isBusy();
        return doc.filePath() == items[1].path && !doc.isRendering() && !doc.displayImage().isNull();
    }, 30000);
    check(doc.filePath() == items[1].path && !flashed, QStringLiteral("stepping to it never shows a load"));
    check(settled(), QStringLiteral("and it prints"));
    // Decoding the pictures either side waits for a moving slider to pause,
    // but not for the picture's own first frame to be half a second old:
    // stepping on a second later found the next one not decoded yet (2.1.0).
    check(!doc.holdsDecodesAhead(), QStringLiteral("its first frame does not hold back decoding its neighbours"));

    std::printf("a look of its own, kept\n");
    Recipe changed = doc.recipe();
    changed.autoExposure = false;
    changed.exposureEV += 0.7;
    doc.setRecipe(changed);
    check(waitUntil([&] { return !doc.isRendering(); }, 30000) && doc.holdsDecodesAhead(),
          QStringLiteral("an edit's frame does, as a moving slider's do"));
    const QString one = items[1].path;
    check(waitUntil([&] {
              const auto r = doc.library().record(one);
              return r && r->edits && r->edits->recipe.exposureEV == changed.exposureEV;
          }, 5000),
          QStringLiteral("a picture changed keeps its settings in the library"));
    const auto lookedAt = doc.library().record(items[0].path);
    check(!lookedAt || !lookedAt->edits, QStringLiteral("one only looked at keeps none"));
    check(doc.browser().edited().count(one) && !doc.browser().edited().count(items[0].path),
          QStringLiteral("the sidebar marks the one with settings of its own"));

    std::printf("flags\n");
    doc.browser().setSelection({items[2].path});
    doc.flagSelection(Flag::Reject);
    doc.browser().setSelection({items[0].path});
    doc.flagSelection(Flag::Pick);
    check(doc.browser().flag(items[2].path) == Flag::Reject && doc.browser().flag(items[0].path) == Flag::Pick
              && doc.library().record(items[2].path)->flag == Flag::Reject,
          QStringLiteral("X rejects and P picks, in the library too"));
    doc.browser().setFilter(FolderBrowser::Filter::WithoutRejects);
    check(doc.browser().shown().size() == 3 && doc.browser().neighbour(one, 1) == items[3].path,
          QStringLiteral("No Rejects leaves the reject out, and stepping skips it"));
    doc.browser().setFilter(FolderBrowser::Filter::Picks);
    check(doc.browser().shown().size() == 1, QStringLiteral("Picks shows the pick alone"));
    doc.browser().setFilter(FolderBrowser::Filter::All);
    doc.browser().setSelection({items[1].path, items[2].path, items[3].path});
    check(doc.browser().selectedForBatch() == std::vector<QString>{items[1].path, items[3].path},
          QStringLiteral("a batch leaves the reject out"));

    std::printf("kept between launches\n");
    doc.library().save(true);
    {
        ImageLibrary again(QDir(scratch).filePath(QStringLiteral("Library")));
        auto records = again.load(roll, files(items));
        check(records[one].edits && records[one].edits->recipe.exposureEV == changed.exposureEV
                  && records[items[2].path].flag == Flag::Reject && records[items[0].path].flag == Flag::Pick,
              QStringLiteral("a new session finds the settings and the flags"));
    }

    std::printf("the sidebar's pictures\n");
    const bool pictured = waitUntil([&] { return doc.browser().thumbnails().count() >= 4; }, 30000);
    check(pictured, QStringLiteral("each row has its picture: %1").arg(doc.browser().thumbnails().count()));
    const Look kept{doc.recipe(), doc.whiteBalance(), doc.customTemperature(), doc.customTint()};
    doc.showNeighbour(1);
    settled();
    const QString print = QDir(ThumbnailStore::cacheDirectory()).filePath(ThumbnailStore::printKey(one, kept) + ".jpg");
    check(waitUntil([&] { return QFileInfo::exists(print); }, 5000),
          QStringLiteral("leaving it, its print from the screen is kept for the sidebar"));

    std::printf("copy and paste to the selection\n");
    doc.open(one);
    settled();
    doc.copySettings();
    doc.browser().setSelection({items[0].path, items[2].path, items[3].path});
    doc.pasteSettingsToSelected();
    auto exposureOf = [&](const QString &path) {
        const auto r = doc.library().record(path);
        return r && r->edits ? r->edits->recipe.exposureEV : -100.0;
    };
    check(exposureOf(items[0].path) == changed.exposureEV && exposureOf(items[3].path) == changed.exposureEV
              && exposureOf(items[2].path) == -100.0,
          QStringLiteral("Paste Settings to Selected: the others get it, the reject not"));
    doc.open(items[3].path);
    settled();
    check(doc.history().undoName() == std::optional<std::string>("Paste Settings") && doc.recipe().exposureEV == changed.exposureEV,
          QStringLiteral("the paste a step of the picture's own history: %1")
              .arg(QString::fromStdString(doc.history().undoName().value_or("nothing to undo"))));

    std::printf("export the selection\n");
    const QString out = QDir(scratch).filePath(QStringLiteral("Prints"));
    QDir().mkpath(out);
    doc.browser().setSelection({items[1].path, items[2].path, items[3].path});
    doc.exportSelected(out, ExportFormat::Jpeg);
    check(doc.browser().batch() && doc.browser().batch()->total == 2, QStringLiteral("two to print: the reject left out"));
    check(waitUntil([&] { return !doc.browser().batch(); }, 300000), QStringLiteral("the batch finishes"));
    const QStringList made = QDir(out).entryList(QDir::Files, QDir::Name);
    const auto film = QString::fromStdString(doc.filmPack() ? doc.filmPack()->name : "film").remove(QLatin1Char(' '));
    check(made == QStringList({QFileInfo(one).completeBaseName() + "_" + film + ".jpg",
                               QFileInfo(items[3].path).completeBaseName() + "_" + film + ".jpg"}),
          QStringLiteral("each named by the picture and its film: %1").arg(made.join(", ")));
    // the comment, as EXIF writes a user comment: its character code, then the text
    auto bytesOf = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const QByteArray commented = QByteArray("ASCII\0\0\0", 8) + "Edited with FLX Film Lab. Film profile: ";
    check(!made.isEmpty() && std::all_of(made.begin(), made.end(), [&](const QString &name) {
              return bytesOf(QDir(out).filePath(name)).contains(commented);
          }), QStringLiteral("each says in its comment it was edited here, and with which film"));

    std::printf("export at a long edge\n");
    // the size beside the format, chosen in the toolbar's menu and kept as
    // the Mac keeps it
    setExportSize(ExportSize{});
    window.chooseSize(1);
    const ExportSize chosen = exportSize();
    QComboBox *sizeMenu = nullptr;
    for (QComboBox *box : window.findChildren<QComboBox *>())
        if (box->toolTip().startsWith(QStringLiteral("How large Export writes")))
            sizeMenu = box;
    check(!chosen.fullSize && chosen.longEdge == ExportSize::kStandardLongEdge && chosen.limit() == 2048 && sizeMenu
              && sizeMenu->currentIndex() == 1 && sizeMenu->itemText(1) == QStringLiteral("2048 px Long Edge"),
          QStringLiteral("the toolbar's size: 2048 px on the long edge (%1)").arg(sizeMenu ? sizeMenu->currentText() : "no menu"));
    // the full-size prints of the batch above, their sizes to shrink
    auto sizeOf = [](const QString &path) { return QImageReader(path).size(); };
    auto shrunkTo = [](QSize full, int longEdge) {
        const auto [w, h] = resampler::exportSize(full.width(), full.height(), longEdge);
        return QSize(w, h);
    };
    // the picture on screen, the last of the batch: the checks after these
    // find the screen as they did before them
    const QString fullPrint = QDir(out).filePath(made.value(1));
    const QString single = QDir(scratch).filePath(QStringLiteral("single.jpg"));
    doc.exportTo(single, ExportFormat::Jpeg, 300);
    const bool exported = waitUntil([&] { return !doc.isExporting(); }, 300000);
    const QSize singleWant = shrunkTo(sizeOf(fullPrint), 300);
    check(exported && sizeOf(single) == singleWant && std::max(singleWant.width(), singleWant.height()) == 300,
          QStringLiteral("Export at a long edge of 300 px writes %1x%2 (the full print %3x%4)")
              .arg(sizeOf(single).width()).arg(sizeOf(single).height())
              .arg(sizeOf(fullPrint).width()).arg(sizeOf(fullPrint).height()));
    check(doc.status() == QStringLiteral("Exported single.jpg, %1 × %2").arg(singleWant.width()).arg(singleWant.height()),
          QStringLiteral("and the status line says how large: %1").arg(doc.status()));
    const std::string said = provenance(doc.recipe(), doc.packs(), "").description;
    check(bytesOf(single).contains(QByteArray("ASCII\0\0\0", 8) + QByteArray::fromStdString(said))
              && QString::fromStdString(said).startsWith(QStringLiteral("Edited with FLX Film Lab. Film profile: ")),
          QStringLiteral("its comment names the film and the paper: %1").arg(QString::fromStdString(said)));
    setExportComment({false, true, true, true});
    const QString uncredited = QDir(scratch).filePath(QStringLiteral("uncredited.jpg"));
    doc.exportTo(uncredited, ExportFormat::Jpeg, 300);
    const bool uncreditedDone = waitUntil([&] { return !doc.isExporting(); }, 300000);
    check(uncreditedDone && bytesOf(uncredited).contains(QByteArray("ASCII\0\0\0", 8) + "Film profile: ")
              && !bytesOf(uncredited).contains("Edited with FLX Film Lab"),
          QStringLiteral("the credit switched off, the comment starts at the film"));
    setExportComment(ExportComment::none());
    const QString silent = QDir(scratch).filePath(QStringLiteral("silent.jpg"));
    doc.exportTo(silent, ExportFormat::Jpeg, 300);
    const bool silentDone = waitUntil([&] { return !doc.isExporting(); }, 300000);
    setExportComment({});
    check(silentDone && !bytesOf(silent).contains("Edited with FLX Film Lab") && bytesOf(silent).contains("FLX Film Lab"),
          QStringLiteral("with nothing asked for in Settings, no comment: FLX Film Lab only as the software"));
    const QString outSmall = QDir(scratch).filePath(QStringLiteral("Prints small"));
    QDir().mkpath(outSmall);
    doc.browser().setSelection({items[1].path, items[2].path, items[3].path});
    doc.exportSelected(outSmall, ExportFormat::Jpeg, 160);
    check(waitUntil([&] { return !doc.browser().batch(); }, 300000), QStringLiteral("a batch at a long edge finishes"));
    QStringList sizes, wanted;
    for (const QString &name : made) {
        const QSize got = sizeOf(QDir(outSmall).filePath(name)), want = shrunkTo(sizeOf(QDir(out).filePath(name)), 160);
        sizes << QStringLiteral("%1x%2").arg(got.width()).arg(got.height());
        wanted << QStringLiteral("%1x%2").arg(want.width()).arg(want.height());
    }
    check(!made.isEmpty() && sizes == wanted && QDir(outSmall).entryList(QDir::Files) == made,
          QStringLiteral("each at the long edge, 160 px, in its own shape: %1").arg(sizes.join(", ")));
    window.chooseSize(0);
    check(exportSize().fullSize && exportSize().longEdge == 2048 && sizeMenu && sizeMenu->currentIndex() == 0,
          QStringLiteral("back to Full Size, the long edge kept to come back to"));

    std::printf("settings beside the pictures\n");
    doc.browser().setSavesSidecars(true);
    doc.library().finishWriting();
    check(QFileInfo::exists(ImageLibrary::sidecarPath(one)) && QFileInfo::exists(ImageLibrary::sidecarPath(items[2].path)),
          QStringLiteral("turned on, each picture with a record has its .flx beside it"));
    doc.browser().setSavesSidecars(false);
}

void clipChecks(MainWindow &window, MotionDocument &motion, const QString &clips, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("open a folder of clips\n");
    // the two smallest of CLIPS copied into a folder of their own, as the
    // pictures are: what the checks write beside a clip never reaches the
    // originals
    const QString footage = QDir(scratch).filePath(QStringLiteral("Footage"));
    QDir().mkpath(footage);
    auto listed = FolderBrowser::listing(clips, FolderBrowser::Kind::Clips);
    std::sort(listed.begin(), listed.end(), [](const auto &a, const auto &b) { return a.size < b.size; });
    for (size_t i = 0; i < listed.size() && i < 2; ++i)
        QFile::copy(listed[i].path, QDir(footage).filePath(listed[i].name()));
    window.setMode(MainWindow::Mode::Motion);
    window.openFile(footage);
    const auto items = motion.browser().items();
    check(window.mode() == MainWindow::Mode::Motion && items.size() >= 2,
          QStringLiteral("its clips, in the Motion half: %1").arg(names(items).join(", ")));
    if (items.size() < 2)
        return;
    auto settled = [&] {
        return waitUntil([&] {
            return motion.clip() && !motion.isOpening() && !motion.isRendering() && !motion.image().isNull()
                && !motion.isMetering() && motion.browser().current() == motion.clipPath();
        }, 60000);
    };
    check(settled() && motion.clipPath() == items[0].path, QStringLiteral("the first on screen"));
    motion.showNeighbour(1);
    check(waitUntil([&] { return motion.clipPath() == items[1].path; }, 30000) && settled(),
          QStringLiteral("stepping to the next"));

    std::printf("a look of its own, kept\n");
    MotionLook look = motion.look();
    look.recipe.brightness += 0.15;
    motion.setLook(look);
    const QString one = items[1].path;
    check(waitUntil([&] {
              const auto r = motion.browser().library ? motion.browser().library->record(one) : std::nullopt;
              return r && r->look && r->look->recipe.brightness == look.recipe.brightness;
          }, 5000),
          QStringLiteral("a clip changed keeps its look in the library"));
    check(motion.browser().edited().count(one) > 0, QStringLiteral("the sidebar marks it"));
    MotionLook grade = motion.look();
    grade.exportSettings = {};
    const QString graded = QDir(ThumbnailStore::cacheDirectory()).filePath(ThumbnailStore::printKey(one, grade) + ".jpg");
    check(waitUntil([&] { return QFileInfo::exists(graded); }, 60000),
          QStringLiteral("its frame graded with its look, for the sidebar"));

    std::printf("grain on clips\n");
    const QImage plain = motion.image().convertToFormat(QImage::Format_RGBA8888);
    MotionLook grained = motion.look();
    MotionGrain grain;
    grain.enabled = true;
    grain.gauge = FilmGauge::Sixteen;
    grain.amount = 2;
    grained.grain = grain;
    motion.setLook(grained);
    const auto shownChanged = [&](const QImage &from) {
        return waitUntil([&] {
            return !motion.isRendering() && motion.image().convertToFormat(QImage::Format_RGBA8888) != from;
        }, 60000);
    };
    check(shownChanged(plain), QStringLiteral("Grain redraws the frame"));
    // the frame's own grains: every pixel moved, the picture's light kept
    const QImage withGrain = motion.image().convertToFormat(QImage::Format_RGBA8888);
    double moved = 0, shift = 0;
    qint64 samples = 0;
    if (withGrain.size() == plain.size())
        for (int y = 0; y < plain.height(); y += 2) {
            const uchar *a = plain.constScanLine(y), *b = withGrain.constScanLine(y);
            for (int x = 0; x < plain.width(); x += 2)
                for (int c = 0; c < 3; ++c) {
                    const int d = int(b[x * 4 + c]) - int(a[x * 4 + c]);
                    moved += std::abs(d);
                    shift += d;
                    ++samples;
                }
        }
    const double n = double(std::max<qint64>(samples, 1));
    check(samples > 0 && moved / n > 1.0 && std::abs(shift / n) < 0.6,
          QStringLiteral("16 mm grain on the frame: %1 levels a pixel on average, the light kept (%2)")
              .arg(moved / n, 0, 'f', 2).arg(shift / n, 0, 'f', 2));
    check(waitUntil([&] { return motion.history().undoName() == std::optional<std::string>("Grain"); }, 5000),
          QStringLiteral("an undo step of its own: %1")
              .arg(QString::fromStdString(motion.history().undoName().value_or("nothing to undo"))));
    grained.grain->enabled = false;
    motion.setLook(grained);
    check(waitUntil([&] {
              return !motion.isRendering() && motion.image().convertToFormat(QImage::Format_RGBA8888) == plain;
          }, 60000),
          QStringLiteral("and off again, the frame as it was"));
    grained.grain->enabled = true;
    motion.setLook(grained);
    check(shownChanged(plain), QStringLiteral("on again, for the export"));

    std::printf("compression\n");
    MotionLook compressed = motion.look();
    compressed.exportSettings.codec = ExportCodec::HEVC10;
    compressed.exportSettings.hevcLevel = HEVCLevel::High;
    motion.setLook(compressed);
    QApplication::processEvents();
    QComboBox *compression = nullptr;
    for (QComboBox *box : window.findChildren<QComboBox *>())
        if (box->count() > 0 && box->itemText(0).startsWith(QStringLiteral("Smaller")))
            compression = box;
    const ClipInfo &shown = *motion.clip();
    QStringList levels;
    for (HEVCLevel l : {HEVCLevel::Smaller, HEVCLevel::Standard, HEVCLevel::High, HEVCLevel::Maximum})
        levels << QString::fromStdString(hevcLevelName(l)) + QStringLiteral(" · ")
                      + QString::fromStdString(ExportSettings::rate(
                          compressed.exportSettings.megabits(l, shown.width, shown.height, shown.frameRate)));
    QStringList menu;
    if (compression)
        for (int i = 0; i < compression->count(); ++i)
            menu << compression->itemText(i);
    check(compression && menu.mid(0, 4) == levels && compression->currentText() == levels[2]
              && menu.last() == QStringLiteral("Set Data Rate…"),
          QStringLiteral("the toolbar's HEVC levels, each with its rate for the clip: %1").arg(menu.join(", ")));

    std::printf("flags, copy and paste\n");
    motion.browser().setSelection({items[0].path});
    motion.flagSelection(Flag::Pick);
    check(motion.browser().flag(items[0].path) == Flag::Pick, QStringLiteral("P picks a clip"));
    motion.copyLook();
    motion.pasteLookToSelected();
    const auto pasted = motion.browser().library->record(items[0].path);
    check(pasted && pasted->look && pasted->look->recipe.brightness == look.recipe.brightness,
          QStringLiteral("Paste Look to Selected gives the other clip the look"));

    std::printf("export the selection\n");
    // the smallest clip, so the test is quick
    const auto smallest = *std::min_element(items.begin(), items.end(),
                                            [](const auto &a, const auto &b) { return a.size < b.size; });
    const QString out = QDir(scratch).filePath(QStringLiteral("Clips"));
    QDir().mkpath(out);
    motion.browser().setSelection({smallest.path});
    auto *button = window.findChild<ExportButton *>();
    motion.exportSelected(out);
    check(button && button->state().progress && button->state().progress->weights.size() == 1 && StayAwake::asked(),
          QStringLiteral("the toolbar's Export shows how far it is, by the clip's size"));
    check(waitUntil([&] { return !motion.browser().batch() && !motion.isExporting(); }, 600000),
          QStringLiteral("the batch finishes"));
    const QStringList made = QDir(out).entryList(QDir::Files);
    check(made.size() == 1 && made[0].startsWith(QFileInfo(smallest.path).completeBaseName() + " ")
              && QFileInfo(QDir(out).filePath(made[0])).size() > 0,
          QStringLiteral("the clip written with its look: %1").arg(made.join(", ")));
    if (made.size() == 1) {
        // as HEVC at High, labelled the lowest level and tier that hold it
        const std::string file = QDir(out).filePath(made[0]).toStdString();
        const ClipInfo source = readClipInfo(smallest.path.toStdString());
        const ClipInfo written = readClipInfo(file);
        const double asked = compressed.exportSettings.megabits(source.width, source.height, source.frameRate);
        const hevclevels::Label wanted = hevclevels::label(source.width, source.height, source.frameRate, asked);
        const auto label = hevclevels::labelOf(file);
        check(written.codecName == "HEVC" && label == wanted,
              QStringLiteral("as HEVC at High, %1 Mbit/s asked, %2 written, labelled %3")
                  .arg(asked, 0, 'f', 0).arg(written.dataRate / 1e6, 0, 'f', 1)
                  .arg(QString::fromStdString(label ? label->description() : "nothing")));
        QFile movie(QDir(out).filePath(made[0]));
        const QByteArray bytes = movie.open(QIODevice::ReadOnly) ? movie.readAll() : QByteArray();
        check(bytes.contains("com.apple.quicktime.description") && bytes.contains("Edited with FLX Film Lab. Film profile: "),
              QStringLiteral("its description says it was edited here, and with which film"));
    }
    // the clip on screen alone, stopped from the panel
    const QString stopped = QDir(out).filePath(QStringLiteral("stopped.mov"));
    motion.exportTo(stopped);
    const bool ringed = button && button->state().progress && button->state().progress->total == 1 && button->isEnabled()
                       && StayAwake::asked();
    if (button)
        button->click();
    const bool panel = button && button->panel() && button->panel()->isVisible();
    if (panel)
        for (QPushButton *b : button->panel()->findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("Stop"))
                b->click();
    const bool ended = waitUntil([&] { return !motion.isExporting(); }, 120000);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(ringed && panel && ended && !button->state().progress && button->isEnabled() && !StayAwake::asked()
              && !QFile::exists(stopped) && !button->panel(),
          QStringLiteral("one clip's export too: a click opens the panel, Stop ends it, nothing is kept and the panel goes"));
}

// The previews colour-managed for a monitor with a profile of its own: a
// wide-gamut panel's, P3 with a 2.2 gamma, standing in for Windows' answer.
void displayChecks(Document &doc, MotionDocument &motion, const QString &scratch)
{
    std::printf("the previews on a wide-gamut monitor\n");
    const QString file = QDir(scratch).filePath(QStringLiteral("wide-gamut-monitor.icc"));
    QColorSpace monitor(QColorSpace::Primaries::DciP3D65, 2.2f);
    monitor.setDescription(QStringLiteral("A wide-gamut monitor"));
    QFile out(file);
    if (out.open(QIODevice::WriteOnly))
        out.write(monitor.iccProfile());
    out.close();
    qputenv("FLX_DISPLAY_PROFILE", file.toLocal8Bit());
    const displaycolour::State state = displaycolour::read(nullptr);
    check(state.space.isValid() && state.description == QStringLiteral("A wide-gamut monitor"),
          QStringLiteral("its profile read: %1").arg(state.description));
    auto frame = [&](const std::function<void()> &change) {
        const qint64 before = doc.shownImage().cacheKey();
        change();
        return waitUntil([&] { return doc.shownImage().cacheKey() != before && !doc.isRendering(); }, 30000);
    };
    // sRGB's print, then the same converted for the monitor
    Recipe r = doc.recipe();
    r.outputColorSpace = "sRGB";
    frame([&] { doc.setRecipe(r); });
    const QImage srgb = doc.displayImage();
    frame([&] {
        displaycolour::setCurrent(state);
        doc.screenChanged();
    });
    const QImage shown = doc.shownImage();
    QImage back = shown.convertToFormat(QImage::Format_RGB32);
    back.setColorSpace(monitor);
    back.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    int differ = 0, worst = 0;
    for (int y = 0; y < srgb.height(); y += 7)
        for (int x = 0; x < srgb.width(); x += 7) {
            const QRgb a = srgb.pixel(x, y), b = back.pixel(x, y), c = shown.pixel(x, y);
            worst = std::max({worst, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b))});
            differ += a != c;
        }
    check(differ > 0 && worst <= 3,
          QStringLiteral("the print converted for it, the same print brought back to sRGB: %1 of the pixels sampled "
                         "differ on the screen, %2 levels at most back in sRGB").arg(differ).arg(worst));
    const QRgb grey = displaycolour::toScreen(QColor::fromRgbF(0.4663f, 0.4663f, 0.4663f)).rgb();
    check(qRed(grey) != 119 && qRed(grey) == qGreen(grey) && qGreen(grey) == qBlue(grey),
          QStringLiteral("the middle grey surround too, still grey: %1").arg(qRed(grey)));
    const QString path = doc.filePath();
    const QImage thumb = doc.browser().thumbnails().image(path), thumbShown = doc.browser().thumbnails().shown(path);
    check(!thumb.isNull() && thumbShown.size() == thumb.size() && thumbShown != thumb,
          QStringLiteral("and the sidebar's picture"));
    // a Display P3 print reaches the monitor whole, nothing clipped to sRGB on the way
    r.outputColorSpace = "Display P3";
    frame([&] { doc.setRecipe(r); });
    QImage wide = doc.shownImage().convertToFormat(QImage::Format_RGB32);
    wide.setColorSpace(monitor);
    const QColorTransform toSrgb = monitor.transformationToColorSpace(QColorSpace(QColorSpace::SRgb));
    int beyond = 0;
    for (int y = 0; y < wide.height(); y += 3)
        for (int x = 0; x < wide.width(); x += 3) {
            const QColor c = toSrgb.map(QColor(wide.pixel(x, y)).toRgb().convertTo(QColor::ExtendedRgb));
            beyond += c.redF() > 1.01f || c.greenF() > 1.01f || c.blueF() > 1.01f || c.redF() < -0.01f
                || c.greenF() < -0.01f || c.blueF() < -0.01f;
        }
    check(beyond > 0, QStringLiteral("a Display P3 print shows colours past sRGB on it: %1 of the pixels sampled").arg(beyond));
    // Motion's frame follows the same monitor, as the window tells both halves
    if (motion.clip()) {
        const qint64 before = motion.shownImage().cacheKey();
        motion.screenChanged();
        waitUntil([&] { return motion.shownImage().cacheKey() != before && !motion.isRendering(); }, 30000);
        check(!motion.shownImage().isNull() && motion.shownImage() != motion.image(),
              QStringLiteral("Motion's frame, converted for it"));
    }
    // back to a monitor that is sRGB: the print as it was
    qunsetenv("FLX_DISPLAY_PROFILE");
    r.outputColorSpace = "sRGB";
    frame([&] {
        displaycolour::setCurrent({});
        doc.screenChanged();
        doc.setRecipe(r);
    });
    check(doc.shownImage().convertToFormat(QImage::Format_RGB32) == doc.displayImage().convertToFormat(QImage::Format_RGB32),
          QStringLiteral("on an sRGB monitor the screen is given the sRGB print"));
}

// Settings (File > Settings…): Text size makes the panels again at its size,
// keeping what they show; Control names, Preview size and Save Settings
// Beside Images reach what they change; the monitor's colour is said there.
// Each setting is put back as it was.
// Original (\): the picture before film and paper, in the print's place.
void originalChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    std::printf("original\n");
    QAction *action = nullptr;
    for (QAction *a : window.findChildren<QAction *>())
        if (a->text() == QStringLiteral("&Original"))
            action = a;
    check(action && action->shortcut() == QKeySequence(Qt::Key_Backslash) && action->isVisible() && action->isEnabled(),
          QStringLiteral("View > Original, \\, in Stills"));
    if (!action)
        return;
    window.setMode(MainWindow::Mode::Motion);
    check(!action->isVisible(), QStringLiteral("not in Motion, where \\ is Log Footage's"));
    window.setMode(MainWindow::Mode::Stills);

    auto placed = [&] {
        return waitUntil([&] {
            return !doc.isRendering() && !doc.original().isNull() && doc.original().size() == doc.displayImage().size();
        }, 60000);
    };
    action->trigger();
    check(doc.showOriginal() && action->isChecked(), QStringLiteral("it turns Original on"));
    // each condition before its message: the order a call's arguments are
    // worked out in is the compiler's
    const bool arrived = placed();
    check(arrived, QStringLiteral("the original arrives, the print's size: %1 x %2")
                       .arg(doc.original().width()).arg(doc.original().height()));
    // not the print, and a picture: its pixels vary, and differ from the print's
    const QImage original = doc.original().convertToFormat(QImage::Format_RGB32);
    const QImage print = doc.displayImage().convertToFormat(QImage::Format_RGB32);
    double differ = 0, spread = 0, mean = 0;
    int n = 0;
    for (int y = 0; y < original.height(); y += 7)
        for (int x = 0; x < original.width(); x += 7) {
            const QRgb o = original.pixel(x, y), p = print.pixel(x, y);
            differ += std::abs(qGray(o) - qGray(p)) + std::abs(qRed(o) - qRed(p)) + std::abs(qBlue(o) - qBlue(p));
            mean += qGray(o);
            spread += double(qGray(o)) * qGray(o);
            ++n;
        }
    mean /= std::max(n, 1);
    const double deviation = std::sqrt(std::max(0.0, spread / std::max(n, 1) - mean * mean));
    check(differ / std::max(n, 1) > 3 && deviation > 10,
          QStringLiteral("it is not the print, and holds a picture (mean %1, deviation %2)").arg(mean, 0, 'f', 0)
              .arg(deviation, 0, 'f', 0));
    original.save(QDir(scratch).filePath(QStringLiteral("original.png")));
    window.grab().save(QDir(scratch).filePath(QStringLiteral("original-window.png")));

    // turned with the print
    const QSize before = doc.displayImage().size();
    doc.turn(true);
    const bool turned = waitUntil([&] { return doc.displayImage().size() == before.transposed(); }, 60000) && placed();
    check(turned, QStringLiteral("turned a quarter, it turns with the print: %1 x %2")
                      .arg(doc.original().width()).arg(doc.original().height()));
    doc.turn(false);
    const bool back = waitUntil([&] { return doc.displayImage().size() == before; }, 60000) && placed();
    check(back, QStringLiteral("and back"));

    action->trigger();
    check(!doc.showOriginal() && doc.original().isNull() && !action->isChecked(),
          QStringLiteral("again, the print, and the original let go"));
}

// The sidebar's pick and reject buttons, on the row under the pointer: a
// click flags its picture (or the selection it is in), again unflags it.
void flagButtonChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("pick and reject buttons\n");
    FolderSidebar *sidebar = nullptr;
    for (FolderSidebar *s : window.findChildren<FolderSidebar *>())
        if (s->isVisibleTo(&window))
            sidebar = s;
    const auto shown = doc.browser().shown();
    int row = -1;
    for (size_t i = 0; i < shown.size(); ++i)
        if (!doc.browser().flag(shown[i].path)) {
            row = int(i);
            break;
        }
    if (!sidebar || row < 0) {
        check(false, QStringLiteral("a sidebar with a picture to flag"));
        return;
    }
    QWidget *viewport = sidebar->listViewport();
    QPoint last;
    // the pointer to a row's button, as Windows moves it there, then a click
    auto hover = [&](QPoint at) {
        const QPointF global = viewport->mapToGlobal(QPointF(at));
        QHoverEvent move(QEvent::HoverMove, QPointF(at), global, QPointF(last));
        QApplication::sendEvent(viewport, &move);
        QMouseEvent tracked(QEvent::MouseMove, QPointF(at), global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &tracked);
        last = at;
        QCoreApplication::processEvents();
    };
    auto click = [&](Flag kind) {
        const QPoint at = sidebar->flagButtonCentre(row, kind);
        hover(at);
        const QPointF global = viewport->mapToGlobal(QPointF(at));
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), global, Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(viewport, &release);
        QCoreApplication::processEvents();
    };
    const QString path = shown[size_t(row)].path;
    // not the selection's: that picture alone, the selection and the list's
    // place as they were
    if (doc.browser().selection().count(path))
        doc.browser().setSelection({doc.filePath()});
    const std::set<QString> selection = doc.browser().selection();
    auto *list = qobject_cast<QAbstractScrollArea *>(viewport->parentWidget());
    const int scrolled = list ? list->verticalScrollBar()->value() : 0;
    click(Flag::Pick);
    const bool picked = doc.browser().flag(path) == Flag::Pick;
    check(picked, QStringLiteral("the flag button picks the row's picture"));
    const bool kept = doc.browser().selection() == selection
        && (!list || list->verticalScrollBar()->value() == scrolled);
    check(kept, QStringLiteral("and leaves the selection and the list's place as they were"));
    // a quick second click, as Windows makes it a double click: still picked
    const QPoint at = sidebar->flagButtonCentre(row, Flag::Pick);
    const QPointF global = viewport->mapToGlobal(QPointF(at));
    QMouseEvent twice(QEvent::MouseButtonDblClick, QPointF(at), global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(viewport, &twice);
    QMouseEvent up(QEvent::MouseButtonRelease, QPointF(at), global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &up);
    const bool stillPicked = doc.browser().flag(path) == Flag::Pick;
    check(stillPicked, QStringLiteral("a double click on it is one click, not two"));
    click(Flag::Pick);
    const bool unpicked = !doc.browser().flag(path);
    check(unpicked, QStringLiteral("again, unflags it"));
    click(Flag::Reject);
    const bool rejected = doc.browser().flag(path) == Flag::Reject;
    check(rejected, QStringLiteral("the cross rejects it"));
    // the row as the pointer finds it, to look at
    hover(sidebar->flagButtonCentre(row, Flag::Pick));
    sidebar->grab().save(QDir(scratch).filePath(QStringLiteral("sidebar-buttons.png")));
    click(Flag::Reject);
    const bool unrejected = !doc.browser().flag(path);
    check(unrejected, QStringLiteral("again, unflags it"));
}

// The toolbar: the mode switch keeps its place when the half changes, the
// middle of the window, as the Mac's does, though Motion has fewer buttons.
void toolbarChecks(MainWindow &window)
{
    std::printf("the toolbar\n");
    QToolButton *stills = nullptr, *motion = nullptr;
    for (QToolButton *b : window.findChildren<QToolButton *>()) {
        if (b->toolTip().startsWith(QStringLiteral("Stills: ")))
            stills = b;
        else if (b->toolTip().startsWith(QStringLiteral("Motion: ")))
            motion = b;
    }
    if (!stills || !motion) {
        check(false, QStringLiteral("the mode switch in the toolbar"));
        return;
    }
    const MainWindow::Mode was = window.mode();
    auto middle = [&](MainWindow::Mode half) {
        window.setMode(half);
        waitUntil([] { return false; }, 200); // the layout settles
        return (stills->mapTo(&window, QPoint(0, 0)).x() + motion->mapTo(&window, QPoint(motion->width(), 0)).x())
               / 2.0;
    };
    const double inStills = middle(MainWindow::Mode::Stills);
    const double inMotion = middle(MainWindow::Mode::Motion);
    window.setMode(was);
    const double centre = window.width() / 2.0;
    const bool kept = std::abs(inStills - inMotion) < 0.5 && std::abs(inStills - centre) <= 1;
    check(kept, QStringLiteral("the mode switch stays in the middle of the window in both halves (at %1 and %2 px, "
                               "the middle at %3)")
                    .arg(inStills).arg(inMotion).arg(centre));
}

// The inspector's menus: the wheel scrolls the panel and changes none; a menu
// opens as the Mac's, the choice ticked; the status says the photograph.
void menuChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    std::printf("menus and the status\n");
    MenuButton *menu = nullptr;
    for (Choice *c : window.findChildren<Choice *>())
        if (c->isVisibleTo(&window) && c->combo()->count() > 3 && !qobject_cast<StockPicker *>(c)) {
            menu = c->combo();
            break;
        }
    if (!menu) {
        check(false, QStringLiteral("a menu in the inspector"));
        return;
    }
    const int before = menu->currentIndex();
    const QPointF centre(menu->width() / 2.0, menu->height() / 2.0);
    QWheelEvent wheel(centre, menu->mapToGlobal(centre), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(menu, &wheel);
    const bool unchanged = menu->currentIndex() == before;
    check(unchanged, QStringLiteral("the wheel over a menu changes nothing"));
    // the menu, open, to look at
    int ticked = -1, choices = 0;
    QTimer::singleShot(400, &window, [&] {
        if (auto *open = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
            for (QAction *a : open->actions())
                if (a->data().isValid()) {
                    ++choices;
                    if (a->isChecked())
                        ticked = a->data().toInt();
                }
            open->grab().save(QDir(scratch).filePath(QStringLiteral("menu-open.png")));
            open->close();
        }
    });
    menu->showPopup();
    const bool opened = choices == menu->count() && ticked == before;
    check(opened, QStringLiteral("a menu opens with every choice, the one chosen ticked (%1 of %2)")
                      .arg(choices).arg(menu->count()));
    // the film's menu, taller than the screen: one column that scrolls, as
    // the Mac's, never columns side by side
    StockPicker *films = nullptr;
    for (StockPicker *p : window.findChildren<StockPicker *>())
        if (p->isVisibleTo(&window)) {
            films = p;
            break;
        }
    std::set<int> columns;
    int shown = 0;
    if (films) {
        QTimer::singleShot(400, &window, [&] {
            if (auto *open = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (QAction *a : open->actions())
                    if (a->data().isValid()) {
                        columns.insert(open->actionGeometry(a).left());
                        ++shown;
                    }
                open->grab().save(QDir(scratch).filePath(QStringLiteral("film-menu.png")));
                open->close();
            }
        });
        films->combo()->showPopup();
    }
    const bool oneColumn = shown > 0 && columns.size() == 1;
    check(oneColumn, QStringLiteral("the film menu is one column that scrolls (%1 films, %2 column(s))")
                         .arg(shown).arg(columns.size()));
    const QString status = doc.statusLine();
    const bool photographic = status.contains(QStringLiteral("ISO ")) && status.contains(QStringLiteral(" mm"))
        && status.contains(QStringLiteral(" s")) && !status.contains(QStringLiteral(" ms"));
    check(photographic, QStringLiteral("the status says the camera, focal length, shutter speed and ISO: %1")
                            .arg(status));
}

void settingsChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    std::printf("settings\n");
    const theme::TextSize sizeBefore = theme::textSize();
    const QVariant namesBefore = appSettings().value("vocabulary");
    const int previewBefore = doc.previewSize();
    const bool sidecarsBefore = doc.library().savesSidecars();

    SettingsDialog *settings = window.showSettings();
    check(settings && settings->isVisible(), QStringLiteral("File > Settings… opens them"));
    if (!settings)
        return;
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings.png")));

    // the panels as they are: one of each, at the text size's widths and type
    auto panels = [&](theme::TextSize size) {
        const double scale = size == theme::TextSize::Largest ? 1.3 : size == theme::TextSize::Larger ? 1.15 : 1.0;
        const int inspector = int(std::lround(306 * scale)), sidebar = int(std::lround(236 * scale));
        const int type = int(std::lround(12 * scale));
        const auto stills = window.findChildren<Inspector *>();
        const auto motion = window.findChildren<MotionInspector *>();
        const auto sidebars = window.findChildren<FolderSidebar *>();
        bool widths = stills.size() == 1 && motion.size() == 1 && sidebars.size() == 2;
        if (widths) {
            widths = stills[0]->maximumWidth() == inspector && motion[0]->maximumWidth() == inspector;
            for (FolderSidebar *s : sidebars)
                widths = widths && s->maximumWidth() == sidebar;
        }
        int labelType = 0;
        if (stills.size() == 1)
            for (QLabel *l : stills[0]->findChildren<QLabel *>())
                if (l->text() == controls::brightness.name(stills[0]->vocabulary()))
                    labelType = l->font().pixelSize();
        check(widths && labelType == type,
              QStringLiteral("%1: one of each panel, the inspectors %2 px wide, the sidebars %3, a slider's name in "
                             "%4 px type")
                  .arg(theme::textSizeName(size))
                  .arg(inspector)
                  .arg(sidebar)
                  .arg(labelType));
        // every film's and paper's name whole on its menu's button, in both
        // halves, each measured on screen
        std::pair<int, QString> worst{-1000, QString()};
        QStringList pickers;
        const MainWindow::Mode was = window.mode();
        for (MainWindow::Mode half : {MainWindow::Mode::Stills, MainWindow::Mode::Motion}) {
            window.setMode(half);
            QCoreApplication::processEvents();
            QWidget *panel = half == MainWindow::Mode::Stills ? static_cast<QWidget *>(stills.value(0))
                                                              : static_cast<QWidget *>(motion.value(0));
            if (panel)
                for (StockPicker *picker : panel->findChildren<StockPicker *>()) {
                    const auto over = picker->overflow();
                    pickers << QString::number(picker->combo()->textRoom());
                    if (over.first > worst.first)
                        worst = over;
                }
        }
        window.setMode(was);
        QCoreApplication::processEvents();
        const QString fit =
            QStringLiteral("%1: every film and paper name fits its menu (room %2 px; the longest, %3, %4 px %5)")
                .arg(theme::textSizeName(size), pickers.join(QStringLiteral("/")), worst.second)
                .arg(std::abs(worst.first))
                .arg(worst.first <= 0 ? QStringLiteral("to spare") : QStringLiteral("over"));
#if defined(Q_OS_WIN)
        check(!pickers.isEmpty() && worst.first <= 0, fit);
#else
        // the Mac build's type is wider than Segoe UI: a name too long ends in "…" there
        std::printf("   info %s\n", qPrintable(fit));
#endif
        return stills.size() == 1 ? stills[0] : nullptr;
    };

    std::printf("text size\n");
    settings->chooseTextSize(theme::TextSize::Standard);
    Inspector *inspector = panels(theme::TextSize::Standard);
    // a section opened that opens closed, to see it kept
    Section *output = nullptr;
    if (inspector)
        for (Section *section : inspector->findChildren<Section *>())
            if (section->title() == QStringLiteral("Output"))
                output = section;
    if (output)
        output->setExpanded(true);
    const std::set<QString> selection = doc.browser().selection();
    for (theme::TextSize size : {theme::TextSize::Larger, theme::TextSize::Largest}) {
        settings->chooseTextSize(size);
        inspector = panels(size);
        QCoreApplication::processEvents();
        window.grab().save(QDir(scratch).filePath(QStringLiteral("stills-%1.png").arg(theme::textSizeName(size))));
    }
    bool kept = false;
    if (inspector)
        for (Section *section : inspector->findChildren<Section *>())
            if (section->title() == QStringLiteral("Output"))
                kept = section->isExpanded();
    check(kept, QStringLiteral("a section left open stays open"));
    // the folder's sidebar made again shows the same pictures, the same selected
    QListView *list = nullptr;
    for (FolderSidebar *sidebar : window.findChildren<FolderSidebar *>())
        if (sidebar->isVisibleTo(&window) && window.mode() == MainWindow::Mode::Stills)
            if (auto *l = sidebar->findChild<QListView *>(); l && l->isVisibleTo(&window))
                list = l;
    check(list && list->model()->rowCount() == int(doc.browser().shown().size())
              && list->selectionModel()->selectedIndexes().size() == int(selection.size())
              && doc.browser().selection() == selection,
          QStringLiteral("the sidebar made again lists the folder's %1 pictures, %2 of them selected")
              .arg(list ? list->model()->rowCount() : -1)
              .arg(list ? list->selectionModel()->selectedIndexes().size() : -1));
    window.setMode(MainWindow::Mode::Motion);
    QCoreApplication::processEvents();
    window.grab().save(QDir(scratch).filePath(QStringLiteral("motion-Largest.png")));
    window.setMode(MainWindow::Mode::Stills);
    settings->chooseTextSize(theme::TextSize::Standard);
    inspector = panels(theme::TextSize::Standard);
    check(appSettings().value("textSize").toString() == QStringLiteral("Standard"),
          QStringLiteral("kept for the next launch"));

    std::printf("control names\n");
    auto named = [&](const QString &name) {
        if (!inspector)
            return false;
        for (QLabel *l : inspector->findChildren<QLabel *>())
            if (l->text() == name)
                return true;
        return false;
    };
    settings->chooseVocabulary(Vocabulary::Darkroom);
    check(named(controls::brightness.darkroomName) && !named(controls::brightness.photographicName)
              && appSettings().value("vocabulary").toString() == vocabularyName(Vocabulary::Darkroom),
          QStringLiteral("Darkroom renames the Stills sliders: %1").arg(controls::brightness.darkroomName));
    bool motionPhotographic = false;
    for (MotionInspector *m : window.findChildren<MotionInspector *>())
        for (QLabel *l : m->findChildren<QLabel *>())
            motionPhotographic = motionPhotographic || l->text() == controls::brightness.photographicName;
    check(motionPhotographic, QStringLiteral("Motion's keep their photographic names, as on the Mac"));
    settings->chooseVocabulary(Vocabulary::Photographic);
    check(named(controls::brightness.photographicName), QStringLiteral("and Photographic names them back"));

    std::printf("preview size\n");
    settings->choosePreviewSize(2048);
    check(doc.previewSize() == 2048 && appSettings().value("previewSize").toInt() == 2048,
          QStringLiteral("2048 px chosen in Settings is the preview's, and kept"));
    settings->choosePreviewSize(previewBefore);

    std::printf("save settings beside images\n");
    const QString picture = doc.filePath();
    QFile::remove(ImageLibrary::sidecarPath(picture));
    settings->chooseSidecars(true);
    doc.library().finishWriting();
    check(doc.library().savesSidecars() && QFileInfo::exists(ImageLibrary::sidecarPath(picture)),
          QStringLiteral("turned on in Settings, the picture on screen gets its .flx"));
    settings->chooseSidecars(sidecarsBefore);

    std::printf("the comment in exported files\n");
    check(exportComment() == ExportComment{} && settings->commentExampleText()
              == QStringLiteral("For example: Edited with FLX Film Lab. Film profile: Kodak Tri-X 400; camera filter: Red, "
                                "Wratten 25; paper: Ilford Multigrade RC Deluxe"),
          QStringLiteral("the film, the filter and the paper, as the example says: %1").arg(settings->commentExampleText()));
    settings->chooseExportComment({true, true, false, true});
    check(exportComment() == ExportComment{true, true, false, true} && !appSettings().value("exportCommentPaper").toBool()
              && settings->commentExampleText().endsWith(QStringLiteral("camera filter: Red, Wratten 25")),
          QStringLiteral("the paper switched off, kept as the Mac keeps it: %1").arg(settings->commentExampleText()));
    settings->chooseExportComment({false, true, true, true});
    check(!appSettings().value("exportCommentEditedWith").toBool()
              && settings->commentExampleText()
                     == QStringLiteral("For example: Film profile: Kodak Tri-X 400; camera filter: Red, Wratten 25; paper: "
                                       "Ilford Multigrade RC Deluxe"),
          QStringLiteral("without the credit: %1").arg(settings->commentExampleText()));
    settings->chooseExportComment(ExportComment::none());
    check(settings->commentExampleText() == QStringLiteral("Nothing is written there."),
          QStringLiteral("all off: %1").arg(settings->commentExampleText()));
    settings->chooseExportComment({});

    std::printf("the monitor\n");
    const QString file = QDir(scratch).filePath(QStringLiteral("wide-gamut-monitor.icc"));
    qputenv("FLX_DISPLAY_PROFILE", file.toLocal8Bit());
    displaycolour::setCurrent(displaycolour::read(nullptr));
    settings->refresh();
    check(settings->monitorText().contains(QStringLiteral("A wide-gamut monitor")),
          QStringLiteral("says what the previews do: %1").arg(settings->monitorText()));
    qunsetenv("FLX_DISPLAY_PROFILE");
    displaycolour::setCurrent({});
    settings->refresh();
    check(settings->monitorText().contains(QStringLiteral("sRGB")), QStringLiteral("and on an sRGB monitor: %1")
                                                                         .arg(settings->monitorText()));

    settings->chooseTextSize(sizeBefore);
    if (namesBefore.isValid())
        appSettings().setValue("vocabulary", namesBefore);
    else
        appSettings().remove("vocabulary");
    settings->close();
}

// Settings' Export Folder (the Mac's ExportDestination): where Export and
// Export Selected first offer to save, the folder of the picture or clip, as
// before, or a folder of one's own while it is there.
void exportFolderChecks(MainWindow &window, const QString &scratch)
{
    std::printf("export folder in settings\n");
    SettingsDialog *settings = window.showSettings();
    if (!settings)
        return;
    appSettings().remove("exportDestination");
    appSettings().remove("exportDestinationFolder");
    settings->showPage(SettingsDialog::Page::Export);
    settings->refresh();
    const QString roll = QDir(scratch).filePath(QStringLiteral("Roll"));
    const QString own = QDir(scratch).filePath(QStringLiteral("Exports"));
    QDir().mkpath(own);
    check(exportDestination() == ExportDestination::PictureFolder && exportStartFolder(roll) == roll
              && !settings->exportFolderShown(),
          QStringLiteral("with nothing set, Export and Export Selected open in the picture's folder, as before"));
    settings->chooseExportFolder(own);
    settings->chooseExportDestination(ExportDestination::OwnFolder);
    QCoreApplication::processEvents();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-folder.png")));
    check(exportStartFolder(roll) == QDir::cleanPath(own) && settings->exportFolderShown()
              && settings->exportFolderText() == QDir::toNativeSeparators(QDir::cleanPath(own))
              && !settings->exportFolderMissingShown(),
          QStringLiteral("a folder of one's own: both open there, and Settings shows it: %1")
              .arg(settings->exportFolderText()));
    QDir(own).removeRecursively();
    settings->refresh();
    check(exportStartFolder(roll) == roll && settings->exportFolderMissingShown(),
          QStringLiteral("a folder of one's own that is not there gives way to the picture's, and Settings says so"));
    QDir().mkpath(own);
    settings->chooseExportDestination(ExportDestination::PictureFolder);
    check(exportStartFolder(roll) == roll && exportOwnFolder() == QDir::cleanPath(own) && !settings->exportFolderShown(),
          QStringLiteral("back to the picture's folder, the folder of one's own kept to come back to"));
    appSettings().remove("exportDestination");
    appSettings().remove("exportDestinationFolder");
    settings->refresh();
}

// The sub-folder exports go in (ExportSubfolder), through the dialogs Export
// and Export Selected open, Qt's own here: made for the dialog, gone again when
// it is cancelled, by the day the folder's first picture was shot, and by film.
void exportSubfolderChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                           const QString &clips, const QString &scratch)
{
    std::printf("the sub-folder exports go in\n");
    SettingsDialog *settings = window.showSettings();
    const QString roll = QDir(scratch).filePath(QStringLiteral("Subfolders/Christmas"));
    const QString exports = QDir(scratch).filePath(QStringLiteral("Subfolders/Exports"));
    const QString elsewhere = QDir(scratch).filePath(QStringLiteral("Subfolders/Elsewhere"));
    for (const QString &folder : {roll, exports, elsewhere})
        QDir().mkpath(folder);
    // two shot on one night in May, one in April and after them by name
    for (const auto &[from, to] : {std::pair("DSC_0280.NEF", "A.NEF"), std::pair("DSC_0336.NEF", "B.NEF"),
                                   std::pair("DSC_0086.NEF", "C.NEF")})
        if (!QFile::copy(QDir(pictures).filePath(QString::fromLatin1(from)), QDir(roll).filePath(QString::fromLatin1(to)))) {
            check(false, QStringLiteral("%1 in %2").arg(QString::fromLatin1(from), pictures));
            return;
        }
    using Part = SubfolderPart;
    const QStringList keys{"exportDestination", "exportDestinationFolder", "exportSubfolder", "exportSubfolderName",
                           "exportSubfolderDate", "exportSubfolderSeparator"};
    for (const QString &key : keys)
        appSettings().remove(key);
    const auto folders = [](const QString &folder) { return QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name); };

    // Settings' rows for it
    settings->showPage(SettingsDialog::Page::Export);
    settings->refresh();
    const bool plain = exportSubfolder() == ExportSubfolder{} && !settings->exportDateStyleShown()
                       && !settings->exportSubfolderNameShown() && !settings->exportSubfolderSeparatorShown()
                       && settings->exportSubfolderEditor()->shown().isEmpty()
                       && settings->exportSubfolderExample() == QStringLiteral("Christmas");
    settings->chooseExportFolder(exports);
    settings->chooseExportDestination(ExportDestination::OwnFolder);
    // its editor: a click on a part adds it
    SubfolderNameEditor *const editor = settings->exportSubfolderEditor();
    settings->show();
    const auto settle = [] { waitUntil([] { return false; }, 250); };
    settle();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-none.png")));
    editor->button(Part::Own)->click();
    const bool asksName = settings->exportSubfolderNameShown() && !settings->exportDateStyleShown();
    const QString unnamed = settings->exportSubfolderText();
    settings->chooseExportSubfolderName(QStringLiteral("Web"));
    const QString named = settings->exportSubfolderExample();
    // a piece by the mouse: from a point of its own to one of the name's, and
    // what is shown on the way
    const auto mouse = [](QWidget *w, QEvent::Type type, const QPoint &at) {
        QMouseEvent e(type, at, w->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(w, &e);
    };
    const auto drag = [&](Part part, const QPoint &to, const std::function<void()> &onTheWay = {}) {
        QWidget *const piece = editor->piece(part);
        const QPoint from = piece->geometry().topLeft() + QPoint(20, 11);
        mouse(piece, QEvent::MouseButtonPress, QPoint(20, 11));
        for (int i = 1; i <= 10; ++i) {
            mouse(piece, QEvent::MouseMove, piece->mapFromParent(from + (to - from) * i / 10));
            waitUntil([] { return false; }, 15);
        }
        if (onTheWay)
            onTheWay();
        mouse(piece, QEvent::MouseButtonRelease, piece->mapFromParent(to));
        settle();
    };
    const auto cross = [&](Part part) {
        QWidget *const piece = editor->piece(part);
        const QPoint at(piece->width() - 10, piece->height() / 2);
        mouse(piece, QEvent::MouseButtonPress, at);
        mouse(piece, QEvent::MouseButtonRelease, at);
        settle();
    };
    const auto key = [&](Part part, int which, Qt::KeyboardModifiers with = Qt::NoModifier) {
        QKeyEvent e(QEvent::KeyPress, which, with);
        QApplication::sendEvent(editor->piece(part), &e);
        settle();
    };
    QStringList steps;
    const auto step = [&] { steps << exportSubfolder().value(); };
    for (Part part : {Part::Model, Part::Film, Part::Make, Part::Shot})
        editor->button(part)->click();
    settle();
    step();
    QStringList making;
    drag(Part::Shot, QPoint(8, 17), [&] {
        making = editor->shown();
        settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-dragging.png")));
    });
    step();
    drag(Part::Shot, editor->piece(Part::Shot)->geometry().center() + QPoint(9, 0));     // let go where it was
    step();
    cross(Part::Own);
    step();
    key(Part::Film, Qt::Key_Delete);
    key(Part::Make, Qt::Key_Left, Qt::ControlModifier);
    step();
    drag(Part::Shot, editor->piece(Part::Model)->geometry().center() + QPoint(30, 0));
    step();
    QWidget *const held = editor->piece(Part::Shot);
    mouse(held, QEvent::MouseButtonPress, QPoint(20, 11));
    mouse(held, QEvent::MouseMove, QPoint(-140, 11));
    const QStringList away = editor->shown();
    key(Part::Shot, Qt::Key_Escape);                                                    // put back
    mouse(held, QEvent::MouseButtonRelease, QPoint(20, 11));
    const bool putBack = settings->isVisible() && away != editor->shown() && exportSubfolder().value() == steps.last();
    drag(Part::Shot, QPoint(8, 17));
    check(steps == QStringList({"name+model+film+make+shot", "shot+name+model+film+make", "shot+name+model+film+make",
                                "shot+model+film+make", "shot+make+model", "make+model+shot"})
              && making.value(0) == QStringLiteral("Date of first shot") && putBack && !editor->button(Part::Shot)->isEnabled()
              && editor->button(Part::Film)->isEnabled(),
          QStringLiteral("a click adds a part, a drag moves it, its cross or a key takes it out: %1; %2")
              .arg(steps.join(QStringLiteral(", ")), putBack ? QStringLiteral("Escape puts it back") : QStringLiteral("Escape does not")));
    // as tall as it needs at once, not once the rows gone are heard of
    const int height = settings->height();
    QCoreApplication::processEvents();
    settings->refresh();
    const bool fits = settings->height() == height;
    const QString cameraText = settings->exportSubfolderText(), cameraExample = settings->exportSubfolderExample();
    settle();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-subfolder.png")));
    check(editor->shown() == QStringList({"Date of first shot", "Camera brand", "Camera model"}) && exportSubfolder().value() == QStringLiteral("shot+make+model")
              && settings->exportSubfolderSeparatorShown() && !settings->exportSubfolderNameShown()
              && cameraExample == QDir::toNativeSeparators(QStringLiteral("Exports/20261224 Nikon Z f"))
              && cameraText.contains(QStringLiteral("for its own camera")),
          QStringLiteral("and what it comes to is shown: %1; %2").arg(cameraExample, cameraText));
    settings->chooseExportSubfolder({Part::Shot, Part::Last, Part::Make, Part::Model, Part::Film, Part::Source, Part::Own, Part::Exported});
    const int tallest = settings->height();
    QCoreApplication::processEvents();
    settings->refresh();
    const bool allFit = settings->height() == tallest;
    settings->showPage(SettingsDialog::Page::General);
    const int general = settings->height();
    settings->showPage(SettingsDialog::Page::Export);
    settle();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-all-parts.png")));
    drag(Part::Exported, QPoint(8, 17));       // from the last line to the first
    check(fits && allFit && editor->shown().size() == int(subfolderParts().size()) && editor->shown().front() == QStringLiteral("Date of export"),
          QStringLiteral("the window as tall as its rows need, %1 px, %2 px with every part, General %3 px")
              .arg(height).arg(tallest).arg(general));
    settings->chooseExportSubfolder({Part::Shot, Part::Source});
    check(plain && asksName && unnamed.startsWith(QStringLiteral("Until you type the text"))
              && named == QDir::toNativeSeparators(QStringLiteral("Exports/Web"))
              && settings->exportDateStyleShown() && !settings->exportSubfolderNameShown()
              && settings->exportSubfolderExample() == QDir::toNativeSeparators(QStringLiteral("Exports/20261224 Christmas")),
          QStringLiteral("none unless chosen in Settings, which asks for what its name needs: %1").arg(settings->exportSubfolderExample()));
    settings->hide();

    // What the dialog `ask` puts up opens in; then `answer`, or cancelled.
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    const auto dialog = [&](const std::function<void()> &ask, const std::function<void(QFileDialog *)> &answer = {}) {
        QString folder;
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, [&] {
            auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if (!d)
                return;
            watch.stop();
            folder = d->directory().absolutePath();
            if (answer)
                answer(d);
            else
                d->reject();
        });
        watch.start(20);
        ask();
        return QDir(folder).dirName();
    };
    const auto exportOne = [&] { window.exportDialog(); };
    const auto exportMany = [&] { window.exportSelectedDialog(); };

    window.setMode(MainWindow::Mode::Stills);
    window.openFile(roll);
    check(waitUntil([&] { return doc.canExport() && QFileInfo(doc.filePath()).fileName() == QStringLiteral("A.NEF"); }, 120000),
          QStringLiteral("the folder on screen"));
    const QString byDay = dialog(exportOne), again = dialog(exportOne), many = dialog(exportMany);
    settings->chooseExportDateStyle(QStringLiteral("DD.MM.YYYY"));
    const QString dotted = dialog(exportOne);
    settings->chooseExportDateStyle(exportDateStyles().front());
    settings->chooseExportSubfolder({Part::Shot});
    const QString day = dialog(exportOne);
    // from the first day to the last, the words between them one's own
    settings->chooseExportSubfolderName(QStringLiteral("to"));
    settings->chooseExportSubfolder({Part::Shot, Part::Own, Part::Last});
    const QString spanExample = settings->exportSubfolderExample(), span = dialog(exportOne);
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-export-span.png")));
    settings->chooseExportSubfolderName(QStringLiteral("Web"));
    std::vector<QString> files;
    for (const FolderBrowser::Item &item : doc.browser().items())
        files.push_back(item.path);
    const auto [firstShot, lastShot] = FolderBrowser::shotDays(files, FolderBrowser::Kind::Pictures);
    check(spanExample == QDir::toNativeSeparators(QStringLiteral("Exports/20261224 to 20261226")) && lastShot > firstShot
              && span == QStringLiteral("20260423 to ") + dayText(lastShot, exportDateStyles().front()),
          QStringLiteral("or from the first day to the last: %1").arg(span));
    settings->chooseExportSubfolder({Part::Exported});
    const QString today = dialog(exportOne);
    settings->chooseExportSubfolder({Part::Source});
    const QString source = dialog(exportOne);
    settings->chooseExportSubfolder({Part::Film});
    const QString film = dialog(exportOne);
    const QString filmName = QString::fromStdString(doc.filmPack() ? doc.filmPack()->name : "none");
    check(byDay == QStringLiteral("20260423 Christmas") && again == byDay && many == byDay
              && dotted == QStringLiteral("23.04.2026 Christmas") && day == QStringLiteral("20260423"),
          QStringLiteral("both dialogs open in the sub-folder, by the day the folder's first picture was shot: %1")
              .arg(QStringList({byDay, many, dotted, day}).join(QStringLiteral(", "))));
    check(today == dayText(QDate::currentDate(), exportDateStyles().front()) && source == QStringLiteral("Christmas") && film == filmName,
          QStringLiteral("or by today, the folder or the film: %1").arg(QStringList({today, source, film}).join(QStringLiteral(", "))));
    settings->chooseExportSubfolderSeparator(QStringLiteral("underscore"));
    settings->chooseExportSubfolder({Part::Make, Part::Model, Part::Film});
    const QString camera = dialog(exportOne);
    settings->chooseExportSubfolderSeparator(exportSubfolderSeparators().front());
    check(camera == QStringLiteral("Nikon_Z 7_") + filmName, QStringLiteral("or by several parts, the camera from the picture's file: %1").arg(camera));
    check(folders(exports).isEmpty(), QStringLiteral("cancelled, none of them stays: %1").arg(folders(exports).join(", ")));

    // saved there, and somewhere else after all
    window.chooseSize(0);
    ExportSize small;
    small.fullSize = false;
    small.longEdge = 200;
    setExportSize(small);
    settings->chooseExportSubfolder({Part::Shot});
    dialog(exportOne, [](QFileDialog *d) { QMetaObject::invokeMethod(d, "accept", Qt::QueuedConnection); });
    const bool wrote = waitUntil([&] { return !doc.isExporting(); }, 120000);
    const QStringList inDay = folders(QDir(exports).filePath(QStringLiteral("20260423")));
    check(wrote && inDay.size() == 1 && inDay[0].startsWith(QStringLiteral("A_")) && folders(exports) == QStringList("20260423"),
          QStringLiteral("saved there, it stays: %1").arg(inDay.join(", ")));
    settings->chooseExportSubfolder({Part::Own});
    bool wasThere = false;
    dialog(exportOne, [&](QFileDialog *d) {
        wasThere = folders(exports).contains(QStringLiteral("Web"));
        d->selectFile(QDir(elsewhere).filePath(QStringLiteral("print.") + d->nameFilters().value(0).section("*.", 1).chopped(1)));
        QMetaObject::invokeMethod(d, "accept", Qt::QueuedConnection);
    });
    const bool wroteElsewhere = waitUntil([&] { return !doc.isExporting(); }, 120000);
    waitUntil([&] { return !folders(exports).contains(QStringLiteral("Web")); }, 2000);
    check(wasThere && wroteElsewhere && folders(elsewhere).size() == 1 && folders(exports) == QStringList("20260423"),
          QStringLiteral("saved elsewhere, the empty one goes: %1; %2").arg(folders(exports).join(", "), folders(elsewhere).join(", ")));

    // Export Selected, by film: each into its own film's
    settings->chooseExportSubfolder({Part::Film});
    doc.selectFilm("kodak_portra_400");
    const std::vector<FolderBrowser::Item> items = doc.browser().items();
    doc.open(items[2].path);
    waitUntil([&] { return doc.canExport() && doc.filePath() == items[2].path; }, 120000);
    doc.selectFilm("kodak_tri_x_400");
    doc.browser().setSelection({items[0].path, items[2].path});
    QString caption;
    const QString opensIn = dialog(exportMany, [&](QFileDialog *d) {
        caption = d->windowTitle();
        QMetaObject::invokeMethod(d, "accept", Qt::QueuedConnection);
    });
    const bool batch = waitUntil([&] { return !doc.browser().batch(); }, 300000);
    const QStringList portra = folders(QDir(exports).filePath(QStringLiteral("Kodak Portra 400")));
    const QStringList triX = folders(QDir(exports).filePath(QStringLiteral("Kodak Tri-X 400")));
    check(batch && opensIn == QStringLiteral("Exports") && caption.endsWith(QStringLiteral("to sub-folders by film in"))
              && portra.size() == 1 && portra[0].startsWith(QStringLiteral("A_KodakPortra400"))
              && triX.size() == 1 && triX[0].startsWith(QStringLiteral("C_KodakTri-X400")) && folders(exports).size() == 3,
          QStringLiteral("Export Selected puts each into its film's: %1; %2").arg(portra.join(", "), triX.join(", ")));
    // by camera and day; the day read before, a camera from each file
    settings->chooseExportSubfolder({Part::Shot, Part::Make, Part::Model});
    const QStringList before = folders(exports);
    dialog(exportMany, [&](QFileDialog *d) {
        caption = d->windowTitle();
        QMetaObject::invokeMethod(d, "accept", Qt::QueuedConnection);
    });
    const bool byCamera = waitUntil([&] { return !doc.browser().batch(); }, 300000);
    const QStringList inCamera = folders(QDir(exports).filePath(QStringLiteral("20260423 Nikon Z 7")));
    check(byCamera && caption.endsWith(QStringLiteral("to sub-folders by camera in")) && inCamera.size() == 2
              && folders(exports).size() == before.size() + 1,
          QStringLiteral("or its camera's, with the day: %1").arg(inCamera.join(", ")));

    // a clip's, by when its folder's first was taken
    if (!clips.isEmpty()) {
        settings->chooseExportSubfolder({Part::Shot, Part::Source});
        window.setMode(MainWindow::Mode::Motion);
        window.openFile(clips);
        // its first clip on screen, no longer an earlier folder's
        waitUntil([&] { return motion.clip().has_value()
                               && duplicates::folder(motion.clipPath()) == FolderBrowser::canonical(clips); }, 60000);
        std::vector<QString> all;
        for (const FolderBrowser::Item &item : motion.browser().items())
            all.push_back(item.path);
        const QDate first = FolderBrowser::shotDays(all, FolderBrowser::Kind::Clips).first;
        const QString clipOne = dialog(exportOne), clipMany = dialog(exportMany);
        const QString expected = dayText(first, exportDateStyles().front()) + QLatin1Char(' ') + QDir(clips).dirName();
        check(first.isValid() && clipOne == expected && clipMany == expected && folders(exports).size() == before.size() + 1,
              QStringLiteral("in Motion, by its folder's first clip: %1").arg(clipOne));
        // each clip's camera, from what QuickTime, Nikon or an EXIF block says
        QStringList cameras;
        for (const QString &path : all) {
            const ExportCamera c = ExportCamera::ofClip(path, readClipInfo(path.toStdString()).camera);
            cameras << QStringLiteral("%1: %2|%3").arg(QFileInfo(path).fileName(), c.brand, c.model);
        }
        const auto says = [&](const char *name, const char *camera) {
            return std::none_of(all.begin(), all.end(), [&](const QString &p) { return QFileInfo(p).fileName() == QLatin1String(name); })
                   || cameras.contains(QStringLiteral("%1: %2").arg(QLatin1String(name), QLatin1String(camera)));
        };
        check(says("DSC_4548.MOV", "Nikon|Z f") && says("P1018651.MOV", "Panasonic|DC-S1H"),
              QStringLiteral("a clip's camera: %1").arg(cameras.join(QStringLiteral(", "))));
        window.setMode(MainWindow::Mode::Stills);
    }
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);
    for (const QString &key : keys)
        appSettings().remove(key);
    window.chooseSize(0);
    settings->refresh();
}

// Settings' Films tab (FilmSettings): every film ticked or not, in the Film
// menu's groups; a film left out leaves the Stills and Motion menus, but not
// while a picture uses it; a group hidden and every film shown again. The
// setting is put back as it was.
void filmSettingsChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &scratch)
{
    std::printf("films in settings\n");
    const std::string before = hiddenFilms();
    const std::vector<PackIndexEntry> &all = doc.packs().filmEntries();
    SettingsDialog *settings = window.showSettings();
    if (!settings)
        return;
    setHiddenFilms({});
    settings->showPage(SettingsDialog::Page::Films);
    QCoreApplication::processEvents();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-films.png")));
    const auto boxes = settings->findChildren<QCheckBox *>();
    int ticked = 0;
    for (QCheckBox *b : boxes)
        ticked += b->isChecked() ? 1 : 0;
    check(int(boxes.size()) == int(all.size()) && ticked == int(all.size())
              && settings->filmsShownText() == QStringLiteral("%1 of %1 films shown").arg(all.size()),
          QStringLiteral("the Films tab ticks every film: %1 boxes, %2").arg(boxes.size()).arg(settings->filmsShownText()));

    // the film menus: the Stills inspector's, and Motion's
    auto filmPicker = [](QWidget *inspector) -> StockPicker * {
        for (StockPicker *p : inspector->findChildren<StockPicker *>())
            for (const std::string &stock : p->listed())
                if (stock == "kodak_portra_400" || stock == "kodak_tri_x_400")
                    return p;
        return nullptr;
    };
    const auto stillsInspectors = window.findChildren<Inspector *>();
    const auto motionInspectors = window.findChildren<MotionInspector *>();
    StockPicker *stills = stillsInspectors.isEmpty() ? nullptr : filmPicker(stillsInspectors.first());
    StockPicker *clips = motionInspectors.isEmpty() ? nullptr : filmPicker(motionInspectors.first());
    if (!stills || !clips) {
        check(false, QStringLiteral("the Stills and Motion film menus are there"));
        return;
    }
    auto lists = [](StockPicker *p, const std::string &stock) {
        const std::vector<std::string> s = p->listed();
        return std::find(s.begin(), s.end(), stock) != s.end();
    };
    const std::string film = doc.recipe().filmStock;
    std::vector<std::string> hide;
    for (const std::string stock : {"kodak_vision3_500t", "agfa_apx_25", "fujifilm_neopan_1600"})
        if (stock != film && stock != motion.look().recipe.filmStock)
            hide.push_back(stock);
    for (const std::string &stock : hide)
        settings->chooseFilmShown(stock, false);
    QCoreApplication::processEvents();
    bool gone = true;
    for (const std::string &stock : hide)
        gone = gone && !lists(stills, stock) && !lists(clips, stock);
    check(gone && stills->listed().size() == all.size() - hide.size() && clips->listed().size() == all.size() - hide.size(),
          QStringLiteral("%1 films left out: Stills lists %2, Motion %3 of %4; %5")
              .arg(hide.size()).arg(stills->listed().size()).arg(clips->listed().size()).arg(all.size())
              .arg(settings->filmsShownText()));
    check(appSettings().value(filmmenu::kHiddenKey).toString().toStdString() == filmmenu::stored(std::set<std::string>(hide.begin(), hide.end())),
          QStringLiteral("kept as the Mac keeps them: %1").arg(appSettings().value(filmmenu::kHiddenKey).toString()));
    bool unticked = true;
    for (QCheckBox *b : boxes)
        if (b->text() == QStringLiteral("Agfa APX 25"))
            unticked = !b->isChecked();
    check(unticked, QStringLiteral("APX 25's box is unticked"));

    doc.selectFilm("agfa_apx_25");
    QCoreApplication::processEvents();
    const bool inUse = lists(stills, "agfa_apx_25") && stills->current().toString() == QStringLiteral("agfa_apx_25");
    doc.selectFilm(film);
    QCoreApplication::processEvents();
    check(inUse && !lists(stills, "agfa_apx_25"), QStringLiteral("a hidden film in use stays in the menu, and leaves it after"));

    settings->chooseGroupShown("Motion picture", false);
    QCoreApplication::processEvents();
    int motionFilms = 0;
    for (const StockGroup &g : stockGroups(all, true))
        if (g.title == "Motion picture")
            motionFilms = int(g.entries.size());
    bool noMotion = true;
    for (const StockGroup &g : stockGroups(all, true))
        if (g.title == "Motion picture")
            for (const PackIndexEntry &e : g.entries)
                noMotion = noMotion && (!lists(clips, e.stock) || e.stock == motion.look().recipe.filmStock);
    check(noMotion && motionFilms > 5, QStringLiteral("Hide All leaves a group's %1 films out").arg(motionFilms));
    settings->chooseGroupShown({}, true);
    QCoreApplication::processEvents();
    check(stills->listed().size() == all.size() && clips->listed().size() == all.size()
              && !appSettings().contains(filmmenu::kHiddenKey),
          QStringLiteral("Show All lists every film again and leaves no setting"));

    setHiddenFilms(before);
    settings->showPage(SettingsDialog::Page::General);
    settings->close();
    window.findChildren<Inspector *>().first()->listFilms();
    window.findChildren<MotionInspector *>().first()->listFilms();
}

// Settings' Film & Paper tab (the Mac's 6a6e290): the default film and paper,
// what a picture with no settings of its own opens with, and how the paper
// follows a change of film, through the Stills and Motion documents as the
// pickers change film and paper, the paper last used with each kind shared
// between them.
void filmAndPaperChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                        const QString &scratch)
{
    std::printf("film and paper in settings\n");
    SettingsDialog *settings = window.showSettings();
    if (!settings)
        return;
    const char *keys[] = {"newPictures", "defaultFilm", "defaultPaper", kPaperRuleKey, kPapersByKindKey};
    // from no setting at all, as a first launch has it
    for (const char *key : keys)
        appSettings().remove(key);
    settings->showPage(SettingsDialog::Page::FilmAndPaper);
    QCoreApplication::processEvents();
    settings->grab().save(QDir(scratch).filePath(QStringLiteral("settings-film-paper.png")));
    check(newPictures() == NewPictures::CarryLook && paperRule() == PaperRule::StaysWithKind
              && settings->shownDefaultFilm() == "kodak_portra_400"
              && settings->shownDefaultPaper() == "kodak_portra_endura" && settings->defaultPaperShown(),
          QStringLiteral("with nothing set: the look of the picture before, Portra 400 on its paper, the paper "
                         "staying with its kind"));
    settings->chooseDefaultFilm("kodak_tri_x_400");
    check(defaultFilmSetting() == "kodak_tri_x_400" && defaultPaperSetting() == "ilford_multigrade_rc_deluxe"
              && settings->shownDefaultPaper() == "ilford_multigrade_rc_deluxe",
          QStringLiteral("a default film brings its own paper: %1").arg(QString::fromStdString(defaultPaperSetting())));
    settings->chooseDefaultFilm("fujifilm_provia_100f");
    check(!settings->defaultPaperShown(), QStringLiteral("a default slide has no paper to choose"));
    settings->chooseDefaultFilm("kodak_tri_x_400");
    settings->chooseDefaultPaper("kodak_portra_endura");
    check(defaultPaperSetting() == "kodak_portra_endura" && settings->defaultPaperShown(),
          QStringLiteral("and the paper can then be another"));
    settings->chooseDefaultPaper("ilford_multigrade_rc_deluxe");

    std::printf("the paper as the film changes, in Stills and Motion\n");
    settings->choosePaperRule(PaperRule::FollowsFilm);
    doc.selectFilm("kodak_portra_400");
    doc.selectPaper("kodak_portra_endura");
    doc.selectFilm("kodak_gold_200");
    check(paperRule() == PaperRule::FollowsFilm && doc.recipe().printStock == "kodak_ektacolor_edge",
          QStringLiteral("following the film, Gold 200 brings its own paper: %1")
              .arg(QString::fromStdString(doc.recipe().printStock)));
    settings->choosePaperRule(PaperRule::StaysWithKind);
    doc.selectPaper("kodak_portra_endura");
    doc.selectFilm("kodak_portra_400");
    check(doc.recipe().printStock == "kodak_portra_endura",
          QStringLiteral("staying with the kind, Portra 400 keeps the paper Gold 200 was on"));
    motion.selectFilm("kodak_vision3_250d");
    motion.selectPaper("kodak_2393");
    motion.selectFilm("kodak_vision3_500t");
    check(motion.look().recipe.printStock == "kodak_2393",
          QStringLiteral("in Motion, another motion picture film keeps the print film chosen: %1")
              .arg(QString::fromStdString(motion.look().recipe.printStock)));
    doc.selectFilm("kodak_exr_200t");
    check(doc.recipe().printStock == "kodak_2393",
          QStringLiteral("and Stills brings back the print film Motion last used: %1")
              .arg(QString::fromStdString(doc.recipe().printStock)));

    std::printf("new pictures: the look before, or the default film and paper\n");
    // two pictures with no settings of their own: copies under new names
    const QString dir = QDir(scratch).filePath(QStringLiteral("New pictures"));
    QDir().mkpath(dir);
    QStringList fresh;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures)) {
        if (fresh.size() == 2)
            break;
        if (QFileInfo(item.path).suffix().compare(QStringLiteral("nef"), Qt::CaseInsensitive) != 0)
            continue;
        const QString to = QDir(dir).filePath(QStringLiteral("New %1.NEF").arg(fresh.size() + 1));
        QFile::copy(item.path, to);
        fresh << FolderBrowser::canonical(to);
    }
    auto opened = [&](const QString &path) {
        doc.open(path);
        return waitUntil([&] {
            return doc.filePath() == path && doc.hasImage() && !doc.isDecoding() && !doc.isRendering()
                   && !doc.displayImage().isNull();
        }, 60000);
    };
    if (fresh.size() < 2 || doc.filePath().isEmpty()) {
        check(false, QStringLiteral("a picture on screen and two RAW files to open afresh from %1").arg(pictures));
    } else {
        const std::string before = doc.recipe().filmStock;
        settings->chooseNewPictures(NewPictures::CarryLook);
        check(opened(fresh[0]) && doc.recipe().filmStock == before,
              QStringLiteral("the look of the picture before: %1").arg(QString::fromStdString(doc.recipe().filmStock)));
        settings->chooseNewPictures(NewPictures::DefaultStocks);
        check(opened(fresh[1]) && doc.recipe().filmStock == "kodak_tri_x_400"
                  && doc.recipe().printStock == "ilford_multigrade_rc_deluxe",
              QStringLiteral("set to the defaults, the default film and paper: %1 on %2")
                  .arg(QString::fromStdString(doc.recipe().filmStock), QString::fromStdString(doc.recipe().printStock)));
    }

    for (const char *key : keys)
        appSettings().remove(key);
    settings->showPage(SettingsDialog::Page::General);
    settings->close();
}

} // namespace

// A folder lists its RAW files, which the film is made from, and not the
// JPEGs and TIFFs beside them (the Mac's rawOnlyListing): a user's folder of
// NEFs with Photoshop TIFFs beside them stuck at "decoding…" (2.0.0). The
// listing goes by file type, so empty files stand in for the pictures.
void listingChecks(const QString &scratch)
{
    std::printf("a folder lists its RAW files only\n");
    const QString dir = QDir(scratch).filePath(QStringLiteral("mixed"));
    QDir().mkpath(dir);
    for (const char *name : {"Z9Z_0486.NEF", "Z9Z_0486-Edit.tif", "R0000320.DNG", "export.jpg", "DSC00012.ARW",
                             "scan.png", "IMG_0001.CR3", "DSCF1234.RAF", "notes.txt"}) {
        QFile file(QDir(dir).filePath(QString::fromLatin1(name)));
        if (!file.open(QIODevice::WriteOnly))
            check(false, QStringLiteral("could not write %1").arg(file.fileName()));
    }
    QStringList listed;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(dir, FolderBrowser::Kind::Pictures))
        listed << item.name();
    check(listed == QStringList({"DSC00012.ARW", "DSCF1234.RAF", "IMG_0001.CR3", "R0000320.DNG", "Z9Z_0486.NEF"}),
          QStringLiteral("the NEF, DNG, ARW, CR3 and RAF, not the TIFF, JPEG or PNG: %1").arg(listed.join(", ")));
}

// Sorting a folder (FolderBrowser::Order, tests/app's folderOrder): by file
// name, or by the date shot, as LibRaw reads it, ties by name; one order for
// both halves and every menu that shows it, kept. In a folder whose name has
// a letter outside ASCII, which Windows' narrow file calls misread. The
// clips' dates are the creation times AVFoundation reads on the Mac.
void orderChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                 const QString &clips, const QString &scratch)
{
    using Kind = FolderBrowser::Kind;
    using Order = FolderBrowser::Order;
    std::printf("sort a folder by the date shot\n");
    std::vector<QString> originals;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, Kind::Pictures))
        if (originals.size() < 4 && QFileInfo(item.path).suffix().compare(QStringLiteral("nef"), Qt::CaseInsensitive) == 0)
            originals.push_back(item.path);
    if (originals.size() < 4) {
        check(false, QStringLiteral("four NEFs to sort in %1").arg(pictures));
        return;
    }
    const std::map<QString, qint64> dates = FolderBrowser::shotDates(originals, Kind::Pictures);
    // the test pictures' DateTimeOriginal, as macOS's ImageIO reads it: the
    // camera's clock, here local time as LibRaw reads it
    const std::map<QString, QDateTime> known{
        {QStringLiteral("DSC_0036.NEF"), QDateTime(QDate(2025, 11, 25), QTime(11, 45, 6))},
        {QStringLiteral("DSC_0086.NEF"), QDateTime(QDate(2026, 4, 23), QTime(22, 11, 3))},
        {QStringLiteral("DSC_0280.NEF"), QDateTime(QDate(2026, 5, 3), QTime(3, 32, 53))},
        {QStringLiteral("DSC_0336.NEF"), QDateTime(QDate(2026, 5, 3), QTime(5, 26, 4))}};
    QStringList read, wrong;
    for (const QString &path : originals) {
        const QString name = QFileInfo(path).fileName();
        const QDateTime when = QDateTime::fromSecsSinceEpoch(dates.at(path));
        read << QStringLiteral("%1 %2").arg(name, when.toString(Qt::ISODate));
        if (known.count(name) && known.at(name) != when)
            wrong << name;
    }
    check(wrong.isEmpty(), QStringLiteral("each picture's date and time as the camera wrote them: %1").arg(read.join(", ")));

    // named against the order they were shot in, the last shot first
    std::vector<QString> byDate = originals;
    std::stable_sort(byDate.begin(), byDate.end(), [&](const QString &a, const QString &b) { return dates.at(a) < dates.at(b); });
    const QString folder = QDir(scratch).filePath(QStringLiteral("Ausfl\u00FCge \u00E9t\u00E9"));
    QDir().mkpath(folder);
    const QStringList letters{"A", "B", "C", "D"};
    std::map<QString, QString> copyOf;              // the copy's name: the picture it is
    for (int i = 0; i < 4; ++i) {
        // copied in the order of their names, so their files' own dates go by name
        const QString name = letters[i] + QStringLiteral(".NEF");
        QFile::copy(byDate[size_t(3 - i)], QDir(folder).filePath(name));
        copyOf[name] = byDate[size_t(3 - i)];
    }
    std::vector<QString> copies;
    for (const QString &name : letters)
        copies.push_back(FolderBrowser::canonical(QDir(folder).filePath(name + QStringLiteral(".NEF"))));
    const std::map<QString, qint64> copied = FolderBrowser::shotDates(copies, Kind::Pictures);
    bool same = true;
    for (const QString &path : copies)
        same = same && copied.at(path) == dates.at(copyOf.at(QFileInfo(path).fileName()));
    check(same, QStringLiteral("read the same in a folder named %1").arg(QFileInfo(folder).fileName()));
    RawMosaic there, here;
    readMetadataWithLibRaw(copies[0].toStdString(), there);
    readMetadataWithLibRaw(copyOf.at(QStringLiteral("A.NEF")).toStdString(), here);
    check(here.exposure.iso > 0 && there.exposure.iso == here.exposure.iso && there.orientation == here.orientation
              && there.lensModel == here.lensModel,
          QStringLiteral("and the rest of what the camera wrote, its ISO %1 there, %2 here")
              .arg(there.exposure.iso).arg(here.exposure.iso));

    const bool stored = foldersByDateShot();
    doc.browser().setOrder(Order::Name);
    window.openFile(folder);
    check(names(doc.browser().items()) == QStringList({"A.NEF", "B.NEF", "C.NEF", "D.NEF"}),
          QStringLiteral("by file name: %1").arg(names(doc.browser().items()).join(", ")));
    // every menu that shows the order: both sidebars' and the View menu's
    auto ticked = [&](const QString &text) {
        int on = 0, all = 0;
        for (QAction *action : window.findChildren<QAction *>())
            if (action->text() == text) {
                ++all;
                on += action->isChecked();
            }
        return all >= 3 && on == all;
    };
    check(ticked(QStringLiteral("&File Name")), QStringLiteral("File Name ticked in the sidebars' menus and the View menu"));
    doc.browser().setOrder(Order::DateShot);
    check(names(doc.browser().items()) == QStringList({"D.NEF", "C.NEF", "B.NEF", "A.NEF"}),
          QStringLiteral("by the date shot, the first shot first: %1").arg(names(doc.browser().items()).join(", ")));
    check(motion.browser().order() == Order::DateShot && foldersByDateShot() && ticked(QStringLiteral("&Date Shot")),
          QStringLiteral("for the clips too, kept, and ticked in every menu"));
    const QString d = copies[3], c = copies[2];
    check(doc.browser().neighbour(d, 1) == std::optional<QString>(c),
          QStringLiteral("Next in Folder goes by the date"));
    doc.browser().setOrder(Order::Name);
    check(names(doc.browser().items()) == QStringList({"A.NEF", "B.NEF", "C.NEF", "D.NEF"}) && !foldersByDateShot()
              && motion.browser().order() == Order::Name,
          QStringLiteral("and back by file name"));
    doc.browser().setOrder(stored ? Order::DateShot : Order::Name);
    waitUntil([&] { return !doc.isDecoding() && !doc.isRendering(); }, 60000);

    std::printf("a clip's date\n");
    const std::map<QString, QDateTime> clipDates{
        {QStringLiteral("A001_10221746_C282.mov"), QDateTime(QDate(2026, 10, 22), QTime(15, 46, 20), QTimeZone::UTC)},
        {QStringLiteral("A001_10221747_C283.mov"), QDateTime(QDate(2026, 10, 22), QTime(15, 47, 4), QTimeZone::UTC)}};
    if (!clips.isEmpty()) {
        QStringList found;
        int matched = 0;
        for (const FolderBrowser::Item &item : FolderBrowser::listing(clips, Kind::Clips)) {
            const std::optional<qint64> made = FolderBrowser::movieDate(item.path);
            found << QStringLiteral("%1 %2").arg(item.name(), made ? QDateTime::fromSecsSinceEpoch(*made, QTimeZone::UTC)
                                                                          .toString(Qt::ISODate)
                                                                    : QStringLiteral("none"));
            if (clipDates.count(item.name()) && made && *made == clipDates.at(item.name()).toSecsSinceEpoch())
                ++matched;
        }
        check(matched == 2, QStringLiteral("from its movie header, as AVFoundation reads it: %1").arg(found.join(", ")));
        // the smallest clip in a folder named as the pictures' was: its date,
        // and its log tag, which its own boxes carry
        const std::vector<FolderBrowser::Item> all = FolderBrowser::listing(clips, Kind::Clips);
        if (!all.empty()) {
            const FolderBrowser::Item smallest = *std::min_element(
                all.begin(), all.end(), [](const auto &a, const auto &b) { return a.size < b.size; });
            const QString reels = QDir(scratch).filePath(QStringLiteral("Clips \u00E9t\u00E9"));
            QDir().mkpath(reels);
            const QString there = QDir(reels).filePath(smallest.name());
            QFile::copy(smallest.path, there);
            const ClipInfo here = readClipInfo(smallest.path.toStdString()), away = readClipInfo(there.toStdString());
            check(!here.camera.logTransfer.empty() && away.camera.logTransfer == here.camera.logTransfer
                      && away.camera.make == here.camera.make && FolderBrowser::movieDate(there) == FolderBrowser::movieDate(smallest.path),
                  QStringLiteral("and in a folder named %1, its date and its log tag, %2")
                      .arg(QFileInfo(reels).fileName(), QString::fromStdString(away.camera.logTransfer)));
        }
    }
    const QString note = QDir(folder).filePath(QStringLiteral("notes.mov"));
    QFile file(note);
    if (file.open(QIODevice::WriteOnly))
        file.write("not a movie");
    file.close();
    const std::map<QString, qint64> noted = FolderBrowser::shotDates({note}, Kind::Clips);
    check(!FolderBrowser::movieDate(note) && std::abs(noted.at(note) - QDateTime::currentSecsSinceEpoch()) < 600,
          QStringLiteral("and a file with none goes by when it was made"));
}

// Duplicates (Duplicates.h, tests/app's duplicates): a second edit of a
// picture, listed right after it, with settings, a flag and a history of its
// own and no second file; its sidecar A.NEF.2.flx; its export named apart;
// deleted, it stays deleted; and a clip's.
void duplicateChecks(Document &doc, MotionDocument &motion, const QString &pictures, const QString &clips,
                     const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("duplicates\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Duplicates"));
    QDir().mkpath(roll);
    QStringList copied;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures)) {
        if (copied.size() == 2)
            break;
        QFile::copy(item.path, QDir(roll).filePath(item.name()));
        copied << item.name();
    }
    if (copied.size() < 2) {
        check(false, QStringLiteral("two RAW files to duplicate in %1").arg(pictures));
        return;
    }
    auto names = [&] {
        QStringList out;
        for (const FolderBrowser::Item &item : doc.browser().items())
            out << item.name();
        return out;
    };
    auto settled = [&] {
        return waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering(); }, 60000);
    };
    const bool sidecarsBefore = doc.browser().savesSidecars();
    doc.browser().setSavesSidecars(true);
    doc.openFolder(roll);
    settled();
    const QString a = doc.browser().items().front().path, a2 = duplicates::of(a, 2), a3 = duplicates::of(a, 3);
    Recipe recipe = doc.recipe();
    recipe.autoExposure = false;
    recipe.exposureEV = 0.5;
    doc.setRecipe(recipe);
    settled();
    doc.flagSelection(Flag::Pick);
    doc.duplicate();
    check(settled() && doc.filePath() == a2 && names() == QStringList({copied[0], copied[0] + " 2", copied[1]})
              && doc.recipe().exposureEV == 0.5 && doc.browser().flag(a2) == Flag::Pick
              && doc.browser().selection() == std::set<QString>{a2} && !doc.history().undoName(),
          QStringLiteral("Duplicate lists %1 2 after %1 with its settings and flag, and opens it: %2")
              .arg(copied[0], names().join(", ")));
    recipe = doc.recipe();
    recipe.exposureEV = -0.5;
    doc.setRecipe(recipe);
    settled();
    doc.flagSelection(std::nullopt);
    const bool recorded = waitUntil([&] {
        const auto r = doc.library().record(a2);
        return r && r->edits && r->edits->recipe.exposureEV == -0.5;
    }, 5000);
    doc.library().finishWriting();
    const auto own = doc.library().record(a);
    check(recorded && own && own->edits && own->edits->recipe.exposureEV == 0.5 && doc.browser().flag(a) == Flag::Pick
              && !doc.browser().flag(a2),
          QStringLiteral("the duplicate keeps settings and a flag of its own, the file its own"));
    const auto sidecar2 = ImageLibrary::readSidecar(a + QStringLiteral(".2.flx"));
    check(sidecar2 && sidecar2->edits && sidecar2->edits->recipe.exposureEV == -0.5,
          QStringLiteral("its settings in %1.2.flx beside %1.flx, which stays the file's").arg(copied[0]));
    doc.open(a);
    check(settled() && doc.filePath() == a && doc.recipe().exposureEV == 0.5, QStringLiteral("the file opens with its own settings"));
    doc.showNeighbour(1);
    check(settled() && doc.filePath() == a2 && doc.recipe().exposureEV == -0.5 && doc.history().undoName(),
          QStringLiteral("Next in Folder steps to the duplicate, its own history with it"));
    doc.duplicate();
    check(settled() && doc.filePath() == a3 && names() == QStringList({copied[0], copied[0] + " 2", copied[0] + " 3", copied[1]}),
          QStringLiteral("a duplicate of a duplicate is %1 3: %2").arg(copied[0], names().join(", ")));

    const QString out = QDir(scratch).filePath(QStringLiteral("Duplicate prints"));
    QDir().mkpath(out);
    doc.browser().setSelection({a, a2, a3});
    doc.exportSelected(out, ExportFormat::Jpeg, 160);
    const bool batch = waitUntil([&] { return !doc.browser().batch(); }, 300000);
    const QStringList made = QDir(out).entryList(QDir::Files, QDir::Name);
    const QString stem = QFileInfo(a).completeBaseName();
    auto starting = [&](const QString &start) {
        return std::count_if(made.begin(), made.end(), [&](const QString &n) { return n.startsWith(start); });
    };
    check(batch && made.size() == 3 && starting(stem + "_") == 1 && starting(stem + "-2_") == 1 && starting(stem + "-3_") == 1,
          QStringLiteral("each printed apart, the duplicates' names numbered: %1").arg(made.join(", ")));

    ImageLibrary elsewhere(QDir(scratch).filePath(QStringLiteral("Library elsewhere")));
    std::vector<std::pair<QString, qint64>> files;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(roll, FolderBrowser::Kind::Pictures))
        files.emplace_back(item.path, item.size);
    const auto found = elsewhere.load(roll, files);
    check(found.count(a2) && found.count(a3) && found.at(a2).edits && found.at(a2).edits->recipe.exposureEV == -0.5,
          QStringLiteral("found from their sidecars alone, as on another PC or the Mac"));

    doc.deleteDuplicates({a2, doc.browser().items().back().path});
    doc.library().finishWriting();
    const auto removed = ImageLibrary::readSidecar(a + QStringLiteral(".2.flx"));
    check(names() == QStringList({copied[0], copied[0] + " 3", copied[1]}) && doc.library().record(a2)
              && doc.library().record(a2)->removed && removed && removed->removed && QFileInfo::exists(a)
              && doc.library().nextDuplicateNumber(a) == 4,
          QStringLiteral("Delete Duplicate takes %1 2 alone, never a file, and its number is not taken again: %2")
              .arg(copied[0], names().join(", ")));
    doc.open(a3);
    settled();
    doc.deleteDuplicates({a3});
    check(settled() && doc.filePath() == a && names() == QStringList({copied[0], copied[1]})
              && doc.recipe().exposureEV == 0.5,
          QStringLiteral("a duplicate on screen deleted gives way to its file"));
    doc.browser().setSavesSidecars(sidecarsBefore);

    if (clips.isEmpty())
        return;
    std::printf("duplicates of a clip\n");
    const std::vector<FolderBrowser::Item> all = FolderBrowser::listing(clips, FolderBrowser::Kind::Clips);
    if (all.empty())
        return;
    const FolderBrowser::Item smallest = *std::min_element(
        all.begin(), all.end(), [](const auto &x, const auto &y) { return x.size < y.size; });
    const QString reels = QDir(scratch).filePath(QStringLiteral("Duplicate clips"));
    QDir().mkpath(reels);
    QFile::copy(smallest.path, QDir(reels).filePath(smallest.name()));
    motion.openFolder(reels);
    waitUntil([&] { return !motion.clipPath().isEmpty() && !motion.isOpening(); }, 60000);
    const QString clip = motion.clipPath(), clip2 = duplicates::of(clip, 2);
    motion.duplicate();
    const bool opened = waitUntil([&] { return motion.clipPath() == clip2 && !motion.isOpening(); }, 60000);
    QStringList clipNames;
    for (const FolderBrowser::Item &item : motion.browser().items())
        clipNames << item.name();
    check(opened && clipNames == QStringList({smallest.name(), smallest.name() + " 2"}),
          QStringLiteral("Duplicate lists the clip's duplicate after it and plays it: %1").arg(clipNames.join(", ")));
    if (motion.clip() && motion.clip()->hasAudio && !QMediaDevices::defaultAudioOutput().isNull()) {
        motion.setMuted(true);
        motion.play();
        const bool heard = waitUntil([&] { return motion.soundHanded() > 0; }, 5000);
        motion.pause();
        motion.setMuted(false);
        check(heard, QStringLiteral("with its file's sound"));
    }
    motion.deleteDuplicates({clip2});
    check(waitUntil([&] { return motion.clipPath() == clip && !motion.isOpening(); }, 60000)
              && motion.browser().items().size() == 1,
          QStringLiteral("deleted, its clip comes back on screen"));
}

// The keys' place when the filter leaves out the picture they were on: X under
// No Rejects, then an arrow, went to the first picture of the folder.
void placeChecks(MainWindow &window, Document &doc, const QString &pictures, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("the keys' place under a filter\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Places"));
    QDir().mkpath(roll);
    // three to open, and more that are only listed
    QStringList made;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (made.size() < 3 && QFileInfo(item.path).suffix().compare(QStringLiteral("nef"), Qt::CaseInsensitive) == 0) {
            made << QStringLiteral("P%1.NEF").arg(made.size(), 2, 10, QLatin1Char('0'));
            QFile::copy(item.path, QDir(roll).filePath(made.last()));
        }
    while (made.size() < 60) {
        made << QStringLiteral("P%1.NEF").arg(made.size(), 2, 10, QLatin1Char('0'));
        QFile file(QDir(roll).filePath(made.last()));
        if (file.open(QIODevice::WriteOnly))
            file.write("listed, never opened");
    }
    window.setMode(MainWindow::Mode::Stills);
    window.openFile(roll);
    auto settled = [&] {
        return waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering()
                                      && doc.browser().current() == doc.filePath(); }, 60000);
    };
    settled();
    auto path = [&](int n) { return FolderBrowser::canonical(QDir(roll).filePath(made[n])); };
    auto press = [](QWidget *on, int key) {
        QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(on, &down);
        QCoreApplication::processEvents();
    };
    doc.browser().setFilter(FolderBrowser::Filter::WithoutRejects);

    // the sidebar: the picture on screen rejected stays on screen, and is moved from
    QWidget *sidebar = nullptr;
    for (FolderSidebar *s : window.findChildren<FolderSidebar *>())
        if (s->isVisibleTo(&window))
            sidebar = s->listViewport()->parentWidget();
    press(sidebar, Qt::Key_Down);
    settled();
    press(sidebar, Qt::Key_X);
    const bool stays = doc.filePath() == path(1) && doc.browser().flag(path(1)) == Flag::Reject;
    press(sidebar, Qt::Key_Down);
    settled();
    check(stays && doc.filePath() == path(2) && doc.browser().selection() == std::set<QString>{path(2)},
          QStringLiteral("in the sidebar, X then Down goes to the next picture: %1").arg(QFileInfo(doc.filePath()).fileName()));
    press(sidebar, Qt::Key_X);
    press(sidebar, Qt::Key_Up);
    settled();
    check(doc.filePath() == path(0), QStringLiteral("X then Up to the one before: %1").arg(QFileInfo(doc.filePath()).fileName()));
    press(sidebar, Qt::Key_X);
    doc.showNeighbour(-1);
    check(doc.filePath() == path(0), QStringLiteral("before the first there is none: it stays on screen"));
    doc.flagPaths({path(0), path(1), path(2)}, std::nullopt);

    window.setGridShown(true);
    FolderGrid *grid = window.grid(MainWindow::Mode::Stills);
    QCoreApplication::processEvents();
    QListView *list = grid->list();
    auto choose = [&](int n) {
        list->selectionModel()->setCurrentIndex(list->model()->index(n, 0), QItemSelectionModel::ClearAndSelect);
        QCoreApplication::processEvents();
    };
    auto on = [&](int n) { return grid->cursor() == path(n) && doc.browser().selection() == std::set<QString>{path(n)}; };
    choose(45);
    list->scrollTo(list->currentIndex());
    const int scrolled = list->verticalScrollBar()->value();
    press(list, Qt::Key_X);
    check(on(45) && scrolled > 0 && list->verticalScrollBar()->value() == scrolled,
          QStringLiteral("in the grid, X leaves the picture out, the grid scrolled where it was (%1 px)").arg(scrolled));
    QFocusEvent away(QEvent::FocusOut), back(QEvent::FocusIn);
    QCoreApplication::sendEvent(list, &away);
    QCoreApplication::sendEvent(list, &back);
    press(list, Qt::Key_U);
    check(on(45) && !doc.browser().flag(path(45)) && list->currentIndex().row() == 45,
          QStringLiteral("U brings it back, the window left and come back to"));
    press(list, Qt::Key_X);
    press(list, Qt::Key_Right);
    const bool right = on(46);
    press(list, Qt::Key_X);
    press(list, Qt::Key_Left);
    check(right && on(44), QStringLiteral("then Right goes to the next, Left to the one before: %1").arg(QFileInfo(grid->cursor()).fileName()));
    const int columns = list->viewport()->width() / std::max(1, list->visualRect(list->model()->index(0, 0)).width());
    press(list, Qt::Key_X);
    press(list, Qt::Key_Up);
    const bool up = on(44 - columns);
    choose(20);
    press(list, Qt::Key_X);
    press(list, Qt::Key_Down);
    check(up && on(21 + columns), QStringLiteral("Up and Down a row, straight above and below: %1").arg(QFileInfo(grid->cursor()).fileName()));
    choose(list->model()->rowCount() - 1);
    press(list, Qt::Key_X);
    press(list, Qt::Key_Right);
    check(on(58), QStringLiteral("after the last, the last one left: %1").arg(QFileInfo(grid->cursor()).fileName()));
    window.setGridShown(false);
    doc.browser().setFilter(FolderBrowser::Filter::All);
}

// Delete Rejected (Rejects.h, tests/app's deleteRejected): the folder's
// rejects to the Recycle Bin, asked first, through the grid's and the
// sidebar's own buttons and the message boxes they show. A folder of the
// test's stands in for the bin.
void rejectChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                  const QString &clips, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("delete rejected\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Rejects")), bin = QDir(scratch).filePath(QStringLiteral("Bin"));
    QDir().mkpath(roll);
    QDir().mkpath(bin);
    std::vector<QString> originals;
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (originals.size() < 4 && QFileInfo(item.path).suffix().compare(QStringLiteral("nef"), Qt::CaseInsensitive) == 0)
            originals.push_back(item.path);
    if (originals.empty()) {
        check(false, QStringLiteral("RAW files to reject in %1").arg(pictures));
        return;
    }
    const QStringList letters{"A", "B", "C", "D", "E", "F"};
    for (int i = 0; i < letters.size(); ++i)
        QFile::copy(originals[size_t(i) % originals.size()], QDir(roll).filePath(letters[i] + QStringLiteral(".NEF")));
    QFile jpeg(QDir(roll).filePath(QStringLiteral("A.JPG")));
    if (jpeg.open(QIODevice::WriteOnly))
        jpeg.write("a JPEG beside its RAW");
    jpeg.close();

    ImageLibrary &library = doc.library();
    const auto discard = library.discard;
    QString stuck;                                  // a file the bin will not take
    library.discard = [&stuck, bin](const QString &path) -> std::optional<QString> {
        if (!stuck.isEmpty() && path == stuck)
            return QStringLiteral("its drive has no Recycle Bin");
        if (!waitUntilLetGo(path, 3000))            // as moveToRecycleBin does
            return QStringLiteral("another program has it open");
        return QFile::rename(path, QDir(bin).filePath(QFileInfo(path).fileName()))
                   ? std::nullopt : std::optional(QStringLiteral("not moved"));
    };
    const bool sidecarsBefore = doc.browser().savesSidecars();
    doc.browser().setSavesSidecars(true);

    // the next message box, answered with the button that starts so; its words
    struct Asked {
        QString title, text;
    };
    QTimer answering;
    auto answer = [&](const QString &button) {
        auto asked = std::make_shared<Asked>();
        answering.disconnect();
        QObject::connect(&answering, &QTimer::timeout, &window, [&answering, button, asked] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box)
                return;
            answering.stop();
            asked->title = box->text();
            asked->text = box->informativeText();
            for (QAbstractButton *b : box->buttons())
                if (b->text().remove(QLatin1Char('&')).startsWith(button)) {
                    b->click();
                    return;
                }
            box->reject();
        });
        answering.start(20);
        return asked;
    };
    auto settled = [&] {
        return waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering() && !doc.browser().deleting()
                                      && doc.browser().current() == doc.filePath(); }, 60000);
    };
    window.setMode(MainWindow::Mode::Stills);
    window.openFile(roll);
    settled();
    auto path = [&](const QString &letter) { return FolderBrowser::canonical(QDir(roll).filePath(letter + QStringLiteral(".NEF"))); };
    const QString a = path("A"), b = path("B"), c = path("C"), d = path("D"), e = path("E"), f = path("F");
    FolderSidebar *sidebar = nullptr;
    for (FolderSidebar *s : window.findChildren<FolderSidebar *>())
        if (s->isVisibleTo(&window))
            sidebar = s;
    auto *inSidebar = sidebar ? sidebar->findChild<QToolButton *>(QStringLiteral("deleteRejected")) : nullptr;
    FolderGrid *grid = window.grid(MainWindow::Mode::Stills);
    auto *inGrid = grid->findChild<QPushButton *>(QStringLiteral("deleteRejected"));
    QAction *inMenu = nullptr;
    if (sidebar)
        for (QAction *action : sidebar->findChildren<QAction *>())
            if (action->text() == QStringLiteral("Delete Rejected…"))
                inMenu = action;
    if (!inSidebar || !inGrid || !inMenu) {
        check(false, QStringLiteral("Delete Rejected in the sidebar's head, its menu and the grid's head"));
        library.discard = discard;
        return;
    }
    const int listAt = sidebar->listViewport()->mapTo(&window, QPoint(0, 0)).y();
    check(!inSidebar->isVisible() && !inMenu->isEnabled(), QStringLiteral("with no rejects, no button, and its menu item off"));

    // A with settings of its own; B and its duplicate, C and its, D and its
    doc.open(a);
    settled();
    Recipe recipe = doc.recipe();
    recipe.autoExposure = false;
    recipe.exposureEV = 0.75;
    doc.setRecipe(recipe);
    settled();
    doc.open(c);
    settled();
    doc.duplicate({b, c, d});
    settled();
    doc.open(c);
    settled();
    const QString b2 = duplicates::of(b, 2), c2 = duplicates::of(c, 2), d2 = duplicates::of(d, 2);
    doc.flagPaths({a, b, c, c2, d2}, Flag::Reject);
    doc.flagPaths({f}, Flag::Pick);
    QCoreApplication::processEvents();
    check(inSidebar->isVisible() && inMenu->isEnabled()
              && sidebar->listViewport()->mapTo(&window, QPoint(0, 0)).y() == listAt,
          QStringLiteral("with rejects, the button beside the count, the list where it was: %1").arg(doc.browser().summary()));
    window.grab().save(QDir(scratch).filePath(QStringLiteral("rejects-sidebar.png")));

    const auto before = names(doc.browser().items());
    auto asked = answer(QStringLiteral("Cancel"));
    inSidebar->click();
    check(asked->title == QStringLiteral("Move 2 rejected pictures to the Recycle Bin?")
              && asked->text == QStringLiteral("The files go to the Recycle Bin, with any settings saved beside them, and can "
                                               "be restored from there. The rejected duplicate D.NEF 2 is deleted too; its "
                                               "file stays. B.NEF stays: a duplicate of it is not rejected.")
              && names(doc.browser().items()) == before && QFileInfo::exists(a) && QFileInfo::exists(c),
          QStringLiteral("it asks, and Cancel leaves everything: %1 %2").arg(asked->title, asked->text));

    asked = answer(QStringLiteral("Move to Recycle Bin"));
    inSidebar->click();
    const bool moved = waitUntil([&] { return !doc.browser().deleting() && !QFileInfo::exists(c); }, 10000) && settled();
    check(moved && names(doc.browser().items()) == QStringList({"B.NEF", "B.NEF 2", "D.NEF", "E.NEF", "F.NEF"})
              && !QFileInfo::exists(a) && QFileInfo::exists(b) && QFileInfo::exists(d),
          QStringLiteral("the files gone, B with its wanted duplicate and D staying: %1")
              .arg(names(doc.browser().items()).join(", ")));
    check(doc.filePath() == d && doc.browser().selection() == std::set<QString>{d},
          QStringLiteral("the picture on screen gives way to the next that stays: %1").arg(QFileInfo(doc.filePath()).fileName()));
    library.finishWriting();
    const QStringList binned = QDir(bin).entryList(QDir::Files, QDir::Name);
    check(binned == QStringList({"A.NEF", "A.NEF.flx", "C.NEF", "C.NEF.2.flx", "C.NEF.flx"})
              && QFileInfo::exists(QDir(roll).filePath(QStringLiteral("A.JPG")))
              && QDir(roll).entryList({QStringLiteral("A.NEF*"), QStringLiteral("C.NEF*")}, QDir::Files).isEmpty(),
          QStringLiteral("with the settings beside them and their duplicates', the JPEG left alone: %1").arg(binned.join(", ")));
    const auto dead = library.record(a);
    check(dead && !dead->flag && dead->edits && dead->edits->recipe.exposureEV == 0.75 && library.record(d2)
              && library.record(d2)->removed,
          QStringLiteral("their settings kept in the library, no longer rejected"));

    // restored, as Explorer does
    for (const QString &name : {QStringLiteral("A.NEF"), QStringLiteral("A.NEF.flx")})
        QFile::rename(QDir(bin).filePath(name), QDir(roll).filePath(name));
    window.openFile(roll);
    settled();
    check(names(doc.browser().items()).contains(QStringLiteral("A.NEF")) && !doc.browser().flag(a)
              && doc.browser().edited().count(a),
          QStringLiteral("restored, it is back in the folder with its settings, not a reject"));

    // the grid: what the bin will not take stays, and is named; the cursor
    // stays by its place
    doc.flagPaths({b}, std::nullopt);
    window.setGridShown(true);
    QCoreApplication::processEvents();
    const int gridAt = grid->list()->mapTo(&window, QPoint(0, 0)).y();
    check(!inGrid->isVisible(), QStringLiteral("no rejects, no button in the grid's head"));
    doc.flagPaths({d, e}, Flag::Reject);
    grid->list()->setCurrentIndex(grid->list()->model()->index(int(names(doc.browser().shown()).indexOf("D.NEF")), 0));
    QCoreApplication::processEvents();
    check(inGrid->isVisible() && grid->list()->mapTo(&window, QPoint(0, 0)).y() == gridAt && grid->cursor() == d,
          QStringLiteral("with rejects, Delete Rejected… in the grid's head, the grid where it was"));
    window.grab().save(QDir(scratch).filePath(QStringLiteral("rejects-grid.png")));
    stuck = e;
    asked = answer(QStringLiteral("Move to Recycle Bin"));
    const auto question = asked;
    bool told = false;
    auto failure = std::make_shared<Asked>();
    QTimer::singleShot(200, &window, [&] { failure = answer(QStringLiteral("OK")); });
    inGrid->click();
    told = waitUntil([&] { return !failure->title.isEmpty(); }, 10000);
    settled();
    check(told && question->title == QStringLiteral("Move 2 rejected pictures to the Recycle Bin?")
              && failure->title == QStringLiteral("One picture could not be moved to the Recycle Bin")
              && failure->text.startsWith(QStringLiteral("E.NEF: its drive has no Recycle Bin")) && QFileInfo::exists(e)
              && doc.browser().flag(e) == Flag::Reject && !QFileInfo::exists(d),
          QStringLiteral("what the bin will not take stays, still rejected, and is named: %1. %2")
              .arg(failure->title, failure->text.simplified()));
    check(window.gridShown() && grid->cursor() == e && doc.browser().selection().count(e)
              && doc.filePath() != d && QFileInfo::exists(duplicates::file(doc.filePath())),
          QStringLiteral("the cursor on the next picture still listed: %1").arg(QFileInfo(grid->cursor()).fileName()));
    stuck.clear();

    // everything rejected: nothing on screen, as at launch
    std::vector<QString> all;
    for (const FolderBrowser::Item &item : doc.browser().items())
        all.push_back(item.path);
    doc.flagPaths(all, Flag::Reject);
    asked = answer(QStringLiteral("Move to Recycle Bin"));
    inGrid->click();
    const bool empty = waitUntil([&] { return !doc.browser().deleting() && doc.browser().items().empty(); }, 10000);
    window.setGridShown(false);
    waitUntil([] { return false; }, 700);           // a decode under way would land by now
    check(empty && !doc.hasImage() && doc.filePath().isEmpty() && doc.displayImage().isNull() && !doc.isDecoding()
              && !doc.history().undoName() && doc.status() == QStringLiteral("Open a RAW file to begin")
              && window.windowTitle() == QStringLiteral("FLX Film Lab"),
          QStringLiteral("all of them gone, nothing on screen, as at launch: %1").arg(doc.status()));
    window.grab().save(QDir(scratch).filePath(QStringLiteral("rejects-empty.png")));
    QFile::rename(QDir(bin).filePath(QStringLiteral("F.NEF")), f);
    window.openFile(roll);
    check(settled() && doc.filePath() == f && !doc.displayImage().isNull(),
          QStringLiteral("and a picture opens again after"));
    doc.browser().setSavesSidecars(sidecarsBefore);

#if defined(Q_OS_WIN)
    // the bin itself: the file is in it, or it is where it was
    const QString scrap = QDir(scratch).filePath(QStringLiteral("FLX Film Lab self-test.txt"));
    QFile paper(scrap);
    if (paper.open(QIODevice::WriteOnly))
        paper.write("put here by FLX Film Lab's self-test");
    QString where;
    const auto held = moveToRecycleBin(scrap);
    check(held && QFileInfo::exists(scrap), QStringLiteral("a file that is open is not moved: %1").arg(held.value_or("moved")));
    paper.close();
    const auto why = moveToRecycleBin(scrap, &where);
    check(why ? QFileInfo::exists(scrap) : !QFileInfo::exists(scrap) && !where.isEmpty() && QFileInfo::exists(where),
          QStringLiteral("the Recycle Bin has the file, or it is still there: %1").arg(why ? *why : where));
#endif

    if (clips.isEmpty()) {
        library.discard = discard;
        return;
    }
    std::printf("delete rejected clips\n");
    const std::vector<FolderBrowser::Item> footage = FolderBrowser::listing(clips, FolderBrowser::Kind::Clips);
    if (footage.empty()) {
        library.discard = discard;
        return;
    }
    const FolderBrowser::Item smallest = *std::min_element(
        footage.begin(), footage.end(), [](const auto &x, const auto &y) { return x.size < y.size; });
    const QString reels = QDir(scratch).filePath(QStringLiteral("Reject clips"));
    QDir().mkpath(reels);
    const QString suffix = QLatin1Char('.') + QFileInfo(smallest.path).suffix();
    for (const char *name : {"One", "Two"})
        QFile::copy(smallest.path, QDir(reels).filePath(QLatin1String(name) + suffix));
    window.openFile(reels);
    auto playing = [&] {
        return waitUntil([&] { return motion.clip() && !motion.isOpening() && !motion.isRendering() && !motion.image().isNull()
                                      && motion.browser().current() == motion.clipPath(); }, 60000);
    };
    playing();
    const QString one = motion.clipPath();
    motion.flagPaths({one}, Flag::Reject);
    stuck = one;
    asked = answer(QStringLiteral("Move to Recycle Bin"));
    failure = std::make_shared<Asked>();
    QTimer::singleShot(200, &window, [&] { failure = answer(QStringLiteral("OK")); });
    window.deleteRejected();
    told = waitUntil([&] { return !failure->title.isEmpty(); }, 10000);
    check(told && playing() && motion.clipPath() == one && motion.browser().items().size() == 2,
          QStringLiteral("a clip that cannot be moved is opened again: %1").arg(failure->text.simplified()));
    stuck.clear();
    motion.play();
    asked = answer(QStringLiteral("Move to Recycle Bin"));
    // should it stay after all, the message that says so is not left standing
    failure = std::make_shared<Asked>();
    QTimer::singleShot(200, &window, [&] { failure = answer(QStringLiteral("OK")); });
    window.deleteRejected();
    const bool next = waitUntil([&] { return !motion.browser().deleting() && motion.clipPath() != one; }, 30000) && playing();
    check(next && !motion.isPlaying() && names(motion.browser().items()) == QStringList({"Two" + suffix})
              && !QFileInfo::exists(one) && QFileInfo::exists(QDir(bin).filePath("One" + suffix)),
          QStringLiteral("the clip playing gives way to the next: %1 %2").arg(asked->title, failure->text.simplified()));
    motion.flagPaths({motion.clipPath()}, Flag::Reject);
    asked = answer(QStringLiteral("Move to Recycle Bin"));
    window.deleteRejected();
    const bool none = waitUntil([&] { return !motion.browser().deleting() && motion.browser().items().empty(); }, 10000);
    waitUntil([] { return false; }, 500);
    check(none && !motion.clip() && motion.clipPath().isEmpty() && motion.image().isNull() && !motion.isOpening()
              && motion.status() == QStringLiteral("Open a log clip to begin"),
          QStringLiteral("and the last one leaves nothing on screen, as at launch"));
    library.discard = discard;
}

#if defined(Q_OS_WIN)
// Windows' own Export dialogs, in a window on a desktop: what opens, answered
// with its own button or cancelled, and where the files went, in a sub-folder
// made for them.
void nativeDialogChecks(MainWindow &window, Document &doc, const QString &pictures, const QString &scratch)
{
    std::printf("Windows' own dialogs\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Native/Roll"));
    QDir().mkpath(roll);
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (QDir(roll).entryList(QDir::Files).size() < 2)
            QFile::copy(item.path, QDir(roll).filePath(QFileInfo(item.path).fileName()));
    SettingsDialog *settings = window.showSettings();
    settings->showPage(SettingsDialog::Page::Export);
    settings->chooseExportSubfolderName(QStringLiteral("Web"));
    settings->chooseExportSubfolder({SubfolderPart::Own});
    settings->hide();
    window.setMode(MainWindow::Mode::Stills);
    window.openFile(roll);
    bringUp(window);
    const auto settled = [&] { return waitUntil([&] { return doc.canExport() && !doc.isRendering(); }, 60000); };
    check(settled(), QStringLiteral("the folder on screen"));
    // a dialog of Windows' own is no widget: its window, a picture of it taken,
    // and OK or Cancel pressed in it
    const auto answered = [&](const std::function<void()> &ask, int button, const QString &name) {
        QString title;
        int waited = 0;
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, [&] {
            struct Found {
                HWND window = nullptr;
            } found;
            EnumWindows([](HWND h, LPARAM to) -> BOOL {
                DWORD owner = 0;
                wchar_t kind[16] = {};
                GetWindowThreadProcessId(h, &owner);
                GetClassNameW(h, kind, 16);
                if (owner != GetCurrentProcessId() || !IsWindowVisible(h) || wcscmp(kind, L"#32770") != 0)
                    return TRUE;
                reinterpret_cast<Found *>(to)->window = h;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&found));
            // a moment for it to fill in its folder
            if (!found.window || ++waited < 15)
                return;
            watch.stop();
            wchar_t text[200] = {};
            GetWindowTextW(found.window, text, 200);
            title = QString::fromWCharArray(text);
            RECT r{};
            GetWindowRect(found.window, &r);
            const HDC screen = GetDC(nullptr), to = CreateCompatibleDC(screen);
            QImage picture(r.right - r.left, r.bottom - r.top, QImage::Format_RGB32);
            const HBITMAP bitmap = CreateCompatibleBitmap(screen, picture.width(), picture.height());
            const HGDIOBJ before = SelectObject(to, bitmap);
            PrintWindow(found.window, to, 2 /* PW_RENDERFULLCONTENT */);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), picture.width(), -picture.height(), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            SelectObject(to, before);
            GetDIBits(to, bitmap, 0, UINT(picture.height()), picture.bits(), &info, DIB_RGB_COLORS);
            DeleteObject(bitmap);
            DeleteDC(to);
            ReleaseDC(nullptr, screen);
            picture.save(QDir(scratch).filePath(name));
            PostMessageW(found.window, WM_COMMAND, WPARAM(button), 0);
        });
        watch.start(100);
        ask();
        return title;
    };
    const auto web = [&] { return QDir(roll).filePath(QStringLiteral("Web")); };
    const auto made = [&] { return QDir(web()).entryList(QDir::Files, QDir::Name); };
    const QString no = answered([&] { window.exportDialog(); }, IDCANCEL, QStringLiteral("native-save.png"));
    check(!no.isEmpty() && !QFileInfo::exists(web()), QStringLiteral("\"%1\" cancelled leaves no sub-folder behind").arg(no));
    const QString yes = answered([&] { window.exportDialog(); }, IDOK, QStringLiteral("native-save-2.png"));
    waitUntil([&] { return !doc.isExporting() && !made().isEmpty(); }, 60000);
    check(made().size() == 1, QStringLiteral("\"%1\" saved into the new sub-folder: %2").arg(yes, made().join(QStringLiteral(", "))));
    std::set<QString> all;
    for (const FolderBrowser::Item &item : doc.browser().items())
        all.insert(item.path);
    doc.browser().setSelection(all);
    settled();
    const QString many = answered([&] { window.exportSelectedDialog(); }, IDOK, QStringLiteral("native-folder.png"));
    waitUntil([&] { return !doc.browser().batch() && !doc.isExporting() && made().size() >= 3; }, 60000);
    check(made().size() == 3, QStringLiteral("\"%1\" with two selected, both in it: %2").arg(many, made().join(QStringLiteral(", "))));
    settings->chooseExportSubfolder({});
}

// Delete Rejected with Windows' own Recycle Bin, in each folder FLX_SELF_TEST_BIN
// names, with semicolons between them: one on a drive with a bin, a share, a
// drive whose bin is too small. A rejected picture, and a clip while it plays,
// is in the bin whole or still in the folder, named with the reason.
void realBinChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                   const QString &clips, const QStringList &folders)
{
    using Flag = ImageLibrary::Flag;
    ImageLibrary &library = doc.library();
    const auto discard = library.discard;
    struct Went {
        QString path, where;
        std::optional<QString> why;
    };
    std::mutex lock;                                // the library's writer moves them
    std::vector<Went> went;
    library.discard = [&](const QString &path) {
        Went w{path, {}, {}};
        w.why = moveToRecycleBin(path, &w.where);
        const std::lock_guard<std::mutex> hold(lock);
        went.push_back(w);
        return w.why;
    };
    // both message boxes answered: the question, and what could not be moved
    QString told;
    QTimer answering;
    QObject::connect(&answering, &QTimer::timeout, &window, [&told] {
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return;
        for (QAbstractButton *b : box->buttons())
            if (b->text().remove(QLatin1Char('&')).startsWith(QStringLiteral("Move to Recycle Bin")))
                return b->click();
        told = box->informativeText().simplified();
        box->accept();
    });
    answering.start(50);
    const auto smallest = [](const QString &from, FolderBrowser::Kind kind) {
        const auto items = FolderBrowser::listing(from, kind);
        return items.empty() ? QString() : std::min_element(items.begin(), items.end(), [](const auto &x, const auto &y) {
            return x.size < y.size;
        })->path;
    };
    const QString picture = smallest(pictures, FolderBrowser::Kind::Pictures);
    const QString clip = clips.isEmpty() ? QString() : smallest(clips, FolderBrowser::Kind::Clips);
    for (const QString &folder : folders) {
        const QStorageInfo drive(folder);
        std::printf("the Recycle Bin of %s (%s, %lld MB)\n", qPrintable(folder), drive.fileSystemType().constData(),
                    drive.bytesTotal() >> 20);
        for (const bool film : {false, true}) {
            const QString original = film ? clip : picture;
            if (original.isEmpty())
                continue;
            const QString in = QDir(folder).filePath(film ? QStringLiteral("FLX clips") : QStringLiteral("FLX pictures"));
            QDir().mkpath(in);
            const QString suffix = QLatin1Char('.') + QFileInfo(original).suffix();
            for (const char *name : {"Goes", "Stays"})
                QFile::copy(original, QDir(in).filePath(QLatin1String(name) + suffix));
            const qint64 size = QFileInfo(original).size();
            const QString goes = FolderBrowser::canonical(QDir(in).filePath(QStringLiteral("Goes") + suffix));
            window.openFile(goes);
            const bool open = waitUntil([&] {
                return film ? motion.clip() && motion.clipPath() == goes && !motion.isOpening() && !motion.image().isNull()
                            : doc.hasImage() && doc.filePath() == goes && !doc.isDecoding() && !doc.isRendering();
            }, 60000);
            waitUntil([] { return false; }, 1500);  // the sidebar's pictures made
            if (film) {
                motion.flagPaths({goes}, Flag::Reject);
                motion.play();
                waitUntil([] { return false; }, 400);
            } else {
                doc.flagPaths({goes}, Flag::Reject);
            }
            {
                const std::lock_guard<std::mutex> hold(lock);
                went.clear();
            }
            told.clear();
            window.deleteRejected();
            const bool over = waitUntil([&] {
                const std::lock_guard<std::mutex> hold(lock);
                return !went.empty() && !(film ? motion.browser().deleting() : doc.browser().deleting());
            }, 30000);
            waitUntil([] { return false; }, 300);
            const Went w = went.empty() ? Went{} : went.front();
            const bool inBin = !w.why && !QFileInfo::exists(goes) && QFileInfo(w.where).size() == size;
            const bool here = w.why && QFileInfo(goes).size() == size && told.contains(*w.why);
            check(open && over && (inBin || here) && QFileInfo::exists(QDir(in).filePath(QStringLiteral("Stays") + suffix)),
                  QStringLiteral("%1 of %2 MB: %3").arg(film ? QStringLiteral("a clip playing,") : QStringLiteral("a picture"))
                      .arg(size >> 20).arg(w.why ? QStringLiteral("still there, and said so: ") + *w.why
                                                 : QStringLiteral("in the bin as ") + w.where));
        }
    }
    library.discard = discard;
}
#endif

// A sidebar print's decode (DecodeOptions::nearSize): the mosaic binned, as
// large as the decode shrunk from full size, and as coloured as that decode
// without its colour noise reduction (whose own shift on the mid-tones, as
// much as 6% of blue on DSC_0086 at ISO 64, is its own matter): red and blue
// over green on the mid-tones away from clipped light within 4% (a block's
// mean against a demosaic's; on DSC_0086 the binned one is the nearer to
// Apple's decode, 0.3% against 3.3%); and quicker.
void printDecodeChecks(const QString &pictures, const AppData &data)
{
    std::printf("a print's decode, binned\n");
    DecodeOptions options;
    options.maxDimension = 512;
    options.appleColour = data.appleColour.toStdString();
    options.camerasXml = data.camerasXml.toStdString();
    options.lensfunDir = data.lensfun.toStdString();
    options.noiseProfiles = data.noiseProfiles.toStdString();
    int tried = 0;
    for (const QFileInfo &f : QDir(pictures).entryInfoList(QDir::Files, QDir::Name)) {
        if (f.suffix().compare(QStringLiteral("NEF"), Qt::CaseInsensitive) != 0)
            continue;
        ++tried;
        const std::string path = f.absoluteFilePath().toStdString();
        DecodeOptions plainOptions = options;
        plainOptions.colourNoiseReduction = false;
        QElapsedTimer clock;
        clock.start();
        const DecodedPicture plain = decodeRaw(path, plainOptions);
        const double plainSeconds = clock.nsecsElapsed() / 1e9;
        // the app's data has darktable's noise profiles, and they find a Nikon
        check(!plain.noiseModel.empty(),
              QStringLiteral("%1: the noise is held to a camera's profile (%2)")
                  .arg(f.fileName(), QString::fromStdString(plain.noiseModel.empty() ? "none" : plain.noiseModel)));
        DecodeOptions binnedOptions = options;
        binnedOptions.nearSize = true;
        clock.restart();
        DecodePlan plan = planDecode(path, binnedOptions);
        const int bin = binning(plan);
        const DecodedPicture binned = decodePlan(std::move(plan));
        const double binnedSeconds = clock.nsecsElapsed() / 1e9;
        const Dump &a = binned.pixels, &b = plain.pixels;
        double sa[3] = {0, 0, 0}, sb[3] = {0, 0, 0};
        int n = 0;
        if (a.width == b.width && a.height == b.height) {
            // the mid-tones, three pixels or more from any light near clipping
            const int w = b.width, h = b.height;
            std::vector<char> near(size_t(w) * h, 0);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const float *p = &b.floats[(size_t(y) * w + x) * 4];
                    if (std::max({p[0], p[1], p[2]}) < 0.8f)
                        continue;
                    for (int dy = -3; dy <= 3; ++dy)
                        for (int dx = -3; dx <= 3; ++dx)
                            if (y + dy >= 0 && y + dy < h && x + dx >= 0 && x + dx < w)
                                near[size_t(y + dy) * w + x + dx] = 1;
                }
            for (size_t i = 0; i < size_t(w) * h; ++i) {
                const float *p = &b.floats[i * 4], *q = &a.floats[i * 4];
                if (near[i] || std::min({p[0], p[1], p[2]}) <= 0.02f)
                    continue;
                for (int c = 0; c < 3; ++c) {
                    sa[c] += q[c];
                    sb[c] += p[c];
                }
                ++n;
            }
        }
        const double redOverGreen = (sa[0] / sa[1]) / (sb[0] / sb[1]), blueOverGreen = (sa[2] / sa[1]) / (sb[2] / sb[1]);
        check(bin >= 2 && a.width == b.width && a.height == b.height && n > 1000 && std::abs(redOverGreen - 1) < 0.04
                  && std::abs(blueOverGreen - 1) < 0.04 && binnedSeconds < plainSeconds,
              QStringLiteral("%1 binned %2 x %2: %3 x %4 as %5 x %6, red/green %7, blue/green %8, %9 s against %10 s")
                  .arg(f.fileName()).arg(bin).arg(a.width).arg(a.height).arg(b.width).arg(b.height)
                  .arg(redOverGreen, 0, 'f', 4).arg(blueOverGreen, 0, 'f', 4).arg(binnedSeconds, 0, 'f', 2)
                  .arg(plainSeconds, 0, 'f', 2));
    }
    if (tried == 0)
        check(false, QStringLiteral("NEFs in %1").arg(pictures));
}

// A picture's print across an update (tests/app's printsKept): the print made
// before, by another version or with other settings, stands in until the new
// one is made; and a print waits while the picture being edited is busy.
void printKeptChecks(Document &doc, const QString &scratch)
{
    std::printf("prints kept across updates, and made after the picture being edited\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Roll"));
    QString path;
    for (const QFileInfo &f : QDir(roll).entryInfoList(QDir::Files, QDir::Name))
        if (f.suffix().compare(QStringLiteral("NEF"), Qt::CaseInsensitive) == 0) {
            path = f.absoluteFilePath();
            break;
        }
    if (path.isEmpty()) {
        check(false, QStringLiteral("a NEF in %1").arg(roll));
        return;
    }
    Look before;
    before.recipe.filmStock = "kodak_portra_400";
    before.recipe.exposureEV = -1;
    Look after = before;
    after.recipe.exposureEV = 1;
    // the print an earlier version made, black as no print of this picture is
    QImage black(256, 171, QImage::Format_RGB32);
    black.fill(Qt::black);
    ThumbnailStore::saveCached(black, ThumbnailStore::printKey(path, before));
    auto mean = [](const QImage &image) {
        if (image.isNull())
            return -1.0;
        double sum = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                sum += qGray(image.pixel(x, y));
        return sum / (255.0 * image.width() * image.height());
    };
    ThumbnailStore store(FolderBrowser::Kind::Pictures, doc.data());
    auto gate = std::make_shared<PrintGate>();
    store.setPrintGate(gate);
    gate->setBusy(true);
    store.request(path, after);
    check(mean(store.image(path)) == 0.0, QStringLiteral("the earlier print shows at once, not the camera's"));
    const QString key = ThumbnailStore::printKey(path, after);
    waitUntil([] { return false; }, 1500);
    check(ThumbnailStore::loadCached(key).isNull() && mean(store.image(path)) == 0.0,
          QStringLiteral("while the picture being edited is busy, the new print waits"));
    gate->setBusy(false);
    check(waitUntil([&] { return !ThumbnailStore::loadCached(key).isNull(); }, 90000),
          QStringLiteral("then it is made, and cached"));
    check(waitUntil([&] { return mean(store.image(path)) > 0.05; }, 10000),
          QStringLiteral("and shown in the earlier one's place"));
    gate->frameDrawn();
    Look third = after;
    third.recipe.exposureEV = 0;
    store.request(path, third);
    waitUntil([] { return false; }, 150);
    check(ThumbnailStore::loadCached(ThumbnailStore::printKey(path, third)).isNull(),
          QStringLiteral("an edit's frame holds the next print half a second"));
    check(waitUntil([&] { return !ThumbnailStore::loadCached(ThumbnailStore::printKey(path, third)).isNull(); }, 90000),
          QStringLiteral("then it goes"));
}

// The grid (FolderGrid, tests/app's gridPictures): the folder filling the
// window, its pictures at 768 px, cells widened to fill it; P and U flag from
// it; the arrow keys move without opening anything; Return opens the picture
// in the editor; closing lets its pictures go.
void gridChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("the grid\n");
    window.setMode(MainWindow::Mode::Stills);
    window.openFile(QDir(scratch).filePath(QStringLiteral("Roll")));
    waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering(); }, 60000);
    const QString onScreen = doc.filePath();
    window.setGridShown(true);
    FolderGrid *grid = window.grid(MainWindow::Mode::Stills);
    QCoreApplication::processEvents();
    const int rows = grid->list()->model()->rowCount();
    check(window.gridShown() && grid->isVisible() && rows == int(doc.browser().shown().size()) && grid->cursor() == onScreen,
          QStringLiteral("View > Grid shows the folder's %1 pictures in the editor's place, the one on screen chosen").arg(rows));
    // a picture with no settings of its own: the camera's preview at the
    // grid's size; one with: the sidebar's print at once, then its own
    QString plain, edited;
    for (const FolderBrowser::Item &item : doc.browser().shown())
        (doc.browser().edited().count(item.path) ? edited : plain) = item.path;
    auto longSide = [&](const QString &path) {
        const QImage image = doc.browser().gridThumbnails().image(path);
        return std::max(image.width(), image.height());
    };
    check(!plain.isEmpty() && waitUntil([&] { return longSide(plain) == FolderBrowser::gridSide; }, 30000),
          QStringLiteral("its pictures %1 px on the long side").arg(plain.isEmpty() ? 0 : longSide(plain)));
    check(!edited.isEmpty() && waitUntil([&] { return longSide(edited) == FolderBrowser::gridSide; }, 90000),
          QStringLiteral("an edited picture's own print, %1 px, after the sidebar's").arg(edited.isEmpty() ? 0 : longSide(edited)));
    const int room = grid->list()->viewport()->width(), cell = grid->cellWidth();
    const int count = room / (cell + 12);
    check(cell >= 140 && count >= 1 && room - count * (cell + 12) < cell + 12,
          QStringLiteral("cells %1 px wide, %2 to a row, filling the window's %3").arg(cell).arg(count).arg(room));

    auto press = [&](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent down(QEvent::KeyPress, key, modifiers);
        QCoreApplication::sendEvent(grid->list(), &down);
        QCoreApplication::processEvents();
    };
    press(Qt::Key_P);
    check(doc.browser().flag(onScreen) == Flag::Pick, QStringLiteral("P picks the picture chosen"));
    press(Qt::Key_U);
    check(!doc.browser().flag(onScreen), QStringLiteral("U unflags it"));
    press(Qt::Key_Right);
    const QString next = grid->cursor();
    check(!next.isEmpty() && next != onScreen && doc.browser().selection() == std::set<QString>{next}
              && doc.filePath() == onScreen && !doc.isDecoding(),
          QStringLiteral("the arrow keys move and select, and open nothing"));
    press(Qt::Key_Return);
    check(!window.gridShown() && waitUntil([&] { return doc.filePath() == next && !doc.isDecoding(); }, 60000),
          QStringLiteral("Return opens it in the editor, the grid closed"));
    check(waitUntil([&] { return doc.browser().gridThumbnails().count() == 0; }, 2000),
          QStringLiteral("closing the grid lets its pictures go"));
    window.setGridShown(true);
    press(Qt::Key_Escape);
    check(!window.gridShown() && doc.filePath() == next, QStringLiteral("Esc goes back to the editor as it was"));
}

// The toolbar's Export (ExportButton): what it would write, its badge, the line
// round it and the panel while pictures are exported, Stop, an export that
// fails in the grid, quitting meanwhile, the smallest window's toolbar, and 1:1
// in the crop menu.
void exportButtonChecks(MainWindow &window, Document &doc, MotionDocument &motion, const QString &pictures,
                        const QString &scratch)
{
    using Flag = ImageLibrary::Flag;
    std::printf("the toolbar's Export\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Export button"));
    QDir().mkpath(roll);
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (QDir(roll).entryList(QDir::Files).size() < 4)
            QFile::copy(item.path, QDir(roll).filePath(QFileInfo(item.path).fileName()));
    window.setMode(MainWindow::Mode::Stills);
    window.setGridShown(false);
    doc.browser().setFilter(FolderBrowser::Filter::All);
    window.openFile(roll);
    waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering() && doc.canExport(); }, 60000);
    FolderBrowser &browser = doc.browser();
    std::vector<QString> paths;
    for (const FolderBrowser::Item &item : browser.items())
        paths.push_back(item.path);
    auto *button = window.findChild<ExportButton *>();
    auto *bar = window.findChild<QToolBar *>();
    if (!button || !button->badge() || paths.size() != 4) {
        check(false, QStringLiteral("the button, its badge and four pictures"));
        return;
    }
    auto shot = [&](QWidget *w, const QString &name) {
        QCoreApplication::processEvents();
        w->grab().save(QDir(scratch).filePath(name));
    };
    auto badge = [&] { return button->badge()->isVisibleTo(bar) ? button->state().badge() : QString(); };

    // the smallest window: every group whole, whatever the button shows
    const QSize was = window.size();
    window.resize(window.minimumSize());
    waitUntil([] { return false; }, 200);
    browser.setSelection({doc.filePath()});
    const QRect place(button->mapTo(bar, QPoint(0, 0)), button->size());
    check(button->isEnabled() && badge().isEmpty() && !button->state().target,
          QStringLiteral("one picture: Export writes the one on screen, no badge"));
    // copies of files flagged before keep their flags: the library knows them
    // by name and size
    QStringList kept;
    for (const QString &path : paths)
        if (browser.flag(path) == Flag::Reject)
            kept << QFileInfo(path).fileName();
    if (!kept.isEmpty())
        std::printf("   (rejected before: %s)\n", qPrintable(kept.join(QStringLiteral(", "))));
    doc.flagPaths(paths, std::nullopt);
    browser.setSelection({paths[0], paths[1], paths[2]});
    check(badge() == QStringLiteral("3") && button->isEnabled(), QStringLiteral("three selected: %1 on its corner").arg(badge()));
    shot(&window, QStringLiteral("export-badge.png"));
    // a click with several selected asks which, and each opens its own dialog,
    // answered no here
    const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    auto dialogAfter = [&](const std::function<void()> &ask) {
        QString seen;
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, &watch, [&] {
            if (auto *d = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                watch.stop();
                seen = d->fileMode() == QFileDialog::Directory ? QStringLiteral("a folder for them")
                                                              : QStringLiteral("a file for one");
                d->reject();
            }
        });
        watch.start(20);
        ask();
        waitUntil([&] { return !seen.isEmpty(); }, 1500);
        return seen;
    };
    auto fromMenu = [&](int choice) {
        button->click();
        QStringList items;
        QString seen;
        if (QMenu *menu = button->menu()) {
            for (QAction *a : menu->actions())
                items << a->text().replace(QLatin1Char('\t'), QLatin1Char(' ')) + (a->isEnabled() ? QString() : QStringLiteral(" (off)"));
            if (choice < 0) {
                shot(menu, QStringLiteral("export-menu.png"));
                const QRect at(menu->pos(), menu->size()), from(button->mapToGlobal(QPoint(0, 0)), button->size());
                // its right edge the button's, or the screen's where that ends first
                const QRect room = button->screen()->availableGeometry();
                const int edge = std::min(from.right(), room.right());
                const bool under = at.top() > from.bottom() && at.top() < from.bottom() + 20 && std::abs(at.right() - edge) <= 2;
                items << (under ? QStringLiteral("under the button")
                                : QStringLiteral("NOT under the button"));
                std::printf("   (menu %d..%d at %d, button %d..%d down to %d, screen %d..%d)\n", at.left(), at.right(), at.top(),
                            from.left(), from.right(), from.bottom(), room.left(), room.right());
                menu->close();
            } else {
                QAction *a = menu->actions().value(choice);
                seen = dialogAfter([&] { menu->close(); a->trigger(); });
            }
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return items << seen;
    };
    const QStringList let = fromMenu(-1);
    check(let == QStringList({QStringLiteral("Export 3 Selected… Ctrl+Shift+E"), QStringLiteral("Export Only This Picture… Ctrl+E"),
                              QStringLiteral("under the button"), QString()}) && !button->menu(),
          QStringLiteral("a click opens a menu: %1").arg(let.join(QStringLiteral(" | "))));
    const QString those = fromMenu(0).last(), only = fromMenu(1).last();
    check(those == QStringLiteral("a folder for them") && only == QStringLiteral("a file for one") && badge() == QStringLiteral("3"),
          QStringLiteral("the first asks for %1, the second for %2, the selection kept").arg(those, only));
    browser.setSelection({doc.filePath()});
    const QString alone = dialogAfter([&] { button->click(); });
    check(alone == QStringLiteral("a file for one") && !button->menu(), QStringLiteral("one selected: no menu, %1 at once").arg(alone));
    window.setGridShown(true);
    browser.setSelection({paths[0], paths[1], paths[2]});
    const QString grid = dialogAfter([&] { button->click(); });
    check(grid == QStringLiteral("a folder for them") && !button->menu(), QStringLiteral("nor in the grid: %1 at once").arg(grid));
    window.setGridShown(false);
    waitUntil([&] { return doc.canExport(); }, 60000);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native);
    // the one on screen the only one not rejected: both would be the same
    std::vector<QString> others;
    for (const QString &path : paths)
        if (path != doc.filePath() && others.size() < 2)
            others.push_back(path);
    browser.setSelection({doc.filePath(), others[0], others[1]});
    doc.flagPaths(others, Flag::Reject);
    check(badge() == QStringLiteral("1") && !button->state().asks, QStringLiteral("only the one on screen not rejected: nothing to ask"));
    doc.flagPaths(others, std::nullopt);
    browser.setSelection({paths[0], paths[1], paths[2]});
    doc.flagPaths({paths[2]}, Flag::Reject);
    check(badge() == QStringLiteral("2") && button->toolTip().contains(QStringLiteral("1 rejected, left out")),
          QStringLiteral("one rejected: 2, and it says one is left out"));
    auto here = [&] { return QRect(button->mapTo(bar, QPoint(0, 0)), button->size()); };
    const QRect corner(button->badge()->pos(), button->badge()->size());
    check(here() == place && bar->rect().contains(place) && bar->rect().contains(corner) && corner.intersects(place),
          QStringLiteral("the badge moves nothing: the button at %1..%2 of the bar's %3 px in the smallest window")
              .arg(place.left()).arg(place.right()).arg(bar->width()));
    QStringList cutShort;
    for (QComboBox *box : bar->findChildren<QComboBox *>())
        if (box->isVisible() && box->width() < box->sizeHint().width())
            cutShort << box->currentText();
    for (QToolButton *b : bar->findChildren<QToolButton *>())
        if (b->isVisible() && b->width() < b->minimumSizeHint().width())
            cutShort << b->toolTip().left(20);
    check(cutShort.isEmpty(), QStringLiteral("and nothing in the toolbar is cut short there: %1")
                                  .arg(cutShort.isEmpty() ? QStringLiteral("all whole") : cutShort.join(", ")));
    browser.setSelection({paths[2], paths[3]});
    doc.flagPaths({paths[3]}, Flag::Reject);
    check(badge().isEmpty() && !button->isEnabled(), QStringLiteral("only rejects selected: nothing to export"));
    doc.flagPaths({paths[2], paths[3]}, std::nullopt);
    window.resize(was);

    QStringList items;
    for (QAction *a : window.findChildren<QAction *>())
        if (a->text().contains(QStringLiteral("Export This")) || a->text().contains(QStringLiteral("Export &Selected")))
            items << a->shortcut().toString(QKeySequence::PortableText);
    window.setMode(MainWindow::Mode::Motion);
    bool clipItem = false;
    for (QAction *a : window.findChildren<QAction *>())
        clipItem |= a->text() == QStringLiteral("&Export This Clip…");
    window.setMode(MainWindow::Mode::Stills);
    check(items == QStringList({QStringLiteral("Ctrl+E"), QStringLiteral("Ctrl+Shift+E")}) && clipItem,
          QStringLiteral("Ctrl+E the one on screen, Ctrl+Shift+E the selection, a clip in Motion"));

    // quitting meanwhile: a close asked for, the question answered
    QString asked;
    auto close = [&](const QString &answer) {
        asked.clear();
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, &timer, [&] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box)
                return;
            asked = box->text() + QLatin1Char(' ') + box->informativeText();
            for (QAbstractButton *b : box->buttons())
                if (b->text() == answer)
                    b->click();
        });
        timer.start(20);
        QCloseEvent event;
        QCoreApplication::sendEvent(&window, &event);
        return event.isAccepted();
    };
    const QString out = QDir(scratch).filePath(QStringLiteral("Button prints"));
    QDir().mkpath(out);
    browser.setSelection({paths[0], paths[1], paths[2], paths[3]});
    check(!StayAwake::asked(), QStringLiteral("nothing exported: the PC may go to sleep"));
    doc.exportSelected(out, ExportFormat::Jpeg);
    const bool running = button->state().progress && button->isEnabled() && badge().isEmpty();
    check(running && StayAwake::asked(), QStringLiteral("while they are exported the badge gives way to the line round "
                                                        "the button, and the PC is kept awake"));
    waitUntil([&] { return !browser.batch() || browser.batch()->done >= 1; }, 120000);
    shot(&window, QStringLiteral("export-ring.png"));
    button->click();
    QWidget *panel = button->panel();
    QStringList says;
    if (panel) {
        for (QLabel *l : panel->findChildren<QLabel *>())
            if (l->isVisible() && !l->text().isEmpty())
                says << l->text();
        shot(panel, QStringLiteral("export-panel.png"));
    }
    check(panel && panel->isVisible() && says.value(0) == QStringLiteral("Exporting 2 of 4") && !browser.batch()->weights.size(),
          QStringLiteral("a click opens the panel: %1").arg(says.join(QStringLiteral(" | "))));
    if (panel)
        panel->hide();                                  // a message box and a popup at once take each other's clicks
    const bool stayed = !close(QStringLiteral("Keep Exporting"));
    check(stayed && browser.batch() && asked.startsWith(QStringLiteral("Pictures are still being exported. 1 of 4 are done.")),
          QStringLiteral("quitting asks, and Keep Exporting goes on: %1").arg(asked));
    if (panel) {
        panel->show();
        for (QPushButton *b : panel->findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("Stop"))
                b->click();
    }
    check(waitUntil([&] { return !browser.batch(); }, 120000) && browser.result()
              && browser.result()->title == QStringLiteral("Export stopped after 2 of 4")
              && QDir(out).entryList(QDir::Files).size() == 2 && !StayAwake::asked(),
          QStringLiteral("Stop: the one being written is finished, the rest left out: %1")
              .arg(browser.result() ? browser.result()->title : QStringLiteral("nothing said")));
    says.clear();
    if (button->panel())
        for (QLabel *l : button->panel()->findChildren<QLabel *>())
            if (l->isVisible() && !l->text().isEmpty())
                says << l->text();
    check(says == QStringList{QStringLiteral("Export stopped after 2 of 4")}, QStringLiteral("and the panel, left open, says so"));
    if (button->panel())
        button->panel()->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    check(!button->panel(), QStringLiteral("closed, it is gone"));

    std::printf("Export in the grid\n");
    window.setGridShown(true);
    const QString other = paths[0] == doc.filePath() ? paths[1] : paths[0];
    browser.setSelection({other});
    check(button->state().target == 1 && badge().isEmpty(),
          QStringLiteral("one that is not the one open in the editor: that one, never the one behind the grid"));
    browser.setSelection({paths[0], paths[1]});
    bool whole = true;
    doc.exportSelected(QDir(scratch).filePath(QStringLiteral("not there")), ExportFormat::Jpeg);
    waitUntil([&] { return !browser.batch(); }, 120000);
    says.clear();
    if (button->panel()) {
        for (QLabel *l : button->panel()->findChildren<QLabel *>())
            if (l->isVisible() && !l->text().isEmpty())
                says << l->text();
        shot(button->panel(), QStringLiteral("export-failed.png"));
        for (QLabel *l : button->panel()->findChildren<QLabel *>())
            whole &= !l->isVisible() || l->height() >= l->heightForWidth(l->width());
        button->panel()->close();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    doc.clearError();
    check(says.value(0) == QStringLiteral("Exported 0 of 2 prints") && says.value(1).count(QLatin1Char('\n')) == 1 && whole,
          QStringLiteral("a folder that is gone: the panel opens by itself and names both"));
    window.setGridShown(false);

    std::printf("1:1 in the crop menu\n");
    Choice *aspect = nullptr;
    for (Choice *c : window.findChildren<Choice *>())
        if (c->combo()->findText(QStringLiteral("65:24")) >= 0)
            aspect = c;
    if (!aspect) {
        check(false, QStringLiteral("the crop menu"));
        return;
    }
    QStringList names;
    for (int i = 0; i < aspect->combo()->count(); ++i)
        names << aspect->combo()->itemText(i);
    auto choose = [&](const QString &name) {
        const int i = aspect->combo()->findText(name);
        aspect->combo()->setCurrentIndex(i);
        emit aspect->combo()->activated(i);
        QCoreApplication::processEvents();
    };
    auto fields = [&] {
        int shown = 0;
        for (QLineEdit *f : window.findChild<Inspector *>()->findChildren<QLineEdit *>())
            shown += f->validator() && qobject_cast<const QDoubleValidator *>(f->validator()) && f->isVisibleTo(&window);
        return shown;
    };
    choose(QStringLiteral("1:1"));
    const FrameGeometry square = doc.recipe().geometry;
    waitUntil([&] { return !doc.isRendering() && doc.displayImage().width() == doc.displayImage().height(); }, 30000);
    check(names == QStringList({"Original", "3:2", "4:3", "5:4", "1:1", "65:24", "Custom", "Free"})
              && aspect->combo()->currentText() == QStringLiteral("1:1") && fields() == 0
              && square.aspect == CropAspect::Custom && square.customWidth == 1 && square.customHeight == 1,
          QStringLiteral("1:1 crops square, the print %1 x %2, stored as versions without it read it")
              .arg(doc.displayImage().width()).arg(doc.displayImage().height()));
    choose(QStringLiteral("Custom"));
    check(aspect->combo()->currentText() == QStringLiteral("Custom") && fields() == 2,
          QStringLiteral("Custom after it shows its two sides, 1 to 1, to be typed"));
    choose(QStringLiteral("3:2"));
    check(aspect->combo()->currentText() == QStringLiteral("3:2") && fields() == 0, QStringLiteral("3:2 puts them away"));
    choose(QStringLiteral("Original"));
    (void)motion;
}

// Nothing in either inspector wider than its panel, which would cut every
// section's right edge off: all sections open, with a mask and a gradient
// chosen and every row that comes with them, at each text size.
void panelWidthChecks(MainWindow &window, Document &doc, const QString &scratch)
{
    std::printf("the inspectors' width\n");
    const theme::TextSize before = theme::textSize();
    SettingsDialog *settings = window.showSettings();
    const Recipe was = doc.recipe();
    for (const theme::TextSize size : {theme::TextSize::Standard, theme::TextSize::Larger, theme::TextSize::Largest}) {
        settings->chooseTextSize(size);
        for (const MainWindow::Mode half : {MainWindow::Mode::Stills, MainWindow::Mode::Motion}) {
            window.setMode(half);
            QScrollArea *panel = half == MainWindow::Mode::Stills
                ? static_cast<QScrollArea *>(window.findChild<Inspector *>())
                : static_cast<QScrollArea *>(window.findChild<MotionInspector *>());
            if (half == MainWindow::Mode::Stills) {
                Recipe r = was;
                r.border = PrintBorder{};
                r.border->canvas = PrintBorder::Proportion{7, 5};
                doc.setRecipe(r);
                doc.addGradient();
                doc.addMask(MaskShape::Oval);
                doc.addMask(MaskShape::Polygon);
            }
            for (Section *s : panel->findChildren<Section *>())
                s->setExpanded(true);
            QCoreApplication::processEvents();
            const int room = panel->viewport()->width(), needed = panel->widget()->minimumSizeHint().width();
            QStringList wide;
            for (Section *s : panel->findChildren<Section *>())
                if (s->minimumSizeHint().width() > room - 2 * theme::px(12))
                    wide << QStringLiteral("%1 %2").arg(s->title()).arg(s->minimumSizeHint().width());
            check(needed <= room && panel->widget()->width() <= room,
                  QStringLiteral("%1, %2: every row fits, %3 px of %4%5")
                      .arg(theme::textSizeName(size), half == MainWindow::Mode::Stills ? QStringLiteral("Stills") : QStringLiteral("Motion"))
                      .arg(needed).arg(room).arg(wide.isEmpty() ? QString() : QStringLiteral(": ") + wide.join(QStringLiteral(", "))));
            if (half == MainWindow::Mode::Stills) {
                for (Section *s : panel->findChildren<Section *>())
                    if (s->title() == QStringLiteral("Dodge & Burn"))
                        s->grab().save(QDir(scratch).filePath(QStringLiteral("masks-%1.png").arg(theme::textSizeName(size))));
                    else if (s->title() == QStringLiteral("Graduated Exposure"))
                        s->grab().save(QDir(scratch).filePath(QStringLiteral("gradients-%1.png").arg(theme::textSizeName(size))));
                doc.setRecipe(was);
            }
        }
    }
    settings->chooseTextSize(before);
    settings->close();
    window.setMode(MainWindow::Mode::Stills);
}

// A polygon mask's points (Canvas), by the clicks and drags a person makes: a
// dot on its edge dragged out to a point, a point moved, double-clicked away
// or deleted by its menu, each one step to undo; on a turned print too; and an
// oval as before.
void polygonPointChecks(MainWindow &window, Document &doc, const QString &pictures, const QString &scratch)
{
    std::printf("a polygon's points\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Masks"));
    QDir().mkpath(roll);
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (QDir(roll).entryList(QDir::Files).isEmpty())
            QFile::copy(item.path, QDir(roll).filePath(QFileInfo(item.path).fileName()));
    window.setMode(MainWindow::Mode::Stills);
    window.resize(1400, 900);
    window.openFile(roll);
    const auto settled = [&] {
        return waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering() && doc.canExport(); }, 60000);
    };
    auto *canvas = window.findChild<Canvas *>();
    if (!settled() || !canvas) {
        check(false, QStringLiteral("a picture on the canvas"));
        return;
    }
    auto &history = doc.history();
    const auto wasDown = history.mouseIsDown;
    bool down = false;
    history.mouseIsDown = [&down] { return down; };
    const auto stepped = [&] { waitUntil([&] { return !history.isStepOpen(); }, 2000); };
    const auto steps = [&] { return history.stacks().undo.size(); };
    const auto last = [&] { return history.undoName().value_or("nothing"); };
    // a point of the frame on the canvas, the print neither turned nor cropped
    const auto at = [&](double x, double y) {
        const QRect r = canvas->pictureRect();
        return QPointF(r.left() + x * r.width(), r.top() + y * r.height());
    };
    bringUp(window);
    if (realPointer())
        history.mouseIsDown = wasDown;
    const auto mouse = [&](QEvent::Type type, QPointF p) {
        if (realPointer())
            return pointAt(canvas, type, p);
        if (type != QEvent::MouseMove)
            down = type != QEvent::MouseButtonRelease;
        QMouseEvent e(type, p, canvas->mapToGlobal(p), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      down ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &e);
    };
    const auto drag = [&](QPointF from, QPointF to) {
        mouse(QEvent::MouseButtonPress, from);
        for (int i = 1; i <= 5; ++i) {
            mouse(QEvent::MouseMove, from + (to - from) * i / 5);
            QCoreApplication::processEvents();
        }
        mouse(QEvent::MouseButtonRelease, to);
        stepped();
    };
    const auto click = [&](QPointF p, bool twice = false) {
        mouse(QEvent::MouseButtonPress, p);
        mouse(QEvent::MouseButtonRelease, p);
        if (twice) {
            mouse(QEvent::MouseButtonDblClick, p);
            mouse(QEvent::MouseButtonRelease, p);
        }
        stepped();
    };
    // a right-click: what its menu offers, and its command chosen or not
    const auto menuAt = [&](QPointF p, bool choose) {
        QString offered;
        if (realPointer())
            pointAt(canvas, QEvent::MouseButtonPress, p, true);
        QTimer::singleShot(200, &window, [&] {
            if (auto *open = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (QAction *a : open->actions())
                    offered += a->text() + (a->isEnabled() ? QString() : QStringLiteral(" (off)"));
                if (choose) {
                    open->setActiveAction(open->actions().front());
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(open, &enter);
                } else {
                    open->close();
                }
            }
        });
        if (realPointer()) {
            pointAt(canvas, QEvent::MouseButtonRelease, p, true);
        } else {
            QContextMenuEvent e(QContextMenuEvent::Mouse, p.toPoint(), canvas->mapToGlobal(p.toPoint()));
            QApplication::sendEvent(canvas, &e);
        }
        waitUntil([] { return false; }, 250);
        stepped();
        return offered;
    };
    const auto points = [&] { return doc.recipe().masks.empty() ? std::vector<PointD>() : doc.recipe().masks[0].points; };
    const auto isAt = [](PointD a, double x, double y) { return std::hypot(a.x - x, a.y - y) < 0.004; };
    const auto shot = [&](const QString &name) {
        QCoreApplication::processEvents();
        window.grab().save(QDir(scratch).filePath(name));
    };
    // whether the canvas is drawn in the lines' colour within a pixel of `p`
    const auto lineAt = [&](QPointF p) {
        const QImage image = canvas->grab().toImage();
        const double dpr = image.devicePixelRatio();
        const QColor line = theme::accent();
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const QColor c = image.pixelColor(int(p.x() * dpr) + dx, int(p.y() * dpr) + dy);
                if (std::abs(c.red() - line.red()) + std::abs(c.green() - line.green()) + std::abs(c.blue() - line.blue()) < 60)
                    return true;
            }
        return false;
    };

    doc.addMask(MaskShape::Polygon);
    settled();
    stepped();
    const std::vector<PointD> start = points();
    shot(QStringLiteral("polygon-start.png"));
    // a quarter of the way along the top, clear of its dot and points
    const PointD bowed = maskraster::polygonOutline(start)[3];
    check(lineAt(at(bowed.x, bowed.y)) && !lineAt(at(bowed.x, 0.35)),
          QStringLiteral("its line on the canvas is the mask's own rounded edge, not straight between the points"));

    const QPointF dot = at(0.5, 0.3125);
    size_t before = steps();
    click(dot);
    click(dot, true);
    check(points() == start && steps() == before, QStringLiteral("a click or two on a dot add nothing"));
    drag(dot, at(0.5, 0.2));
    check(points().size() == 5 && isAt(points()[1], 0.5, 0.2) && last() == "Add Point" && steps() == before + 1,
          QStringLiteral("a dot dragged is a point, between the two it was between: %1").arg(QString::fromStdString(last())));
    shot(QStringLiteral("polygon-added.png"));
    click(at(0.65, 0.65));
    check(steps() == before + 1, QStringLiteral("a click on a point moves nothing"));
    drag(at(0.65, 0.65), at(0.7, 0.75));
    check(isAt(points()[3], 0.7, 0.75) && last() == "Move Point", QStringLiteral("a point dragged moves"));
    drag(at(0.35, 0.65), at(0.3, 0.7));
    check(isAt(points()[4], 0.3, 0.7) && steps() == before + 3, QStringLiteral("another moved right after is a step of its own"));
    history.undo();
    history.undo();
    history.undo();
    check(points() == start, QStringLiteral("each undone by itself, back to the four"));
    history.redo();
    settled();

    before = steps();
    click(at(0.5, 0.2), true);
    check(points() == start && last() == "Delete Point" && steps() == before + 1, QStringLiteral("a double-click on a point removes it"));
    const QString away = menuAt(at(0.5, 0.5), false), looked = menuAt(at(0.35, 0.35), false);
    check(away.isEmpty() && looked == QStringLiteral("Delete Point") && points() == start,
          QStringLiteral("a right-click on a point offers \"%1\", elsewhere on the print nothing").arg(looked));
    menuAt(at(0.35, 0.35), true);
    check(points().size() == 3 && points()[0] == start[1] && last() == "Delete Point", QStringLiteral("chosen, it removes that one"));
    const std::vector<PointD> three = points();
    before = steps();
    click(at(0.65, 0.65), true);
    const QString off = menuAt(at(0.65, 0.65), false);
    check(points() == three && steps() == before && off == QStringLiteral("Delete Point (off)"),
          QStringLiteral("the last three stay, and the menu says so: %1").arg(off));
    history.undo();
    settled();

    // its middle carries the whole, and is no point: nothing to delete there
    before = steps();
    click(at(0.5, 0.5));
    click(at(0.5, 0.5), true);
    const QString middle = menuAt(at(0.5, 0.5), false);
    const bool still = points() == start && steps() == before && middle.isEmpty();
    drag(at(0.5, 0.5), at(0.6, 0.35));
    bool carried = points().size() == start.size();
    for (size_t i = 0; carried && i < start.size(); ++i)
        carried = isAt(points()[i], start[i].x + 0.1, start[i].y - 0.15);
    check(still && carried && last() == "Move Mask" && steps() == before + 1,
          QStringLiteral("its middle dragged moves all of it, one step: %1").arg(QString::fromStdString(last())));
    shot(QStringLiteral("polygon-moved.png"));
    drag(at(0.6, 0.35), at(0.5, 0.5));
    check(isAt(points()[0], 0.35, 0.35) && steps() == before + 2, QStringLiteral("and is where it went, to be dragged again"));
    history.undo();
    history.undo();
    // a mask of a few pixels: the press goes to the handle it is nearest to
    {
        Recipe r = doc.recipe();
        const QRect p = canvas->pictureRect();
        const double dx = 11.0 / p.width(), dy = 11.0 / p.height();
        r.masks[0].points = {{0.5 - dx, 0.5 - dy}, {0.5 + dx, 0.5 - dy}, {0.5 + dx, 0.5 + dy}, {0.5 - dx, 0.5 + dy}};
        doc.setRecipe(r);
        stepped();
        const std::vector<PointD> small4 = points();
        drag(at(0.5, 0.5) + QPointF(2, 2), at(0.6, 0.6));
        const bool all = last() == "Move Mask";
        history.undo();
        drag(at(small4[0].x, small4[0].y) - QPointF(1, 1), at(0.4, 0.4));
        check(all && last() == "Move Point", QStringLiteral("a small one's middle and points are both within reach"));
        history.undo();
        history.undo();
    }
    check(points() == start, QStringLiteral("all undone"));

    // two points close together leave no room for a dot between them
    drag(at(0.65, 0.35), at(0.38, 0.35));
    const std::vector<PointD> tight = points();
    const PointD between = maskraster::polygonMiddles(tight)[0];
    before = steps();
    drag(at(between.x, between.y - 0.02), at(between.x, 0.1));
    check(points().size() == 4, QStringLiteral("no dot between two points close together"));
    history.undo();
    if (points() != start)
        history.undo();
    settled();

    // with a border the print is smaller and elsewhere: the lines and what
    // they take hold of go with it, whatever its width and its canvas
    using Sides = PrintBorder::Proportion;
    for (const auto &[sides, width] : {std::pair<std::optional<Sides>, double>{std::nullopt, 0.01},
                                             {std::nullopt, 0.2}, {Sides{1, 1}, 0.05}}) {
        Recipe r = doc.recipe();
        r.border = PrintBorder{};
        r.border->canvas = sides;
        r.border->width = width;
        doc.setRecipe(r);
        stepped();
        const QRect smaller = canvas->pictureRect();
        const bool drawn = points() == start && lineAt(at(bowed.x, bowed.y)) && !lineAt(at(bowed.x, 0.35));
        drag(at(0.5, 0.3125), at(0.5, 0.2));
        const bool added = points().size() == 5 && isAt(points()[1], 0.5, 0.2);
        drag(at(0.65, 0.65), at(0.7, 0.7));
        const bool moved = points().size() == 5 && isAt(points()[3], 0.7, 0.7);
        const QString offered = menuAt(at(0.35, 0.35), false);
        const bool redrawn = lineAt(at(maskraster::polygonOutline(points())[3].x, maskraster::polygonOutline(points())[3].y));
        shot(QStringLiteral("polygon-border-%1.png").arg(width));
        click(at(0.5, 0.2), true);
        const bool removed = points().size() == 4 && last() == "Delete Point";
        check(drawn && added && moved && redrawn && removed && offered == QStringLiteral("Delete Point"),
              QStringLiteral("with a border of %1 % the lines, dots, points and menu are on the print, %2 px wide")
                  .arg(width * 100).arg(smaller.width()));
        for (int i = 0; i < 4; ++i)
            history.undo();
        settled();
    }
    check(points() == start && !doc.recipe().border, QStringLiteral("and all of it undone"));

    // on a print turned clockwise, (x, y) of the frame is at (1 - y, x)
    doc.editGeometry([](FrameGeometry &g, PointD) { g.quarterTurns = 1; });
    settled();
    stepped();
    drag(at(1 - 0.3125, 0.5), at(1 - 0.2, 0.55));
    const bool turned = points().size() == 5 && isAt(points()[1], 0.55, 0.2);
    check(turned, QStringLiteral("on a turned print a dot is where the edge is, and its point goes where it is dragged"));
    shot(QStringLiteral("polygon-turned.png"));
    history.undo();
    history.undo();
    settled();

    doc.setMaskLinesHidden(true);
    before = steps();
    drag(dot, at(0.5, 0.2));
    check(points() == start && steps() == before, QStringLiteral("with the lines hidden there is nothing to drag"));
    doc.setMaskLinesHidden(false);
    doc.removeMask(doc.recipe().masks[0].id);       // hiding them chose none
    doc.addMask(MaskShape::Oval);
    settled();
    stepped();
    const std::vector<PointD> oval = points();
    click(at(0.72, 0.5), true);
    const QString none = menuAt(at(0.72, 0.5), false);
    check(oval.size() == 3 && points() == oval && none.isEmpty(), QStringLiteral("an oval keeps its three, with no menu"));
    drag(at(0.5, 0.5), at(0.45, 0.4));
    check(isAt(points()[0], 0.45, 0.4) && isAt(points()[1], 0.67, 0.4) && last() == "Mask",
          QStringLiteral("and moves by its centre as before: %1, %2 and %3, %4, %5").arg(points()[0].x).arg(points()[0].y)
              .arg(points()[1].x).arg(points()[1].y).arg(QString::fromStdString(last())));
    doc.removeMask(doc.selected());
    settled();
    stepped();
    history.mouseIsDown = wasDown;
}

// The border (BorderControls): the section closed between Film Character and
// Output, each control by the clicks and drags a person makes, nothing printed
// again, the picture and its border on the canvas to the pixel, the files with
// one, cropping, Copy and Paste Settings, and the colour window.
void borderChecks(MainWindow &window, Document &doc, const QString &pictures, const QString &scratch)
{
    std::printf("a border\n");
    const QString roll = QDir(scratch).filePath(QStringLiteral("Border"));
    QDir().mkpath(roll);
    for (const FolderBrowser::Item &item : FolderBrowser::listing(pictures, FolderBrowser::Kind::Pictures))
        if (QDir(roll).entryList(QDir::Files).size() < 2)
            QFile::copy(item.path, QDir(roll).filePath(QFileInfo(item.path).fileName()));
    window.setMode(MainWindow::Mode::Stills);
    window.resize(1400, 900);
    window.openFile(roll);
    const auto settled = [&] {
        return waitUntil([&] { return doc.hasImage() && !doc.isDecoding() && !doc.isRendering() && doc.canExport(); }, 60000);
    };
    settled();
    auto *controls = window.findChild<BorderControls *>();
    auto *canvas = window.findChild<Canvas *>();
    QStringList sections;
    Section *section = nullptr;
    for (QObject *o : window.findChild<Inspector *>()->widget()->children())
        if (auto *s = qobject_cast<Section *>(o)) {
            sections << s->title();
            if (s->title().compare(QStringLiteral("Border"), Qt::CaseInsensitive) == 0)
                section = s;
        }
    const qsizetype place = section ? sections.indexOf(section->title()) : -1;
    if (!controls || !canvas || place < 1) {
        check(false, QStringLiteral("the section, its controls and the canvas"));
        return;
    }
    check(!section->isExpanded() && place == sections.size() - 2,
          QStringLiteral("its section, closed, between %1 and %2").arg(sections[place - 1], sections.last()));
    section->setExpanded(true);
    QCoreApplication::processEvents();

    auto &history = doc.history();
    const auto wasDown = history.mouseIsDown;
    bool down = false;
    history.mouseIsDown = [&down] { return down; };
    bringUp(window);
    if (realPointer())
        history.mouseIsDown = wasDown;
    const auto mouse = [&](QWidget *w, QEvent::Type type, QPointF at) {
        if (realPointer())
            return pointAt(w, type, at);
        if (type != QEvent::MouseMove)
            down = type == QEvent::MouseButtonPress;
        QMouseEvent e(type, at, w->mapToGlobal(at), Qt::LeftButton, down ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(w, &e);
    };
    const auto stepped = [&] { waitUntil([&] { return !history.isStepOpen(); }, 2000); };
    const auto click = [&](QWidget *w) {
        mouse(w, QEvent::MouseButtonPress, QRectF(w->rect()).center());
        mouse(w, QEvent::MouseButtonRelease, QRectF(w->rect()).center());
        stepped();
    };
    const auto named = [&](const QString &name) -> QWidget * {
        for (QWidget *w : controls->findChildren<QWidget *>())
            if (w->accessibleName() == name)
                return w;
        return nullptr;
    };
    auto *toggle = controls->findChild<Switch *>();
    auto *menu = controls->findChild<Choice *>();
    auto *width = controls->findChild<ValueSlider *>();
    QWidget *white = named(QStringLiteral("White")), *black = named(QStringLiteral("Black")), *own = named(QStringLiteral("Own colour"));
    auto *sideW = qobject_cast<QLineEdit *>(named(QStringLiteral("Canvas width")));
    auto *sideH = qobject_cast<QLineEdit *>(named(QStringLiteral("Canvas height")));
    if (!toggle || !menu || !width || !white || !black || !own || !sideW || !sideH) {
        check(false, QStringLiteral("every control"));
        return;
    }
    const auto choose = [&](const QString &name) {
        const int i = menu->combo()->findText(name);
        menu->combo()->setCurrentIndex(i);
        emit menu->combo()->activated(i);
        stepped();
    };
    const auto shot = [&](const QString &name) {
        QCoreApplication::processEvents();
        window.grab().save(QDir(scratch).filePath(name));
    };
    // the canvas as drawn: the bounds of its white
    const auto drawn = [&] {
        const QImage image = canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QRect bounds;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixel(x, y) == qRgb(255, 255, 255))
                    bounds |= QRect(x, y, 1, 1);
        return bounds;
    };

    const QRect whole = canvas->pictureRect();
    const qint64 frame = doc.displayImage().cacheKey();
    const size_t steps = history.stacks().undo.size();
    check(!doc.recipe().border && !controls->findChild<ParamSlider *>()->isVisibleTo(&window),
          QStringLiteral("none to begin with, and only its switch to see"));
    click(toggle);
    const bool idle = !doc.isRendering();
    check(idle && doc.recipe().border == PrintBorder{} && history.undoName() == std::optional<std::string>("Border")
              && history.stacks().undo.size() == steps + 1 && controls->findChild<ParamSlider *>()->isVisibleTo(&window),
          QStringLiteral("the switch adds a white one, even all round and 5 % wide, one step to undo, nothing printed again"));
    const QRect inside = canvas->pictureRect();
    const double shareDrawn = double(canvas->paperRect(*doc.recipe().border, inside).width() - inside.width()) / 2 / std::min(inside.width(), inside.height());
    check(inside.width() < whole.width() && std::abs(shareDrawn - 0.05) < 0.003,
          QStringLiteral("on the canvas the picture makes room for it: %1 px wide from %2").arg(inside.width()).arg(whole.width()));
    shot(QStringLiteral("border-even.png"));

    choose(QStringLiteral("4:5"));
    const QRect paper = canvas->paperRect(*doc.recipe().border, canvas->pictureRect());
    const QRect seen = drawn();
    const double dpr = canvas->grab().devicePixelRatio();
    check(std::abs(double(paper.width()) / paper.height() - 0.8) < 0.005
              && std::abs(seen.width() - paper.width() * dpr) <= dpr && std::abs(seen.height() - paper.height() * dpr) <= dpr,
          QStringLiteral("4:5 is drawn in its proportion, white to its edges: %1 x %2").arg(paper.width()).arg(paper.height()));
    shot(QStringLiteral("border-4x5.png"));
    choose(QStringLiteral("Custom"));
    const bool fields = sideW->isVisibleTo(&window) && sideW->text() == QStringLiteral("4") && sideH->text() == QStringLiteral("5");
    const auto type = [&](QLineEdit *field, const QString &text) {
        field->setText(text);
        emit field->editingFinished();
        stepped();
    };
    type(sideW, QStringLiteral("7"));
    check(fields && doc.recipe().border->canvas == PrintBorder::Proportion{7, 5} && menu->combo()->currentText() == QStringLiteral("Custom"),
          QStringLiteral("Custom starts from it, and takes the sides typed: 7 to 5"));
    choose(QStringLiteral("Even all round"));
    check(!doc.recipe().border->canvas && !sideW->isVisibleTo(&window), QStringLiteral("Even all round puts them away"));

    const size_t undoable = history.stacks().undo.size();
    const double y = width->height() / 2.0;
    mouse(width, QEvent::MouseButtonPress, {width->width() * 0.1, y});
    for (int i = 0; i <= 20; ++i) {
        mouse(width, QEvent::MouseMove, {width->width() * (0.1 + 0.02 * i), y});
        QCoreApplication::processEvents();
    }
    mouse(width, QEvent::MouseButtonRelease, {width->width() * 0.5, y});
    stepped();
    const double wide = doc.recipe().border->width;
    // half the way is a quarter of the widest: the low widths have more of it
    check(std::abs(wide - 0.125) < 0.004 && history.stacks().undo.size() == undoable + 1 && !doc.isRendering()
              && doc.displayImage().cacheKey() == frame,
          QStringLiteral("Width dragged to %1 %, one step, the same print on screen").arg(wide * 100, 0, 'f', 1));
    history.undo();
    check(doc.recipe().border->width == 0.05 && settled(), QStringLiteral("and undone"));
    // thin ones, each a few pixels from the next, in whole tenths of a percent
    const auto key = [&](int k) {
        QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier);
        QApplication::sendEvent(width, &e);
        stepped();
        return doc.recipe().border->width * 100;
    };
    std::set<double> thin;
    int across = 0;
    mouse(width, QEvent::MouseButtonPress, {0, y});
    for (int x = 0; doc.recipe().border->width <= 0.01 && x < width->width(); ++x) {
        mouse(width, QEvent::MouseMove, {double(x), y});
        thin.insert(std::round(doc.recipe().border->width * 1e4) / 1e2);
        across = x;
    }
    mouse(width, QEvent::MouseButtonRelease, {double(across), y});
    stepped();
    int tenths = 0;
    for (int i = 0; i <= 10; ++i)
        tenths += int(thin.count(i / 10.0));
    check(tenths == 11, QStringLiteral("every tenth from 0 to 1 % within reach, over %1 px of %2").arg(across).arg(width->width()));
    const double none = key(Qt::Key_Home), one = key(Qt::Key_Right), two = key(Qt::Key_Right), back = key(Qt::Key_Left);
    check(none == 0 && std::abs(one - 0.1) < 1e-9 && std::abs(two - 0.2) < 1e-9 && std::abs(back - 0.1) < 1e-9,
          QStringLiteral("and by the arrow keys from none: %1, %2, back to %3 %").arg(one).arg(two).arg(back));
    while (doc.recipe().border->width != 0.05 && history.undoName() == std::optional<std::string>("Border"))
        history.undo();
    settled();

    click(black);
    check(doc.recipe().border->colour == PrintBorder::Colour::black(), QStringLiteral("black"));
    shot(QStringLiteral("border-black.png"));
    click(own);
    QColorDialog *panel = controls->colourPanel();
    const PrintBorder::Colour taken = doc.recipe().border->colour;
    check(panel && taken != PrintBorder::Colour::black(), QStringLiteral("a click on one's own takes it up and opens the colour window"));
    if (panel) {
        panel->setCurrentColor(QColor(200, 40, 30));
        stepped();
        shot(QStringLiteral("border-own.png"));
        panel->grab().save(QDir(scratch).filePath(QStringLiteral("border-panel.png")));
        const bool shows = doc.recipe().border->colour == PrintBorder::Colour{200 / 255.0, 40 / 255.0, 30 / 255.0};
        const QPoint corner = canvas->paperRect(*doc.recipe().border, canvas->pictureRect()).topLeft() + QPoint(4, 4);
        const QRgb at = canvas->grab().toImage().pixel((QPointF(corner) * dpr).toPoint());
        check(shows && std::abs(qRed(at) - 200) <= 1 && std::abs(qGreen(at) - 40) <= 1 && std::abs(qBlue(at) - 30) <= 1,
              QStringLiteral("a colour picked there is the border's at once: %1 %2 %3").arg(qRed(at)).arg(qGreen(at)).arg(qBlue(at)));
        history.undo();
        const QColor back = panel->currentColor();
        check(std::abs(back.red() / 255.0 - taken.red) < 0.003, QStringLiteral("undone, the window goes along"));
        settled();
        history.redo();
        settled();
    }
    click(white);
    check(!controls->colourPanel() && doc.recipe().border->colour == PrintBorder::Colour::white(),
          QStringLiteral("white puts the window away"));
    click(own);
    check(doc.recipe().border->colour == PrintBorder::Colour{200 / 255.0, 40 / 255.0, 30 / 255.0},
          QStringLiteral("and one's own is the last one picked"));

    // the files
    const auto exported = [&](const QString &name, ExportFormat format, int longEdge = 0) {
        const QString path = QDir(scratch).filePath(name);
        doc.exportTo(path, format, longEdge);
        waitUntil([&] { return !doc.isExporting(); }, 300000);
        return path;
    };
    choose(QStringLiteral("1:1"));
    const QString framed = exported(QStringLiteral("framed.tif"), ExportFormat::Tiff16);
    const QString limited = exported(QStringLiteral("framed.jpg"), ExportFormat::Jpeg, 400);
    const QString status = doc.status();
    const QSize shrunk = QImageReader(limited).size();
    const Recipe withOne = doc.recipe();
    click(toggle);
    const QString plain = exported(QStringLiteral("plain.tif"), ExportFormat::Tiff16);
    check(doc.recipe().border && !doc.recipe().shownBorder() && !controls->colourPanel(),
          QStringLiteral("switched off, it is kept to come back to, the colour window put away"));
    click(toggle);
    check(shrunk == QSize(400, 400) && status == QStringLiteral("Exported framed.jpg, 400 × 400"),
          QStringLiteral("a long edge of 400 px is the whole file's: %1 x %2").arg(shrunk.width()).arg(shrunk.height()));
    {
        // a TIFF of the port's ends with its pixels, 16 bits a channel
        const auto open = [](const QString &path, int w, int h) {
            QFile f(path);
            std::vector<uint16_t> px(size_t(w) * h * 3);
            const qint64 bytes = qint64(px.size()) * 2;
            if (!f.open(QIODevice::ReadOnly) || f.size() < bytes || !f.seek(f.size() - bytes)
                || f.read(reinterpret_cast<char *>(px.data()), bytes) != bytes)
                px.clear();
            return px;
        };
        const auto sizeIn = [](const QString &path) {
            // its first directory's width and height, entries 256 and 257
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly))
                return QSize();
            const QByteArray head = f.read(4096);
            const auto *p = reinterpret_cast<const uchar *>(head.constData());
            QSize size;
            for (int i = 0, n = p[8] | p[9] << 8; i < n && 10 + i * 12 + 12 <= head.size(); ++i) {
                const uchar *e = p + 10 + i * 12;
                const int tag = e[0] | e[1] << 8, value = e[8] | e[9] << 8 | e[10] << 16 | e[11] << 24;
                if (tag == 256)
                    size.setWidth(value);
                else if (tag == 257)
                    size.setHeight(value);
            }
            return size;
        };
        const QSize one = sizeIn(plain), two = sizeIn(framed);
        const PrintBorder::Layout l = withOne.border->layout(one.width(), one.height());
        const auto a = open(plain, one.width(), one.height()), b = open(framed, two.width(), two.height());
        const auto made = withOne.border->components(withOne.outputColorSpace);
        const uint16_t want[3] = {uint16_t(float(made[0]) * 65535 + 0.5f), uint16_t(float(made[1]) * 65535 + 0.5f),
                                  uint16_t(float(made[2]) * 65535 + 0.5f)};
        size_t inner = 0, outer = 0;
        const bool right = !a.empty() && !b.empty() && two == QSize(l.width, l.height) && l.width == l.height
            && l.pictureWidth == one.width() && l.pictureHeight == one.height();
        for (int row = 0; right && row < l.height; ++row)
            for (int x = 0; x < l.width; ++x) {
                const uint16_t *at = &b[(size_t(row) * l.width + x) * 3];
                const int px = x - l.x, py = row - l.y;
                const bool in = px >= 0 && py >= 0 && px < l.pictureWidth && py < l.pictureHeight;
                const uint16_t *expected = in ? &a[(size_t(py) * l.pictureWidth + px) * 3] : want;
                if (at[0] != expected[0] || at[1] != expected[1] || at[2] != expected[2])
                    ++(in ? inner : outer);
            }
        check(right && inner == 0 && outer == 0,
              QStringLiteral("a TIFF with one, %1 x %2: every sample of the picture as without, the border's colour exact")
                  .arg(two.width()).arg(two.height()));
    }
    {
        // every format in every output space, on a picture made up here
        const int w = 47, h = 31;
        std::vector<float> linear(size_t(w) * h * 4, 1.0f);
        for (int row = 0; row < h; ++row)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c)
                    linear[(size_t(row) * w + x) * 4 + c] = float((x * 7 + row * 13 + c * 29) % 101) / 90;
        PrintBorder b;
        b.canvas = PrintBorder::Proportion{4, 5};
        b.width = 0.1;
        b.colour = {200 / 255.0, 40 / 255.0, 30 / 255.0};
        const PrintBorder::Layout l = b.layout(w, h);
        QStringList bad;
        for (const char *space : {"sRGB", "Display P3", "ITU-R BT.2020", "ProPhoto RGB"}) {
            const QString bare = QDir(scratch).filePath(QStringLiteral("bare.png")), round = QDir(scratch).filePath(QStringLiteral("round.png"));
            writeExport(linear, w, h, bare, ExportFormat::Png, space, {});
            const QSize said = writeExport(linear, w, h, round, ExportFormat::Png, space, {}, 0, b);
            const QImage one = QImage(bare).convertToFormat(QImage::Format_RGB888), two = QImage(round).convertToFormat(QImage::Format_RGB888);
            const auto made = b.components(space);
            const QRgb want = qRgb(int(made[0] * 255 + 0.5), int(made[1] * 255 + 0.5), int(made[2] * 255 + 0.5));
            bool same = said == QSize(l.width, l.height) && two.size() == said && one.size() == QSize(w, h);
            for (int row = 0; same && row < l.height; ++row)
                for (int x = 0; x < l.width; ++x) {
                    const QPoint in(x - l.x, row - l.y);
                    if (two.pixel(x, row) != (one.rect().contains(in) ? one.pixel(in) : want))
                        same = false;
                }
            if (!same)
                bad << QString::fromLatin1(space);
        }
        check(bad.isEmpty(), QStringLiteral("and a PNG in every output space%1").arg(bad.isEmpty() ? QString() : ": not " + bad.join(", ")));
    }

    // what it stays out of
    Look edited{doc.recipe(), doc.whiteBalance(), doc.customTemperature(), doc.customTint()}, bare = edited;
    bare.recipe.border.reset();
    check(ThumbnailStore::printKey(doc.filePath(), edited) == ThumbnailStore::printKey(doc.filePath(), bare),
          QStringLiteral("the sidebar's picture is the same with one"));
    doc.setCropping(true);
    const QRect cropping = canvas->pictureRect();
    settled();
    check(doc.isWholeFrame() && cropping == whole && canvas->pictureRect() == whole,
          QStringLiteral("while the crop is drawn the frame fills the canvas, without it"));
    shot(QStringLiteral("border-cropping.png"));
    doc.endCropping(true);
    const bool still = canvas->pictureRect() == whole;
    settled();
    check(still && !doc.isWholeFrame() && canvas->pictureRect() != whole,
          QStringLiteral("and after, it is back with the print, not before"));
    window.setMode(MainWindow::Mode::Stills);
    doc.addMask(MaskShape::Oval);
    settled();
    shot(QStringLiteral("border-mask.png"));
    doc.removeMask(doc.selected());
    settled();
    doc.setLoupeOn(true);
    waitUntil([&] { return !doc.loupeImage().isNull(); }, 60000);
    shot(QStringLiteral("border-loupe.png"));
    doc.setLoupeOn(false);

    const PrintBorder mine = *doc.recipe().border;
    const QString first = doc.filePath();
    doc.copySettings();
    doc.showNeighbour(1);
    settled();
    check(doc.filePath() != first && !doc.recipe().border && !toggle->isChecked(), QStringLiteral("another picture has none"));
    doc.pasteSettings();
    settled();
    check(doc.recipe().border == mine, QStringLiteral("until Paste Settings brings it"));
    history.undo();
    settled();
    check(!doc.recipe().border, QStringLiteral("and Ctrl+Z takes it off"));
    history.mouseIsDown = wasDown;
}

// Check for Updates without the network (tests/app's updateCheck): GitHub's
// answer for releases/latest read, this platform's installer its download;
// versions compared number by number; a check due a week after the last;
// Skip This Version passed over by the automatic check only; the dialog with
// the notes; the Help menu's item and Settings' section.
void updateChecks(MainWindow &window)
{
    using Phase = UpdateCheck::Phase;
    std::printf("check for updates\n");
    const QByteArray answer = R"({"tag_name": "v2.10.0", "name": "FLX Film Lab 2.10.0", "draft": false,
        "html_url": "https://github.com/felixjablonka/flx-film-lab/releases/tag/v2.10.0",
        "body": "Version 2.10 adds things.\r\n\r\n### New\r\n- **A thing** that works.\r\n",
        "assets": [{"name": "FLX.Film.Lab.2.10.0.Setup.exe", "browser_download_url": "https://example.invalid/FLX.Film.Lab.2.10.0.Setup.exe"},
                   {"name": "FLX.Film.Lab.dmg", "browser_download_url": "https://example.invalid/FLX.Film.Lab.dmg"}]})";
    const std::optional<UpdateCheck::Release> release = UpdateCheck::parse(answer);
#if defined(Q_OS_WIN)
    const QString file = QStringLiteral("FLX.Film.Lab.2.10.0.Setup.exe");
#else
    const QString file = QStringLiteral("FLX.Film.Lab.dmg");
#endif
    check(release && release->version == QStringLiteral("2.10.0") && release->title == QStringLiteral("FLX Film Lab 2.10.0")
              && release->download.fileName() == file && release->page.toString().endsWith(QStringLiteral("/v2.10.0")),
          QStringLiteral("GitHub's latest release read: its version, title, page and this platform's download (%1)")
              .arg(release ? release->download.fileName() : QStringLiteral("none")));
    check(!UpdateCheck::parse(R"({"message": "Not Found"})"), QStringLiteral("an answer that is not a release is refused"));
    check(UpdateCheck::isNewer(QStringLiteral("2.10.0"), QStringLiteral("2.9.1"))
              && UpdateCheck::isNewer(QStringLiteral("v3.0.0"), QStringLiteral("2.99.99"))
              && !UpdateCheck::isNewer(QStringLiteral("2.2.0"), QStringLiteral("2.2.0"))
              && !UpdateCheck::isNewer(QStringLiteral("2.2"), QStringLiteral("2.2.0"))
              && !UpdateCheck::isNewer(QStringLiteral("2.1.9"), QStringLiteral("2.2.0")),
          QStringLiteral("versions compared number by number: 2.10.0 after 2.9.1, 2.2 the same as 2.2.0"));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 day = 24 * 60 * 60;
    check(UpdateCheck::isDue(std::nullopt, now) && UpdateCheck::isDue(now.addSecs(-7 * day), now)
              && UpdateCheck::isDue(now.addSecs(day), now) && !UpdateCheck::isDue(now.addSecs(-6 * day), now),
          QStringLiteral("an automatic check is due a week after the last one, or never checked, not after six days"));
    if (!release)
        return;
    const UpdateCheck::State newer{Phase::Newer, *release, QStringLiteral("2.2.0"), {}};
    check(UpdateCheck::offer(*release, QStringLiteral("2.2.0"), {}, false) == newer
              && UpdateCheck::offer(*release, QStringLiteral("2.2.0"), QStringLiteral("2.10.0"), false).phase == Phase::None
              && UpdateCheck::offer(*release, QStringLiteral("2.2.0"), QStringLiteral("2.10.0"), true) == newer,
          QStringLiteral("a newer version is offered; once skipped, only a check asked for offers it"));
    check(UpdateCheck::offer(*release, QStringLiteral("2.10.0"), {}, false).phase == Phase::None
              && UpdateCheck::offer(*release, QStringLiteral("2.10.0"), {}, true).phase == Phase::UpToDate,
          QStringLiteral("the newest version says nothing by itself, and so when asked"));

    UpdateCheck updates(QStringLiteral("2.2.0"));
    UpdateDialog dialog(updates, &window);
    updates.setState(newer);
    QCoreApplication::processEvents();
    check(dialog.isVisible() && dialog.notesText().contains(QStringLiteral("A thing that works"))
              && dialog.notesText().contains(QStringLiteral("New")),
          QStringLiteral("the dialog shows a newer version with its notes: %1").arg(dialog.notesText().simplified()));
    updates.skip();
    QCoreApplication::processEvents();
    check(!dialog.isVisible() && appSettings().value(UpdateCheck::kSkippedKey).toString() == QStringLiteral("2.10.0")
              && updates.automatic(),
          QStringLiteral("Skip This Version keeps the version and closes; checking is on until Settings turns it off"));
    appSettings().remove(UpdateCheck::kSkippedKey);
    updates.setState({Phase::Failed, {}, {}, QStringLiteral("GitHub could not be reached")});
    QCoreApplication::processEvents();
    check(dialog.isVisible(), QStringLiteral("a failed check says so"));
    updates.dismiss();

    bool menu = false;
    for (QAction *action : window.findChildren<QAction *>())
        menu = menu || action->text() == QStringLiteral("Check for &Updates…");
    SettingsDialog *settings = window.showSettings();
    bool checkNow = false;
    for (QPushButton *button : settings->findChildren<QPushButton *>())
        checkNow = checkNow || button->text() == QStringLiteral("Check Now");
    UpdateCheck::shared().setAutomatic(false);
    settings->refresh();
    const bool off = !UpdateCheck::shared().automatic() && !appSettings().value(UpdateCheck::kAutomaticKey).toBool();
    appSettings().remove(UpdateCheck::kAutomaticKey);
    settings->refresh();
    settings->close();
    check(menu && checkNow && off && UpdateCheck::shared().automatic(),
          QStringLiteral("Check for Updates… in the Help menu, Check Now and the weekly switch in Settings"));
}

int runSelfTest(MainWindow &window, Document &document, MotionDocument &motion, const QString &pictures,
                const QString &clips, const QString &scratch)
{
    g_failures = 0;
    // Everything, in one go; or the parts FLX_SELF_TEST_PART names, with commas
    // between them: exports, rejects, button, border and masks stand on their own, rest is
    // what is left, so that they can run side by side, each with a DIR of its own.
    const QStringList parts = qEnvironmentVariable("FLX_SELF_TEST_PART").split(QLatin1Char(','), Qt::SkipEmptyParts);
    auto wanted = [&](const char *part) { return parts.isEmpty() || parts.contains(QLatin1String(part)); };
    for (const QString &part : parts)
        if (!QStringList({"rest", "exports", "rejects", "bin", "native", "button", "border", "masks"}).contains(part))
            check(false, QStringLiteral("no part is called %1").arg(part));
    const bool rest = wanted("rest");
    if (rest) {
        listingChecks(scratch);
        pictureChecks(window, document, pictures, scratch);
        if (!clips.isEmpty())
            clipChecks(window, motion, clips, scratch);
        window.setMode(MainWindow::Mode::Stills);
        displayChecks(document, motion, scratch);
        originalChecks(window, document, scratch);
        flagButtonChecks(window, document, scratch);
        toolbarChecks(window);
        menuChecks(window, document, scratch);
        settingsChecks(window, document, scratch);
    }
    if (wanted("exports")) {
        exportFolderChecks(window, scratch);
        exportSubfolderChecks(window, document, motion, pictures, clips, scratch);
    }
    if (rest) {
        filmSettingsChecks(window, document, motion, scratch);
        filmAndPaperChecks(window, document, motion, pictures, scratch);
        orderChecks(window, document, motion, pictures, clips, scratch);
    }
    if (wanted("rejects")) {
        duplicateChecks(document, motion, pictures, clips, scratch);
        placeChecks(window, document, pictures, scratch);
        rejectChecks(window, document, motion, pictures, clips, scratch);
    }
#if defined(Q_OS_WIN)
    if (const QString folders = qEnvironmentVariable("FLX_SELF_TEST_BIN"); wanted("bin") && !folders.isEmpty())
        realBinChecks(window, document, motion, pictures, clips, folders.split(QLatin1Char(';'), Qt::SkipEmptyParts));
    if (parts.contains(QStringLiteral("native")))
        nativeDialogChecks(window, document, pictures, scratch);
#endif
    if (rest)
        gridChecks(window, document, scratch);
    if (wanted("button"))
        exportButtonChecks(window, document, motion, pictures, scratch);
    if (wanted("border")) {
        borderChecks(window, document, pictures, scratch);
        panelWidthChecks(window, document, scratch);
    }
    if (wanted("masks"))
        polygonPointChecks(window, document, pictures, scratch);
    if (rest) {
        printKeptChecks(document, scratch);
        printDecodeChecks(pictures, document.data());
        updateChecks(window);
    }
    if (!parts.isEmpty())
        std::printf("\nthe parts %s alone:", qPrintable(parts.join(QStringLiteral(", "))));
    std::printf(g_failures == 0 ? "\nall app checks pass\n" : "\n%d app check(s) failed\n", g_failures);
    return g_failures;
}
