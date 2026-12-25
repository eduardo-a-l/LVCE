#include "editor.hpp"

#include <algorithm>

#include <QPaintEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>
#include <QWheelEvent>

#include "theme.hpp"

namespace lvce::gui {

class Editor::Margin : public QWidget {
 public:
  explicit Margin(Editor* editor) : QWidget(editor), editor_(editor) {}

 protected:
  void paintEvent(QPaintEvent* event) override { editor_->paint_margin(event); }

 private:
  Editor* editor_;
};

Editor::Editor(QWidget* parent) : QPlainTextEdit(parent), margin_(new Margin(this)) {
  connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { setViewportMargins(margin_width(), 0, 0, 0); });
  connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
    if (dy != 0) margin_->scroll(0, dy);
    else margin_->update(0, rect.y(), margin_->width(), rect.height());
  });
  connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { mark_current_line(); });
  mark_current_line();
}

void Editor::set_text_size(int points) {
  QFont f = font();
  f.setPointSize(std::clamp(points, 7, 40));
  setFont(f);
  setTabStopDistance(2 * QFontMetricsF(f).horizontalAdvance(QLatin1Char(' ')));
  setViewportMargins(margin_width(), 0, 0, 0);
  const QRect r = contentsRect();
  margin_->setGeometry(r.left(), r.top(), margin_width(), r.height());
  margin_->update();
  if (on_text_size_changed) on_text_size_changed();
}

void Editor::wheelEvent(QWheelEvent* event) {
  if (event->modifiers() & Qt::ControlModifier) {
    if (event->angleDelta().y() != 0) zoom(event->angleDelta().y() > 0 ? 1 : -1);
    event->accept();
    return;
  }
  QPlainTextEdit::wheelEvent(event);
}

int Editor::margin_width() const {
  int digits = 2;
  for (int n = blockCount(); n >= 100; n /= 10) ++digits;
  return 20 + digits * fontMetrics().horizontalAdvance(QLatin1Char('9'));
}

void Editor::resizeEvent(QResizeEvent* event) {
  QPlainTextEdit::resizeEvent(event);
  setViewportMargins(margin_width(), 0, 0, 0);
  const QRect r = contentsRect();
  margin_->setGeometry(r.left(), r.top(), margin_width(), r.height());
}

void Editor::paint_margin(QPaintEvent* event) {
  QPainter painter(margin_);
  painter.fillRect(event->rect(), theme::charcoal);
  painter.setFont(font());
  QTextBlock block = firstVisibleBlock();
  qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
  while (block.isValid() && top <= event->rect().bottom()) {
    const qreal height = blockBoundingRect(block).height();
    painter.setPen(block.blockNumber() == textCursor().blockNumber() ? theme::mint : theme::muted);
    // Share the text's baseline: lines with fallback fonts (Japanese) are taller.
    const QTextLayout* layout = block.layout();
    const qreal ascent = layout->lineCount() > 0 ? layout->lineAt(0).ascent() : painter.fontMetrics().ascent();
    const QString number = QString::number(block.blockNumber() + 1);
    painter.drawText(QPointF(margin_->width() - 10 - painter.fontMetrics().horizontalAdvance(number), top + ascent), number);
    top += height;
    block = block.next();
  }
}

void Editor::set_sounding(std::vector<std::pair<int, int>> places) {
  if (places == sounding_) return;
  sounding_ = std::move(places);
  mark_current_line();
}

void Editor::mark_current_line() {
  QList<QTextEdit::ExtraSelection> marks;
  QTextEdit::ExtraSelection here;
  here.format.setBackground(theme::slate);
  here.format.setProperty(QTextFormat::FullWidthSelection, true);
  here.cursor = textCursor();
  here.cursor.clearSelection();
  marks.append(here);
  for (const auto& [line, column] : sounding_) {
    const QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid()) continue;
    const QString text = block.text();
    qsizetype from = 0;
    for (int i = 1; i < column && from < text.size(); ++i) from += text[from].isHighSurrogate() ? 2 : 1;
    // Up to the ';' that ends the statement, ignoring any inside its lyric.
    qsizetype to = from;
    for (bool quoted = false; to < text.size(); ++to) {
      if (text[to] == QLatin1Char('"')) quoted = !quoted;
      else if (!quoted && text[to] == QLatin1Char(';')) break;
    }
    QTextEdit::ExtraSelection sung;
    QColor wash = theme::teal;
    wash.setAlpha(80);
    sung.format.setBackground(wash);
    sung.cursor = QTextCursor(block);
    sung.cursor.setPosition(block.position() + static_cast<int>(from));
    sung.cursor.setPosition(block.position() + static_cast<int>(std::min(to + 1, text.size())), QTextCursor::KeepAnchor);
    marks.append(sung);
  }
  setExtraSelections(marks);
  margin_->update();
}

}  // namespace lvce::gui
