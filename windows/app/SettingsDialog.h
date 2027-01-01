#pragma once

#include "AppSettings.h"
#include "ExportSubfolder.h"
#include "Packs.h"
#include "Theme.h"
#include "Vocabulary.h"

#include <QDialog>

#include <string>
#include <utility>
#include <vector>

class Document;
class LinkButton;
class PathLabel;
class QCheckBox;
class QComboBox;
class QScrollArea;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class Segmented;
class StockPicker;
class SubfolderNameEditor;
class Switch;

// The app's own settings (File > Settings…, Ctrl+,; SettingsView.swift): how
// it looks and works, the same for every picture and clip, kept between
// launches. What belongs to a picture, its output colour space among it,
// stays in the inspector and travels with its settings and presets. Each
// change applies at once; the window stays open beside the app's. Four tabs:
// General; Export, where exports go and what is written in them; Film & Paper,
// what a picture opens with and how the paper follows the film; and Films,
// which the Film menu lists.
class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(Document &document, QWidget *parent = nullptr);

    enum class Page { General, Export, FilmAndPaper, Films };
    void showPage(Page page);
    Page page() const { return m_page; }

    // What each control does when it is changed, for the tests as for a click.
    void chooseTextSize(theme::TextSize size);
    void chooseVocabulary(Vocabulary vocabulary);
    void choosePreviewSize(int pixels);
    void chooseSidecars(bool on);
    // Where Export and Export Selected first offer to save (ExportDestination):
    // a folder of one's own with none set asks for one at once, and goes back to
    // the picture's folder if none is given. The folder as the dialog gives it.
    void chooseExportDestination(ExportDestination destination);
    void chooseExportFolder(const QString &folder);
    // The folder's row as shown: "No folder chosen" or the folder; whether the
    // row shows (a folder of one's own chosen), and the note that it is gone.
    QString exportFolderText() const;
    bool exportFolderShown() const;
    bool exportFolderMissingShown() const;
    // The sub-folder of it exports go in (ExportSubfolder), put together in its
    // editor; the text of one's own, what goes between the parts and how a day
    // is written, and whether the rows for these three show; the example under
    // it, "Exports/20261224 Nikon Z f", and the words on what was chosen.
    void chooseExportSubfolder(const ExportSubfolder &subfolder);
    void chooseExportSubfolderName(const QString &name);
    void chooseExportSubfolderSeparator(const QString &separator);
    void chooseExportDateStyle(const QString &style);
    SubfolderNameEditor *exportSubfolderEditor() const { return m_subfolder; }
    bool exportDateStyleShown() const;
    bool exportSubfolderNameShown() const;
    bool exportSubfolderSeparatorShown() const;
    QString exportSubfolderExample() const;
    QString exportSubfolderText() const;
    // What an exported picture's or clip's comment names (ExportComment).
    void chooseExportComment(const ExportComment &comment);
    // A film in the Film menu or left out; a group's films, every film with
    // an empty group.
    void chooseFilmShown(const std::string &stock, bool shown);
    void chooseGroupShown(const std::string &group, bool shown);
    // What a picture with no settings of its own opens with; the default film,
    // which brings its own paper, and the default paper; how the paper follows
    // a change of film.
    void chooseNewPictures(NewPictures choice);
    void chooseDefaultFilm(const std::string &stock);
    void chooseDefaultPaper(const std::string &stock);
    void choosePaperRule(PaperRule rule);
    // The default film and paper as the pickers show them, and whether the
    // paper's is shown: a slide or an instant print has none.
    std::string shownDefaultFilm() const;
    std::string shownDefaultPaper() const;
    bool defaultPaperShown() const;
    // Every control shown as things are, and what the previews do on the
    // monitor the window is on.
    void refresh();
    QString monitorText() const;
    QString filmsShownText() const;      // "58 of 61 films shown"
    // The comment the switches would write, on Tri-X through a red filter on
    // Multigrade, or that nothing is.
    QString commentExampleText();

signals:
    // MainWindow builds the inspectors and the sidebars again
    void textSizeChanged();
    void vocabularyChanged(Vocabulary vocabulary);
    // the Film menus list the films again
    void filmsChanged();

protected:
    void showEvent(QShowEvent *) override;

private:
    QWidget *buildGeneral();
    QWidget *buildExport();
    QWidget *buildFilmAndPaper();
    QWidget *buildFilms();
    // the folder chooser, opening at the folder set; whether one was chosen
    bool askForExportFolder();
    // as tall as the page's words need, or the screen is
    void fit();
    void showSubfolderExample();

    Document &m_doc;
    Page m_page = Page::General;
    Segmented *m_tabs;
    QScrollArea *m_pages;       // the first three
    QWidget *m_general, *m_export, *m_filmAndPaper, *m_films;
    Segmented *m_textSize;
    QComboBox *m_names, *m_preview;
    Switch *m_sidecars;
    QRadioButton *m_exportPicture, *m_exportOwn;
    QWidget *m_exportFolderRow;
    PathLabel *m_exportFolder;
    QLabel *m_exportFolderMissing;
    SubfolderNameEditor *m_subfolder;
    QLabel *m_subfolderExample;
    QComboBox *m_separator, *m_dateStyle;
    QWidget *m_separatorRow, *m_dateStyleRow, *m_subfolderNameRow;
    QLineEdit *m_subfolderName;
    QLabel *m_subfolderNote;
    Switch *m_commentEditedWith, *m_commentFilm, *m_commentPaper, *m_commentFilter;
    QLabel *m_commentExample;
    QLabel *m_monitor;
    Switch *m_checkUpdates;
    QLabel *m_lastCheck;
    QPushButton *m_checkNow;
    QRadioButton *m_carryLook, *m_defaultStocks, *m_followsFilm, *m_staysWithKind;
    StockPicker *m_defaultFilm, *m_defaultPaper;
    QWidget *m_defaultPaperRow;
    QLabel *m_noPaper;
    std::vector<StockGroup> m_groups;
    QLabel *m_filmsShown;
    QPushButton *m_showAll;
    std::vector<std::pair<std::string, QCheckBox *>> m_filmBoxes;
    std::vector<LinkButton *> m_groupButtons;       // each group's Hide All or Show All, in m_groups' order
};
