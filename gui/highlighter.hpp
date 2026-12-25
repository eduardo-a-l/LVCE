#pragma once
#include <QSyntaxHighlighter>

namespace lvce::gui {

// Colours LVCE source. Comments and strings are tracked here (block comments nest and span lines);
// the rest of each line is tokenized with the language's own lexer.
class Highlighter : public QSyntaxHighlighter {
 public:
  explicit Highlighter(QTextDocument* document);

 protected:
  void highlightBlock(const QString& text) override;
};

}  // namespace lvce::gui
