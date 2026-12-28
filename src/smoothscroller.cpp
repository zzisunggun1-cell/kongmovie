#include "smoothscroller.h"

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QInputDevice>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QTouchEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(KONGMOVIE_HAVE_WAYLAND_CLIENT) && __has_include(<wayland-client.h>) && QT_CONFIG(wayland)
#define KONGMOVIE_USE_WAYLAND_HOLD 1
#include <wayland-client.h>
#endif

namespace {

// Chrome-like kinetic friction for touchpad momentum coasting (1/s).
constexpr double kCoastFriction = 2.1;
// Rubber-band resistance and critically-damped spring constants for touchpad overscroll.
constexpr double kRubberBandScale = 80.0;
constexpr double kMaxOverscrollScreenPx = 110.0;
constexpr double kSpringStiffness = 195.0;
constexpr double kSpringDamping = 27.9; // ~2 * sqrt(195) for smooth zero-oscillation settle
constexpr double kMinCoastVelocity = 55.0;
constexpr double kStopCoastVelocity = 14.0;
constexpr double kMaxCoastVelocity = 10000.0;
constexpr qint64 kVelocityWindowMs = 100;
// If the user held fingers stationary on the touchpad longer than this before
// lifting, release velocity drops to zero so careful drags never drift.
constexpr qint64 kMaxReleaseGapMs = 110;
// Only used for non-Wayland touchpad drivers that never emit ScrollBegin/ScrollEnd.
constexpr int kPhaseLessReleaseDelayMs = 55;

#ifdef KONGMOVIE_USE_WAYLAND_HOLD
// Minimal protocol descriptors matching pointer-gestures-unstable-v1.xml (v3).
// Qt6WaylandClient binds swipe and pinch gestures but omits the hold gesture
// that Wayland compositors (Hyprland/libinput) send when two fingers touch down
// on a touchpad to cancel kinetic scrolling.
extern const wl_interface kZwpPointerGestureHoldV1Interface;
extern const wl_interface kZwpPointerGesturePinchV1Interface;
extern const wl_interface kZwpPointerGestureSwipeV1Interface;

const wl_interface *kGestureTypes[] = {
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &kZwpPointerGestureSwipeV1Interface,
    &wl_pointer_interface,
    &kZwpPointerGesturePinchV1Interface,
    &wl_pointer_interface,
    &kZwpPointerGestureHoldV1Interface,
    &wl_pointer_interface,
    nullptr,
    nullptr,
    &wl_surface_interface,
    nullptr,
};

const wl_message kZwpPointerGesturesV1Requests[] = {
    {"get_swipe_gesture", "no", kGestureTypes + 5},
    {"get_pinch_gesture", "no", kGestureTypes + 7},
    {"release", "2", kGestureTypes + 0},
    {"get_hold_gesture", "3no", kGestureTypes + 9},
};

const wl_interface kZwpPointerGesturesV1Interface = {
    "zwp_pointer_gestures_v1", 3,
    4, kZwpPointerGesturesV1Requests,
    0, nullptr,
};

const wl_message kZwpPointerGestureSwipeV1Requests[] = {
    {"destroy", "", kGestureTypes + 0},
};
const wl_interface kZwpPointerGestureSwipeV1Interface = {
    "zwp_pointer_gesture_swipe_v1", 3,
    1, kZwpPointerGestureSwipeV1Requests,
    0, nullptr,
};

const wl_message kZwpPointerGesturePinchV1Requests[] = {
    {"destroy", "", kGestureTypes + 0},
};
const wl_interface kZwpPointerGesturePinchV1Interface = {
    "zwp_pointer_gesture_pinch_v1", 3,
    1, kZwpPointerGesturePinchV1Requests,
    0, nullptr,
};

const wl_message kZwpPointerGestureHoldV1Requests[] = {
    {"destroy", "3", kGestureTypes + 0},
};

const wl_message kZwpPointerGestureHoldV1Events[] = {
    {"begin", "3uuou", kGestureTypes + 11},
    {"end", "3uui", kGestureTypes + 0},
};

const wl_interface kZwpPointerGestureHoldV1Interface = {
    "zwp_pointer_gesture_hold_v1", 3,
    1, kZwpPointerGestureHoldV1Requests,
    2, kZwpPointerGestureHoldV1Events,
};

struct HoldListener {
    void (*begin)(void *data, wl_proxy *hold, uint32_t serial, uint32_t time,
                  wl_surface *surface, uint32_t fingers);
    void (*end)(void *data, wl_proxy *hold, uint32_t serial, uint32_t time, int32_t cancelled);
};
#endif // KONGMOVIE_USE_WAYLAND_HOLD

// Process-wide listener for Wayland zwp_pointer_gesture_hold_v1::begin.
// Emits holdBegan(fingers) whenever fingers rest down on the touchpad.
class WaylandHoldWatcher : public QObject {
    Q_OBJECT

public:
    static WaylandHoldWatcher *instance() {
        static WaylandHoldWatcher *s_instance = new WaylandHoldWatcher();
        return s_instance;
    }

    void ensureAttached() {
#ifdef KONGMOVIE_USE_WAYLAND_HOLD
        if (!qGuiApp)
            return;
        auto *wlApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wlApp)
            return;
        wl_display *display = wlApp->display();
        if (!display)
            return;

        if (!m_quitConnected) {
            m_quitConnected = true;
            connect(qGuiApp, &QCoreApplication::aboutToQuit, this, &WaylandHoldWatcher::cleanup);
        }

        if (!m_registry) {
            m_display = display;
            m_registry = wl_display_get_registry(display);
            static const wl_registry_listener kRegListener = {
                &WaylandHoldWatcher::onGlobal,
                &WaylandHoldWatcher::onGlobalRemove,
            };
            wl_registry_add_listener(m_registry, &kRegListener, this);
            wl_display_roundtrip(display);
        }

        if (m_gestures && !m_hold) {
            wl_pointer *pointer = wlApp->pointer();
            if (pointer) {
                m_hold = wl_proxy_marshal_flags(
                    m_gestures, 3 /* get_hold_gesture */,
                    &kZwpPointerGestureHoldV1Interface, 3, 0, nullptr, pointer);
                if (m_hold) {
                    static const HoldListener kHoldListener = {
                        &WaylandHoldWatcher::onHoldBegin,
                        &WaylandHoldWatcher::onHoldEnd,
                    };
                    wl_proxy_add_listener(m_hold,
                                          reinterpret_cast<void (**)(void)>(const_cast<HoldListener *>(&kHoldListener)),
                                          this);
                }
            }
        }
#endif
    }

signals:
    void holdBegan(quint32 fingers);

private:
    WaylandHoldWatcher() = default;

#ifdef KONGMOVIE_USE_WAYLAND_HOLD
    void cleanup() {
        if (m_hold) {
            wl_proxy_marshal_flags(m_hold, 0 /* destroy */, nullptr, 3, WL_MARSHAL_FLAG_DESTROY);
            m_hold = nullptr;
        }
        if (m_gestures) {
            wl_proxy_marshal_flags(m_gestures, 2 /* release */, nullptr, 3, WL_MARSHAL_FLAG_DESTROY);
            m_gestures = nullptr;
        }
        if (m_registry) {
            wl_registry_destroy(m_registry);
            m_registry = nullptr;
        }
        m_display = nullptr;
    }

    static void onGlobal(void *data, wl_registry *registry, uint32_t name,
                         const char *interface, uint32_t version) {
        auto *self = static_cast<WaylandHoldWatcher *>(data);
        if (!self->m_gestures && std::strcmp(interface, "zwp_pointer_gestures_v1") == 0 && version >= 3) {
            self->m_gestures = static_cast<wl_proxy *>(
                wl_registry_bind(registry, name, &kZwpPointerGesturesV1Interface, 3));
        }
    }

    static void onGlobalRemove(void *, wl_registry *, uint32_t) {}

    static void onHoldBegin(void *data, wl_proxy *, uint32_t, uint32_t,
                            wl_surface *, uint32_t fingers) {
        auto *self = static_cast<WaylandHoldWatcher *>(data);
        emit self->holdBegan(fingers);
    }

    static void onHoldEnd(void *, wl_proxy *, uint32_t, uint32_t, int32_t) {}

    wl_display *m_display = nullptr;
    wl_registry *m_registry = nullptr;
    wl_proxy *m_gestures = nullptr;
    wl_proxy *m_hold = nullptr;
    bool m_quitConnected = false;
#endif
};

} // namespace

SmoothScroller::SmoothScroller(QObject *parent) : QObject(parent) {
    m_debug = qEnvironmentVariableIntValue("KONGMOVIE_SCROLL_DEBUG") > 0;
    m_clock.start();

    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(8);
    connect(&m_timer, &QTimer::timeout, this, &SmoothScroller::onTick);

    m_releaseTimer.setSingleShot(true);
    m_releaseTimer.setTimerType(Qt::PreciseTimer);
    m_releaseTimer.setInterval(kPhaseLessReleaseDelayMs);
    connect(&m_releaseTimer, &QTimer::timeout, this, &SmoothScroller::onTouchpadReleaseFallback);

    connect(WaylandHoldWatcher::instance(), &WaylandHoldWatcher::holdBegan,
            this, &SmoothScroller::onWaylandHoldBegin);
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

void SmoothScroller::setHorizontalEnabled(bool enabled) {
    if (m_horizontalEnabled == enabled)
        return;
    m_horizontalEnabled = enabled;
    if (!m_horizontalEnabled) {
        m_velocityScreenPxX = 0.0;
        m_samplesX.clear();
    }
    emit horizontalEnabledChanged();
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
    m_velocityScreenPxX = 0.0;
    if (wasActive)
        emit activeChanged();
}

void SmoothScroller::stop() {
    stopMotionTimersOnly();
    m_samples.clear();
    m_samplesX.clear();
    m_gestureActive = false;
    if (std::abs(m_overscrollScreenPx) > 1e-4) {
        clampToBoundsNow();
        setOverscrollInternal(0.0);
    }
}

void SmoothScroller::cancelKineticScroll() {
    if (!m_coasting)
        return;
    if (m_debug)
        std::fprintf(stderr, "[SmoothScroller] kinetic scroll cancelled by finger touch\n");
    stopMotionTimersOnly();
    m_samples.clear();
    m_samplesX.clear();
}

void SmoothScroller::onWaylandHoldBegin(quint32 fingers) {
    if (m_debug)
        std::fprintf(stderr, "[SmoothScroller] hold_begin fingers=%u coasting=%d\n", fingers, m_coasting ? 1 : 0);
    if (!m_enabled || fingers < 2)
        return;
    cancelKineticScroll();
}

void SmoothScroller::attachToWindow(QQuickWindow *window) {
    if (m_window == window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (m_window) {
        m_window->installEventFilter(this);
        WaylandHoldWatcher::instance()->ensureAttached();
    }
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
    // On Wayland, Qt shares one QPointingDevice across the wl_seat whose type can
    // report TouchPad even for physical mouse wheels. Rely strictly on scroll phase
    // and system-synthesized source (set by qtwayland from wl_pointer::axis_source):
    //   - Touchpad: phase != NoScrollPhase OR source == MouseEventSynthesizedBySystem
    //   - Physical mouse wheel: phase == NoScrollPhase AND source == MouseEventNotSynthesized
    return ev->phase() != Qt::NoScrollPhase
           || ev->source() == Qt::MouseEventSynthesizedBySystem;
}

double SmoothScroller::rawTouchpadScreenDelta(const QWheelEvent *ev) const {
    if (ev->pixelDelta().y() != 0)
        return static_cast<double>(ev->pixelDelta().y()) * m_touchpadGain;
    if (ev->angleDelta().y() != 0)
        return (static_cast<double>(ev->angleDelta().y()) / 120.0) * (m_wheelStep * 0.75);
    return 0.0;
}

double SmoothScroller::rawTouchpadScreenDeltaX(const QWheelEvent *ev) const {
    if (!m_horizontalEnabled)
        return 0.0;
    if (ev->pixelDelta().x() != 0)
        return static_cast<double>(ev->pixelDelta().x()) * m_touchpadGain;
    if (ev->angleDelta().x() != 0)
        return (static_cast<double>(ev->angleDelta().x()) / 120.0) * (m_wheelStep * 0.75);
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
    case QEvent::NativeGesture: {
        auto *gestEv = static_cast<QNativeGestureEvent *>(event);
        if (m_coasting && gestEv->gestureType() == Qt::BeginNativeGesture)
            cancelKineticScroll();
        return false;
    }
    case QEvent::MouseButtonPress: {
        auto *mouseEv = static_cast<QMouseEvent *>(event);
        if (isActive() && hitTestTarget(mouseEv->position()))
            stop();
        return false;
    }
    case QEvent::TouchBegin: {
        if (m_coasting)
            cancelKineticScroll();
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
        WaylandHoldWatcher::instance()->ensureAttached();
        const double screenDx = rawTouchpadScreenDeltaX(ev);
        const double screenDy = rawTouchpadScreenDelta(ev);
        const bool hasDelta = std::abs(screenDx) > 0.0 || std::abs(screenDy) > 0.0;

        switch (phase) {
        case Qt::ScrollBegin:
            m_sawScrollPhase = true;
            m_receivedNativeMomentum = false;
            stopMotionTimersOnly();
            if (!m_gestureActive) {
                m_gestureActive = true;
                m_samples.clear();
                m_samplesX.clear();
            }
            emit userScrolled();
            if (hasDelta)
                handleTouchpadDelta(screenDx, screenDy, true);
            ev->accept();
            return true;

        case Qt::ScrollMomentum:
            m_sawScrollPhase = true;
            m_receivedNativeMomentum = true;
            m_gestureActive = false;
            stopMotionTimersOnly();
            if (hasDelta) {
                emit userScrolled();
                if (std::abs(screenDx) > 0.0)
                    applyBoundedDeltaX(screenDx);
                if (std::abs(screenDy) > 0.0) {
                    if (m_horizontalEnabled)
                        applyBoundedWheelDelta(screenDy);
                    else
                        applyElasticTouchpadDelta(screenDy);
                }
            }
            ev->accept();
            return true;

        case Qt::ScrollEnd:
            // Wayland compositors/Qt emit ScrollEnd once per stopped axis (vertical + horizontal).
            // Process release only on the first ScrollEnd of an active gesture so the duplicate
            // axis stop never cancels the kinetic glide that just started.
            m_sawScrollPhase = true;
            if (hasDelta) {
                m_gestureActive = true;
                handleTouchpadDelta(screenDx, screenDy, true);
            }
            if (m_gestureActive) {
                m_gestureActive = false;
                beginTouchpadRelease();
            }
            ev->accept();
            return true;

        case Qt::ScrollUpdate:
            // Fingers are still touching the touchpad: track 1:1 with zero coasting timer.
            m_sawScrollPhase = true;
            m_gestureActive = true;
            if (hasDelta)
                handleTouchpadDelta(screenDx, screenDy, true);
            ev->accept();
            return true;

        case Qt::NoScrollPhase:
        default:
            // Non-Wayland touchpad driver that omits ScrollBegin/ScrollEnd:
            // track 1:1 and fall back to a short release timer only if phases were never seen.
            if (hasDelta) {
                handleTouchpadDelta(screenDx, screenDy, true);
                if (!m_sawScrollPhase)
                    m_releaseTimer.start();
            }
            ev->accept();
            return true;
        }
    }

    // Physical mouse wheel: direct, immediate, strictly bounded step with ZERO inertia/coasting.
    int angleX = m_horizontalEnabled ? ev->angleDelta().x() : 0;
    int angleY = ev->angleDelta().y();
    if (m_horizontalEnabled && (ev->modifiers() & Qt::ShiftModifier) && angleX == 0 && angleY != 0) {
        angleX = angleY;
        angleY = 0;
    }
    if (angleX == 0 && angleY == 0)
        return false;

    stop();
    emit userScrolled();
    if (angleX != 0)
        applyBoundedDeltaX((static_cast<double>(angleX) / 120.0) * m_wheelStep);
    if (angleY != 0)
        applyBoundedWheelDelta((static_cast<double>(angleY) / 120.0) * m_wheelStep);
    ev->accept();
    return true;
}

void SmoothScroller::handleTouchpadDelta(double screenDx, double screenDy, bool trackVelocity) {
    stopMotionTimersOnly();
    emit userScrolled();
    if (std::abs(screenDx) > 0.0)
        applyBoundedDeltaX(screenDx);
    if (std::abs(screenDy) > 0.0) {
        if (m_horizontalEnabled)
            applyBoundedWheelDelta(screenDy);
        else
            applyElasticTouchpadDelta(screenDy);
    }

    if (!trackVelocity)
        return;

    const qint64 nowMs = m_clock.elapsed();
    if (std::abs(screenDy) > 0.0) {
        while (!m_samples.isEmpty() && (nowMs - m_samples.first().timeMs) > kVelocityWindowMs)
            m_samples.removeFirst();
        m_samples.push_back({nowMs, screenDy});
    }
    if (m_horizontalEnabled && std::abs(screenDx) > 0.0) {
        while (!m_samplesX.isEmpty() && (nowMs - m_samplesX.first().timeMs) > kVelocityWindowMs)
            m_samplesX.removeFirst();
        m_samplesX.push_back({nowMs, screenDx});
    }
}

void SmoothScroller::onTouchpadReleaseFallback() {
    if (!m_sawScrollPhase)
        beginTouchpadRelease();
}

double SmoothScroller::computeReleaseVelocity(const QVector<VelocitySample> &samples) const {
    if (samples.isEmpty())
        return 0.0;

    const qint64 nowMs = m_clock.elapsed();
    const qint64 lastMs = samples.last().timeMs;
    if ((nowMs - lastMs) > kMaxReleaseGapMs)
        return 0.0;

    const double lastDir = (samples.last().screenDelta >= 0.0) ? 1.0 : -1.0;

    double totalDelta = 0.0;
    qint64 firstMs = lastMs;
    double peakInstVel = 0.0;
    qint64 prevMs = -1;

    for (const auto &s : samples) {
        if ((lastMs - s.timeMs) > kVelocityWindowMs)
            continue;
        if (s.screenDelta * lastDir < 0.0)
            continue;
        totalDelta += s.screenDelta;
        firstMs = std::min(firstMs, s.timeMs);
        if (prevMs >= 0) {
            const double dtSec = std::max(0.006, static_cast<double>(s.timeMs - prevMs) / 1000.0);
            const double inst = s.screenDelta / dtSec;
            if (std::abs(inst) > std::abs(peakInstVel))
                peakInstVel = inst;
        }
        prevMs = s.timeMs;
    }

    const double spanSec = std::max(0.016, static_cast<double>(lastMs - firstMs) / 1000.0);
    const double avgVel = totalDelta / spanSec;
    const double blended = (std::abs(peakInstVel) > 0.0)
                             ? (0.65 * avgVel + 0.35 * peakInstVel)
                             : avgVel;
    return std::clamp(blended, -kMaxCoastVelocity, kMaxCoastVelocity);
}

void SmoothScroller::beginTouchpadRelease() {
    m_releaseTimer.stop();
    const double velY = m_receivedNativeMomentum ? 0.0 : computeReleaseVelocity(m_samples);
    const double velX = (!m_receivedNativeMomentum && m_horizontalEnabled) ? computeReleaseVelocity(m_samplesX) : 0.0;
    m_samples.clear();
    m_samplesX.clear();

    if (m_debug) {
        std::fprintf(stderr, "[SmoothScroller] release vel=(%.1f, %.1f) over=%.1f\n",
                     velX, velY, m_overscrollScreenPx);
    }

    if (std::abs(m_overscrollScreenPx) > 0.25) {
        m_coasting = false;
        m_springing = true;
        m_velocityScreenPx = velY * 0.35;
        m_velocityScreenPxX = 0.0;
        m_frameTimer.restart();
        startTimer();
        return;
    }

    if (!m_receivedNativeMomentum && std::hypot(velX, velY) >= kMinCoastVelocity) {
        m_coasting = true;
        m_springing = false;
        m_velocityScreenPx = velY;
        m_velocityScreenPxX = velX;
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

bool SmoothScroller::scrollBoundsX(double &minX, double &maxX) const {
    if (!m_target)
        return false;
    const double originX = m_target->property("originX").toDouble();
    const double contentWidth = m_target->property("contentWidth").toDouble();
    const double viewWidth = m_target->width();
    minX = originX;
    maxX = std::max(originX, originX + contentWidth - viewWidth);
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

bool SmoothScroller::applyBoundedDeltaX(double screenDx) {
    if (!m_target || std::abs(screenDx) < 1e-6)
        return true;

    double minX = 0.0;
    double maxX = 0.0;
    if (!scrollBoundsX(minX, maxX) || maxX <= minX + 0.5)
        return false;

    const double scale = std::max<double>(0.1, m_contentScale);
    const double currentX = m_target->property("contentX").toDouble();
    const double unclamped = currentX - screenDx / scale;
    const double clamped = std::clamp(unclamped, minX, maxX);
    if (std::abs(clamped - currentX) > 1e-4)
        m_target->setProperty("contentX", clamped);

    const bool hitLeft = (unclamped < minX - 0.5) && (clamped <= minX + 0.5);
    const bool hitRight = (unclamped > maxX + 0.5) && (clamped >= maxX - 0.5);
    return !(hitLeft || hitRight);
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
        const double decay = std::exp(-kCoastFriction * dt);

        if (m_horizontalEnabled) {
            if (std::abs(m_velocityScreenPxX) >= 1.0) {
                if (!applyBoundedDeltaX(m_velocityScreenPxX * dt))
                    m_velocityScreenPxX = 0.0;
                else
                    m_velocityScreenPxX *= decay;
            } else {
                m_velocityScreenPxX = 0.0;
            }
            if (std::abs(m_velocityScreenPx) >= 1.0) {
                if (!applyBoundedWheelDelta(m_velocityScreenPx * dt))
                    m_velocityScreenPx = 0.0;
                else
                    m_velocityScreenPx *= decay;
            } else {
                m_velocityScreenPx = 0.0;
            }
            if (std::hypot(m_velocityScreenPxX, m_velocityScreenPx) < kStopCoastVelocity)
                stop();
            return;
        }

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
        m_velocityScreenPx *= decay;
        if (std::abs(m_velocityScreenPx) < kStopCoastVelocity)
            stop();
        return;
    }

    stop();
}

#include "smoothscroller.moc"
