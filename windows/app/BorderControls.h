#pragma once

#include "PrintBorder.h"

#include <QPointer>
#include <QString>
#include <QWidget>

class Choice;
class ParamSlider;
class QColorDialog;
class QLineEdit;
class ToggleRow;

// The inspector's Border (BorderControls on the Mac): whether there is one,
// the canvas's proportions, its colour and how wide it is. The canvas shows it
// as it is set.
class BorderControls : public QWidget
{
    Q_OBJECT
public:
    explicit BorderControls(QWidget *parent = nullptr);
    ~BorderControls() override;
    // The border of the picture on screen, with no signal.
    void setBorder(const PrintBorder &border, const QString &picture);
    // The colour panel, while it is open.
    QColorDialog *colourPanel() const;

signals:
    void borderChanged(const PrintBorder &border);

private:
    class Swatch;
    void change(const PrintBorder &border);
    void refresh();
    // neither white nor black
    bool isOwn() const;
    // what the third button shows: this border's own colour, else the last chosen
    PrintBorder::Colour own() const;
    // a click on the third button: its colour taken up, the panel opened
    void pick();
    void closePanel();

    PrintBorder m_border;
    QString m_picture;
    // Custom chosen for this picture: its sides show, to be typed, also while
    // they are ones the menu has
    bool m_typing = false;
    ToggleRow *m_enabled;
    QWidget *m_controls, *m_custom;
    Choice *m_canvas;
    QLineEdit *m_canvasWidth, *m_canvasHeight;
    Swatch *m_white, *m_black, *m_own;
    ParamSlider *m_width;
    QPointer<QColorDialog> m_panel;
};
