#pragma once

#include "ExportProgress.h"

#include <QMenu>
#include <QPointer>
#include <QToolButton>

#include <functional>
#include <optional>

class ExportPanel;

// Export, at the end of the toolbar, for both halves (ExportButton.swift). It
// writes what is selected: the picture or clip on screen, or, with several
// selected, those, their number a badge on its corner; a click then opens a
// menu with them and with only the one on screen. While an export of several
// runs, or a clip's, a line round it fills, and a click opens a panel with how
// far it is and Stop.
//
// Whatever it shows, it is the same button at the same width: the badge lies
// over the toolbar, on its corner.
class ExportButton : public QToolButton
{
    Q_OBJECT
public:
    struct State {
        bool clips = false, inGrid = false;
        // whether the one on screen can be exported now, and what that does
        bool ready = false;
        QString help;
        // how many of the selection Export would write, the rejects left out;
        // none: the one on screen (FolderBrowser::exportTarget)
        std::optional<int> target;
        int selected = 0, rejects = 0;
        // a click asks which: those, or only the one on screen
        // (FolderBrowser::exportAsks)
        bool asks = false;
        // the export under way, and how much of the one being written is done
        std::optional<ExportProgress> progress;
        double part = 0;
        // how the last one ended
        std::optional<ExportResult> result;
        bool operator==(const State &) const = default;
        QString noun() const { return clips ? QStringLiteral("clip") : QStringLiteral("picture"); }
        // the badge's number; empty with none
        QString badge() const;
    };

    explicit ExportButton(QWidget *parent = nullptr);
    const State &state() const { return m_state; }
    void setState(const State &state);
    QSize sizeHint() const override { return {40, 34}; }
    QSize minimumSizeHint() const override { return sizeHint(); }
    // The panel, while it is open.
    QWidget *panel() const;
    // The menu, while it is open.
    QMenu *menu() const { return m_menu; }
    // The badge, once there has been one (hidden without a number).
    QWidget *badge() const { return m_badge; }
    // Called once the button is in the toolbar: the badge lies over `bar`.
    void putBadgeOver(QWidget *bar);

signals:
    void exportRequested();
    // Only the one on screen, whatever else is selected.
    void exportThisRequested();
    void stopRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void openPanel();
    void openMenu();
    // Where `width` px of it open: under the button, their right edges in line.
    QPoint below(int width) const;
    void placeBadge();
    QString tip() const;

    State m_state;
    QPointer<ExportPanel> m_panel;
    QPointer<QMenu> m_menu;
    QWidget *m_badge = nullptr;
};
