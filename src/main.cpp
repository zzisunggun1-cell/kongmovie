// kongmovie — screenplay writing app inspired by Final Draft, supporting both
// Hollywood and Korean film script formats with Fountain storage and PDF export.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <string>
#include <windows.h>
#endif

#include "backend.h"
#include "screenplayprinter.h"
#include "smoothscroller.h"
#include "theme.h"
#include "translator.h"

namespace {

bool shortcutMatches(QObject *shortcut, const QKeySequence &target) {
    auto matchesVariant = [&](const QVariant &v) {
        if (v.canConvert<QKeySequence>() && v.value<QKeySequence>() == target)
            return true;
        if (v.metaType().id() == QMetaType::Int) {
            const auto sk = static_cast<QKeySequence::StandardKey>(v.toInt());
            return QKeySequence::keyBindings(sk).contains(target);
        }
        return QKeySequence(v.toString()) == target;
    };
    if (matchesVariant(shortcut->property("sequence")))
        return true;
    const QVariantList seqs = shortcut->property("sequences").toList();
    for (const QVariant &v : seqs) {
        if (matchesVariant(v))
            return true;
    }
    return false;
}

class FileOpenFilter : public QObject {
public:
    explicit FileOpenFilter(Backend *backend, QObject *parent = nullptr)
        : QObject(parent), m_backend(backend) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::FileOpen) {
            const auto *openEv = static_cast<QFileOpenEvent *>(event);
            const QString path = openEv->file();
            if (m_backend && !path.isEmpty() && QFileInfo::exists(path))
                m_backend->loadFromFile(path);
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    Backend *m_backend = nullptr;
};

} // namespace

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("kongmovie");
    app.setApplicationVersion("1.0.0");

    // Matches the window to kongmovie.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("kongmovie");
    app.setWindowIcon(QIcon::fromTheme("kongmovie", QIcon(":/kongmovie.svg")));

    QQuickStyle::setStyle("Material");

    QCommandLineParser parser;
    parser.setApplicationDescription("Screenplay writer for Hollywood and Korean formats.");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption exportPdfOption("export-pdf", "Export the input screenplay directly to a PDF file.", "output");
    parser.addOption(exportPdfOption);
    QCommandLineOption exportHwpxOption("export-hwpx", "Export the input screenplay directly to an HWPX file.", "output");
    parser.addOption(exportHwpxOption);
    parser.addPositionalArgument("file", "Optional .fountain screenplay to open.");
    parser.process(app);

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    qmlRegisterType<ScreenplayPagePreview>("KongMovie", 1, 0, "ScreenplayPagePreview");
    qmlRegisterType<SmoothScroller>("KongMovie", 1, 0, "SmoothScroller");

    const auto defaultFormat = translator.language().startsWith("ko")
                                 ? Screenplay::FormatStyle::Korean
                                 : Screenplay::FormatStyle::Hollywood;
    Theme theme;
    Backend backend(nullptr, defaultFormat);
    FileOpenFilter fileOpenFilter(&backend);
    app.installEventFilter(&fileOpenFilter);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::refreshTranslations);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, &Backend::flushEditorViewState);

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty() && QFileInfo::exists(args.first())) {
        backend.loadFromFile(args.first());
    } else if (!parser.isSet(exportPdfOption) && !parser.isSet(exportHwpxOption)) {
        const QString last = backend.lastFilePath();
        if (!last.isEmpty() && QFileInfo::exists(last))
            backend.loadFromFile(last);
    }

    if (parser.isSet(exportPdfOption)) {
        if (args.isEmpty() || !QFileInfo::exists(args.first())) {
            fprintf(stderr, "kongmovie: input .fountain file required for --export-pdf\n");
            return 1;
        }
        return backend.exportPdfToFile(parser.value(exportPdfOption)) ? 0 : 1;
    }

    if (parser.isSet(exportHwpxOption)) {
        if (args.isEmpty() || !QFileInfo::exists(args.first())) {
            fprintf(stderr, "kongmovie: input .fountain file required for --export-hwpx\n");
            return 1;
        }
        return backend.exportHwpxToFile(parser.value(exportHwpxOption)) ? 0 : 1;
    }

    backend.startSpellChecker();

    QQmlApplicationEngine engine;
#ifdef Q_OS_WIN
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
#endif
    QStringList qmlErrors;
    QObject::connect(&engine, &QQmlEngine::warnings, &app, [&](const QList<QQmlError> &warnings) {
        for (const auto &w : warnings)
            qmlErrors << w.toString();
    });
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
#ifdef Q_OS_WIN
        if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
            const QString msg = qmlErrors.isEmpty()
                                    ? QStringLiteral("Failed to load KongMovie user interface (Main.qml).")
                                    : qmlErrors.join(QStringLiteral("\n"));
            const std::wstring wMsg = msg.toStdWString();
            MessageBoxW(nullptr, wMsg.c_str(), L"KongMovie", MB_OK | MB_ICONERROR);
        }
#endif
        return 1;
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && shortcutMatches(shortcut, key)) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS")
                            ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS")
                            : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
