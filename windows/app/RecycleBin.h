#pragma once

#include <QString>

#include <optional>

// Moves a file to the Recycle Bin, from where Explorer restores it, and never
// deletes one outright: where the bin would not take it (a network drive, a
// memory card, a bin turned off, a file larger than the bin holds), the file
// stays where it is. Nothing once it is in the bin, else why it is not, in
// words for the person. `where`, if given, is the file's place in the bin.
//
// A file still being read (a clip's sound or thumbnail, a picture being
// decoded) cannot be moved on Windows: it is waited for, three seconds at
// most. Any thread.
std::optional<QString> moveToRecycleBin(const QString &path, QString *where = nullptr);

// Whether nothing holds the file open any more, as moving it on Windows
// needs: asked again until `ms` have passed. Elsewhere always.
bool waitUntilLetGo(const QString &path, int ms);
