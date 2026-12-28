#pragma once

#include <QObject>
#include <QString>
#include <functional>

// Abstract file picker so tests can inject a fake instead of invoking the
// desktop portal. All callbacks receive the chosen local file path, or an
// empty string on cancel, plus an error message if the portal failed.
class FilePicker : public QObject {
    Q_OBJECT

public:
    using Callback = std::function<void(const QString &path, const QString &error)>;

    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openScript(const QString &title, const QString &filterLabel, Callback callback) = 0;
    virtual void saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                            Callback callback) = 0;
    virtual void exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                           Callback callback) = 0;
    virtual void exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                            Callback callback) = 0;
};
