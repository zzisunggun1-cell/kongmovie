#pragma once

#include "screenplay.h"

#include <QColor>
#include <QHash>
#include <QLibrary>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>

class Hunspell;
class QTextDocument;

// Offline Korean + English spellchecker (Hunspell) combined with Korean
// spacing correction (Kiwi via runtime C API). Loads dictionaries and models
// off the GUI thread so app startup stays instant.
class SpellChecker : public QObject {
    Q_OBJECT

public:
    struct Misspelling {
        int start = 0;
        int length = 0;
        QString word;
        bool isSpacing = false;
        QString spacingSuggestion;
    };

    explicit SpellChecker(QObject *parent = nullptr);
    ~SpellChecker() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    bool available() const { return m_ko != nullptr || m_en != nullptr || spacingAvailable(); }
    bool spacingAvailable() const { return m_kiwiHandle != nullptr || static_cast<bool>(m_spacingHook); }
    bool loading() const { return m_loading; }

    void loadDictionariesAsync();
    // Deterministic synchronous loaders for unit tests.
    bool loadDictionariesSync(const QString &koAff, const QString &koDic,
                              const QString &enAff = {}, const QString &enDic = {});
    void setSpacingHook(std::function<QString(const QString &)> hook);
    void setUserDictionaryPath(const QString &path);

    static bool isCheckableBlockType(Screenplay::BlockType type);

    QVector<Misspelling> findMisspellings(const QString &text, Screenplay::BlockType type) const;
    QStringList suggestionsFor(const QString &word, int maxCount = 6) const;

    void setCharacterNames(const QSet<QString> &names);
    void addUserWord(const QString &word);
    void ignoreWord(const QString &word);
    void clearIgnoredWords();

    void setSearchHighlight(const QString &query, bool caseSensitive,
                            int activeBlock, int activeStart, int activeLength);
    QString searchQuery() const { return m_searchQuery; }
    bool searchCaseSensitive() const { return m_searchCaseSensitive; }
    int searchActiveBlock() const { return m_searchActiveBlock; }
    int searchActiveStart() const { return m_searchActiveStart; }
    int searchActiveLength() const { return m_searchActiveLength; }

signals:
    void enabledChanged();
    void revisionChanged();
    void searchHighlightChanged();

private:
    struct KiwiApi {
        using InitFn = void *(*)(const char *, int, int, int);
        using SpaceFn = const char *(*)(void *, const char *, int);
        using FreeStringFn = int (*)(const char *);
        using CloseFn = int (*)(void *);

        std::unique_ptr<QLibrary> lib;
        InitFn init = nullptr;
        SpaceFn space = nullptr;
        FreeStringFn freeString = nullptr;
        CloseFn close = nullptr;
        bool isValid() const { return lib && init && space && freeString && close; }
    };

    bool isCorrectWord(const QString &word, bool isHangul) const;
    bool isKnownStemWithKoreanSuffix(const QString &word) const;
    bool matchesKoreanStemSuffix(const QString &stem, const QString &suffix) const;
    QHash<int, QString> spacingCorrectionsFor(const QString &text) const;
    QString runKiwiSpace(const QString &text) const;
    void loadUserDictionary();
    void saveUserWord(const QString &word);
    void finishHunspellLoad(std::unique_ptr<Hunspell> ko, std::unique_ptr<Hunspell> en);
    void finishKiwiLoad(std::unique_ptr<KiwiApi> api, void *handle);
    void closeKiwi();

    std::unique_ptr<Hunspell> m_ko;
    std::unique_ptr<Hunspell> m_en;
    std::unique_ptr<KiwiApi> m_kiwiApi;
    void *m_kiwiHandle = nullptr;
    std::function<QString(const QString &)> m_spacingHook;

    std::thread m_loaderThread;
    std::atomic<bool> m_destroying{false};

    bool m_enabled = true;
    bool m_loading = false;
    QString m_userDicPath;
    QSet<QString> m_userWords;
    QSet<QString> m_ignoredWords;
    QSet<QString> m_characterNames;
    mutable QHash<QString, bool> m_cache;
    mutable QHash<QString, QHash<int, QString>> m_spacingCache;

    QString m_searchQuery;
    bool m_searchCaseSensitive = false;
    int m_searchActiveBlock = -1;
    int m_searchActiveStart = -1;
    int m_searchActiveLength = 0;
};

// Highlights spelling errors (red wave), Korean spacing errors (green wave),
// and Find/Replace search matches inside a BlockRow's TextEdit.
class SpellHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    SpellHighlighter(QTextDocument *document, SpellChecker *checker,
                     Screenplay::BlockType initialType = Screenplay::BlockType::Action,
                     int blockIndex = -1);

    void setBlockType(Screenplay::BlockType type);
    Screenplay::BlockType blockType() const { return m_blockType; }
    void setBlockIndex(int index);

protected:
    void highlightBlock(const QString &text) override;

private:
    SpellChecker *m_checker = nullptr;
    Screenplay::BlockType m_blockType = Screenplay::BlockType::Action;
    int m_blockIndex = -1;
};
