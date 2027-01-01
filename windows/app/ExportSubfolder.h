#pragma once

#include "ExportCamera.h"

#include <QDate>
#include <QString>
#include <QStringList>

#include <initializer_list>
#include <optional>
#include <set>
#include <vector>

// What the name of the sub-folder exports go in can be made of, each once.
enum class SubfolderPart {
    // The days the first and the last picture or clip of its folder were shot:
    // the folder's, not the export's, so that whatever is exported from a
    // shoot, and whenever, goes by the same.
    Shot, Last,
    Exported,       // the day of the export
    Source,         // the folder the picture or clip is in
    Make, Model,    // the camera each was taken with, its brand and its model
    Film,           // the film each is on
    Own,            // words of the person's own
};
const std::vector<SubfolderPart> &subfolderParts();
QString subfolderPartTitle(SubfolderPart part);

// The sub-folder Export and Export Selected offer in the folder
// ExportDestination has them start in (Settings, Export; the Mac's
// ExportSubfolder), under the Mac's names and values, "shot+make+model": none,
// or one named after the parts chosen, in their order.
class ExportSubfolder
{
public:
    ExportSubfolder() = default;
    // Each part once, where it comes first.
    ExportSubfolder(std::initializer_list<SubfolderPart> parts);
    // A part this version does not know is left out.
    static ExportSubfolder fromValue(const QString &value);
    QString value() const;

    const std::vector<SubfolderPart> &parts() const { return m_parts; }
    bool has(SubfolderPart part) const;
    // Puts `part` at the end of the name, if it is not in it; takes it out;
    // moves it to the place `place` has among all of them afterwards.
    void add(SubfolderPart part);
    void remove(SubfolderPart part);
    void move(SubfolderPart part, size_t place);

    // Whether the name has a day in it, written as exportDateStyle says;
    // whether the folder's pictures have to be read for it; whether it depends
    // on the camera, which the file is read for.
    bool namesDay() const { return has(SubfolderPart::Exported) || readsShot(); }
    bool readsShot() const { return has(SubfolderPart::Shot) || has(SubfolderPart::Last); }
    // Whether it says from when to when the folder was shot, and whether the
    // person's own words stand between the two, "to".
    bool namesSpan() const { return has(SubfolderPart::Shot) && has(SubfolderPart::Last); }
    bool joinsSpan() const;
    bool namesCamera() const { return has(SubfolderPart::Make) || has(SubfolderPart::Model); }
    // What it goes by that is not the same for every picture or clip of a
    // folder, "camera and film": Export Selected sorts by these. Empty for none.
    QString kinds() const;

    bool operator==(const ExportSubfolder &) const = default;

private:
    std::vector<SubfolderPart> m_parts;
};

ExportSubfolder exportSubfolder();
void setExportSubfolder(const ExportSubfolder &subfolder);
// What goes between the parts: "space", "hyphen" or "underscore".
const QStringList &exportSubfolderSeparators();
QString exportSubfolderSeparator();
void setExportSubfolderSeparator(const QString &separator);
QString exportSubfolderName();
void setExportSubfolderName(const QString &name);
// How a day is written, "YYYYMMDD" unless set: the year first, which sorts by
// date. "YYYYMM", the month alone, puts what is shot in it together.
const QStringList &exportDateStyles();
QString exportDateStyle();
void setExportDateStyle(const QString &style);
QString dayText(const QDate &day, const QString &style);

// The parts chosen and what each says for one export; empty for what is not
// known.
struct SubfolderNaming {
    ExportSubfolder subfolder;
    QString style = exportDateStyles().front(), separator = exportSubfolderSeparators().front();
    QString source;                     // the folder the pictures or clips are in
    QDate shot, last;                   // the days its first and its last were shot
    QDate exported = QDate::currentDate();
    ExportCamera camera;
    QString film, own;

    // As Settings has it now, for what is in `source`.
    static SubfolderNaming current(const QString &source);
    // The sub-folder's name; empty where there is none to make: no parts
    // chosen, or nothing known of any. What is not known is left out, and so is
    // what would be said twice: a date that the source folder's name begins
    // with, or the same words again. From when to when is said whole, or, shot
    // on one day, as that day, without the words between.
    QString name() const;
    // The sub-folder in `base`; empty where there is none to make, as for
    // pictures that are in a folder of that name already, `base`.
    QString folder(const QString &base) const;
};
// Whether `name` already begins with what `style` says of `day`, however it is
// written. Any day of a month says the month; the month alone does not say the
// day.
bool beginsWithDay(const QString &name, const QDate &day, const QString &style);
// `name` as a folder can be called on Windows, on a Mac and on a drive they
// share; empty if nothing is left of it. cleanFolderName leaves out "_" before
// the name of a device of Windows', "CON", for a part of a name.
QString cleanFolderName(const QString &name);
QString usableFolderName(const QString &name);

// Where an export's dialog opens: a folder, and the one made for it, taken
// away again if nothing came to be in it.
class ExportStart
{
public:
    ExportStart() = default;
    // The sub-folder `naming` gives in `base`, made if it is not there; `base`
    // itself where there is none, and where it cannot be made, on a drive that
    // cannot be written to.
    ExportStart(const SubfolderNaming &naming, const QString &base);
    // `base`, each picture or clip to go into a sub-folder of its own there.
    static ExportStart sorting(const SubfolderNaming &naming, const QString &base);
    // `folder` there to write into, made if it is not; throws where it cannot be.
    static ExportStart making(const QString &folder);

    const QString &folder() const { return m_folder; }
    // folder(), where it was not there before.
    const QString &made() const { return m_made; }
    // Whether each goes into a sub-folder of its own, for Export Selected where
    // that is not the same for all, by film or camera (ExportSubfolder::kinds):
    // the dialog opens in the folder they are in. Whether the camera is needed.
    bool sorts() const { return m_each.has_value(); }
    bool needsCamera() const { return m_each && m_each->subfolder.namesCamera(); }
    // Where in `chosen`, the folder chosen in the dialog, one on `film` from
    // `camera` goes: its own sub-folder, or `chosen` itself.
    QString folderIn(const QString &chosen, const QString &film, const ExportCamera &camera) const;
    // The file `stem` in `folder`, numbered after `mark` where one of that name
    // is there or among `taken`, paths in small letters, which it joins.
    static QString unused(const QString &stem, const QString &mark, const QString &suffix, const QString &folder,
                          std::set<QString> &taken);

    // Takes the folder made for the dialog away again if it is empty: the
    // dialog was cancelled, another folder chosen, or nothing written. A
    // folder with anything in it stays.
    void tidy() const;

private:
    QString m_folder, m_made;
    std::optional<SubfolderNaming> m_each;
};
