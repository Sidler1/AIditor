#include "OverlayScrollBar.h"

#include <QPainter>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVariantAnimation>

namespace {
constexpr int kLane = 10;          // reserved lane width (slim)
constexpr qreal kRestingWidth = 6; // handle width when not hovered
constexpr int kFadeInMs = 150;
constexpr int kFadeOutMs = 300;
constexpr int kIdleHideMs = 1000;
} // namespace

OverlayScrollBar::OverlayScrollBar(Qt::Orientation orientation, QWidget *parent)
    : QScrollBar(orientation, parent)
    , m_fade(new QVariantAnimation(this))
    , m_hoverAnim(new QVariantAnimation(this))
    , m_hideTimer(new QTimer(this))
{
    // The stylesheet keys hit-test geometry (lane width, no arrows, no handle
    // margins) off this name so the painted handle matches where QScrollBar
    // thinks it is.
    setObjectName(QStringLiteral("editorScrollBar"));

    m_fade->setDuration(kFadeInMs);
    connect(m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_opacity = value.toReal();
        update();
    });
    m_hoverAnim->setDuration(kFadeInMs);
    connect(m_hoverAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_hover = value.toReal();
        update();
    });

    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(kIdleHideMs);
    connect(m_hideTimer, &QTimer::timeout, this, [this] {
        if (!underMouse() && !isSliderDown())
            fadeTo(0.0, kFadeOutMs);
    });
    // A drag can end with the cursor already off the bar (no leaveEvent).
    connect(this, &QAbstractSlider::sliderReleased, this, &OverlayScrollBar::armHideTimer);
}

QSize OverlayScrollBar::sizeHint() const
{
    return orientation() == Qt::Vertical ? QSize(kLane, 100) : QSize(100, kLane);
}

void OverlayScrollBar::fadeTo(qreal target, int durationMs)
{
    if (qFuzzyCompare(m_opacity, target) && m_fade->state() != QAbstractAnimation::Running)
        return;
    // Already animating towards the same target (every scroll tick re-reveals
    // the handle): let the running fade finish instead of restarting it.
    if (m_fade->state() == QAbstractAnimation::Running &&
        qFuzzyCompare(m_fade->endValue().toReal(), target))
        return;
    m_fade->stop();
    m_fade->setDuration(durationMs);
    m_fade->setStartValue(m_opacity);
    m_fade->setEndValue(target);
    m_fade->start();
}

void OverlayScrollBar::reveal()
{
    fadeTo(1.0, kFadeInMs);
    armHideTimer();
}

void OverlayScrollBar::armHideTimer()
{
    m_hideTimer->start();
}

void OverlayScrollBar::sliderChange(SliderChange change)
{
    QScrollBar::sliderChange(change);
    // Scrolling (or the range growing while typing at the end of the file)
    // flashes the handle in; it fades back out after the idle delay.
    if (change == SliderValueChange && minimum() != maximum())
        reveal();
}

void OverlayScrollBar::enterEvent(QEnterEvent *event)
{
    QScrollBar::enterEvent(event);
    m_hideTimer->stop();
    fadeTo(1.0, kFadeInMs);
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hover);
    m_hoverAnim->setEndValue(1.0);
    m_hoverAnim->start();
}

void OverlayScrollBar::leaveEvent(QEvent *event)
{
    QScrollBar::leaveEvent(event);
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hover);
    m_hoverAnim->setEndValue(0.0);
    m_hoverAnim->start();
    if (!isSliderDown())
        armHideTimer();
}

void OverlayScrollBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (m_opacity <= 0.0 || minimum() == maximum())
        return; // idle or nothing to scroll: invisible (and nearly free)

    QStyleOptionSlider option;
    initStyleOption(&option);
    const QRect slider = style()->subControlRect(QStyle::CC_ScrollBar, &option,
                                                 QStyle::SC_ScrollBarSlider, this);
    if (!slider.isValid())
        return;

    // Resting: a 6px pill 2px off the outer edge; hovered: the full lane.
    const qreal width = kRestingWidth + (kLane - kRestingWidth) * m_hover;
    const qreal edge = 2.0 * (1.0 - m_hover);
    QRectF handle;
    if (orientation() == Qt::Vertical)
        handle = QRectF(rect().right() + 1 - edge - width, slider.y() + 2, width,
                        slider.height() - 4);
    else
        handle = QRectF(slider.x() + 2, rect().bottom() + 1 - edge - width,
                        slider.width() - 4, width);

    QColor color = palette().color(QPalette::PlaceholderText);
    color.setAlphaF(isSliderDown() ? 0.85 : 0.45 + 0.25 * m_hover);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(m_opacity);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    const qreal radius = width / 2.0;
    painter.drawRoundedRect(handle, radius, radius);
}
