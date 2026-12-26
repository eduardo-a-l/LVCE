#pragma once
#include <functional>
#include <utility>
#include <vector>

#include <QPlainTextEdit>

class QCompleter;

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

  // Marks the statements starting at these places (1-based line, column in code points), up to
  // their ';'. Used to show what is being sung.
  void set_sounding(std::vector<std::pair<int, int>> places);

  // An error or warning at a place in the text (1-based line, column in code points).
  struct Problem {
    int line = 0;
    int column = 0;
    bool error = true;
    QString text;
  };
  // Underlines them, with the message on hover. Replaces the previous set; marks follow edits.
  void set_problems(const std::vector<Problem>& problems);

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;  // Ctrl+wheel zooms
  bool viewportEvent(QEvent* event) override;    // problem tooltips
  void keyPressEvent(QKeyEvent* event) override;  // completion

 private:
  class Margin;
  struct Mark {
    QTextCursor range;
    bool error;
    QString text;
  };
  [[nodiscard]] QTextCursor statement_at(int line, int column) const;
  void suggest(bool asked);  // shows, updates or hides the completion list
  void accept_completion(const QString& word);
  [[nodiscard]] int margin_width() const;
  void paint_margin(QPaintEvent* event);
  void mark_current_line();

  QWidget* margin_ = nullptr;
  std::vector<std::pair<int, int>> sounding_;
  std::vector<Mark> problems_;
  QCompleter* completer_ = nullptr;
  QString prefix_;  // the typed part that accepting a completion replaces
};

}  // namespace lvce::gui
