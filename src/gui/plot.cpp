#include "gui/plot.h"
#include "qtcompat.h"

#include "gui/theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

XYPlot::XYPlot(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(300, 200);
}

void XYPlot::clear() {
    m_s.clear();
    m_fit = m_band = false;
    m_note.clear();
    update();
}

void XYPlot::setSeries(const QVector<Series>& s) {
    m_s = s;
    update();
}

void XYPlot::setLabels(const QString& x, const QString& y) {
    m_xl = x;
    m_yl = y;
    update();
}

void XYPlot::setFitLine(double slope, double intercept, double x0, double x1) {
    m_fit = std::isfinite(slope) && std::isfinite(intercept);
    m_slope = slope;
    m_icept = intercept;
    m_fitX0 = x0;
    m_fitX1 = x1;
    update();
}

void XYPlot::setBand(double lo, double hi, bool editable) {
    m_band = true;
    m_lo = lo;
    m_hi = hi;
    m_bandEdit = editable;
    update();
}

QRectF XYPlot::area() const { return QRectF(70, 14, width() - 88, height() - 58); }

double XYPlot::tx(double x) const { return m_logX ? std::log10(std::max(x, 1e-12)) : x; }

void XYPlot::bounds(double* x0, double* x1, double* y0, double* y1) const {
    double a = INFINITY, b = -INFINITY, c = INFINITY, d = -INFINITY;
    for (const Series& s : m_s)
        for (const QPointF& p : s.pts) {
            if (!std::isfinite(p.x()) || !std::isfinite(p.y()) || (m_logX && p.x() <= 0)) continue;
            a = std::min(a, tx(p.x()));
            b = std::max(b, tx(p.x()));
            c = std::min(c, p.y());
            d = std::max(d, p.y());
        }
    if (m_fixX) a = tx(m_fx0), b = tx(m_fx1);
    if (!std::isfinite(a)) a = 0, b = 1, c = 0, d = 1;
    if (b - a < 1e-12) a -= 0.5, b += 0.5;
    if (m_yZero && c > 0) c = 0;
    if (d - c < 1e-12) d = c + 1;
    const double pad = (d - c) * 0.06;
    *x0 = a;
    *x1 = b;
    *y0 = c < 0 || !m_yZero ? c - pad : c;
    *y1 = d + pad;
    if (!m_fixX && !m_logX) {
        const double xp = (b - a) * 0.03;
        *x0 = a - xp;
        *x1 = b + xp;
    }
}

double XYPlot::px(double x) const {
    const QRectF r = area();
    return r.left() + (tx(x) - m_x0) / (m_x1 - m_x0) * r.width();
}

double XYPlot::py(double y) const {
    const QRectF r = area();
    return r.bottom() - (y - m_y0) / (m_y1 - m_y0) * r.height();
}

double XYPlot::fromPx(double p) const {
    const QRectF r = area();
    const double t = m_x0 + (p - r.left()) / r.width() * (m_x1 - m_x0);
    return m_logX ? std::pow(10.0, t) : t;
}

static QVector<double> ticks(double a, double b, int want) {
    const double span = b - a;
    const double raw = span / want;
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double step = mag;
    for (double m : {1.0, 2.0, 2.5, 5.0, 10.0})
        if (m * mag >= raw) {
            step = m * mag;
            break;
        }
    QVector<double> t;
    for (double v = std::ceil(a / step) * step; v <= b + step * 1e-9; v += step) t << (std::abs(v) < step * 1e-9 ? 0 : v);
    return t;
}

static QString fmt(double v) {
    const double a = std::abs(v);
    if (a == 0) return "0";
    if (a >= 1e4 || a < 1e-3) return QString::number(v, 'e', 1);
    return QString::number(v, 'g', 4);
}

void XYPlot::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), th.panel);
    bool any = false;
    for (const Series& s : m_s) any |= !s.pts.isEmpty();
    bounds(&m_x0, &m_x1, &m_y0, &m_y1);
    const QRectF r = area();
    p.setFont(Theme::mono(12));
    // grid and ticks
    p.setPen(QPen(th.border, 1));
    for (double v : ticks(m_y0, m_y1, 5)) {
        const double y = py(v);
        p.setPen(QPen(th.border, 1));
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        p.setPen(th.muted);
        p.drawText(QRectF(0, y - 9, r.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter, fmt(v));
    }
    if (m_logX) {
        for (int e = int(std::floor(m_x0)); e <= int(std::ceil(m_x1)); ++e)
            for (int m = 1; m < 10; ++m) {
                const double v = m * std::pow(10.0, e);
                if (std::log10(v) < m_x0 - 1e-9 || std::log10(v) > m_x1 + 1e-9) continue;
                const double x = px(v);
                p.setPen(QPen(m == 1 ? th.border2 : th.border, 1));
                p.drawLine(QPointF(x, r.bottom()), QPointF(x, m == 1 ? r.top() : r.bottom() - 6));
                if (m == 1 || m == 2 || m == 5) {
                    p.setPen(th.muted);
                    p.drawText(QRectF(x - 40, r.bottom() + 4, 80, 18), Qt::AlignHCenter | Qt::AlignTop, fmt(v));
                }
            }
    } else {
        for (double v : ticks(m_x0, m_x1, 8)) {
            const double x = px(v);
            p.setPen(QPen(th.border, 1));
            p.drawLine(QPointF(x, r.bottom()), QPointF(x, r.bottom() - 6));
            p.setPen(th.muted);
            p.drawText(QRectF(x - 40, r.bottom() + 4, 80, 18), Qt::AlignHCenter | Qt::AlignTop, fmt(v));
        }
    }
    p.setPen(QPen(th.border2, 1));
    p.drawLine(r.bottomLeft(), r.bottomRight());
    p.setFont(Theme::ui(13));
    p.setPen(th.muted);
    p.drawText(QRectF(r.left(), r.bottom() + 22, r.width(), 20), Qt::AlignHCenter, m_xl);
    p.save();
    p.translate(14, r.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-r.height() / 2, -10, r.height(), 20), Qt::AlignCenter, m_yl);
    p.restore();
    if (!any) {
        p.setPen(th.muted);
        p.setFont(Theme::ui(15));
        // several lines (steps) as a left-aligned block in the middle; one line centred
        QRectF br = p.fontMetrics().boundingRect(r.toRect(), Qt::AlignLeft | Qt::TextWordWrap, m_placeholder);
        br.moveCenter(r.center());
        p.drawText(br, (m_placeholder.contains('\n') ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::TextWordWrap, m_placeholder);
        return;
    }
    p.setClipRect(r.adjusted(-6, -6, 6, 6));
    if (m_band) {
        QColor b = th.accent;
        b.setAlphaF(0.08);
        const double a = std::clamp(px(m_lo), r.left(), r.right()), c = std::clamp(px(m_hi), r.left(), r.right());
        p.fillRect(QRectF(QPointF(a, r.top()), QPointF(c, r.bottom())), b);
        p.setPen(QPen(th.accent, m_bandEdit ? 2 : 1));
        p.drawLine(QPointF(a, r.top()), QPointF(a, r.bottom()));
        p.drawLine(QPointF(c, r.top()), QPointF(c, r.bottom()));
    }
    if (m_fit) {
        p.setPen(QPen(th.blue, 2));
        p.drawLine(QPointF(px(m_fitX0), py(m_slope * m_fitX0 + m_icept)), QPointF(px(m_fitX1), py(m_slope * m_fitX1 + m_icept)));
    }
    for (const Series& s : m_s) {
        QPen pen(s.color, 2.2);
        if (s.dashed) pen.setStyle(Qt::DashLine);
        if (s.line && s.pts.size() > 1) {
            QPainterPath path;
            bool started = false;
            for (const QPointF& q : s.pts) {
                if (!std::isfinite(q.y()) || (m_logX && q.x() <= 0)) continue;
                const QPointF z(px(q.x()), py(q.y()));
                if (!started) path.moveTo(z), started = true;
                else path.lineTo(z);
            }
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
        if (s.markers) {
            for (int i = 0; i < s.pts.size(); ++i) {
                const QPointF q = s.pts[i];
                if (!std::isfinite(q.y()) || (m_logX && q.x() <= 0)) continue;
                const bool faded = i < s.faded.size() && s.faded[i];
                QColor c = faded ? th.faint : s.color;
                p.setPen(QPen(c, 1.5));
                p.setBrush(faded ? QBrush(Qt::NoBrush) : QBrush(c));
                p.drawEllipse(QPointF(px(q.x()), py(q.y())), 3.6, 3.6);
            }
        }
    }
    p.setClipping(false);
    // legend
    int lx = int(r.left()) + 12;
    p.setFont(Theme::ui(13));
    for (const Series& s : m_s) {
        if (s.label.isEmpty()) continue;
        p.setPen(QPen(s.color, 2.2, s.dashed ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(lx, int(r.top()) + 12, lx + 18, int(r.top()) + 12);
        p.setPen(th.muted);
        const int w = qtcompat::textWidth(p.fontMetrics(), s.label);
        p.drawText(lx + 24, int(r.top()) + 17, s.label);
        lx += w + 48;
    }
    // readout: the nearest point under the mouse
    QString read;
    if (r.contains(m_mouse)) {
        double best = 400;
        for (const Series& s : m_s)
            for (const QPointF& q : s.pts) {
                if (!std::isfinite(q.y())) continue;
                const double d = std::hypot(px(q.x()) - m_mouse.x(), py(q.y()) - m_mouse.y());
                if (d < best) {
                    best = d;
                    read = QStringLiteral("%1, %2").arg(fmt(q.x()), fmt(q.y()));
                }
            }
    }
    p.setFont(Theme::mono(12));
    p.setPen(th.muted);
    if (!read.isEmpty()) p.drawText(QRectF(r.right() - 300, r.top() + 2, 296, 18), Qt::AlignRight, read);
    if (!m_note.isEmpty()) {
        p.setPen(th.accentHover);
        const QRectF at(r.right() - 500, r.bottom() - 24, 492, 18);
        p.fillRect(p.boundingRect(at, Qt::AlignRight, m_note).adjusted(-4, 0, 4, 0), th.panel);   // no range edge through the text
        p.drawText(at, Qt::AlignRight, m_note);   // bottom right: clear of an isotherm
    }
}

void XYPlot::mousePressEvent(QMouseEvent* e) {
    if (!m_band || !m_bandEdit || e->button() != Qt::LeftButton) return;
    const double x = qtcompat::mousePos(e).x();
    if (std::abs(x - px(m_lo)) < 8) m_drag = 1;
    else if (std::abs(x - px(m_hi)) < 8) m_drag = 2;
}

void XYPlot::mouseMoveEvent(QMouseEvent* e) {
    m_mouse = qtcompat::mousePos(e);
    if (m_drag) {
        const double v = fromPx(std::clamp(qtcompat::mousePos(e).x(), area().left(), area().right()));
        if (m_drag == 1) m_lo = std::min(v, m_hi);
        else m_hi = std::max(v, m_lo);
    } else if (m_band && m_bandEdit) {
        const double x = qtcompat::mousePos(e).x();
        setCursor(std::abs(x - px(m_lo)) < 8 || std::abs(x - px(m_hi)) < 8 ? Qt::SizeHorCursor : Qt::ArrowCursor);
    }
    update();
}

void XYPlot::mouseReleaseEvent(QMouseEvent* e) {
    if (m_drag) {
        m_drag = 0;
        emit rangeEdited(m_lo, m_hi);
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    double x0, x1, y0, y1;
    bounds(&x0, &x1, &y0, &y1);
    int bs = -1, bi = -1;
    double best = 8.0 * 8.0;
    for (int si = 0; si < m_s.size(); ++si) {
        if (!m_s[si].markers) continue;
        for (int i = 0; i < m_s[si].pts.size(); ++i) {
            const QPointF q = m_s[si].pts[i];
            if (!std::isfinite(q.y()) || (m_logX && q.x() <= 0)) continue;
            const QPointF d = QPointF(px(q.x()), py(q.y())) - qtcompat::mousePos(e);
            const double dd = d.x() * d.x() + d.y() * d.y();
            if (dd < best) best = dd, bs = si, bi = i;
        }
    }
    if (bs >= 0) emit pointClicked(bs, bi);
}

void XYPlot::leaveEvent(QEvent*) {
    m_mouse = QPointF(-1, -1);
    update();
}
