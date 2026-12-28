#include "spellchecker.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTextCharFormat>
#include <QTextDocument>

#ifdef KONGMOVIE_HAVE_HUNSPELL
#include <hunspell.hxx>
#endif

namespace {

struct DictPair {
    QString aff;
    QString dic;
    bool isValid() const { return !aff.isEmpty() && !dic.isEmpty(); }
};

DictPair findDictionary(const QStringList &names) {
    const QString home = QDir::homePath();
    const QStringList dirs{
        home + "/.local/share/hunspell",
        QStringLiteral("/usr/share/hunspell"),
        QStringLiteral("/usr/share/myspell/dicts"),
        QStringLiteral("/usr/share/myspell"),
        home + "/.local/share/TelegramDesktop/tdata/dictionaries/ko_KR",
        home + "/.local/share/TelegramDesktop/tdata/dictionaries/en_US",
    };

    for (const QString &name : names) {
        for (const QString &dir : dirs) {
            const QString aff = dir + "/" + name + ".aff";
            const QString dic = dir + "/" + name + ".dic";
            if (QFileInfo::exists(aff) && QFileInfo::exists(dic))
                return {aff, dic};
        }
    }
    return {};
}

bool isAllUpperAcronym(const QString &word) {
    if (word.size() < 2 || word.size() > 6)
        return false;
    bool hasLetter = false;
    for (const QChar c : word) {
        if (c.isLetter()) {
            hasLetter = true;
            if (!c.isUpper())
                return false;
        } else if (c != '\'') {
            return false;
        }
    }
    return hasLetter;
}

const QSet<QString> &screenplayBuiltins() {
    static const QSet<QString> words{
        QStringLiteral("int"),       QStringLiteral("ext"),        QStringLiteral("est"),
        QStringLiteral("day"),       QStringLiteral("night"),      QStringLiteral("dawn"),
        QStringLiteral("dusk"),      QStringLiteral("later"),      QStringLiteral("continuous"),
        QStringLiteral("morning"),   QStringLiteral("evening"),    QStringLiteral("afternoon"),
        QStringLiteral("cut"),       QStringLiteral("fade"),       QStringLiteral("dissolve"),
        QStringLiteral("smash"),     QStringLiteral("intercut"),   QStringLiteral("montage"),
        QStringLiteral("cont'd"),    QStringLiteral("pov"),        QStringLiteral("sfx"),
        QStringLiteral("bgm"),       QStringLiteral("vfx"),        QStringLiteral("cgi"),
        QStringLiteral("rec"),       QStringLiteral("cctv"),       QStringLiteral("ok"),
    };
    return words;
}

const QStringList &koreanParticles() {
    static const QStringList particles{
        QStringLiteral("이었습니다"), QStringLiteral("이었어요"), QStringLiteral("이잖아요"),
        QStringLiteral("이거든요"),   QStringLiteral("으로부터"), QStringLiteral("에게서"),
        QStringLiteral("한테서"),     QStringLiteral("에서는"),   QStringLiteral("에서도"),
        QStringLiteral("에게는"),     QStringLiteral("에게도"),   QStringLiteral("한테는"),
        QStringLiteral("한테도"),     QStringLiteral("으로는"),   QStringLiteral("으로도"),
        QStringLiteral("이라도"),     QStringLiteral("까지는"),   QStringLiteral("부터는"),
        QStringLiteral("처럼은"),     QStringLiteral("보다는"),   QStringLiteral("이라는"),
        QStringLiteral("이라고"),     QStringLiteral("입니다"),   QStringLiteral("이에요"),
        QStringLiteral("이잖아"),     QStringLiteral("이거든"),   QStringLiteral("이구나"),
        QStringLiteral("이라면"),     QStringLiteral("이었어"),   QStringLiteral("이었다"),
        QStringLiteral("이었던"),     QStringLiteral("이었지"),   QStringLiteral("이었죠"),
        QStringLiteral("일까요"),     QStringLiteral("인가요"),   QStringLiteral("였어요"),
        QStringLiteral("잖아요"),     QStringLiteral("거든요"),   QStringLiteral("이랑"),
        QStringLiteral("하고"),       QStringLiteral("에게"),     QStringLiteral("한테"),
        QStringLiteral("에서"),       QStringLiteral("으로"),     QStringLiteral("까지"),
        QStringLiteral("부터"),       QStringLiteral("처럼"),     QStringLiteral("보다"),
        QStringLiteral("라고"),       QStringLiteral("라는"),     QStringLiteral("예요"),
        QStringLiteral("이야"),       QStringLiteral("이다"),     QStringLiteral("이죠"),
        QStringLiteral("이지"),       QStringLiteral("이네"),     QStringLiteral("인가"),
        QStringLiteral("인지"),       QStringLiteral("인데"),     QStringLiteral("이면"),
        QStringLiteral("일까"),       QStringLiteral("라면"),     QStringLiteral("구나"),
        QStringLiteral("잖아"),       QStringLiteral("거든"),     QStringLiteral("였어"),
        QStringLiteral("였다"),       QStringLiteral("였던"),     QStringLiteral("였지"),
        QStringLiteral("였죠"),       QStringLiteral("이"),       QStringLiteral("가"),
        QStringLiteral("은"),         QStringLiteral("는"),       QStringLiteral("을"),
        QStringLiteral("를"),         QStringLiteral("의"),       QStringLiteral("에"),
        QStringLiteral("께"),         QStringLiteral("와"),       QStringLiteral("과"),
        QStringLiteral("랑"),         QStringLiteral("도"),       QStringLiteral("만"),
        QStringLiteral("로"),         QStringLiteral("야"),       QStringLiteral("아"),
        QStringLiteral("다"),         QStringLiteral("죠"),       QStringLiteral("지"),
        QStringLiteral("네"),         QStringLiteral("면"),       QStringLiteral("씨"),
        QStringLiteral("님"),
    };
    return particles;
}

bool containsHangul(const QString &word) {
    for (const QChar c : word) {
        if (c.script() == QChar::Script_Hangul)
            return true;
    }
    return false;
}

bool endsWithHangulBatchim(const QString &word) {
    if (word.isEmpty())
        return false;
    const ushort code = word.back().unicode();
    if (code < 0xAC00 || code > 0xD7A3)
        return false;
    return ((code - 0xAC00) % 28) != 0;
}

} // namespace

SpellChecker::SpellChecker(QObject *parent)
    : QObject(parent) {
    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!cfgDir.isEmpty())
        m_userDicPath = cfgDir + "/user.dic";
    else
        m_userDicPath = QDir::homePath() + "/.config/kongmovie/user.dic";

    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        m_enabled = settings.value("spellCheckEnabled", true).toBool();
    }
    loadUserDictionary();
}

SpellChecker::~SpellChecker() {
    m_destroying.store(true);
    if (m_loaderThread.joinable())
        m_loaderThread.join();
}

void SpellChecker::setEnabled(bool enabled) {
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("spellCheckEnabled", m_enabled);
        settings.sync();
    }
    emit enabledChanged();
    emit revisionChanged();
}

void SpellChecker::setUserDictionaryPath(const QString &path) {
    m_userDicPath = path;
    m_userWords.clear();
    m_cache.clear();
    loadUserDictionary();
    emit revisionChanged();
}

void SpellChecker::loadDictionariesAsync() {
#ifdef KONGMOVIE_HAVE_HUNSPELL
    if (m_loading || available())
        return;
    m_loading = true;

    const DictPair koPair = findDictionary({QStringLiteral("ko_KR"), QStringLiteral("ko")});
    const DictPair enPair = findDictionary({QStringLiteral("en_US"), QStringLiteral("en_GB"), QStringLiteral("en")});
    if (!koPair.isValid() && !enPair.isValid()) {
        m_loading = false;
        emit revisionChanged();
        return;
    }

    if (m_loaderThread.joinable())
        m_loaderThread.join();

    m_loaderThread = std::thread([this, koPair, enPair]() {
        std::unique_ptr<Hunspell> ko;
        std::unique_ptr<Hunspell> en;
        if (koPair.isValid() && !m_destroying.load())
            ko = std::make_unique<Hunspell>(koPair.aff.toUtf8().constData(), koPair.dic.toUtf8().constData());
        if (enPair.isValid() && !m_destroying.load())
            en = std::make_unique<Hunspell>(enPair.aff.toUtf8().constData(), enPair.dic.toUtf8().constData());
        if (m_destroying.load())
            return;

        auto *rawKo = ko.release();
        auto *rawEn = en.release();
        QMetaObject::invokeMethod(
            this,
            [this, rawKo, rawEn]() {
                finishAsyncLoad(std::unique_ptr<Hunspell>(rawKo), std::unique_ptr<Hunspell>(rawEn));
            },
            Qt::QueuedConnection);
    });
#else
    emit revisionChanged();
#endif
}

bool SpellChecker::loadDictionariesSync(const QString &koAff, const QString &koDic,
                                        const QString &enAff, const QString &enDic) {
#ifdef KONGMOVIE_HAVE_HUNSPELL
    if (m_loaderThread.joinable())
        m_loaderThread.join();
    m_loading = false;
    m_ko.reset();
    m_en.reset();
    if (!koAff.isEmpty() && !koDic.isEmpty() && QFileInfo::exists(koAff) && QFileInfo::exists(koDic))
        m_ko = std::make_unique<Hunspell>(koAff.toUtf8().constData(), koDic.toUtf8().constData());
    if (!enAff.isEmpty() && !enDic.isEmpty() && QFileInfo::exists(enAff) && QFileInfo::exists(enDic))
        m_en = std::make_unique<Hunspell>(enAff.toUtf8().constData(), enDic.toUtf8().constData());
    m_cache.clear();
    emit revisionChanged();
    return available();
#else
    Q_UNUSED(koAff);
    Q_UNUSED(koDic);
    Q_UNUSED(enAff);
    Q_UNUSED(enDic);
    return false;
#endif
}

void SpellChecker::finishAsyncLoad(std::unique_ptr<Hunspell> ko, std::unique_ptr<Hunspell> en) {
    m_loading = false;
    m_ko = std::move(ko);
    m_en = std::move(en);
    m_cache.clear();
    emit revisionChanged();
}

bool SpellChecker::isCheckableBlockType(Screenplay::BlockType type) {
    return type == Screenplay::BlockType::Action
        || type == Screenplay::BlockType::Dialogue
        || type == Screenplay::BlockType::Parenthetical
        || type == Screenplay::BlockType::SceneHeading;
}

bool SpellChecker::matchesKoreanStemSuffix(const QString &stem, const QString &suffix) const {
    if (suffix.isEmpty())
        return true;

    // Direct match against common Korean particles, copulas, and honorifics
    // (also works with minimal test dictionaries).
    if (koreanParticles().contains(suffix))
        return true;

    // Honorific/vocative + particle/copula (e.g. "경은씨입니다", "경은님의", "경은이가", "경은이한테").
    const bool hasBatchim = endsWithHangulBatchim(stem);
    if (suffix.startsWith(QStringLiteral("씨")) || suffix.startsWith(QStringLiteral("님"))) {
        const QString rest = suffix.mid(1);
        if (rest.isEmpty() || matchesKoreanStemSuffix(suffix.left(1), rest))
            return true;
    }
    if (hasBatchim && suffix.size() > 1 && suffix.startsWith(QStringLiteral("이"))) {
        const QString rest = suffix.mid(1);
        if (koreanParticles().contains(rest))
            return true;
    }

    // Morphological validation via Hunspell: substitute the unknown Hangul noun
    // stem with a standard Korean noun matching final-consonant (받침) parity
    // ("사람" for 받침 O, "친구" for 받침 X), so all valid Korean particles and
    // copula inflections ("입니다", "이잖아요", "이었습니다", ...) are accepted
    // while genuine suffix typos ("임니다") are still caught.
    if (m_ko && containsHangul(stem)) {
        const QString proxy = hasBatchim ? QStringLiteral("사람") : QStringLiteral("친구");
        if (isCorrectWord(proxy + suffix, true))
            return true;
        if (hasBatchim && suffix.size() > 1 && suffix.startsWith(QStringLiteral("이"))) {
            if (isCorrectWord(QStringLiteral("친구") + suffix.mid(1), true))
                return true;
        }
    }

    return false;
}

bool SpellChecker::isKnownStemWithKoreanSuffix(const QString &word) const {
    if (m_characterNames.isEmpty() && m_userWords.isEmpty())
        return false;
    const QString lower = word.toLower();
    if (m_characterNames.contains(lower) || m_userWords.contains(lower))
        return true;

    if (!containsHangul(lower))
        return false;

    auto checkSet = [&](const QSet<QString> &stems) {
        for (const QString &stem : stems) {
            if (stem.size() >= 2 && lower.size() > stem.size() && lower.startsWith(stem)) {
                if (matchesKoreanStemSuffix(stem, lower.mid(stem.size())))
                    return true;
            }
        }
        return false;
    };

    return checkSet(m_characterNames) || checkSet(m_userWords);
}

bool SpellChecker::isCorrectWord(const QString &word, bool isHangul) const {
#ifdef KONGMOVIE_HAVE_HUNSPELL
    const QString key = (isHangul ? QStringLiteral("k:") : QStringLiteral("e:")) + word;
    if (const auto it = m_cache.constFind(key); it != m_cache.constEnd())
        return *it;

    bool ok = true;
    if (isHangul) {
        if (m_ko) {
            const std::string utf8 = word.normalized(QString::NormalizationForm_C).toUtf8().toStdString();
            ok = m_ko->spell(utf8);
        }
    } else {
        if (m_en) {
            const std::string utf8 = word.toUtf8().toStdString();
            ok = m_en->spell(utf8);
            if (!ok && word == word.toUpper()) {
                // Hollywood scene headings are all-caps; accept valid lowercase or title-case words.
                const QString lower = word.toLower();
                ok = m_en->spell(lower.toUtf8().toStdString());
                if (!ok && !lower.isEmpty()) {
                    QString title = lower;
                    title[0] = title[0].toUpper();
                    ok = m_en->spell(title.toUtf8().toStdString());
                }
            }
        }
    }

    if (m_cache.size() > 8192)
        m_cache.clear();
    m_cache.insert(key, ok);
    return ok;
#else
    Q_UNUSED(word);
    Q_UNUSED(isHangul);
    return true;
#endif
}

QVector<SpellChecker::Misspelling> SpellChecker::findMisspellings(const QString &text,
                                                                  Screenplay::BlockType type) const {
    QVector<Misspelling> result;
    if (!m_enabled || !available() || !isCheckableBlockType(type) || text.isEmpty())
        return result;

    // Skip standard leading scene-heading prefixes ("S#1. ", "INT. ", "EXT. ", "INT./EXT. ").
    int scanFrom = 0;
    if (type == Screenplay::BlockType::SceneHeading) {
        static const QRegularExpression prefixRe(
            R"(^\s*(?:S#\s*\d*[A-Za-z]?\.?\s*|씬\s*\d+\.?\s*|#\s*\d+\.?\s*|(?:INT\.?/EXT|I/E|INT|EXT|EST)\.?\s+))",
            QRegularExpression::CaseInsensitiveOption);
        const auto m = prefixRe.match(text);
        if (m.hasMatch())
            scanFrom = static_cast<int>(m.capturedEnd());
    }

    // Match contiguous Hangul words or Latin words (with optional internal apostrophes).
    static const QRegularExpression wordRe(R"(([가-힣]+|[A-Za-z]+(?:['’][A-Za-z]+)*))");
    auto it = wordRe.globalMatch(text, scanFrom);
    while (it.hasNext()) {
        const auto match = it.next();
        const QString word = match.captured(1);
        const int start = static_cast<int>(match.capturedStart(1));
        const int len = static_cast<int>(match.capturedLength(1));

        const bool isHangul = containsHangul(word);
        if (!isHangul && word.size() < 2)
            continue;
        if (isHangul && word.size() < 2)
            continue;

        const QString lower = word.toLower();
        if (m_userWords.contains(lower) || m_ignoredWords.contains(lower))
            continue;
        if (isKnownStemWithKoreanSuffix(word))
            continue;
        if (!isHangul && (screenplayBuiltins().contains(lower) || isAllUpperAcronym(word)))
            continue;
        if (isHangul && !m_ko)
            continue;
        if (!isHangul && !m_en)
            continue;

        if (!isCorrectWord(word, isHangul))
            result.push_back({start, len, word});
    }

    return result;
}

QStringList SpellChecker::suggestionsFor(const QString &word, int maxCount) const {
    QStringList out;
#ifdef KONGMOVIE_HAVE_HUNSPELL
    if (word.trimmed().isEmpty() || maxCount <= 0)
        return out;

    const bool isHangul = containsHangul(word);
    Hunspell *dict = isHangul ? m_ko.get() : m_en.get();
    if (!dict)
        return out;

    const QString normalized = word.normalized(QString::NormalizationForm_C);
    QSet<QString> seen;

    // If a Hangul word starts with a known character/user stem and has a misspelled
    // Korean suffix (e.g. "경은임니다"), suggest corrections via stem proxy ("경은입니다").
    if (isHangul && m_ko) {
        const QString lower = normalized.toLower();
        auto tryStemSuggestions = [&](const QSet<QString> &stems) {
            for (const QString &stem : stems) {
                if (stem.size() >= 2 && lower.size() > stem.size() && lower.startsWith(stem)) {
                    const QString proxy = endsWithHangulBatchim(stem) ? QStringLiteral("사람") : QStringLiteral("친구");
                    const QString suffix = normalized.mid(stem.size());
                    const std::vector<std::string> proxyRaw = m_ko->suggest((proxy + suffix).toUtf8().toStdString());
                    for (const std::string &s : proxyRaw) {
                        const QString cand = QString::fromUtf8(s.c_str()).normalized(QString::NormalizationForm_C).trimmed();
                        if (!cand.startsWith(proxy))
                            continue;
                        const QString rebuilt = normalized.left(stem.size()) + cand.mid(proxy.size());
                        if (rebuilt.isEmpty() || rebuilt == word || seen.contains(rebuilt))
                            continue;
                        seen.insert(rebuilt);
                        out.push_back(rebuilt);
                        if (out.size() >= maxCount)
                            return;
                    }
                }
            }
        };
        tryStemSuggestions(m_characterNames);
        if (out.size() < maxCount)
            tryStemSuggestions(m_userWords);
    }

    const std::vector<std::string> raw = dict->suggest(normalized.toUtf8().toStdString());
    for (const std::string &s : raw) {
        const QString cand = QString::fromUtf8(s.c_str()).normalized(QString::NormalizationForm_C).trimmed();
        if (cand.isEmpty() || cand == word || seen.contains(cand))
            continue;
        seen.insert(cand);
        out.push_back(cand);
        if (out.size() >= maxCount)
            break;
    }
#else
    Q_UNUSED(word);
    Q_UNUSED(maxCount);
#endif
    return out;
}

void SpellChecker::setCharacterNames(const QSet<QString> &names) {
    if (m_characterNames == names)
        return;
    m_characterNames = names;
    m_cache.clear();
    emit revisionChanged();
}

void SpellChecker::addUserWord(const QString &word) {
    const QString lower = word.trimmed().toLower();
    if (lower.isEmpty() || m_userWords.contains(lower))
        return;
    m_userWords.insert(lower);
    m_cache.clear();
    saveUserWord(word.trimmed());
    emit revisionChanged();
}

void SpellChecker::ignoreWord(const QString &word) {
    const QString lower = word.trimmed().toLower();
    if (lower.isEmpty() || m_ignoredWords.contains(lower))
        return;
    m_ignoredWords.insert(lower);
    m_cache.clear();
    emit revisionChanged();
}

void SpellChecker::clearIgnoredWords() {
    if (m_ignoredWords.isEmpty())
        return;
    m_ignoredWords.clear();
    m_cache.clear();
    emit revisionChanged();
}

void SpellChecker::loadUserDictionary() {
    if (m_userDicPath.isEmpty())
        return;
    QFile file(m_userDicPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (!line.isEmpty())
            m_userWords.insert(line.toLower());
    }
}

void SpellChecker::saveUserWord(const QString &word) {
    if (m_userDicPath.isEmpty() || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        return;
    QDir().mkpath(QFileInfo(m_userDicPath).absolutePath());
    QFile file(m_userDicPath);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(word.toUtf8());
        file.write("\n");
    }
}

SpellHighlighter::SpellHighlighter(QTextDocument *document, SpellChecker *checker,
                                   Screenplay::BlockType initialType)
    : QSyntaxHighlighter(document), m_checker(checker), m_blockType(initialType) {
    if (m_checker) {
        connect(m_checker, &SpellChecker::revisionChanged, this, [this] {
            if (this->document())
                rehighlight();
        });
    }
}

void SpellHighlighter::setBlockType(Screenplay::BlockType type) {
    if (m_blockType == type)
        return;
    m_blockType = type;
    if (m_checker && m_checker->enabled() && m_checker->available())
        rehighlight();
}

void SpellHighlighter::highlightBlock(const QString &text) {
    if (!m_checker || !m_checker->enabled() || !m_checker->available())
        return;
    const auto misspellings = m_checker->findMisspellings(text, m_blockType);
    if (misspellings.isEmpty())
        return;

    QTextCharFormat fmt;
    fmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    fmt.setUnderlineColor(QColor("#e53935"));
    for (const auto &m : misspellings)
        setFormat(m.start, m.length, fmt);
}
