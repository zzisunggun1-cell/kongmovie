#pragma once

#include "filepicker.h"
#include "screenplay.h"
#include "screenplayprinter.h"
#include "spellchecker.h"

#include <QAbstractListModel>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class BlockModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        TypeRole = Qt::UserRole + 1,
        TypeKeyRole,
        TextRole,
        SceneNumberRole,
        PageNumberRole,
        StartsPageRole,
    };

    explicit BlockModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QVector<Screenplay::Block> &blocks() const { return m_blocks; }
    void resetBlocks(const QVector<Screenplay::Block> &blocks);
    void setBlockText(int index, const QString &text);
    void setBlockType(int index, Screenplay::BlockType type);
    void insertBlock(int index, const Screenplay::Block &block);
    void removeBlock(int index);
    void moveBlockRange(int from, int count, int to);
    void updatePagination(const QVector<int> &pageNumbers, const QVector<bool> &startsPage);

    int sceneNumberFor(int index) const;
    int nextSceneNumberBefore(int index) const;

private:
    void recomputeSceneNumbers();

    QVector<Screenplay::Block> m_blocks;
    QVector<int> m_sceneNumbers;
    QVector<int> m_pageNumbers;
    QVector<bool> m_startsPage;
};

struct NoteCard {
    QString id;
    double x = 24.0;
    double y = 24.0;
    double width = 200.0;
    double height = 156.0;
    QString title;
    QString body;
    QString color = QStringLiteral("#FFF3A8");
};

class NoteModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        XRole,
        YRole,
        WidthRole,
        HeightRole,
        TitleRole,
        BodyRole,
        ColorRole,
        ZOrderRole,
    };

    explicit NoteModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    const QVector<NoteCard> &notes() const { return m_notes; }
    void resetNotes(const QVector<NoteCard> &notes);
    QString addNote(double x, double y);
    bool updateNoteText(const QString &id, const QString &title, const QString &body);
    bool moveNote(const QString &id, double x, double y);
    bool resizeNote(const QString &id, double width, double height);
    bool setNoteColor(const QString &id, const QString &color);
    bool bringToFront(const QString &id);
    bool removeNote(const QString &id);
    double maxRight() const;
    double maxBottom() const;

private:
    int indexOf(const QString &id) const;

    QVector<NoteCard> m_notes;
    QVector<int> m_zOrders;
    int m_nextZ = 1;
    quint64 m_nextId = 1;
};

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(BlockModel *blockModel READ blockModel CONSTANT)
    Q_PROPERTY(NoteModel *noteModel READ noteModel CONSTANT)
    Q_PROPERTY(int noteCount READ noteCount NOTIFY notesChanged)
    Q_PROPERTY(double notesMaxRight READ notesMaxRight NOTIFY notesChanged)
    Q_PROPERTY(double notesMaxBottom READ notesMaxBottom NOTIFY notesChanged)
    Q_PROPERTY(QVariantList scenes READ scenes NOTIFY scenesChanged)
    Q_PROPERTY(int activeBlock READ activeBlock WRITE setActiveBlock NOTIFY activeBlockChanged)
    Q_PROPERTY(int activeBlockType READ activeBlockType NOTIFY activeBlockChanged)
    Q_PROPERTY(int activeSceneIndex READ activeSceneIndex NOTIFY activeBlockChanged)
    Q_PROPERTY(int format READ format WRITE setFormat NOTIFY formatChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(int pageNumberPosition READ pageNumberPosition WRITE setPageNumberPosition NOTIFY pageNumberOptionsChanged)
    Q_PROPERTY(bool pageNumberFromFirst READ pageNumberFromFirst WRITE setPageNumberFromFirst NOTIFY pageNumberOptionsChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY formatChanged)
    Q_PROPERTY(QVariantMap pageMetrics READ pageMetrics NOTIFY layoutMetricsChanged)
    Q_PROPERTY(QVariantList blockBoxes READ blockBoxes NOTIFY layoutMetricsChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY fileChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoStateChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoStateChanged)

    // Title page fields
    Q_PROPERTY(QString scriptTitle READ scriptTitle NOTIFY titlePageChanged)
    Q_PROPERTY(QString scriptCredit READ scriptCredit NOTIFY titlePageChanged)
    Q_PROPERTY(QString scriptAuthor READ scriptAuthor NOTIFY titlePageChanged)
    Q_PROPERTY(QString scriptDraftDate READ scriptDraftDate NOTIFY titlePageChanged)
    Q_PROPERTY(QString scriptContact READ scriptContact NOTIFY titlePageChanged)

    // Live statistics from the shared paginator
    Q_PROPERTY(int pageCount READ pageCount NOTIFY statsChanged)
    Q_PROPERTY(int previewPageCount READ previewPageCount NOTIFY previewChanged)
    Q_PROPERTY(int sceneCount READ sceneCount NOTIFY statsChanged)
    Q_PROPERTY(int dialogueCount READ dialogueCount NOTIFY statsChanged)
    Q_PROPERTY(int characterCount READ characterCount NOTIFY statsChanged)
    Q_PROPERTY(int wordCount READ wordCount NOTIFY statsChanged)
    Q_PROPERTY(int estimatedMinutes READ estimatedMinutes NOTIFY statsChanged)

    // Autocomplete suggestions for the active block
    Q_PROPERTY(QStringList suggestions READ suggestions NOTIFY suggestionsChanged)

    // Offline spellcheck state
    Q_PROPERTY(bool spellCheckEnabled READ spellCheckEnabled WRITE setSpellCheckEnabled NOTIFY spellCheckChanged)
    Q_PROPERTY(bool spellCheckAvailable READ spellCheckAvailable NOTIFY spellCheckChanged)
    Q_PROPERTY(int spellingErrorCount READ spellingErrorCount NOTIFY spellCheckChanged)

    // Whole-document selection state (Ctrl+A / Super+A on Omarchy)
    Q_PROPERTY(bool allSelected READ allSelected WRITE setAllSelected NOTIFY allSelectedChanged)

    // Auto-save preference (persisted in QSettings)
    Q_PROPERTY(bool autoSaveEnabled READ autoSaveEnabled WRITE setAutoSaveEnabled NOTIFY autoSaveChanged)

    // Find & Replace state across all screenplay blocks
    Q_PROPERTY(QString findQuery READ findQuery WRITE setFindQuery NOTIFY findChanged)
    Q_PROPERTY(bool findCaseSensitive READ findCaseSensitive WRITE setFindCaseSensitive NOTIFY findChanged)
    Q_PROPERTY(int findMatchCount READ findMatchCount NOTIFY findChanged)
    Q_PROPERTY(int findCurrentIndex READ findCurrentIndex NOTIFY findChanged)
    Q_PROPERTY(int findActiveBlock READ findActiveBlock NOTIFY findChanged)
    Q_PROPERTY(int findActiveStart READ findActiveStart NOTIFY findChanged)
    Q_PROPERTY(int findActiveLength READ findActiveLength NOTIFY findChanged)

    // Persisted workspace layout state
    Q_PROPERTY(bool showNavigator READ showNavigator WRITE setShowNavigator NOTIFY workspaceLayoutChanged)
    Q_PROPERTY(bool showCorkboard READ showCorkboard WRITE setShowCorkboard NOTIFY workspaceLayoutChanged)
    Q_PROPERTY(int corkboardWidth READ corkboardWidth WRITE setCorkboardWidth NOTIFY workspaceLayoutChanged)

    // Per-script synopsis & character profiles (stored in sidecar .notes.json)
    Q_PROPERTY(QString synopsis READ synopsis NOTIFY synopsisChanged)
    Q_PROPERTY(QString characterNotes READ characterNotes NOTIFY synopsisChanged)
    Q_PROPERTY(QVariantList characterProfiles READ characterProfiles NOTIFY synopsisChanged)

    // Localized status / error message (rebuilt on language switch).
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(bool statusIsError READ statusIsError NOTIFY statusChanged)

    // Monotonic token incremented whenever QML should refocus a specific block.
    Q_PROPERTY(int focusRequestId READ focusRequestId NOTIFY focusRequested)
    Q_PROPERTY(int focusRequestBlock READ focusRequestBlock NOTIFY focusRequested)
    Q_PROPERTY(int focusRequestCursor READ focusRequestCursor NOTIFY focusRequested)

    // Saved per-file editor cursor & scroll position restored on launch / file open.
    Q_PROPERTY(int viewRestoreId READ viewRestoreId NOTIFY viewStateRestoreRequested)
    Q_PROPERTY(int savedCursorBlock READ savedCursorBlock NOTIFY viewStateRestoreRequested)
    Q_PROPERTY(int savedCursorPos READ savedCursorPos NOTIFY viewStateRestoreRequested)
    Q_PROPERTY(int savedTopBlock READ savedTopBlock NOTIFY viewStateRestoreRequested)
    Q_PROPERTY(double savedTopOffset READ savedTopOffset NOTIFY viewStateRestoreRequested)

public:
    explicit Backend(FilePicker *picker = nullptr, Screenplay::FormatStyle defaultFormat = Screenplay::FormatStyle::Hollywood,
                     QObject *parent = nullptr);

    BlockModel *blockModel() { return &m_model; }
    NoteModel *noteModel() { return &m_noteModel; }
    int noteCount() const { return m_noteModel.rowCount(); }
    double notesMaxRight() const { return m_noteModel.maxRight(); }
    double notesMaxBottom() const { return m_noteModel.maxBottom(); }
    QVariantList scenes() const { return m_scenes; }
    int activeBlock() const { return m_activeBlock; }
    void setActiveBlock(int index);
    int activeBlockType() const;
    int activeSceneIndex() const;
    int format() const { return static_cast<int>(m_doc.format); }
    void setFormat(int format);
    int fontSize() const;
    void setFontSize(int pt);
    int pageNumberPosition() const { return m_pageNumberPosition; }
    void setPageNumberPosition(int pos);
    bool pageNumberFromFirst() const { return m_pageNumberFromFirst; }
    void setPageNumberFromFirst(bool fromFirst);
    ScreenplayPrinter::PageNumberOptions pageNumberOptions() const;
    QString fontFamily() const;
    QVariantMap pageMetrics() const;
    QVariantList blockBoxes() const;
    bool dirty() const { return m_dirty; }
    QString filePath() const { return m_filePath; }
    QString fileName() const;
    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }

    QString scriptTitle() const { return m_doc.titlePage.title; }
    QString scriptCredit() const { return m_doc.titlePage.credit; }
    QString scriptAuthor() const { return m_doc.titlePage.author; }
    QString scriptDraftDate() const { return m_doc.titlePage.draftDate; }
    QString scriptContact() const { return m_doc.titlePage.contact; }

    int pageCount() const { return m_paginated.stats.pageCount; }
    int previewPageCount() const { return m_paginated.pages.size(); }
    int sceneCount() const { return m_paginated.stats.sceneCount; }
    int dialogueCount() const { return m_paginated.stats.dialogueCount; }
    int characterCount() const { return m_paginated.stats.characterCount; }
    int wordCount() const { return m_paginated.stats.wordCount; }
    int estimatedMinutes() const { return m_paginated.stats.estimatedMinutes; }

    QStringList suggestions() const { return m_suggestions; }
    bool spellCheckEnabled() const { return m_spellChecker.enabled(); }
    void setSpellCheckEnabled(bool enabled);
    bool spellCheckAvailable() const { return m_spellChecker.available(); }
    int spellingErrorCount() const { return m_spellingErrorCount; }
    bool allSelected() const { return m_allSelected; }
    void setAllSelected(bool selected);
    bool autoSaveEnabled() const { return m_autoSaveEnabled; }
    void setAutoSaveEnabled(bool enabled);
    void setAutoSaveIntervalMs(int ms);
    QString findQuery() const { return m_findQuery; }
    void setFindQuery(const QString &query);
    bool findCaseSensitive() const { return m_findCaseSensitive; }
    void setFindCaseSensitive(bool cs);
    int findMatchCount() const { return m_findMatches.size(); }
    int findCurrentIndex() const { return m_findCurrentIndex; }
    int findActiveBlock() const;
    int findActiveStart() const;
    int findActiveLength() const;
    bool showNavigator() const { return m_showNavigator; }
    void setShowNavigator(bool show);
    bool showCorkboard() const { return m_showCorkboard; }
    void setShowCorkboard(bool show);
    int corkboardWidth() const { return m_corkboardWidth; }
    void setCorkboardWidth(int width);
    QString synopsis() const { return m_synopsis; }
    QString characterNotes() const { return m_characterNotes; }
    QVariantList characterProfiles() const { return m_characterProfiles; }
    SpellChecker *spellChecker() { return &m_spellChecker; }
    void startSpellChecker();
    QString statusMessage() const;
    bool statusIsError() const { return m_statusIsError; }

    int focusRequestId() const { return m_focusRequestId; }
    int focusRequestBlock() const { return m_focusRequestBlock; }
    int focusRequestCursor() const { return m_focusRequestCursor; }
    int viewRestoreId() const { return m_viewRestoreId; }
    int savedCursorBlock() const { return m_savedCursorBlock; }
    int savedCursorPos() const { return m_savedCursorPos; }
    int savedTopBlock() const { return m_savedTopBlock; }
    double savedTopOffset() const { return m_savedTopOffset; }

    const ScreenplayPrinter::PaginatedScript &paginated() const { return m_paginated; }
    const Screenplay::Document &document() const { return m_doc; }

    // File operations
    Q_INVOKABLE void newDocument();
    Q_INVOKABLE bool loadFromFile(const QString &path);
    Q_INVOKABLE bool saveToFile(const QString &path, bool isAutoSave = false);
    Q_INVOKABLE bool exportPdfToFile(const QString &path);
    Q_INVOKABLE bool exportHwpxToFile(const QString &path);
    Q_INVOKABLE void openWithDialog();
    Q_INVOKABLE void saveWithDialog();
    Q_INVOKABLE void saveAsWithDialog();
    Q_INVOKABLE void exportPdfWithDialog();
    Q_INVOKABLE void exportHwpxWithDialog();
    Q_INVOKABLE void clearStatus();
    Q_INVOKABLE void refreshTranslations();

    // Document editing actions
    Q_INVOKABLE void updateBlockText(int index, const QString &text);
    Q_INVOKABLE void setBlockType(int index, int type);
    Q_INVOKABLE void toggleFormat();
    Q_INVOKABLE void increaseFontSize();
    Q_INVOKABLE void decreaseFontSize();
    Q_INVOKABLE void resetFontSize();
    Q_INVOKABLE void handleEnter(int index, int cursorPos, const QString &currentText);
    Q_INVOKABLE void handleTab(int index, bool reverse = false);
    Q_INVOKABLE void handleBackspaceAtStart(int index, const QString &currentText);
    Q_INVOKABLE void addBlockAfter(int index, int type);
    Q_INVOKABLE void removeBlockAt(int index);
    Q_INVOKABLE void jumpToScene(int sceneIndex);
    Q_INVOKABLE void moveScene(int sceneIndex, int delta);
    Q_INVOKABLE void setTitlePage(const QString &title, const QString &credit, const QString &author,
                                  const QString &draftDate, const QString &contact);
    Q_INVOKABLE void applySuggestion(int index, const QString &suggestion);
    Q_INVOKABLE void dismissSuggestions();
    Q_INVOKABLE void requestFocus(int blockIndex, int cursorPos = -1);
    Q_INVOKABLE void updateEditorViewState(int cursorBlock, int cursorPos, int topBlock, double topOffset);
    Q_INVOKABLE void flushEditorViewState();
    Q_INVOKABLE void prepareEditorDocument(QObject *quickTextDoc, int blockType = 1, int blockIndex = -1);
    Q_INVOKABLE void findNext();
    Q_INVOKABLE void findPrevious();
    Q_INVOKABLE bool replaceCurrent(const QString &replacement);
    Q_INVOKABLE int replaceAll(const QString &replacement);
    Q_INVOKABLE void clearFind();
    Q_INVOKABLE QVariantMap spellInfoAt(int blockIndex, int cursorPos) const;
    Q_INVOKABLE void replaceSpellWord(int blockIndex, int start, int length, const QString &replacement);
    Q_INVOKABLE void addWordToDictionary(const QString &word);
    Q_INVOKABLE void ignoreSpellWord(const QString &word);
    Q_INVOKABLE int autoFixAllSpelling();
    Q_INVOKABLE QString plainBodyText() const;
    Q_INVOKABLE void copyAllBody();
    Q_INVOKABLE void cutAllBody();
    Q_INVOKABLE void clearAllBody();
    Q_INVOKABLE QString addNote(double x, double y);
    Q_INVOKABLE void updateNoteText(const QString &id, const QString &title, const QString &body);
    Q_INVOKABLE void moveNote(const QString &id, double x, double y);
    Q_INVOKABLE void resizeNote(const QString &id, double width, double height);
    Q_INVOKABLE void setNoteColor(const QString &id, const QString &color);
    Q_INVOKABLE void bringNoteToFront(const QString &id);
    Q_INVOKABLE void removeNote(const QString &id);
    Q_INVOKABLE void setSynopsisData(const QString &synopsis, const QString &characterNotes);
    Q_INVOKABLE void setSynopsisAndCharacters(const QString &synopsis, const QVariantList &profiles);
    Q_INVOKABLE QStringList scriptCharacters() const;
    Q_INVOKABLE QString lastFilePath() const;

    // Undo / Redo
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

signals:
    void scenesChanged();
    void activeBlockChanged();
    void formatChanged();
    void fontSizeChanged();
    void pageNumberOptionsChanged();
    void layoutMetricsChanged();
    void dirtyChanged();
    void fileChanged();
    void undoStateChanged();
    void titlePageChanged();
    void statsChanged();
    void previewChanged();
    void suggestionsChanged();
    void spellCheckChanged();
    void allSelectedChanged();
    void autoSaveChanged();
    void findChanged();
    void workspaceLayoutChanged();
    void notesChanged();
    void synopsisChanged();
    void statusChanged();
    void focusRequested();
    void viewStateRestoreRequested();

private:
    enum class StatusKind {
        None,
        Saved,
        AutoSaved,
        Opened,
        ExportedPdf,
        ExportedHwpx,
        OpenFailed,
        SaveFailed,
        ExportFailed,
        HwpxExportFailed,
        DialogError,
        FormatKorean,
        FormatHollywood,
        SpellFixed,
        SpellNothingToFix,
        CopiedAll,
        CutAll,
        ReplacedAll,
    };

    struct FindMatch {
        int blockIndex = -1;
        int start = 0;
        int length = 0;
    };

    void setStatus(StatusKind kind, const QString &arg = {}, bool isError = false, int count = 0);
    void recomputeSpellingErrors();
    void recomputeFindMatches(bool preferCurrentPosition = true);
    void syncSearchHighlight();
    void scheduleAutoSaveIfNeeded();
    void performAutoSave();
    void loadEditorViewStateForFile(const QString &scriptPath);
    void saveEditorViewStateNow() const;
    void pushUndoSnapshot(bool coalesce = false, int editingBlock = -1);
    void syncDocumentFromModel();
    void rebuildDerivedState();
    void updateDirty();
    void updateSuggestions(int index);
    void restoreSnapshot(const Screenplay::Document &snapshot, int focusBlock = -1);
    QString notesFilePathFor(const QString &scriptPath) const;
    void loadNotesForFile(const QString &scriptPath);
    void saveNotesToSidecar() const;

    Screenplay::Document m_doc;
    BlockModel m_model;
    NoteModel m_noteModel;
    ScreenplayPrinter::PaginatedScript m_paginated;
    QVariantList m_scenes;
    QStringList m_suggestions;

    QString m_filePath;
    QString m_savedFountain;
    bool m_dirty = false;
    int m_activeBlock = 0;
    int m_fontSizeHollywood = 12;
    int m_fontSizeKorean = 10;
    int m_pageNumberPosition = 1; // 0 = Top, 1 = Bottom
    bool m_pageNumberFromFirst = true;

    QVector<Screenplay::Document> m_undoStack;
    QVector<Screenplay::Document> m_redoStack;
    qint64 m_lastEditMs = 0;
    int m_lastEditBlock = -1;

    StatusKind m_statusKind = StatusKind::None;
    QString m_statusArg;
    int m_statusCount = 0;
    bool m_statusIsError = false;
    QTimer m_statusClearTimer;

    SpellChecker m_spellChecker;
    int m_spellingErrorCount = 0;
    bool m_allSelected = false;
    bool m_autoSaveEnabled = true;
    QTimer m_autoSaveTimer;
    QString m_findQuery;
    bool m_findCaseSensitive = false;
    QVector<FindMatch> m_findMatches;
    int m_findCurrentIndex = -1;
    bool m_showNavigator = true;
    bool m_showCorkboard = false;
    int m_corkboardWidth = 0;
    QString m_synopsis;
    QString m_characterNotes;
    QVariantList m_characterProfiles;

    int m_focusRequestId = 0;
    int m_focusRequestBlock = 0;
    int m_focusRequestCursor = -1;

    int m_viewRestoreId = 0;
    bool m_hasSavedViewState = false;
    int m_savedCursorBlock = 0;
    int m_savedCursorPos = 0;
    int m_savedTopBlock = 0;
    double m_savedTopOffset = 0.0;
    QTimer m_viewStateSaveTimer;

    FilePicker *m_picker = nullptr;
    Screenplay::FormatStyle m_defaultFormat = Screenplay::FormatStyle::Hollywood;
};
