#pragma once

#include <QScrollBar>

class QTimer;
class QVariantAnimation;

// Auto-hiding editor scrollbar: paints only the handle (no track, no arrows),
// fully transparent when idle, fading in on scroll or hover and back out
// after ~1s of inactivity. Qt reserves the slim 10px lane in the scroll-area
// frame; the handle rests at 6px wide and expands to fill the lane on hover.
// Colors come from the palette (no hardcoded colors).
//
// Lives on the editor keystroke/paint hot path: paintEvent allocates nothing
// on the heap, and while idle (opacity 0) it returns immediately.
class OverlayScrollBar : public QScrollBar {
    Q_OBJECT

public:
    explicit OverlayScrollBar(Qt::Orientation orientation, QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void sliderChange(SliderChange change) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    void fadeTo(qreal target, int durationMs);
    void reveal();       // fade in and re-arm the idle timer
    void armHideTimer(); // fade out ~1s from now unless hovered/dragged

    qreal m_opacity = 0.0; // 0 = invisible, 1 = fully shown
    qreal m_hover = 0.0;   // 0 = resting 6px handle, 1 = full-lane 10px
    QVariantAnimation *m_fade;
    QVariantAnimation *m_hoverAnim;
    QTimer *m_hideTimer;
};
