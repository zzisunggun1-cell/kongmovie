#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QVector>

class QWheelEvent;

// Smooth, Chrome-like touchpad scrolling (fast 1:1 tracking, kinetic momentum
// ONLY after lifting fingers, elastic overscroll rubber-band bounce, and instant
// stop when placing two fingers back on the touchpad via Wayland hold gesture)
// plus crisp, direct, zero-inertia scrolling for physical mouse wheels.
class SmoothScroller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(QQuickItem *hitArea READ hitArea WRITE setHitArea NOTIFY hitAreaChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool horizontalEnabled READ horizontalEnabled WRITE setHorizontalEnabled NOTIFY horizontalEnabledChanged)
    Q_PROPERTY(qreal contentScale READ contentScale WRITE setContentScale NOTIFY contentScaleChanged)
    Q_PROPERTY(qreal touchpadGain READ touchpadGain WRITE setTouchpadGain NOTIFY touchpadGainChanged)
    Q_PROPERTY(qreal wheelStep READ wheelStep WRITE setWheelStep NOTIFY wheelStepChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(qreal overscroll READ overscroll NOTIFY overscrollChanged)

public:
    explicit SmoothScroller(QObject *parent = nullptr);
    ~SmoothScroller() override;

    QQuickItem *target() const { return m_target; }
    void setTarget(QQuickItem *item);

    QQuickItem *hitArea() const { return m_hitArea; }
    void setHitArea(QQuickItem *item);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    bool horizontalEnabled() const { return m_horizontalEnabled; }
    void setHorizontalEnabled(bool enabled);

    qreal contentScale() const { return m_contentScale; }
    void setContentScale(qreal scale);

    qreal touchpadGain() const { return m_touchpadGain; }
    void setTouchpadGain(qreal gain);

    qreal wheelStep() const { return m_wheelStep; }
    void setWheelStep(qreal step);

    bool isActive() const { return m_timer.isActive(); }
    qreal overscroll() const { return m_overscrollScreenPx; }

    Q_INVOKABLE void stop();
    // Called when two+ fingers rest back down on the touchpad (Wayland hold gesture or tests).
    Q_INVOKABLE void cancelKineticScroll();

signals:
    void targetChanged();
    void hitAreaChanged();
    void enabledChanged();
    void horizontalEnabledChanged();
    void contentScaleChanged();
    void touchpadGainChanged();
    void wheelStepChanged();
    void activeChanged();
    void overscrollChanged();
    void userScrolled();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onTick();
    void onTouchpadReleaseFallback();
    void onWaylandHoldBegin(quint32 fingers);
    void attachToWindow(QQuickWindow *window);

private:
    struct VelocitySample {
        qint64 timeMs = 0;
        double screenDelta = 0.0;
    };

    bool hitTestTarget(const QPointF &scenePos) const;
    bool isTouchpadEvent(const QWheelEvent *ev) const;
    double rawTouchpadScreenDelta(const QWheelEvent *ev) const;
    double rawTouchpadScreenDeltaX(const QWheelEvent *ev) const;
    bool handleWheel(QWheelEvent *ev);
    void handleTouchpadDelta(double screenDx, double screenDy, bool trackVelocity);
    void beginTouchpadRelease();
    double computeReleaseVelocity(const QVector<VelocitySample> &samples) const;
    bool scrollBounds(double &minY, double &maxY) const;
    bool scrollBoundsX(double &minX, double &maxX) const;
    void applyElasticTouchpadDelta(double screenDy);
    bool applyBoundedWheelDelta(double screenDy);
    bool applyBoundedDeltaX(double screenDx);
    void setOverscrollInternal(double screenPx);
    void clampToBoundsNow();
    void startTimer();
    void stopMotionTimersOnly();

    QPointer<QQuickItem> m_target;
    QPointer<QQuickItem> m_hitArea;
    QPointer<QQuickWindow> m_window;
    bool m_enabled = true;
    bool m_horizontalEnabled = false;
    qreal m_contentScale = 1.0;
    qreal m_touchpadGain = 2.8;
    qreal m_wheelStep = 120.0;
    bool m_debug = false;

    QTimer m_timer;
    QTimer m_releaseTimer;
    QElapsedTimer m_clock;
    QElapsedTimer m_frameTimer;

    QVector<VelocitySample> m_samples;
    QVector<VelocitySample> m_samplesX;
    bool m_sawScrollPhase = false;
    bool m_gestureActive = false;
    bool m_receivedNativeMomentum = false;
    bool m_coasting = false;
    bool m_springing = false;
    double m_velocityScreenPx = 0.0;   // Screen px/s (+ = content moves down / toward top)
    double m_velocityScreenPxX = 0.0;  // Screen px/s (+ = content moves right / toward left)
    double m_overscrollScreenPx = 0.0; // Screen px past boundary (+ = past top, - = past bottom)
};
