#include "resizableheaderview.h"

#include <QMouseEvent>
#include <QStyle>

ResizableHeaderView::ResizableHeaderView(QWidget* parent)
    : QHeaderView(Qt::Horizontal, parent)
{
  setMouseTracking(true);
  setToolTip(tr("Drag a column divider to resize. Double-click a divider to fit the column. Right-click a heading to choose columns."));
}

int ResizableHeaderView::lastVisibleSection() const
{
  for (int visual = count() - 1; visual >= 0; --visual) {
    const int section = logicalIndex(visual);
    if (!isSectionHidden(section)) return section;
  }
  return -1;
}

int ResizableHeaderView::nextVisibleSection(int section) const
{
  for (int visual = visualIndex(section) + 1; visual < count(); ++visual) {
    const int next = logicalIndex(visual);
    if (!isSectionHidden(next)) return next;
  }
  return -1;
}

int ResizableHeaderView::handleSectionAt(int x) const
{
  const int margin = style()->pixelMetric(QStyle::PM_HeaderGripMargin, nullptr, this);
  const int last = lastVisibleSection();
  for (int visual = 0; visual < count(); ++visual) {
    const int section = logicalIndex(visual);
    if (isSectionHidden(section)) continue;
    const int edge = sectionViewportPosition(section) +
        (isRightToLeft() ? 0 : sectionSize(section) - 1);
    // The final divider can only be reached from inside the header when it
    // borders the scrollbar. Give it an eight-pixel grip on that side too.
    const int grip = section == last ? qMax(8, margin) : margin;
    if (qAbs(x - edge) <= grip) return section;
  }
  return -1;
}

int ResizableHeaderView::stretchSection() const
{
  for (int visual = 0; visual < count(); ++visual) {
    const int section = logicalIndex(visual);
    if (!isSectionHidden(section) && sectionResizeMode(section) == QHeaderView::Stretch)
      return section;
  }
  return -1;
}

ResizableHeaderView::Target ResizableHeaderView::resizeTarget(int handle) const
{
  if (handle < 0) return {};
  const auto resizable = [this](int section) {
    return section >= 0 && (sectionResizeMode(section) == QHeaderView::Interactive ||
                            sectionResizeMode(section) == QHeaderView::ResizeToContents);
  };

  // With a stretched section, everything after it is pinned to the far edge of
  // the header. A divider there resizes the section on its far side, so the
  // divider follows the pointer, and the final divider does nothing at all.
  if (const int stretch = stretchSection();
      stretch >= 0 && visualIndex(handle) >= visualIndex(stretch)) {
    const int next = nextVisibleSection(handle);
    return resizable(next) ? Target{next, true} : Target{};
  }

  if (resizable(handle)) return {handle, false};
  if (stretchLastSection() && handle == lastVisibleSection()) return {handle, false};
  return {};
}

void ResizableHeaderView::enableManualResize(int section)
{
  const int width = sectionSize(section);
  if (stretchLastSection() && section == lastVisibleSection())
    setStretchLastSection(false);
  setSectionResizeMode(section, QHeaderView::Interactive);
  resizeSection(section, width);
}

void ResizableHeaderView::dragSection(QMouseEvent* event)
{
  if (m_Drag.section >= count() || isSectionHidden(m_Drag.section)) {
    m_Drag = {};
    return;
  }
  int distance = qRound(event->globalPosition().x() - m_DragStart);
  if (isRightToLeft()) distance = -distance;
  if (m_Drag.inverse) distance = -distance;
  resizeSection(m_Drag.section,
                qBound(minimumSectionSize(), m_DragWidth + distance,
                       maximumSectionSize()));
}

void ResizableHeaderView::mouseMoveEvent(QMouseEvent* event)
{
  if (m_Drag.section >= 0) {
    dragSection(event);
    event->accept();
    return;
  }
  QHeaderView::mouseMoveEvent(event);
  if (event->buttons() == Qt::NoButton) {
    // QHeaderView sets its own resize cursor on the header widget, which the
    // viewport inherits. Only our hit test decides which dividers can move.
    unsetCursor();
    if (resizeTarget(handleSectionAt(qRound(event->position().x()))).section >= 0)
      viewport()->setCursor(Qt::SplitHCursor);
    else
      viewport()->unsetCursor();
  }
}

void ResizableHeaderView::mousePressEvent(QMouseEvent* event)
{
  const int handle  = handleSectionAt(qRound(event->position().x()));
  const auto target = resizeTarget(handle);
  if (event->button() == Qt::LeftButton && handle >= 0 && target.section < 0) {
    // An inert divider: keep QHeaderView from resizing it on its own terms.
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton && target.section >= 0) {
    // Releasing last-section stretch can change the horizontal scroll offset.
    // Retain the section and pointer position instead of asking Qt to hit-test
    // the moved divider again after the geometry changes.
    m_Drag      = target;
    m_DragWidth = sectionSize(target.section);
    m_DragStart = event->globalPosition().x();
    enableManualResize(target.section);
    viewport()->setCursor(Qt::SplitHCursor);
    event->accept();
    return;
  }
  QHeaderView::mousePressEvent(event);
}

void ResizableHeaderView::mouseReleaseEvent(QMouseEvent* event)
{
  if (event->button() == Qt::LeftButton && m_Drag.section >= 0) {
    dragSection(event);
    const int section = m_Drag.section;
    m_Drag            = {};
    event->accept();
    if (m_Callback) m_Callback(section, true);
    return;
  }
  QHeaderView::mouseReleaseEvent(event);
}

void ResizableHeaderView::mouseDoubleClickEvent(QMouseEvent* event)
{
  const int handle  = handleSectionAt(qRound(event->position().x()));
  const auto target = resizeTarget(handle);
  if (event->button() == Qt::LeftButton && handle >= 0 && target.section < 0) {
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton && target.section >= 0) {
    m_Drag = {};
    enableManualResize(target.section);
    emit sectionHandleDoubleClicked(target.section);
    event->accept();
    if (m_Callback) m_Callback(target.section, false);
    return;
  }
  QHeaderView::mouseDoubleClickEvent(event);
}
