#include "editor.hpp"

#include <lvce/app/completion.hpp>

#include <algorithm>

#include <QAbstractItemView>
#include <QCompleter>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QStringListModel>
#include <QPaintEvent>
#include <QPainter>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolTip>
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
  completer_ = new QCompleter(this);
  completer_->setModel(new QStringListModel(completer_));
  completer_->setWidget(this);
  completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);  // already filtered
  connect(completer_, qOverload<const QString&>(&QCompleter::activated), this,
          [this](const QString& word) { accept_completion(word); });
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

// From the place up to the ';' that ends the statement (ignoring any inside its lyric), or to the
// end of the line. A place past the end of a line selects its last character.
QTextCursor Editor::statement_at(int line, int column) const {
  const QTextBlock block = document()->findBlockByNumber(line - 1);
  if (!block.isValid() || block.text().isEmpty()) return {};
  const QString text = block.text();
  qsizetype from = 0;
  for (int i = 1; i < column && from < text.size(); ++i) from += text[from].isHighSurrogate() ? 2 : 1;
  from = std::min(from, text.size() - 1);
  qsizetype to = from;
  for (bool quoted = false; to < text.size(); ++to) {
    if (text[to] == QLatin1Char('"')) quoted = !quoted;
    else if (!quoted && text[to] == QLatin1Char(';')) break;
  }
  QTextCursor cursor(block);
  cursor.setPosition(block.position() + static_cast<int>(from));
  cursor.setPosition(block.position() + static_cast<int>(std::min(to + 1, text.size())), QTextCursor::KeepAnchor);
  return cursor;
}

void Editor::set_problems(const std::vector<Problem>& problems) {
  problems_.clear();
  for (const Problem& p : problems) {
    const QTextCursor range = statement_at(p.line, p.column);
    if (!range.isNull()) problems_.push_back({range, p.error, p.text});
  }
  mark_current_line();
}

bool Editor::viewportEvent(QEvent* event) {
  if (event->type() != QEvent::ToolTip) return QPlainTextEdit::viewportEvent(event);
  auto* help = static_cast<QHelpEvent*>(event);
  const int at = cursorForPosition(help->pos()).position();
  QStringList found;
  for (const Mark& p : problems_) {
    if (p.range.hasSelection() && at >= p.range.selectionStart() && at <= p.range.selectionEnd()) found << p.text;
  }
  found.removeDuplicates();
  if (found.isEmpty()) QToolTip::hideText();
  else QToolTip::showText(help->globalPos(), found.join(QLatin1Char('\n')), this);
  return true;
}

void Editor::suggest(bool asked) {
  const QString text = toPlainText();
  const QByteArray source = text.toUtf8();
  const auto cursor = static_cast<std::size_t>(text.left(textCursor().position()).toUtf8().size());
  const auto found = app::complete({source.constData(), static_cast<std::size_t>(source.size())}, cursor);
  prefix_ = QString::fromStdString(found.prefix);
  // Unasked, only after '@' or two characters, so that the list does not get in the way.
  if (textCursor().hasSelection() || found.words.empty() || (!asked && !found.annotation && prefix_.size() < 2)) {
    completer_->popup()->hide();
    return;
  }
  QStringList words;
  for (const auto& w : found.words) words << QString::fromStdString(w);
  static_cast<QStringListModel*>(completer_->model())->setStringList(words);
  QRect where = cursorRect();
  where.translate(viewportMargins().left(), 0);
  where.setWidth(std::max(180, completer_->popup()->sizeHintForColumn(0) + 32));
  completer_->complete(where);
  completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
}

void Editor::accept_completion(const QString& word) {
  QTextCursor c = textCursor();
  c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, static_cast<int>(prefix_.size()));
  c.insertText(word);
  setTextCursor(c);
}

void Editor::keyPressEvent(QKeyEvent* event) {
  const bool open = completer_->popup()->isVisible();
  if (open) {
    switch (event->key()) {
      case Qt::Key_Enter:
      case Qt::Key_Return:
      case Qt::Key_Escape: event->ignore(); return;  // the completer handles these
      case Qt::Key_Tab:
        accept_completion(completer_->popup()->currentIndex().data().toString());
        completer_->popup()->hide();
        return;
      default: break;
    }
  }
  if (event->key() == Qt::Key_Space && (event->modifiers() & Qt::ControlModifier)) {
    suggest(true);
    return;
  }
  QPlainTextEdit::keyPressEvent(event);
  const bool typed = !event->text().isEmpty() && event->text().front().isPrint();
  if (typed || (open && event->key() == Qt::Key_Backspace)) suggest(false);
  else if (open && !event->text().isEmpty()) completer_->popup()->hide();
  else if (open && event->key() != Qt::Key_Shift && event->key() != Qt::Key_Control) completer_->popup()->hide();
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
    QTextEdit::ExtraSelection sung;
    sung.cursor = statement_at(line, column);
    if (sung.cursor.isNull()) continue;
    QColor wash = theme::teal;
    wash.setAlpha(80);
    sung.format.setBackground(wash);
    marks.append(sung);
  }
  for (const Mark& p : problems_) {
    QTextEdit::ExtraSelection under;
    under.cursor = p.range;
    under.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    under.format.setUnderlineColor(p.error ? theme::coral : theme::sand);
    marks.append(under);
  }
  setExtraSelections(marks);
  margin_->update();
}

}  // namespace lvce::gui
