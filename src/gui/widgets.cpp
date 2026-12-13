#include "gui/widgets.h"
#include "qtcompat.h"
#include <QAbstractItemView>
#include <QHelpEvent>
#include <QToolTip>

#include "gui/theme.h"

#include <QMouseEvent>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QPainter>
#include <QPolygonF>
#include <QPixmap>
#include <QPainterPath>
#include <QWidget>
#include <cmath>
#include <functional>

void LogoMark::paintEvent(QPaintEvent*) {
    // the program icon (an isotherm with its hysteresis loop), the small-size drawing with heavier lines
    static const QPixmap pm(":/icon-small.png");
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawPixmap(rect(), pm);
}

static QIcon drawn(const QColor& c, const std::function<void(QPainter&)>& draw) {
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 5.5, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    draw(p);
    p.end();
    return QIcon(pm);
}

QIcon personIcon(const QColor& c) {
    return drawn(c, [c](QPainter& p) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QRectF(21, 8, 22, 22));
        QPainterPath body;
        body.moveTo(10, 58);
        body.cubicTo(10, 38, 54, 38, 54, 58);
        body.closeSubpath();
        p.drawPath(body);
    });
}

QIcon searchIcon(const QColor& c) {
    return drawn(c, [](QPainter& p) {
        p.drawEllipse(QRectF(10, 10, 32, 32));
        p.drawLine(QPointF(38, 38), QPointF(54, 54));
    });
}

void Dot::setColor(const QColor& c) {
    m_c = c;
    update();
}

void Dot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(m_c);
    p.drawEllipse(QRectF(0.5, 0.5, 9, 9));
}

void ClickFrame::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && rect().contains(qtcompat::mousePos(e).toPoint())) emit clicked();
    QFrame::mouseReleaseEvent(e);
}


ElideCombo::ElideCombo(QWidget* parent) : QComboBox(parent) {
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(8);
}

void ElideCombo::showPopup() {
    int w = width();
    for (int i = 0; i < count(); ++i) w = std::max(w, qtcompat::textWidth(fontMetrics(), itemText(i)) + 40);
    view()->setMinimumWidth(w);
    QComboBox::showPopup();
}

bool ElideCombo::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        QStyleOptionComboBox o;
        initStyleOption(&o);
        const QRect r = style()->subControlRect(QStyle::CC_ComboBox, &o, QStyle::SC_ComboBoxEditField, this);
        if (qtcompat::textWidth(fontMetrics(), currentText()) > r.width()) {
            const QString tip = toolTip().isEmpty() ? currentText() : currentText() + "\n\n" + toolTip();
            QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), tip, this);
            return true;
        }
    }
    return QComboBox::event(e);
}

void ElideCombo::paintEvent(QPaintEvent*) {
    QStylePainter p(this);
    QStyleOptionComboBox o;
    initStyleOption(&o);
    p.drawComplexControl(QStyle::CC_ComboBox, o);
    const QRect r = style()->subControlRect(QStyle::CC_ComboBox, &o, QStyle::SC_ComboBoxEditField, this);
    o.currentText = fontMetrics().elidedText(o.currentText, Qt::ElideRight, r.width());
    p.drawControl(QStyle::CE_ComboBoxLabel, o);
}
