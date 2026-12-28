#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>

class QWheelEvent;

// Smooth, Chrome-like touchpad (1:1 tracking + Wayland kinetic coasting) and
// discrete mouse-wheel scrolling for Qt Quick Flickable / ListView items.
class SmoothScroller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(QQuickItem *hitArea READ hitArea WRITE setHitArea NOTIFY hitAreaChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(qreal contentScale READ contentScale WRITE setContentScale NOTIFY contentScaleChanged)
    Q_PROPERTY(qreal touchpadGain READ touchpadGain WRITE setTouchpadGain NOTIFY touchpadGainChanged)
    Q_PROPERTY(qreal wheelStep READ wheelStep WRITE setWheelStep NOTIFY wheelStepChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)

public:
    explicit SmoothScroller(QObject *parent = nullptr);
    ~SmoothScroller() override;

    QQuickItem *target() const { return m_target; }
    void setTarget(QQuickItem *item);

    QQuickItem *hitArea() const { return m_hitArea; }
    void setHitArea(QQuickItem *item);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    qreal contentScale() const { return m_contentScale; }
    void setContentScale(qreal scale);

    qreal touchpadGain() const { return m_touchpadGain; }
    void setTouchpadGain(qreal gain);

    qreal wheelStep() const { return m_wheelStep; }
    void setWheelStep(qreal step);

    bool isActive() const { return m_timer.isActive(); }

    Q_INVOKABLE void stop();

signals:
    void targetChanged();
    void hitAreaChanged();
    void enabledChanged();
    void contentScaleChanged();
    void touchpadGainChanged();
    void wheelStepChanged();
    void activeChanged();
    void userScrolled();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onTick();
    void attachToWindow(QQuickWindow *window);

private:
    bool hitTestTarget(const QPointF &scenePos) const;
    bool handleWheel(QWheelEvent *ev);
    bool applyScreenDelta(double screenDy);
    void startTimer();

    QPointer<QQuickItem> m_target;
    QPointer<QQuickItem> m_hitArea;
    QPointer<QQuickWindow> m_window;
    bool m_enabled = true;
    qreal m_contentScale = 1.0;
    qreal m_touchpadGain = 1.25;
    qreal m_wheelStep = 108.0;

    QTimer m_timer;
    QElapsedTimer m_frameTimer;
    QElapsedTimer m_sampleTimer;

    bool m_coasting = false;
    bool m_receivedNativeMomentum = false;
    bool m_lastSampleValid = false;
    double m_velocityScreenPx = 0.0; // Screen pixels per second (positive = scroll toward top)
    double m_wheelRemaining = 0.0;   // Remaining eased screen pixels for mouse wheel
};
