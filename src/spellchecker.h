#pragma once

#include "screenplay.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QVector>
#include <atomic>
#include <memory>
#include <thread>

class Hunspell;
class QTextDocument;

// Offline Korean + English spellchecker backed by Hunspell.
// Loads dictionaries off the GUI thread so app startup stays instant, caches
// word lookups, and automatically ignores screenplay character names and tags.
class SpellChecker : public QObject {
    Q_OBJECT

public:
    struct Misspelling {
        int start = 0;
        int length = 0;
        QString word;
    };

    explicit SpellChecker(QObject *parent = nullptr);
    ~SpellChecker() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

    bool available() const { return m_ko != nullptr || m_en != nullptr; }
    bool loading() const { return m_loading; }

    void loadDictionariesAsync();
    // Deterministic synchronous loader for unit tests (avoids system dict dependency).
    bool loadDictionariesSync(const QString &koAff, const QString &koDic,
                              const QString &enAff = {}, const QString &enDic = {});
    void setUserDictionaryPath(const QString &path);

    static bool isCheckableBlockType(Screenplay::BlockType type);

    QVector<Misspelling> findMisspellings(const QString &text, Screenplay::BlockType type) const;
    QStringList suggestionsFor(const QString &word, int maxCount = 6) const;

    void setCharacterNames(const QSet<QString> &names);
    void addUserWord(const QString &word);
    void ignoreWord(const QString &word);
    void clearIgnoredWords();

signals:
    void enabledChanged();
    void revisionChanged();

private:
    bool isCorrectWord(const QString &word, bool isHangul) const;
    bool isKnownStemWithKoreanSuffix(const QString &word) const;
    bool matchesKoreanStemSuffix(const QString &stem, const QString &suffix) const;
    void loadUserDictionary();
    void saveUserWord(const QString &word);
    void finishAsyncLoad(std::unique_ptr<Hunspell> ko, std::unique_ptr<Hunspell> en);

    std::unique_ptr<Hunspell> m_ko;
    std::unique_ptr<Hunspell> m_en;
    std::thread m_loaderThread;
    std::atomic<bool> m_destroying{false};

    bool m_enabled = true;
    bool m_loading = false;
    QString m_userDicPath;
    QSet<QString> m_userWords;
    QSet<QString> m_ignoredWords;
    QSet<QString> m_characterNames;
    mutable QHash<QString, bool> m_cache;
};

// Highlights misspelled words with a red wavy underline inside a BlockRow's
// TextEdit without modifying the underlying QTextDocument text.
class SpellHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    SpellHighlighter(QTextDocument *document, SpellChecker *checker,
                     Screenplay::BlockType initialType = Screenplay::BlockType::Action);

    void setBlockType(Screenplay::BlockType type);
    Screenplay::BlockType blockType() const { return m_blockType; }

protected:
    void highlightBlock(const QString &text) override;

private:
    SpellChecker *m_checker = nullptr;
    Screenplay::BlockType m_blockType = Screenplay::BlockType::Action;
};
