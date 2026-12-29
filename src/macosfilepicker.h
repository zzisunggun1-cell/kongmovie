#pragma once

#include "filepicker.h"

// Native macOS NSOpenPanel / NSSavePanel implementation of FilePicker.
class MacOSFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit MacOSFilePicker(QObject *parent = nullptr);
    ~MacOSFilePicker() override = default;

    void openScript(const QString &title, const QString &filterLabel, Callback callback) override;
    void saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;
    void exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                   Callback callback) override;
    void exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;
};
