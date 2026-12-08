#pragma once

#include <QScrollArea>
#include <QScrollBar>
#include <QWidget>

namespace hn::editor::detail {

inline void ensureFindControlVisible(QScrollArea *scroll, QWidget *control)
{
    if (!scroll || !control || !scroll->widget() || !control->isVisible()
        || !scroll->widget()->isAncestorOf(control)) return;
    // ensureWidgetVisible() follows a line edit's caret microFocusRect, which
    // can leave the rest of a tall control clipped. Scroll by its full rect.
    const QRect rect(control->mapTo(scroll->widget(), QPoint()), control->size());
    auto *horizontal = scroll->horizontalScrollBar();
    auto *vertical = scroll->verticalScrollBar();
    if (rect.left() < horizontal->value()) horizontal->setValue(rect.left());
    else if (rect.right() >= horizontal->value() + scroll->viewport()->width())
        horizontal->setValue(rect.right() - scroll->viewport()->width() + 1);
    if (rect.top() < vertical->value()) vertical->setValue(rect.top());
    else if (rect.bottom() >= vertical->value() + scroll->viewport()->height())
        vertical->setValue(rect.bottom() - scroll->viewport()->height() + 1);
}

} // namespace hn::editor::detail
