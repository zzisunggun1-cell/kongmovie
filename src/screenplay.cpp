#include "screenplay.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace Screenplay {

namespace {

const QRegularExpression &hollywoodHeadingRe() {
    static const QRegularExpression re(
        R"(^\s*(?:INT|EXT|EST|INT\.?/EXT|I/E)(?:[\.\s/]|$))",
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

const QRegularExpression &koreanHeadingRe() {
    static const QRegularExpression re(
        R"(^\s*(?:S#\s*\d*[A-Za-z]?\.?\s*|씬\s*\d+\.?\s*|#\s*\d+\.?\s*))",
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

const QRegularExpression &transitionLineRe() {
    static const QRegularExpression re(
        R"(^(?:[A-Z0-9\s\-']+TO:|FADE\s+(?:IN|OUT|TO\s+BLACK)[:.]?|CUT\s+TO\s+BLACK[:.]?|암전\.?|페이드\s*(?:인|아웃)\.?)$)");
    return re;
}

bool isMostlyUpperCharacter(const QString &line) {
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 48)
        return false;
    if (trimmed.startsWith('@'))
        return true;
    // Strip trailing parenthetical extensions like (V.O.), (O.S.), (CONT'D)
    QString base = trimmed;
    static const QRegularExpression extRe(R"(\s*\([^)]*\)\s*$)");
    base.remove(extRe);
    base = base.trimmed();
    if (base.isEmpty())
        return false;
    if (base.endsWith('.') || base.endsWith('!') || base.endsWith('?'))
        return false;
    bool hasLetter = false;
    for (const QChar c : base) {
        if (c.isLetter()) {
            hasLetter = true;
            // Hangul has no case; Latin letters must be uppercase for auto-detect.
            if (c.script() == QChar::Script_Latin && !c.isUpper())
                return false;
        }
    }
    return hasLetter;
}

bool hasHangul(const QString &text) {
    for (const QChar c : text) {
        const auto s = c.script();
        if (s == QChar::Script_Hangul)
            return true;
    }
    return false;
}

bool isAllBlank(const QString &line) {
    return line.trimmed().isEmpty();
}

void parseTitleHeader(const QStringList &lines, qsizetype *bodyStart, TitlePage *page, FormatStyle *format,
                      bool *explicitFormat) {
    qsizetype i = 0;
    QString lastKey;
    QHash<QString, QString> fields;
    static const QRegularExpression kvRe(R"(^([A-Za-z][A-Za-z0-9 _-]{0,30}):\s*(.*)$)");
    static const QSet<QString> knownKeys{
        "title", "credit", "author", "authors", "source", "draft date", "date", "contact", "copyright",
        "format", "notes", "revision",
    };

    bool sawAny = false;
    while (i < lines.size()) {
        const QString &line = lines[i];
        if (isAllBlank(line)) {
            if (sawAny)
                ++i;
            break;
        }
        const auto match = kvRe.match(line);
        if (match.hasMatch()) {
            const QString key = match.captured(1).trimmed().toLower();
            if (!sawAny && !knownKeys.contains(key))
                break;
            if (!knownKeys.contains(key) && !line.startsWith(' ') && !line.startsWith('\t'))
                break;
            sawAny = true;
            lastKey = key;
            fields[key] = match.captured(2).trimmed();
            ++i;
            continue;
        }
        if (sawAny && !lastKey.isEmpty() && (line.startsWith(' ') || line.startsWith('\t'))) {
            const QString existing = fields.value(lastKey);
            fields[lastKey] = existing.isEmpty() ? line.trimmed() : existing + "\n" + line.trimmed();
            ++i;
            continue;
        }
        if (!sawAny)
            break;
        break;
    }

    if (!sawAny) {
        *bodyStart = 0;
        return;
    }

    *bodyStart = i;
    page->title = fields.value("title");
    page->credit = fields.value("credit");
    page->author = fields.contains("author") ? fields.value("author") : fields.value("authors");
    page->draftDate = fields.contains("draft date") ? fields.value("draft date") : fields.value("date");
    page->contact = fields.value("contact");

    if (fields.contains("format")) {
        const QString f = fields.value("format").trimmed().toLower();
        if (f == "korean" || f == "kr" || f == "ko") {
            *format = FormatStyle::Korean;
            *explicitFormat = true;
        } else if (f == "hollywood" || f == "us" || f == "standard") {
            *format = FormatStyle::Hollywood;
            *explicitFormat = true;
        }
    }
}

} // namespace

bool looksLikeKoreanSceneHeading(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;
    return koreanHeadingRe().match(trimmed).hasMatch();
}

bool looksLikeSceneHeading(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;
    if (trimmed.startsWith('.') && trimmed.size() > 1 && !trimmed.startsWith(".."))
        return true;
    return hollywoodHeadingRe().match(trimmed).hasMatch() || looksLikeKoreanSceneHeading(trimmed);
}

QString stripKoreanScenePrefix(const QString &heading) {
    QString out = heading.trimmed();
    static const QRegularExpression prefixRe(
        R"(^(?:S#\s*\d*[A-Za-z]?\.?\s*|씬\s*\d+\.?\s*|#\s*\d+\.?\s*))",
        QRegularExpression::CaseInsensitiveOption);
    out.remove(prefixRe);
    return out.trimmed();
}

QString formatDisplayHeading(const QString &heading, int sceneNumber, FormatStyle format) {
    const QString trimmed = heading.trimmed();
    if (format == FormatStyle::Korean) {
        const QString body = stripKoreanScenePrefix(trimmed);
        if (body.isEmpty())
            return QString("S#%1.").arg(sceneNumber);
        return QString("S#%1. %2").arg(sceneNumber).arg(body);
    }
    return trimmed.toUpper();
}

Document parseFountain(const QString &source, FormatStyle defaultFormat) {
    Document doc;
    doc.format = defaultFormat;

    QString normalized = source;
    normalized.replace("\r\n", "\n");
    normalized.replace('\r', '\n');
    // Strip UTF-8 BOM if present so title keys at byte 0 parse cleanly.
    if (normalized.startsWith(QChar(0xFEFF)))
        normalized.remove(0, 1);

    const QStringList lines = normalized.split('\n');
    qsizetype i = 0;
    parseTitleHeader(lines, &i, &doc.titlePage, &doc.format, &doc.hasExplicitFormat);

    bool inDialogue = false;
    int koreanHeadingCount = 0;
    int hollywoodHeadingCount = 0;

    while (i < lines.size()) {
        const QString &raw = lines[i];
        const QString trimmed = raw.trimmed();

        if (trimmed.isEmpty()) {
            inDialogue = false;
            ++i;
            continue;
        }

        // Forced scene heading: ".HEADING"
        if (trimmed.startsWith('.') && trimmed.size() > 1 && !trimmed.startsWith("..")) {
            doc.blocks.push_back({BlockType::SceneHeading, trimmed.mid(1).trimmed()});
            inDialogue = false;
            ++i;
            continue;
        }

        // Scene heading (Hollywood INT./EXT. or Korean S#1.)
        if (looksLikeSceneHeading(trimmed)) {
            if (looksLikeKoreanSceneHeading(trimmed))
                ++koreanHeadingCount;
            else
                ++hollywoodHeadingCount;
            doc.blocks.push_back({BlockType::SceneHeading, trimmed});
            inDialogue = false;
            ++i;
            continue;
        }

        // Forced transition: ">TRANSITION" (ignore centered ">text<")
        if (trimmed.startsWith('>') && !trimmed.endsWith('<')) {
            doc.blocks.push_back({BlockType::Transition, trimmed.mid(1).trimmed()});
            inDialogue = false;
            ++i;
            continue;
        }

        // Automatic transition line.
        if (!inDialogue && transitionLineRe().match(trimmed).hasMatch()) {
            doc.blocks.push_back({BlockType::Transition, trimmed});
            inDialogue = false;
            ++i;
            continue;
        }

        // Forced action: "!text"
        if (trimmed.startsWith('!')) {
            doc.blocks.push_back({BlockType::Action, trimmed.mid(1)});
            inDialogue = false;
            ++i;
            continue;
        }

        // Inside a dialogue block, parentheticals and dialogue lines follow.
        if (inDialogue) {
            if (trimmed.startsWith('(') && trimmed.endsWith(')')) {
                doc.blocks.push_back({BlockType::Parenthetical, trimmed});
                ++i;
                continue;
            }
            QString dialogue = trimmed;
            ++i;
            while (i < lines.size()) {
                const QString next = lines[i].trimmed();
                if (next.isEmpty() || (next.startsWith('(') && next.endsWith(')')))
                    break;
                dialogue += '\n' + next;
                ++i;
            }
            doc.blocks.push_back({BlockType::Dialogue, dialogue});
            continue;
        }

        // Forced character ("@Name") or standard uppercase character followed by non-empty line.
        const bool nextHasContent = (i + 1 < lines.size() && !lines[i + 1].trimmed().isEmpty());
        if (trimmed.startsWith('@')) {
            doc.blocks.push_back({BlockType::Character, trimmed.mid(1).trimmed()});
            inDialogue = true;
            ++i;
            continue;
        }
        if (nextHasContent && isMostlyUpperCharacter(trimmed)) {
            doc.blocks.push_back({BlockType::Character, trimmed});
            inDialogue = true;
            ++i;
            continue;
        }

        // Korean script shorthand inside standard text files:
        // "인물명: 대사" or "인물명\t대사" on a single line (only when not a URL/time).
        if (!doc.hasExplicitFormat || doc.format == FormatStyle::Korean) {
            static const QRegularExpression koLineRe(R"(^([^\s:：()]{1,16}(?:\s*\([^)]*\))?)\s*\t\s*(.+)$)");
            const auto km = koLineRe.match(trimmed);
            if (km.hasMatch() && hasHangul(km.captured(1))) {
                doc.blocks.push_back({BlockType::Character, km.captured(1).trimmed()});
                doc.blocks.push_back({BlockType::Dialogue, km.captured(2).trimmed()});
                inDialogue = false;
                ++koreanHeadingCount;
                ++i;
                continue;
            }
        }

        // Plain action paragraph (joins consecutive non-blank lines).
        QString action = trimmed;
        ++i;
        while (i < lines.size()) {
            const QString next = lines[i].trimmed();
            if (next.isEmpty() || looksLikeSceneHeading(next) || next.startsWith('>')
                || next.startsWith('@') || next.startsWith('!')
                || (i + 1 < lines.size() && !lines[i + 1].trimmed().isEmpty() && isMostlyUpperCharacter(next)))
                break;
            action += '\n' + next;
            ++i;
        }
        doc.blocks.push_back({BlockType::Action, action});
    }

    if (!doc.hasExplicitFormat) {
        if (koreanHeadingCount > hollywoodHeadingCount)
            doc.format = FormatStyle::Korean;
        else if (hollywoodHeadingCount > koreanHeadingCount)
            doc.format = FormatStyle::Hollywood;
    }

    if (doc.blocks.isEmpty())
        doc.blocks.push_back({BlockType::SceneHeading, QString()});

    return doc;
}

QString toFountain(const Document &doc, bool includeFormatHeader) {
    QStringList parts;

    QStringList header;
    auto addField = [&](const QString &key, const QString &value) {
        const QString trimmed = value.trimmed();
        if (trimmed.isEmpty())
            return;
        const QStringList lines = trimmed.split('\n');
        if (lines.size() == 1) {
            header << key + ": " + lines.first();
        } else {
            header << key + ":";
            for (const QString &l : lines)
                header << "    " + l;
        }
    };

    addField("Title", doc.titlePage.title);
    addField("Credit", doc.titlePage.credit);
    addField("Author", doc.titlePage.author);
    addField("Draft date", doc.titlePage.draftDate);
    addField("Contact", doc.titlePage.contact);
    if (includeFormatHeader && (doc.hasExplicitFormat || doc.format == FormatStyle::Korean))
        addField("Format", doc.format == FormatStyle::Korean ? "korean" : "hollywood");

    if (!header.isEmpty())
        parts << header.join('\n');

    BlockType prev = BlockType::Action;
    bool first = true;
    QString body;

    for (const Block &block : doc.blocks) {
        const QString text = block.text;
        const QString trimmed = text.trimmed();
        if (trimmed.isEmpty() && doc.blocks.size() > 1)
            continue;

        if (!first) {
            const bool insideDialogue =
                (block.type == BlockType::Dialogue || block.type == BlockType::Parenthetical)
                && (prev == BlockType::Character || prev == BlockType::Parenthetical
                    || prev == BlockType::Dialogue);
            body += insideDialogue ? "\n" : "\n\n";
        }
        first = false;

        switch (block.type) {
        case BlockType::SceneHeading: {
            QString heading = trimmed;
            if (!heading.isEmpty() && !looksLikeSceneHeading(heading))
                heading = "." + heading;
            body += heading;
            break;
        }
        case BlockType::Action: {
            if (!trimmed.isEmpty()
                && (looksLikeSceneHeading(trimmed) || trimmed.startsWith('>') || trimmed.startsWith('@')
                    || transitionLineRe().match(trimmed).hasMatch())) {
                body += "!" + text;
            } else {
                body += text;
            }
            break;
        }
        case BlockType::Character: {
            // Prefix with '@' when a character name isn't pure uppercase ASCII
            // (for example, Korean names like "민수"), so Fountain always round-trips cleanly.
            QString base = trimmed;
            static const QRegularExpression extRe(R"(\s*\([^)]*\)\s*$)");
            base.remove(extRe);
            bool needsAt = false;
            for (const QChar c : base) {
                if (c.isLetter() && (c.script() != QChar::Script_Latin || !c.isUpper())) {
                    needsAt = true;
                    break;
                }
            }
            body += needsAt && !trimmed.isEmpty() ? "@" + trimmed : trimmed;
            break;
        }
        case BlockType::Parenthetical: {
            QString p = trimmed;
            if (!p.isEmpty() && !p.startsWith('('))
                p = "(" + p;
            if (!p.isEmpty() && !p.endsWith(')'))
                p += ")";
            body += p;
            break;
        }
        case BlockType::Dialogue:
            body += text;
            break;
        case BlockType::Transition:
            if (!trimmed.isEmpty() && !transitionLineRe().match(trimmed).hasMatch())
                body += "> " + trimmed;
            else
                body += trimmed;
            break;
        }
        prev = block.type;
    }

    if (!body.isEmpty())
        parts << body;

    QString out = parts.join("\n\n");
    if (!out.isEmpty() && !out.endsWith('\n'))
        out += '\n';
    return out;
}

BlockType nextTypeOnEnter(BlockType current, bool currentEmpty) {
    if (currentEmpty) {
        switch (current) {
        case BlockType::Character:
        case BlockType::Parenthetical:
        case BlockType::Dialogue:
        case BlockType::Transition:
            return BlockType::Action;
        case BlockType::SceneHeading:
        case BlockType::Action:
            return BlockType::Action;
        }
    }
    switch (current) {
    case BlockType::SceneHeading:
        return BlockType::Action;
    case BlockType::Action:
        return BlockType::Action;
    case BlockType::Character:
        return BlockType::Dialogue;
    case BlockType::Parenthetical:
        return BlockType::Dialogue;
    case BlockType::Dialogue:
        return BlockType::Action;
    case BlockType::Transition:
        return BlockType::SceneHeading;
    }
    return BlockType::Action;
}

BlockType nextTypeOnTab(BlockType current, bool reverse) {
    if (reverse) {
        switch (current) {
        case BlockType::SceneHeading:
            return BlockType::Transition;
        case BlockType::Action:
            return BlockType::SceneHeading;
        case BlockType::Character:
            return BlockType::Action;
        case BlockType::Parenthetical:
            return BlockType::Character;
        case BlockType::Dialogue:
            return BlockType::Parenthetical;
        case BlockType::Transition:
            return BlockType::Character;
        }
    }
    switch (current) {
    case BlockType::SceneHeading:
        return BlockType::Transition;
    case BlockType::Action:
        return BlockType::Character;
    case BlockType::Character:
        return BlockType::Parenthetical;
    case BlockType::Parenthetical:
        return BlockType::Dialogue;
    case BlockType::Dialogue:
        return BlockType::Character;
    case BlockType::Transition:
        return BlockType::SceneHeading;
    }
    return BlockType::Character;
}

QString extractLocation(const QString &heading) {
    QString s = stripKoreanScenePrefix(heading);
    static const QRegularExpression prefixRe(
        R"(^(?:INT\.?/EXT|I/E|INT|EXT|EST)\.?\s+)",
        QRegularExpression::CaseInsensitiveOption);
    s.remove(prefixRe);
    // Strip trailing " - DAY" or "(낮)".
    static const QRegularExpression timeDashRe(R"(\s*[-–—]\s*[^-–—]+$)");
    static const QRegularExpression timeParenRe(R"(\s*\([^)]*\)\s*$)");
    s.remove(timeParenRe);
    s.remove(timeDashRe);
    return s.trimmed();
}

QString normalizeCharacter(const QString &name) {
    QString base = name.trimmed();
    static const QRegularExpression extRe(R"(\s*\([^)]*\)\s*$)");
    base.remove(extRe);
    return base.trimmed();
}

QStringList suggestCharacters(const QVector<Block> &blocks, const QString &prefix, int excludeBlock) {
    // Character extensions: typing a space followed by '(' after a character name
    // (e.g. "MINJI (" or "성규 (") suggests standard and previously used extensions.
    const qsizetype asciiOpen = prefix.lastIndexOf('(');
    const qsizetype fullOpen = prefix.lastIndexOf(QChar(0xFF08));
    const qsizetype openIdx = std::max(asciiOpen, fullOpen);
    if (openIdx > 0 && prefix[openIdx - 1].isSpace()
        && !prefix.left(openIdx).trimmed().isEmpty()
        && prefix.indexOf(')', openIdx) < 0
        && prefix.indexOf(QChar(0xFF09), openIdx) < 0) {
        const QString base = prefix.left(openIdx) + "(";
        const QString tail = prefix.mid(openIdx + 1).trimmed().toLower();
        auto stripPunct = [](QString s) {
            s.remove('.');
            s.remove('\'');
            s.remove('-');
            s.remove(' ');
            return s;
        };
        const QString plainTail = stripPunct(tail);

        QStringList candidates;
        QSet<QString> seen;
        auto addExt = [&](const QString &ext) {
            const QString trimmed = ext.trimmed();
            if (trimmed.isEmpty())
                return;
            const QString key = trimmed.toLower();
            if (seen.contains(key))
                return;
            seen.insert(key);
            candidates.push_back(trimmed);
        };

        for (const QString &ext : {QStringLiteral("O.S."), QStringLiteral("V.O."), QStringLiteral("CONT'D"),
                                   QStringLiteral("O.C."), QStringLiteral("FILTER"), QStringLiteral("ON PHONE"),
                                   QStringLiteral("PRE-LAP"), QStringLiteral("SUBTITLED")}) {
            addExt(ext);
        }

        // Also surface any custom character extensions already used in this script.
        static const QRegularExpression existingExtRe(R"(\s+\(([^)]+)\)\s*$)");
        for (int i = 0; i < blocks.size(); ++i) {
            if (i == excludeBlock || blocks[i].type != BlockType::Character)
                continue;
            const auto m = existingExtRe.match(blocks[i].text);
            if (m.hasMatch())
                addExt(m.captured(1));
        }

        QStringList prefixMatches;
        QStringList containsMatches;
        for (const QString &ext : candidates) {
            const QString lower = ext.toLower();
            const QString plain = stripPunct(lower);
            if (tail.isEmpty()) {
                prefixMatches.push_back(base + ext + ")");
            } else if (lower.startsWith(tail) || (!plainTail.isEmpty() && plain.startsWith(plainTail))) {
                prefixMatches.push_back(base + ext + ")");
            } else if (lower.contains(tail) || (!plainTail.isEmpty() && plain.contains(plainTail))) {
                containsMatches.push_back(base + ext + ")");
            }
        }

        QStringList results = prefixMatches + containsMatches;
        if (results.size() > 8)
            results.resize(8);
        return results;
    }

    QHash<QString, int> counts;
    QHash<QString, QString> canonical;
    QStringList order;

    for (int i = 0; i < blocks.size(); ++i) {
        if (i == excludeBlock || blocks[i].type != BlockType::Character)
            continue;
        const QString name = normalizeCharacter(blocks[i].text);
        if (name.isEmpty())
            continue;
        const QString key = name.toLower();
        if (!counts.contains(key)) {
            canonical[key] = name;
            order.push_back(key);
        }
        counts[key] += 1;
    }

    const QString needle = prefix.trimmed().toLower();
    QStringList matched;
    for (const QString &key : order) {
        const QString display = canonical.value(key);
        if (needle.isEmpty() || key.contains(needle)) {
            if (key != needle)
                matched.push_back(display);
        }
    }

    std::sort(matched.begin(), matched.end(), [&](const QString &a, const QString &b) {
        const QString ka = a.toLower();
        const QString kb = b.toLower();
        const bool aPrefix = !needle.isEmpty() && ka.startsWith(needle);
        const bool bPrefix = !needle.isEmpty() && kb.startsWith(needle);
        if (aPrefix != bPrefix)
            return aPrefix;
        const int ca = counts.value(ka);
        const int cb = counts.value(kb);
        if (ca != cb)
            return ca > cb;
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    if (matched.size() > 8)
        matched.resize(8);
    return matched;
}

QStringList suggestLocations(const QVector<Block> &blocks, const QString &prefix, FormatStyle format,
                             int nextSceneNumber, int excludeBlock) {
    const QString trimmed = prefix.trimmed();
    QStringList results;

    if (format == FormatStyle::Korean) {
        // Suggest time-of-day right after opening parenthesis.
        if (trimmed.contains('(') && !trimmed.contains(')')) {
            const QString base = trimmed.left(trimmed.lastIndexOf('(') + 1);
            const QString tail = trimmed.mid(trimmed.lastIndexOf('(') + 1).toLower();
            for (const QString &tod : {QString("낮"), QString("밤"), QString("새벽"), QString("아침"),
                                       QString("저녁"), QString("실내, 낮"), QString("실외, 밤")}) {
                if (tail.isEmpty() || tod.toLower().startsWith(tail))
                    results << base + tod + ")";
            }
            return results;
        }
        if (trimmed.isEmpty())
            results << QString("S#%1. ").arg(nextSceneNumber);
    } else {
        // Suggest time-of-day after " - ".
        const qsizetype dashPos = trimmed.lastIndexOf(" - ");
        if (dashPos >= 0) {
            const QString base = trimmed.left(dashPos + 3);
            const QString tail = trimmed.mid(dashPos + 3).toUpper();
            const QStringList tods{QString("DAY"), QString("NIGHT"), QString("DAWN"), QString("DUSK"),
                                   QString("LATER"), QString("CONTINUOUS"), QString("MORNING"),
                                   QString("EVENING")};
            if (tods.contains(tail))
                return {};
            for (const QString &tod : tods) {
                if (tail.isEmpty() || tod.startsWith(tail))
                    results << base + tod;
            }
            return results;
        }
        if (trimmed.isEmpty()) {
            results << "INT. " << "EXT. " << "INT./EXT. ";
        }
    }

    // Collect previously used locations.
    QHash<QString, int> counts;
    QHash<QString, QString> canonical;
    for (int i = 0; i < blocks.size(); ++i) {
        if (i == excludeBlock || blocks[i].type != BlockType::SceneHeading)
            continue;
        const QString loc = extractLocation(blocks[i].text);
        if (loc.isEmpty())
            continue;
        const QString key = loc.toLower();
        canonical.insert(key, loc);
        counts[key] += 1;
    }

    // Match against the location portion the user has started typing.
    QString prefixPart;
    QString locNeedle = trimmed;
    if (format == FormatStyle::Korean) {
        static const QRegularExpression koPrefixRe(R"(^(S#\s*\d*[A-Za-z]?\.?\s*))",
                                                   QRegularExpression::CaseInsensitiveOption);
        const auto m = koPrefixRe.match(trimmed);
        if (m.hasMatch()) {
            prefixPart = m.captured(1);
            locNeedle = trimmed.mid(m.capturedLength());
        } else {
            prefixPart = QString("S#%1. ").arg(nextSceneNumber);
        }
    } else {
        static const QRegularExpression usPrefixRe(R"(^((?:INT\.?/EXT|I/E|INT|EXT|EST)\.?\s+))",
                                                   QRegularExpression::CaseInsensitiveOption);
        const auto m = usPrefixRe.match(trimmed);
        if (m.hasMatch()) {
            prefixPart = m.captured(1).toUpper();
            locNeedle = trimmed.mid(m.capturedLength());
        } else if (!trimmed.isEmpty()) {
            for (const QString &p : {QString("INT. "), QString("EXT. "), QString("INT./EXT. ")}) {
                if (p.startsWith(trimmed, Qt::CaseInsensitive) && p.trimmed().compare(trimmed, Qt::CaseInsensitive) != 0)
                    results << p;
            }
            return results;
        }
    }

    const QString needle = locNeedle.trimmed().toLower();
    QStringList locs;
    for (auto it = canonical.begin(); it != canonical.end(); ++it) {
        if (needle.isEmpty() || it.key().contains(needle)) {
            if (it.key() != needle)
                locs << it.value();
        }
    }
    std::sort(locs.begin(), locs.end(), [&](const QString &a, const QString &b) {
        const int ca = counts.value(a.toLower());
        const int cb = counts.value(b.toLower());
        if (ca != cb)
            return ca > cb;
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    for (const QString &loc : locs) {
        results << (format == FormatStyle::Hollywood ? prefixPart + loc.toUpper() : prefixPart + loc);
        if (results.size() >= 8)
            break;
    }

    return results;
}

QStringList suggestTransitions(const QVector<Block> &blocks, const QString &prefix, FormatStyle format,
                               int excludeBlock) {
    QStringList defaults{
        QStringLiteral("CUT TO:"),
        QStringLiteral("FADE IN:"),
        QStringLiteral("FADE OUT."),
        QStringLiteral("FADE TO BLACK."),
        QStringLiteral("DISSOLVE TO:"),
        QStringLiteral("SMASH CUT TO:"),
        QStringLiteral("MATCH CUT TO:"),
    };
    if (format == FormatStyle::Korean) {
        defaults << QStringLiteral("암전.")
                 << QStringLiteral("페이드 인.")
                 << QStringLiteral("페이드 아웃.")
                 << QStringLiteral("CUT TO BLACK.");
    } else {
        defaults << QStringLiteral("CUT TO BLACK.");
    }

    QStringList candidates;
    QSet<QString> seen;
    auto addCandidate = [&](const QString &value) {
        const QString trimmed = value.trimmed();
        if (trimmed.isEmpty())
            return;
        const QString key = trimmed.toLower();
        if (seen.contains(key))
            return;
        seen.insert(key);
        candidates.push_back(trimmed);
    };

    for (const QString &d : defaults)
        addCandidate(d);

    for (int i = 0; i < blocks.size(); ++i) {
        if (i == excludeBlock || blocks[i].type != BlockType::Transition)
            continue;
        addCandidate(blocks[i].text);
    }

    const QString needle = prefix.trimmed().toLower();
    if (needle.isEmpty()) {
        if (candidates.size() > 10)
            candidates.resize(10);
        return candidates;
    }

    QStringList prefixMatches;
    QStringList containsMatches;
    for (const QString &c : candidates) {
        const QString key = c.toLower();
        if (key == needle)
            continue;
        if (key.startsWith(needle))
            prefixMatches.push_back(c);
        else if (key.contains(needle))
            containsMatches.push_back(c);
    }

    QStringList matched = prefixMatches + containsMatches;
    if (matched.size() > 8)
        matched.resize(8);
    return matched;
}

QString typeKey(BlockType type) {
    switch (type) {
    case BlockType::SceneHeading:
        return "scene";
    case BlockType::Action:
        return "action";
    case BlockType::Character:
        return "character";
    case BlockType::Parenthetical:
        return "parenthetical";
    case BlockType::Dialogue:
        return "dialogue";
    case BlockType::Transition:
        return "transition";
    }
    return "action";
}

int clampType(int value) {
    return std::clamp(value, 0, static_cast<int>(BlockType::Transition));
}

} // namespace Screenplay
