#pragma once
// The application's colours, all in one place so the palette is easy to change.
#include <QApplication>
#include <QColor>

namespace lvce::gui::theme {

inline const QColor charcoal{0x14, 0x1a, 0x20};
inline const QColor slate{0x20, 0x2a, 0x32};
inline const QColor teal{0x35, 0xb9, 0xb0};
inline const QColor mint{0x8b, 0xd5, 0xce};
inline const QColor off_white{0xe2, 0xea, 0xf0};
// Supporting shades.
inline const QColor line{0x2d, 0x3a, 0x45};
inline const QColor muted{0x71, 0x84, 0x93};
inline const QColor sand{0xe8, 0xcb, 0x94};
inline const QColor lilac{0xc3, 0xa9, 0xe6};
inline const QColor coral{0xf0, 0x8a, 0x80};

void apply(QApplication& app);

}  // namespace lvce::gui::theme
