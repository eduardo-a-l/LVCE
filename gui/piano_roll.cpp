#include "piano_roll.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include <QContextMenuEvent>
#include <QMouseEvent>

#include <lvce/core/time.hpp>
#include <QPainter>
#include <QWheelEvent>

#include "theme.hpp"

namespace lvce::gui {
namespace {
constexpr double kKeys = 44;  // width of the note-name column

bool black_key(int midi) {
  const int pc = midi % 12;
  return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}
}  // namespace

PianoRoll::PianoRoll(QWidget* parent) : QWidget(parent) {
  setMinimumHeight(120);
  setMouseTracking(true);
}

void PianoRoll::set_outline(app::Outline outline) {
  drag_.reset();  // the note being dragged may be gone
  outline_ = std::move(outline);
  fit_rows();
  clamp_scroll();
  update();
}

void PianoRoll::show_track(const std::string& name) {
  shown_ = name;
  fit_rows();
  update();
}

QColor PianoRoll::track_colour(std::size_t track) {
  const QColor colours[] = {theme::teal, theme::lilac, theme::sand};
  return colours[track % 3];
}

bool PianoRoll::visible(const app::OutlineNote& n) const {
  if (std::find(outline_.tracks.begin(), outline_.tracks.end(), shown_) == outline_.tracks.end()) return true;
  return n.track < outline_.tracks.size() && outline_.tracks[n.track] == shown_;
}

void PianoRoll::fit_rows() {
  int low = 127, high = 0;
  for (const auto& n : outline_.notes) {
    if (!visible(n)) continue;
    low = std::min(low, n.midi);
    high = std::max(high, n.midi);
  }
  if (high < low) low = high = 67;
  // Some room around the notes, and at least an octave and a half.
  const int spare = std::max(4, 19 - (high - low + 1));
  low_ = std::max(0, low - spare / 2);
  high_ = std::min(127, high + (spare + 1) / 2);
}

void PianoRoll::set_position(double seconds, bool playing) {
  if (seconds == position_s_ && playing == playing_) return;
  position_s_ = seconds;
  playing_ = playing;
  if (playing_) {
    const double visible = std::max(0.1, (width() - kKeys) / pixels_per_second_);
    if (position_s_ < scroll_s_ || position_s_ > scroll_s_ + visible * 0.9) scroll_s_ = position_s_ - visible * 0.1;
    clamp_scroll();
  }
  update();
}

void PianoRoll::clamp_scroll() {
  const double end = outline_.grid.empty() ? 0.0 : outline_.grid.back().time_s;
  scroll_s_ = std::clamp(scroll_s_, 0.0, std::max(0.0, end - 1.0));
}

double PianoRoll::x_of(double seconds) const { return kKeys + (seconds - scroll_s_) * pixels_per_second_; }

QRectF PianoRoll::rect_of(const app::OutlineNote& n) const {
  const double row = static_cast<double>(height()) / (high_ - low_ + 1);
  return {x_of(n.start_s), (high_ - n.midi) * row + 1, std::max(3.0, (n.end_s - n.start_s) * pixels_per_second_ - 1), std::max(2.0, row - 2)};
}

void PianoRoll::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.fillRect(rect(), theme::charcoal);
  const double row = static_cast<double>(height()) / (high_ - low_ + 1);
  for (int m = low_; m <= high_; ++m) {
    const QRectF band(0, (high_ - m) * row, width(), row);
    if (black_key(m)) p.fillRect(band, theme::slate.darker(118));
    if (m % 12 == 0) p.fillRect(QRectF(0, band.bottom() - 1, width(), 1), theme::line);
  }
  for (const auto& g : outline_.grid) {
    const double x = x_of(g.time_s);
    if (x >= kKeys && x <= width()) p.fillRect(QRectF(x, 0, 1, height()), g.bar ? theme::muted : theme::line);
  }

  QFont font = p.font();
  font.setPixelSize(std::clamp(static_cast<int>(row) - 3, 8, 13));
  p.setFont(font);
  p.setRenderHint(QPainter::Antialiasing);
  p.setClipRect(QRectF(kKeys, 0, width() - kKeys, height()));
  for (const auto& n : outline_.notes) {
    const QRectF r = rect_of(n);
    if (!visible(n) || r.right() < kKeys || r.left() > width()) continue;
    const bool sounding = playing_ && position_s_ >= n.start_s && position_s_ < n.end_s;
    p.setPen(Qt::NoPen);
    p.setBrush(sounding ? theme::off_white : track_colour(n.track));
    p.drawRoundedRect(r, 3, 3);
  }
  QColor curve = theme::off_white;
  curve.setAlpha(190);
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(curve, 1.3));
  for (const auto& n : outline_.notes) {
    if (!visible(n) || n.pitch.size() < 2 || x_of(n.end_s) < kKeys || x_of(n.start_s) > width()) continue;
    QPolygonF points;
    points.reserve(static_cast<qsizetype>(n.pitch.size()));
    const double step = (n.end_s - n.start_s) / static_cast<double>(n.pitch.size() - 1);
    for (std::size_t i = 0; i < n.pitch.size(); ++i) {
      points << QPointF(x_of(n.start_s + step * static_cast<double>(i)), (high_ - static_cast<double>(n.pitch[i]) + 0.5) * row);
    }
    p.drawPolyline(points);
  }
  // Lyrics go over the curve so that it does not strike them out, each on a patch of its note.
  for (const auto& n : outline_.notes) {
    const QRectF r = rect_of(n);
    if (!visible(n) || n.lyric.empty() || r.right() < kKeys || r.left() > width()) continue;
    const bool sounding = playing_ && position_s_ >= n.start_s && position_s_ < n.end_s;
    const QString text = QString::fromStdString(n.lyric);
    const double wide = std::min(r.width(), static_cast<double>(p.fontMetrics().horizontalAdvance(text)) + 8);
    p.fillRect(QRectF(r.left() + 1, r.top() + 1, std::max(0.0, wide - 1), r.height() - 2),
               sounding ? theme::off_white : track_colour(n.track));
    p.setPen(theme::charcoal);
    p.drawText(r.adjusted(4, -3, 0, 3), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, text);
  }
  if (drag_) {  // where the note would go
    app::OutlineNote ghost = drag_->note;
    ghost.midi = drag_->midi;
    if (ghost.ticks > 0) {
      ghost.end_s = ghost.start_s + (ghost.end_s - ghost.start_s) * static_cast<double>(drag_->ticks) / static_cast<double>(ghost.ticks);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(theme::off_white, 1.5, Qt::DashLine));
    p.drawRoundedRect(rect_of(ghost), 3, 3);
  }
  const double head = x_of(position_s_);
  if (head >= kKeys) p.fillRect(QRectF(head, 0, 2, height()), theme::mint);

  p.setClipping(false);
  p.fillRect(QRectF(0, 0, kKeys, height()), theme::slate);
  p.setPen(theme::muted);
  for (int m = low_; m <= high_; ++m) {
    if (m % 12 != 0 && row < 13) continue;  // only the Cs when rows are small
    if (black_key(m)) continue;
    static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    p.drawText(QRectF(6, (high_ - m) * row - 3, kKeys - 8, row + 6), Qt::AlignVCenter | Qt::AlignLeft,
               QString(names[m % 12]) + QString::number(m / 12 - 1));
  }
}

void PianoRoll::wheelEvent(QWheelEvent* event) {
  const double steps = (event->angleDelta().y() != 0 ? event->angleDelta().y() : event->angleDelta().x()) / 120.0;
  if (event->modifiers() & Qt::ControlModifier) {
    const double under = scroll_s_ + (event->position().x() - kKeys) / pixels_per_second_;
    pixels_per_second_ = std::clamp(pixels_per_second_ * std::pow(1.2, steps), 20.0, 1200.0);
    scroll_s_ = under - (event->position().x() - kKeys) / pixels_per_second_;
  } else {
    scroll_s_ -= steps * 80.0 / pixels_per_second_;
  }
  clamp_scroll();
  update();
  event->accept();
}

bool PianoRoll::on_end(const app::OutlineNote& n, QPointF at) const {
  const QRectF r = rect_of(n);
  return at.x() >= r.right() - std::min(7.0, r.width() / 3.0);
}

void PianoRoll::mousePressEvent(QMouseEvent* event) {
  for (const auto& n : outline_.notes) {
    if (visible(n) && n.line > 0 && rect_of(n).contains(event->position())) {
      if (event->button() == Qt::LeftButton) drag_ = Drag{n, event->position(), on_end(n, event->position()), n.midi, n.ticks};
      if (on_note_clicked) on_note_clicked(static_cast<int>(n.line), static_cast<int>(n.column));
      return;
    }
  }
  if (event->button() != Qt::LeftButton || event->position().x() < kKeys || !on_seek) return;
  const double time = scroll_s_ + (event->position().x() - kKeys) / pixels_per_second_;
  double beat = 0;
  for (const auto& g : outline_.grid) {
    if (g.time_s <= time) beat = g.time_s;
  }
  on_seek(beat);
}

const app::OutlineNote* PianoRoll::note_at(QPointF at) const {
  for (const auto& n : outline_.notes) {
    if (visible(n) && n.line > 0 && rect_of(n).contains(at)) return &n;
  }
  return nullptr;
}

void PianoRoll::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) return;
  drag_.reset();
  if (const auto* n = note_at(event->position()); n && on_note_double_clicked) {
    const app::OutlineNote note = *n;  // the outline may be replaced while it is handled
    on_note_double_clicked(note);
  }
}

void PianoRoll::contextMenuEvent(QContextMenuEvent* event) {
  const QPointF at = event->pos();
  if (const auto* n = note_at(at)) {
    const app::OutlineNote note = *n;
    if (on_note_menu) on_note_menu(note, event->globalPos());
    return;
  }
  if (at.x() < kKeys || !on_space_menu) return;
  const double time = scroll_s_ + (at.x() - kKeys) / pixels_per_second_;
  const double row = static_cast<double>(height()) / (high_ - low_ + 1);
  const int midi = std::clamp(high_ - static_cast<int>(at.y() / row), 0, 127);
  // Of the tracks silent at that time, the one whose note before it is nearest in pitch.
  const app::OutlineNote* before = nullptr;
  std::vector<const app::OutlineNote*> last(outline_.tracks.size(), nullptr);
  std::vector<bool> busy(outline_.tracks.size(), false);
  for (const auto& n : outline_.notes) {
    if (!visible(n) || n.track >= last.size()) continue;
    if (n.start_s <= time && time < n.end_s) busy[n.track] = true;
    if (n.end_s <= time && (!last[n.track] || n.end_s >= last[n.track]->end_s)) last[n.track] = &n;
  }
  for (std::size_t t = 0; t < last.size(); ++t) {
    if (busy[t] || !last[t] || last[t]->line == 0 || last[t]->end_s <= last[t]->start_s) continue;
    if (!before || std::abs(last[t]->midi - midi) < std::abs(before->midi - midi)) before = last[t];
  }
  if (!before) return;
  const app::OutlineNote note = *before;
  const double ticks = (time - note.end_s) / (note.end_s - note.start_s) * static_cast<double>(note.ticks);
  const std::int64_t step = core::kTicksPerQuarter / 4;
  on_space_menu(note, static_cast<std::int64_t>(ticks / static_cast<double>(step)) * step, midi, event->globalPos());
}

void PianoRoll::mouseMoveEvent(QMouseEvent* event) {
  const QPointF at = event->position();
  if (!drag_) {
    bool end = false;
    for (const auto& n : outline_.notes) end = end || (visible(n) && n.line > 0 && rect_of(n).contains(at) && on_end(n, at));
    if (end) setCursor(Qt::SizeHorCursor);
    else unsetCursor();
    return;
  }
  const app::OutlineNote& n = drag_->note;
  const QPointF moved = at - drag_->from;
  drag_->midi = n.midi;
  drag_->ticks = n.ticks;
  if (drag_->length && std::abs(moved.x()) > 3 && n.end_s > n.start_s) {
    // In steps of a 16th; a length off that grid (a triplet) stays until it is dragged.
    const double seconds = n.end_s - n.start_s + moved.x() / pixels_per_second_;
    const double ticks = seconds / (n.end_s - n.start_s) * static_cast<double>(n.ticks);
    const std::int64_t step = core::kTicksPerQuarter / 4;
    drag_->ticks = std::max<std::int64_t>(1, std::llround(ticks / static_cast<double>(step))) * step;
  } else if (!drag_->length && std::abs(moved.y()) > 3) {
    const double row = static_cast<double>(height()) / (high_ - low_ + 1);
    drag_->midi = std::clamp(n.midi - static_cast<int>(std::lround(moved.y() / row)), 0, 127);
  }
  update();
}

void PianoRoll::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !drag_) return;
  const Drag done = *drag_;
  drag_.reset();
  update();
  if ((done.midi != done.note.midi || done.ticks != done.note.ticks) && on_note_dragged) {
    on_note_dragged(done.note, done.midi, done.ticks);
  }
}

}  // namespace lvce::gui
