#pragma once

#include <QHeaderView>

#include <functional>

// Keep automatic column sizing until the user drags a divider. QHeaderView's
// Stretch mode normally disables that divider, including double-click to fit.
//
// A Stretch section keeps stretching, so the header never leaves empty space
// after the last column. Sections after it are pinned to the far edge: their
// dividers resize the section beyond them, and the final divider is inert.
class ResizableHeaderView final : public QHeaderView
{
public:
  // Called after the user finishes a drag (manual = true) or double-clicks a
  // divider to fit the column (manual = false).
  using ResizeCallback = std::function<void(int section, bool manual)>;

  explicit ResizableHeaderView(QWidget* parent = nullptr);

  void setResizeCallback(ResizeCallback callback) { m_Callback = std::move(callback); }

protected:
  void mouseMoveEvent(QMouseEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
  struct Target
  {
    int section  = -1;
    bool inverse = false;
  };

  int lastVisibleSection() const;
  int nextVisibleSection(int section) const;
  int stretchSection() const;
  int handleSectionAt(int x) const;
  Target resizeTarget(int handle) const;
  void enableManualResize(int section);
  void dragSection(QMouseEvent* event);

  Target m_Drag;
  int m_DragWidth  = 0;
  qreal m_DragStart = 0;
  ResizeCallback m_Callback;
};
