#include "UpdateCheck.h"

#include "AppSettings.h"
#include "Theme.h"

#include <QApplication>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

namespace {

std::vector<int> numbers(QString version)
{
    if (version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        version.remove(0, 1);
    std::vector<int> out;
    for (const QString &part : version.split(QLatin1Char('.'))) {
        int digits = 0;
        while (digits < part.size() && part[digits].isDigit())
            ++digits;
        out.push_back(part.left(digits).toInt());
    }
    return out;
}

// The file a release offers this platform: Windows' installer, a Mac's disk image.
bool forThisPlatform(const QString &name)
{
#if defined(Q_OS_WIN)
    return name.endsWith(QStringLiteral("Setup.exe"), Qt::CaseInsensitive);
#else
    return name.endsWith(QStringLiteral(".dmg"), Qt::CaseInsensitive);
#endif
}

} // namespace

UpdateCheck &UpdateCheck::shared()
{
    static UpdateCheck *updates = new UpdateCheck(QApplication::applicationVersion());
    return *updates;
}

UpdateCheck::UpdateCheck(QString currentVersion, QObject *parent)
    : QObject(parent), m_current(std::move(currentVersion))
{
}

void UpdateCheck::setState(State state)
{
    if (state == m_state)
        return;
    m_state = std::move(state);
    emit stateChanged();
}

std::optional<QDateTime> UpdateCheck::lastCheck() const
{
    const QDateTime at = QDateTime::fromString(appSettings().value(kLastCheckKey).toString(), Qt::ISODate);
    return at.isValid() ? std::optional(at) : std::nullopt;
}

bool UpdateCheck::automatic() const
{
    return appSettings().value(kAutomaticKey, true).toBool();
}

void UpdateCheck::setAutomatic(bool on)
{
    appSettings().setValue(kAutomaticKey, on);
}

void UpdateCheck::scheduleLaunchCheck()
{
    if (m_launched)
        return;
    m_launched = true;
    QTimer::singleShot(kLaunchDelayMs, this, [this] { checkIfDue(); });
}

void UpdateCheck::checkIfDue(const QDateTime &now)
{
    if (!automatic() || m_current.isEmpty() || !isDue(lastCheck(), now))
        return;
    fetch(false);
}

void UpdateCheck::checkNow()
{
    if (m_state.phase == Phase::Checking)
        return;
    if (m_current.isEmpty()) {
        setState({Phase::Failed, {}, {}, QStringLiteral("This build of the app has no version to compare.")});
        return;
    }
    setState({Phase::Checking, {}, {}, {}});
    fetch(true);
}

void UpdateCheck::skip()
{
    appSettings().setValue(kSkippedKey, m_state.release.version);
    setState({});
}

void UpdateCheck::dismiss()
{
    setState({});
}

void UpdateCheck::fetch(bool manual)
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest request(latestUrl());
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("FLX-Film-Lab/%1").arg(m_current));
    request.setTransferTimeout(20000);
    // nothing kept: no cache, no cookies
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, manual] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        std::optional<Release> release;
        QString why;
        if (status == 0)
            why = QStringLiteral("GitHub could not be reached: %1").arg(reply->errorString());
        else if (status != 200)
            why = QStringLiteral("GitHub answered with status %1. Try again later.").arg(status);
        else if (!(release = parse(reply->readAll())))
            why = QStringLiteral("GitHub's answer could not be read.");
        if (!release) {
            if (manual)
                setState({Phase::Failed, {}, {}, why});
            return;
        }
        appSettings().setValue(kLastCheckKey, QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        emit lastCheckChanged();
        const QString skipped = manual ? QString() : appSettings().value(kSkippedKey).toString();
        const State shown = offer(*release, m_current, skipped, manual);
        if (manual || shown.phase != Phase::None)
            setState(shown);
    });
}

UpdateCheck::State UpdateCheck::offer(const Release &release, const QString &current, const QString &skipped, bool manual)
{
    if (isNewer(release.version, current)) {
        if (!manual && release.version == skipped)
            return {};
        return {Phase::Newer, release, current, {}};
    }
    return manual ? State{Phase::UpToDate, {}, current, {}} : State{};
}

bool UpdateCheck::isDue(const std::optional<QDateTime> &lastCheck, const QDateTime &now)
{
    return !lastCheck || lastCheck->secsTo(now) >= kIntervalSeconds || now < *lastCheck;
}

bool UpdateCheck::isNewer(const QString &version, const QString &current)
{
    const std::vector<int> a = numbers(version), b = numbers(current);
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        const int x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x > y;
    }
    return false;
}

std::optional<UpdateCheck::Release> UpdateCheck::parse(const QByteArray &json)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QString tag = o.value(QStringLiteral("tag_name")).toString();
    const QUrl page(o.value(QStringLiteral("html_url")).toString());
    if (tag.isEmpty() || !page.isValid() || page.isEmpty())
        return std::nullopt;
    Release r;
    QStringList parts;
    for (int n : numbers(tag))
        parts << QString::number(n);
    r.version = parts.join(QLatin1Char('.'));
    r.title = o.value(QStringLiteral("name")).toString(QStringLiteral("FLX Film Lab %1").arg(r.version));
    r.notes = o.value(QStringLiteral("body")).toString();
    r.page = page;
    for (const QJsonValue &a : o.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject asset = a.toObject();
        if (forThisPlatform(asset.value(QStringLiteral("name")).toString()))
            r.download = QUrl(asset.value(QStringLiteral("browser_download_url")).toString());
    }
    return r;
}

QUrl UpdateCheck::latestUrl()
{
    return QUrl(QStringLiteral("https://api.github.com/repos/felixjablonka/flx-film-lab/releases/latest"));
}

// MARK: - The dialog

UpdateDialog::UpdateDialog(UpdateCheck &updates, QWidget *parent) : QDialog(parent), m_updates(updates)
{
    setWindowTitle(QStringLiteral("Software Update"));
    setModal(false);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(14);

    auto *top = new QHBoxLayout;
    top->setSpacing(16);
    m_icon = new QLabel;
    m_icon->setPixmap(QApplication::windowIcon().pixmap(QSize(56, 56)));
    top->addWidget(m_icon, 0, Qt::AlignTop);
    auto *texts = new QVBoxLayout;
    texts->setSpacing(4);
    m_title = new QLabel;
    QFont bold = theme::label();
    bold.setBold(true);
    if (bold.pixelSize() > 0)
        bold.setPixelSize(qRound(bold.pixelSize() * 1.15));
    else
        bold.setPointSizeF(bold.pointSizeF() * 1.15);
    m_title->setFont(bold);
    m_detail = new QLabel;
    m_detail->setWordWrap(true);
    m_detail->setFont(theme::label());
    QPalette secondary = m_detail->palette();
    secondary.setColor(QPalette::WindowText, theme::secondary());
    m_detail->setPalette(secondary);
    texts->addWidget(m_title);
    texts->addWidget(m_detail);
    top->addLayout(texts, 1);
    layout->addLayout(top);

    m_notes = new QTextBrowser;
    m_notes->setOpenExternalLinks(true);
    m_notes->setFixedHeight(280);
    m_notes->setFrameShape(QFrame::NoFrame);
    m_notes->setStyleSheet(QStringLiteral("QTextBrowser { background: #1e1e1e; border-radius: 6px; padding: 8px; }"));
    // lists indented as the Mac's notes are, not Qt's 40 px
    m_notes->document()->setIndentWidth(14);
    layout->addWidget(m_notes);

    auto *buttons = new QHBoxLayout;
    m_skip = new QPushButton(QStringLiteral("Skip This Version"));
    m_page = new QPushButton(QStringLiteral("Release Page"));
    m_page->setFlat(true);
    m_page->setCursor(Qt::PointingHandCursor);
    m_page->setStyleSheet(QStringLiteral("QPushButton { color: %1; border: none; }").arg(theme::accent().name()));
    m_later = new QPushButton(QStringLiteral("Remind Me Later"));
    m_download = new QPushButton(QStringLiteral("Download"));
    m_ok = new QPushButton(QStringLiteral("OK"));
    for (QPushButton *b : {m_skip, m_page, m_later, m_download, m_ok})
        b->setAutoDefault(false);
    buttons->addWidget(m_skip);
    buttons->addWidget(m_page);
    buttons->addStretch(1);
    buttons->addWidget(m_later);
    buttons->addWidget(m_download);
    buttons->addWidget(m_ok);
    layout->addLayout(buttons);

    connect(m_skip, &QPushButton::clicked, this, [this] { m_updates.skip(); });
    connect(m_page, &QPushButton::clicked, this,
            [this] { QDesktopServices::openUrl(m_updates.state().release.page); });
    connect(m_later, &QPushButton::clicked, this, [this] { m_updates.dismiss(); });
    connect(m_download, &QPushButton::clicked, this, [this] {
        const UpdateCheck::Release &r = m_updates.state().release;
        QDesktopServices::openUrl(r.download.isValid() && !r.download.isEmpty() ? r.download : r.page);
        m_updates.dismiss();
    });
    connect(m_ok, &QPushButton::clicked, this, [this] { m_updates.dismiss(); });
    connect(&m_updates, &UpdateCheck::stateChanged, this, [this] { refresh(); });
    setFixedWidth(560);
    refresh();
}

QString UpdateDialog::notesText() const
{
    return m_notes->toPlainText();
}

void UpdateDialog::reject()
{
    // Esc or the window's close button: as Remind Me Later
    m_updates.dismiss();
    QDialog::reject();
}

void UpdateDialog::refresh()
{
    using Phase = UpdateCheck::Phase;
    const UpdateCheck::State &s = m_updates.state();
    if (s.phase == Phase::None) {
        hide();
        return;
    }
    const bool newer = s.phase == Phase::Newer;
    for (QWidget *w : std::initializer_list<QWidget *>{m_notes, m_skip, m_page, m_later, m_download})
        w->setVisible(newer);
    m_ok->setVisible(s.phase == Phase::UpToDate || s.phase == Phase::Failed);
    m_detail->setVisible(newer || s.phase == Phase::Failed);
    switch (s.phase) {
    case Phase::Checking:
        m_title->setText(QStringLiteral("Checking for updates…"));
        break;
    case Phase::Newer:
        m_title->setText(QStringLiteral("FLX Film Lab %1 is available").arg(s.release.version));
#if defined(Q_OS_WIN)
        m_detail->setText(QStringLiteral("You have %1. Download the installer and run it: it updates the app in "
                                         "place and keeps your settings.").arg(s.current));
#else
        m_detail->setText(QStringLiteral("You have %1. Download the new version, then replace the app with it.")
                              .arg(s.current));
#endif
        m_notes->document()->setMarkdown(s.release.notes, QTextDocument::MarkdownDialectGitHub);
        break;
    case Phase::UpToDate:
        m_title->setText(QStringLiteral("FLX Film Lab %1 is the newest version.").arg(s.current));
        break;
    case Phase::Failed:
        m_title->setText(QStringLiteral("Could not check for updates."));
        m_detail->setText(s.why);
        break;
    case Phase::None:
        break;
    }
    m_download->setDefault(newer);
    m_ok->setDefault(!newer);
    adjustSize();
    if (!isVisible())
        show();
    raise();
    activateWindow();
}
