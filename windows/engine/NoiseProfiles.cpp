#include "NoiseProfiles.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace {

struct Profile {
    double iso = 0, a = 0, b = 0;
};

struct Camera {
    std::string maker, model;
    std::vector<Profile> profiles;  // by ISO, the skipped left out
};

std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// letters and digits alone, lower case: "Z 7_2" and "z7-2" alike
std::string bare(const std::string &s)
{
    std::string out;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c)))
            out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<Camera> read(const std::string &path)
{
    std::vector<Camera> cameras;
    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::ReadOnly))
        return cameras;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    for (const QJsonValue &makerValue : doc.object().value(QStringLiteral("noiseprofiles")).toArray()) {
        const QJsonObject maker = makerValue.toObject();
        for (const QJsonValue &modelValue : maker.value(QStringLiteral("models")).toArray()) {
            const QJsonObject model = modelValue.toObject();
            Camera camera;
            camera.maker = maker.value(QStringLiteral("maker")).toString().toStdString();
            camera.model = model.value(QStringLiteral("model")).toString().toStdString();
            for (const QJsonValue &profileValue : model.value(QStringLiteral("profiles")).toArray()) {
                const QJsonObject p = profileValue.toObject();
                const QJsonArray a = p.value(QStringLiteral("a")).toArray(), b = p.value(QStringLiteral("b")).toArray();
                if (p.value(QStringLiteral("skip")).toBool(false) || a.size() != 3 || b.size() != 3)
                    continue;
                camera.profiles.push_back({p.value(QStringLiteral("iso")).toDouble(), a[1].toDouble(), b[1].toDouble()});
            }
            std::sort(camera.profiles.begin(), camera.profiles.end(),
                      [](const Profile &x, const Profile &y) { return x.iso < y.iso; });
            if (!camera.profiles.empty())
                cameras.push_back(std::move(camera));
        }
    }
    return cameras;
}

const std::vector<Camera> &database(const std::string &path)
{
    static std::mutex lock;
    static std::map<std::string, std::unique_ptr<std::vector<Camera>>> read_;
    const std::lock_guard<std::mutex> guard(lock);
    std::unique_ptr<std::vector<Camera>> &cameras = read_[path];
    if (!cameras)
        cameras = std::make_unique<std::vector<Camera>>(read(path));
    return *cameras;
}

} // namespace

NoiseProfileMatch darktableNoiseProfile(const std::string &path, const std::string &make, const std::string &model,
                                        double iso)
{
    NoiseProfileMatch match;
    if (path.empty() || !(iso > 0))
        return match;
    const std::vector<Camera> &cameras = database(path);
    const std::string theMake = lower(make);
    const Camera *found = nullptr;
    for (int pass = 0; pass < 2 && !found; ++pass)
        for (const Camera &c : cameras) {
            if (theMake.find(lower(c.maker)) == std::string::npos)
                continue;
            if (pass == 0 ? c.model == model : bare(c.model) == bare(model)) {
                found = &c;
                break;
            }
        }
    if (!found)
        return match;
    const std::vector<Profile> &p = found->profiles;
    Profile at = iso <= p.front().iso ? p.front() : p.back();
    for (size_t i = 1; i < p.size(); ++i)
        if (iso >= p[i - 1].iso && iso <= p[i].iso) {
            const double t = p[i].iso > p[i - 1].iso ? (iso - p[i - 1].iso) / (p[i].iso - p[i - 1].iso) : 0;
            at = {iso, (1 - t) * p[i - 1].a + t * p[i].a, (1 - t) * p[i - 1].b + t * p[i].b};
            break;
        }
    match.found = at.a > 0;
    match.a = at.a;
    match.b = std::max(0.0, at.b);
    match.camera = found->maker + " " + found->model;
    return match;
}
