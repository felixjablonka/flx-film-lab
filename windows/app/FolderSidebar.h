#pragma once

#include "FolderBrowser.h"

#include <QWidget>

#include <functional>
#include <optional>

class QLabel;
class QListView;
class QMenu;
class QPushButton;
class QStackedWidget;
class QToolButton;
class Segmented;
class SidebarModel;
class SidebarList;

// The folder's pictures down the left of the window, a small print and its
// name beside it (FolderSidebar.swift): click one to show it, Ctrl- or
// Shift-click to select several for Paste Settings to Selected and the
// toolbar's Export, Up and Down to step (with Shift to extend the selection), Ctrl+A
// for all. P picks, X rejects and U unflags what is selected; a reject is
// dimmed and left out of batch actions, its file as it is until Delete
// Rejected, in the head, moves it to the Recycle Bin.
//
// A selection is a thin accent line round the print, not a highlight. It
// watches the browser and its thumbnails alone, never the document, so a
// slider dragged never lays it out again.
class FolderSidebar : public QWidget
{
    Q_OBJECT
public:
    explicit FolderSidebar(FolderBrowser &browser, QWidget *parent = nullptr);
    // For the self-test: the list's viewport, and the centre of a row's pick
    // or reject button in it (shown while the pointer is over the row)
    QWidget *listViewport() const;
    QPoint flagButtonCentre(int row, ImageLibrary::Flag kind) const;
    // A submenu of `menu`, `title`, with the browser's orders, File Name and
    // Date Shot, the one it sorts by ticked: the header's ••• menu's, and the
    // View menu's (FolderBrowser.Order).
    static QMenu *addSortMenu(QMenu *menu, const QString &title, FolderBrowser &browser);

signals:
    void openRequested(const QString &path);
    void openFolderRequested();
    void flagRequested(std::optional<ImageLibrary::Flag> flag);
    // a row's button, on a picture not in the selection: that picture alone
    void flagPathRequested(const QString &path, std::optional<ImageLibrary::Flag> flag);
    void pasteToSelectedRequested();
    void exportSelectedRequested();
    void stepRequested(int offset);
    // The folder as a grid filling the window (FolderGrid).
    void gridRequested();
    // Duplicates of these, each right after its file (Duplicates.h).
    void duplicateRequested(const std::vector<QString> &paths);
    // These duplicates deleted, once confirmed; never a file.
    void deleteDuplicatesRequested(const std::vector<QString> &paths);
    // The folder's rejects to the Recycle Bin, once confirmed (Rejects.h).
    void deleteRejectedRequested();

private:
    QWidget *buildHeader();
    QWidget *buildFooter();
    void listChanged();
    void stateChanged();
    // the browser's selection and picture on screen into the list's
    void showSelection();
    // the list's selection into the browser's, and the picture clicked or
    // stepped to opened
    void selectionMoved();
    void currentMoved(const QString &path);
    void contextMenu(const QPoint &at);
    void showInExplorer(const QString &path);

    FolderBrowser &m_browser;
    QStackedWidget *m_pages;
    QLabel *m_folderName, *m_summary;
    QToolButton *m_menuButton, *m_deleteRejected;
    QMenu *m_menu;
    QAction *m_deleteRejectedItem;
    Segmented *m_filter;
    SidebarModel *m_model;
    SidebarList *m_list;
    std::function<QPoint(int, ImageLibrary::Flag)> m_buttons;     // flagButtonCentre's
    QWidget *m_footer;
    QLabel *m_selectedLabel, *m_rejectsLabel;
    QPushButton *m_paste;
    // set while the browser's selection is being put into the list's
    bool m_syncing = false;
};
