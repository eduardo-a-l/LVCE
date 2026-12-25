#pragma once
#include <functional>

#include <QPlainTextEdit>

namespace lvce::gui {

// A plain text editor with a line-number margin and the current line marked.
class Editor : public QPlainTextEdit {
 public:
  explicit Editor(QWidget* parent = nullptr);

  // Text size in points, limited to 7..40.
  void set_text_size(int points);
  [[nodiscard]] int text_size() const { return font().pointSize(); }
  void zoom(int steps) { set_text_size(text_size() + steps); }
  std::function<void()> on_text_size_changed;

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;  // Ctrl+wheel zooms

 private:
  class Margin;
  [[nodiscard]] int margin_width() const;
  void paint_margin(QPaintEvent* event);
  void mark_current_line();

  QWidget* margin_ = nullptr;
};

}  // namespace lvce::gui
