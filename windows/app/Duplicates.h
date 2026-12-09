#pragma once

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <algorithm>

// Duplicates (Duplicates.swift on the Mac): a second edit of the same RAW
// file or clip, or a third, each with settings, a flag and an undo history of
// its own, and no second file on disk.
//
// An item of a folder is a path: the file's own for the file itself, and for
// a duplicate the file's path with its number after a '#', ".../DSC_0871.NEF#2",
// so that everything keyed by item (the selection, the flags, the histories,
// the thumbnails) tells them apart. Whatever is read for an item reads its
// file; whatever is named or written for it goes through these: the library's
// record, the sidecar, an export's name. A '#' counts only right after the
// file's extension in an item's last part, followed by a number of 2 or more
// and nothing else: ".NEF#2". A folder's "Roll #2", or a file's own '#',
// "Roll #2.NEF", is none.
namespace duplicates {

// 0 for a file; 2, 3, ... for a duplicate. An item, or a record's name.
inline int number(const QString &item)
{
    const qsizetype hash = item.lastIndexOf(QLatin1Char('#'));
    if (hash < 0 || item.indexOf(QLatin1Char('/'), hash) >= 0 || item.indexOf(QLatin1Char('\\'), hash) >= 0)
        return 0;
    // an extension of one to five letters or digits right before it
    const qsizetype dot = item.lastIndexOf(QLatin1Char('.'), hash);
    const qsizetype slash = std::max(item.lastIndexOf(QLatin1Char('/'), hash), item.lastIndexOf(QLatin1Char('\\'), hash));
    if (dot <= slash + 1 || hash - dot < 2 || hash - dot > 6)
        return 0;
    for (qsizetype i = dot + 1; i < hash; ++i)
        if (!item[i].isLetterOrNumber())
            return 0;
    bool ok = false;
    const int n = item.mid(hash + 1).toInt(&ok);
    return ok && n >= 2 && item.mid(hash + 1) == QString::number(n) ? n : 0;
}

inline bool isDuplicate(const QString &item) { return number(item) > 0; }

// The file an item is of: itself, or the file a duplicate is of.
inline QString file(const QString &item)
{
    return isDuplicate(item) ? item.left(item.lastIndexOf(QLatin1Char('#'))) : item;
}

// Duplicate `n` of the file `item` is of.
inline QString of(const QString &item, int n)
{
    return file(item) + QLatin1Char('#') + QString::number(n);
}

// As the sidebar, the title and the batches name it: "DSC_0871.NEF", "DSC_0871.NEF 2".
inline QString name(const QString &item)
{
    const QString base = QFileInfo(file(item)).fileName();
    return isDuplicate(item) ? base + QLatin1Char(' ') + QString::number(number(item)) : base;
}

// Its record's name in the library's folder file: "DSC_0871.NEF", "DSC_0871.NEF#2".
inline QString recordName(const QString &item)
{
    const QString base = QFileInfo(file(item)).fileName();
    return isDuplicate(item) ? base + QLatin1Char('#') + QString::number(number(item)) : base;
}

// The start of an export's name, before its film's: "DSC_0871", "DSC_0871-2".
inline QString exportStem(const QString &item)
{
    const QString stem = QFileInfo(file(item)).completeBaseName();
    return isDuplicate(item) ? stem + QLatin1Char('-') + QString::number(number(item)) : stem;
}

// The folder an item is in.
inline QString folder(const QString &item)
{
    return QFileInfo(file(item)).absolutePath();
}

// The item a record's name in `folder` stands for: "DSC_0871.NEF#2" is
// duplicate 2 of DSC_0871.NEF; any other name, the file of that name.
inline QString itemNamed(const QString &recordName, const QString &folder)
{
    // the record's name is the item's last part, '#' and number and all
    return QDir(folder).filePath(recordName);
}

} // namespace duplicates
