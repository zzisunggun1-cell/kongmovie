#include "smoothscroller.h"

#include <QEvent>
#include <QMouseEvent>
#include <QTouchEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
// Exponential decay rate for Chrome-like kinetic touchpad coasting (1/s).
constexpr double kCoastFriction = 4.2;
// Exponential easing rate for smooth discrete mouse-wheel scrolling (1/s).
constexpr double kWheelEaseRate = 15.0;
constexpr double kMinCoastVelocity = 90.0;
constexpr double kStopCoastVelocity = 18.0;
constexpr double kMaxCoastVelocity = 6000.0;
constexpr int kMaxSampleGapMs = 80;
constexpr int kMaxReleaseGapMs = 65;
} // namespace

SmoothScroller::SmoothScroller(QObject *parent) : QObject(parent) {
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(8);
    connect(&m_timer, &QTimer::timeout, this, &SmoothScroller::onTick);
}

SmoothScroller::~SmoothScroller() {
    if (m_window)
        m_window->removeEventFilter(this);
}

void SmoothScroller::setTarget(QQuickItem *item) {
    if (m_target == item)
        return;
    stop();
    if (m_target)
        disconnect(m_target, &QQuickItem::windowChanged, this, &SmoothScroller::attachToWindow);
    m_target = item;
    if (m_target) {
        connect(m_target, &QQuickItem::windowChanged, this, &SmoothScroller::attachToWindow);
        attachToWindow(m_target->window());
    } else {
        attachToWindow(nullptr);
    }
    emit targetChanged();
}

void SmoothScroller::setHitArea(QQuickItem *item) {
    if (m_hitArea == item)
        return;
    m_hitArea = item;
    emit hitAreaChanged();
}

void SmoothScroller::setEnabled(bool enabled) {
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (!m_enabled)
        stop();
    emit enabledChanged();
}

void SmoothScroller::setContentScale(qreal scale) {
    const qreal clamped = std::max<qreal>(0.1, scale);
    if (qFuzzyCompare(m_contentScale, clamped))
        return;
    m_contentScale = clamped;
    emit contentScaleChanged();
}

void SmoothScroller::setTouchpadGain(qreal gain) {
    const qreal clamped = std::clamp<qreal>(gain, 0.2, 5.0);
    if (qFuzzyCompare(m_touchpadGain, clamped))
        return;
    m_touchpadGain = clamped;
    emit touchpadGainChanged();
}

void SmoothScroller::setWheelStep(qreal step) {
    const qreal clamped = std::clamp<qreal>(step, 20.0, 400.0);
    if (qFuzzyCompare(m_wheelStep, clamped))
        return;
    m_wheelStep = clamped;
    emit wheelStepChanged();
}

void SmoothScroller::stop() {
    const bool wasActive = m_timer.isActive();
    m_timer.stop();
    m_coasting = false;
    m_velocityScreenPx = 0.0;
    m_wheelRemaining = 0.0;
    m_lastSampleValid = false;
    if (wasActive)
        emit activeChanged();
}

void SmoothScroller::attachToWindow(QQuickWindow *window) {
    if (m_window == window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (m_window)
        m_window->installEventFilter(this);
}

bool SmoothScroller::hitTestTarget(const QPointF &scenePos) const {
    if (!m_enabled || !m_target || !m_target->isVisible() || !m_target->isEnabled())
        return false;
    QQuickItem *area = m_hitArea ? m_hitArea.data() : m_target.data();
    if (!area || !area->isVisible() || !area->isEnabled())
        return false;
    const QRectF sceneRect = area->mapRectToScene(area->boundingRect());
    return sceneRect.contains(scenePos);
}

bool SmoothScroller::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_window || !m_target)
        return false;

    switch (event->type()) {
    case QEvent::Wheel: {
        auto *wheelEv = static_cast<QWheelEvent *>(event);
        if (wheelEv->modifiers() & Qt::ControlModifier)
            return false;
        if (!hitTestTarget(wheelEv->position()))
            return false;
        return handleWheel(wheelEv);
    }
    case QEvent::MouseButtonPress: {
        auto *mouseEv = static_cast<QMouseEvent *>(event);
        if (isActive() && hitTestTarget(mouseEv->position()))
            stop();
        return false;
    }
    case QEvent::TouchBegin: {
        if (isActive())
            stop();
        return false;
    }
    case QEvent::FocusOut:
    case QEvent::WindowDeactivate:
        if (isActive())
            stop();
        return false;
    default:
        return false;
    }
}

bool SmoothScroller::handleWheel(QWheelEvent *ev) {
    const QPoint pixelDelta = ev->pixelDelta();
    const QPoint angleDelta = ev->angleDelta();
    const Qt::ScrollPhase phase = ev->phase();
    const bool isTouchpad = !pixelDelta.isNull() || phase != Qt::NoScrollPhase;

    if (isTouchpad) {
        switch (phase) {
        case Qt::ScrollBegin:
            stop();
            m_receivedNativeMomentum = false;
            emit userScrolled();
            ev->accept();
            return true;

        case Qt::ScrollMomentum: {
            m_receivedNativeMomentum = true;
            if (m_coasting || std::abs(m_wheelRemaining) > 0.0)
                stop();
            const double screenDy = static_cast<double>(pixelDelta.y()) * m_touchpadGain;
            if (std::abs(screenDy) > 0.0) {
                emit userScrolled();
                applyScreenDelta(screenDy);
            }
            ev->accept();
            return true;
        }

        case Qt::ScrollEnd: {
            const bool canCoast = !m_receivedNativeMomentum
                                  && m_lastSampleValid
                                  && m_sampleTimer.elapsed() <= kMaxReleaseGapMs
                                  && std::abs(m_velocityScreenPx) >= kMinCoastVelocity;
            m_lastSampleValid = false;
            if (canCoast) {
                m_coasting = true;
                m_wheelRemaining = 0.0;
                m_frameTimer.restart();
                startTimer();
            } else {
                stop();
            }
            ev->accept();
            return true;
        }

        case Qt::ScrollUpdate:
        case Qt::NoScrollPhase:
        default: {
            if (m_coasting || std::abs(m_wheelRemaining) > 0.0) {
                m_timer.stop();
                m_coasting = false;
                m_wheelRemaining = 0.0;
                emit activeChanged();
            }
            const double screenDy = static_cast<double>(pixelDelta.y()) * m_touchpadGain;
            if (std::abs(screenDy) > 0.0) {
                emit userScrolled();
                applyScreenDelta(screenDy);

                const qint64 elapsedMs = m_lastSampleValid ? m_sampleTimer.elapsed() : -1;
                if (m_lastSampleValid && elapsedMs >= 1 && elapsedMs <= kMaxSampleGapMs) {
                    const double instVel = screenDy / (elapsedMs / 1000.0);
                    m_velocityScreenPx = 0.55 * m_velocityScreenPx + 0.45 * instVel;
                } else {
                    m_velocityScreenPx = screenDy / 0.016;
                }
                m_velocityScreenPx = std::clamp(m_velocityScreenPx, -kMaxCoastVelocity, kMaxCoastVelocity);
                m_sampleTimer.restart();
                m_lastSampleValid = true;
            }
            ev->accept();
            return true;
        }
        }
    }

    // Discrete mouse wheel: smooth Chrome-like eased step.
    if (angleDelta.y() == 0)
        return false;

    m_coasting = false;
    m_velocityScreenPx = 0.0;
    m_lastSampleValid = false;

    const double stepScreen = (static_cast<double>(angleDelta.y()) / 120.0) * m_wheelStep;
    if (m_wheelRemaining * stepScreen < 0.0)
        m_wheelRemaining = 0.0;
    m_wheelRemaining = std::clamp(m_wheelRemaining + stepScreen, -2400.0, 2400.0);

    emit userScrolled();
    m_frameTimer.restart();
    startTimer();
    ev->accept();
    return true;
}

bool SmoothScroller::applyScreenDelta(double screenDy) {
    if (!m_target || std::abs(screenDy) < 1e-6)
        return true;

    const double contentY = m_target->property("contentY").toDouble();
    const double originY = m_target->property("originY").toDouble();
    const double contentHeight = m_target->property("contentHeight").toDouble();
    const double viewHeight = m_target->height();
    const double minY = originY;
    const double maxY = std::max(originY, originY + contentHeight - viewHeight);

    if (maxY <= minY + 0.5)
        return false;

    const double localDy = screenDy / std::max<double>(0.1, m_contentScale);
    const double unclamped = contentY - localDy;
    const double clamped = std::clamp(unclamped, minY, maxY);
    if (std::abs(clamped - contentY) > 1e-4)
        m_target->setProperty("contentY", clamped);

    // Return false when we've firmly reached either scroll boundary so inertia stops cleanly.
    const bool hitTop = (unclamped < minY - 0.5) && (clamped <= minY + 0.5);
    const bool hitBottom = (unclamped > maxY + 0.5) && (clamped >= maxY - 0.5);
    return !(hitTop || hitBottom);
}

void SmoothScroller::startTimer() {
    const bool wasActive = m_timer.isActive();
    if (!wasActive) {
        m_timer.start();
        emit activeChanged();
    }
}

void SmoothScroller::onTick() {
    if (!m_target || !m_enabled) {
        stop();
        return;
    }

    const double dt = std::clamp(m_frameTimer.restart() / 1000.0, 0.001, 0.05);

    if (m_coasting) {
        const double screenDy = m_velocityScreenPx * dt;
        const bool movedFreely = applyScreenDelta(screenDy);
        m_velocityScreenPx *= std::exp(-kCoastFriction * dt);
        if (!movedFreely || std::abs(m_velocityScreenPx) < kStopCoastVelocity)
            stop();
        return;
    }

    if (std::abs(m_wheelRemaining) > 0.25) {
        const double frac = 1.0 - std::exp(-kWheelEaseRate * dt);
        double step = m_wheelRemaining * frac;
        if (std::abs(m_wheelRemaining) < 1.0)
            step = m_wheelRemaining;
        const bool movedFreely = applyScreenDelta(step);
        m_wheelRemaining -= step;
        if (!movedFreely || std::abs(m_wheelRemaining) <= 0.25)
            stop();
        return;
    }

    stop();
}
