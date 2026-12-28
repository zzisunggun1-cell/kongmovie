#pragma once

#include "filepicker.h"

#include <QDBusObjectPath>
#include <QDBusServiceWatcher>
#include <QPointer>
#include <QTimer>

// Native file chooser backed by org.freedesktop.portal.FileChooser over D-Bus.
// Modeled after Omacut's PortalFilePicker (MIT, David Heinemeier Hansson):
// watches the portal service owner and handles timeouts so a vanished portal
// never leaves the dialog stuck.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void openScript(const QString &title, const QString &filterLabel, Callback callback) override;
    void saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;
    void exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                   Callback callback) override;
    void exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void callChooser(const QString &method, const QString &title, const QVariantMap &extraOptions,
                     Callback callback);
    void finish(const QString &path, const QString &error);
    void cancelPending();

    QString m_requestPath;
    Callback m_callback;
    QDBusServiceWatcher m_ownerWatcher;
    QTimer m_timeout;
    quint64 m_counter = 0;
};
