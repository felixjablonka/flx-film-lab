#include "ExportSubfolder.h"

#include "AppSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QThread>

#include <algorithm>
#include <stdexcept>

namespace {

const QString kMonth = QStringLiteral("YYYYMM");
constexpr const char *kKey = "exportSubfolder", *kNameKey = "exportSubfolderName", *kDateKey = "exportSubfolderDate",
                     *kSeparatorKey = "exportSubfolderSeparator";

// As the Mac keeps them.
QString value(SubfolderPart part)
{
    switch (part) {
    case SubfolderPart::Shot: return QStringLiteral("shot");
    case SubfolderPart::Last: return QStringLiteral("last");
    case SubfolderPart::Source: return QStringLiteral("source");
    case SubfolderPart::Exported: return QStringLiteral("exported");
    case SubfolderPart::Make: return QStringLiteral("make");
    case SubfolderPart::Model: return QStringLiteral("model");
    case SubfolderPart::Film: return QStringLiteral("film");
    case SubfolderPart::Own: return QStringLiteral("name");
    }
    return {};
}

QString number(int n, int digits)
{
    return QStringLiteral("%1").arg(n, digits, 10, QLatin1Char('0'));
}

bool isFolder(const QString &path)
{
    return !path.isEmpty() && QFileInfo(path).isDir();
}

} // namespace

const std::vector<SubfolderPart> &subfolderParts()
{
    static const std::vector<SubfolderPart> all{SubfolderPart::Shot, SubfolderPart::Last, SubfolderPart::Exported, SubfolderPart::Source,
                                                SubfolderPart::Make, SubfolderPart::Model, SubfolderPart::Film,
                                                SubfolderPart::Own};
    return all;
}

QString subfolderPartTitle(SubfolderPart part)
{
    switch (part) {
    case SubfolderPart::Shot: return QStringLiteral("Date of first shot");
    case SubfolderPart::Last: return QStringLiteral("Date of last shot");
    case SubfolderPart::Source: return QStringLiteral("Source folder");
    case SubfolderPart::Exported: return QStringLiteral("Date of export");
    case SubfolderPart::Make: return QStringLiteral("Camera brand");
    case SubfolderPart::Model: return QStringLiteral("Camera model");
    case SubfolderPart::Film: return QStringLiteral("Film");
    case SubfolderPart::Own: return QStringLiteral("Your own text");
    }
    return {};
}

ExportSubfolder::ExportSubfolder(std::initializer_list<SubfolderPart> parts)
{
    for (SubfolderPart part : parts)
        add(part);
}

void ExportSubfolder::add(SubfolderPart part)
{
    if (!has(part))
        m_parts.push_back(part);
}

ExportSubfolder ExportSubfolder::fromValue(const QString &stored)
{
    ExportSubfolder subfolder;
    for (const QString &word : stored.split(QLatin1Char('+')))
        for (SubfolderPart part : subfolderParts())
            if (::value(part) == word)
                subfolder.add(part);
    return subfolder;
}

QString ExportSubfolder::value() const
{
    QStringList words;
    for (SubfolderPart part : m_parts)
        words << ::value(part);
    return words.isEmpty() ? QStringLiteral("none") : words.join(QLatin1Char('+'));
}

bool ExportSubfolder::has(SubfolderPart part) const
{
    return std::find(m_parts.begin(), m_parts.end(), part) != m_parts.end();
}

bool ExportSubfolder::joinsSpan() const
{
    const auto own = std::find(m_parts.begin(), m_parts.end(), SubfolderPart::Own);
    if (own == m_parts.begin() || own == m_parts.end() || own + 1 == m_parts.end())
        return false;
    const SubfolderPart before = own[-1], after = own[1];
    return (before == SubfolderPart::Shot && after == SubfolderPart::Last)
           || (before == SubfolderPart::Last && after == SubfolderPart::Shot);
}

void ExportSubfolder::remove(SubfolderPart part)
{
    m_parts.erase(std::remove(m_parts.begin(), m_parts.end(), part), m_parts.end());
}

void ExportSubfolder::move(SubfolderPart part, size_t place)
{
    if (!has(part))
        return;
    remove(part);
    m_parts.insert(m_parts.begin() + std::ptrdiff_t(std::min(place, m_parts.size())), part);
}

QString ExportSubfolder::kinds() const
{
    QStringList kinds;
    if (namesCamera())
        kinds << QStringLiteral("camera");
    if (has(SubfolderPart::Film))
        kinds << QStringLiteral("film");
    return kinds.join(QStringLiteral(" and "));
}

ExportSubfolder exportSubfolder()
{
    return ExportSubfolder::fromValue(appSettings().value(kKey).toString());
}

void setExportSubfolder(const ExportSubfolder &subfolder)
{
    appSettings().setValue(kKey, subfolder.value());
}

const QStringList &exportSubfolderSeparators()
{
    static const QStringList all{"space", "hyphen", "underscore"};
    return all;
}

QString exportSubfolderSeparator()
{
    const QString stored = appSettings().value(kSeparatorKey).toString();
    return exportSubfolderSeparators().contains(stored) ? stored : exportSubfolderSeparators().front();
}

void setExportSubfolderSeparator(const QString &separator)
{
    appSettings().setValue(kSeparatorKey, separator);
}

QString exportSubfolderName()
{
    return appSettings().value(kNameKey).toString();
}

void setExportSubfolderName(const QString &name)
{
    if (name.isEmpty())
        appSettings().remove(kNameKey);
    else
        appSettings().setValue(kNameKey, name);
}

const QStringList &exportDateStyles()
{
    static const QStringList styles{"YYYYMMDD", "YYYY-MM-DD", "YYYY_MM_DD", "YYMMDD",
                                    "DD-MM-YYYY", "DD.MM.YYYY", "MM-DD-YYYY", kMonth};
    return styles;
}

QString exportDateStyle()
{
    const QString stored = appSettings().value(kDateKey).toString();
    return exportDateStyles().contains(stored) ? stored : exportDateStyles().front();
}

void setExportDateStyle(const QString &style)
{
    appSettings().setValue(kDateKey, style);
}

QString dayText(const QDate &day, const QString &style)
{
    const QString year = number(day.year(), 4);
    QString text = style;
    text.replace(QStringLiteral("YYYY"), year);
    text.replace(QStringLiteral("YY"), year.right(2));
    text.replace(QStringLiteral("MM"), number(day.month(), 2));
    text.replace(QStringLiteral("DD"), number(day.day(), 2));
    return text;
}

SubfolderNaming SubfolderNaming::current(const QString &source)
{
    SubfolderNaming naming;
    naming.subfolder = exportSubfolder();
    naming.style = exportDateStyle();
    naming.separator = exportSubfolderSeparator();
    naming.source = source;
    naming.own = exportSubfolderName();
    return naming;
}

QString SubfolderNaming::name() const
{
    const QString from = source.isEmpty() ? QString() : cleanFolderName(QDir(source).dirName());
    const auto text = [&](const QDate &day) {
        if (!day.isValid() || (subfolder.has(SubfolderPart::Source) && beginsWithDay(from, day, style)))
            return QString();
        return dayText(day, style);
    };
    const bool spans = subfolder.namesSpan() && shot.isValid() && last.isValid() && dayText(shot, style) != dayText(last, style);
    QStringList words;
    for (SubfolderPart part : subfolder.parts()) {
        if (spans && (part == SubfolderPart::Shot || part == SubfolderPart::Last)) {
            words << dayText(part == SubfolderPart::Shot ? shot : last, style);
            continue;
        }
        if (part == SubfolderPart::Own && subfolder.joinsSpan() && !spans)
            continue;
        QString word;
        switch (part) {
        case SubfolderPart::Shot: word = text(shot); break;
        case SubfolderPart::Last: word = text(last); break;
        case SubfolderPart::Source: word = from; break;
        case SubfolderPart::Exported: word = text(exported); break;
        case SubfolderPart::Make: word = cleanFolderName(camera.brand); break;
        case SubfolderPart::Model: word = cleanFolderName(camera.model); break;
        case SubfolderPart::Film: word = cleanFolderName(film); break;
        case SubfolderPart::Own: word = cleanFolderName(own); break;
        }
        if (!word.isEmpty() && !words.contains(word))
            words << word;
    }
    return usableFolderName(words.join(separator == QStringLiteral("hyphen")       ? QLatin1Char('-')
                                       : separator == QStringLiteral("underscore") ? QLatin1Char('_')
                                                                                   : QLatin1Char(' ')));
}

QString SubfolderNaming::folder(const QString &base) const
{
    const QString sub = name();
    if (sub.isEmpty())
        return {};
    if (!source.isEmpty() && QFileInfo(base).canonicalFilePath() == QFileInfo(source).canonicalFilePath()
        && sub == usableFolderName(QDir(source).dirName()))
        return {};
    return QDir(base).filePath(sub);
}

bool beginsWithDay(const QString &name, const QDate &day, const QString &style)
{
    const bool month = style == kMonth;
    for (QDate d = month ? QDate(day.year(), day.month(), 1) : day; d.month() == day.month(); d = d.addDays(1)) {
        for (const QString &other : exportDateStyles()) {
            const QString date = dayText(d, other);
            if ((other != kMonth || month) && name.startsWith(date) && !(name.size() > date.size() && name[date.size()].isNumber()))
                return true;
        }
        if (!month)
            break;
    }
    return false;
}

// "/" and the characters Windows keeps for itself made "-", no space at either
// end, no "." either, which Windows drops or, on the Mac, would hide it.
QString cleanFolderName(const QString &name)
{
    QString kept = name;
    for (QChar &c : kept)
        if (c.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(c))
            c = QLatin1Char('-');
    const auto atEnd = [](QChar c) { return c == QLatin1Char('.') || c.isSpace(); };
    while (!kept.isEmpty() && atEnd(kept.front()))
        kept.remove(0, 1);
    while (!kept.isEmpty() && atEnd(kept.back()))
        kept.chop(1);
    return kept;
}

QString usableFolderName(const QString &name)
{
    const QString kept = cleanFolderName(name);
    const QString device = kept.section(QLatin1Char('.'), 0, 0).toUpper();
    const bool isDevice = QStringList{"CON", "PRN", "AUX", "NUL"}.contains(device)
                          || (device.size() == 4 && (device.startsWith(QStringLiteral("COM")) || device.startsWith(QStringLiteral("LPT")))
                              && device.back().isNumber());
    return isDevice ? QLatin1Char('_') + kept : kept;
}

ExportStart::ExportStart(const SubfolderNaming &naming, const QString &base)
    : m_folder(base)
{
    if (!isFolder(base))
        return;
    const QString sub = naming.folder(base);
    if (sub.isEmpty())
        return;
    if (isFolder(sub)) {
        m_folder = sub;
    } else if (QDir(base).mkdir(QFileInfo(sub).fileName())) {
        m_folder = sub;
        m_made = sub;
    }
}

ExportStart ExportStart::sorting(const SubfolderNaming &naming, const QString &base)
{
    ExportStart start;
    start.m_folder = base;
    start.m_each = naming;
    return start;
}

QString ExportStart::folderIn(const QString &chosen, const QString &film, const ExportCamera &camera) const
{
    if (!m_each)
        return chosen;
    SubfolderNaming naming = *m_each;
    naming.film = film;
    naming.camera = camera;
    const QString sub = naming.folder(chosen);
    return sub.isEmpty() ? chosen : sub;
}

QString ExportStart::unused(const QString &stem, const QString &mark, const QString &suffix, const QString &folder,
                            std::set<QString> &taken)
{
    const QDir in(folder);
    QString file = in.filePath(stem + QLatin1Char('.') + suffix);
    for (int n = 2; taken.count(file.toLower()) || QFileInfo::exists(file); ++n)
        file = in.filePath(stem + mark + QString::number(n) + QLatin1Char('.') + suffix);
    taken.insert(file.toLower());
    return file;
}

ExportStart ExportStart::making(const QString &folder)
{
    ExportStart start;
    start.m_folder = folder;
    if (!isFolder(folder)) {
        const QFileInfo info(folder);
        if (!QDir(info.path()).mkdir(info.fileName()))
            throw std::runtime_error("The folder " + QDir::toNativeSeparators(folder).toStdString()
                                     + " could not be made.");
        start.m_made = folder;
    }
    return start;
}

void ExportStart::tidy() const
{
    if (m_made.isEmpty())
        return;
    // Windows keeps a folder that is some program's own: this one's, after its
    // dialog was in it, or for a moment Explorer's
    if (QDir(QDir::currentPath()) == QDir(m_made))
        QDir::setCurrent(QFileInfo(m_made).path());
    for (int i = 0; i < 5; ++i) {
        // rmdir refuses a folder with anything in it
        if (QDir().rmdir(m_made) || !isFolder(m_made)
            || !QDir(m_made).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
            return;
        QThread::msleep(40);
    }
}
