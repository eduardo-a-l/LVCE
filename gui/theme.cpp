#include "theme.hpp"

#include <QPalette>
#include <QStyleFactory>

namespace lvce::gui::theme {

void apply(QApplication& app) {
  app.setStyle(QStyleFactory::create("Fusion"));
  QPalette p;
  p.setColor(QPalette::Window, slate);
  p.setColor(QPalette::WindowText, off_white);
  p.setColor(QPalette::Base, charcoal);
  p.setColor(QPalette::AlternateBase, slate);
  p.setColor(QPalette::Text, off_white);
  p.setColor(QPalette::Button, slate);
  p.setColor(QPalette::ButtonText, off_white);
  p.setColor(QPalette::ToolTipBase, slate);
  p.setColor(QPalette::ToolTipText, off_white);
  p.setColor(QPalette::PlaceholderText, muted);
  p.setColor(QPalette::Highlight, teal);
  p.setColor(QPalette::HighlightedText, charcoal);
  p.setColor(QPalette::Link, mint);
  p.setColor(QPalette::Disabled, QPalette::Text, muted);
  p.setColor(QPalette::Disabled, QPalette::ButtonText, muted);
  p.setColor(QPalette::Disabled, QPalette::WindowText, muted);
  app.setPalette(p);

  QString css = QStringLiteral(
      "QToolBar { background: @slate; border: 0; border-bottom: 1px solid @line; padding: 6px; spacing: 6px; }"
      "QToolButton { color: @text; padding: 5px 14px; border: 1px solid @line; border-radius: 6px; }"
      "QToolButton:hover { border-color: @teal; color: @mint; }"
      "QToolButton:pressed, QToolButton:checked { background: @teal; border-color: @teal; color: @charcoal; }"
      "QMenuBar { background: @slate; } QMenuBar::item:selected { background: @line; }"
      "QMenu { background: @slate; border: 1px solid @line; }"
      "QMenu::item:selected { background: @teal; color: @charcoal; }"
      "QPlainTextEdit, QListWidget { background: @charcoal; border: 0; }"
      "QListWidget { padding: 4px; } QListWidget::item { padding: 3px 6px; }"
      "QSplitter::handle { background: @line; }"
      "QStatusBar { background: @slate; border-top: 1px solid @line; }");
  const std::pair<const char*, QColor> names[] = {{"@slate", slate}, {"@line", line}, {"@text", off_white},
                                                  {"@teal", teal},   {"@mint", mint}, {"@charcoal", charcoal}};
  for (const auto& [name, colour] : names) css.replace(QLatin1String(name), colour.name());
  app.setStyleSheet(css);
}

}  // namespace lvce::gui::theme
