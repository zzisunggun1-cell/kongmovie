#include "windowsfilepicker.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>

#include <QDir>
#include <QGuiApplication>
#include <QWindow>
#include <string>

namespace {

HWND activeWindowHandle() {
    QWindow *win = QGuiApplication::focusWindow();
    if (!win) {
        const auto topLevels = QGuiApplication::topLevelWindows();
        if (!topLevels.isEmpty())
            win = topLevels.first();
    }
    return win ? reinterpret_cast<HWND>(win->winId()) : nullptr;
}

struct ScopedCom {
    HRESULT hr = E_FAIL;
    ScopedCom() { hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); }
    ~ScopedCom() {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

QString readSelectedPath(IFileDialog *dialog) {
    IShellItem *item = nullptr;
    if (FAILED(dialog->GetResult(&item)) || !item)
        return {};
    PWSTR rawPath = nullptr;
    QString result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) && rawPath) {
        result = QDir::fromNativeSeparators(QString::fromWCharArray(rawPath));
        CoTaskMemFree(rawPath);
    }
    item->Release();
    return result;
}

void runSaveDialog(const QString &title, const QString &suggestedName, const QString &filterLabel,
                   const wchar_t *pattern, const wchar_t *defaultExt, FilePicker::Callback callback) {
    ScopedCom com;
    IFileSaveDialog *dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) {
        if (callback)
            callback({}, QStringLiteral("Could not open Windows save dialog."));
        return;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);

    const std::wstring wTitle = title.toStdWString();
    const std::wstring wName = suggestedName.toStdWString();
    const std::wstring wFilter = filterLabel.toStdWString();
    dialog->SetTitle(wTitle.c_str());
    if (!wName.empty())
        dialog->SetFileName(wName.c_str());
    dialog->SetDefaultExtension(defaultExt);

    const COMDLG_FILTERSPEC specs[] = {
        {wFilter.c_str(), pattern},
        {L"All Files (*.*)", L"*.*"},
    };
    dialog->SetFileTypes(2, specs);
    dialog->SetFileTypeIndex(1);

    QString chosen;
    hr = dialog->Show(activeWindowHandle());
    if (SUCCEEDED(hr))
        chosen = readSelectedPath(dialog);

    dialog->Release();
    if (callback)
        callback(chosen, QString());
}

} // namespace

WindowsFilePicker::WindowsFilePicker(QObject *parent) : FilePicker(parent) {}

void WindowsFilePicker::openScript(const QString &title, const QString &filterLabel, Callback callback) {
    ScopedCom com;
    IFileOpenDialog *dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog) {
        if (callback)
            callback({}, QStringLiteral("Could not open Windows file dialog."));
        return;
    }

    DWORD options = 0;
    if (SUCCEEDED(dialog->GetOptions(&options)))
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);

    const std::wstring wTitle = title.toStdWString();
    const std::wstring wFilter = filterLabel.toStdWString();
    dialog->SetTitle(wTitle.c_str());

    const COMDLG_FILTERSPEC specs[] = {
        {wFilter.c_str(), L"*.fountain;*.txt"},
        {L"All Files (*.*)", L"*.*"},
    };
    dialog->SetFileTypes(2, specs);
    dialog->SetFileTypeIndex(1);

    QString chosen;
    hr = dialog->Show(activeWindowHandle());
    if (SUCCEEDED(hr))
        chosen = readSelectedPath(dialog);

    dialog->Release();
    if (callback)
        callback(chosen, QString());
}

void WindowsFilePicker::saveScript(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                   Callback callback) {
    runSaveDialog(title, suggestedName, filterLabel, L"*.fountain", L"fountain", std::move(callback));
}

void WindowsFilePicker::exportPdf(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                  Callback callback) {
    runSaveDialog(title, suggestedName, filterLabel, L"*.pdf", L"pdf", std::move(callback));
}

void WindowsFilePicker::exportHwpx(const QString &title, const QString &suggestedName, const QString &filterLabel,
                                   Callback callback) {
    runSaveDialog(title, suggestedName, filterLabel, L"*.hwpx", L"hwpx", std::move(callback));
}
