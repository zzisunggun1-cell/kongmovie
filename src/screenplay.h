#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace Screenplay {

enum class BlockType {
    SceneHeading = 0,
    Action = 1,
    Character = 2,
    Parenthetical = 3,
    Dialogue = 4,
    Transition = 5,
};

enum class FormatStyle {
    Hollywood = 0,
    Korean = 1,
};

struct Block {
    BlockType type = BlockType::Action;
    QString text;

    bool operator==(const Block &other) const {
        return type == other.type && text == other.text;
    }
};

struct TitlePage {
    QString title;
    QString credit;
    QString author;
    QString draftDate;
    QString contact;

    bool isEmpty() const {
        return title.trimmed().isEmpty() && author.trimmed().isEmpty()
            && credit.trimmed().isEmpty() && draftDate.trimmed().isEmpty()
            && contact.trimmed().isEmpty();
    }

    bool operator==(const TitlePage &other) const {
        return title == other.title && credit == other.credit && author == other.author
            && draftDate == other.draftDate && contact == other.contact;
    }
};

struct CharacterProfile {
    QString name;
    QString role;
    QString bio;

    bool isEmpty() const {
        return name.trimmed().isEmpty() && role.trimmed().isEmpty() && bio.trimmed().isEmpty();
    }

    bool operator==(const CharacterProfile &other) const {
        return name == other.name && role == other.role && bio == other.bio;
    }
};

struct SynopsisData {
    QString plot;
    QVector<CharacterProfile> characters;

    bool isEmpty() const {
        if (!plot.trimmed().isEmpty())
            return false;
        for (const auto &c : characters) {
            if (!c.isEmpty())
                return false;
        }
        return true;
    }

    bool operator==(const SynopsisData &other) const {
        return plot == other.plot && characters == other.characters;
    }
};

struct Document {
    TitlePage titlePage;
    SynopsisData synopsis;
    QVector<Block> blocks;
    FormatStyle format = FormatStyle::Hollywood;
    bool hasExplicitFormat = false;

    bool operator==(const Document &other) const {
        return titlePage == other.titlePage && blocks == other.blocks && format == other.format;
    }
};

struct SceneEntry {
    int blockIndex = 0;
    int sceneNumber = 1;
    QString heading;
    int page = 1;
};

struct ScriptStats {
    int pageCount = 1;
    int sceneCount = 0;
    int dialogueCount = 0;
    int characterCount = 0;
    int wordCount = 0;
    int estimatedMinutes = 1;
};

// Serialization / parsing (Fountain plain-text format).
Document parseFountain(const QString &source, FormatStyle defaultFormat = FormatStyle::Hollywood);
QString toFountain(const Document &doc, bool includeFormatHeader = true);

// Smart element transitions for Final Draft-like keyboard flow.
BlockType nextTypeOnEnter(BlockType current, bool currentEmpty);
BlockType nextTypeOnTab(BlockType current, bool reverse = false);
bool looksLikeSceneHeading(const QString &text);
bool looksLikeKoreanSceneHeading(const QString &text);

// Autocomplete helpers derived from existing script content.
QString extractLocation(const QString &heading);
QString normalizeCharacter(const QString &name);
QStringList suggestCharacters(const QVector<Block> &blocks, const QString &prefix, int excludeBlock = -1);
QStringList suggestLocations(const QVector<Block> &blocks, const QString &prefix, FormatStyle format,
                             int nextSceneNumber, int excludeBlock = -1);
QStringList suggestTransitions(const QVector<Block> &blocks, const QString &prefix, FormatStyle format,
                               int excludeBlock = -1);

// Helpers for block type metadata.
QString typeKey(BlockType type);
int clampType(int value);

// Strips leading Korean scene number prefix ("S#1. ", "S# 2. ") so display
// can render the canonical auto-numbered scene badge cleanly.
QString stripKoreanScenePrefix(const QString &heading);

// Formats a scene heading with its computed scene number in Korean style, or
// uppercased in Hollywood style.
QString formatDisplayHeading(const QString &heading, int sceneNumber, FormatStyle format);

} // namespace Screenplay
