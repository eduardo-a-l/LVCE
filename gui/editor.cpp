#include "editor.hpp"

#include <QPaintEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>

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

void Editor::mark_current_line() {
  QTextEdit::ExtraSelection here;
  here.format.setBackground(theme::slate);
  here.format.setProperty(QTextFormat::FullWidthSelection, true);
  here.cursor = textCursor();
  here.cursor.clearSelection();
  setExtraSelections({here});
  margin_->update();
}

}  // namespace lvce::gui
