#include "RecycleBin.h"

#include <QFile>

#if defined(Q_OS_WIN)
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSettings>
#include <QThread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

const wchar_t *wide(const QString &s)
{
    return reinterpret_cast<const wchar_t *>(s.utf16());
}

// What the person's settings for the drive's bin say against it (the Recycle
// Bin's Properties in Explorer): turned off, or too small for this file. Qt
// asks Windows as well whether a file would be recycled, as it is about to go.
std::optional<QString> refusedByBin(const QString &native)
{
    wchar_t mount[MAX_PATH + 1] = {}, volume[MAX_PATH + 1] = {};
    if (!GetVolumePathNameW(wide(native), mount, MAX_PATH + 1)
        || !GetVolumeNameForVolumeMountPointW(mount, volume, MAX_PATH + 1))
        return std::nullopt;
    // \\?\Volume{...}\ names the bin's settings by what is in the braces
    const QString name = QString::fromWCharArray(volume);
    const qsizetype open = name.indexOf(QLatin1Char('{')), close = name.indexOf(QLatin1Char('}'));
    if (open < 0 || close < open)
        return std::nullopt;
    const QSettings bin(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\"
                                       "BitBucket\\Volume\\") + name.mid(open, close - open + 1),
                        QSettings::NativeFormat);
    if (bin.value(QStringLiteral("NukeOnDelete")).toUInt() == 1)
        return QStringLiteral("the Recycle Bin is turned off for its drive");
    const qint64 megabytes = bin.value(QStringLiteral("MaxCapacity")).toUInt();
    if (megabytes > 0 && QFileInfo(native).size() >= megabytes * 1024 * 1024)
        return QStringLiteral("it is larger than the Recycle Bin of its drive holds");
    return std::nullopt;
}

// A drive Windows gives no Recycle Bin: a share, a memory card, a USB stick.
bool hasNoBin(const QString &native)
{
    wchar_t mount[MAX_PATH + 1] = {};
    if (!GetVolumePathNameW(wide(native), mount, MAX_PATH + 1))
        return false;
    const UINT kind = GetDriveTypeW(mount);
    return kind == DRIVE_REMOTE || kind == DRIVE_REMOVABLE || kind == DRIVE_CDROM;
}

} // namespace
#endif

bool waitUntilLetGo([[maybe_unused]] const QString &path, [[maybe_unused]] int ms)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(path);
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        const HANDLE file = CreateFileW(wide(native), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            return true;
        }
        // anything else that is wrong, moving it says
        if (GetLastError() != ERROR_SHARING_VIOLATION)
            return true;
        if (clock.elapsed() >= ms)
            return false;
        QThread::msleep(50);
    }
#else
    return true;
#endif
}

std::optional<QString> moveToRecycleBin(const QString &path, QString *where)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(path);
    if (!waitUntilLetGo(path, 3000))
        return QStringLiteral("another program has it open");
    if (const auto refused = refusedByBin(native))
        return refused;
#endif
    // Qt refuses, too, what Windows would delete rather than recycle
    // (FileOperationProgressSink::PreDeleteItem)
    QFile file(path);
    if (file.moveToTrash()) {
        if (where)
            *where = file.fileName();
        return std::nullopt;
    }
#if defined(Q_OS_WIN)
    if (hasNoBin(native))
        return QStringLiteral("its drive has no Recycle Bin");
#endif
    return file.errorString();
}
