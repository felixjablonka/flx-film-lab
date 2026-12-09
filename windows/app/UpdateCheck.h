#pragma once

#include <QDateTime>
#include <QDialog>
#include <QObject>
#include <QString>
#include <QUrl>

#include <optional>

class QLabel;
class QNetworkAccessManager;
class QPushButton;
class QTextBrowser;
class QWidget;

// Check for Updates (UpdateCheck.swift on the Mac): whether a newer FLX Film
// Lab has been released. Once a week at launch, unless Settings turns it off,
// and from the Help menu at any time. It asks GitHub's API for the latest
// published release of the public repository, one HTTPS request that carries
// nothing but the app's version, and offers that release's installer to
// download. The app installs nothing itself. Main thread only.
class UpdateCheck : public QObject
{
    Q_OBJECT
public:
    // The settings, under the Mac's names: Settings' switch (on unless
    // turned off), the last check that reached GitHub, and the version Skip
    // This Version passed over.
    static constexpr const char *kAutomaticKey = "checkForUpdates";
    static constexpr const char *kLastCheckKey = "lastUpdateCheck";
    static constexpr const char *kSkippedKey = "skippedUpdate";
    // A week between automatic checks; the first a while after launch, so it
    // never competes with opening a picture.
    static constexpr qint64 kIntervalSeconds = 7 * 24 * 60 * 60;
    static constexpr int kLaunchDelayMs = 15000;

    // A published release, as GitHub's API describes it.
    struct Release {
        QString version;        // "2.3.0"
        QString title;          // "FLX Film Lab 2.3.0"
        QString notes;          // the release text, in GitHub's Markdown
        QUrl page;              // the release on GitHub
        QUrl download;          // its installer (its disk image on a Mac), or empty
        bool operator==(const Release &) const = default;
    };
    enum class Phase { None, Checking, Newer, UpToDate, Failed };
    // What the update dialog shows.
    struct State {
        Phase phase = Phase::None;
        Release release;        // Newer
        QString current;        // Newer, UpToDate
        QString why;            // Failed
        bool operator==(const State &) const = default;
    };

    // The app's own, for its version (QApplication::applicationVersion).
    static UpdateCheck &shared();
    explicit UpdateCheck(QString currentVersion, QObject *parent = nullptr);

    const State &state() const { return m_state; }
    void setState(State state);
    std::optional<QDateTime> lastCheck() const;
    bool automatic() const;
    void setAutomatic(bool on);

    // Once, after the window first shows: a check a while later, if one is due.
    void scheduleLaunchCheck();
    // An automatic check: with Settings' switch on and a week after the last
    // one, silent unless there is a newer version not skipped. One that
    // cannot reach GitHub is tried again at the next launch.
    void checkIfDue(const QDateTime &now = QDateTime::currentDateTimeUtc());
    // Check for Updates…: now, whatever the setting, the week and the
    // version skipped, saying what it found.
    void checkNow();
    // Skip This Version: automatic checks pass over it from now on.
    void skip();
    void dismiss();

    // What a check that found `release` shows: a newer version, unless an
    // automatic check finds the one skipped; that this version is the
    // newest, for a check asked for; otherwise nothing.
    static State offer(const Release &release, const QString &current, const QString &skipped, bool manual);
    static bool isDue(const std::optional<QDateTime> &lastCheck, const QDateTime &now);
    // Number by number: 2.10.0 after 2.9.1, 2.2 the same as 2.2.0.
    static bool isNewer(const QString &version, const QString &current);
    // GitHub's answer for releases/latest; none if it is not a release.
    static std::optional<Release> parse(const QByteArray &json);
    static QUrl latestUrl();

signals:
    void stateChanged();
    void lastCheckChanged();

private:
    void fetch(bool manual);

    QString m_current;
    State m_state;
    QNetworkAccessManager *m_network = nullptr;
    bool m_launched = false;
};

// Software Update: checking, a newer version with its release notes, this
// one the newest, or why the check failed. Follows the check's state; not
// modal, so the app stays in use behind it.
class UpdateDialog : public QDialog
{
public:
    UpdateDialog(UpdateCheck &updates, QWidget *parent = nullptr);
    // the notes as shown, for the self-test
    QString notesText() const;

protected:
    void reject() override;

private:
    void refresh();

    UpdateCheck &m_updates;
    QLabel *m_icon, *m_title, *m_detail;
    QTextBrowser *m_notes;
    QPushButton *m_skip, *m_page, *m_later, *m_download, *m_ok;
};
