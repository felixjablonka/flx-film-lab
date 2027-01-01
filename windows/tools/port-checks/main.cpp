#include <functional>
// flxport-checks: what the port decides without a picture, checked against
// what the Mac app's own checks expect (tests/app, tests/checks,
// tests/motionapp): the paper the film picker leaves the print on in either
// of Settings' rules (Recipe.pickingFilm), for Stills and Motion alike, and
// the recipe a picture starts afresh with (NewPictures); the film menu's groups
// and order, and the films Settings leaves in it; the colour films' camera
// filters; instant prints' processing and frame; what an export's comment
// says, as Settings asks (Provenance); oval gradients; the undo
// steps' names; the library and its sidecars, read and written as the Mac app
// reads and writes them (fixtures/, sidecars the Mac app wrote); a print shrunk
// to Export's long edge, to the Mac checks' own numbers; a border's canvas and
// colour, to theirs; a polygon mask's edge and the points
// added on it; and the decoder's
// detail steps beside a bright light, which printed as specks.
//
//   flxport-checks [--packs DIR]
//
// The packs default to the Mac app's (PackLibrary::defaultDirectory). Exits 1
// if a check fails.

#include "../../app/EditHistory.h"
#include "../../app/EditNames.h"
#include "Duplicates.h"
#include "AppSettings.h"
#include "ExportProgress.h"
#include "ExportSubfolder.h"
#include "FinerLow.h"
#include "ImageLibrary.h"
#include "Filters.h"
#include "HEVCLevels.h"
#include "LookLUT.h"
#include "MaskRasterizer.h"
#include "Motion.h"
#include "Packs.h"
#include "PrintBorder.h"
#include "Provenance.h"
#include "NoiseProfiles.h"
#include "RawDetail.h"
#include "Recipe.h"
#include "Resampler.h"
#include "SetupBuilder.h"
#include "Vocabulary.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string &message)
{
    std::printf("   %s %s\n", ok ? "ok  " : "FAIL", message.c_str());
    if (!ok)
        ++failures;
}

} // namespace

std::string joined(const std::vector<std::string> &names)
{
    std::string out;
    for (const std::string &n : names)
        out += (out.empty() ? "" : ",") + n;
    return out;
}

// The film menu: its groups in the Mac's order, and within a maker's line the
// slower film first (bake_packs.film_order, tests/app).
void groupChecks(PackLibrary &packs)
{
    std::printf("the film menu's groups and order\n");
    const std::vector<StockGroup> groups = stockGroups(packs.filmEntries(), true);
    std::vector<std::string> titles;
    for (const StockGroup &g : groups)
        titles.push_back(g.title);
    check(joined(titles) == "Colour negative,Motion picture,Colour slide,Black and white,Instant print",
          "the groups, instant prints last: " + joined(titles));
    auto stocks = [&](const std::string &title) {
        std::vector<std::string> out;
        for (const StockGroup &g : groups)
            if (g.title == title)
                for (const PackIndexEntry &e : g.entries)
                    out.push_back(e.stock);
        return out;
    };
    check(joined(stocks("Instant print")) == "polaroid_polacolor_559,polaroid_polapan_pro_100,polaroid_553",
          "Polacolor, then Polaroid's two black-and-white prints: " + joined(stocks("Instant print")));
    auto before = [&](const std::string &title, const std::string &a, const std::string &b) {
        const std::vector<std::string> s = stocks(title);
        const auto ia = std::find(s.begin(), s.end(), a), ib = std::find(s.begin(), s.end(), b);
        return ia != s.end() && ib != s.end() && ia < ib;
    };
    check(before("Colour slide", "fujifilm_velvia_50", "fujifilm_velvia_100")
              && before("Colour slide", "kodak_kodachrome_25", "kodak_kodachrome_64")
              && before("Colour slide", "kodak_kodachrome_64", "kodak_kodachrome_200")
              && before("Colour slide", "kodak_elite_chrome_extra_color_100", "kodak_elite_chrome_200")
              && before("Motion picture", "kodak_vision3_50d", "kodak_vision3_200t")
              && before("Motion picture", "kodak_exr_50d", "kodak_exr_200t")
              && before("Motion picture", "fujifilm_eterna_vivid_160t", "fujifilm_eterna_500t"),
          "each line of films together, slowest first");
    const std::vector<StockGroup> papers = stockGroups(packs.paperEntries(), false);
    bool noInstant = true;
    for (const StockGroup &g : papers)
        noInstant = noInstant && g.title != "Instant print";
    check(noInstant, "the paper picker has no instant prints");
}

// The films Settings' Films tab leaves in the Film menu (tests/app's
// filmMenu): the hidden ones kept by name, a hidden film in use listed, the
// rest in the menu's order and groups.
void filmMenuChecks(PackLibrary &packs)
{
    std::printf("the film menu leaves out the films Settings hides\n");
    const std::vector<PackIndexEntry> &all = packs.filmEntries();
    auto stocksOf = [](const std::vector<PackIndexEntry> &entries) {
        std::vector<std::string> out;
        for (const PackIndexEntry &e : entries)
            out.push_back(e.stock);
        return out;
    };
    check(filmmenu::shown(all, "", "kodak_portra_400").size() == all.size(),
          "nothing hidden: all " + std::to_string(all.size()) + " films listed");
    const std::string hidden = filmmenu::stored({"kodak_vision3_500t", "agfa_apx_25", "fujifilm_neopan_1600"});
    check(hidden == "agfa_apx_25,fujifilm_neopan_1600,kodak_vision3_500t" && filmmenu::hidden(hidden).size() == 3
              && filmmenu::hidden(",agfa_apx_25,,").size() == 1,
          "the setting keeps the hidden films' names: " + hidden);
    const std::vector<std::string> shown = stocksOf(filmmenu::shown(all, hidden, "kodak_portra_400"));
    const auto lists = [](const std::vector<std::string> &s, const std::string &stock) {
        return std::find(s.begin(), s.end(), stock) != s.end();
    };
    check(shown.size() == all.size() - 3 && !lists(shown, "agfa_apx_25") && !lists(shown, "kodak_vision3_500t"),
          "three hidden: " + std::to_string(shown.size()) + " of " + std::to_string(all.size()) + " listed");
    std::vector<std::string> rest;
    for (const PackIndexEntry &e : all)
        if (!filmmenu::hidden(hidden).count(e.stock))
            rest.push_back(e.stock);
    check(shown == rest, "the rest keep the menu's order");
    const std::vector<std::string> inUse = stocksOf(filmmenu::shown(all, hidden, "agfa_apx_25"));
    check(lists(inUse, "agfa_apx_25") && inUse.size() == all.size() - 2, "a hidden film in use stays listed");
    std::vector<std::string> motion;
    for (const StockGroup &g : stockGroups(filmmenu::shown(all, hidden, "kodak_portra_400"), true))
        if (g.title == "Motion picture")
            motion = stocksOf(g.entries);
    check(!lists(motion, "kodak_vision3_500t") && lists(motion, "kodak_vision3_250d"),
          "the menu's groups list what is left: " + std::to_string(motion.size()) + " motion picture films");
    for (const std::string stock : {"agfa_apx_100", "agfa_apx_400", "fujifilm_neopan_100_acros_ii"}) {
        bool monochrome = false;
        for (const PackIndexEntry &e : all)
            monochrome = monochrome || (e.stock == stock && e.isMonochrome());
        check(monochrome, stock + " is a black-and-white film in the menu");
    }
}

// Every colour film's camera filters (tests/checks): Kodak's 81C, Tiffen's
// 812, Kodak's 82A and 82C cooling filters and its 85 and 85B, in that order,
// the 82A opening up as the 81C does and the 82C more.
void colourFilterChecks(PackLibrary &packs)
{
    std::printf("colour films take warming, cooling and conversion filters\n");
    int films = 0, right = 0;
    std::string wrong;
    for (const PackIndexEntry &e : packs.filmEntries()) {
        if (e.isMonochrome())
            continue;
        ++films;
        std::vector<std::string> ids;
        double cooler = 0, coolest = 0;
        for (const LensFilterRef &f : packs.pack(e.stock).lensFilters) {
            ids.push_back(f.id);
            if (f.id == "82a")
                cooler = std::log2(f.factor);
            if (f.id == "82c")
                coolest = std::log2(f.factor);
        }
        const bool ok = joined(ids) == "81c,812,82a,82c,85,85b" && cooler > 0.3 && cooler < 0.7 && coolest > 0.6
                     && coolest < 1.0;
        right += ok ? 1 : 0;
        if (!ok)
            wrong += " " + e.stock + " (" + joined(ids) + ")";
    }
    check(films > 40 && right == films,
          std::to_string(right) + " of " + std::to_string(films)
              + " colour films take 81C, 812, 82A, 82C, 85 and 85B, the 82A opening up a third to two thirds of a "
                "stop and the 82C more" + wrong);
}

// Polaroid's peel-apart prints (tests/checks' instant prints): the three
// temperatures their sheets plot, nothing between; their own 4x5 frame; never
// printed on paper, and so named in an export's comment without one.
void instantChecks(PackLibrary &packs)
{
    std::printf("instant prints\n");
    const ProfilePack &pola = packs.pack("polaroid_553");
    const ProfilePack &portra = packs.pack("kodak_portra_400");
    check(pola.isInstantPrint() && pola.processing && !portra.isInstantPrint() && !portra.processing,
          "553 is an instant print with processing curves, Portra 400 neither");
    check(pola.processing && pola.processing->temperaturesC.size() == 3
              && pola.processingFahrenheit(std::nullopt) == 70 && pola.processingFahrenheit(12.78) == 55
              && pola.processingFahrenheit(35.0) == 95 && pola.processingFahrenheit(30.0) == 95,
          "55, 70 and 95 F, the nearest picked: 30 C is 95 F");
    const ProfilePack normal = pola.processed(std::nullopt), cold = pola.processed(12.78),
                      warm = pola.processed(30.0), hot = pola.processed(35.0);
    check(normal.densityCurves == pola.densityCurves && cold.densityCurves != pola.densityCurves
              && warm.densityCurves == hot.densityCurves && cold.densityMin == pola.densityMin,
          "each temperature its sheet's own curves, D-min the normal print's");
    const auto [l, s] = pola.frame(36, 24);
    const auto [pl, ps] = portra.frame(36, 24);
    check(std::abs(l - 117.5) < 1e-4 && std::abs(s - 88.9) < 1e-4 && pl == 36 && ps == 24,
          "553 lays the picture on its own 117.5 x 88.9 mm frame, Portra on the format's");
    check(pola.isViewedDirectly(false) && !portra.isViewedDirectly(std::nullopt)
              && !packs.pack("fujifilm_velvia_50").isViewedDirectly(false)
              && packs.pack("fujifilm_velvia_50").isViewedDirectly(std::nullopt),
          "an instant print is seen as it is even set to print; a slide only by default");

    SetupBuilder builder(packs);
    Recipe r;
    r.filmStock = "polaroid_553";
    r.printStock = "ilford_multigrade_rc_deluxe";
    r.scanFilm = false;
    const BuiltSetup at70 = builder.build(r, 0, 3000, 2400);
    r.processingTemperature = 12.78;
    const BuiltSetup at55 = builder.build(r, 0, 3000, 2400);
    check(at70.setup.print.flags.w == 1 && at55.setup.print.flags.w == 1, "never printed on paper");
    check(std::abs(at70.setup.pixelSizeUm - pixelSizeUm(3000, 2400, 117.5, 88.9)) < 1e-6f,
          "the pixel pitch is the 4x5 frame's: " + std::to_string(at70.setup.pixelSizeUm) + " um");
    check(at70.setup.curves.floats != at55.setup.curves.floats, "cold processing gives the setup its own curves");

    Recipe stillsLook;
    stillsLook.filmStock = "polaroid_polacolor_559";
    stillsLook.scanFilm = false;
    stillsLook.processingTemperature = 35.0;
    check(provenance(stillsLook, packs, "1.5.0").description
              == "Edited with FLX Film Lab. Film profile: Polaroid Polacolor 559",
          "an instant print, the print itself, names no paper: " + provenance(stillsLook, packs, "1.5.0").description);
    Recipe read = recipeFromJson(recipeToJson(r));
    check(read.processingTemperature && std::abs(*read.processingTemperature - 12.78) < 1e-9
              && !recipeToJson(Recipe()).contains("processingTemperature"),
          "the temperature is saved where it is set, and left out where not");
}

// The sub-folder exports go in, by name (tests/checks' ExportSubfolder), and
// made and taken away again (ExportStart).
void subfolderChecks()
{
    std::printf("the sub-folder exports go in\n");
    const QDate eve(2026, 12, 24), later(2027, 1, 5);
    struct With {
        QString source = QStringLiteral("Christmas");
        QDate shot = QDate(2026, 12, 24), last = {};
        ExportCamera camera = ExportCamera::named(QStringLiteral("NIKON CORPORATION"), QStringLiteral("NIKON Z f"));
        QString style = exportDateStyles().front(), separator = QStringLiteral("space"), own = QStringLiteral("Web");
    };
    const auto named = [&](const char *parts, const With &with) {
        SubfolderNaming naming;
        naming.subfolder = ExportSubfolder::fromValue(QString::fromUtf8(parts));
        naming.source = with.source.isEmpty() ? QString() : QStringLiteral("/Pictures/") + with.source;
        naming.shot = with.shot;
        naming.last = with.last;
        naming.exported = later;
        naming.camera = with.camera;
        naming.film = QStringLiteral("Kodak Portra 400");
        naming.own = with.own;
        naming.style = with.style;
        naming.separator = with.separator;
        return naming.name();
    };
    const auto joined = [](const QStringList &all) { return all.join(QStringLiteral(" | ")).toStdString(); };
    QStringList each;
    for (const char *part : {"none", "source", "exported", "shot", "shot+source", "film", "name", "make", "model"})
        each << named(part, {});
    check(each == QStringList({"", "Christmas", "20270105", "20261224", "20261224 Christmas", "Kodak Portra 400", "Web", "Nikon", "Z f"}),
          "by each of its parts: " + joined(each));
    With dashed, hyphen, noCamera, web;
    dashed.style = exportDateStyles()[1];
    dashed.separator = QStringLiteral("underscore");
    hyphen.separator = QStringLiteral("hyphen");
    noCamera.camera = {};
    web.source = QStringLiteral("Web");
    const QStringList together{named("shot+make+model", {}), named("make+model+shot", dashed), named("film+model", hyphen),
                               named("model+source+name+exported", {}), named("make+model", noCamera),
                               named("shot+model", noCamera), named("name+source", web)};
    check(together == QStringList({"20261224 Nikon Z f", "Nikon_Z f_2026-12-24", "Kodak Portra 400-Z f", "Z f Christmas Web 20270105",
                                   "", "20261224", "Web"}),
          "put together in any order, what is not known or said already left out: " + joined(together));
    QStringList kept;
    for (const char *value : {"shot+make+model", "shot+shot+lens+film", "", "none"})
        kept << ExportSubfolder::fromValue(QString::fromUtf8(value)).value();
    check(kept == QStringList({"shot+make+model", "shot+film", "none", "none"}),
          "kept by its parts, each once, one not known left out: " + joined(kept));
    ExportSubfolder chosen;
    QStringList steps;
    using P = SubfolderPart;
    const std::vector<std::function<void(ExportSubfolder &)>> edits{
        [](auto &s) { s.add(P::Model); }, [](auto &s) { s.add(P::Shot); }, [](auto &s) { s.add(P::Make); }, [](auto &s) { s.add(P::Shot); },
        [](auto &s) { s.move(P::Shot, 0); }, [](auto &s) { s.move(P::Model, 2); }, [](auto &s) { s.move(P::Shot, 9); },
        [](auto &s) { s.move(P::Film, 0); }, [](auto &s) { s.remove(P::Make); }, [](auto &s) { s.remove(P::Film); },
        [](auto &s) { s.move(P::Shot, 0); }, [](auto &s) { s.remove(P::Shot); }, [](auto &s) { s.remove(P::Model); }};
    for (const auto &edit : edits) {
        edit(chosen);
        steps << chosen.value();
    }
    check(steps == QStringList({"model", "model+shot", "model+shot+make", "model+shot+make", "shot+model+make", "shot+make+model",
                                "make+model+shot", "make+model+shot", "model+shot", "model+shot", "shot+model", "model", "none"}),
          "Settings adds parts, moves them and takes them out: " + joined(steps));
    QStringList days;
    for (const QString &style : exportDateStyles())
        days << dayText(later, style);
    check(days == QStringList({"20270105", "2027-01-05", "2027_01_05", "270105", "05-01-2027", "05.01.2027", "01-05-2027", "202701"}),
          "a day as each format writes it: " + joined(days));
    QStringList dated;
    With from;
    for (const char *source : {"20261224 Christmas", "2026-12-24_Christmas", "261224", "20261225 Boxing Day", "202612241"}) {
        from.source = QString::fromUtf8(source);
        dated << named("shot+source", from);
    }
    With noDay, noSource;
    noDay.shot = QDate();
    noSource.source.clear();
    noSource.style = exportDateStyles()[1];
    from.source = QStringLiteral("20261224 Christmas");
    check(dated == QStringList({"20261224 Christmas", "2026-12-24_Christmas", "261224", "20261224 20261225 Boxing Day", "20261224 202612241"})
              && named("shot+source", noDay) == QStringLiteral("Christmas")
              && named("shot+source", noSource) == QStringLiteral("2026-12-24") && named("shot", noDay).isEmpty()
              && named("make+source+shot", from) == QStringLiteral("Nikon 20261224 Christmas"),
          "a date the folder's name begins with is not said twice, and one not known is left out: " + joined(dated));
    QStringList monthly;
    With inMonth, monthFolder;
    inMonth.style = exportDateStyles().back();
    for (const char *source : {"Christmas", "202612 Christmas", "20261224 Christmas", "26.12.2026 Christmas", "202611 Autumn"}) {
        inMonth.source = QString::fromUtf8(source);
        monthly << named("shot+source", inMonth);
    }
    monthFolder.source = QStringLiteral("202612 Christmas");
    check(monthly == QStringList({"202612 Christmas", "202612 Christmas", "20261224 Christmas", "26.12.2026 Christmas", "202612 202611 Autumn"})
              && named("shot+source", monthFolder) == QStringLiteral("20261224 202612 Christmas")
              && named("shot+exported+model", inMonth) == QStringLiteral("202612 202701 Z f"),
          "by the month alone, which any day of it says, and which says no day: " + joined(monthly));
    const QString to = QStringLiteral("to"), dayFolder = QStringLiteral("20261224 Christmas");
    With two, one, untilLater, unknown, in, inOne, byMonth;
    two.last = in.last = byMonth.last = QDate(2026, 12, 26);
    one.last = inOne.last = eve;
    untilLater.last = later;
    unknown.shot = QDate();
    in.source = inOne.source = dayFolder;
    byMonth.style = exportDateStyles().back();
    With twoTo = two, oneTo = one;
    twoTo.own = oneTo.own = unknown.own = byMonth.own = to;
    const QStringList spans{named("shot+last", two), named("shot+name+last+model", twoTo), named("shot+name+last+model", oneTo),
                            named("name+shot+last", one), named("last+make", two), named("shot+last+source", in),
                            named("shot+last+source", inOne), named("shot+name+last", byMonth), named("exported+shot+last", untilLater),
                            named("shot+last+exported", untilLater), named("shot+name+last", unknown)};
    check(spans == QStringList({"20261224 20261226", "20261224 to 20261226 Z f", "20261224 Z f", "Web 20261224", "20261226 Nikon",
                                "20261224 20261226 20261224 Christmas", "20261224 Christmas", "202612", "20270105 20261224 20270105",
                                "20261224 20270105", ""}),
          "from the first day to the last, said whole, or as one day without the words between: " + joined(spans));
    // Cameras as they write themselves, the names the Mac gives them too.
    QStringList cameras;
    for (const auto &[make, model] : std::vector<std::pair<const char *, const char *>>{
             {"NIKON CORPORATION", "NIKON Z 7"}, {"Canon", "Canon EOS R5"}, {"SONY", "ILCE-7M4"}, {"FUJIFILM", "X-T5"},
             {"RICOH IMAGING COMPANY, LTD.  ", "RICOH GR IIIx      "}, {"RICOH IMAGING COMPANY, LTD.", "PENTAX K-3 Mark III"},
             {"Leica Camera AG", "LEICA M (Typ 240)"}, {"LEICA CAMERA AG", "LEICA Q3"}, {"OM Digital Solutions", "OM-1"},
             {"OLYMPUS IMAGING CORP.", "E-M5"}, {"Panasonic", "DC-S9"}, {"Apple", "iPhone 17 Pro"}, {"", "Apple iPhone 15 Pro 24mm"},
             {"", "iPhone 15"}, {"EASTMAN KODAK COMPANY", "KODAK EASYSHARE Z981"}, {"Minolta Co., Ltd.", "DiMAGE 7"},
             {"Phase One A/S", "IQ4 150MP"}, {"Hasselblad", "X2D 100C"}, {"Acme", "Acme One"}, {"Acme", ""}, {"", "\x01"}}) {
        const ExportCamera c = ExportCamera::named(QString::fromUtf8(make), QString::fromUtf8(model));
        cameras << c.brand + QLatin1Char('|') + c.model;
    }
    check(cameras == QStringList({"Nikon|Z 7", "Canon|EOS R5", "Sony|ILCE-7M4", "Fujifilm|X-T5", "Ricoh|GR IIIx", "Pentax|K-3 Mark III",
                                  "Leica|M (Typ 240)", "Leica|Q3", "OM System|OM-1", "Olympus|E-M5", "Panasonic|DC-S9",
                                  "Apple|iPhone 17 Pro", "Apple|iPhone 15 Pro", "Apple|iPhone 15", "Kodak|EASYSHARE Z981",
                                  "Minolta|DiMAGE 7", "Phase One|IQ4 150MP", "Hasselblad|X2D 100C", "Acme|One", "Acme|", "|"}),
          "a camera's brand and model as people name them: " + joined(cameras));
    // A clip's header: Nikon's own block, and an EXIF block, either byte order.
    const auto be = [](quint64 n, int length) {
        QByteArray d;
        for (int i = length - 1; i >= 0; --i)
            d.append(char(n >> (i * 8) & 255));
        return d;
    };
    const auto text = [](const char *t, int length) { return QByteArray(t).leftJustified(length, '\0'); };
    const QByteArray nctg = text("....NCTG", 8) + be(1, 4) + be(2, 2) + be(18, 2) + text("NIKON CORPORATION", 18) + be(2, 4)
                            + be(2, 2) + be(16, 2) + text("NIKON Z f", 16) + be(3, 4);
    const auto exif = [&](bool little) {
        const auto n = [&](quint64 v, int length) {
            QByteArray d = be(v, length);
            if (little)
                std::reverse(d.begin(), d.end());
            return d;
        };
        return text("junk", 5) + text("Exif", 6) + text("Exif", 6) + text(little ? "II" : "MM", 2) + n(42, 2) + n(8, 4) + n(2, 2)
               + n(271, 2) + n(2, 2) + n(10, 4) + n(38, 4) + n(272, 2) + n(2, 2) + n(7, 4) + n(48, 4) + n(0, 4)
               + text("Panasonic", 10) + text("DC-S1H", 7);
    };
    QStringList read;
    for (const ExportCamera::Found &found : {ExportCamera::nikon(nctg), ExportCamera::exif(exif(true)), ExportCamera::exif(exif(false))})
        read << (found ? found->first + QLatin1Char('|') + found->second : QStringLiteral("none"));
    bool cut = true;
    for (qsizetype n = 0; n < nctg.size(); ++n) {
        const ExportCamera::Found found = ExportCamera::nikon(nctg.left(n));
        cut = cut && (!found || found->first == QStringLiteral("NIKON CORPORATION"));
    }
    for (qsizetype n = 0; n < exif(true).size(); ++n)
        cut = cut && !ExportCamera::exif(exif(true).left(n));
    check(read == QStringList({"NIKON CORPORATION|NIKON Z f", "Panasonic|DC-S1H", "Panasonic|DC-S1H"}) && cut,
          "a clip's camera from Nikon's block or an EXIF block, and none from one cut short: " + joined(read));
    QStringList usable;
    for (const char *name : {"Web / 2048", " .hidden. ", "a:b\\c*d?e\"f<g>h|i", "Ausfl\xc3\xbcge \xc3\xa9t\xc3\xa9", "Con", "lpt1.old",
                             "Contax", "..", "  ", ""})
        usable << usableFolderName(QString::fromUtf8(name));
    check(usable == QStringList({"Web - 2048", "hidden", "a-b-c-d-e-f-g-h-i", QString::fromUtf8("Ausfl\xc3\xbcge \xc3\xa9t\xc3\xa9"),
                                 "_Con", "_lpt1.old", "Contax", "", "", ""}),
          "names as Windows and a Mac can both have them, never a way out of the folder: " + joined(usable));

    QTemporaryDir dir;
    const QString base = QDir(dir.path()).filePath(QStringLiteral("Exports")), roll = QDir(dir.path()).filePath(QStringLiteral("Roll"));
    QDir().mkpath(base);
    QDir().mkpath(roll);
    const auto own = [](const QString &name) {
        SubfolderNaming naming;
        naming.subfolder = {SubfolderPart::Own};
        naming.own = name;
        return naming;
    };
    const ExportStart made(own(QStringLiteral("Web")), base), found(own(QStringLiteral("Web")), base);
    const bool there = QFileInfo(made.made()).isDir() && found.folder() == made.folder() && found.made().isEmpty();
    // a program's own folder is one Windows does not let go of
    const QString before = QDir::currentPath();
    QDir::setCurrent(made.folder());
    found.tidy();
    const bool notItsOwn = QFileInfo(made.folder()).isDir();
    made.tidy();
    QDir::setCurrent(before);
    check(there && notItsOwn && !QFileInfo::exists(made.folder()), "made for one export, there for the next, gone again if empty");
    const ExportStart stays(own(QStringLiteral("Web")), base);
    QFile print(QDir(stays.folder()).filePath(QStringLiteral("print.jpg")));
    check(print.open(QIODevice::WriteOnly) && print.write("print") == 5, "a print in it");
    print.close();
    stays.tidy();
    check(QFileInfo(print.fileName()).size() == 5, "with anything in it, it stays");
    SubfolderNaming source;
    source.subfolder = {SubfolderPart::Source, SubfolderPart::Model};
    source.source = roll;
    const ExportStart same(source, roll), sorting = ExportStart::sorting(source, roll);
    const ExportStart blocked(own(QStringLiteral("print.jpg")), stays.folder());
    const ExportStart nowhere(own(QStringLiteral("Web")), QDir(dir.path()).filePath(QStringLiteral("gone")));
    check(same.folder() == roll && same.made().isEmpty() && sorting.folderIn(roll, {}, {}) == roll
              && sorting.folderIn(roll, {}, {QStringLiteral("Nikon"), QStringLiteral("Z f")}) == QDir(roll).filePath(QStringLiteral("Roll Z f"))
              && blocked.folder() == stays.folder() && blocked.made().isEmpty()
              && nowhere.made().isEmpty() && !QFileInfo::exists(nowhere.folder()),
          "none of the source folder's name in that folder, nor where it cannot be made");
}

// What an exported picture's comment and a clip's description say (tests/app's
// export checks): "Edited with FLX Film Lab." and the film profile, its
// camera filter and the paper; a slide seen as one and an instant print name
// no paper, a motion picture film its print film; Settings' switches each
// alone, and with none on, nothing.
void commentChecks(PackLibrary &packs)
{
    std::printf("the comment in exported files\n");
    const auto said = [&](const Recipe &r, const ExportComment &c = {}) { return provenance(r, packs, "", c).description; };
    Recipe portra;
    portra.filmStock = "kodak_portra_400";
    portra.printStock = "kodak_portra_endura";
    check(said(portra) == "Edited with FLX Film Lab. Film profile: Kodak Portra 400; paper: " + packs.pack("kodak_portra_endura").name
              && provenance(portra, packs, "").software == "FLX Film Lab"
              && provenance(portra, packs, "2.1.0").software == "FLX Film Lab 2.1.0",
          "the film and its paper, FLX Film Lab and its version as the software: " + said(portra));
    Recipe slide;
    slide.filmStock = "fujifilm_provia_100f";
    slide.printStock = "kodak_portra_endura";
    check(said(slide) == "Edited with FLX Film Lab. Film profile: Fujifilm Provia 100F",
          "a slide viewed as one names no paper: " + said(slide));
    slide.lensFilter = "81c";
    const LensFilterRef *warming = packs.pack("fujifilm_provia_100f").lensFilter("81c");
    check(warming && said(slide) == "Edited with FLX Film Lab. Film profile: Fujifilm Provia 100F; camera filter: "
                                        + warming->designation(),
          "and goes from the film straight to its camera filter: " + said(slide));
    slide.scanFilm = false;
    check(said(slide).ends_with("; paper: " + packs.pack("kodak_portra_endura").name),
          "printed on paper, a slide names it: " + said(slide));
    Recipe cine;
    cine.filmStock = "kodak_vision3_250d";
    cine.printStock = "kodak_2383";
    check(said(cine) == "Edited with FLX Film Lab. Film profile: " + packs.pack("kodak_vision3_250d").name
                            + "; print film: " + packs.pack("kodak_2383").name,
          "a motion picture film names its print film: " + said(cine));
    Recipe red;
    red.filmStock = "kodak_tri_x_400";
    red.printStock = "ilford_multigrade_rc_deluxe";
    red.lensFilter = "red";
    const LensFilterRef *filter = packs.pack("kodak_tri_x_400").lensFilter("red");
    const std::string paper = packs.pack("ilford_multigrade_rc_deluxe").name;
    check(filter && said(red) == "Edited with FLX Film Lab. Film profile: Kodak Tri-X 400; camera filter: "
                                     + filter->designation() + "; paper: " + paper,
          "the film, its filter and the paper: " + said(red));
    check(said(red, {true, true, false, false}) == "Edited with FLX Film Lab. Film profile: Kodak Tri-X 400"
              && said(red, {true, false, true, false}) == "Edited with FLX Film Lab. Paper: " + paper
              && filter && said(red, {true, false, false, true}) == "Edited with FLX Film Lab. Camera filter: " + filter->designation()
              && said(red, ExportComment::none()).empty() && provenance(red, packs, "", ExportComment::none()).software == "FLX Film Lab",
          "each switch alone, and nothing with none on (FLX Film Lab still the software)");
    check(filter && said(red, {false, true, true, true}) == "Film profile: Kodak Tri-X 400; camera filter: " + filter->designation()
                                                               + "; paper: " + paper
              && said(red, {false, false, true, false}) == "Paper: " + paper
              && said(red, {true, false, false, false}) == "Edited with FLX Film Lab.",
          "without the credit it starts at the film, and the credit alone stands alone: " + said(red, {false, true, true, true}));
}

// Ovals in Graduated Exposure (tests/checks' ovals, tests/app's): the Mac's
// JSON, with gradients saved before ovals loading as linear ones; the weight
// inside, at the feather and outside; three vec4 a gradient in the setup.
void ovalChecks(PackLibrary &packs)
{
    std::printf("oval gradients\n");
    const QByteArray mac = R"({"filmStock": "kodak_portra_400", "printStock": "kodak_portra_endura",
        "exposureGradients": [
          {"id": "A", "name": "Oval 1", "points": [[0.5, 0.5], [0.75, 0.5], [0.5, 0.75]], "exposureEV": 1,
           "enabled": true, "shape": "oval", "feather": 0.3, "inverted": true},
          {"id": "B", "name": "Gradient 2", "points": [[0.5, 0.3], [0.5, 0.55]], "exposureEV": -1, "enabled": true}]})";
    const Recipe r = recipeFromJson(QJsonDocument::fromJson(mac).object());
    check(r.gradients.size() == 2 && r.gradients[0].isOval() && r.gradients[0].points == 3
              && r.gradients[0].featherAmount() == 0.3 && r.gradients[0].isInverted()
              && !r.gradients[1].isOval() && !r.gradients[1].shape && !r.gradients[1].feather,
          "the Mac's oval loads, and a gradient saved before ovals is a linear one");
    const QJsonArray written = recipeToJson(r).value("exposureGradients").toArray();
    check(recipeFromJson(recipeToJson(r)).gradients == r.gradients
              && written[0].toObject().value("shape").toString() == "oval"
              && !written[1].toObject().contains("shape") && !written[1].toObject().contains("feather"),
          "written back the same, the optionals only where set");

    ExposureGradient g = r.gradients[0];
    g.inverted.reset();
    // a 1000 x 1000 frame: centre (500, 500), axes 250 px
    check(std::abs(g.exposureAt(500, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 0.7 * 250, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 250, 500, 1000, 1000)) < 1e-9
              && std::abs(g.exposureAt(500 + 0.85 * 250, 500, 1000, 1000) - 0.5) < 1e-9,
          "full inside the oval shrunk by its feather, half midway, none at the oval");
    g.inverted = true;
    check(std::abs(g.exposureAt(500, 500, 1000, 1000)) < 1e-9 && std::abs(g.exposureAt(50, 50, 1000, 1000) - 1) < 1e-9,
          "inverted: none inside, all outside");
    g.feather = 0;
    g.inverted.reset();
    check(std::abs(g.exposureAt(500 + 0.999 * 250, 500, 1000, 1000) - 1) < 1e-9
              && std::abs(g.exposureAt(500 + 1.001 * 250, 500, 1000, 1000)) < 1e-9,
          "feather 0 is a hard edge");
    ExposureGradient flat = g;
    flat.cx = flat.bx;
    flat.cy = flat.by;
    check(!ovalWeight(1, 1, 250, 0, 250, 0, 0.5, false) && flat.exposureAt(500, 500, 1000, 1000) == 0,
          "an oval with no area does nothing");

    SetupBuilder builder(packs);
    const BuiltSetup built = builder.build(r, 0, 1000, 800);
    const std::vector<Vec4> &u = built.setup.gradients;
    check(u.size() == 2 * kGradientVec4s && built.setup.film.counts.z == 2 && u[0].x == 500 && u[0].y == 400
              && u[0].z == 750 && u[1].x == 500 && u[1].y == 600 && u[2].x == 1 && u[2].y == 1
              && std::abs(u[2].z - 0.3f) < 1e-7f && u[2].w == 1 && u[5].y == 0 && u[5].z == 0.5f,
          "three vec4 a gradient in pixels: a, b; c; ev, kind, feather, side");
}

// The undo steps' names (EditNames), as tests/app checks the Mac's.
void nameChecks()
{
    std::printf("undo step names\n");
    Recipe a, b;
    ExposureGradient oval;
    oval.id = "O";
    oval.shape = GradientShape::Oval;
    oval.points = 3;
    b.gradients.push_back(oval);
    check(joined(recipeChangeNames(a, b, Vocabulary::Photographic, false)) == "Add Oval", "adding an oval");
    Recipe c = b;
    c.gradients[0].feather = 0.2;
    check(joined(recipeChangeNames(b, c, Vocabulary::Photographic, false)) == "Oval", "changing one");
    ExposureGradient linear;
    linear.id = "L";
    Recipe d = c;
    d.gradients.push_back(linear);
    check(joined(recipeChangeNames(c, d, Vocabulary::Photographic, false)) == "Add Gradient", "adding a gradient");
    Recipe e = d;
    e.processingTemperature = 35.0;
    check(joined(recipeChangeNames(d, e, Vocabulary::Photographic, false)) == "Processing Temperature",
          "the processing temperature");
    LocalMask card;
    card.id = "M";
    card.points = {{0.35, 0.35}, {0.65, 0.35}, {0.65, 0.65}, {0.35, 0.65}};
    Recipe f = e;
    f.masks.push_back(card);
    Recipe more = f, moved = f, whole = f, exposed = f, oval2 = f;
    for (PointD &p : whole.masks[0].points)
        p.y += 0.1;
    more.masks[0].points.insert(more.masks[0].points.begin() + 1, PointD{0.5, 0.2});
    moved.masks[0].points[2].x = 0.7;
    exposed.masks[0].stops = 1;
    oval2.masks[0].shape = MaskShape::Oval;
    Recipe oval3 = oval2;
    oval3.masks[0].points[0].x = 0.4;
    const auto name = [](const Recipe &x, const Recipe &y) { return joined(recipeChangeNames(x, y, Vocabulary::Photographic, false)); };
    check(name(e, f) == "Add Mask" && name(f, more) == "Add Point" && name(more, f) == "Delete Point"
              && name(f, moved) == "Move Point" && name(f, whole) == "Move Mask" && name(f, exposed) == "Mask" && name(oval2, oval3) == "Mask",
          "a polygon's points added, moved and deleted, all of it moved, its exposure and an oval's points as before");
}

// A polygon mask, as the Mac's tests/checks has it: the edge the canvas draws,
// in the frame's own coordinates, is the one the mask fills in the map's; and
// the points offered on it.
void polygonChecks()
{
    std::printf("a polygon mask: its edge as drawn, and points added on it\n");
    const std::vector<std::vector<PointD>> shapes = {
        {{0.35, 0.35}, {0.65, 0.35}, {0.65, 0.65}, {0.35, 0.65}},
        {{0.2, 0.7}, {0.5, 0.1}, {0.9, 0.6}},
        {{0.1, 0.2}, {0.4, 0.35}, {0.7, 0.1}, {0.9, 0.5}, {0.6, 0.55}, {0.75, 0.9}, {0.4, 0.7}, {0.15, 0.85}, {0.3, 0.5}},
    };
    const int w = 600, h = 400;
    const auto covered = [&](const std::vector<PointD> &points) {
        LocalMask mask;
        mask.points = points;
        mask.feather = 0;
        return maskraster::coverage(mask, w, h);
    };
    const auto inside = [](const std::vector<PointD> &edge, double x, double y) {
        bool in = false;
        for (size_t i = 0, j = edge.size() - 1; i < edge.size(); j = i++)
            if ((edge[i].y > y) != (edge[j].y > y)
                && x < edge[j].x + (y - edge[j].y) / (edge[i].y - edge[j].y) * (edge[i].x - edge[j].x))
                in = !in;
        return in;
    };
    const auto changed = [](const std::vector<float> &a, const std::vector<float> &b) {
        size_t n = 0;
        for (size_t i = 0; i < a.size(); ++i)
            n += a[i] != b[i];
        return double(n);
    };
    size_t off = 0, all = 0;
    bool through = true, middles = true, less = true;
    double most = 0, mostStraight = 0;
    for (const std::vector<PointD> &points : shapes) {
        const std::vector<PointD> edge = maskraster::polygonOutline(points);
        for (size_t i = 0; i < points.size(); ++i)
            through = through && edge[i * maskraster::kSamplesPerSegment] == points[i];
        const std::vector<float> alpha = covered(points);
        double area = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x, ++all) {
                const bool filled = alpha[size_t(y) * w + x] > 0.5f;
                area += filled;
                off += filled != inside(edge, (x + 0.5) / w, (y + 0.5) / h);
            }
        const std::vector<PointD> offered = maskraster::polygonMiddles(points);
        middles = middles && offered.size() == points.size();
        for (size_t i = 0; middles && i < points.size(); ++i) {
            const PointD a = points[i], b = points[(i + 1) % points.size()];
            const auto change = [&](PointD added) {
                std::vector<PointD> more = points;
                more.insert(more.begin() + std::ptrdiff_t(i) + 1, added);
                return changed(alpha, covered(more)) / area;
            };
            const double onEdge = change(offered[i]), onLine = change({(a.x + b.x) / 2, (a.y + b.y) / 2});
            less = less && onEdge < onLine;
            most = std::max(most, onEdge);
            mostStraight = std::max(mostStraight, onLine);
        }
    }
    char text[200];
    std::snprintf(text, sizeof text, "the line on the canvas goes through every point and is the mask's own edge: %zu of %zu pixels on its other side", off, all);
    check(through && double(off) / double(all) < 0.0005, text);
    std::snprintf(text, sizeof text, "a point added on it changes at most %.1f %% of the mask, on a straight line %.1f %%", most * 100, mostStraight * 100);
    check(middles && less, text);
    const PointD top = maskraster::polygonMiddles(shapes[0])[0];
    check(std::abs(top.x - 0.5) < 1e-12 && std::abs(top.y - 0.3125) < 1e-12 && maskraster::polygonMiddles({{0, 0}, {1, 1}}).empty(),
          "offered where the Mac offers it, and none on fewer than three");
    // its middle, which carries the whole: inside whatever the shape, even one
    // bent round its centre or crossed over itself, and moving with it exactly
    std::vector<std::vector<PointD>> odd = shapes;
    odd.push_back({{0.2, 0.2}, {0.8, 0.2}, {0.8, 0.3}, {0.3, 0.32}, {0.3, 0.68}, {0.8, 0.7}, {0.8, 0.8}, {0.2, 0.8}});
    odd.push_back({{0.2, 0.2}, {0.8, 0.8}, {0.8, 0.2}, {0.2, 0.8}});
    bool held = true;
    for (const std::vector<PointD> &points : odd) {
        const PointD middle = maskraster::polygonCentre(points);
        std::vector<PointD> there = points;
        for (PointD &p : there)
            p = {p.x + 0.125, p.y - 0.25};
        const PointD after = maskraster::polygonCentre(there);
        held = held && inside(maskraster::polygonOutline(points), middle.x, middle.y)
            && std::abs(after.x - middle.x - 0.125) < 1e-9 && std::abs(after.y - middle.y + 0.25) < 1e-9;
    }
    const PointD square = maskraster::polygonCentre(shapes[0]);
    check(held && std::hypot(square.x - 0.5, square.y - 0.5) < 1e-9, "its middle is inside it, whatever the shape, and moves with it");
    // kept and read as before: any number of points is what a mask always held
    LocalMask many;
    many.id = "9B2F7C2E-0B1D-4C39-8C2B-6B7F0E1A2D3C";
    many.points = shapes[2];
    Recipe r;
    r.masks.push_back(many);
    const Recipe back = recipeFromJson(recipeToJson(r));
    LocalMask three = many, oval = many;
    three.points = shapes[1];
    oval.shape = MaskShape::Oval;
    check(back.masks == r.masks && many.canLosePoint() && !three.canLosePoint() && !oval.canLosePoint(),
          "nine points are saved and read back; points go down to three, and an oval's stay");
}

// A clip export's compression, as tests/motion checks the Mac's: ProRes's
// flavours at Apple's targets, HEVC's levels from HEVC's own limits, the label
// a file gets, the titles, and looks saved before and by the Mac reading as
// they should. And the grain's settings, kept in the look.
void compressionChecks()
{
    std::printf("export compression\n");
    const ExportSettings fresh;
    check(fresh.flavour() == ProResFlavour::HQ && fresh.level() == HEVCLevel::Standard,
          "ProRes HQ and HEVC Standard until chosen");
    MotionLook old = MotionLook::initial();
    const QJsonObject oldJson = motionLookToJson(old);
    check(!oldJson.value("export").toObject().contains("proRes") && !oldJson.value("export").toObject().contains("hevcLevel")
              && !oldJson.contains("grain"),
          "nothing chosen, nothing written: a look reads as it did");
    std::vector<double> prores;
    for (ProResFlavour f : proResFlavours())
        prores.push_back(proResMegabits(f, 3840, 2160, 29.97));
    check(std::abs(prores[3] - 880) < 5 && std::is_sorted(prores.begin(), prores.end()),
          "ProRes at 4K 29.97 fps: Proxy " + std::to_string(int(prores[0])) + ", LT " + std::to_string(int(prores[1]))
              + ", 422 " + std::to_string(int(prores[2])) + ", HQ " + std::to_string(int(prores[3]))
              + " Mbit/s, Apple's targets");
    ExportSettings hevc;
    hevc.codec = ExportCodec::HEVC10;
    struct Ladder {
        int w, h;
        double fps;
        std::vector<double> rates;
        const char *name;
    };
    const Ladder ladders[] = {
        {3840, 2160, 25, {50, 100, 160, 240}, "4K 25 fps, level 5"},
        {4096, 2160, 30, {50, 100, 160, 240}, "DCI 4K 30 fps, level 5"},
        {3840, 2160, 59.94, {80, 160, 240, 480}, "4K 59.94 fps, level 5.1"},
        {3840, 2160, 120, {120, 240, 480, 800}, "4K 120 fps, level 5.2"},
        {1920, 1080, 29.97, {15, 30, 50, 100}, "HD 29.97 fps, level 4"},
        {1080, 1920, 60, {25, 50, 100, 160}, "upright HD 60 fps, level 4.1"},
        {7680, 4320, 30, {120, 240, 480, 800}, "8K 30 fps, level 6"},
        {7680, 4320, 60, {240, 480, 800, 800}, "8K 60 fps, level 6.1, and no more than 800"},
    };
    for (const Ladder &l : ladders) {
        std::vector<double> got;
        std::string shown;
        for (HEVCLevel level : {HEVCLevel::Smaller, HEVCLevel::Standard, HEVCLevel::High, HEVCLevel::Maximum}) {
            got.push_back(hevc.megabits(level, l.w, l.h, l.fps));
            shown += (shown.empty() ? "" : ", ") + std::to_string(int(got.back()));
        }
        check(got == l.rates, std::string("HEVC's levels at ") + l.name + ": " + shown + " Mbit/s");
    }
    struct Labelled {
        int w, h;
        double fps, megabits;
        const char *label;
    };
    const Labelled labels[] = {
        {3840, 2160, 29.97, 100, "High tier, level 5"}, {3840, 2160, 29.97, 104, "High tier, level 5.1"},
        {3840, 2160, 29.97, 20, "Main tier, level 5"},  {3840, 2160, 59.94, 160, "High tier, level 5.1"},
        {3840, 2160, 29.97, 300, "High tier, level 6.1"}, {1920, 1080, 25, 30, "High tier, level 4"},
    };
    for (const Labelled &l : labels) {
        const std::string got = hevclevels::label(l.w, l.h, l.fps, l.megabits).description();
        check(got == l.label, std::to_string(l.w) + "x" + std::to_string(l.h) + " at " + std::to_string(l.fps).substr(0, 5)
                                  + " fps and " + std::to_string(int(l.megabits)) + " Mbit/s is labelled " + got);
    }
    ExportSettings custom = hevc;
    custom.hevcLevel = HEVCLevel::Custom;
    custom.hevcCustomMegabits = 120;
    check(custom.megabits(1920, 1080, 24) == 120 && custom.compressionTitle() == "120 Mbit/s"
              && custom.title() == "HEVC 10-bit, 120 Mbit/s",
          "a rate of its own, whatever the clip: " + custom.title());
    custom.hevcCustomMegabits = 5000;
    check(custom.megabits(1920, 1080, 24) == 800, "and no more than 800 Mbit/s");
    ExportSettings lt;
    lt.proRes = ProResFlavour::LT;
    check(lt.title() == "ProRes 422 LT" && lt.compressionTitle() == "LT" && ExportSettings::rate(8.54) == "8.5 Mbit/s"
              && ExportSettings::rate(207.4) == "207 Mbit/s",
          "the titles: " + lt.title() + ", " + ExportSettings::rate(8.54) + ", " + ExportSettings::rate(207.4));

    // a look as the Mac writes it, with the new settings and grain
    const QByteArray mac = R"({"recipe":{},"effects":{},"input":{"levels":"From the file","matrix":"From the file"},
        "export":{"codec":"HEVC 10-bit","display":"Apple displays","proRes":"LT","hevcLevel":"Custom","hevcCustomMegabits":120},
        "grain":{"enabled":true,"gauge":"16 mm","amount":1.5,"size":2},"version":2})";
    const MotionLook read = motionLookFromJson(QJsonDocument::fromJson(mac).object());
    check(read.exportSettings.codec == ExportCodec::HEVC10 && read.exportSettings.flavour() == ProResFlavour::LT
              && read.exportSettings.level() == HEVCLevel::Custom && read.exportSettings.customMegabits() == 120
              && read.grain && read.grain->enabled && read.grain->gauge == FilmGauge::Sixteen
              && read.grain->amount == 1.5 && read.grain->size == 2,
          "a look the Mac wrote, with its compression and grain");
    const MotionLook again = motionLookFromJson(motionLookToJson(read));
    check(again == read, "and written back as it was read");
    check(!motionLookFromJson(oldJson).grain.has_value(), "an old look has no grain");

    std::printf("grain on clips\n");
    MotionGrain grain;
    check(!grain.isVisible() && grain.gauge == FilmGauge::ThirtyFive && grain.amount == 1 && grain.size == 1,
          "off, 35 mm, Amount and Size 1 until chosen");
    grain.enabled = true;
    grain.amount = 0;
    check(!grain.isVisible(), "no grain at Amount 0");
    check(filmGaugeName(FilmGauge::Sixteen) == "16 mm" && filmGaugeFrameMM(FilmGauge::Seventy).first == 52.48
              && filmGaugeFrameMM(FilmGauge::Sixteen).second == 7.41,
          "the gauges: Super 16, Super 35 and 65 mm 5-perf");
    check(FrameGrain::frameNumber(1.001, 29.97) == 30 && FrameGrain::frameNumber(0, 24) == 0
              && FrameGrain::frameNumber(std::nan(""), 24) == 0,
          "frames numbered by their time");
    PrintGrainTable table;
    table.stockSeed = 0x12345678u;
    const FrameGrain f30{&table, grain, 7, 30}, f31{&table, grain, 7, 31}, other{&table, grain, 8, 30};
    check(f30.seed() != f31.seed() && f30.seed() != other.seed()
              && f30.seed() == (0x12345678u ^ (7u * 0x9E3779B9u) ^ (30u * 0x85EBCA6Bu)),
          "each frame and each clip its own grains, seeded as the Mac seeds them");
    check(FrameGrain::clipSeedFor("/a/b/C0001.MOV") == fnv1a("C0001.MOV"), "a clip's seed is its file's name, hashed");
    MotionLook a = MotionLook::initial(), b = a;
    b.grain = MotionGrain{};
    b.grain->enabled = true;
    check(motionChangeName(a, b, false) == "Grain", "switching grain on is the undo step Grain");
}

// How far an export is and how long it takes, in words, how it ended, what
// quitting asks, and the crop menu's 1:1 (tests/app's of the same).
void exportChecks()
{
    std::printf("how long an export takes\n");
    ExportProgress e{0, 250, QStringLiteral("A"), QStringLiteral("/out"), {}, 1000000};
    check(e.fraction() == 0 && e.timeLeft(0, 1010000).isEmpty(), "not guessed before the first is done");
    e.done = 86;
    check(std::abs(e.fraction() - 0.344) < 1e-9 && e.timeLeft(0, 1000000 + 86 * 5000) == QStringLiteral("About 14 min left"),
          "86 of 250 at 5 s each: " + e.timeLeft(0, 1430000).toStdString());
    e.done = 249;
    check(e.timeLeft(0, 1000000 + 249 * 5000) == QStringLiteral("Less than a minute left"), "the last one: less than a minute");
    const ExportProgress clips{1, 3, QStringLiteral("B"), QStringLiteral("/out"), {100, 300, 600}, 0};
    check(std::abs(clips.fraction(0.5) - 0.25) < 1e-9 && clips.timeLeft(0.5, 60000) == QStringLiteral("About 3 min left"),
          "clips weighed by their size");
    QStringList words;
    for (double s : {59.0, 60.0, 61.0, 5400.0, 5401.0, 7200.0, 8000.0})
        words << ExportProgress::words(s);
    check(words == QStringList({"Less than a minute left", "About 1 min left", "About 2 min left", "About 90 min left",
                                "About 1 h 35 min left", "About 2 h left", "About 2 h 15 min left"}),
          "in words: " + words.join(", ").toStdString());
    const QString print = QStringLiteral("print"), out = QStringLiteral("/out");
    check(ExportResult::batch(3, 3, print, false, out, {}).title == QStringLiteral("Exported 3 prints")
              && ExportResult::batch(1, 1, print, false, out, {}).title == QStringLiteral("Exported 1 print")
              && ExportResult::batch(1, 3, print, true, out, {}).title == QStringLiteral("Export stopped after 1 of 3")
              && ExportResult::batch(3, 3, print, false, out, {"a", "b"}).title == QStringLiteral("Exported 1 of 3 prints"),
          "how it ended");
    const auto both = quitQuestion(e, clips, false), one = quitQuestion(std::nullopt, std::nullopt, true);
    check(!quitQuestion(std::nullopt, std::nullopt, false) && one && one->first == QStringLiteral("A clip is still being exported.")
              && both && both->first == QStringLiteral("Pictures and clips are still being exported.")
              && both->second.contains(QStringLiteral("249 of 250 are done")) && both->second.contains(QStringLiteral("1 of 3 are done")),
          "quitting asks about what would be lost, and with nothing under way not at all");

    std::printf("1:1 in the crop menu\n");
    FrameGeometry g;
    g.aspect = CropAspect::Custom;
    g.customWidth = g.customHeight = 1;
    const auto name = [&](bool typing) { return cropChoices()[size_t(cropChoice(g, typing))].name; };
    check(name(false) == QStringLiteral("1:1") && name(true) == QStringLiteral("Custom"),
          "Custom of 1 to 1 is 1:1, and Custom while its sides are typed");
    g.customWidth = 7;
    bool all = name(false) == QStringLiteral("Custom") && cropChoices().size() == cropAspects().size() + 1;
    for (CropAspect a : cropAspects()) {
        g.aspect = a;
        all &= cropChoices()[size_t(cropChoice(g, false))].aspect == a;
    }
    check(all, "every other proportion is in the menu as itself");
}

// The Edit menu's undo and redo (app/EditHistory.h), as tests/app checks the
// Mac's: one step per gesture, a double-click reset joined to its clicks, two
// key presses two steps, named steps, and a crop's rewind.
void undoChecks()
{
    std::printf("undo and redo\n");
    struct State {
        int exposure = 0, grain = 0, crop = 0;
        bool operator==(const State &) const = default;
    } s;
    bool down = false;
    QObject context;
    EditHistory<State> h(&context, [&] { return s; }, [&](const State &v) { s = v; },
                         [](const State &a, const State &b) {
                             return a.exposure != b.exposure ? std::string("Exposure")
                                 : (a.grain != b.grain ? std::string("Grain") : std::string("Crop"));
                         },
                         [] {});
    h.mouseIsDown = [&] { return down; };
    h.joinSeconds = 0.3;
    const auto spin = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
    };
    const auto change = [&](int State::*field, int v) {
        h.note([&] { return s; });
        s.*field = v;
    };
    const auto names = [&] {
        std::string all;
        for (const auto &step : h.stacks().undo)
            all += (all.empty() ? "" : ",") + step.name;
        return all;
    };

    down = true;
    for (int v : {1, 2, 3}) {
        change(&State::exposure, v);
        spin(20);
    }
    check(!h.undoName(), "while the slider is held, the step stays open");
    down = false;
    spin(150);
    check(names() == "Exposure", "a slider dragged from press to release is one step: " + names());
    h.undo();
    check(s.exposure == 0 && h.redoName() == "Exposure", "undo puts it back where it was before the drag");
    h.redo();
    check(s.exposure == 3 && !h.redoName(), "redo does it again");

    change(&State::grain, 1);
    spin(30);
    change(&State::grain, 2);
    spin(30);
    check(names() == "Exposure,Grain,Grain", "two quick clicks or keys are two steps: " + names());

    spin(400);
    down = true;                                    // a double-click: the slider takes both clicks as moves
    change(&State::exposure, 7);
    spin(20);
    down = false;
    spin(120);
    down = true;
    change(&State::exposure, 8);
    spin(20);
    down = false;
    change(&State::exposure, 0);                    // the reset, as the button comes up
    spin(150);
    check(names() == "Exposure,Grain,Grain,Exposure" && h.stacks().undo.back().before.exposure == 3,
          "a double-click reset is one step with its clicks: " + names());
    using H = EditHistory<State>;
    check(H::standsAlone("Add Point") && H::standsAlone("Move Point") && H::standsAlone("Delete Mask")
              && !H::standsAlone("Exposure") && !H::standsAlone("Mask"),
          "what is added, deleted or moved never joins the one before it");

    h.named("Reset Grain", [&] { change(&State::grain, 0); });
    check(h.undoName() == "Reset Grain", "a reset is a step of its own, by its name");
    h.named("Reset Grain", [&] { change(&State::grain, 0); });
    check(h.undoName() == "Reset Grain" && h.stacks().undo.size() == 5, "and one that changes nothing is none");

    const auto mark = h.mark();
    change(&State::crop, 1);
    h.finish();
    change(&State::crop, 2);
    h.finish();
    const bool rewound = h.rewind(mark, [](const State &a, const State &b) {
        State c = a;
        c.crop = b.crop;
        return c == b;
    });
    check(rewound && h.stacks().undo.size() == 5, "a cancelled crop's steps come off the history");
    change(&State::crop, 3);
    h.finish();
    change(&State::grain, 9);
    h.finish();
    const auto before = h.mark();
    change(&State::crop, 4);
    h.finish();
    change(&State::grain, 10);
    h.finish();
    check(!h.rewind(before, [](const State &a, const State &b) { return a.grain == b.grain; })
              && h.stacks().undo.size() == 9,
          "with another change made meanwhile, nothing is rewound");

    auto other = h.swap({});
    check(!h.undoName() && other.undo.size() == 9, "another picture comes with its own history");
    h.swap(std::move(other));
    check(h.stacks().undo.size() == 9, "and going back finds this one's");
}

// The library and its sidecars (ImageLibrary.swift): what the Mac app wrote
// reads here with everything in it, what is written here reads back after a
// relaunch, of a library record and a sidecar the newer counts, and a folder
// moved is found again by its files' names and sizes.
// Duplicates (Duplicates.h, the Mac's Duplicates.swift): an item's path with
// its number, its record "A.NEF#2" and its sidecar A.NEF.2.flx; found from
// the sidecars the Mac writes, a deleted one ("removed") too; a number never
// taken twice; written as the Mac writes them.
void duplicateChecks()
{
    using Flag = ImageLibrary::Flag;
    std::printf("duplicates\n");
    const QString a = QStringLiteral("C:/Photos/Roll #1/A.NEF"), a2 = duplicates::of(a, 2);
    check(a2 == QStringLiteral("C:/Photos/Roll #1/A.NEF#2") && duplicates::number(a2) == 2 && duplicates::file(a2) == a
              && duplicates::name(a2) == QStringLiteral("A.NEF 2") && duplicates::recordName(a2) == QStringLiteral("A.NEF#2")
              && duplicates::exportStem(a2) == QStringLiteral("A-2") && duplicates::of(a2, 3) == a + QStringLiteral("#3")
              && ImageLibrary::sidecarPath(a2) == QStringLiteral("C:/Photos/Roll #1/A.NEF.2.flx")
              && ImageLibrary::sidecarPath(a) == QStringLiteral("C:/Photos/Roll #1/A.NEF.flx"),
          "a duplicate is its file's path and number: named A.NEF 2, kept as A.NEF#2 and in A.NEF.2.flx, exported as A-2");
    check(!duplicates::isDuplicate(a) && duplicates::number(QStringLiteral("C:/Photos/Roll #2")) == 0
              && duplicates::number(QStringLiteral("C:/Photos/Roll #2/A.NEF")) == 0
              && duplicates::number(QStringLiteral("C:/x/A.NEF#1")) == 0 && duplicates::number(QStringLiteral("C:/x/A.NEF#2x")) == 0
              && duplicates::number(QStringLiteral("C:/x/Roll #2.NEF")) == 0 && duplicates::file(QStringLiteral("Roll #2.NEF")) == QStringLiteral("Roll #2.NEF"),
          "a '#' in a folder's or a file's own name, or not followed by a number of 2 or more, is no duplicate");

    const QString fixtures = QStringLiteral(FLX_SOURCE_DIR "/tools/port-checks/fixtures");
    QTemporaryDir scratch;
    const QString folder = scratch.filePath(QStringLiteral("Roll"));
    QDir().mkpath(folder);
    const QString file = QDir(folder).filePath(QStringLiteral("A.NEF"));
    QFile raw(file);
    (void)raw.open(QIODevice::WriteOnly);
    raw.write(QByteArray(100, 'x'));
    raw.close();
    // the Mac's own sidecar as duplicate 2's, and a deleted duplicate 3 as the Mac writes it
    QFile::copy(fixtures + QStringLiteral("/mac-picture.NEF.flx"), QDir(folder).filePath(QStringLiteral("A.NEF.2.flx")));
    QFile mac(fixtures + QStringLiteral("/mac-picture.NEF.flx"));
    (void)mac.open(QIODevice::ReadOnly);
    QJsonObject deleted = QJsonDocument::fromJson(mac.readAll()).object();
    deleted.insert(QStringLiteral("removed"), true);
    deleted.remove(QStringLiteral("edits"));
    deleted.remove(QStringLiteral("flag"));
    QFile three(QDir(folder).filePath(QStringLiteral("A.NEF.3.flx")));
    (void)three.open(QIODevice::WriteOnly);
    three.write(QJsonDocument(deleted).toJson());
    three.close();
    const QString canonicalFile = QFileInfo(file).canonicalFilePath();
    ImageLibrary library(scratch.filePath(QStringLiteral("library")));
    const auto records = library.load(folder, {{canonicalFile, 100}});
    const QString found2 = duplicates::of(canonicalFile, 2), found3 = duplicates::of(canonicalFile, 3);
    const bool two = records.count(found2) && records.at(found2).flag == Flag::Pick && records.at(found2).edits
        && records.at(found2).edits->recipe.filmStock == "kodak_ektar_100" && !records.at(found2).removed;
    const bool deletedThree = records.count(found3) && records.at(found3).removed;
    check(two && deletedThree && library.nextDuplicateNumber(canonicalFile) == 4,
          "the Mac's duplicates found from their sidecars, the deleted one kept as deleted, the next number 4");

    appSettings().setValue(ImageLibrary::sidecarsKey, true);
    library.saveDelayMs = 0;
    library.update(duplicates::of(canonicalFile, 4), [](ImageLibrary::Record &r) { r.flag = Flag::Reject; });
    library.update(found2, [](ImageLibrary::Record &r) {
        r.removed = true;
        r.edits.reset();
        r.flag.reset();
    });
    library.finishWriting();
    appSettings().setValue(ImageLibrary::sidecarsKey, false);
    const auto four = ImageLibrary::readSidecar(QDir(folder).filePath(QStringLiteral("A.NEF.4.flx")));
    QFile written(QDir(folder).filePath(QStringLiteral("A.NEF.2.flx")));
    (void)written.open(QIODevice::ReadOnly);
    const QJsonObject removed = QJsonDocument::fromJson(written.readAll()).object();
    check(four && four->flag == Flag::Reject && removed.value(QStringLiteral("removed")).toBool()
              && !removed.contains(QStringLiteral("edits")) && !QFileInfo::exists(QDir(folder).filePath(QStringLiteral("A.NEF#4.flx"))),
          "written beside the file as the Mac writes them: A.NEF.4.flx, and \"removed\": true for one deleted");
}

void libraryChecks()
{
    using Flag = ImageLibrary::Flag;
    std::printf("the library and its sidecars\n");
    const QString fixtures = QStringLiteral(FLX_SOURCE_DIR "/tools/port-checks/fixtures");
    const auto picture = ImageLibrary::readSidecar(fixtures + "/mac-picture.NEF.flx");
    const bool pictureOK = picture && picture->flag == Flag::Pick && picture->edits
        && picture->edits->recipe.filmStock == "kodak_ektar_100" && picture->edits->recipe.printStock == "kodak_portra_endura"
        && picture->edits->recipe.exposureEV == 1.25 && !picture->edits->recipe.autoExposure
        && picture->edits->recipe.brightness == 0.1 && picture->edits->whiteBalance == WhiteBalance::Custom
        && picture->edits->customTemperature == 4300 && picture->edits->customTint == 7
        && picture->edits->recipe.gradients.size() == 1 && picture->edits->recipe.gradients[0].name == "Sky"
        && picture->edits->recipe.gradients[0].exposureEV == -0.7 && picture->edits->recipe.geometry.quarterTurns == 1
        && picture->edits->recipe.geometry.straighten == 1.5 && !picture->look;
    check(pictureOK, "a picture's sidecar the Mac app wrote: its flag, film, paper, exposure, white balance, gradient and turn");
    const auto clip = ImageLibrary::readSidecar(fixtures + "/mac-clip.MOV.flx");
    const bool clipOK = clip && clip->flag == Flag::Reject && clip->look && !clip->edits
        && clip->look->recipe.filmStock == "kodak_vision3_250d" && clip->look->recipe.printStock == "kodak_2383"
        && clip->look->recipe.brightness == -0.2 && clip->look->input.format == LogFormat::VLog
        && clip->look->effects.bloom.enabled;
    check(clipOK, "a clip's sidecar the Mac app wrote: its flag, film, print film, brightness, V-Log and bloom");

    // what is written here, in the Mac's form
    ImageLibrary::Record record{QDateTime::currentDateTimeUtc(), Flag::Pick, picture ? picture->edits : std::nullopt,
                                clip ? clip->look : std::nullopt, ImageLibrary::software()};
    const QJsonObject o = ImageLibrary::recordToJson(record);
    const QStringList keys = o.keys(), editKeys = o.value("edits").toObject().keys();
    check(QRegularExpression(QStringLiteral("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\dZ$"))
                  .match(o.value("modified").toString()).hasMatch(),
          "the time to the second in UTC, as Swift's ISO 8601 reads it: " + o.value("modified").toString().toStdString());
    check(keys == QStringList({"app", "edits", "flag", "look", "modified"})
              && editKeys == QStringList({"customTemperature", "customTint", "recipe", "whiteBalance"})
              && o.value("flag").toString() == "pick",
          "the record's keys and the settings' keys the Mac's: " + keys.join(',').toStdString());
    const auto back = ImageLibrary::recordFromJson(o);
    check(back && back->edits == record.edits && back->look == record.look && back->flag == record.flag,
          "written and read back, the same record");

    QTemporaryDir scratch;
    const QString folder = scratch.filePath("Roll 1"), libraryAt = scratch.filePath("library");
    QDir().mkpath(folder);
    auto file = [&](const QString &dir, const QString &name, int size) {
        QFile f(QDir(dir).filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            throw std::runtime_error("cannot write " + name.toStdString());
        f.write(QByteArray(size, 'x'));
        return QFileInfo(f).absoluteFilePath();
    };
    const QString a = file(folder, "A.NEF", 100), b = file(folder, "B.NEF", 200), c = file(folder, "C.MOV", 300);
    const std::vector<std::pair<QString, qint64>> files{{a, 100}, {b, 200}, {c, 300}};
    appSettings().setValue(ImageLibrary::sidecarsKey, false);
    {
        ImageLibrary library(libraryAt);
        library.load(folder, files);
        library.update(a, [&](ImageLibrary::Record &r) { r.edits = record.edits; r.flag = Flag::Pick; });
        library.update(c, [&](ImageLibrary::Record &r) { r.look = record.look; });
        library.update(b, [&](ImageLibrary::Record &r) { r.flag = Flag::Reject; });
        library.save(true);
        check(!QFileInfo::exists(ImageLibrary::sidecarPath(a)), "with the preference off, nothing beside the pictures");
    }
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(folder, files);
        check(records.size() == 3 && records[a].edits == record.edits && records[a].flag == Flag::Pick
                  && records[b].flag == Flag::Reject && !records[b].edits && records[c].look == record.look,
              "kept between launches: A's settings and pick, B's reject, C's look");

        // of a library record and a sidecar, the newer counts
        auto sidecar = [&](const QString &path, Flag flag, int seconds) {
            ImageLibrary::Record r = records[path];
            r.flag = flag;
            r.modified = r.modified.addSecs(seconds);
            QFile f(ImageLibrary::sidecarPath(path));
            if (!f.open(QIODevice::WriteOnly))
                throw std::runtime_error("cannot write a sidecar");
            f.write(QJsonDocument(ImageLibrary::recordToJson(r)).toJson());
        };
        sidecar(a, Flag::Reject, 60);
        sidecar(b, Flag::Pick, -60);
    }
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(folder, files);
        check(records[a].flag == Flag::Reject && records[b].flag == Flag::Reject,
              "a newer sidecar counts over the library, an older one not");
        library.setSavesSidecars(true);
        library.finishWriting();
        const auto beside = ImageLibrary::readSidecar(ImageLibrary::sidecarPath(c));
        check(beside && beside->look == record.look, "turned on, the preference writes every record beside its file");
        library.update(c, [&](ImageLibrary::Record &r) { r.flag = Flag::Pick; });
        library.finishWriting();
        check(ImageLibrary::readSidecar(ImageLibrary::sidecarPath(c))->flag == Flag::Pick, "and each change at once");
        // FLX_KEEP_SIDECARS=DIR: the port's sidecars kept, for the Mac app's decoder to read
        if (const QString keep = qEnvironmentVariable("FLX_KEEP_SIDECARS"); !keep.isEmpty()) {
            QDir().mkpath(keep);
            for (const QString &path : {a, c})
                QFile::copy(ImageLibrary::sidecarPath(path), QDir(keep).filePath(QFileInfo(path).fileName() + ".flx"));
        }
        appSettings().setValue(ImageLibrary::sidecarsKey, false);
        library.save(true);
    }

    // a folder moved or renamed is found again by its files' names and sizes
    const QString moved = scratch.filePath("Roll 1, moved");
    QDir().mkpath(moved);
    for (const auto &[path, size] : files)
        file(moved, QFileInfo(path).fileName(), int(size));
    const QString other = scratch.filePath("Another roll");
    QDir().mkpath(other);
    const QString d = file(other, "A.NEF", 999), e = file(other, "E.NEF", 100);
    {
        ImageLibrary library(libraryAt);
        auto records = library.load(moved, {{QDir(moved).filePath("A.NEF"), 100}, {QDir(moved).filePath("B.NEF"), 200},
                                            {QDir(moved).filePath("C.MOV"), 300}});
        check(records.size() == 3 && records[QDir(moved).filePath("A.NEF")].edits == record.edits,
              "a folder moved finds its records again");
        auto none = library.load(other, {{d, 999}, {e, 100}});
        check(none.empty(), "a folder whose files are not those takes nothing of theirs");
        library.save(true);
    }
}

// Export's size (the Mac's tests/checks, "a print exported with a long edge"):
// the size rule, and Lanczos-3 in linear light held to the light under its
// main lobe, on the Mac checks' synthetic edge and to their numbers.
void resamplerChecks()
{
    std::printf("a print exported with a long edge: made smaller in linear light, never enlarged, without ringing\n");
    struct Case {
        int w, h, longEdge, wantW, wantH;
    };
    const Case cases[] = {{8256, 5504, 2048, 2048, 1365}, {4032, 6048, 2048, 1365, 2048}, {5000, 5000, 1000, 1000, 1000},
                          {6000, 4000, 6000, 6000, 4000}, {6000, 4000, 8000, 6000, 4000}, {6000, 4000, 0, 6000, 4000},
                          {3, 1000, 100, 1, 100}};
    std::string wrong;
    for (const Case &c : cases) {
        const auto [w, h] = resampler::exportSize(c.w, c.h, c.longEdge);
        if (w != c.wantW || h != c.wantH)
            wrong += " " + std::to_string(c.w) + "x" + std::to_string(c.h) + " at " + std::to_string(c.longEdge)
                     + " gave " + std::to_string(w) + "x" + std::to_string(h);
    }
    check(wrong.empty(), "the long edge as set, the short edge in proportion, never enlarged" + wrong);

    const std::vector<float> grey = resampler::shrink(std::vector<float>(50 * 30 * 4, 0.18f), 50, 30, 20, 12);
    check(grey.size() == 20 * 12 * 4
              && std::all_of(grey.begin(), grey.end(), [](float v) { return std::abs(v - 0.18f) < 1e-6f; }),
          "an even grey stays that grey");

    // a dark half and a light one, each with noise from the Mac checks' hash
    const auto noise = [](int x, int y, int c) {
        // in unsigned arithmetic, which wraps as the Mac's &* does
        uint32_t h = (uint32_t(x) * 73856093u) ^ (uint32_t(y) * 19349663u) ^ (uint32_t(c) * 83492791u);
        h ^= h >> 13;
        h *= 0x5bd1e995u;
        h ^= h >> 15;
        return float(h & 0xFFFF) / 65535.0f;
    };
    const int w = 37, h = 23;
    std::vector<float> edge(size_t(w) * h * 4, 1.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                edge[(size_t(y) * w + x) * 4 + c] = (x < 18 ? 0.02f : 0.85f) + 0.1f * noise(x, y, c);
    const auto [sw, sh] = resampler::exportSize(w, h, 16);
    const std::vector<float> shrunk = resampler::shrink(edge, w, h, sw, sh);
    double sum = 0;
    float lowest = 1e9f, highest = -1e9f, darkest = 1e9f, lightest = -1e9f;
    double sumIn = 0;
    for (size_t i = 0; i < shrunk.size(); ++i)
        if (i % 4 != 3) {
            sum += shrunk[i];
            lowest = std::min(lowest, shrunk[i]);
            highest = std::max(highest, shrunk[i]);
        }
    for (size_t i = 0; i < edge.size(); ++i)
        if (i % 4 != 3) {
            sumIn += edge[i];
            darkest = std::min(darkest, edge[i]);
            lightest = std::max(lightest, edge[i]);
        }
    struct Pixel {
        int x, y;
        float rgb[3];
    };
    const Pixel reference[] = {{0, 0, {0.065790f, 0.074713f, 0.064486f}}, {7, 4, {0.254365f, 0.255605f, 0.272681f}},
                               {8, 5, {0.945933f, 0.944476f, 0.942113f}}, {15, 9, {0.881864f, 0.890139f, 0.900597f}}};
    float worst = 0;
    for (const Pixel &p : reference)
        for (int c = 0; c < 3; ++c)
            worst = std::max(worst, std::abs(shrunk[(size_t(p.y) * sw + p.x) * 4 + c] - p.rgb[c]));
    char line[200];
    std::snprintf(line, sizeof line, "Lanczos-3 in linear light, as the Mac's checks make it: %dx%d, sum %.6f (238.163512), "
                  "worst pixel off by %.1e", sw, sh, sum, worst);
    check(sw == 16 && sh == 10 && std::abs(sum - 238.163512) < 1e-3 && worst < 1e-5f, line);
    std::snprintf(line, sizeof line, "no ringing past the light that was there: %.4f to %.4f in %.4f to %.4f",
                  lowest, highest, darkest, lightest);
    check(lowest >= darkest && highest <= lightest, line);
    const double meanIn = sumIn / (w * h * 3), meanOut = sum / (sw * sh * 3);
    std::snprintf(line, sizeof line, "the light kept: mean %.5f from %.5f", meanOut, meanIn);
    check(std::abs(meanOut - meanIn) < 1e-3, line);
}

// The decoder's detail steps beside a bright light (RawDetail): a channel the
// demosaic took far below black is repaired from the neighbours and one within
// the noise left; the colour noise reduction never takes a channel below black.
// Both printed as magenta specks round lamps at night (DSC_0805).
void decoderDetailChecks()
{
    std::printf("the decoder's detail steps beside a bright light\n");
    Noise noise;
    noise.a = 1e-6;
    noise.b = 1e-6;                     // sigma at 0.5: 0.0012
    const int w = 16, h = 16;
    std::vector<float3> grey(size_t(w) * h, float3{0.5f, 0.5f, 0.5f});
    auto at = [&](std::vector<float3> &v, int x, int y) -> float3 & { return v[size_t(y) * w + x]; };
    std::vector<float3> rgb = grey;
    at(rgb, 5, 5) = {0.6f, 0.5f, -0.4f};          // the demosaic's lobe beside a light
    at(rgb, 10, 10) = {0.55f, 0.5f, -0.001f};     // the noise's
    at(rgb, 12, 3) = {-0.1f, -0.1f, -0.1f};       // without light
    repairOvershoot(rgb, w, h, noise);
    const auto is = [](float3 a, float3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    check(is(at(rgb, 5, 5), {0.5f, 0.5f, 0.5f}), "a channel far below black amid lit neighbours takes their median");
    check(is(at(rgb, 10, 10), {0.55f, 0.5f, -0.001f}), "one within four times the noise of black is left as it is");
    check(is(at(rgb, 12, 3), {0.5f, 0.5f, 0.5f}), "a pixel without light amid lit ones, as before");

    // a dark frame and an orange lamp of a pixel in it, twelve times white,
    // with the demosaic's lobes above and below it: blue below black. The
    // filter carried the lamp's colour onto them, the worst to -8.1.
    const int n = 48;
    std::vector<float3> night(size_t(n) * n, float3{0.01f, 0.012f, 0.01f});
    night[size_t(24) * n + 24] = {12.0f, 6.0f, 0.002f};
    for (int x = 23; x <= 25; ++x) {
        night[size_t(23) * n + x] = {0.3f, 0.12f, -0.6f};
        night[size_t(25) * n + x] = {0.3f, 0.12f, -0.6f};
    }
    std::vector<float3> before = night;
    PictureNoise quiet;
    quiet.full.a = quiet.half.a = 1e-5;
    quiet.full.b = quiet.half.b = 1e-6;
    reduceColourNoise(night, n, n, quiet);
    // below the pixel's own lowest, as a share of the three noise deviations
    // it may go
    float worst = 0;
    for (size_t i = 0; i < night.size(); ++i) {
        const float3 &p = before[i];
        const float lowest = std::min({0.0f, p.x, p.y, p.z});
        const float slack = 3 * std::sqrt(quiet.full.variance(0.2627f * p.x + 0.6780f * p.y + 0.0593f * p.z));
        worst = std::min({worst, (night[i].x - lowest) / slack, (night[i].y - lowest) / slack,
                          (night[i].z - lowest) / slack});
    }
    char line[160];
    std::snprintf(line, sizeof line,
                  "the colour noise reduction takes no channel below black beside a lamp, beyond the noise "
                  "(worst %.2f of it)", -worst);
    check(worst > -1.0001f, line);

    // A dark wall at ISO 3200, its noise as large as its light: evened out, it
    // keeps its colour. In the plain cube root its blue went towards zero
    // (DSC_3708: blue over green 0.33 to 0.18, the wall green).
    {
        const int m = 160;
        PictureNoise high;
        high.half.a = 2.3e-4;           // DSC_3708's half size
        high.full.a = 6.6e-5;
        const float3 truth{0.0040f, 0.0026f, 0.0009f};
        std::vector<float3> wall(size_t(m) * m);
        uint32_t state = 12345;
        auto gauss = [&] {
            // Box-Muller, from a small LCG
            auto next = [&] { state = state * 1664525u + 1013904223u; return (double(state >> 8) + 0.5) / 16777216.0; };
            return float(std::sqrt(-2 * std::log(next())) * std::cos(6.283185307179586 * next()));
        };
        for (float3 &p : wall)
            for (int c = 0; c < 3; ++c)
                p[c] = truth[c] + float(std::sqrt(4e-4 * std::max(truth[c], 0.003f))) * gauss();
        auto blueOverGreen = [&](const std::vector<float3> &v) {
            double g = 0, b = 0;
            for (const float3 &p : v) {
                g += p.y;
                b += p.z;
            }
            return b / g;
        };
        const double before = blueOverGreen(wall);
        reduceColourNoise(wall, m, m, high);
        const double after = blueOverGreen(wall);
        std::snprintf(line, sizeof line, "a noisy dark wall keeps its colour: blue over green %.3f, %.3f before (%.3f true)",
                      after, before, double(truth.z / truth.y));
        check(std::abs(after / before - 1) < 0.01, line);
    }

    // darktable's noise profiles, as the build puts them beside the programs:
    // found as darktable finds them, between ISOs linear
    {
        const std::string db = (QCoreApplication::applicationDirPath() + "/noiseprofiles.json").toStdString();
        const NoiseProfileMatch at100 = darktableNoiseProfile(db, "Nikon", "Z f", 100);
        const NoiseProfileMatch at125 = darktableNoiseProfile(db, "Nikon", "Z f", 125);
        const NoiseProfileMatch at112 = darktableNoiseProfile(db, "Nikon", "Z f", 112.5);
        std::snprintf(line, sizeof line, "darktable's profile for a Nikon Z f at ISO 100: a %.3e b %.3e (%s)", at100.a,
                      at100.b, at100.camera.c_str());
        check(at100.found && std::abs(at100.a / 5.042e-7 - 1) < 0.01, line);
        check(at112.found && std::abs(at112.a - (at100.a + at125.a) / 2) < 1e-3 * at112.a,
              "between two ISOs, a profile's a is linear in the ISO");
        // the Z f's profiles run from ISO 50 to 204800
        const NoiseProfileMatch low = darktableNoiseProfile(db, "Nikon", "Z f", 6),
                                high = darktableNoiseProfile(db, "Nikon", "Z f", 3e6);
        check(low.found && high.found && low.a == darktableNoiseProfile(db, "Nikon", "Z f", 50).a &&
                  high.a == darktableNoiseProfile(db, "Nikon", "Z f", 204800).a,
              "beyond the ISOs measured, a profile is the lowest's or the highest's");
        check(darktableNoiseProfile(db, "NIKON CORPORATION", "z-f", 100).found,
              "a camera is found whatever the case, spaces and punctuation of its names");
        check(!darktableNoiseProfile(db, "Nikon", "Z 99", 100).found && !darktableNoiseProfile(db, "", "", 100).found,
              "a camera darktable hasn't measured has no profile");
        check(darktableNoiseProfile(db, "Fujifilm", "X-T5", 125).found && darktableNoiseProfile(db, "Canon", "EOS R6 Mark II", 800).found &&
                  darktableNoiseProfile(db, "Sony", "ILCE-7M4", 3200).found,
              "recent cameras of other makes have profiles");
        // the ceiling: a measure over three times the model is brought down,
        // its own shape kept; one under it is left
        Noise model, textured, smooth;
        model.a = 1e-5;
        model.b = 1e-8;
        textured.a = 2e-4;
        textured.b = 0;
        smooth.a = 2e-5;
        smooth.b = 2e-8;
        const Noise held = cappedNoise(textured, model), kept = cappedNoise(smooth, model);
        std::snprintf(line, sizeof line, "a measure ten times a model is held to three times it, at a middle grey (%.2f)",
                      held.variance(0.1f) / model.variance(0.1f));
        check(std::abs(held.variance(0.1f) / model.variance(0.1f) - kSensorNoiseCap) < 1e-3 && held.b == 0, line);
        check(kept.a == smooth.a && kept.b == smooth.b, "a measure within three times a model is left as it is");
    }

    // A texture of one colour, its light varying from pixel to pixel as
    // leaves' do, with a little noise: the area's colour in linear light stays.
    // In the cube roots it did not (DSC_0086, a forest at ISO 64: blue -5.8%).
    {
        const int m = 160;
        PictureNoise low;
        low.full.a = 2e-6;
        low.half.a = 2e-6;
        const float3 colour{0.30f, 0.20f, 0.06f};
        std::vector<float3> leaves(size_t(m) * m);
        uint32_t state = 777;
        auto next = [&] { state = state * 1664525u + 1013904223u; return (double(state >> 8) + 0.5) / 16777216.0; };
        for (float3 &p : leaves) {
            const float light = float(0.05 + 1.9 * next() * next());
            for (int c = 0; c < 3; ++c)
                p[c] = colour[c] * light + float(0.002 * (next() - 0.5));
        }
        auto mean = [&](const std::vector<float3> &v) {
            std::array<double, 3> sum{};
            for (const float3 &p : v)
                for (int c = 0; c < 3; ++c)
                    sum[size_t(c)] += p[c];
            return sum;
        };
        const std::array<double, 3> b0 = mean(leaves);
        reduceColourNoise(leaves, m, m, low);
        const std::array<double, 3> b1 = mean(leaves);
        const double red = (b1[0] / b1[1]) / (b0[0] / b0[1]), blue = (b1[2] / b1[1]) / (b0[2] / b0[1]);
        std::snprintf(line, sizeof line, "a textured area of one colour keeps its colour: red over green x%.4f, blue x%.4f",
                      red, blue);
        check(std::abs(red - 1) < 0.002 && std::abs(blue - 1) < 0.002, line);
    }
}

// A border round the print, to the Mac checks' own layouts and colours
// (tests/checks): its canvas, what each output space makes of its colour, and
// the settings it is kept in. The files themselves are the self-test's.
void borderChecks()
{
    std::printf("a border round the print: its canvas, its colour and its settings\n");
    const double low = PrintBorder::kNarrowest * 100, high = PrintBorder::kWidest * 100;
    bool every = finerlow::value(-1, low, high, 1) == 0 && finerlow::value(2, low, high, 1) == 50;
    for (int i = 0; i <= 500; ++i)
        every = every && finerlow::value(finerlow::place(i / 10.0, low, high), low, high, 1) == i / 10.0;
    check(every, "every width in tenths of a percent has its place on the slider");
    check(std::abs(finerlow::place(1, low, high) - 0.1414) < 0.001 && finerlow::place(5, low, high) < 0.32,
          "the first percent has 14 % of its way, as on the Mac");
    using L = PrintBorder::Layout;
    using Sides = std::optional<PrintBorder::Proportion>;
    const auto border = [](Sides sides, double width) {
        PrintBorder b;
        b.canvas = sides;
        b.width = width;
        return b;
    };
    struct Case {
        const char *name;
        PrintBorder border;
        int w, h, longEdge;
        L want;
    };
    const Sides even, square = PrintBorder::Proportion{1, 1};
    const Case cases[] = {
        {"even", border(even, 0.05), 6000, 4000, 0, {6400, 4400, 6000, 4000, 200, 200}},
        {"even, upright", border(even, 0.05), 4000, 6000, 0, {4400, 6400, 4000, 6000, 200, 200}},
        {"square, no width", border(square, 0), 6000, 4000, 0, {6000, 6000, 6000, 4000, 0, 1000}},
        {"4:5", border(PrintBorder::Proportion{4, 5}, 0.05), 6000, 4000, 0, {6400, 8000, 6000, 4000, 200, 2000}},
        {"16:9 of an upright", border(PrintBorder::Proportion{16, 9}, 0.1), 4000, 6000, 0, {12089, 6800, 4000, 6000, 4044, 400}},
        {"none at all", border(even, 0), 6000, 4000, 0, {6000, 4000, 6000, 4000, 0, 0}},
        {"even at 2200 px", border(even, 0.05), 6000, 4000, 2200, {2200, 1513, 2062, 1375, 69, 69}},
        {"square at 1000 px", border(square, 0), 6000, 4000, 1000, {1000, 1000, 1000, 667, 0, 166}},
        {"a long edge it is under", border(square, 0.05), 600, 400, 4000, {640, 640, 600, 400, 20, 120}},
    };
    std::string wrong;
    for (const Case &c : cases) {
        const L got = c.border.layout(c.w, c.h, c.longEdge);
        if (!(got == c.want))
            wrong += std::string(" ") + c.name + ": " + std::to_string(got.width) + "x" + std::to_string(got.height)
                     + " holding " + std::to_string(got.pictureWidth) + "x" + std::to_string(got.pictureHeight);
    }
    check(wrong.empty(), "the canvas in whole pixels, its long edge the file's, a picture never enlarged" + wrong);

    int tried = 0, off = 0;
    std::string first;
    for (const Sides &sides : {even, square, Sides({4, 5}), Sides({5, 4}), Sides({2, 3}), Sides({3, 2}), Sides({9, 16}),
                               Sides({16, 9}), Sides({7, 5})})
        for (const double width : {0.0, 0.013, 0.05, 0.31, 0.5})
            for (const auto &[w, h] : {std::pair(8256, 5504), {4024, 6048}, {2731, 2731}, {6048, 2233}, {601, 401}})
                for (const int longEdge : {0, 2048, 333}) {
                    const PrintBorder b = border(sides, width);
                    const L l = b.layout(w, h, longEdge);
                    ++tried;
                    const int left = l.x, right = l.width - l.x - l.pictureWidth;
                    const int top = l.y, bottom = l.height - l.y - l.pictureHeight;
                    const int least = std::min({left, right, top, bottom});
                    // from the longer side, which rounding to a pixel moves least
                    const double scale = w >= h ? double(l.pictureWidth) / w : double(l.pictureHeight) / h;
                    bool good = least >= 0 && std::abs(left - right) <= 1 && std::abs(top - bottom) <= 1
                        && std::abs(least - width * std::min(w, h) * scale) <= 1.5
                        && std::abs(l.pictureHeight - h * scale) <= 1 && std::abs(l.pictureWidth - w * scale) <= 1
                        && scale <= 1 && (longEdge == 0 || std::max(l.width, l.height) <= longEdge);
                    if (sides) {
                        const double ratio = sides->width / sides->height;
                        good = good && std::abs(l.width - l.height * ratio) <= std::max(1.0, ratio) / 2 + 0.5;
                    } else {
                        good = good && left == right && top == bottom && left == top;
                    }
                    // the canvas drawn on screen is the same shape
                    const auto [cw, ch] = b.canvasOf(w, h);
                    good = good && std::abs(cw / ch / (double(l.width) / l.height) - 1)
                                       < 2.0 / std::min(l.width, l.height) + 2e-3;
                    if (!good && ++off == 1)
                        first = ", the first " + std::to_string(l.width) + "x" + std::to_string(l.height);
                }
    check(off == 0, std::to_string(tried) + " canvases hold their proportion and the border its width"
                        + (off ? ": " + std::to_string(off) + " do not" + first : ""));
    const L huge = border(PrintBorder::Proportion{1, 40}, 0.5).layout(11648, 8736);
    check(huge.height <= 65500 && double(huge.width) * huge.height <= 6e8,
          "never larger than a file can be: " + std::to_string(huge.width) + "x" + std::to_string(huge.height));

    // what the Mac's makes of them, through ColorSync
    struct Made {
        PrintBorder::Colour colour;
        const char *space;
        double rgb[3];
    };
    const PrintBorder::Colour red{200.0 / 255, 40.0 / 255, 30.0 / 255}, blue{0.02, 0.5, 0.97}, beyond{1.1, -0.1, 0.4};
    const Made made[] = {
        {red, "sRGB", {0.784314, 0.156863, 0.117647}},          {red, "Display P3", {0.721207, 0.220056, 0.164966}},
        {red, "ITU-R BT.2020", {0.642096, 0.270754, 0.163933}}, {red, "ProPhoto RGB", {0.525939, 0.238424, 0.124388}},
        {blue, "Display P3", {0.218875, 0.492284, 0.938213}},   {blue, "ITU-R BT.2020", {0.368546, 0.492892, 0.933129}},
        {blue, "ProPhoto RGB", {0.411944, 0.423950, 0.903346}}, {beyond, "sRGB", {1, 0, 0.4}},
        {beyond, "Display P3", {1, 0.195079, 0.412059}},        {beyond, "ITU-R BT.2020", {0.897331, 0.309828, 0.407909}},
        {beyond, "ProPhoto RGB", {0.802626, 0.303982, 0.328437}},
    };
    double worst = 0;
    std::string where;
    PrintBorder b;
    for (const Made &m : made) {
        b.colour = m.colour;
        const auto c = b.components(m.space);
        for (size_t i = 0; i < 3; ++i)
            if (const double d = std::abs(c[i] - m.rgb[i]); d > worst) {
                worst = d;
                where = m.space;
            }
    }
    char line[160];
    std::snprintf(line, sizeof line, "a colour in every output space as the Mac's, off by %.5f at most (%s)", worst, where.c_str());
    check(worst < 1e-3, line);
    bool exact = true;
    for (const char *space : {"sRGB", "Display P3", "ITU-R BT.2020", "ProPhoto RGB"})
        for (const double v : {0.0, 1.0}) {
            b.colour = {v, v, v};
            exact = exact && b.components(space) == std::array<double, 3>{v, v, v};
        }
    check(exact, "white and black exactly, in each");

    // the settings: as the Mac writes them, before there were borders, damaged
    const auto parsed = [](const char *text) {
        return printBorderFromJson(QJsonDocument::fromJson(QByteArray(text)).object());
    };
    PrintBorder macs = border(PrintBorder::Proportion{7, 5}, 0.123);
    macs.colour = {0.8, 0.2, 0.1};
    const char *text = R"({"canvas":{"height":5,"width":7},"colour":{"blue":0.1,"green":0.2,"red":0.8},"enabled":true,"width":0.123})";
    check(parsed(text) == macs && QJsonDocument(printBorderToJson(macs)).toJson(QJsonDocument::Compact) == text,
          "read and written as the Mac writes one");
    const Recipe before;
    Recipe framed = before;
    framed.border = macs;
    check(!recipeToJson(before).contains("border") && recipeFromJson(recipeToJson(framed)) == framed
              && parsed(R"({"later":[1,2],"width":0.2})") == border(even, 0.2),
          "a recipe without one says nothing of borders, one with it comes back whole, and what is missing is as it starts");
    check(border(PrintBorder::Proportion{-3, 0}, std::nan("")).layout(600, 400) == border(even, 0.05).layout(600, 400),
          "impossible sides and widths are the standard border");
    check(framed.withoutBorder() == before && LookBaker::perPixel(framed) == LookBaker::perPixel(before),
          "no LUT takes one along");
    check(joined(recipeChangeNames(before, framed, Vocabulary::Photographic, false)) == "Border", "undone as Border");

    std::string menu;
    for (const BorderCanvas &c : borderCanvases())
        menu += (menu.empty() ? "" : ", ") + c.name.toStdString();
    const auto named = [](const PrintBorder &of, bool typing) { return borderCanvases()[size_t(borderCanvas(of, typing))].name; };
    check(menu == "Even all round, 1:1, 4:5, 5:4, 2:3, 3:2, 9:16, 16:9, Custom" && named(border(even, 0), false) == "Even all round"
              && named(border(PrintBorder::Proportion{4, 5}, 0), false) == "4:5"
              && named(border(PrintBorder::Proportion{4, 5}, 0), true) == "Custom" && named(macs, false) == "Custom",
          "the canvas menu: " + menu);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    QString packsDir = PackLibrary::defaultDirectory();
    if (const qsizetype i = args.indexOf("--packs"); i >= 0 && i + 1 < args.size()) {
        packsDir = args[i + 1];
        args.remove(i, 2);
    }
    if (!args.isEmpty()) {
        std::fprintf(stderr, "usage: flxport-checks [--packs DIR]\n");
        return 2;
    }

    try {
        PackLibrary packs(packsDir);
        // The paper as a film is picked (Settings, Film & Paper), in both rules:
        // tests/app's sequence, the memory kept as the documents keep it.
        Recipe r;
        PaperMemory memory;
        PaperRule rule = PaperRule::FollowsFilm;
        auto pick = [&](const std::string &stock) { r = pickingFilm(r, stock, packs, rule, memory); };
        auto paper = [&](const std::string &stock) {
            rememberPaper(memory, stock, r.filmStock, packs);
            r.printStock = stock;
        };
        auto from = [&](const std::string &film, const std::string &on) {
            r.filmStock = film;
            r.printStock = on;
        };

        std::printf("the paper follows the film\n");
        from("kodak_portra_400", "kodak_portra_endura");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_ektacolor_edge", "Gold 200 brings its own paper, Ektacolor Edge (" + r.printStock + ")");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "Tri-X its own, Multigrade (" + r.printStock + ")");
        paper("kodak_portra_endura");
        pick("ilford_hp5_plus");
        check(r.printStock == "ilford_multigrade_rc_deluxe",
              "HP5 its own again, whatever was chosen for Tri-X (" + r.printStock + ")");
        pick("kodak_exr_200t");
        check(r.printStock == "fujifilm_fcp_3519", "EXR 200T moves the print onto F-CP 3519 (" + r.printStock + ")");
        pick("fujifilm_eterna_500t");
        check(r.printStock == "fujifilm_fcp_3510", "Eterna 500T onto its own, F-CP 3510");
        pick("kodak_5251_50t");
        check(r.printStock == "kodak_5385", "5251 onto its companion print film, 5385 (" + r.printStock + ")");
        pick("kodak_double_x_5222");
        check(r.printStock == "kodak_2302", "Double-X onto its silver release print film, 2302 (" + r.printStock + ")");
        paper("kodak_2393");
        pick("kodak_vision3_250d");
        check(r.printStock == "kodak_2383", "Vision3 250D onto 2383, from a print film chosen by hand too");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_portra_endura", "a still film leaves the print film for its own paper");

        std::printf("the paper stays with the kind of film\n");
        memory.clear();
        rule = PaperRule::StaysWithKind;
        from("kodak_portra_400", "kodak_portra_endura");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_portra_endura", "Gold 200 stays on the colour paper Portra 400 was on");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe",
              "Tri-X, the first black-and-white film, its own paper (" + r.printStock + ")");
        pick("ilford_hp5_plus");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "another black-and-white film keeps the paper");
        paper("kodak_portra_endura");
        pick("kodak_tri_x_400");
        check(r.printStock == "kodak_portra_endura", "a colour paper chosen for a silver film stays with the next one");
        paper("ilford_multigrade_rc_deluxe");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_portra_endura", "back to colour film, back to the colour paper it was on");
        paper("fujifilm_crystal_archive_typeii");
        pick("kodak_tri_x_400");
        check(r.printStock == "ilford_multigrade_rc_deluxe", "back to black and white, back to its paper");
        pick("kodak_gold_200");
        check(r.printStock == "fujifilm_crystal_archive_typeii",
              "and to colour again, the colour paper picked last (" + r.printStock + ")");
        pick("kodak_exr_200t");
        check(r.printStock == "fujifilm_fcp_3519", "the first motion picture film, its own print film, F-CP 3519");
        pick("fujifilm_eterna_500t");
        check(r.printStock == "fujifilm_fcp_3519", "another motion picture film keeps the print film");
        paper("kodak_2393");
        pick("kodak_vision3_250d");
        check(r.printStock == "kodak_2393", "a print film chosen by hand stays (" + r.printStock + ")");
        pick("kodak_double_x_5222");
        check(r.printStock == "kodak_2302", "Double-X, the first silver motion picture film, its own print film, 2302");
        pick("kodak_vision3_500t");
        check(r.printStock == "kodak_2393", "back to colour motion picture film, back to its print film (" + r.printStock + ")");
        pick("kodak_portra_400");
        check(r.printStock == "fujifilm_crystal_archive_typeii", "a still film leaves the print film for its colour paper");
        paper("kodak_2383");
        pick("kodak_gold_200");
        check(r.printStock == "kodak_2383", "a print film chosen for a still film stays");
        pick("fujifilm_provia_100f");
        check(r.printStock == "kodak_2383", "a slide, seen on the light table, leaves the paper as it was");
        pick("kodak_portra_400");
        check(r.printStock == "kodak_2383", "and the colour negative after it keeps it");
        check(std::string(paperRuleName(PaperRule::FollowsFilm)) == "film" && paperRuleNamed("kind") == PaperRule::StaysWithKind
                  && paperRuleNamed("") == PaperRule::StaysWithKind
                  && filmKindNamed(filmKindName(FilmKind::BlackAndWhiteMotionPicture)) == FilmKind::BlackAndWhiteMotionPicture
                  && std::string(filmKindName(FilmKind::ColourMotionPicture)) == "colourMotionPicture",
              "the rule and the kinds by the names the Mac keeps them under");

        std::printf("a picture's start: the default film and paper\n");
        Recipe start = startingRecipe(packs, "", "");
        check(start.filmStock == "kodak_portra_400" && start.printStock == "kodak_portra_endura",
              "with nothing set, Portra 400 on its own paper, as before");
        start = startingRecipe(packs, "kodak_tri_x_400", "");
        check(start.filmStock == "kodak_tri_x_400" && start.printStock == "ilford_multigrade_rc_deluxe"
                  && start.grade == double(packs.pack("kodak_tri_x_400").defaultGrade()),
              "a default film alone, on its own paper at its own grade (" + start.printStock + ")");
        start = startingRecipe(packs, "kodak_tri_x_400", "kodak_portra_endura");
        check(start.filmStock == "kodak_tri_x_400" && start.printStock == "kodak_portra_endura",
              "and on the default paper set");
        start = startingRecipe(packs, "fujifilm_provia_100f", "");
        check(start.filmStock == "fujifilm_provia_100f" && !start.scanFilm
                  && packs.pack("fujifilm_provia_100f").isViewedDirectly(start.scanFilm),
              "a default slide is seen on the light table");
        start = startingRecipe(packs, "not_a_film", "not_a_paper");
        check(start.filmStock == "kodak_portra_400" && start.printStock == "kodak_portra_endura",
              "a default film or paper no longer in the app falls back to Portra 400 and its paper");
        groupChecks(packs);
        filmMenuChecks(packs);
        colourFilterChecks(packs);
        instantChecks(packs);
        commentChecks(packs);
        subfolderChecks();
        ovalChecks(packs);
        nameChecks();
        polygonChecks();
        compressionChecks();
        undoChecks();
        exportChecks();
        libraryChecks();
        duplicateChecks();
        resamplerChecks();
        borderChecks();
        decoderDetailChecks();
    } catch (const std::exception &e) {
        std::fprintf(stderr, "flxport-checks: %s\n", e.what());
        return 1;
    }
    if (failures == 0)
        std::printf("\nall checks pass\n");
    else
        std::printf("\n%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
