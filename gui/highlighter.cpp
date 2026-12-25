#include "highlighter.hpp"

#include <QRegularExpression>

#include <lvce/lang/lexer.hpp>

#include "theme.hpp"

namespace lvce::gui {

Highlighter::Highlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}

void Highlighter::highlightBlock(const QString& text) {
  const QColor& keyword = theme::teal;
  const QColor& number = theme::sand;
  const QColor& note = theme::mint;
  const QColor& string = theme::sand;
  const QColor& comment = theme::muted;
  const QColor& annotation = theme::lilac;

  // Comments and strings first; blank them out so the lexer only sees code.
  QString code = text;
  int depth = previousBlockState() > 0 ? previousBlockState() : 0;
  const auto hide = [&](qsizetype from, qsizetype to, const QColor& colour) {
    setFormat(static_cast<int>(from), static_cast<int>(to - from), colour);
    for (qsizetype k = from; k < to; ++k) code[k] = QChar(' ');
  };
  qsizetype i = 0;
  const qsizetype n = text.size();
  const auto at = [&](qsizetype k, char c) { return k < n && text[k] == QChar(c); };
  while (i < n) {
    if (depth > 0 || (at(i, '/') && at(i + 1, '*'))) {
      const qsizetype from = i;
      do {
        if (at(i, '/') && at(i + 1, '*')) { ++depth; i += 2; }
        else if (at(i, '*') && at(i + 1, '/')) { --depth; i += 2; }
        else ++i;
      } while (i < n && depth > 0);
      hide(from, i, comment);
    } else if (at(i, '/') && at(i + 1, '/')) {
      hide(i, n, comment);
      i = n;
    } else if (at(i, '"')) {
      const qsizetype from = i++;
      while (i < n && !at(i, '"')) i += at(i, '\\') && i + 1 < n ? 2 : 1;
      if (i < n) ++i;
      hide(from, i, string);
    } else {
      ++i;
    }
  }
  setCurrentBlockState(depth);

  const QByteArray bytes = code.toUtf8();
  const auto lexed = lang::lex(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
  for (const auto& t : lexed.tokens) {
    const QColor* colour = nullptr;
    if (lang::is_keyword(t.kind)) colour = &keyword;
    else if (t.kind == lang::TokenKind::IntLiteral || t.kind == lang::TokenKind::FloatLiteral) colour = &number;
    else if (t.kind == lang::TokenKind::NoteLiteral) colour = &note;
    if (!colour) continue;
    const auto start = QString::fromUtf8(bytes.constData(), static_cast<qsizetype>(t.span.offset)).size();
    const auto length = QString::fromUtf8(bytes.constData() + t.span.offset, static_cast<qsizetype>(t.span.length)).size();
    setFormat(static_cast<int>(start), static_cast<int>(length), *colour);
  }
  static const QRegularExpression at_name(QStringLiteral("@\\w+"));
  for (auto it = at_name.globalMatch(code); it.hasNext();) {
    const auto m = it.next();
    setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), annotation);
  }
}

}  // namespace lvce::gui
