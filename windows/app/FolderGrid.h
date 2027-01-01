#pragma once

#include "FolderBrowser.h"

#include <QWidget>

#include <optional>
#include <vector>

class QLabel;
class QListView;
class QPushButton;
class QSlider;
class Segmented;
class GridModel;
class GridDelegate;
class GridList;

// The folder's pictures, or clips, filling the window to cull them (View >
// Grid, Ctrl+G, or the grid button beside the folder's name; FolderGrid.swift
// on the Mac): larger pictures in a grid, sized by the slider in its head and
// widened to fill the window, selected and flagged as in the sidebar. Click,
// Ctrl- and Shift-click select; the arrow keys move (Shift extends); P, X and
// U flag the selection; Ctrl+A selects all. Return, Space or a double click
// opens one in the editor; Esc or Done goes back to the editor as it was.
// Selecting opens nothing, so culling decodes nothing: only the cells in view
// read their pictures, 768 px on the long side, from a store of their own
// that lets them go when the grid closes (FolderBrowser::gridThumbnails).
class FolderGrid : public QWidget
{
    Q_OBJECT
public:
    explicit FolderGrid(FolderBrowser &browser, QWidget *parent = nullptr);

    // For the self-test: the list, the picture the keys move from, and the
    // width of a cell as the slider and the window make it.
    QListView *list() const;
    QString cursor() const;
    int cellWidth() const { return m_cellWidth; }
    // The slider's size, points, kept between launches.
    void setCellSize(int points);
    static constexpr const char *sizeKey = "gridCellSize";

signals:
    // in the editor, the grid closed
    void openRequested(const QString &path);
    void closeRequested();
    void flagRequested(std::optional<ImageLibrary::Flag> flag);
    // a cell's button, on a picture not in the selection: that picture alone
    void flagPathRequested(const QString &path, std::optional<ImageLibrary::Flag> flag);
    void duplicateRequested(const std::vector<QString> &paths);
    // the folder's rejects to the Recycle Bin, once confirmed (Rejects.h)
    void deleteRejectedRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QWidget *buildHead();
    void listChanged();
    // the picture the keys move from, or, once it is gone from the folder, the
    // nearest one still listed, so culling goes on where it was; one the
    // filter leaves out is still the one selected, and moved from (m_leftOut)
    void stayInPlace(const QString &was, const std::vector<QString> &before);
    void stateChanged();
    void layoutCells();
    // the browser's selection into the list's, and the list's into the browser's
    void showSelection();
    void selectionMoved();
    void contextMenu(const QPoint &at);
    std::vector<QString> targets(const QString &path) const;

    FolderBrowser &m_browser;
    QLabel *m_folderName, *m_summary;
    QPushButton *m_deleteRejected;
    Segmented *m_filter;
    QSlider *m_size;
    GridModel *m_model;
    GridDelegate *m_delegate;
    GridList *m_list;
    QString m_leftOut;
    int m_cellWidth = 0;
    bool m_syncing = false;
};
