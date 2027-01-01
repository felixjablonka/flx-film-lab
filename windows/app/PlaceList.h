#pragma once
#include <QListView>
#include <algorithm>
#include <functional>
#include <optional>

// The sidebar's list and the grid: a list whose filter may leave out the
// picture the keys are on (X under No Rejects). Qt then has no current item,
// and the next arrow key went to the first one, as did coming back to the
// window; here the keys go on from where the picture was.
class PlaceList : public QListView
{
public:
    using QListView::QListView;
    // With a picture left out: the item `offset` places from it, or an invalid
    // index to stay. None when there is no such picture.
    std::function<std::optional<QModelIndex>(int offset)> fromLeftOut;

protected:
    QModelIndex moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) override
    {
        const int count = model() ? model()->rowCount() : 0;
        if (!currentIndex().isValid() && fromLeftOut && count > 0) {
            const QSize cell = visualRect(model()->index(0, 0)).size();
            const int columns = std::max(1, viewport()->width() / std::max(1, cell.width()));
            const int rows = std::max(1, viewport()->height() / std::max(1, cell.height()));
            int offset = 0;
            switch (action) {
            case MoveLeft: case MovePrevious: offset = -1; break;
            case MoveRight: case MoveNext:    offset = 1; break;
            case MoveUp:                      offset = -columns; break;
            case MoveDown:                    offset = columns; break;
            case MovePageUp:                  offset = -columns * rows; break;
            case MovePageDown:                offset = columns * rows; break;
            case MoveHome:                    offset = -count; break;
            case MoveEnd:                     offset = count; break;
            }
            if (const auto to = fromLeftOut(offset))
                return m_focusing ? QModelIndex() : *to;
        }
        return QListView::moveCursor(action, modifiers);
    }

    // Qt asks for a current item where there is none as the list takes the keys.
    void focusInEvent(QFocusEvent *event) override
    {
        m_focusing = true;
        QListView::focusInEvent(event);
        m_focusing = false;
    }

private:
    bool m_focusing = false;
};
