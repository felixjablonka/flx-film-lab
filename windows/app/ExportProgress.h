#pragma once

#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>
#include <utility>
#include <vector>

// An export of several, or of one clip: how far it is, how it ended, and what
// keeps it going (ExportProgress.swift). ExportButton shows it.
struct ExportProgress {
    int done = 0, total = 0;
    QString current, folder;
    // How much work each is beside the others, a clip's file size. None: all
    // the same, as pictures.
    std::vector<double> weights;
    // When it began, in milliseconds of `now`.
    qint64 started = now();
    bool operator==(const ExportProgress &) const = default;

    static qint64 now();
    // How much of it is done, `part` of the one being written included.
    double fraction(double part = 0) const;
    // How long the rest takes at the pace so far, in words; empty while there
    // is too little to go by.
    QString timeLeft(double part = 0, std::optional<qint64> at = std::nullopt) const;
    static QString words(double secondsLeft);
};

// How an export ended, for the panel under the button if it is open.
struct ExportResult {
    QString title, folder;
    // what could not be written, each with why
    QStringList failures;
    bool operator==(const ExportResult &) const = default;

    // A batch's; `noun` "print" or "clip".
    static ExportResult batch(int done, int total, const QString &noun, bool cancelled, const QString &folder,
                              const QStringList &failures);
};

// What to ask before quitting while exports run: what the message says, and
// the line under it. Nothing with nothing that would be lost. One picture
// alone is not asked about: it is a few seconds, and finished.
std::optional<std::pair<QString, QString>> quitQuestion(const std::optional<ExportProgress> &pictures,
                                                        const std::optional<ExportProgress> &clips, bool oneClip);

// Keeps the PC awake while an export runs: it would stop where it was once
// Windows went to sleep by itself. The screen still goes dark, and a closed
// lid still sleeps. For the main thread alone, whose request Windows keeps.
class StayAwake
{
public:
    StayAwake() = default;
    ~StayAwake() { set(false); }
    StayAwake(const StayAwake &) = delete;
    StayAwake &operator=(const StayAwake &) = delete;

    void set(bool on);
    // Whether any export is asking, as Windows itself has it there.
    static bool asked();

private:
    bool m_on = false;
};
