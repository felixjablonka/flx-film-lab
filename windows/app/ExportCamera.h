#pragma once

#include "LogFormats.h"

#include <QByteArray>
#include <QString>

#include <optional>
#include <utility>

// The camera a picture or clip was taken with, as a folder is named after it
// (ExportSubfolder; the Mac's ExportCamera, which gives the same names): its
// brand and its model apart, each empty where the file does not say. A picture's
// is FolderBrowser::pictureCamera.
struct ExportCamera {
    QString brand, model;
    bool operator==(const ExportCamera &) const = default;

    // From what the file says, "NIKON CORPORATION" and "NIKON Z 7": the maker
    // as a brand and the model without it. A model that begins with a brand is
    // that brand's, whoever makes it now: Ricoh's "PENTAX K-3" is a Pentax.
    static ExportCamera named(const QString &make, const QString &model);
    // A clip's, from its file: as QuickTime or a Sony camera has it (`tags`),
    // else what Nikon writes in a block of its own ('NCTG'), or the EXIF of the
    // small picture that Lumix cameras and others keep beside the film. Many
    // clips name none.
    static ExportCamera ofClip(const QString &path, const CameraTags &tags);

    // The maker and the model.
    using Found = std::optional<std::pair<QString, QString>>;
    // Nikon's block: entries of a number, a type (2 is text), a count and the
    // value; the maker is 1 and the model 2, the first two.
    static Found nikon(const QByteArray &data);
    // The first EXIF block that names a camera: a TIFF header after "Exif",
    // whose first directory has the maker (271) and the model (272) as text.
    static Found exif(const QByteArray &data);
};
