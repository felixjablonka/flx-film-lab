#pragma once

#include "Duplicates.h"
#include "ImageLibrary.h"

#include <QString>
#include <QStringList>

#include <map>
#include <set>
#include <utility>
#include <vector>

// Delete Rejected (Rejects.swift on the Mac): the folder's rejects to the
// Recycle Bin, once confirmed.
//
// Nothing is ever deleted outright: a file and the settings saved beside it
// go to the Recycle Bin, from where Explorer restores them. A duplicate is
// not a file, so a rejected one goes alone; and a file goes only if no
// duplicate of it is still wanted, as they would all go with it.
struct RejectedPlan {
    // The files to move to the bin, with whatever duplicates they have.
    std::vector<QString> files;
    // The rejected duplicates of files that stay.
    std::vector<QString> duplicates;
    // The rejected files that stay: a duplicate of theirs is not rejected.
    std::vector<QString> kept;

    RejectedPlan() = default;
    RejectedPlan(const std::vector<QString> &items, const std::map<QString, ImageLibrary::Flag> &flags)
    {
        const auto rejected = [&](const QString &item) {
            const auto it = flags.find(item);
            return it != flags.end() && it->second == ImageLibrary::Flag::Reject;
        };
        std::set<QString> wanted, going;
        for (const QString &item : items)
            if (::duplicates::isDuplicate(item) && !rejected(item))
                wanted.insert(::duplicates::file(item));
        for (const QString &item : items)
            if (!::duplicates::isDuplicate(item) && rejected(item))
                (wanted.count(item) ? kept : files).push_back(item);
        going.insert(files.begin(), files.end());
        for (const QString &item : items)
            if (::duplicates::isDuplicate(item) && rejected(item) && !going.count(::duplicates::file(item)))
                duplicates.push_back(item);
    }

    // Nothing to delete: no rejects, or only ones that stay.
    bool isEmpty() const { return files.empty() && duplicates.empty(); }

    // What the confirmation asks, and says, `noun` being picture or clip.
    std::pair<QString, QString> question(const QString &noun) const
    {
        const auto name = [](const QString &item) { return ::duplicates::name(item); };
        QString title;
        if (files.size() == 1)
            title = QStringLiteral("Move the rejected %1 %2 to the Recycle Bin?").arg(noun, name(files[0]));
        else if (!files.empty())
            title = QStringLiteral("Move %1 rejected %2s to the Recycle Bin?").arg(files.size()).arg(noun);
        else if (duplicates.size() == 1)
            title = QStringLiteral("Delete the rejected duplicate %1?").arg(name(duplicates[0]));
        else if (!duplicates.empty())
            title = QStringLiteral("Delete %1 rejected duplicates?").arg(duplicates.size());
        else
            title = kept.empty() ? QStringLiteral("No %1 here is rejected").arg(noun)
                                 : QStringLiteral("Nothing to delete");
        QStringList text;
        if (files.size() == 1)
            text << QStringLiteral("The file goes to the Recycle Bin, with any settings saved beside it, and can be "
                                   "restored from there.");
        else if (!files.empty())
            text << QStringLiteral("The files go to the Recycle Bin, with any settings saved beside them, and can be "
                                   "restored from there.");
        if (!duplicates.empty() && files.empty())
            text << (duplicates.size() == 1 ? QStringLiteral("Its settings go. The file stays.")
                                            : QStringLiteral("Their settings go. The files stay."));
        else if (duplicates.size() == 1)
            text << QStringLiteral("The rejected duplicate %1 is deleted too; its file stays.").arg(name(duplicates[0]));
        else if (!duplicates.empty())
            text << QStringLiteral("%1 rejected duplicates are deleted too; their files stay.").arg(duplicates.size());
        if (kept.size() == 1)
            text << QStringLiteral("%1 stays: a duplicate of it is not rejected.").arg(name(kept[0]));
        else if (!kept.empty())
            text << QStringLiteral("%1 rejected %2s stay: each has a duplicate that is not rejected.")
                        .arg(kept.size()).arg(noun);
        return {title, text.join(QLatin1Char(' '))};
    }
};
