// SPDX-License-Identifier: MIT
#pragma once

// CADCAT's stand-in for Mitcad's OcctViewer as the drawing environment sees it: the widget the sheet lies over. Mitcad's
// floating cards over the 3D view do not exist here, so nothing covers it.

#include <vector>

#include <QMargins>
#include <QRect>
#include <QWidget>

namespace mitcad {

class OcctViewer : public QWidget {
  Q_OBJECT

signals:
  void viewChanged();
  void coveredChanged();

public:
  using QWidget::QWidget;
  QMargins overlayInsets() const { return {}; }
  std::vector<QRect> coveredRects() const { return {}; }

protected:
  void resizeEvent(QResizeEvent* event) override;
};

} // namespace mitcad
