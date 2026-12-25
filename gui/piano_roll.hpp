#pragma once
#include <functional>

#include <QWidget>

#include <lvce/app/outline.hpp>

namespace lvce::gui {

// Read-only view of the notes with a playback position. Wheel scrolls in time, Ctrl+wheel zooms,
// clicking a note reports where it is written.
class PianoRoll : public QWidget {
 public:
  explicit PianoRoll(QWidget* parent = nullptr);

  void set_outline(app::Outline outline);
  void set_position(double seconds, bool playing);  // follows the position while playing
  std::function<void(int line, int column)> on_note_clicked;
  std::function<void(double seconds)> on_seek;  // a click beside the notes: the beat at or before it

 protected:
  void paintEvent(QPaintEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;

 private:
  [[nodiscard]] QRectF rect_of(const app::OutlineNote& note) const;
  [[nodiscard]] double x_of(double seconds) const;
  void clamp_scroll();

  app::Outline outline_;
  int low_ = 55;
  int high_ = 79;
  double pixels_per_second_ = 130;
  double scroll_s_ = 0;
  double position_s_ = 0;
  bool playing_ = false;
};

}  // namespace lvce::gui
