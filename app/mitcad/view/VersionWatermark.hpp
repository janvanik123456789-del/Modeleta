// SPDX-License-Identifier: MIT
#pragma once

// CADCAT has no version watermark; the drawing environment only asks whether a child of the view is one.

#include <QWidget>

namespace mitcad {

class VersionWatermark : public QWidget {
  Q_OBJECT

public:
  using QWidget::QWidget;
  void setArea(QWidget*) {}
  void requestPlace() {}
};

} // namespace mitcad
