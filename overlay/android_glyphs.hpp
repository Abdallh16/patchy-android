// Patchy Android: small vector icons drawn with QPainter (no font or asset dependency).
#pragma once
#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QTransform>
#include <cmath>

namespace patchy_android {

enum class Glyph { Brush, Options, Layers, Undo, Redo, Menu, Sparkle, Close, Gear, Send, Stop, Back, Eye };

inline QPixmap glyph_pixmap(Glyph glyph, const QColor& color, int size = 96) {
  QPixmap pm(size, size);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.scale(size / 96.0, size / 96.0);
  QPen pen(color, 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  p.setPen(pen);
  p.setBrush(Qt::NoBrush);
  switch (glyph) {
    case Glyph::Brush: {
      p.drawLine(QPointF(40, 56), QPointF(74, 22));
      p.setBrush(color);
      p.drawEllipse(QPointF(30, 66), 11, 11);
      break;
    }
    case Glyph::Options: {
      p.drawLine(QPointF(16, 28), QPointF(80, 28));
      p.drawLine(QPointF(16, 48), QPointF(80, 48));
      p.drawLine(QPointF(16, 68), QPointF(80, 68));
      p.setBrush(color);
      p.drawEllipse(QPointF(34, 28), 8, 8);
      p.drawEllipse(QPointF(62, 48), 8, 8);
      p.drawEllipse(QPointF(42, 68), 8, 8);
      break;
    }
    case Glyph::Layers: {
      QPolygonF top;
      top << QPointF(48, 14) << QPointF(84, 32) << QPointF(48, 50) << QPointF(12, 32);
      p.drawPolygon(top);
      QPainterPath a;
      a.moveTo(12, 50);
      a.lineTo(48, 68);
      a.lineTo(84, 50);
      p.drawPath(a);
      QPainterPath b;
      b.moveTo(12, 68);
      b.lineTo(48, 86);
      b.lineTo(84, 68);
      p.drawPath(b);
      break;
    }
    case Glyph::Undo:
    case Glyph::Redo: {
      if (glyph == Glyph::Redo) {
        p.translate(96, 0);
        p.scale(-1, 1);
      }
      QPainterPath path;
      path.moveTo(22, 40);
      path.lineTo(22, 22);
      path.moveTo(22, 40);
      path.lineTo(40, 40);
      p.drawPath(path);
      QPainterPath arc;
      arc.moveTo(24, 38);
      arc.cubicTo(36, 22, 70, 20, 78, 46);
      arc.cubicTo(84, 64, 70, 78, 52, 78);
      p.drawPath(arc);
      break;
    }
    case Glyph::Menu: {
      p.drawLine(QPointF(18, 26), QPointF(78, 26));
      p.drawLine(QPointF(18, 48), QPointF(78, 48));
      p.drawLine(QPointF(18, 70), QPointF(78, 70));
      break;
    }
    case Glyph::Sparkle: {
      p.setPen(Qt::NoPen);
      p.setBrush(color);
      QPolygonF big;
      big << QPointF(40, 10) << QPointF(48, 36) << QPointF(74, 44) << QPointF(48, 52) << QPointF(40, 78)
          << QPointF(32, 52) << QPointF(6, 44) << QPointF(32, 36);
      p.drawPolygon(big);
      QPolygonF small;
      small << QPointF(74, 52) << QPointF(78, 66) << QPointF(92, 70) << QPointF(78, 74) << QPointF(74, 88)
            << QPointF(70, 74) << QPointF(56, 70) << QPointF(70, 66);
      p.drawPolygon(small);
      break;
    }
    case Glyph::Close: {
      p.drawLine(QPointF(24, 24), QPointF(72, 72));
      p.drawLine(QPointF(72, 24), QPointF(24, 72));
      break;
    }
    case Glyph::Gear: {
      p.drawEllipse(QPointF(48, 48), 17, 17);
      for (int i = 0; i < 8; ++i) {
        const double a = i * M_PI / 4.0;
        p.drawLine(QPointF(48 + std::cos(a) * 25, 48 + std::sin(a) * 25),
                   QPointF(48 + std::cos(a) * 34, 48 + std::sin(a) * 34));
      }
      break;
    }
    case Glyph::Send: {
      p.drawLine(QPointF(48, 76), QPointF(48, 24));
      QPainterPath head;
      head.moveTo(26, 44);
      head.lineTo(48, 22);
      head.lineTo(70, 44);
      p.drawPath(head);
      break;
    }
    case Glyph::Stop: {
      p.setPen(Qt::NoPen);
      p.setBrush(color);
      p.drawRoundedRect(QRectF(26, 26, 44, 44), 8, 8);
      break;
    }
    case Glyph::Back: {
      QPainterPath path;
      path.moveTo(58, 20);
      path.lineTo(30, 48);
      path.lineTo(58, 76);
      p.drawPath(path);
      break;
    }
    case Glyph::Eye: {
      QPainterPath path;
      path.moveTo(10, 48);
      path.cubicTo(30, 20, 66, 20, 86, 48);
      path.cubicTo(66, 76, 30, 76, 10, 48);
      p.drawPath(path);
      p.setBrush(color);
      p.drawEllipse(QPointF(48, 48), 9, 9);
      break;
    }
  }
  return pm;
}

inline QIcon glyph_icon(Glyph glyph, const QColor& color = QColor(0xE8, 0xEA, 0xED), const QColor& disabled = QColor(0x6B, 0x70, 0x7A)) {
  QIcon icon;
  icon.addPixmap(glyph_pixmap(glyph, color), QIcon::Normal);
  icon.addPixmap(glyph_pixmap(glyph, disabled), QIcon::Disabled);
  return icon;
}

}  // namespace patchy_android
