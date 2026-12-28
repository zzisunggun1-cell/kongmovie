#include "smoothscroller.h"

#include <QEvent>
#include <QInputDevice>
#include <QMouseEvent>
#include <QTouchEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
// Chrome-like kinetic friction for touchpad momentum coasting (1/s).
constexpr double kCoastFriction = 2.1;
// Smooth, brisk easing rate for discrete mouse wheel (no elasticity/coasting).
constexpr double kWheelEaseRate = 18.0;
// Rubber-band resistance and critically-damped spring constants for touchpad overscroll.
constexpr double kRubberBandScale = 80.0;
constexpr double kMaxOverscrollScreenPx = 110.0;
constexpr double kSpringStiffness = 195.0;
constexpr double kSpringDamping = 27.9; // ~2 * sqrt(195) for smooth zero-oscillation settle
constexpr double kMinCoastVelocity = 55.0;
constexpr double kStopCoastVelocity = 14.0;
constexpr double kMaxCoastVelocity = 10000.0;
constexpr qint64 kVelocityWindowMs = 100;
constexpr qint64 kMaxReleaseGapMs = 160;
// Fires if fingers lift without a compositor ScrollEnd event (or if ScrollEnd is delayed).
constexpr int kReleaseDetectDelayMs = 42;
} // namespace

SmoothScroller::SmoothScroller(QObject *parent) : QObject(parent) {
    m_debug = qEnvironmentVariableIntValue("KONGMOVIE_SCROLL_DEBUG") > 0;
    m_clock.start();

    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(8);
    connect(&m_timer, &QTimer::timeout, this, &SmoothScroller::onTick);

    m_releaseTimer.setSingleShot(true);
    m_releaseTimer.setTimerType(Qt::PreciseTimer);
    m_releaseTimer.setInterval(kReleaseDetectDelayMs);
    connect(&m_releaseTimer, &QTimer::timeout, this, &SmoothScroller::onTouchpadReleaseTimer);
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
    const qreal clamped = std::clamp<qreal>(gain, 0.2, 8.0);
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

void SmoothScroller::stopMotionTimersOnly() {
    const bool wasActive = m_timer.isActive();
    m_timer.stop();
    m_releaseTimer.stop();
    m_coasting = false;
    m_springing = false;
    m_velocityScreenPx = 0.0;
    m_wheelRemaining = 0.0;
    if (wasActive)
        emit activeChanged();
}

void SmoothScroller::stop() {
    stopMotionTimersOnly();
    m_samples.clear();
    m_releasedForGesture = false;
    if (std::abs(m_overscrollScreenPx) > 1e-4) {
        clampToBoundsNow();
        setOverscrollInternal(0.0);
    }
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

bool SmoothScroller::isTouchpadEvent(const QWheelEvent *ev) const {
    if (ev->device() && ev->device()->type() == QInputDevice::DeviceType::TouchPad)
        return true;
    if (ev->phase() != Qt::NoScrollPhase)
        return true;
    if (ev->source() == Qt::MouseEventSynthesizedBySystem)
        return true;
    // Wayland sends non-zero pixelDelta even for physical mouse wheels (alongside
    // discrete 120-unit angleDelta). Only treat phase-less/source-less events as
    // touchpad when pixelDelta is present without standard 120-unit wheel detents.
    const int angleY = ev->angleDelta().y();
    if (!ev->pixelDelta().isNull() && (angleY == 0 || (angleY % 120) != 0))
        return true;
    return false;
}

double SmoothScroller::rawTouchpadScreenDelta(const QWheelEvent *ev) const {
    if (ev->pixelDelta().y() != 0)
        return static_cast<double>(ev->pixelDelta().y()) * m_touchpadGain;
    if (ev->angleDelta().y() != 0)
        return (static_cast<double>(ev->angleDelta().y()) / 120.0) * (m_wheelStep * 0.75);
    return 0.0;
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
    const Qt::ScrollPhase phase = ev->phase();
    const bool touchpad = isTouchpadEvent(ev);

    if (m_debug) {
        std::fprintf(stderr,
                     "[SmoothScroller] tp=%d phase=%d src=%d pix=(%d,%d) ang=(%d,%d)\n",
                     touchpad ? 1 : 0, static_cast<int>(phase), static_cast<int>(ev->source()),
                     ev->pixelDelta().x(), ev->pixelDelta().y(),
                     ev->angleDelta().x(), ev->angleDelta().y());
    }

    if (touchpad) {
        const double screenDy = rawTouchpadScreenDelta(ev);

        switch (phase) {
        case Qt::ScrollBegin:
            m_receivedNativeMomentum = false;
            m_releasedForGesture = false;
            stopMotionTimersOnly();
            m_samples.clear();
            emit userScrolled();
            if (std::abs(screenDy) > 0.0) {
                handleTouchpadDelta(screenDy, true);
                m_releaseTimer.start();
            }
            ev->accept();
            return true;

        case Qt::ScrollMomentum:
            m_receivedNativeMomentum = true;
            m_releasedForGesture = true;
            stopMotionTimersOnly();
            if (std::abs(screenDy) > 0.0) {
                emit userScrolled();
                applyElasticTouchpadDelta(screenDy);
            }
            ev->accept();
            return true;

        case Qt::ScrollEnd:
            if (std::abs(screenDy) > 0.0) {
                m_releasedForGesture = false;
                handleTouchpadDelta(screenDy, true);
            }
            if (!m_releasedForGesture)
                beginTouchpadRelease();
            ev->accept();
            return true;

        case Qt::ScrollUpdate:
        case Qt::NoScrollPhase:
        default:
            if (std::abs(screenDy) > 0.0) {
                m_releasedForGesture = false;
                handleTouchpadDelta(screenDy, true);
                // Always arm the short release detector so kinetic coasting and
                // elastic snap-back trigger even when a compositor omits or delays ScrollEnd.
                m_releaseTimer.start();
            }
            ev->accept();
            return true;
        }
    }

    // Discrete mouse wheel: brisk smooth stepping strictly inside bounds (no elasticity/coasting).
    const int angleY = ev->angleDelta().y();
    if (angleY == 0)
        return false;

    m_releaseTimer.stop();
    m_coasting = false;
    m_springing = false;
    m_releasedForGesture = false;
    m_velocityScreenPx = 0.0;
    m_samples.clear();
    if (std::abs(m_overscrollScreenPx) > 1e-4) {
        clampToBoundsNow();
        setOverscrollInternal(0.0);
    }

    const double stepScreen = (static_cast<double>(angleY) / 120.0) * m_wheelStep;
    if (m_wheelRemaining * stepScreen < 0.0)
        m_wheelRemaining = 0.0;
    m_wheelRemaining = std::clamp(m_wheelRemaining + stepScreen, -2800.0, 2800.0);

    emit userScrolled();
    m_frameTimer.restart();
    startTimer();
    ev->accept();
    return true;
}

void SmoothScroller::handleTouchpadDelta(double screenDy, bool trackVelocity) {
    stopMotionTimersOnly();
    emit userScrolled();
    applyElasticTouchpadDelta(screenDy);

    if (!trackVelocity)
        return;

    const qint64 nowMs = m_clock.elapsed();
    while (!m_samples.isEmpty() && (nowMs - m_samples.first().timeMs) > kVelocityWindowMs)
        m_samples.removeFirst();
    m_samples.push_back({nowMs, screenDy});
}

void SmoothScroller::onTouchpadReleaseTimer() {
    if (!m_releasedForGesture)
        beginTouchpadRelease();
}

double SmoothScroller::computeReleaseVelocity() const {
    if (m_samples.isEmpty())
        return 0.0;

    const qint64 nowMs = m_clock.elapsed();
    const qint64 lastMs = m_samples.last().timeMs;
    if ((nowMs - lastMs) > kMaxReleaseGapMs)
        return 0.0;

    // Determine dominant swipe direction from the tail so reversal never flings backward.
    const double lastDir = (m_samples.last().screenDy >= 0.0) ? 1.0 : -1.0;

    double totalDy = 0.0;
    qint64 firstMs = lastMs;
    double peakInstVel = 0.0;
    qint64 prevMs = -1;

    for (const auto &s : m_samples) {
        if ((lastMs - s.timeMs) > kVelocityWindowMs)
            continue;
        if (s.screenDy * lastDir < 0.0)
            continue;
        totalDy += s.screenDy;
        firstMs = std::min(firstMs, s.timeMs);
        if (prevMs >= 0) {
            const double dtSec = std::max(0.006, static_cast<double>(s.timeMs - prevMs) / 1000.0);
            const double inst = s.screenDy / dtSec;
            if (std::abs(inst) > std::abs(peakInstVel))
                peakInstVel = inst;
        }
        prevMs = s.timeMs;
    }

    const double spanSec = std::max(0.016, static_cast<double>(lastMs - firstMs) / 1000.0);
    const double avgVel = totalDy / spanSec;
    // Blend average and peak velocity so slight deceleration during physical
    // finger lift-off doesn't kill a brisk Chrome-style fling.
    const double blended = (std::abs(peakInstVel) > 0.0)
                             ? (0.65 * avgVel + 0.35 * peakInstVel)
                             : avgVel;
    return std::clamp(blended, -kMaxCoastVelocity, kMaxCoastVelocity);
}

void SmoothScroller::beginTouchpadRelease() {
    m_releaseTimer.stop();
    m_releasedForGesture = true;
    const double vel = m_receivedNativeMomentum ? 0.0 : computeReleaseVelocity();
    m_samples.clear();

    if (m_debug) {
        std::fprintf(stderr, "[SmoothScroller] release vel=%.1f over=%.1f\n",
                     vel, m_overscrollScreenPx);
    }

    if (std::abs(m_overscrollScreenPx) > 0.25) {
        m_coasting = false;
        m_springing = true;
        m_velocityScreenPx = vel * 0.35;
        m_wheelRemaining = 0.0;
        m_frameTimer.restart();
        startTimer();
        return;
    }

    if (!m_receivedNativeMomentum && std::abs(vel) >= kMinCoastVelocity) {
        m_coasting = true;
        m_springing = false;
        m_velocityScreenPx = vel;
        m_wheelRemaining = 0.0;
        m_frameTimer.restart();
        startTimer();
        return;
    }

    stopMotionTimersOnly();
}

bool SmoothScroller::scrollBounds(double &minY, double &maxY) const {
    if (!m_target)
        return false;
    const double originY = m_target->property("originY").toDouble();
    const double contentHeight = m_target->property("contentHeight").toDouble();
    const double viewHeight = m_target->height();
    minY = originY;
    maxY = std::max(originY, originY + contentHeight - viewHeight);
    return true;
}

void SmoothScroller::applyElasticTouchpadDelta(double screenDy) {
    if (!m_target || std::abs(screenDy) < 1e-6)
        return;

    double minY = 0.0;
    double maxY = 0.0;
    if (!scrollBounds(minY, maxY))
        return;

    const double scale = std::max<double>(0.1, m_contentScale);
    double currentY = m_target->property("contentY").toDouble();
    double remainingScreen = screenDy;

    // 1. If already overscrolled, pull back 1:1 when reversing direction, or
    //    stretch with smooth rubber-band resistance when pulling further out.
    if (std::abs(m_overscrollScreenPx) > 1e-4) {
        const double prevOver = m_overscrollScreenPx;
        const double edgeY = (prevOver >= 0.0) ? minY : maxY;
        if (prevOver * remainingScreen < 0.0) {
            const double pullBack = std::min(std::abs(prevOver), std::abs(remainingScreen));
            const double signedPull = (remainingScreen > 0.0) ? pullBack : -pullBack;
            setOverscrollInternal(prevOver + signedPull);
            remainingScreen -= signedPull;
            currentY = edgeY;
            m_target->setProperty("contentY", edgeY);
            if (std::abs(remainingScreen) < 1e-4)
                return;
        } else {
            const double resistance = 1.0 / (1.0 + std::abs(prevOver) / kRubberBandScale);
            const double nextOver = std::clamp(prevOver + remainingScreen * resistance,
                                               -kMaxOverscrollScreenPx, kMaxOverscrollScreenPx);
            setOverscrollInternal(nextOver);
            m_target->setProperty("contentY", edgeY);
            return;
        }
    }

    // 2. Normal scrolling inside [minY, maxY].
    const double desiredY = currentY - remainingScreen / scale;
    if (desiredY >= minY && desiredY <= maxY) {
        setOverscrollInternal(0.0);
        m_target->setProperty("contentY", desiredY);
        return;
    }

    // 3. Crossed top or bottom edge: pin contentY at the edge and absorb excess
    //    into GPU-translated elastic rubber-band overscroll.
    const double edgeY = (desiredY < minY) ? minY : maxY;
    const double excessScreen = (edgeY - desiredY) * scale; // + past top, - past bottom
    const double damped = (excessScreen >= 0.0 ? 1.0 : -1.0)
                          * kMaxOverscrollScreenPx
                          * (1.0 - std::exp(-std::abs(excessScreen) / (kRubberBandScale * 1.35)));
    m_target->setProperty("contentY", edgeY);
    setOverscrollInternal(std::clamp(damped, -kMaxOverscrollScreenPx, kMaxOverscrollScreenPx));
}

bool SmoothScroller::applyBoundedWheelDelta(double screenDy) {
    if (!m_target || std::abs(screenDy) < 1e-6)
        return true;

    double minY = 0.0;
    double maxY = 0.0;
    if (!scrollBounds(minY, maxY) || maxY <= minY + 0.5)
        return false;

    const double scale = std::max<double>(0.1, m_contentScale);
    const double currentY = m_target->property("contentY").toDouble();
    const double unclamped = currentY - screenDy / scale;
    const double clamped = std::clamp(unclamped, minY, maxY);
    if (std::abs(clamped - currentY) > 1e-4)
        m_target->setProperty("contentY", clamped);

    const bool hitTop = (unclamped < minY - 0.5) && (clamped <= minY + 0.5);
    const bool hitBottom = (unclamped > maxY + 0.5) && (clamped >= maxY - 0.5);
    return !(hitTop || hitBottom);
}

void SmoothScroller::setOverscrollInternal(double screenPx) {
    const double clean = (std::abs(screenPx) < 1e-4) ? 0.0 : screenPx;
    if (qFuzzyCompare(m_overscrollScreenPx + 1.0, clean + 1.0))
        return;
    m_overscrollScreenPx = clean;
    emit overscrollChanged();
}

void SmoothScroller::clampToBoundsNow() {
    double minY = 0.0;
    double maxY = 0.0;
    if (!scrollBounds(minY, maxY))
        return;
    const double currentY = m_target->property("contentY").toDouble();
    const double clamped = std::clamp(currentY, minY, maxY);
    if (std::abs(clamped - currentY) > 1e-4)
        m_target->setProperty("contentY", clamped);
}

void SmoothScroller::startTimer() {
    if (!m_timer.isActive()) {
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

    // 1. Elastic spring snap-back from touchpad overscroll.
    if (m_springing) {
        double minY = 0.0;
        double maxY = 0.0;
        if (!scrollBounds(minY, maxY)) {
            stop();
            return;
        }
        const double edgeY = (m_overscrollScreenPx >= 0.0) ? minY : maxY;
        const double accel = -kSpringStiffness * m_overscrollScreenPx - kSpringDamping * m_velocityScreenPx;
        m_velocityScreenPx += accel * dt;
        const double nextOver = std::clamp(m_overscrollScreenPx + m_velocityScreenPx * dt,
                                           -kMaxOverscrollScreenPx, kMaxOverscrollScreenPx);
        if (m_overscrollScreenPx * nextOver <= 0.0 && std::abs(m_velocityScreenPx) < 60.0) {
            m_target->setProperty("contentY", edgeY);
            setOverscrollInternal(0.0);
            stop();
            return;
        }
        m_target->setProperty("contentY", edgeY);
        setOverscrollInternal(nextOver);

        if (std::abs(m_overscrollScreenPx) < 0.35 && std::abs(m_velocityScreenPx) < 12.0) {
            m_target->setProperty("contentY", edgeY);
            setOverscrollInternal(0.0);
            stop();
        }
        return;
    }

    // 2. Chrome-like kinetic touchpad coasting (with elastic bounce when hitting edges).
    if (m_coasting) {
        double minY = 0.0;
        double maxY = 0.0;
        if (!scrollBounds(minY, maxY)) {
            stop();
            return;
        }

        const double scale = std::max<double>(0.1, m_contentScale);
        const double currentY = m_target->property("contentY").toDouble();
        const double stepScreen = m_velocityScreenPx * dt;
        const double desiredY = currentY - stepScreen / scale;

        if (desiredY < minY || desiredY > maxY) {
            const double edgeY = (desiredY < minY) ? minY : maxY;
            const double excessScreen = (edgeY - desiredY) * scale;
            m_target->setProperty("contentY", edgeY);
            setOverscrollInternal(std::clamp(excessScreen, -kMaxOverscrollScreenPx, kMaxOverscrollScreenPx));
            m_coasting = false;
            m_springing = true;
            m_velocityScreenPx *= 0.45;
            return;
        }

        m_target->setProperty("contentY", desiredY);
        m_velocityScreenPx *= std::exp(-kCoastFriction * dt);
        if (std::abs(m_velocityScreenPx) < kStopCoastVelocity)
            stop();
        return;
    }

    // 3. Discrete mouse wheel smooth stepping (strictly bounded, no elasticity).
    if (std::abs(m_wheelRemaining) > 0.25) {
        const double frac = 1.0 - std::exp(-kWheelEaseRate * dt);
        double step = m_wheelRemaining * frac;
        if (std::abs(m_wheelRemaining) < 1.0)
            step = m_wheelRemaining;
        const bool movedFreely = applyBoundedWheelDelta(step);
        m_wheelRemaining -= step;
        if (!movedFreely || std::abs(m_wheelRemaining) <= 0.25)
            stop();
        return;
    }

    stop();
}
