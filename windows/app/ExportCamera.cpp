#include "ExportCamera.h"

#include <QFile>
#include <QRegularExpression>

#include <algorithm>

namespace {

// Makers as they write themselves in files, by how that begins, and the brand
// each is known by; one that begins as another does, first.
struct Brand {
    const char *written, *name;
};
constexpr Brand kBrands[] = {
    {"NIKON", "Nikon"}, {"CANON", "Canon"}, {"SONY", "Sony"}, {"FUJIFILM", "Fujifilm"}, {"RICOH", "Ricoh"},
    {"PENTAX", "Pentax"}, {"LEICA", "Leica"}, {"OLYMPUS", "Olympus"}, {"OM DIGITAL", "OM System"},
    {"OM SYSTEM", "OM System"}, {"PANASONIC", "Panasonic"}, {"HASSELBLAD", "Hasselblad"}, {"SIGMA", "Sigma"},
    {"APPLE", "Apple"}, {"GOOGLE", "Google"}, {"SAMSUNG", "Samsung"}, {"PHASE ONE", "Phase One"}, {"DJI", "DJI"},
    {"EASTMAN KODAK", "Kodak"}, {"KODAK", "Kodak"}, {"KONICA MINOLTA", "Konica Minolta"}, {"MINOLTA", "Minolta"},
    {"SEIKO EPSON", "Epson"}, {"EPSON", "Epson"}, {"CASIO", "Casio"}, {"LEAF", "Leaf"}, {"MAMIYA", "Mamiya"},
    {"GOPRO", "GoPro"}, {"INSTA360", "Insta360"}, {"ARASHI VISION", "Insta360"},
    {"BLACKMAGIC", "Blackmagic"}, {"XIAOMI", "Xiaomi"}, {"HUAWEI", "Huawei"}, {"ONEPLUS", "OnePlus"},
    {"MOTOROLA", "Motorola"},
};

// The brand `text` begins with; `asWord` with something after it, a space
// between.
const Brand *brandStarting(const QString &text, bool asWord)
{
    const QString upper = text.toUpper();
    const auto found = std::find_if(std::begin(kBrands), std::end(kBrands), [&](const Brand &b) {
        return upper.startsWith(QLatin1String(b.written) + QLatin1String(asWord ? " " : ""));
    });
    return found == std::end(kBrands) ? nullptr : found;
}

QString withoutEnds(const QString &text)
{
    const auto isEnd = [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Control; };
    qsizetype from = 0, to = text.size();
    while (from < to && isEnd(text[from]))
        ++from;
    while (to > from && isEnd(text[to - 1]))
        --to;
    return text.mid(from, to - from);
}

// `length` bytes at `at` as a number; nothing past the end.
std::optional<quint64> number(const QByteArray &d, qint64 at, int length, bool little = false)
{
    if (at < 0 || at + length > d.size())
        return std::nullopt;
    quint64 v = 0;
    for (int i = 0; i < length; ++i)
        v = v << 8 | quint8(d[at + (little ? length - 1 - i : i)]);
    return v;
}

QString textAt(const QByteArray &d, qint64 at, qint64 length)
{
    const QByteArray all = d.mid(at, length);
    const qsizetype end = all.indexOf('\0');
    return QString::fromUtf8(end < 0 ? all : all.left(end));
}

// The maker and model in the boxes at the top of a movie file, other than the
// media data. Only box headers are read on the way, so a long clip costs no
// more than a short one.
ExportCamera::Found inHeader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const qint64 end = file.size();
    for (qint64 offset = 0; offset + 8 <= end;) {
        if (!file.seek(offset))
            return std::nullopt;
        const QByteArray header = file.read(16);
        qint64 size = qint64(number(header, 0, 4).value_or(0));
        const QByteArray type = header.mid(4, 4);
        if (size == 1)
            size = qint64(number(header, 8, 8).value_or(0));
        if (size == 0)
            size = end - offset;
        if (size < 8 || size > end - offset)
            return std::nullopt;
        if (type != "mdat" && type != "free" && type != "skip" && type != "wide" && size <= (64 << 20)
            && file.seek(offset)) {
            const QByteArray data = file.read(size);
            if (const ExportCamera::Found found = ExportCamera::nikon(data))
                return found;
            if (const ExportCamera::Found found = ExportCamera::exif(data))
                return found;
        }
        offset += size;
    }
    return std::nullopt;
}

} // namespace

ExportCamera ExportCamera::named(const QString &make, const QString &model)
{
    const QString maker = withoutEnds(make), full = withoutEnds(model);
    ExportCamera camera{maker, full};
    if (const Brand *b = brandStarting(full, true)) {
        camera.brand = QLatin1String(b->name);
        camera.model = full.mid(qsizetype(qstrlen(b->written))).trimmed();
    } else {
        if (const Brand *m = brandStarting(maker, false))
            camera.brand = QLatin1String(m->name);
        if (!maker.isEmpty() && full.startsWith(maker + QLatin1Char(' '), Qt::CaseInsensitive))
            camera.model = full.mid(maker.size() + 1).trimmed();
    }
    if (camera.model.startsWith(QStringLiteral("iPhone")) || camera.model.startsWith(QStringLiteral("iPad"))) {
        if (camera.brand.isEmpty())
            camera.brand = QStringLiteral("Apple");
        // some apps write the lens after it, "iPhone 15 Pro 24mm": one phone still
        static const QRegularExpression lens(QStringLiteral(" [0-9.]+ ?mm$"));
        camera.model.remove(lens);
    }
    return camera;
}

ExportCamera ExportCamera::ofClip(const QString &path, const CameraTags &tags)
{
    const QString make = QString::fromStdString(tags.make);
    ExportCamera camera = named(make, QString::fromStdString(tags.model));
    if (camera.model.isEmpty())
        if (const Found found = inHeader(path))
            camera = named(found->first.isEmpty() ? make : found->first, found->second);
    if (camera.brand.isEmpty() && tags.panasonic)
        camera.brand = QStringLiteral("Panasonic");
    return camera;
}

ExportCamera::Found ExportCamera::nikon(const QByteArray &data)
{
    const qsizetype block = data.indexOf("NCTG");
    if (block < 0)
        return std::nullopt;
    const QByteArray d = data.mid(block + 4, 512);
    QString make, model;
    for (qint64 at = 0; at + 8 <= d.size();) {
        const quint64 entry = *number(d, at, 4), type = *number(d, at + 4, 2);
        const qint64 count = qint64(*number(d, at + 6, 2));
        if (type != 2 || (entry != 1 && entry != 2) || at + 8 + count > d.size())
            break;
        (entry == 1 ? make : model) = textAt(d, at + 8, count);
        at += 8 + count;
    }
    return model.isEmpty() ? Found() : Found(std::pair(make, model));
}

ExportCamera::Found ExportCamera::exif(const QByteArray &data)
{
    const QByteArray marker("Exif\0\0", 6);
    for (qsizetype hit = data.indexOf(marker); hit >= 0; hit = data.indexOf(marker, hit + marker.size())) {
        const QByteArray tiff = data.mid(hit + marker.size(), 65536);
        const bool little = tiff.startsWith("II");
        if (!little && !tiff.startsWith("MM"))
            continue;
        const std::optional<quint64> directory = number(tiff, 4, 4, little);
        if (number(tiff, 2, 2, little) != 42u || !directory)
            continue;
        const std::optional<quint64> entries = number(tiff, qint64(*directory), 2, little);
        QString make, model;
        for (quint64 i = 0; entries && i < std::min<quint64>(*entries, 128); ++i) {
            const qint64 entry = qint64(*directory) + 2 + qint64(i) * 12;
            const std::optional<quint64> tag = number(tiff, entry, 2, little), count = number(tiff, entry + 4, 4, little);
            if ((tag != 271u && tag != 272u) || number(tiff, entry + 2, 2, little) != 2u || !count || *count == 0)
                continue;
            const std::optional<quint64> start = *count <= 4 ? quint64(entry + 8) : number(tiff, entry + 8, 4, little);
            if (!start || *start + *count > quint64(tiff.size()))
                continue;
            (tag == 271u ? make : model) = textAt(tiff, qint64(*start), qint64(*count));
        }
        if (!model.isEmpty())
            return std::pair(make, model);
    }
    return std::nullopt;
}
