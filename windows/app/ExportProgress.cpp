#include "ExportProgress.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef small
#endif

qint64 ExportProgress::now()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

double ExportProgress::fraction(double part) const
{
    if (total <= 0)
        return 0;
    part = std::clamp(part, 0.0, 1.0);
    const double all = std::accumulate(weights.begin(), weights.end(), 0.0);
    if (int(weights.size()) != total || all <= 0)
        return std::min((done + part) / total, 1.0);
    const int whole = std::clamp(done, 0, total);
    const double behind = std::accumulate(weights.begin(), weights.begin() + whole, 0.0);
    return std::min((behind + (whole < total ? weights[size_t(whole)] * part : 0)) / all, 1.0);
}

QString ExportProgress::timeLeft(double part, std::optional<qint64> at) const
{
    const double share = fraction(part), gone = double(at.value_or(now()) - started) / 1000;
    if (share <= 0 || gone < 3)
        return {};
    return words(gone * (1 - share) / share);
}

QString ExportProgress::words(double secondsLeft)
{
    if (secondsLeft < 60)
        return QStringLiteral("Less than a minute left");
    const int minutes = int(std::ceil(secondsLeft / 60));
    if (minutes <= 90)
        return QStringLiteral("About %1 min left").arg(minutes);
    const int fives = int(std::ceil(secondsLeft / 300)) * 5;
    return QStringLiteral("About %1 h%2 left")
        .arg(fives / 60)
        .arg(fives % 60 == 0 ? QString() : QStringLiteral(" %1 min").arg(fives % 60));
}

ExportResult ExportResult::batch(int done, int total, const QString &noun, bool cancelled, const QString &folder,
                                 const QStringList &failures)
{
    const QString title =
        cancelled            ? QStringLiteral("Export stopped after %1 of %2").arg(done).arg(total)
        : failures.isEmpty() ? QStringLiteral("Exported %1 %2%3").arg(total).arg(noun, total == 1 ? QString() : QStringLiteral("s"))
                             : QStringLiteral("Exported %1 of %2 %3s").arg(total - failures.size()).arg(total).arg(noun);
    return {title, folder, failures};
}

std::optional<std::pair<QString, QString>> quitQuestion(const std::optional<ExportProgress> &pictures,
                                                        const std::optional<ExportProgress> &clips, bool oneClip)
{
    QStringList titles, texts;
    if (pictures) {
        titles << QStringLiteral("Pictures are still being exported.");
        texts << QStringLiteral("%1 of %2 are done. If you quit, the picture being written now is finished, and the "
                                "rest are not exported.").arg(pictures->done).arg(pictures->total);
    }
    if (clips) {
        titles << QStringLiteral("Clips are still being exported.");
        texts << QStringLiteral("%1 of %2 are done. If you quit, the clip being written now is not kept, and the rest "
                                "are not exported.").arg(clips->done).arg(clips->total);
    } else if (oneClip) {
        titles << QStringLiteral("A clip is still being exported.");
        texts << QStringLiteral("If you quit now, it is not kept.");
    }
    if (titles.isEmpty())
        return std::nullopt;
    return std::pair(titles.size() == 1 ? titles.first() : QStringLiteral("Pictures and clips are still being exported."),
                     texts.join(QStringLiteral("\n\n")));
}

namespace {
// Stills and Motion may each export at once: the last to end lets go.
int g_awake = 0;
}

void StayAwake::set(bool on)
{
    if (on == m_on)
        return;
    m_on = on;
    g_awake += on ? 1 : -1;
#if defined(Q_OS_WIN)
    SetThreadExecutionState(g_awake > 0 ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
#endif
}

bool StayAwake::asked()
{
#if defined(Q_OS_WIN)
    // answers with the state kept until now, and without ES_CONTINUOUS leaves it
    return SetThreadExecutionState(ES_SYSTEM_REQUIRED) & ES_SYSTEM_REQUIRED;
#else
    return g_awake > 0;
#endif
}
