#pragma once
#include <functional>
#include <optional>

#include <QWidget>

#include <lvce/app/outline.hpp>

namespace lvce::gui {

// The notes with a playback position. Wheel scrolls in time, Ctrl+wheel zooms, clicking a note
// reports where it is written; dragging it up or down, or its right end, asks for a change.
class PianoRoll : public QWidget {
 public:
  explicit PianoRoll(QWidget* parent = nullptr);

  void set_outline(app::Outline outline);
  void set_position(double seconds, bool playing);  // follows the position while playing
  // Shows one track's notes only; an empty name, or one the song does not have, shows all.
  void show_track(const std::string& name);
  [[nodiscard]] const std::string& shown_track() const { return shown_; }
  [[nodiscard]] const std::vector<std::string>& tracks() const { return outline_.tracks; }
  [[nodiscard]] static QColor track_colour(std::size_t track);
  std::function<void(int line, int column)> on_note_clicked;
  // A drag ended with a different pitch or length.
  std::function<void(const app::OutlineNote& note, int midi, std::int64_t ticks)> on_note_dragged;
  std::function<void(const app::OutlineNote& note)> on_note_double_clicked;
  std::function<void(const app::OutlineNote& note, QPoint global)> on_note_menu;
  // A right click on empty space after `before`, the last note of that track to end by then:
  // `gap` ticks (in 16ths) after it, at pitch `midi`.
  std::function<void(const app::OutlineNote& before, std::int64_t gap, int midi, QPoint global)> on_space_menu;
  std::function<void(double seconds)> on_seek;  // a click beside the notes: the beat at or before it

 protected:
  void paintEvent(QPaintEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;

 private:
  [[nodiscard]] QRectF rect_of(const app::OutlineNote& note) const;
  [[nodiscard]] double x_of(double seconds) const;
  void clamp_scroll();
  void fit_rows();  // the range of keys, from the shown notes
  [[nodiscard]] bool visible(const app::OutlineNote& note) const;

  struct Drag {
    app::OutlineNote note;
    QPointF from;
    bool length = false;  // dragging the right end; otherwise the pitch
    int midi = 60;
    std::int64_t ticks = 0;
  };
  [[nodiscard]] const app::OutlineNote* note_at(QPointF at) const;
  [[nodiscard]] bool on_end(const app::OutlineNote& note, QPointF at) const;

  std::optional<Drag> drag_;
  app::Outline outline_;
  std::string shown_;
  int low_ = 55;
  int high_ = 79;
  double pixels_per_second_ = 130;
  double scroll_s_ = 0;
  double position_s_ = 0;
  bool playing_ = false;
};

}  // namespace lvce::gui
