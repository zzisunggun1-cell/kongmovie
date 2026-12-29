#pragma once

#include "filepicker.h"

// Native Windows IFileOpenDialog / IFileSaveDialog implementation of FilePicker.
class WindowsFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit WindowsFilePicker(QObject *parent = nullptr);
    ~WindowsFilePicker() override = default;

    void openScript(const QString &title, const QString &filterLabel, Callback callback) override;
    void saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;
    void exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                   Callback callback) override;
    void exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                    Callback callback) override;
};
