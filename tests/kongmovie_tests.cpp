#include <cstdio>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QWheelEvent>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "hwpxexporter.h"
#include "screenplay.h"
#include "screenplayprinter.h"
#include "smoothscroller.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

#ifndef Q_OS_WIN
int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}
#endif

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

#ifndef Q_OS_WIN
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}
#endif

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeFilePicker : public FilePicker {
public:
    QString nextPath;
    QString nextError;

    void openScript(const QString &, const QString &, Callback callback) override {
        callback(nextPath, nextError);
    }
    void saveScript(const QString &, const QString &, const QString &, Callback callback) override {
        callback(nextPath, nextError);
    }
    void exportPdf(const QString &, const QString &, const QString &, Callback callback) override {
        callback(nextPath, nextError);
    }
    void exportHwpx(const QString &, const QString &, const QString &, Callback callback) override {
        callback(nextPath, nextError);
    }
};

} // namespace

class KongMovieTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_settingsDir.isValid());
        // Never touch the user's real config during tests (IniFormat works on both Linux and macOS).
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_settingsDir.path());
        QQuickStyle::setStyle("Material");
        qmlRegisterType<ScreenplayPagePreview>("KongMovie", 1, 0, "ScreenplayPagePreview");
        qmlRegisterType<SmoothScroller>("KongMovie", 1, 0, "SmoothScroller");
    }

    void defaultFontSizesFollowFormat() {
        QTemporaryDir cfgDir;
        Q_UNUSED(cfgDir);
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QCOMPARE(backend.fontSize(), 12);

        backend.setFormat(static_cast<int>(Screenplay::FormatStyle::Korean));
        QCOMPARE(backend.fontSize(), 10);

        backend.setFontSize(13);
        QCOMPARE(backend.fontSize(), 13);

        backend.setFormat(static_cast<int>(Screenplay::FormatStyle::Hollywood));
        QCOMPARE(backend.fontSize(), 12);

        backend.setFontSize(14);
        backend.resetFontSize();
        QCOMPARE(backend.fontSize(), 12);

        backend.setFormat(static_cast<int>(Screenplay::FormatStyle::Korean));
        QCOMPARE(backend.fontSize(), 13);
        backend.resetFontSize();
        QCOMPARE(backend.fontSize(), 10);
    }

    void dialogueTypingParenSwitchesToParenthetical() {
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        backend.updateBlockText(0, "INT. CAFE - DAY");
        backend.handleEnter(0, 15, "INT. CAFE - DAY");
        backend.setBlockType(1, static_cast<int>(Screenplay::BlockType::Character));
        backend.updateBlockText(1, "MINJI");
        backend.handleEnter(1, 5, "MINJI");
        QCOMPARE(backend.activeBlock(), 2);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));

        // Typing '(' at the start of an empty Dialogue block converts to Parenthetical.
        backend.updateBlockText(2, "(");
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Parenthetical));
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(2), BlockModel::TextRole).toString(),
                 QString("("));

        // Full-width '（' also converts and normalizes to '('.
        backend.handleEnter(2, 9, "(quietly)");
        QCOMPARE(backend.activeBlock(), 3);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));
        backend.updateBlockText(3, QString(QChar(0xFF08)));
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Parenthetical));
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(3), BlockModel::TextRole).toString(),
                 QString("("));

        // Editing an existing Dialogue block to contain '(' keeps it as Dialogue.
        backend.setActiveBlock(2);
        backend.setBlockType(2, static_cast<int>(Screenplay::BlockType::Dialogue));
        backend.updateBlockText(2, "Hello (softly)");
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));
    }

    void previewArrowKeysAndSmoothTouchpadScroll() {
        QTemporaryDir dir;
        const QString langFile = dir.filePath("language");
        QVERIFY(write(langFile, "en\n"));

        Translator translator(langFile);
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;

        QString script = "Title: Long Test\nAuthor: Tester\n\nFormat: hollywood\n\n";
        for (int i = 1; i <= 40; ++i) {
            script += QString("INT. LOCATION %1 - DAY\n\n"
                              "Action paragraph %1 describing a continuous movement down the corridor.\n\n"
                              "MINJI\nLine %1 spoken aloud in the hall.\n\n")
                          .arg(i);
        }
        const QString path = dir.filePath("scroll_test.fountain");
        QVERIFY(write(path, script.toUtf8()));

        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QVERIFY(backend.loadFromFile(path));
        QVERIFY(backend.previewPageCount() >= 4);

        QStringList warnings;
        QQmlApplicationEngine engine;
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError> &errs) {
            for (const auto &e : errs)
                warnings << e.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // 1. Touchpad scroll with kinetic coasting in the Editor.
        auto *blockList = item(window->contentItem(), "blockList");
        QVERIFY(blockList);
        QTest::qWait(30); // Let initial loadFromFile focus settle before testing user scroll.
        const QPointF editorCenter = blockList->mapToScene(QPointF(blockList->width() / 2, blockList->height() / 2));
        const double startY = blockList->property("contentY").toDouble();

        auto sendWheel = [&](const QPointF &pos, const QPoint &pixelDelta, const QPoint &angleDelta,
                             Qt::ScrollPhase phase) {
            QWheelEvent ev(pos, pos, pixelDelta, angleDelta, Qt::NoButton, Qt::NoModifier, phase, false);
            QCoreApplication::sendEvent(window, &ev);
        };

        auto *editorScroller = window->findChild<QObject *>("editorScroller");
        QVERIFY(editorScroller);

        // 1a. Touchpad: while fingers stay on the touchpad (ScrollUpdate without ScrollEnd),
        //     content tracks 1:1 and does NOT start kinetic coasting prematurely.
        sendWheel(editorCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollBegin);
        for (int i = 0; i < 4; ++i) {
            sendWheel(editorCenter, QPoint(0, -45), QPoint(0, -45), Qt::ScrollUpdate);
            QTest::qWait(10);
        }
        const double whileHoldingY = blockList->property("contentY").toDouble();
        QVERIFY2(whileHoldingY > startY + 400.0,
                 qPrintable(QString("Expected brisk touchpad scroll: start=%1 now=%2").arg(startY).arg(whileHoldingY)));
        QTest::qWait(70);
        QCOMPARE(editorScroller->property("active").toBool(), false);
        QCOMPARE(blockList->property("contentY").toDouble(), whileHoldingY);

        // 1b. Lifting fingers (including duplicate ScrollEnd for vertical+horizontal axes as on Wayland)
        //     launches kinetic glide, and placing two fingers back on the touchpad stops it immediately.
        for (int i = 0; i < 4; ++i) {
            sendWheel(editorCenter, QPoint(0, -45), QPoint(0, -45), Qt::ScrollUpdate);
            QTest::qWait(10);
        }
        const double beforeCoastY = blockList->property("contentY").toDouble();
        sendWheel(editorCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollEnd);
        sendWheel(editorCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollEnd);
        QTRY_VERIFY_WITH_TIMEOUT(blockList->property("contentY").toDouble() > beforeCoastY + 100.0, 500);
        QVERIFY(editorScroller->property("active").toBool());
        QMetaObject::invokeMethod(editorScroller, "cancelKineticScroll");
        QCOMPARE(editorScroller->property("active").toBool(), false);
        const double stoppedY = blockList->property("contentY").toDouble();
        QTest::qWait(60);
        QVERIFY(std::abs(blockList->property("contentY").toDouble() - stoppedY) < 1.0);

        // 1c. Physical mouse wheel: direct immediate step with ZERO inertia/coasting and ZERO overscroll
        //     (even on Wayland with non-zero pixelDelta or hi-res non-120 angleDelta).
        const double beforeMouseY = blockList->property("contentY").toDouble();
        sendWheel(editorCenter, QPoint(0, 15), QPoint(0, 120), Qt::NoScrollPhase);
        sendWheel(editorCenter, QPoint(0, 8), QPoint(0, 60), Qt::NoScrollPhase);
        const double afterMouseY = blockList->property("contentY").toDouble();
        QVERIFY(afterMouseY < beforeMouseY - 120.0);
        QCOMPARE(editorScroller->property("active").toBool(), false);
        QTest::qWait(60);
        QCOMPARE(blockList->property("contentY").toDouble(), afterMouseY);

        blockList->setProperty("contentY", blockList->property("originY"));
        sendWheel(editorCenter, QPoint(0, 15), QPoint(0, 120), Qt::NoScrollPhase);
        sendWheel(editorCenter, QPoint(0, 15), QPoint(0, 60), Qt::NoScrollPhase);
        QCOMPARE(editorScroller->property("active").toBool(), false);
        QVERIFY(blockList->property("contentY").toDouble() >= blockList->property("originY").toDouble() - 0.5);
        QCOMPARE(editorScroller->property("overscroll").toDouble(), 0.0);

        // Touchpad pulling past the top edge stretches contentItem elastically and springs back on release.
        auto *contentItem = blockList->property("contentItem").value<QQuickItem *>();
        QVERIFY(contentItem);
        const double restContentY = contentItem->mapToItem(blockList, QPointF(0, 0)).y();
        sendWheel(editorCenter, QPoint(0, 40), QPoint(0, 40), Qt::ScrollBegin);
        sendWheel(editorCenter, QPoint(0, 40), QPoint(0, 40), Qt::ScrollUpdate);
        QVERIFY2(editorScroller->property("overscroll").toDouble() > 15.0,
                 qPrintable(QString("Expected touchpad elastic overscroll, got %1")
                                .arg(editorScroller->property("overscroll").toDouble())));
        const double stretchedContentY = contentItem->mapToItem(blockList, QPointF(0, 0)).y();
        QVERIFY2(stretchedContentY > restContentY + 15.0,
                 qPrintable(QString("Expected visual elastic stretch: rest=%1 stretched=%2")
                                .arg(restContentY).arg(stretchedContentY)));
        sendWheel(editorCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollEnd);
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(editorScroller->property("overscroll").toDouble()) < 0.5, 900);
        QTRY_VERIFY_WITH_TIMEOUT(
            std::abs(contentItem->mapToItem(blockList, QPointF(0, 0)).y() + blockList->property("contentY").toDouble())
                < 1.5,
            900);

        // 2. Switch to Print Preview and test arrow-key page navigation.
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        auto *previewList = item(window->contentItem(), "previewList");
        QVERIFY(previewList);
        QTRY_COMPARE(window->property("mode").toInt(), 1);
        QTRY_VERIFY(previewList->height() > 100);
        QCOMPARE(window->property("previewPage").toInt(), 0);

        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(window->property("previewPage").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_COMPARE(window->property("previewPage").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(window->property("previewPage").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_COMPARE(window->property("previewPage").toInt(), 0);
        QTest::keyClick(window, Qt::Key_End);
        QTRY_COMPARE(window->property("previewPage").toInt(), backend.previewPageCount() - 1);
        QTest::keyClick(window, Qt::Key_Home);
        QTRY_COMPARE(window->property("previewPage").toInt(), 0);

        // 3. Touchpad scroll glides smoothly across pages in Print Preview and updates page indicator.
        const QPointF previewCenter = previewList->mapToScene(QPointF(previewList->width() / 2, previewList->height() / 2));
        QTRY_VERIFY(previewList->property("contentY").toDouble() <= previewList->property("originY").toDouble() + 2.0);

        sendWheel(previewCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollBegin);
        for (int i = 0; i < 6; ++i) {
            sendWheel(previewCenter, QPoint(0, -120), QPoint(0, -120), Qt::ScrollUpdate);
            QTest::qWait(12);
        }
        sendWheel(previewCenter, QPoint(0, 0), QPoint(0, 0), Qt::ScrollEnd);
        QTRY_VERIFY_WITH_TIMEOUT(window->property("previewPage").toInt() >= 1, 1000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void remembersAndResumesLastFile() {
        QTemporaryDir dir;
        const QString fileA = dir.filePath("a.fountain");
        QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("콩무비")));
        const QString fileB = dir.filePath(QStringLiteral("콩무비/테스트.fountain"));
        QVERIFY(write(fileA, "INT. ROOM A - DAY\n\nFirst.\n"));
        QVERIFY(write(fileB, "S#1. 방 (밤)\n\n두 번째.\n"));

        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QVERIFY(backend.saveToFile(fileA));
        QCOMPARE(backend.lastFilePath(), QFileInfo(fileA).absoluteFilePath());

        QVERIFY(backend.loadFromFile(fileB));
        QCOMPARE(backend.lastFilePath(), QFileInfo(fileB).absoluteFilePath());

        // Starting a fresh unsaved document preserves the last real file path,
        // and a fresh Backend instance reads the Korean path back cleanly.
        backend.newDocument();
        QCOMPARE(backend.lastFilePath(), QFileInfo(fileB).absoluteFilePath());
        Backend reopened(&picker, Screenplay::FormatStyle::Hollywood);
        QCOMPARE(reopened.lastFilePath(), QFileInfo(fileB).absoluteFilePath());
        QVERIFY(reopened.loadFromFile(reopened.lastFilePath()));
        QCOMPARE(reopened.fileName(), QStringLiteral("테스트.fountain"));
    }

    void blockModelExposesPageBreaksAndAutoScrolls() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;

        const auto hollywoodMetrics = ScreenplayPrinter::pageMetricsFor(Screenplay::FormatStyle::Hollywood);
        QCOMPARE(hollywoodMetrics.pagePt, QSizeF(595.28, 841.89));
        QCOMPARE(hollywoodMetrics.bodyWidthPt(), 432.0);

        QString script = "Format: hollywood\n\n";
        for (int i = 1; i <= 35; ++i) {
            script += QString("INT. LOCATION %1 - DAY\n\n"
                              "Rain pours steadily across the concrete platform while passengers hurry "
                              "past the glowing departure board toward the last express train.\n\n")
                          .arg(i);
        }
        const QString path = dir.filePath("long.fountain");
        QVERIFY(write(path, script.toUtf8()));

        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QVERIFY(backend.loadFromFile(path));
        QVERIFY(backend.pageCount() >= 2);

        int breakRow = -1;
        for (int i = 0; i < backend.blockModel()->rowCount(); ++i) {
            const QModelIndex idx = backend.blockModel()->index(i);
            const int pg = backend.blockModel()->data(idx, BlockModel::PageNumberRole).toInt();
            const bool starts = backend.blockModel()->data(idx, BlockModel::StartsPageRole).toBool();
            if (starts && pg == 2) {
                breakRow = i;
                break;
            }
        }
        QVERIFY2(breakRow > 0, "Expected a block marked as starting page 2");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *blockList = item(window->contentItem(), "blockList");
        QVERIFY(blockList);

        // Jump to the final block and verify the list scrolls down automatically.
        const int lastRow = backend.blockModel()->rowCount() - 1;
        backend.requestFocus(lastRow, -1);
        QTRY_VERIFY_WITH_TIMEOUT(blockList->property("contentY").toReal() > 100.0, 2000);

        QQuickItem *lastEditor = nullptr;
        QTRY_VERIFY((lastEditor = item(window->contentItem(), QString("editor_%1").arg(lastRow))) != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT([&]() {
            const QPointF p = lastEditor->mapToItem(blockList, QPointF(0, 0));
            return p.y() >= 0.0 && p.y() + lastEditor->height() <= blockList->height();
        }(), 2000);

        // Build a script that nearly fills Page 1, press Enter at the bottom,
        // and verify Final Draft behavior: immediate page break to Page 2
        // with the new page scrolled up near the top of the viewport.
        QString oneFullPage = "Format: hollywood\n\n";
        for (int i = 1; i <= 15; ++i) {
            oneFullPage += QString("Action line %1 filling the page steadily down toward the bottom margin.\n\n")
                               .arg(i);
        }
        const QString p1Path = dir.filePath("full_p1.fountain");
        QVERIFY(write(p1Path, oneFullPage.toUtf8()));
        QVERIFY(backend.loadFromFile(p1Path));
        QCOMPARE(backend.pageCount(), 1);
        const int endIdx = backend.blockModel()->rowCount() - 1;
        backend.requestFocus(endIdx, -1);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QQuickItem *endEditor = nullptr;
        QTRY_VERIFY((endEditor = item(window->contentItem(), QString("editor_%1").arg(endIdx))) != nullptr);
        QTRY_VERIFY(endEditor->property("activeFocus").toBool());
        // Add blocks until trailing Enter crosses onto Page 2.
        for (int step = 0; step < 20; ++step) {
            const int cur = backend.activeBlock();
            const int curPage = backend.blockModel()->data(backend.blockModel()->index(cur), BlockModel::PageNumberRole).toInt();
            if (curPage >= 2)
                break;
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(backend.activeBlock(), cur + 1);
            const int nextIdx = backend.activeBlock();
            const int nextPage = backend.blockModel()->data(backend.blockModel()->index(nextIdx), BlockModel::PageNumberRole).toInt();
            if (nextPage >= 2)
                break;
            QTest::keyClick(window, Qt::Key_A);
            QTest::keyClick(window, Qt::Key_B);
            QTest::keyClick(window, Qt::Key_C);
        }
        const int newPageRow = backend.activeBlock();
        const QModelIndex npIdx = backend.blockModel()->index(newPageRow);
        QCOMPARE(backend.blockModel()->data(npIdx, BlockModel::PageNumberRole).toInt(), 2);
        QVERIFY(backend.blockModel()->data(npIdx, BlockModel::StartsPageRole).toBool());

        QQuickItem *newPageEditor = nullptr;
        QTRY_VERIFY((newPageEditor = item(window->contentItem(), QString("editor_%1").arg(newPageRow))) != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT([&]() {
            const QPointF p = newPageEditor->mapToItem(blockList, QPointF(0, 0));
            return p.y() >= 0.0 && p.y() < blockList->height() * 0.35;
        }(), 2500);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void editorLineBreaksMatchPreviewExactly() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;

        const QString samplePath = dir.filePath("wrap.fountain");
        QVERIFY(write(samplePath,
                      "Format: hollywood\n\n"
                      "INT. VERY LONG SUBTERRANEAN TRANSIT PLATFORM AT MIDNIGHT - CONTINUOUS\n\n"
                      "Rain pours through the broken skylight and pools along the yellow warning "
                      "tiles while a distant announcer repeats the final departure warning over "
                      "the crackling speaker system.\n\n"
                      "DETECTIVE MARCUS REYNOLDS\n"
                      "(rubbing his temples, exhausted)\n"
                      "I have walked through forty-two different stations tonight looking for that "
                      "blue canvas bag, and you are telling me someone already put it on the last "
                      "express train heading south?\n\n"
                      "CUT TO:\n"));

        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QVERIFY(backend.loadFromFile(samplePath));
        backend.resetFontSize();
        QCOMPARE(backend.fontSize(), 12);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(100);

        auto editorLines = [](QQuickItem *editor) -> QStringList {
            auto *qtd = editor->property("textDocument").value<QQuickTextDocument *>();
            if (!qtd || !qtd->textDocument())
                return {};
            QStringList out;
            for (QTextBlock blk = qtd->textDocument()->begin(); blk.isValid(); blk = blk.next()) {
                QTextLayout *layout = blk.layout();
                if (!layout || layout->lineCount() == 0) {
                    out << blk.text();
                    continue;
                }
                for (int i = 0; i < layout->lineCount(); ++i) {
                    const QTextLine line = layout->lineAt(i);
                    out << blk.text().mid(line.textStart(), line.textLength());
                }
            }
            return out;
        };

        auto checkAllVisibleBlocks = [&](Screenplay::FormatStyle fmt) {
            const auto &blocks = backend.document().blocks;
            for (int i = 0; i < blocks.size(); ++i) {
                auto *ed = item(window->contentItem(), QString("editor_%1").arg(i));
                QVERIFY2(ed, qPrintable(QString("Missing editor_%1").arg(i)));
                const auto box = ScreenplayPrinter::blockBoxFor(fmt, blocks[i].type, backend.fontSize());
                const QString printerText = (fmt == Screenplay::FormatStyle::Hollywood
                                             && (blocks[i].type == Screenplay::BlockType::SceneHeading
                                                 || blocks[i].type == Screenplay::BlockType::Character
                                                 || blocks[i].type == Screenplay::BlockType::Transition))
                                                ? blocks[i].text.toUpper()
                                                : blocks[i].text;
                const QFont f = ScreenplayPrinter::resolveFont(fmt, box.fontPt, box.bold, box.italic);
                const QStringList expected = ScreenplayPrinter::wrappedLines(printerText, f, box.widthPt, box.align);
                QStringList actual = editorLines(ed);
                if (box.uppercase) {
                    for (QString &s : actual)
                        s = s.toUpper();
                }
                if (actual != expected) {
                    const QFont edFont = ed->property("font").value<QFont>();
                    auto *qtd = ed->property("textDocument").value<QQuickTextDocument *>();
                    qWarning() << "BLOCK" << i << "fmt" << static_cast<int>(fmt)
                               << "ed.width=" << ed->width()
                               << "doc.textWidth=" << (qtd && qtd->textDocument() ? qtd->textDocument()->textWidth() : -1)
                               << "doc.margin=" << (qtd && qtd->textDocument() ? qtd->textDocument()->documentMargin() : -1)
                               << "ed.font=" << edFont.family() << "px=" << edFont.pixelSize() << "pt=" << edFont.pointSizeF()
                               << "hint=" << edFont.hintingPreference()
                               << "exp.font=" << f.family() << "px=" << f.pixelSize() << "pt=" << f.pointSizeF()
                               << "box.widthPt=" << box.widthPt
                               << "fm.ed=" << QFontMetricsF(edFont).horizontalAdvance('M')
                               << "fm.exp=" << QFontMetricsF(f).horizontalAdvance('M');
                }
                QCOMPARE(actual, expected);
            }
        };

        checkAllVisibleBlocks(Screenplay::FormatStyle::Hollywood);

        // Now verify Korean format line wrapping parity too.
        const QString koPath = dir.filePath("wrap_ko.fountain");
        QVERIFY(write(koPath,
                      "Format: korean\n\n"
                      "S#1. 늦은 밤 비 내리는 시외버스 터미널 대합실 전경과 창밖 도로 (밤)\n\n"
                      "텅 빈 대합실 형광등이 깜빡거린다. 민수가 낡은 가죽 가방을 벤치 위에 올려놓고 한참 동안 출발 안내 전광판을 말없이 바라본다.\n\n"
                      "@민수\n"
                      "(잠시 숨을 고르며 조용하고 낮게)\n"
                      "어제까지만 해도 정말 괜찮을 거라고 생각했는데, 막상 이 시간에 여기 혼자 앉아 있으니까 이제는 어디로 가야 할지 전혀 모르겠어.\n"));
        QVERIFY(backend.loadFromFile(koPath));
        backend.resetFontSize();
        QCOMPARE(backend.fontSize(), 10);
        QTest::qWait(100);
        checkAllVisibleBlocks(Screenplay::FormatStyle::Korean);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void fountainRoundTripsHollywood() {
        const QString src =
            "Title: The First Bus\n"
            "Author: Alex Rivera\n"
            "Format: hollywood\n"
            "\n"
            "INT. BUS TERMINAL - DAWN\n"
            "\n"
            "Fluorescent lights hum.\n"
            "\n"
            "MINJI\n"
            "(quietly)\n"
            "Ready to go?\n"
            "\n"
            "CUT TO:\n";

        const auto doc = Screenplay::parseFountain(src);
        QCOMPARE(doc.format, Screenplay::FormatStyle::Hollywood);
        QCOMPARE(doc.titlePage.title, QString("The First Bus"));
        QCOMPARE(doc.titlePage.author, QString("Alex Rivera"));
        QCOMPARE(doc.blocks.size(), 6);
        QCOMPARE(doc.blocks[0].type, Screenplay::BlockType::SceneHeading);
        QCOMPARE(doc.blocks[1].type, Screenplay::BlockType::Action);
        QCOMPARE(doc.blocks[2].type, Screenplay::BlockType::Character);
        QCOMPARE(doc.blocks[3].type, Screenplay::BlockType::Parenthetical);
        QCOMPARE(doc.blocks[4].type, Screenplay::BlockType::Dialogue);
        QCOMPARE(doc.blocks[5].type, Screenplay::BlockType::Transition);

        const auto roundTripped = Screenplay::parseFountain(Screenplay::toFountain(doc));
        QCOMPARE(roundTripped.blocks, doc.blocks);
        QCOMPARE(roundTripped.titlePage, doc.titlePage);
        QCOMPARE(roundTripped.format, doc.format);
    }

    void fountainRoundTripsKoreanAndAutoDetects() {
        const QString src =
            "Title: 새벽 첫차\n"
            "Author: 홍길동\n"
            "\n"
            "S#1. 터미널 대합실 (새벽)\n"
            "\n"
            "민수가 창가를 본다.\n"
            "\n"
            "@민수\n"
            "(낮게)\n"
            "정말 가는 거지?\n"
            "\n"
            "암전.\n";

        const auto doc = Screenplay::parseFountain(src, Screenplay::FormatStyle::Hollywood);
        QCOMPARE(doc.format, Screenplay::FormatStyle::Korean);
        QCOMPARE(doc.blocks.size(), 6);
        QCOMPARE(doc.blocks[0].type, Screenplay::BlockType::SceneHeading);
        QCOMPARE(doc.blocks[2].type, Screenplay::BlockType::Character);
        QCOMPARE(doc.blocks[2].text, QString("민수"));
        QCOMPARE(doc.blocks[3].type, Screenplay::BlockType::Parenthetical);
        QCOMPARE(doc.blocks[4].type, Screenplay::BlockType::Dialogue);
        QCOMPARE(doc.blocks[5].type, Screenplay::BlockType::Transition);

        const QString serialized = Screenplay::toFountain(doc);
        QVERIFY(serialized.contains("@민수"));
        QVERIFY(serialized.contains("Format: korean"));

        const auto again = Screenplay::parseFountain(serialized);
        QCOMPARE(again.blocks, doc.blocks);
        QCOMPARE(again.format, Screenplay::FormatStyle::Korean);
    }

    void keyboardFlowSwitchesElementsAndUndoRestoresCleanState() {
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);
        QVERIFY(!backend.dirty());

        // Type scene heading, Enter -> Action
        backend.updateBlockText(0, "INT. CAFE - DAY");
        QVERIFY(backend.dirty());
        backend.handleEnter(0, 15, "INT. CAFE - DAY");
        QCOMPARE(backend.blockModel()->rowCount(), 2);
        QCOMPARE(backend.activeBlock(), 1);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Action));

        // Tab switches Action -> Character -> Parenthetical -> Dialogue
        backend.handleTab(1, false);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Character));
        backend.handleTab(1, false);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Parenthetical));
        backend.handleTab(1, false);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));

        // Empty Dialogue + Enter collapses back to Action
        backend.handleEnter(1, 0, "");
        QCOMPARE(backend.blockModel()->rowCount(), 2);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Action));

        // Save atomically, edit, then undo back to saved content -> clean again!
        QTemporaryDir dir;
        const QString savePath = dir.filePath("test.fountain");
        QVERIFY(backend.saveToFile(savePath));
        QVERIFY(!backend.dirty());

        backend.updateBlockText(1, "A cup clatters onto the saucer.");
        QVERIFY(backend.dirty());
        backend.undo();
        QVERIFY(!backend.dirty());
        QVERIFY(backend.canRedo());
        backend.redo();
        QVERIFY(backend.dirty());
    }

    void autocompleteSuggestsCharactersAndLocations() {
        QVector<Screenplay::Block> blocks{
            {Screenplay::BlockType::SceneHeading, "INT. COFFEE SHOP - DAY"},
            {Screenplay::BlockType::Action, "Rain taps the glass."},
            {Screenplay::BlockType::Character, "MINJI"},
            {Screenplay::BlockType::Dialogue, "Hi."},
            {Screenplay::BlockType::Character, "MINJI"},
            {Screenplay::BlockType::Dialogue, "Still here?"},
            {Screenplay::BlockType::Character, "DAN"},
            {Screenplay::BlockType::Dialogue, "Yes."},
        };

        const QStringList chars = Screenplay::suggestCharacters(blocks, "M");
        QCOMPARE(chars, QStringList{"MINJI"});

        // Character extension suggestions after space + '(' (e.g. O.S., V.O., CONT'D).
        const QStringList exts = Screenplay::suggestCharacters(blocks, "MINJI (");
        QVERIFY(exts.contains("MINJI (O.S.)"));
        QVERIFY(exts.contains("MINJI (V.O.)"));
        QVERIFY(exts.contains("MINJI (CONT'D)"));
        // Dot-insensitive filtering ("os" -> "O.S.", "vo" -> "V.O.").
        QCOMPARE(Screenplay::suggestCharacters(blocks, "성규 (os"), QStringList{"성규 (O.S.)"});
        QCOMPARE(Screenplay::suggestCharacters(blocks, "성규 (vo"), QStringList{"성규 (V.O.)"});
        // Closing ')' dismisses extension suggestions; no space before '(' does not trigger them.
        QVERIFY(Screenplay::suggestCharacters(blocks, "성규 (O.S.)").isEmpty());
        QVERIFY(!Screenplay::suggestCharacters(blocks, "MINJI(").contains("MINJI (O.S.)"));

        const QStringList locs = Screenplay::suggestLocations(blocks, "INT. COF", Screenplay::FormatStyle::Hollywood, 2);
        QCOMPARE(locs, QStringList{"INT. COFFEE SHOP"});

        const QStringList tods = Screenplay::suggestLocations(blocks, "S#2. 카페 (", Screenplay::FormatStyle::Korean, 2);
        QVERIFY(tods.contains("S#2. 카페 (낮)"));
        QVERIFY(tods.contains("S#2. 카페 (밤)"));

        const QStringList hwTrans = Screenplay::suggestTransitions(blocks, "", Screenplay::FormatStyle::Hollywood);
        QVERIFY(hwTrans.contains("CUT TO:"));
        QVERIFY(hwTrans.contains("FADE IN:"));
        QVERIFY(hwTrans.contains("FADE OUT."));
        QVERIFY(hwTrans.contains("DISSOLVE TO:"));

        const QStringList koTrans = Screenplay::suggestTransitions(blocks, "", Screenplay::FormatStyle::Korean);
        QVERIFY(koTrans.contains("CUT TO:"));
        QVERIFY(koTrans.contains("FADE IN:"));
        QVERIFY(koTrans.contains("FADE OUT."));
        QVERIFY(koTrans.contains("암전."));

        const QStringList fadeTrans = Screenplay::suggestTransitions(blocks, "fade", Screenplay::FormatStyle::Hollywood);
        QVERIFY(fadeTrans.contains("FADE IN:"));
        QVERIFY(fadeTrans.contains("FADE OUT."));
        QVERIFY(!fadeTrans.contains("CUT TO:"));
        QVERIFY(Screenplay::suggestTransitions(blocks, "FADE OUT.", Screenplay::FormatStyle::Hollywood).isEmpty());

        // Ensure FADE IN: round-trips cleanly as a Transition in Fountain.
        Screenplay::Document fadeDoc;
        fadeDoc.blocks = {{Screenplay::BlockType::Transition, "FADE IN:"}};
        const Screenplay::Document reparsed = Screenplay::parseFountain(Screenplay::toFountain(fadeDoc));
        QCOMPARE(reparsed.blocks.size(), 1);
        QCOMPARE(reparsed.blocks.first().type, Screenplay::BlockType::Transition);
        QCOMPARE(reparsed.blocks.first().text, QString("FADE IN:"));
    }

    void spellCheckerFlagsSuggestsAndAutoFixes() {
        QTemporaryDir dir;
        const QString koAff = dir.filePath("ko.aff");
        const QString koDic = dir.filePath("ko.dic");
        const QString enAff = dir.filePath("en.aff");
        const QString enDic = dir.filePath("en.dic");
        QVERIFY(write(koAff, "SET UTF-8\n"));
        QVERIFY(write(koDic, "3\n맞춤법\n화면을\n본다\n"));
        QVERIFY(write(enAff, "SET UTF-8\n"));
        QVERIFY(write(enDic, "3\nhello\nworld\ncoffee\n"));

        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        backend.spellChecker()->setUserDictionaryPath(dir.filePath("user.dic"));
        QVERIFY(backend.spellChecker()->loadDictionariesSync(koAff, koDic, enAff, enDic));
        QVERIFY(backend.spellCheckAvailable());
        QVERIFY(backend.spellCheckEnabled());

        const QString scriptPath = dir.filePath("spell.fountain");
        QVERIFY(write(scriptPath,
                      "Format: korean\n\n"
                      "S#1. 화면을 본다\n\n"
                      "경은이 경은입니다 경은이에요 경은이가 경은씨입니다 맟춤법 화면을 hello wrld 본다.\n\n"
                      "@경은\n"
                      "hello world\n\n"
                      "CUT TO:\n"));
        QVERIFY(backend.loadFromFile(scriptPath));

        // Character name + particles/copulas ("경은이", "경은입니다", "경은이에요", "경은이가", "경은씨입니다")
        // and Transition ("CUT TO:") are ignored; only "맟춤법" and "wrld" are flagged.
        QCOMPARE(backend.spellingErrorCount(), 2);

        const int typoOffset = backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole)
                                   .toString().indexOf("맟춤법");
        const QVariantMap koInfo = backend.spellInfoAt(1, typoOffset + 1);
        QVERIFY(koInfo.value("misspelled").toBool());
        QCOMPARE(koInfo.value("word").toString(), QString("맟춤법"));
        QVERIFY(koInfo.value("suggestions").toStringList().contains("맞춤법"));

        // Single-word replacement works and can be undone.
        backend.replaceSpellWord(1, koInfo.value("start").toInt(), koInfo.value("length").toInt(), "맞춤법");
        QCOMPARE(backend.spellingErrorCount(), 1);
        QVERIFY(backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole).toString().contains("맞춤법"));
        backend.undo();
        QCOMPARE(backend.spellingErrorCount(), 2);

        // Auto-fix corrects all misspelled words with suggestions in one undoable step.
        const int fixed = backend.autoFixAllSpelling();
        QCOMPARE(fixed, 2);
        QCOMPARE(backend.spellingErrorCount(), 0);
        const QString fixedLine = backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole).toString();
        QVERIFY(fixedLine.contains("맞춤법"));
        QVERIFY(fixedLine.contains("world"));
        backend.undo();
        QCOMPARE(backend.spellingErrorCount(), 2);

        // Add to user dictionary & ignore word clear errors cleanly.
        backend.addWordToDictionary("맟춤법");
        QCOMPARE(backend.spellingErrorCount(), 1);
        backend.ignoreSpellWord("wrld");
        QCOMPARE(backend.spellingErrorCount(), 0);

        // Disabling spellcheck hides errors; re-enable for subsequent tests.
        backend.setSpellCheckEnabled(false);
        QVERIFY(!backend.spellCheckEnabled());
        backend.setSpellCheckEnabled(true);

        // Kiwi spacing integration: detects missing spaces, preserves character names,
        // prioritizes spacing suggestion, and fixes automatically with Undo support.
        backend.spellChecker()->setSpacingHook([](const QString &input) {
            QString out = input;
            out.replace("할수있다", "할 수 있다");
            out.replace("안가도", "안 가도");
            return out;
        });
        const QString spacePath = dir.filePath("spacing.fountain");
        QVERIFY(write(spacePath,
                      "Format: korean\n\n"
                      "S#1. 화면을 본다\n\n"
                      "경은이 할수있다 안가도 본다.\n\n"
                      "@경은\n"
                      "화면을 본다.\n"));
        QVERIFY(backend.loadFromFile(spacePath));
        QCOMPARE(backend.spellingErrorCount(), 2);

        const int spaceOff = backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole)
                                 .toString().indexOf("할수있다");
        const QVariantMap spInfo = backend.spellInfoAt(1, spaceOff + 1);
        QVERIFY(spInfo.value("misspelled").toBool());
        QCOMPARE(spInfo.value("word").toString(), QString("할수있다"));
        QCOMPARE(spInfo.value("suggestions").toStringList().first(), QString("할 수 있다"));

        QCOMPARE(backend.autoFixAllSpelling(), 2);
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole).toString(),
                 QString("경은이 할 수 있다 안 가도 본다."));
        backend.undo();
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(1), BlockModel::TextRole).toString(),
                 QString("경은이 할수있다 안가도 본다."));
    }

    void sceneNavigatorReordersScenesAndCountsStats() {
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        QTemporaryDir dir;
        const QString path = dir.filePath("korean.fountain");
        QVERIFY(write(path,
                      "Title: 테스트\n"
                      "Format: korean\n"
                      "\n"
                      "S#1. 첫 장면 (낮)\n\n"
                      "지문 하나.\n\n"
                      "@민수\n"
                      "안녕!\n\n"
                      "S#2. 둘째 장면 (밤)\n\n"
                      "지문 둘.\n\n"
                      "@지연\n"
                      "반가워!\n"));
        QVERIFY(backend.loadFromFile(path));
        QCOMPARE(backend.sceneCount(), 2);
        QCOMPARE(backend.dialogueCount(), 2);
        QCOMPARE(backend.characterCount(), 2);
        QVERIFY(backend.pageCount() >= 1);
        QVERIFY(backend.estimatedMinutes() >= 1);

        // Switching between Korean and Hollywood keeps estimatedMinutes unified to Hollywood's calculation.
        QString longScript = "Format: korean\n\n";
        for (int i = 1; i <= 25; ++i) {
            longScript += QString("S#%1. 장소 %1 (낮)\n\n"
                                  "인물이 천천히 걸어 들어와 창밖을 바라본다.\n\n"
                                  "@민수\n(낮은 목소리로)\n대사 줄 %1입니다. 조금 더 길게 이어지는 대사입니다.\n\n")
                              .arg(i);
        }
        const QString longPath = dir.filePath("runtime_parity.fountain");
        QVERIFY(write(longPath, longScript.toUtf8()));
        Backend runtimeBackend(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(runtimeBackend.loadFromFile(longPath));
        QCOMPARE(runtimeBackend.format(), static_cast<int>(Screenplay::FormatStyle::Korean));
        const int koMinutes = runtimeBackend.estimatedMinutes();
        const int koPages = runtimeBackend.pageCount();
        runtimeBackend.setFormat(static_cast<int>(Screenplay::FormatStyle::Hollywood));
        const int hwMinutes = runtimeBackend.estimatedMinutes();
        const int hwPages = runtimeBackend.pageCount();
        QVERIFY(hwPages > koPages);
        QCOMPARE(koMinutes, hwMinutes);
        QCOMPARE(hwMinutes, hwPages);

        QVERIFY(backend.scenes()[0].toMap()["heading"].toString().contains("첫 장면"));
        backend.moveScene(1, -1);
        QVERIFY(backend.scenes()[0].toMap()["heading"].toString().contains("둘째 장면"));
        QVERIFY(backend.dirty());
    }

    void exportsValidPdfForBothFormats() {
        QTemporaryDir dir;
        Screenplay::Document koDoc = Screenplay::parseFountain(
            "Title: 새벽 첫차\nAuthor: 홍길동\nFormat: korean\n\n"
            "S#1. 시외버스터미널 (새벽)\n\n"
            "텅 빈 대합실.\n\n"
            "@민수\n(낮은 목소리로)\n정말 떠나는 거야?\n(잠시 침묵)\n알겠어.\n\n"
            "암전.\n");
        const auto koPaginated = ScreenplayPrinter::paginate(koDoc, 10.0);
        QVERIFY(koPaginated.pages.size() >= 2);
        bool sawPairedItalicParen = false;
        bool sawMidDialogueParen = false;
        for (const auto &it : koPaginated.pages[1].items) {
            if (it.pairedWithDialogue && it.pairedParenthetical == QStringLiteral("(낮은 목소리로)")
                && it.text == QStringLiteral("정말 떠나는 거야?")) {
                sawPairedItalicParen = true;
            }
            if (!it.pairedWithDialogue && it.type == Screenplay::BlockType::Parenthetical
                && it.text == QStringLiteral("(잠시 침묵)")) {
                sawMidDialogueParen = true;
            }
        }
        QVERIFY(sawPairedItalicParen);
        QVERIFY(sawMidDialogueParen);
        QVERIFY(ScreenplayPrinter::blockBoxFor(Screenplay::FormatStyle::Korean,
                                               Screenplay::BlockType::Parenthetical, 10.0).italic);
        const QString koPdf = dir.filePath("ko.pdf");
        QString err;
        QVERIFY2(ScreenplayPrinter::exportPdf(koDoc, koPdf, &err), qPrintable(err));
        QFile fk(koPdf);
        QVERIFY(fk.open(QIODevice::ReadOnly));
        const QByteArray koBytes = fk.readAll();
        QVERIFY(koBytes.startsWith("%PDF-"));
        QVERIFY(koBytes.size() > 1500);

        Screenplay::Document usDoc = Screenplay::parseFountain(
            "Title: The First Bus\nAuthor: Alex\nFormat: hollywood\n\n"
            "INT. BUS TERMINAL - DAWN\n\n"
            "Lights hum.\n\n"
            "MINJI\n(quietly)\nReady?\n\n"
            "CUT TO:\n");
        const QString usPdf = dir.filePath("us.pdf");
        QVERIFY2(ScreenplayPrinter::exportPdf(usDoc, usPdf, &err), qPrintable(err));
        QFile fu(usPdf);
        QVERIFY(fu.open(QIODevice::ReadOnly));
        const QByteArray usBytes = fu.readAll();
        QVERIFY(usBytes.startsWith("%PDF-"));
        QVERIFY(usBytes.size() > 1500);
    }

    void exportsValidHwpxForBothFormats() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        const QString koFountain = dir.filePath("ko.fountain");
        QVERIFY(write(koFountain,
                      "Title: 새벽 첫차\n"
                      "Credit: 각본\n"
                      "Author: 홍길동\n"
                      "Format: korean\n\n"
                      "S#1. 터미널 대합실 (새벽)\n\n"
                      "형광등이 깜빡거린다.\n\n"
                      "@민수\n"
                      "(낮게)\n"
                      "이제 출발해요.\n\n"
                      "CUT TO:\n"));
        QVERIFY(backend.loadFromFile(koFountain));
        backend.resetFontSize();
        backend.setPageNumberFromFirst(true);

        const QString koHwpxPath = dir.filePath("ko.hwpx");
        QVERIFY(backend.exportHwpxToFile(koHwpxPath));
        QFile koHwpx(koHwpxPath);
        QVERIFY(koHwpx.open(QIODevice::ReadOnly));
        const QByteArray bytes = koHwpx.readAll();
        // Standard PKZIP header with `mimetype` stored uncompressed as entry 0.
        QVERIFY(bytes.startsWith("PK\x03\x04"));
        QCOMPARE(bytes.mid(30, 8), QByteArray("mimetype"));
        QCOMPARE(bytes.mid(38, 19), QByteArray("application/hwp+zip"));
        QVERIFY(bytes.contains("Contents/header.xml"));
        QVERIFY(bytes.contains("Contents/section0.xml"));
        QVERIFY(bytes.contains("Contents/content.hpf"));
        QVERIFY(bytes.contains("version.xml"));

        // Verify Korean HWPX pairs Character + inline Parenthetical + Dialogue in
        // a single hanging-indent paragraph with tab stop (matching Korean PDF 1:1).
        QProcess unzipCheck;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PYTHONUTF8", "1");
        unzipCheck.setProcessEnvironment(env);
        unzipCheck.start("python3", {"-c",
                                     "import sys, unicodedata, zipfile, xml.etree.ElementTree as ET\n"
                                     "N = lambda s: unicodedata.normalize('NFC', s)\n"
                                     "with zipfile.ZipFile(sys.argv[1]) as z:\n"
                                     "  assert z.testzip() is None\n"
                                     "  hdr = z.read('Contents/header.xml').decode('utf-8')\n"
                                     "  sec = z.read('Contents/section0.xml').decode('utf-8')\n"
                                     "  ET.fromstring(hdr); ET.fromstring(sec)\n"
                                     "  assert N('face=\"함초롬바탕\"') in hdr and N('face=\"함초롬돋움\"') in hdr\n"
                                     "  assert 'charPr id=\"1\" height=\"1000\"' in hdr\n"
                                     "  c5 = hdr.split('charPr id=\"5\"')[1].split('</hh:charPr>')[0]\n"
                                     "  assert 'hangul=\"1\"' in c5\n"
                                     "  assert 'tabPr id=\"1\"' in hdr and 'value=\"-10400\"' in hdr\n"
                                     "  p9 = hdr.split('paraPr id=\"9\"')[1].split('</hh:paraPr>')[0]\n"
                                     "  assert '<hc:intent value=\"-10400\"' in p9 and '<hc:left value=\"0\"' in p9\n"
                                     "  assert 'lineSpacing type=\"PERCENT\" value=\"160\"' in p9\n"
                                     "  assert 'paraPrIDRef=\"9\"' in sec\n"
                                     "  # Title page hides page number; body starts fresh page numbering at 1.\n"
                                     "  title_p = sec.split('<hp:p ')[1].split('</hp:p>')[0]\n"
                                     "  assert 'hideFirstPageNum=\"1\"' in title_p and '<hp:pageHiding' in title_p\n"
                                     "  assert '<hp:pageNum' not in title_p\n"
                                     "  body_p = sec.split('pageBreak=\"1\"')[1].split('</hp:p>')[0]\n"
                                     "  assert '<hp:newNum num=\"1\" numType=\"PAGE\"/>' in body_p and '<hp:pageNum' in body_p\n"
                                     "  p = sec.split('paraPrIDRef=\"9\"')[1].split('</hp:p>')[0]\n"
                                     "  assert N('민수<hp:tab') in p and N('(낮게)') in p and N('이제 출발해요.') in p\n",
                                     koHwpxPath});
        QVERIFY(unzipCheck.waitForFinished(5000));
        QVERIFY2(unzipCheck.exitCode() == 0,
                 qPrintable(QString("python3 exit=%1 stderr=%2 stdout=%3")
                                .arg(unzipCheck.exitCode())
                                .arg(QString::fromUtf8(unzipCheck.readAllStandardError()))
                                .arg(QString::fromUtf8(unzipCheck.readAllStandardOutput()))));

        // Hollywood format export also succeeds via dialog picker & appends .hwpx.
        backend.setFormat(static_cast<int>(Screenplay::FormatStyle::Hollywood));
        picker.nextPath = dir.filePath("hollywood_out");
        backend.exportHwpxWithDialog();
        QVERIFY(QFileInfo::exists(dir.filePath("hollywood_out.hwpx")));
    }

    void corkboardNotesPersistPerScript() {
        QTemporaryDir dir;
        const QString scriptPath = dir.filePath("board_test.fountain");
        QVERIFY(write(scriptPath, "Format: korean\n\nS#1. 거실 (낮)\n\n지문.\n"));

        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(backend.loadFromFile(scriptPath));
        QCOMPARE(backend.noteCount(), 0);

        const QString id = backend.addNote(80.0, 120.0);
        QCOMPARE(backend.noteCount(), 1);
        backend.updateNoteText(id, "1막 아이디어", "엔딩 복선 심기");
        backend.moveNote(id, 140.0, 90.0);
        backend.resizeNote(id, 240.0, 180.0);
        backend.setNoteColor(id, "#FFD1DC");

        // Sidecar JSON is written next to the .fountain file and reloads cleanly.
        QVERIFY(QFileInfo::exists(scriptPath + ".notes.json"));

        Backend reloaded(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(reloaded.loadFromFile(scriptPath));
        QCOMPARE(reloaded.noteCount(), 1);
        const QModelIndex idx = reloaded.noteModel()->index(0);
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::TitleRole).toString(), QString("1막 아이디어"));
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::BodyRole).toString(), QString("엔딩 복선 심기"));
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::XRole).toDouble(), 140.0);
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::YRole).toDouble(), 90.0);
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::WidthRole).toDouble(), 240.0);
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::HeightRole).toDouble(), 180.0);
        QCOMPARE(reloaded.noteModel()->data(idx, NoteModel::ColorRole).toString(), QString("#FFD1DC"));

        // Deleting the last note cleans up the empty sidecar file.
        reloaded.removeNote(reloaded.noteModel()->data(idx, NoteModel::IdRole).toString());
        QCOMPARE(reloaded.noteCount(), 0);
        QVERIFY(!QFileInfo::exists(scriptPath + ".notes.json"));

        // Smart corkboard placement: no overlap, vertical alignment + same color below,
        // distinct color beside for new columns.
        reloaded.addNote(120.0, 40.0); // Note 0 (column 1, yellow)
        reloaded.addNote(135.0, 220.0); // Note 1 (below Note 0 -> aligned X, same color)
        reloaded.addNote(290.0, 80.0); // Note 2 (beside Note 0 -> non-overlapping X, different color)
        reloaded.addNote(300.0, 240.0); // Note 3 (below Note 2 -> aligned with Note 2, same color as Note 2)
        QCOMPARE(reloaded.noteCount(), 4);
        auto noteRect = [&](int r) {
            const QModelIndex i = reloaded.noteModel()->index(r);
            return QRectF(reloaded.noteModel()->data(i, NoteModel::XRole).toDouble(),
                          reloaded.noteModel()->data(i, NoteModel::YRole).toDouble(),
                          reloaded.noteModel()->data(i, NoteModel::WidthRole).toDouble(),
                          reloaded.noteModel()->data(i, NoteModel::HeightRole).toDouble());
        };
        auto noteColor = [&](int r) {
            return reloaded.noteModel()->data(reloaded.noteModel()->index(r), NoteModel::ColorRole).toString();
        };
        const QRectF r0 = noteRect(0), r1 = noteRect(1), r2 = noteRect(2), r3 = noteRect(3);
        QCOMPARE(r0.width(), 200.0);
        // Below: aligned X, placed cleanly beneath, same color.
        QCOMPARE(r1.x(), r0.x());
        QVERIFY(r1.y() >= r0.bottom() + 15.0);
        QCOMPARE(noteColor(1), noteColor(0));
        // Beside: non-overlapping X, aligned top row, different color.
        QVERIFY(r2.x() >= r0.right() + 15.0);
        QCOMPARE(r2.y(), r0.y());
        QVERIFY(noteColor(2) != noteColor(0));
        // Below Note 2: aligned with Note 2, same color as Note 2.
        QCOMPARE(r3.x(), r2.x());
        QVERIFY(r3.y() >= r2.bottom() + 15.0);
        QCOMPARE(noteColor(3), noteColor(2));
        // Pairwise zero overlap across all 4 notes.
        const QVector<QRectF> rects{r0, r1, r2, r3};
        for (int a = 0; a < rects.size(); ++a)
            for (int b = a + 1; b < rects.size(); ++b)
                QVERIFY(!rects[a].intersects(rects[b]));

        // Growing Note 0 taller automatically pushes lower notes in the same column
        // downward while leaving adjacent columns untouched.
        const QString id0 = reloaded.noteModel()->data(reloaded.noteModel()->index(0), NoteModel::IdRole).toString();
        const QString id4 = reloaded.addNote(r1.center().x(), r1.bottom() + 40.0); // 3rd note in column 1
        Q_UNUSED(id4);
        const double col2YBefore = noteRect(2).y();
        reloaded.resizeNote(id0, 200.0, 260.0);
        const QRectF g0 = noteRect(0), g1 = noteRect(1), g2 = noteRect(2), g4 = noteRect(4);
        QCOMPARE(g0.height(), 260.0);
        QVERIFY(g1.y() >= g0.bottom() + 15.0);
        QVERIFY(g4.y() >= g1.bottom() + 15.0);
        QCOMPARE(g2.y(), col2YBefore); // Column 2 stays put.

        // Workspace layout (sidebar & corkboard open state + split width) persists across launches.
        QCOMPARE(backend.showNavigator(), true);
        QCOMPARE(backend.showCorkboard(), false);
        QCOMPARE(backend.corkboardWidth(), 0);
        backend.setShowNavigator(false);
        backend.setShowCorkboard(true);
        backend.setCorkboardWidth(440);

        Backend restoredLayout(&picker, Screenplay::FormatStyle::Korean);
        QCOMPARE(restoredLayout.showNavigator(), false);
        QCOMPARE(restoredLayout.showCorkboard(), true);
        QCOMPARE(restoredLayout.corkboardWidth(), 440);

        // Reset layout settings back to defaults so subsequent UI tests start cleanly.
        restoredLayout.setShowNavigator(true);
        restoredLayout.setShowCorkboard(false);
        restoredLayout.setCorkboardWidth(0);

        // Synopsis & structured Character Profile cards persist in order in sidecar JSON.
        const QVariantList profiles{
            QVariantMap{{"name", "경은"}, {"role", "24세 · 촬영감독"}, {"bio", "진실을 쫓는 인물"}},
            QVariantMap{{"name", "성규"}, {"role", "30대 · 대표"}, {"bio", "비밀을 감춘 연출자"}},
        };
        backend.setSynopsisAndCharacters("폐건물에서 시작되는 미스터리.", profiles);
        Backend reloadedSyn(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(reloadedSyn.loadFromFile(scriptPath));
        QCOMPARE(reloadedSyn.synopsis(), QString("폐건물에서 시작되는 미스터리."));
        QCOMPARE(reloadedSyn.characterProfiles().size(), 2);
        QCOMPARE(reloadedSyn.characterProfiles()[0].toMap().value("name").toString(), QString("경은"));
        QCOMPARE(reloadedSyn.characterProfiles()[1].toMap().value("name").toString(), QString("성규"));
    }

    void synopsisAppearsAfterTitlePageInPreviewAndExports() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        backend.setTitlePage("밤의 그림자", "각본", "홍길동", "2026-12-29", "contact@example.com");
        backend.updateBlockText(0, "S#1. 폐건물 복도 (밤)");
        backend.addBlockAfter(0, static_cast<int>(Screenplay::BlockType::Action));
        backend.updateBlockText(1, "차가운 바람이 복도를 스친다.");

        // Before adding a synopsis: [Title Page, Body Page 1].
        QCOMPARE(backend.previewPageCount(), 2);
        QCOMPARE(backend.pageCount(), 1);

        const QVariantList profiles{
            QVariantMap{{"name", "경은"}, {"role", "24세 · 촬영감독"}, {"bio", "진실을 끝까지 추적하는 인물"}},
            QVariantMap{{"name", "성규"}, {"role", "30대 · 대표"}, {"bio", "비밀을 감춘 연출자"}},
        };
        backend.setSynopsisAndCharacters("오래된 필름에서 시작되는 미스터리.\n\n두 인물이 폐건물에서 재회한다.", profiles);

        // Verify both Korean and Hollywood formats place the Synopsis page right after Title Page,
        // keep body page count at 1, and render ink cleanly.
        for (int fmt : {static_cast<int>(Screenplay::FormatStyle::Korean),
                        static_cast<int>(Screenplay::FormatStyle::Hollywood)}) {
            backend.setFormat(fmt);
            const auto &paginated = backend.paginated();
            QCOMPARE(paginated.pages.size(), 3);
            QVERIFY(paginated.pages[0].isTitlePage);
            QCOMPARE(paginated.pages[0].pageNumber, 0);
            QVERIFY(paginated.pages[1].isSynopsisPage);
            QCOMPARE(paginated.pages[1].pageNumber, 0);
            QVERIFY(!paginated.pages[2].isTitlePage && !paginated.pages[2].isSynopsisPage);
            QCOMPARE(paginated.pages[2].pageNumber, 1);
            QCOMPARE(backend.pageCount(), 1);

            const auto &synItems = paginated.pages[1].synopsisItems;
            QVERIFY(synItems.size() >= 6);
            QCOMPARE(synItems[0].kind, ScreenplayPrinter::SynopsisItemKind::MainTitle);
            QCOMPARE(synItems[0].text, QString("시놉시스"));
            QCOMPARE(synItems[1].kind, ScreenplayPrinter::SynopsisItemKind::SectionHeading);
            QCOMPARE(synItems[1].text, QString("줄거리"));

            bool foundCharactersHeading = false;
            int charEntryCount = 0;
            for (const auto &si : synItems) {
                if (si.kind == ScreenplayPrinter::SynopsisItemKind::SectionHeading && si.text == QString("등장인물"))
                    foundCharactersHeading = true;
                if (si.kind == ScreenplayPrinter::SynopsisItemKind::CharacterEntry)
                    ++charEntryCount;
            }
            QVERIFY(foundCharactersHeading);
            QCOMPARE(charEntryCount, 2);

            // Render the synopsis page to an image and confirm visible dark ink.
            QImage img(595, 842, QImage::Format_ARGB32);
            img.fill(Qt::white);
            QPainter painter(&img);
            ScreenplayPrinter::paintPage(&painter, paginated, 1, QRectF(0, 0, img.width(), img.height()), false);
            painter.end();
            int darkPixels = 0;
            for (int y = 0; y < img.height(); y += 2) {
                for (int x = 0; x < img.width(); x += 2) {
                    if (qGray(img.pixel(x, y)) < 180)
                        ++darkPixels;
                }
            }
            QVERIFY2(darkPixels > 400, qPrintable(QString("Expected synopsis ink, got %1").arg(darkPixels)));

            // PDF and HWPX export both succeed with synopsis content.
            const QString tag = (fmt == static_cast<int>(Screenplay::FormatStyle::Korean)) ? "ko" : "hw";
            const QString pdfPath = dir.filePath("synopsis_" + tag + ".pdf");
            const QString hwpxPath = dir.filePath("synopsis_" + tag + ".hwpx");
            QVERIFY(backend.exportPdfToFile(pdfPath));
            QVERIFY(QFileInfo(pdfPath).size() > 1500);
            QVERIFY(backend.exportHwpxToFile(hwpxPath));
            QVERIFY(QFileInfo(hwpxPath).size() > 1500);
        }
    }

    void findReplaceAndAutoSaveWork() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Korean);
        backend.updateBlockText(0, "S#1. 민지의 작업실 (밤)");
        backend.addBlockAfter(0, static_cast<int>(Screenplay::BlockType::Action));
        backend.updateBlockText(1, "민지가 창밖을 바라본다. Minji sighs.");
        backend.addBlockAfter(1, static_cast<int>(Screenplay::BlockType::Character));
        backend.updateBlockText(2, "민지");
        backend.addBlockAfter(2, static_cast<int>(Screenplay::BlockType::Dialogue));
        backend.updateBlockText(3, "오늘 안에 끝내야 해.");

        // Search finds all occurrences across blocks and cycles forward/backward cleanly.
        backend.setActiveBlock(0);
        backend.setFindQuery("민지");
        QCOMPARE(backend.findMatchCount(), 3);
        QCOMPARE(backend.findCurrentIndex(), 0);
        QCOMPARE(backend.findActiveBlock(), 0);
        backend.findNext();
        QCOMPARE(backend.findCurrentIndex(), 1);
        QCOMPARE(backend.findActiveBlock(), 1);
        backend.findNext();
        QCOMPARE(backend.findCurrentIndex(), 2);
        QCOMPARE(backend.findActiveBlock(), 2);
        backend.findNext();
        QCOMPARE(backend.findCurrentIndex(), 0); // wraps around
        backend.findPrevious();
        QCOMPARE(backend.findCurrentIndex(), 2);

        // Case-sensitivity toggle works cleanly for Latin text.
        backend.setFindQuery("minji");
        QCOMPARE(backend.findMatchCount(), 1);
        backend.setFindCaseSensitive(true);
        QCOMPARE(backend.findMatchCount(), 0);
        backend.setFindCaseSensitive(false);
        QCOMPARE(backend.findMatchCount(), 1);

        // Replace current advances past replacement without looping even if replacement contains query.
        backend.setActiveBlock(0);
        backend.setFindQuery("민지");
        QCOMPARE(backend.findMatchCount(), 3);
        QVERIFY(backend.replaceCurrent("강민지"));
        QCOMPARE(backend.blockModel()->blocks()[0].text, QString("S#1. 강민지의 작업실 (밤)"));
        QCOMPARE(backend.findActiveBlock(), 1);

        // Replace all updates every remaining match in one undoable snapshot.
        backend.setFindQuery("민지");
        const int replaced = backend.replaceAll("서연");
        QCOMPARE(replaced, 3);
        QCOMPARE(backend.blockModel()->blocks()[0].text, QString("S#1. 강서연의 작업실 (밤)"));
        QCOMPARE(backend.blockModel()->blocks()[1].text, QString("서연가 창밖을 바라본다. Minji sighs."));
        QCOMPARE(backend.blockModel()->blocks()[2].text, QString("서연"));
        backend.undo();
        QCOMPARE(backend.blockModel()->blocks()[2].text, QString("민지"));
        backend.clearFind();
        QCOMPARE(backend.findMatchCount(), 0);

        // Auto-save: never saves while untitled; automatically saves after debounce once filePath exists.
        backend.setAutoSaveIntervalMs(40);
        backend.setAutoSaveEnabled(true);
        QVERIFY(backend.dirty());
        QTest::qWait(80);
        QVERIFY(backend.dirty()); // still untitled -> not auto-saved

        const QString path = dir.filePath("autosave_script.fountain");
        QVERIFY(backend.saveToFile(path));
        QVERIFY(!backend.dirty());

        backend.updateBlockText(3, "자동 저장 테스트 대사입니다.");
        QVERIFY(backend.dirty());
        QTRY_VERIFY(!backend.dirty());
        QVERIFY(backend.statusMessage().contains("Auto-saved"));

        {
            QFile savedFile(path);
            QVERIFY(savedFile.open(QIODevice::ReadOnly | QIODevice::Text));
            QVERIFY(QString::fromUtf8(savedFile.readAll()).contains("자동 저장 테스트 대사입니다."));
        }

        // Disabling auto-save prevents automatic disk writes and persists in settings.
        backend.setAutoSaveEnabled(false);
        backend.updateBlockText(3, "자동 저장 꺼짐 상태 수정");
        QVERIFY(backend.dirty());
        QTest::qWait(90);
        QVERIFY(backend.dirty());

        // Restore default auto-save = true for subsequent tests.
        backend.setAutoSaveEnabled(true);
        QTRY_VERIFY(!backend.dirty());
    }

    void restoresEditorCursorAndScrollPositionOnReopen() {
        QTemporaryDir dir;
        const QString path = dir.filePath("resume_view_state.fountain");
        QString fountain;
        for (int s = 1; s <= 18; ++s) {
            fountain += QString("S#%1. 장소 %1 (밤)\n\n").arg(s);
            fountain += QString("장면 %1의 지문 내용이 이어집니다. 인물이 천천히 걸어 들어온다.\n\n").arg(s);
        }
        QVERIFY(write(path, fountain.toUtf8()));

        // Session 1: open script, record cursor on block 24 (pos 7) while scrolled down to block 20.
        FakeFilePicker picker;
        Backend session1(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(session1.loadFromFile(path));
        QVERIFY(session1.blockModel()->rowCount() >= 30);
        session1.updateEditorViewState(24, 7, 20, -12.0);
        session1.flushEditorViewState();

        // Session 2: cold restart (loadFromFile before loading QML, matching main.cpp).
        Translator translator(dir.path() + "/language");
        Theme theme(dir.path());
        Backend session2(&picker, Screenplay::FormatStyle::Korean);
        QVERIFY(session2.loadFromFile(path));
        QCOMPARE(session2.savedCursorBlock(), 24);
        QCOMPARE(session2.savedCursorPos(), 7);
        QCOMPARE(session2.savedTopBlock(), 20);
        QCOMPARE(session2.activeBlock(), 24);

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &session2);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *blockList = item(window->contentItem(), "blockList");
        QVERIFY(blockList);
        QTRY_VERIFY(blockList->property("contentY").toDouble() > 300.0);
        QQuickItem *editor24 = nullptr;
        QTRY_VERIFY((editor24 = item(window->contentItem(), "editor_24")) != nullptr);
        QTRY_VERIFY(editor24->property("activeFocus").toBool());
        QTRY_COMPARE(editor24->property("cursorPosition").toInt(), 7);
    }

    void fakePickerReportsErrorsAndLoadsFiles() {
        QTemporaryDir dir;
        const QString path = dir.filePath("sample.fountain");
        QVERIFY(write(path, "INT. ROOM - DAY\n\nHello.\n"));

        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);

        picker.nextError = "Portal vanished";
        backend.openWithDialog();
        QVERIFY(backend.statusIsError());
        QCOMPARE(backend.statusMessage(), QString("Portal vanished"));

        picker.nextError.clear();
        picker.nextPath = path;
        backend.openWithDialog();
        QVERIFY(!backend.statusIsError());
        QCOMPARE(backend.fileName(), QString("sample.fountain"));
        QCOMPARE(backend.sceneCount(), 1);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeModeOverridesAndPersists() {
        QSettings settings("kongmovie", "kongmovie");
        settings.remove("themeMode");
        settings.sync();

        QTemporaryDir darkDir;
        QVERIFY(QDir(darkDir.path()).mkpath("theme"));
        QVERIFY(write(darkDir.filePath("theme/colors.toml"),
                      "mode = \"dark\"\n"
                      "accent = \"#ff8800\"\n"
                      "background = \"#101014\"\n"
                      "foreground = \"#eeeeee\"\n"));

        Theme theme(darkDir.path());
        QCOMPARE(theme.themeMode(), static_cast<int>(Theme::SystemMode));
        QVERIFY(!theme.light());
        QCOMPARE(theme.background(), QColor("#101014"));

        // Light override switches surface to light while preserving Omarchy accent.
        theme.setThemeMode(Theme::LightMode);
        QCOMPARE(theme.themeMode(), static_cast<int>(Theme::LightMode));
        QVERIFY(theme.light());
        QCOMPARE(theme.background(), QColor("#f5f6f8"));
        QCOMPARE(theme.accent(), QColor("#ff8800"));

        // Persists across launches.
        Theme restored(darkDir.path());
        QCOMPARE(restored.themeMode(), static_cast<int>(Theme::LightMode));
        QVERIFY(restored.light());

        // Dark override on a light Omarchy palette switches surface to dark.
        QTemporaryDir lightDir;
        QVERIFY(QDir(lightDir.path()).mkpath("theme"));
        QVERIFY(write(lightDir.filePath("theme/colors.toml"),
                      "mode = \"light\"\n"
                      "accent = \"#2266cc\"\n"
                      "background = \"#fafafa\"\n"
                      "foreground = \"#202020\"\n"));

        Theme lightTheme(lightDir.path());
        lightTheme.setThemeMode(Theme::DarkMode);
        QVERIFY(!lightTheme.light());
        QCOMPARE(lightTheme.background(), QColor("#1a1b26"));
        QCOMPARE(lightTheme.accent(), QColor("#2266cc"));

        // Back to System restores the live Omarchy palette.
        lightTheme.setThemeMode(Theme::SystemMode);
        QVERIFY(lightTheme.light());
        QCOMPARE(lightTheme.background(), QColor("#fafafa"));

        settings.remove("themeMode");
        settings.sync();
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
#ifdef Q_OS_WIN
        QSKIP("Hyprland IPC is Linux-only");
#else
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
#endif
    }

    void themeReachesHyprlandOnceItListens() {
#ifdef Q_OS_WIN
        QSKIP("Hyprland IPC is Linux-only");
#else
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
#endif
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/ko.json", R"({"Save": "저장"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "ko\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("저장"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        Backend backend(&picker, Screenplay::FormatStyle::Hollywood);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Verify highlighted button caption uses accentForeground and HWPX / Save As buttons exist.
        auto *pdfBtn = item(window->contentItem(), "exportPdfBtn");
        auto *hwpxBtn = item(window->contentItem(), "exportHwpxBtn");
        auto *saveAsBtn = item(window->contentItem(), "saveAsBtn");
        QVERIFY(pdfBtn && hwpxBtn && saveAsBtn);
        QCOMPARE(pdfBtn->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Clicking Save As saves under a new filename and updates active filePath.
        const QString savedCopyPath = dir.filePath("renamed_copy.fountain");
        picker.nextPath = savedCopyPath;
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          saveAsBtn->mapToScene(QPointF(saveAsBtn->width() / 2, saveAsBtn->height() / 2)).toPoint());
        QTRY_COMPARE(backend.filePath(), QFileInfo(savedCopyPath).absoluteFilePath());
        QVERIFY(QFileInfo::exists(savedCopyPath));
        picker.nextPath.clear();

        // Click Hollywood & Korean format buttons via real mouse events.
        auto *koreanBtn = item(window->contentItem(), "koreanFormatBtn");
        auto *hollywoodBtn = item(window->contentItem(), "hollywoodFormatBtn");
        QVERIFY(koreanBtn && hollywoodBtn);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          koreanBtn->mapToScene(QPointF(koreanBtn->width() / 2, koreanBtn->height() / 2)).toPoint());
        QCOMPARE(backend.format(), static_cast<int>(Screenplay::FormatStyle::Korean));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          hollywoodBtn->mapToScene(QPointF(hollywoodBtn->width() / 2, hollywoodBtn->height() / 2)).toPoint());
        QCOMPARE(backend.format(), static_cast<int>(Screenplay::FormatStyle::Hollywood));

        // Click into the first editor block, type a heading, press Enter, and
        // verify the newly inserted second block automatically receives focus.
        auto *editor0 = item(window->contentItem(), "editor_0");
        QVERIFY(editor0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          editor0->mapToScene(QPointF(10, 10)).toPoint());
        QTRY_VERIFY(editor0->property("activeFocus").toBool());
        auto typeText = [window](const QByteArray &text) {
            for (const char ch : text)
                QTest::keyClick(window, ch);
        };
        typeText("INT. STUDIO - DAY");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.blockModel()->rowCount(), 2);
        QTRY_COMPARE(backend.activeBlock(), 1);
        QQuickItem *editor1 = nullptr;
        QTRY_VERIFY((editor1 = item(window->contentItem(), "editor_1")) != nullptr);
        QTRY_VERIFY(editor1->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_Tab);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Character));
        typeText("MINJI");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.blockModel()->rowCount(), 3);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));
        QQuickItem *editor2 = nullptr;
        QTRY_VERIFY((editor2 = item(window->contentItem(), "editor_2")) != nullptr);
        QTRY_VERIFY(editor2->property("activeFocus").toBool());
        // Typing '(' right after Character -> Enter switches Dialogue to Parenthetical seamlessly.
        QTest::keyClick(window, Qt::Key_ParenLeft, Qt::ShiftModifier);
        QTRY_COMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Parenthetical));
        QVERIFY(editor2->property("activeFocus").toBool());
        typeText("quietly)");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.blockModel()->rowCount(), 4);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));
        // Cycling empty blocks with Tab must NOT accidentally insert a character suggestion.
        QQuickItem *editor3 = nullptr;
        QTRY_VERIFY((editor3 = item(window->contentItem(), "editor_3")) != nullptr);
        QTRY_VERIFY(editor3->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_Tab); // Dialogue -> Character (suggestions popup opens with MINJI)
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Character));
        QTest::keyClick(window, Qt::Key_Tab); // Character -> Parenthetical (must NOT insert MINJI)
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Parenthetical));
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(3), BlockModel::TextRole).toString(), QString());
        QTest::keyClick(window, Qt::Key_Tab); // Parenthetical -> Dialogue
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Dialogue));
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(3), BlockModel::TextRole).toString(), QString());

        // Switching to Transition opens transition suggestions (CUT TO:, FADE IN:, FADE OUT., ...)
        // and clicking an option fills the block cleanly.
        QTest::keyClick(window, Qt::Key_6, Qt::ControlModifier);
        QCOMPARE(backend.activeBlockType(), static_cast<int>(Screenplay::BlockType::Transition));
        QVERIFY(backend.suggestions().contains("CUT TO:"));
        QVERIFY(backend.suggestions().contains("FADE IN:"));
        QVERIFY(backend.suggestions().contains("FADE OUT."));
        auto *transPopup = item(window->contentItem(), "suggestionPopup_3");
        QVERIFY(transPopup);
        QTRY_VERIFY(transPopup->property("visible").toBool());
        auto *fadeInOption = item(transPopup, "suggestionItem_1");
        QVERIFY(fadeInOption);
        QTRY_VERIFY(fadeInOption->y() > 0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          fadeInOption->mapToScene(QPointF(fadeInOption->width() / 2, fadeInOption->height() / 2)).toPoint());
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(3), BlockModel::TextRole).toString(),
                 QString("FADE IN:"));
        QTRY_VERIFY(!transPopup->property("visible").toBool());

        // Switching to Character and typing space + '(' opens extension suggestions (O.S., V.O., ...).
        QTest::keyClick(window, Qt::Key_Tab); // Transition -> SceneHeading (actually applySuggestion left cursor on block 3)
        backend.addBlockAfter(3, static_cast<int>(Screenplay::BlockType::Character));
        QTRY_COMPARE(backend.blockModel()->rowCount(), 5);
        QTRY_COMPARE(backend.activeBlock(), 4);
        QQuickItem *editor4 = nullptr;
        QTRY_VERIFY((editor4 = item(window->contentItem(), "editor_4")) != nullptr);
        QTRY_VERIFY(editor4->property("activeFocus").toBool());
        typeText("DAN (");
        QVERIFY(backend.suggestions().contains("DAN (O.S.)"));
        QVERIFY(backend.suggestions().contains("DAN (V.O.)"));
        auto *extPopup = item(window->contentItem(), "suggestionPopup_4");
        QVERIFY(extPopup);
        QTRY_VERIFY(extPopup->property("visible").toBool());
        auto *voOption = item(extPopup, "suggestionItem_1");
        QVERIFY(voOption);
        QTRY_VERIFY(voOption->y() > 0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          voOption->mapToScene(QPointF(voOption->width() / 2, voOption->height() / 2)).toPoint());
        QCOMPARE(backend.blockModel()->data(backend.blockModel()->index(4), BlockModel::TextRole).toString(),
                 QString("DAN (V.O.)"));
        QTRY_VERIFY(!extPopup->property("visible").toBool());

        // Select all body (Ctrl+A / Super+A on Omarchy), copy entire screenplay to clipboard,
        // and verify Escape clears the selection cleanly.
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QVERIFY(backend.allSelected());
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY(copied.contains("INT. STUDIO - DAY"));
        QVERIFY(copied.contains("MINJI"));
        QVERIFY(copied.contains("(quietly)"));
        QVERIFY(copied.contains("FADE IN:"));
        QVERIFY(copied.contains("DAN (V.O.)"));
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!backend.allSelected());

        // Toggle Hollywood -> Korean format via shortcut.
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(backend.format(), static_cast<int>(Screenplay::FormatStyle::Korean));

        // Open Shortcuts overlay with F1 and dismiss with Escape.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        auto clickItem = [window](QQuickItem *target) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };

        // Open Corkboard split view via Notes button, double-click grid to create a sticky note,
        // edit it, and close the split view.
        auto *corkBtn = item(window->contentItem(), "corkboardBtn");
        auto *corkPane = item(window->contentItem(), "corkboardPane");
        QVERIFY(corkBtn && corkPane);
        QVERIFY(!corkPane->isVisible());
        clickItem(corkBtn);
        QTRY_VERIFY(corkPane->isVisible());
        auto *corkFlick = item(corkPane, "corkboardFlick");
        auto *gridArea = item(corkPane, "corkboardGridArea");
        auto *editorStack = item(window->contentItem(), "editorStack");
        QVERIFY(corkFlick && gridArea && editorStack);
        QTRY_VERIFY(corkPane->width() >= 260 && gridArea->width() >= 200 && gridArea->height() >= 200);
        // Corkboard canvas is 10x10 (9600 × 12000), shows always-on vertical & horizontal
        // scrollbars, and scrolls horizontally via 2-finger touchpad gestures.
        QVERIFY(corkFlick->property("contentWidth").toDouble() >= 9600.0);
        QVERIFY(corkFlick->property("contentHeight").toDouble() >= 12000.0);
        auto *corkVBar = item(corkPane, "corkboardVScrollBar");
        auto *corkHBar = item(corkPane, "corkboardHScrollBar");
        QVERIFY(corkVBar && corkHBar);
        QVERIFY(corkVBar->isVisible() && corkHBar->isVisible());
        const QPointF corkCenter = corkFlick->mapToScene(QPointF(corkFlick->width() / 2, corkFlick->height() / 2));
        auto sendCorkTouchpad = [&](const QPoint &pixelDelta, const QPoint &angleDelta, Qt::ScrollPhase phase) {
            QWheelEvent ev(corkCenter, window->mapToGlobal(corkCenter), pixelDelta, angleDelta,
                           Qt::NoButton, Qt::NoModifier, phase, false, Qt::MouseEventSynthesizedBySystem);
            QCoreApplication::sendEvent(window, &ev);
        };
        sendCorkTouchpad(QPoint(0, 0), QPoint(0, 0), Qt::ScrollBegin);
        sendCorkTouchpad(QPoint(-40, -20), QPoint(-480, -240), Qt::ScrollUpdate);
        sendCorkTouchpad(QPoint(-40, -10), QPoint(-480, -120), Qt::ScrollUpdate);
        sendCorkTouchpad(QPoint(0, 0), QPoint(0, 0), Qt::ScrollEnd);
        QTRY_VERIFY(corkFlick->property("contentX").toDouble() > 150.0);
        QTRY_VERIFY(corkFlick->property("contentY").toDouble() > 50.0);
        // Reset back to top-left before double-clicking a note at (160, 140).
        if (auto *corkScroller = corkPane->findChild<QObject *>("corkboardScroller"))
            QMetaObject::invokeMethod(corkScroller, "stop");
        corkFlick->setProperty("contentX", 0.0);
        corkFlick->setProperty("contentY", 0.0);
        // Initially opens as an equal 50:50 split between the editor and corkboard.
        QTRY_VERIFY(std::abs(corkPane->width() - editorStack->width()) <= 6);
        const QPoint dclickPt = gridArea->mapToScene(QPointF(160, 140)).toPoint();
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, dclickPt);
        QTRY_COMPARE(backend.noteCount(), 1);
        QCOMPARE(backend.noteModel()->data(backend.noteModel()->index(0), NoteModel::WidthRole).toDouble(), 200.0);
        QQuickItem *noteTitle0 = nullptr;
        QTRY_VERIFY((noteTitle0 = item(corkPane, "noteTitle_0")) != nullptr);
        QTRY_VERIFY(noteTitle0->property("activeFocus").toBool());
        typeText("Act 1");
        QTest::keyClick(window, Qt::Key_Return);
        QQuickItem *noteBody0 = nullptr;
        QTRY_VERIFY((noteBody0 = item(corkPane, "noteBody_0")) != nullptr);
        QTRY_VERIFY(noteBody0->property("activeFocus").toBool());
        typeText("Sticky idea that wraps neatly across multiple lines without blowing up vertically on reload");
        QTRY_COMPARE(backend.noteModel()->data(backend.noteModel()->index(0), NoteModel::TitleRole).toString(),
                     QString("Act 1"));
        const double heightBeforeReload =
            backend.noteModel()->data(backend.noteModel()->index(0), NoteModel::HeightRole).toDouble();
        QVERIFY2(heightBeforeReload >= 156.0 && heightBeforeReload < 320.0,
                 qPrintable(QString("Unexpected note height before reload: %1").arg(heightBeforeReload)));
        clickItem(corkBtn);
        QTRY_VERIFY(!corkPane->isVisible());

        // Open Theme mode popover next to the filename and switch Light / Dark / System.
        auto *themeBtn = item(window->contentItem(), "themeModeBtn");
        auto *themePopup = window->findChild<QObject *>("themeModePopup");
        QVERIFY(themeBtn && themePopup);
        clickItem(themeBtn);
        QTRY_VERIFY(themePopup->property("opened").toBool());
        auto *lightBtn = item(window->contentItem(), "themeLightBtn");
        QVERIFY(lightBtn);
        clickItem(lightBtn);
        QTRY_VERIFY(!themePopup->property("visible").toBool());
        QCOMPARE(theme.themeMode(), static_cast<int>(Theme::LightMode));
        QVERIFY(theme.light());

        clickItem(themeBtn);
        QTRY_VERIFY(themePopup->property("opened").toBool());
        auto *darkBtn = item(window->contentItem(), "themeDarkBtn");
        QVERIFY(darkBtn);
        clickItem(darkBtn);
        QTRY_VERIFY(!themePopup->property("visible").toBool());
        QCOMPARE(theme.themeMode(), static_cast<int>(Theme::DarkMode));
        QVERIFY(!theme.light());

        clickItem(themeBtn);
        QTRY_VERIFY(themePopup->property("opened").toBool());
        auto *systemBtn = item(window->contentItem(), "themeSystemBtn");
        QVERIFY(systemBtn);
        clickItem(systemBtn);
        QTRY_VERIFY(!themePopup->property("visible").toBool());
        QCOMPARE(theme.themeMode(), static_cast<int>(Theme::SystemMode));

        // Open Spell check popover in the bottom status bar (left of font size) and toggle it.
        auto *spellBtn = item(window->contentItem(), "spellCheckBtn");
        auto *spellPopup = window->findChild<QObject *>("spellCheckPopup");
        QVERIFY(spellBtn && spellPopup);
        clickItem(spellBtn);
        QTRY_VERIFY(spellPopup->property("opened").toBool());
        auto *spellToggle = item(window->contentItem(), "spellCheckToggle");
        QVERIFY(spellToggle);
        clickItem(spellToggle);
        QVERIFY(!backend.spellCheckEnabled());
        clickItem(spellToggle);
        QVERIFY(backend.spellCheckEnabled());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!spellPopup->property("visible").toBool());

        // Open Page Number settings popover, toggle Top/Bottom & start-from-first-page, then dismiss.
        auto *pageNumBtn = item(window->contentItem(), "pageNumberBtn");
        auto *pageNumPopup = window->findChild<QObject *>("pageNumberPopup");
        QVERIFY(pageNumBtn && pageNumPopup);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          pageNumBtn->mapToScene(QPointF(pageNumBtn->width() / 2, pageNumBtn->height() / 2)).toPoint());
        QTRY_VERIFY(pageNumPopup->property("opened").toBool());
        backend.setPageNumberPosition(1);
        QCOMPARE(backend.pageNumberPosition(), 1);
        QCOMPARE(backend.paginated().pageNumberOptions.position, ScreenplayPrinter::PageNumberPosition::Bottom);
        backend.setPageNumberPosition(0);
        QCOMPARE(backend.pageNumberPosition(), 0);
        QCOMPARE(backend.paginated().pageNumberOptions.position, ScreenplayPrinter::PageNumberPosition::Top);
        backend.setPageNumberFromFirst(true);
        QCOMPARE(backend.pageNumberFromFirst(), true);
        QCOMPARE(backend.paginated().pageNumberOptions.startFromFirstPage, true);
        backend.setPageNumberFromFirst(false);
        QCOMPARE(backend.pageNumberFromFirst(), false);
        QCOMPARE(backend.paginated().pageNumberOptions.startFromFirstPage, false);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!pageNumPopup->property("visible").toBool());

        // Open Synopsis & Character Profiles dialog via top button, import cast as independent cards,
        // add another card, drag-reorder cards via the drag grip, and dismiss.
        auto *synopsisBtn = item(window->contentItem(), "synopsisBtn");
        auto *synopsisDialog = window->findChild<QObject *>("synopsisDialog");
        QVERIFY(synopsisBtn && synopsisDialog);
        clickItem(synopsisBtn);
        QTRY_VERIFY(synopsisDialog->property("opened").toBool());
        auto *charsTab = item(window->contentItem(), "synopsisCharactersTab");
        QVERIFY(charsTab);
        clickItem(charsTab);
        QCOMPARE(synopsisDialog->property("activeTab").toInt(), 1);
        auto *importBtn = item(window->contentItem(), "importCastBtn");
        auto *addCardBtn = item(window->contentItem(), "addCharacterCardBtn");
        QVERIFY(importBtn && addCardBtn);
        QTRY_VERIFY(importBtn->isVisible() && addCardBtn->isVisible()
                    && importBtn->width() > 20 && importBtn->x() > 100 && importBtn->x() < addCardBtn->x());
        QVERIFY(backend.scriptCharacters().size() >= 2);
        clickItem(importBtn);
        QQuickItem *card0 = nullptr;
        QQuickItem *card1 = nullptr;
        QTRY_VERIFY((card0 = item(window->contentItem(), "charCard_0")) != nullptr);
        QTRY_VERIFY((card1 = item(window->contentItem(), "charCard_1")) != nullptr);
        QTRY_VERIFY(card0->height() > 60 && card1->y() > card0->y());
        auto *name0Before = item(card0, "charName_0");
        auto *name1Before = item(card1, "charName_1");
        QVERIFY(name0Before && name1Before);
        const QString firstName = name0Before->property("text").toString();
        const QString secondName = name1Before->property("text").toString();
        QVERIFY(!firstName.isEmpty() && !secondName.isEmpty() && firstName != secondName);

        // Type a long role and multiple bio lines into card 0 and verify cursors stay strictly inside.
        auto *role0 = item(card0, "charRole_0");
        auto *bio0 = item(card0, "charBio_0");
        QVERIFY(role0 && bio0);
        clickItem(role0);
        QTRY_VERIFY(role0->property("activeFocus").toBool());
        typeText("30s detective investigating a long unsolved case in Seoul");
        QVERIFY(role0->x() + role0->width() <= card0->width());

        const double initialCardH = card0->height();
        clickItem(bio0);
        QTRY_VERIFY(bio0->property("activeFocus").toBool());
        for (int line = 0; line < 6; ++line) {
            typeText("Character detail line");
            QTest::keyClick(window, Qt::Key_Return);
        }
        QTRY_VERIFY(card0->height() > initialCardH + 20.0);
        const QRectF bioCursor = bio0->property("cursorRectangle").toRectF();
        const QPointF cursorInCard = bio0->mapToItem(card0, QPointF(bioCursor.x(), bioCursor.y() + bioCursor.height()));
        QVERIFY2(cursorInCard.x() >= 0.0 && cursorInCard.x() <= card0->width(),
                 qPrintable(QStringLiteral("cursorX=%1 cardW=%2").arg(cursorInCard.x()).arg(card0->width())));
        QVERIFY2(cursorInCard.y() <= card0->height(),
                 qPrintable(QStringLiteral("cursorY=%1 cardH=%2").arg(cursorInCard.y()).arg(card0->height())));

        // Drag tall card 0's grip downward past shorter card 1 to swap order smoothly,
        // preserving card 0's edited bio, then drag it back upward to index 0.
        auto *grip0 = item(card0, "charDragGrip_0");
        QVERIFY(grip0);
        const QPoint dragStart = grip0->mapToScene(QPointF(grip0->width() / 2, grip0->height() / 2)).toPoint();
        const QPoint dragEnd = card1->mapToScene(QPointF(card1->width() / 2, card1->height() * 0.85)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragStart);
        for (int step = 1; step <= 8; ++step) {
            const int y = dragStart.y() + ((dragEnd.y() - dragStart.y()) * step) / 8;
            QTest::mouseMove(window, QPoint(dragStart.x(), y), 15);
        }
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragEnd);
        QTRY_COMPARE(item(window->contentItem(), "charName_0")->property("text").toString(), secondName);
        QTRY_COMPARE(item(window->contentItem(), "charName_1")->property("text").toString(), firstName);
        QVERIFY(item(window->contentItem(), "charBio_1")->property("text").toString().contains("Character detail line"));

        auto *swappedCard0 = item(window->contentItem(), "charCard_0");
        auto *swappedCard1 = item(window->contentItem(), "charCard_1");
        auto *grip1 = item(window->contentItem(), "charDragGrip_1");
        QVERIFY(swappedCard0 && swappedCard1 && grip1);
        QTRY_VERIFY(swappedCard0->y() < swappedCard1->y());
        const QPoint upStart = grip1->mapToScene(QPointF(grip1->width() / 2, grip1->height() / 2)).toPoint();
        const QPoint upEnd = swappedCard0->mapToScene(QPointF(swappedCard0->width() / 2, 18)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, upStart);
        for (int step = 1; step <= 8; ++step) {
            const int y = upStart.y() + ((upEnd.y() - upStart.y()) * step) / 8;
            QTest::mouseMove(window, QPoint(upStart.x(), y), 15);
        }
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, upEnd);
        QTRY_COMPARE(item(window->contentItem(), "charName_0")->property("text").toString(), firstName);
        QTRY_COMPARE(item(window->contentItem(), "charName_1")->property("text").toString(), secondName);

        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!synopsisDialog->property("visible").toBool());

        // Save and reload with corkboard open to verify sticky note height does NOT explode vertically.
        clickItem(corkBtn);
        QTRY_VERIFY(corkPane->isVisible());
        QVERIFY(backend.saveToFile(savedCopyPath));
        QVERIFY(backend.loadFromFile(savedCopyPath));
        QTRY_COMPARE(backend.noteCount(), 1);
        QTest::qWait(80);
        const double heightAfterReload =
            backend.noteModel()->data(backend.noteModel()->index(0), NoteModel::HeightRole).toDouble();
        QVERIFY2(std::abs(heightAfterReload - heightBeforeReload) <= 24.0 && heightAfterReload < 320.0,
                 qPrintable(QString("Note height exploded on reload: before=%1 after=%2")
                                .arg(heightBeforeReload)
                                .arg(heightAfterReload)));
        clickItem(corkBtn);
        QTRY_VERIFY(!corkPane->isVisible());

        // Open Title Page dialog with Ctrl+T and dismiss with Escape.
        auto *titleDialog = window->findChild<QObject *>("titleDialog");
        QVERIFY(titleDialog);
        QTest::keyClick(window, Qt::Key_T, Qt::ControlModifier);
        QTRY_VERIFY(titleDialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!titleDialog->property("visible").toBool());

        // Open Find & Replace bar with Ctrl+H, search, replace all, dismiss with Escape,
        // and verify Auto-save toggle in bottom bar works.
        auto *findBar = item(window->contentItem(), "findBar");
        auto *findInput = item(window->contentItem(), "findInput");
        auto *replaceInput = item(window->contentItem(), "replaceInput");
        auto *replaceAllBtn = item(window->contentItem(), "replaceAllBtn");
        auto *autoSaveBtn = item(window->contentItem(), "autoSaveBtn");
        QVERIFY(findBar && findInput && replaceInput && replaceAllBtn && autoSaveBtn);
        QVERIFY(!findBar->isVisible());
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier);
        QTRY_VERIFY(findBar->isVisible() && findBar->height() >= 60);
        QTRY_VERIFY(findInput->property("activeFocus").toBool());
        typeText("STUDIO");
        QTRY_VERIFY(backend.findMatchCount() >= 1);
        QTRY_VERIFY(replaceInput->isVisible() && replaceInput->width() > 40 && replaceInput->height() > 10
                    && replaceInput->mapToScene(QPointF(0, 0)).y() > findInput->mapToScene(QPointF(0, 0)).y());
        clickItem(replaceInput);
        QTRY_VERIFY(replaceInput->property("activeFocus").toBool());
        typeText("OFFICE");
        clickItem(replaceAllBtn);
        QTRY_VERIFY(backend.blockModel()->blocks()[0].text.contains("OFFICE"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!findBar->isVisible());
        QCOMPARE(backend.findQuery(), QString());

        const bool prevAutoSave = backend.autoSaveEnabled();
        clickItem(autoSaveBtn);
        QCOMPARE(backend.autoSaveEnabled(), !prevAutoSave);
        clickItem(autoSaveBtn);
        QCOMPARE(backend.autoSaveEnabled(), prevAutoSave);

        // Toggle Print Preview with Ctrl+P and check the painted item renders.
        QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier);
        auto *previewLabel = item(window->contentItem(), "previewPageLabel");
        QVERIFY(previewLabel);
        QTRY_VERIFY(previewLabel->property("text").toString().contains("Page 1"));

        // Adjust font size via preview buttons and keyboard shortcuts.
        const int initialPt = backend.fontSize();
        auto *incBtn = item(window->contentItem(), "previewFontIncBtn");
        auto *decBtn = item(window->contentItem(), "previewFontDecBtn");
        QVERIFY(incBtn && decBtn);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          incBtn->mapToScene(QPointF(incBtn->width() / 2, incBtn->height() / 2)).toPoint());
        QCOMPARE(backend.fontSize(), initialPt + 1);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          decBtn->mapToScene(QPointF(decBtn->width() / 2, decBtn->height() / 2)).toPoint());
        QCOMPARE(backend.fontSize(), initialPt);
        QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
        QCOMPARE(backend.fontSize(), initialPt + 1);
        QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
        // Active format at this point is Korean (toggled above with Ctrl+Shift+F).
        QCOMPARE(backend.fontSize(), 10);

        // Clicking New button from Preview returns to Write mode with a clean untitled script.
        auto *newBtn = item(window->contentItem(), "newBtn");
        QVERIFY(newBtn);
        QVERIFY(backend.saveToFile(savedCopyPath));
        QVERIFY(!backend.dirty());
        clickItem(newBtn);
        QTRY_COMPARE(window->property("mode").toInt(), 0);
        QVERIFY(backend.filePath().isEmpty());
        QCOMPARE(backend.blockModel()->rowCount(), 1);
        QVERIFY(backend.blockModel()->blocks()[0].text.isEmpty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(KongMovieTests)
#include "kongmovie_tests.moc"
