#pragma once
// Small widgets: the app mark, drawn icons, a state dot and a clickable frame.
#include <QFrame>
#include <QIcon>
#include <QWidget>

class LogoMark : public QWidget {
public:
    explicit LogoMark(QWidget* parent = nullptr) : QWidget(parent) { setFixedSize(30, 30); }

protected:
    void paintEvent(QPaintEvent*) override;
};

// Small drawn icons (no font glyphs: they differ between systems)
QIcon personIcon(const QColor& c);
QIcon searchIcon(const QColor& c);

// A dot (instrument state)
class Dot : public QWidget {
public:
    explicit Dot(QWidget* parent = nullptr) : QWidget(parent) { setFixedSize(10, 10); }
    void setColor(const QColor& c);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QColor m_c = Qt::gray;
};

// A frame that reports clicks
class ClickFrame : public QFrame {
    Q_OBJECT
public:
    using QFrame::QFrame;
signals:
    void clicked();

protected:
    void mouseReleaseEvent(QMouseEvent* e) override;
};

// A combo box that shortens a long current text with "…" instead of cutting it off; the full text is the tooltip
#include <QComboBox>
class ElideCombo : public QComboBox {
public:
    explicit ElideCombo(QWidget* parent = nullptr);
    void showPopup() override;   // the list as wide as its longest entry

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;   // hovering a cut entry shows it whole
};
