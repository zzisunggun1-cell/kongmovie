#include "spellchecker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTextCharFormat>
#include <QTextDocument>
#include <algorithm>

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
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList dirs{
        appDir + "/hunspell",
        appDir + "/../Resources/hunspell",
        appDir + "/../share/hunspell",
        appDir + "/../share/kongmovie/hunspell",
        home + "/.local/share/hunspell",
        QStringLiteral("/opt/homebrew/share/hunspell"),
        QStringLiteral("/usr/local/share/hunspell"),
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

QString findKiwiLibrary() {
    const QString home = QDir::homePath();
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{
#if defined(Q_OS_MACOS)
        appDir + "/../Frameworks/libkiwi.dylib",
        appDir + "/../Resources/kiwi/libkiwi.dylib",
        home + "/.local/lib/libkiwi.dylib",
        QStringLiteral("/opt/homebrew/lib/libkiwi.dylib"),
        QStringLiteral("/usr/local/lib/libkiwi.dylib"),
#elif defined(Q_OS_WIN)
        appDir + "/kiwi.dll",
        appDir + "/libkiwi.dll",
        appDir + "/kiwi/kiwi.dll",
        home + "/.local/lib/kiwi.dll",
        home + "/.local/lib/libkiwi.dll",
#else
        appDir + "/../lib/libkiwi.so",
        appDir + "/../lib/kongmovie/libkiwi.so",
        home + "/.local/lib/libkiwi.so",
        QStringLiteral("/usr/local/lib/libkiwi.so"),
        QStringLiteral("/usr/lib/libkiwi.so"),
#endif
    };
    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            return path;
    }
    return {};
}

QString findKiwiModelDir() {
    const QString home = QDir::homePath();
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates{
        appDir + "/kiwi/models/cong/base",
        appDir + "/../Resources/kiwi/models/cong/base",
        appDir + "/../share/kiwi/models/cong/base",
        appDir + "/../share/kongmovie/kiwi/models/cong/base",
        home + "/.local/share/kiwi/models/cong/base",
        home + "/.local/share/kiwi/model",
        QStringLiteral("/opt/homebrew/share/kiwi/models/cong/base"),
        QStringLiteral("/usr/share/kiwi/models/cong/base"),
        QStringLiteral("/usr/local/share/kiwi/models/cong/base"),
    };
    for (const QString &dir : candidates) {
        if (QFileInfo::exists(dir + "/cong.mdl") || QFileInfo::exists(dir + "/default.dict"))
            return dir;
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

bool isTwoSyllableSplittablePrefix(const QString &word) {
    if (word.size() != 2)
        return false;
    const QChar first = word[0];
    return first == QChar(0xC548)  // 안
        || first == QChar(0xBABB)  // 못
        || first == QChar(0xC798)  // 잘
        || first == QChar(0xB354)  // 더
        || first == QChar(0xB2E4); // 다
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
    closeKiwi();
}

void SpellChecker::closeKiwi() {
    if (m_kiwiHandle && m_kiwiApi && m_kiwiApi->close)
        m_kiwiApi->close(m_kiwiHandle);
    m_kiwiHandle = nullptr;
    m_kiwiApi.reset();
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
    m_spacingCache.clear();
    loadUserDictionary();
    emit revisionChanged();
}

void SpellChecker::setSpacingHook(std::function<QString(const QString &)> hook) {
    m_spacingHook = std::move(hook);
    m_spacingCache.clear();
    emit revisionChanged();
}

void SpellChecker::loadDictionariesAsync() {
    if (m_loading || (m_ko && m_kiwiHandle))
        return;
    m_loading = true;

    const DictPair koPair = findDictionary({QStringLiteral("ko_KR"), QStringLiteral("ko")});
    const DictPair enPair = findDictionary({QStringLiteral("en_US"), QStringLiteral("en_GB"), QStringLiteral("en")});
    const QString kiwiLibPath = findKiwiLibrary();
    const QString kiwiModelPath = findKiwiModelDir();

    if (!koPair.isValid() && !enPair.isValid() && (kiwiLibPath.isEmpty() || kiwiModelPath.isEmpty())) {
        m_loading = false;
        emit revisionChanged();
        return;
    }

    if (m_loaderThread.joinable())
        m_loaderThread.join();

    m_loaderThread = std::thread([this, koPair, enPair, kiwiLibPath, kiwiModelPath]() {
        // Stage 1: Load Hunspell (~200ms) and publish immediately so spelling
        // underlines appear almost right away.
#ifdef KONGMOVIE_HAVE_HUNSPELL
        std::unique_ptr<Hunspell> ko;
        std::unique_ptr<Hunspell> en;
        if (koPair.isValid() && !m_destroying.load())
            ko = std::make_unique<Hunspell>(koPair.aff.toUtf8().constData(), koPair.dic.toUtf8().constData());
        if (enPair.isValid() && !m_destroying.load())
            en = std::make_unique<Hunspell>(enPair.aff.toUtf8().constData(), enPair.dic.toUtf8().constData());
        if (m_destroying.load())
            return;

        if (ko || en) {
            auto *rawKo = ko.release();
            auto *rawEn = en.release();
            QMetaObject::invokeMethod(
                this,
                [this, rawKo, rawEn]() {
                    finishHunspellLoad(std::unique_ptr<Hunspell>(rawKo), std::unique_ptr<Hunspell>(rawEn));
                },
                Qt::QueuedConnection);
        }
#endif

        // Stage 2: Load Kiwi Korean spacing model (~2s) in the background.
        std::unique_ptr<KiwiApi> api;
        void *handle = nullptr;
        if (!kiwiLibPath.isEmpty() && !kiwiModelPath.isEmpty() && !m_destroying.load()) {
            auto candidate = std::make_unique<KiwiApi>();
            candidate->lib = std::make_unique<QLibrary>(kiwiLibPath);
            if (candidate->lib->load()) {
                candidate->init = reinterpret_cast<KiwiApi::InitFn>(candidate->lib->resolve("kiwi_init"));
                candidate->space = reinterpret_cast<KiwiApi::SpaceFn>(candidate->lib->resolve("kiwi_space"));
                candidate->freeString = reinterpret_cast<KiwiApi::FreeStringFn>(candidate->lib->resolve("kiwi_free_string"));
                candidate->close = reinterpret_cast<KiwiApi::CloseFn>(candidate->lib->resolve("kiwi_close"));
                if (candidate->isValid() && !m_destroying.load()) {
                    // KIWI_BUILD_DEFAULT = 15, KIWI_DIALECT_STANDARD = 0.
                    handle = candidate->init(kiwiModelPath.toUtf8().constData(), 2, 15, 0);
                    if (handle)
                        api = std::move(candidate);
                }
            }
        }

        if (m_destroying.load()) {
            if (handle && api && api->close)
                api->close(handle);
            return;
        }

        auto *rawApi = api.release();
        QMetaObject::invokeMethod(
            this,
            [this, rawApi, handle]() {
                finishKiwiLoad(std::unique_ptr<KiwiApi>(rawApi), handle);
            },
            Qt::QueuedConnection);
    });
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
    m_spacingCache.clear();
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

void SpellChecker::finishHunspellLoad(std::unique_ptr<Hunspell> ko, std::unique_ptr<Hunspell> en) {
    m_ko = std::move(ko);
    m_en = std::move(en);
    m_cache.clear();
    m_spacingCache.clear();
    emit revisionChanged();
}

void SpellChecker::finishKiwiLoad(std::unique_ptr<KiwiApi> api, void *handle) {
    m_loading = false;
    closeKiwi();
    m_kiwiApi = std::move(api);
    m_kiwiHandle = handle;
    m_spacingCache.clear();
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

    if (koreanParticles().contains(suffix))
        return true;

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

QString SpellChecker::runKiwiSpace(const QString &text) const {
    if (m_spacingHook)
        return m_spacingHook(text);
    if (!m_kiwiHandle || !m_kiwiApi || !m_kiwiApi->isValid())
        return text;
    // reset_whitespace=0 inserts missing spaces without aggressively merging
    // intentional author whitespace in creative screenplay prose.
    const QByteArray utf8 = text.normalized(QString::NormalizationForm_C).toUtf8();
    const char *raw = m_kiwiApi->space(m_kiwiHandle, utf8.constData(), 0);
    if (!raw)
        return text;
    const QString out = QString::fromUtf8(raw).normalized(QString::NormalizationForm_C);
    m_kiwiApi->freeString(raw);
    return out;
}

QHash<int, QString> SpellChecker::spacingCorrectionsFor(const QString &text) const {
    if (!spacingAvailable() || text.isEmpty() || !containsHangul(text))
        return {};
    if (const auto it = m_spacingCache.constFind(text); it != m_spacingCache.constEnd())
        return *it;

    // Substitute screenplay character names with standard Korean names matching
    // final-consonant parity ("지훈" / "민수") so Kiwi never splits character
    // names from their particles (e.g. "경은이" -> "경은 이").
    struct Sub {
        int origStart = 0;
        int origLen = 0;
        int proxyStart = 0;
        int proxyLen = 0;
    };
    QString proxyText = text;
    QVector<Sub> subs;
    if (!m_characterNames.isEmpty()) {
        QStringList sortedNames;
        for (const QString &n : m_characterNames) {
            if (n.size() >= 2 && containsHangul(n))
                sortedNames.push_back(n);
        }
        std::sort(sortedNames.begin(), sortedNames.end(),
                  [](const QString &a, const QString &b) { return a.size() > b.size(); });

        if (!sortedNames.isEmpty()) {
            proxyText.clear();
            proxyText.reserve(text.size());
            int i = 0;
            while (i < text.size()) {
                bool matched = false;
                if (i == 0 || !text[i - 1].isLetter()) {
                    for (const QString &name : sortedNames) {
                        if (text.mid(i, name.size()).compare(name, Qt::CaseInsensitive) == 0) {
                            const QString proxy = endsWithHangulBatchim(name)
                                                    ? QStringLiteral("지훈")
                                                    : QStringLiteral("민수");
                            subs.push_back({i, static_cast<int>(name.size()),
                                            static_cast<int>(proxyText.size()), static_cast<int>(proxy.size())});
                            proxyText += proxy;
                            i += static_cast<int>(name.size());
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched) {
                    proxyText += text[i];
                    ++i;
                }
            }
        }
    }

    const QString spacedProxy = runKiwiSpace(proxyText);

    // Walk proxyText and spacedProxy in lockstep (ignoring spaces) to record
    // where Kiwi inserted spaces inside contiguous Hangul tokens.
    QVector<bool> insertSpaceBefore(proxyText.size(), false);
    int pi = 0;
    int si = 0;
    while (pi < proxyText.size() && si < spacedProxy.size()) {
        if (proxyText[pi].isSpace()) {
            ++pi;
            continue;
        }
        bool sawSpace = false;
        while (si < spacedProxy.size() && spacedProxy[si].isSpace()) {
            sawSpace = true;
            ++si;
        }
        if (si >= spacedProxy.size())
            break;
        if (proxyText[pi] == spacedProxy[si]) {
            if (sawSpace && pi > 0 && !proxyText[pi - 1].isSpace())
                insertSpaceBefore[pi] = true;
            ++pi;
            ++si;
        } else {
            // Unexpected character rewrite: abort alignment safely.
            insertSpaceBefore.fill(false);
            break;
        }
    }

    // Map proxy indices back to original text indices and build per-token suggestions.
    QVector<bool> origInsertBefore(text.size(), false);
    int subIdx = 0;
    int oi = 0;
    int pCursor = 0;
    while (oi < text.size() && pCursor < proxyText.size()) {
        if (subIdx < subs.size() && oi == subs[subIdx].origStart) {
            // Never split inside a substituted character name itself.
            oi += subs[subIdx].origLen;
            pCursor += subs[subIdx].proxyLen;
            ++subIdx;
            continue;
        }
        origInsertBefore[oi] = insertSpaceBefore[pCursor];
        ++oi;
        ++pCursor;
    }

    QHash<int, QString> corrections;
    static const QRegularExpression hangulWordRe(R"(([가-힣]+))");
    auto it = hangulWordRe.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const int start = static_cast<int>(m.capturedStart(1));
        const int len = static_cast<int>(m.capturedLength(1));
        const QString word = m.captured(1);

        if (len < 3 && !isTwoSyllableSplittablePrefix(word))
            continue;

        QString rebuilt;
        bool changed = false;
        for (int k = 0; k < len; ++k) {
            if (k > 0 && origInsertBefore[start + k]) {
                rebuilt += QLatin1Char(' ');
                changed = true;
            }
            rebuilt += word[k];
        }
        if (changed)
            corrections.insert(start, rebuilt);
    }

    if (m_spacingCache.size() > 1024)
        m_spacingCache.clear();
    m_spacingCache.insert(text, corrections);
    return corrections;
}

QVector<SpellChecker::Misspelling> SpellChecker::findMisspellings(const QString &text,
                                                                  Screenplay::BlockType type) const {
    QVector<Misspelling> result;
    if (!m_enabled || !available() || !isCheckableBlockType(type) || text.isEmpty())
        return result;

    int scanFrom = 0;
    if (type == Screenplay::BlockType::SceneHeading) {
        static const QRegularExpression prefixRe(
            R"(^\s*(?:S#\s*\d*[A-Za-z]?\.?\s*|씬\s*\d+\.?\s*|#\s*\d+\.?\s*|(?:INT\.?/EXT|I/E|INT|EXT|EST)\.?\s+))",
            QRegularExpression::CaseInsensitiveOption);
        const auto m = prefixRe.match(text);
        if (m.hasMatch())
            scanFrom = static_cast<int>(m.capturedEnd());
    }

    const QHash<int, QString> spacingMap = spacingCorrectionsFor(text);

    static const QRegularExpression wordRe(R"(([가-힣]+|[A-Za-z]+(?:['’][A-Za-z]+)*))");
    auto it = wordRe.globalMatch(text, scanFrom);
    while (it.hasNext()) {
        const auto match = it.next();
        const QString word = match.captured(1);
        const int start = static_cast<int>(match.capturedStart(1));
        const int len = static_cast<int>(match.capturedLength(1));

        const bool isHangul = containsHangul(word);
        if (word.size() < 2)
            continue;

        const QString lower = word.toLower();
        if (m_userWords.contains(lower) || m_ignoredWords.contains(lower))
            continue;
        if (isKnownStemWithKoreanSuffix(word))
            continue;
        if (!isHangul && (screenplayBuiltins().contains(lower) || isAllUpperAcronym(word)))
            continue;

        if (isHangul) {
            const bool hunspellValid = m_ko ? isCorrectWord(word, true) : false;
            if (hunspellValid)
                continue;
            if (const auto spIt = spacingMap.constFind(start); spIt != spacingMap.constEnd()) {
                result.push_back({start, len, word, true, spIt.value()});
                continue;
            }
            if (m_ko)
                result.push_back({start, len, word, false, {}});
        } else if (m_en && !isCorrectWord(word, false)) {
            result.push_back({start, len, word, false, {}});
        }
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
    m_spacingCache.clear();
    emit revisionChanged();
}

void SpellChecker::addUserWord(const QString &word) {
    const QString lower = word.trimmed().toLower();
    if (lower.isEmpty() || m_userWords.contains(lower))
        return;
    m_userWords.insert(lower);
    m_cache.clear();
    m_spacingCache.clear();
    saveUserWord(word.trimmed());
    emit revisionChanged();
}

void SpellChecker::ignoreWord(const QString &word) {
    const QString lower = word.trimmed().toLower();
    if (lower.isEmpty() || m_ignoredWords.contains(lower))
        return;
    m_ignoredWords.insert(lower);
    m_cache.clear();
    m_spacingCache.clear();
    emit revisionChanged();
}

void SpellChecker::clearIgnoredWords() {
    if (m_ignoredWords.isEmpty())
        return;
    m_ignoredWords.clear();
    m_cache.clear();
    m_spacingCache.clear();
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

void SpellChecker::setSearchHighlight(const QString &query, bool caseSensitive,
                                      int activeBlock, int activeStart, int activeLength) {
    if (m_searchQuery == query && m_searchCaseSensitive == caseSensitive
        && m_searchActiveBlock == activeBlock && m_searchActiveStart == activeStart
        && m_searchActiveLength == activeLength) {
        return;
    }
    m_searchQuery = query;
    m_searchCaseSensitive = caseSensitive;
    m_searchActiveBlock = activeBlock;
    m_searchActiveStart = activeStart;
    m_searchActiveLength = activeLength;
    emit searchHighlightChanged();
}

SpellHighlighter::SpellHighlighter(QTextDocument *document, SpellChecker *checker,
                                   Screenplay::BlockType initialType, int blockIndex)
    : QSyntaxHighlighter(document), m_checker(checker), m_blockType(initialType), m_blockIndex(blockIndex) {
    if (m_checker) {
        connect(m_checker, &SpellChecker::revisionChanged, this, [this] {
            if (this->document())
                rehighlight();
        });
        connect(m_checker, &SpellChecker::searchHighlightChanged, this, [this] {
            if (this->document())
                rehighlight();
        });
    }
}

void SpellHighlighter::setBlockType(Screenplay::BlockType type) {
    if (m_blockType == type)
        return;
    m_blockType = type;
    if (m_checker && ((m_checker->enabled() && m_checker->available()) || !m_checker->searchQuery().isEmpty()))
        rehighlight();
}

void SpellHighlighter::setBlockIndex(int index) {
    if (m_blockIndex == index)
        return;
    m_blockIndex = index;
    if (m_checker && !m_checker->searchQuery().isEmpty() && document())
        rehighlight();
}

void SpellHighlighter::highlightBlock(const QString &text) {
    if (!m_checker)
        return;

    if (m_checker->enabled() && m_checker->available()) {
        const auto misspellings = m_checker->findMisspellings(text, m_blockType);
        if (!misspellings.isEmpty()) {
            QTextCharFormat spellingFmt;
            spellingFmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            spellingFmt.setUnderlineColor(QColor("#e53935"));

            QTextCharFormat spacingFmt;
            spacingFmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            spacingFmt.setUnderlineColor(QColor("#22a06b"));

            for (const auto &m : misspellings)
                setFormat(m.start, m.length, m.isSpacing ? spacingFmt : spellingFmt);
        }
    }

    const QString query = m_checker->searchQuery();
    if (!query.isEmpty() && !text.isEmpty()) {
        const Qt::CaseSensitivity cs = m_checker->searchCaseSensitive() ? Qt::CaseSensitive : Qt::CaseInsensitive;
        const int blockOffset = currentBlock().position();
        const int activeBlock = m_checker->searchActiveBlock();
        const int activeStart = m_checker->searchActiveStart();
        const int qLen = query.size();

        int pos = 0;
        while ((pos = text.indexOf(query, pos, cs)) >= 0) {
            const bool isActive = (m_blockIndex >= 0 && m_blockIndex == activeBlock
                                   && (blockOffset + pos) == activeStart);
            const QColor bg = isActive ? QColor(255, 160, 0, 150) : QColor(255, 214, 10, 80);
            for (int k = 0; k < qLen; ++k) {
                QTextCharFormat fmt = format(pos + k);
                fmt.setBackground(bg);
                setFormat(pos + k, 1, fmt);
            }
            pos += std::max(1, qLen);
        }
    }
}
