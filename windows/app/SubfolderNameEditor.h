#pragma once

#include "ExportSubfolder.h"

#include <QRect>
#include <QWidget>

#include <vector>

class QAbstractButton;

// The name of the exports' sub-folder, put together by hand (Settings, Export;
// the Mac's SubfolderNameEditor): the parts in it as pieces to drag into order,
// the others making room, over every part there is to add with a click. A piece
// is taken out by its cross, or moved and taken out by its menu, or with the
// keyboard: Ctrl+Left, Ctrl+Right, Delete.
class SubfolderNameEditor : public QWidget
{
    Q_OBJECT
public:
    explicit SubfolderNameEditor(QWidget *parent = nullptr);

    void setSubfolder(const ExportSubfolder &subfolder);

    // How many of the other pieces, which run in lines, come before `point`.
    static size_t placeAt(const QPoint &point, const std::vector<QRect> &others);

    // For the tests: the pieces' titles in their order, as they are shown, and
    // what there is to press.
    QStringList shown() const;
    QWidget *piece(SubfolderPart part) const;
    QAbstractButton *button(SubfolderPart part) const;

signals:
    void changed(const ExportSubfolder &subfolder);
    // the pieces need more lines, or fewer, while one is dragged
    void linesChanged();

private:
    class Piece;
    class Field;
    class AddButton;
    class AddButtons;
    Field *m_field;
    AddButtons *m_buttons;
};
