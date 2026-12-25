#pragma once
#include <QPlainTextEdit>

namespace lvce::gui {

// A plain text editor with a line-number margin and the current line marked.
class Editor : public QPlainTextEdit {
 public:
  explicit Editor(QWidget* parent = nullptr);

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  class Margin;
  [[nodiscard]] int margin_width() const;
  void paint_margin(QPaintEvent* event);
  void mark_current_line();

  QWidget* margin_ = nullptr;
};

}  // namespace lvce::gui
