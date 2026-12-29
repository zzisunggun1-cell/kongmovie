#include "macosfilepicker.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <QMetaObject>

namespace {

NSString *toNSString(const QString &s) {
    return [NSString stringWithUTF8String:s.toUtf8().constData()];
}

QString fromNSString(NSString *s) {
    return s ? QString::fromUtf8([s UTF8String]) : QString();
}

NSArray<UTType *> *contentTypesForExtensions(const QStringList &exts) {
    NSMutableArray<UTType *> *types = [NSMutableArray array];
    for (const QString &ext : exts) {
        UTType *ut = [UTType typeWithFilenameExtension:toNSString(ext)];
        if (ut)
            [types addObject:ut];
    }
    return types;
}

void runSavePanel(QObject *receiver, const QString &title, const QString &suggestedName,
                  const QStringList &extensions, FilePicker::Callback callback) {
    @autoreleasepool {
        NSSavePanel *panel = [NSSavePanel savePanel];
        panel.title = toNSString(title);
        panel.nameFieldStringValue = toNSString(suggestedName);
        panel.canCreateDirectories = YES;
        panel.allowsOtherFileTypes = YES;
        NSArray<UTType *> *types = contentTypesForExtensions(extensions);
        if (types.count > 0)
            panel.allowedContentTypes = types;

        FilePicker::Callback cb = std::move(callback);
        [panel beginWithCompletionHandler:^(NSModalResponse result) {
            QString chosen;
            if (result == NSModalResponseOK && panel.URL)
                chosen = fromNSString(panel.URL.path);
            QMetaObject::invokeMethod(receiver, [cb = std::move(cb), chosen]() mutable {
                if (cb)
                    cb(chosen, QString());
            }, Qt::QueuedConnection);
        }];
    }
}

} // namespace

MacOSFilePicker::MacOSFilePicker(QObject *parent) : FilePicker(parent) {}

void MacOSFilePicker::openScript(const QString &title, const QString &filterLabel, Callback callback) {
    Q_UNUSED(filterLabel);
    @autoreleasepool {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.title = toNSString(title);
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = NO;
        NSArray<UTType *> *types = contentTypesForExtensions({QStringLiteral("fountain"), QStringLiteral("txt")});
        if (types.count > 0)
            panel.allowedContentTypes = types;

        Callback cb = std::move(callback);
        [panel beginWithCompletionHandler:^(NSModalResponse result) {
            QString chosen;
            if (result == NSModalResponseOK && panel.URL)
                chosen = fromNSString(panel.URL.path);
            QMetaObject::invokeMethod(this, [cb = std::move(cb), chosen]() mutable {
                if (cb)
                    cb(chosen, QString());
            }, Qt::QueuedConnection);
        }];
    }
}

void MacOSFilePicker::saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                 Callback callback) {
    Q_UNUSED(filterLabel);
    runSavePanel(this, title, suggestedName, {QStringLiteral("fountain")}, std::move(callback));
}

void MacOSFilePicker::exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                Callback callback) {
    Q_UNUSED(filterLabel);
    runSavePanel(this, title, suggestedName, {QStringLiteral("pdf")}, std::move(callback));
}

void MacOSFilePicker::exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                 Callback callback) {
    Q_UNUSED(filterLabel);
    runSavePanel(this, title, suggestedName, {QStringLiteral("hwpx")}, std::move(callback));
}
