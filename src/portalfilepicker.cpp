// Portal FileChooser integration follows Omacut's PortalFilePicker
// (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QFileInfo>
#include <QMetaType>
#include <QUrl>

namespace {

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kFileChooserInterface = "org.freedesktop.portal.FileChooser";
constexpr auto kRequestInterface = "org.freedesktop.portal.Request";

struct PortalFilterPattern {
    uint type = 0; // 0 = glob pattern
    QString pattern;
};

struct PortalFilter {
    QString label;
    QList<PortalFilterPattern> patterns;
};

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterPattern &p) {
    arg.beginStructure();
    arg << p.type << p.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterPattern &p) {
    arg.beginStructure();
    arg >> p.type >> p.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &f) {
    arg.beginStructure();
    arg << f.label << f.patterns;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &f) {
    arg.beginStructure();
    arg >> f.label >> f.patterns;
    arg.endStructure();
    return arg;
}

void ensureFilterTypesRegistered() {
    static bool registered = false;
    if (!registered) {
        qDBusRegisterMetaType<PortalFilterPattern>();
        qDBusRegisterMetaType<QList<PortalFilterPattern>>();
        qDBusRegisterMetaType<PortalFilter>();
        qDBusRegisterMetaType<QList<PortalFilter>>();
        registered = true;
    }
}

QVariant makeFilterList(const QString &label, const QStringList &globs) {
    ensureFilterTypesRegistered();
    PortalFilter filter;
    filter.label = label;
    for (const QString &glob : globs)
        filter.patterns.push_back({0, glob});
    QList<PortalFilter> list{filter};
    return QVariant::fromValue(list);
}

} // namespace

Q_DECLARE_METATYPE(PortalFilterPattern)
Q_DECLARE_METATYPE(PortalFilter)

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    m_ownerWatcher.setConnection(QDBusConnection::sessionBus());
    m_ownerWatcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    m_ownerWatcher.addWatchedService(kPortalService);
    connect(&m_ownerWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &) {
                if (m_callback)
                    finish({}, tr("The desktop file dialog closed unexpectedly."));
            });

    m_timeout.setSingleShot(true);
    // Keep a generous timeout since users may browse folders for minutes, while
    // guarding against a hung portal call on initial open.
    m_timeout.setInterval(10 * 60 * 1000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        if (m_callback)
            finish({}, tr("The desktop file dialog timed out."));
    });
}

PortalFilePicker::~PortalFilePicker() {
    cancelPending();
}

void PortalFilePicker::openScript(const QString &title, const QString &filterLabel, Callback callback) {
    QVariantMap options;
    options["filters"] = makeFilterList(filterLabel, {"*.fountain", "*.txt", "*.md"});
    options["multiple"] = false;
    callChooser("OpenFile", title, options, std::move(callback));
}

void PortalFilePicker::saveScript(const QString &title, const QString &suggestedName,
                                  const QString &filterLabel, Callback callback) {
    QVariantMap options;
    options["current_name"] = suggestedName;
    options["filters"] = makeFilterList(filterLabel, {"*.fountain"});
    callChooser("SaveFile", title, options, std::move(callback));
}

void PortalFilePicker::exportPdf(const QString &title, const QString &suggestedName,
                                 const QString &filterLabel, Callback callback) {
    QVariantMap options;
    options["current_name"] = suggestedName;
    options["filters"] = makeFilterList(filterLabel, {"*.pdf"});
    callChooser("SaveFile", title, options, std::move(callback));
}

void PortalFilePicker::exportHwpx(const QString &title, const QString &suggestedName,
                                  const QString &filterLabel, Callback callback) {
    QVariantMap options;
    options["current_name"] = suggestedName;
    options["filters"] = makeFilterList(filterLabel, {"*.hwpx"});
    callChooser("SaveFile", title, options, std::move(callback));
}

void PortalFilePicker::callChooser(const QString &method, const QString &title,
                                   const QVariantMap &extraOptions, Callback callback) {
    cancelPending();

    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        if (callback)
            callback({}, tr("Cannot reach the desktop file dialog (D-Bus unavailable)."));
        return;
    }

    QString sender = bus.baseService();
    sender.remove(':');
    sender.replace('.', '_');
    const QString token = QString("kongmovie_%1_%2").arg(QCoreApplication::applicationPid()).arg(++m_counter);
    const QString expectedPath = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    m_callback = std::move(callback);
    m_requestPath = expectedPath;

    if (!bus.connect(kPortalService, expectedPath, kRequestInterface, "Response", this,
                     SLOT(onPortalResponse(uint,QVariantMap)))) {
        finish({}, tr("Could not listen for the desktop file dialog response."));
        return;
    }

    QVariantMap options = extraOptions;
    options["handle_token"] = token;

    QDBusMessage call = QDBusMessage::createMethodCall(kPortalService, kPortalPath, kFileChooserInterface, method);
    call << QString() << title << options;

    QDBusReply<QDBusObjectPath> reply = bus.call(call, QDBus::Block, 5000);
    if (!reply.isValid()) {
        finish({}, tr("Could not open the desktop file dialog: %1").arg(reply.error().message()));
        return;
    }

    const QString actualPath = reply.value().path();
    if (actualPath != m_requestPath) {
        bus.disconnect(kPortalService, m_requestPath, kRequestInterface, "Response", this,
                       SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath = actualPath;
        if (!bus.connect(kPortalService, m_requestPath, kRequestInterface, "Response", this,
                         SLOT(onPortalResponse(uint,QVariantMap)))) {
            finish({}, tr("Could not listen for the desktop file dialog response."));
            return;
        }
    }

    m_timeout.start();
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    if (!m_callback)
        return;
    if (response != 0) {
        finish({}, {});
        return;
    }
    const QStringList uris = results.value("uris").toStringList();
    if (uris.isEmpty()) {
        finish({}, {});
        return;
    }
    const QUrl url(uris.first());
    finish(url.isLocalFile() ? url.toLocalFile() : uris.first(), {});
}

void PortalFilePicker::finish(const QString &path, const QString &error) {
    m_timeout.stop();
    if (!m_requestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(kPortalService, m_requestPath, kRequestInterface, "Response",
                                                 this, SLOT(onPortalResponse(uint,QVariantMap)));
        m_requestPath.clear();
    }
    Callback cb = std::move(m_callback);
    m_callback = nullptr;
    if (cb)
        cb(path, error);
}

void PortalFilePicker::cancelPending() {
    m_timeout.stop();
    if (!m_requestPath.isEmpty()) {
        auto bus = QDBusConnection::sessionBus();
        bus.disconnect(kPortalService, m_requestPath, kRequestInterface, "Response", this,
                       SLOT(onPortalResponse(uint,QVariantMap)));
        QDBusMessage closeCall = QDBusMessage::createMethodCall(kPortalService, m_requestPath, kRequestInterface, "Close");
        bus.asyncCall(closeCall);
        m_requestPath.clear();
    }
    m_callback = nullptr;
}
