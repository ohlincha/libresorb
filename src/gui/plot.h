#pragma once
// An x–y plot (QPainter) for isotherms, transforms and distributions: series of points and lines, an optional fitted
// line, an optional range band whose edges can be dragged (BET and t-plot ranges), log x axis, and a readout of the
// point under the mouse.
#include <QColor>
#include <QPointF>
#include <QVector>
#include <QWidget>

class XYPlot : public QWidget {
    Q_OBJECT
public:
    struct Series {
        QVector<QPointF> pts;
        QColor color;
        bool line = true, markers = true, dashed = false;
        QString label;
        QVector<bool> faded;   // per point: drawn faint (outside the fit range)
    };
    explicit XYPlot(QWidget* parent = nullptr);
    void clear();
    void setSeries(const QVector<Series>& s);
    void setLabels(const QString& x, const QString& y);
    void setLogX(bool on) { m_logX = on; update(); }
    void setXLimits(double lo, double hi) { m_fixX = true, m_fx0 = lo, m_fx1 = hi; update(); }   // fixed x axis
    void clearXLimits() { m_fixX = false; update(); }
    void setYFromZero(bool on) { m_yZero = on; update(); }
    void setFitLine(double slope, double intercept, double x0, double x1);   // drawn between x0 and x1
    void clearFitLine() { m_fit = false; update(); }
    // a shaded band from lo to hi on the x axis; editable: the edges can be dragged (rangeEdited on release)
    void setBand(double lo, double hi, bool editable);
    void clearBand() { m_band = false; update(); }
    void setPlaceholder(const QString& t) { m_placeholder = t; update(); }
    void setNote(const QString& t) { m_note = t; update(); }   // top right, under the readout
    QSize sizeHint() const override { return {800, 420}; }

signals:
    void rangeEdited(double lo, double hi);
    void pointClicked(int series, int index);   // a click on (within 8 px of) a marker

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF area() const;
    void bounds(double* x0, double* x1, double* y0, double* y1) const;
    double tx(double x) const;   // axis transform (log10 when log x)
    double px(double x) const;
    double py(double y) const;
    double fromPx(double p) const;
    QVector<Series> m_s;
    QString m_xl, m_yl, m_placeholder = "No data", m_note;
    bool m_logX = false, m_fixX = false, m_yZero = true;
    double m_fx0 = 0, m_fx1 = 1;
    bool m_fit = false;
    double m_slope = 0, m_icept = 0, m_fitX0 = 0, m_fitX1 = 0;
    bool m_band = false, m_bandEdit = false;
    double m_lo = 0, m_hi = 0;
    int m_drag = 0;   // 1 low edge, 2 high edge
    QPointF m_mouse{-1, -1};
    mutable double m_x0 = 0, m_x1 = 1, m_y0 = 0, m_y1 = 1;
};
