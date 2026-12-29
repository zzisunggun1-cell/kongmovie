#include "backend.h"
#include "hwpxexporter.h"
#if defined(Q_OS_MACOS)
#include "macosfilepicker.h"
#elif defined(Q_OS_WIN)
#include "windowsfilepicker.h"
#else
#include "portalfilepicker.h"
#endif

#include <QClipboard>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickTextDocument>
#include <QSaveFile>
#include <QSettings>
#include <QTextDocument>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kMaxUndoSnapshots = 100;
constexpr qint64 kUndoCoalesceMs = 900;
constexpr int kDefaultHollywoodFontPt = 12;
constexpr int kDefaultKoreanFontPt = 10;
constexpr int kMinFontPt = 7;
constexpr int kMaxFontPt = 18;
} // namespace

BlockModel::BlockModel(QObject *parent) : QAbstractListModel(parent) {}

int BlockModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_blocks.size();
}

QVariant BlockModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_blocks.size())
        return {};
    const auto &block = m_blocks[index.row()];
    switch (role) {
    case TypeRole:
        return static_cast<int>(block.type);
    case TypeKeyRole:
        return Screenplay::typeKey(block.type);
    case TextRole:
        return block.text;
    case SceneNumberRole:
        return m_sceneNumbers.value(index.row(), 0);
    case PageNumberRole:
        return m_pageNumbers.value(index.row(), 1);
    case StartsPageRole:
        return m_startsPage.value(index.row(), false);
    default:
        return {};
    }
}

QHash<int, QByteArray> BlockModel::roleNames() const {
    return {
        {TypeRole, "blockType"},
        {TypeKeyRole, "typeKey"},
        {TextRole, "text"},
        {SceneNumberRole, "sceneNumber"},
        {PageNumberRole, "pageNumber"},
        {StartsPageRole, "startsPage"},
    };
}

void BlockModel::resetBlocks(const QVector<Screenplay::Block> &blocks) {
    beginResetModel();
    m_blocks = blocks;
    if (m_blocks.isEmpty())
        m_blocks.push_back({Screenplay::BlockType::SceneHeading, QString()});
    m_pageNumbers.fill(1, m_blocks.size());
    m_startsPage.fill(false, m_blocks.size());
    recomputeSceneNumbers();
    endResetModel();
}

void BlockModel::setBlockText(int index, const QString &text) {
    if (index < 0 || index >= m_blocks.size() || m_blocks[index].text == text)
        return;
    m_blocks[index].text = text;
    const QModelIndex idx = this->index(index);
    emit dataChanged(idx, idx, {TextRole});
}

void BlockModel::setBlockType(int index, Screenplay::BlockType type) {
    if (index < 0 || index >= m_blocks.size() || m_blocks[index].type == type)
        return;
    const bool scenesChanged = (m_blocks[index].type == Screenplay::BlockType::SceneHeading)
                            || (type == Screenplay::BlockType::SceneHeading);
    m_blocks[index].type = type;
    if (scenesChanged) {
        recomputeSceneNumbers();
        emit dataChanged(this->index(0), this->index(m_blocks.size() - 1),
                         {TypeRole, TypeKeyRole, SceneNumberRole});
    } else {
        const QModelIndex idx = this->index(index);
        emit dataChanged(idx, idx, {TypeRole, TypeKeyRole});
    }
}

void BlockModel::insertBlock(int index, const Screenplay::Block &block) {
    index = std::clamp(index, 0, static_cast<int>(m_blocks.size()));
    beginInsertRows(QModelIndex(), index, index);
    m_blocks.insert(index, block);
    const int inheritedPage = (index > 0) ? m_pageNumbers.value(index - 1, 1) : 1;
    m_pageNumbers.insert(index, inheritedPage);
    m_startsPage.insert(index, false);
    recomputeSceneNumbers();
    endInsertRows();
    if (block.type == Screenplay::BlockType::SceneHeading && index + 1 < m_blocks.size())
        emit dataChanged(this->index(index + 1), this->index(m_blocks.size() - 1), {SceneNumberRole});
}

void BlockModel::removeBlock(int index) {
    if (index < 0 || index >= m_blocks.size() || m_blocks.size() <= 1)
        return;
    const bool wasScene = m_blocks[index].type == Screenplay::BlockType::SceneHeading;
    beginRemoveRows(QModelIndex(), index, index);
    m_blocks.removeAt(index);
    if (index < m_pageNumbers.size())
        m_pageNumbers.removeAt(index);
    if (index < m_startsPage.size())
        m_startsPage.removeAt(index);
    recomputeSceneNumbers();
    endRemoveRows();
    if (wasScene && !m_blocks.isEmpty())
        emit dataChanged(this->index(0), this->index(m_blocks.size() - 1), {SceneNumberRole});
}

void BlockModel::moveBlockRange(int from, int count, int to) {
    if (count <= 0 || from < 0 || from + count > m_blocks.size() || to < 0 || to > m_blocks.size())
        return;
    if (to >= from && to <= from + count)
        return;
    beginResetModel();
    QVector<Screenplay::Block> slice = m_blocks.mid(from, count);
    m_blocks.remove(from, count);
    int dest = to > from ? to - count : to;
    for (int i = 0; i < slice.size(); ++i)
        m_blocks.insert(dest + i, slice[i]);
    m_pageNumbers.fill(1, m_blocks.size());
    m_startsPage.fill(false, m_blocks.size());
    recomputeSceneNumbers();
    endResetModel();
}

void BlockModel::updatePagination(const QVector<int> &pageNumbers, const QVector<bool> &startsPage) {
    const int n = m_blocks.size();
    if (pageNumbers.size() != n || startsPage.size() != n)
        return;
    if (m_pageNumbers.size() != n)
        m_pageNumbers.fill(1, n);
    if (m_startsPage.size() != n)
        m_startsPage.fill(false, n);
    for (int i = 0; i < n; ++i) {
        if (m_pageNumbers[i] != pageNumbers[i] || m_startsPage[i] != startsPage[i]) {
            m_pageNumbers[i] = pageNumbers[i];
            m_startsPage[i] = startsPage[i];
            const QModelIndex idx = this->index(i);
            emit dataChanged(idx, idx, {PageNumberRole, StartsPageRole});
        }
    }
}

int BlockModel::sceneNumberFor(int index) const {
    return (index >= 0 && index < m_sceneNumbers.size()) ? m_sceneNumbers[index] : 0;
}

int BlockModel::nextSceneNumberBefore(int index) const {
    int count = 1;
    const int limit = std::min(index, static_cast<int>(m_blocks.size()));
    for (int i = 0; i < limit; ++i) {
        if (m_blocks[i].type == Screenplay::BlockType::SceneHeading)
            ++count;
    }
    return count;
}

void BlockModel::recomputeSceneNumbers() {
    m_sceneNumbers.resize(m_blocks.size());
    int n = 0;
    for (int i = 0; i < m_blocks.size(); ++i) {
        if (m_blocks[i].type == Screenplay::BlockType::SceneHeading)
            m_sceneNumbers[i] = ++n;
        else
            m_sceneNumbers[i] = 0;
    }
}

NoteModel::NoteModel(QObject *parent) : QAbstractListModel(parent) {}

int NoteModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_notes.size();
}

QVariant NoteModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_notes.size())
        return {};
    const NoteCard &n = m_notes[index.row()];
    switch (role) {
    case IdRole:
        return n.id;
    case XRole:
        return n.x;
    case YRole:
        return n.y;
    case WidthRole:
        return n.width;
    case HeightRole:
        return n.height;
    case TitleRole:
        return n.title;
    case BodyRole:
        return n.body;
    case ColorRole:
        return n.color;
    case ZOrderRole:
        return m_zOrders.value(index.row(), 1);
    default:
        return {};
    }
}

QHash<int, QByteArray> NoteModel::roleNames() const {
    return {
        {IdRole, "noteId"},
        {XRole, "noteX"},
        {YRole, "noteY"},
        {WidthRole, "noteWidth"},
        {HeightRole, "noteHeight"},
        {TitleRole, "noteTitle"},
        {BodyRole, "noteBody"},
        {ColorRole, "noteColor"},
        {ZOrderRole, "noteZ"},
    };
}

void NoteModel::resetNotes(const QVector<NoteCard> &notes) {
    beginResetModel();
    m_notes = notes;
    m_zOrders.resize(notes.size());
    m_nextZ = 1;
    for (int i = 0; i < notes.size(); ++i)
        m_zOrders[i] = m_nextZ++;
    endResetModel();
}

int NoteModel::indexOf(const QString &id) const {
    for (int i = 0; i < m_notes.size(); ++i) {
        if (m_notes[i].id == id)
            return i;
    }
    return -1;
}

QString NoteModel::addNote(double x, double y) {
    static const QStringList kPalette{
        QStringLiteral("#FFF3A8"),
        QStringLiteral("#FFD1DC"),
        QStringLiteral("#CBE8FF"),
        QStringLiteral("#CCF3D8"),
        QStringLiteral("#E6D6FF"),
    };
    constexpr double kDefaultW = 200.0;
    constexpr double kDefaultH = 156.0;
    constexpr double kGap = 16.0;
    constexpr double kMargin = 16.0;

    auto findOverlap = [&](double cx, double cy) -> int {
        for (int i = 0; i < m_notes.size(); ++i) {
            const NoteCard &n = m_notes[i];
            const bool overlapX = cx < (n.x + n.width + kGap - 1.0) && (cx + kDefaultW + kGap - 1.0) > n.x;
            const bool overlapY = cy < (n.y + n.height + kGap - 1.0) && (cy + kDefaultH + kGap - 1.0) > n.y;
            if (overlapX && overlapY)
                return i;
        }
        return -1;
    };

    NoteCard card;
    card.id = QStringLiteral("note_%1_%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(m_nextId++);
    card.width = kDefaultW;
    card.height = kDefaultH;
    card.color = kPalette.first();

    // Case 1: Clicked below an existing note in the same vertical column ->
    // align X to that column and inherit its color as the same group.
    int aboveIdx = -1;
    double bestBottom = -1.0;
    for (int i = 0; i < m_notes.size(); ++i) {
        const NoteCard &n = m_notes[i];
        if (x >= (n.x - 24.0) && x <= (n.x + n.width + 24.0) && n.y < y) {
            const double bottom = n.y + n.height;
            if (bottom > bestBottom) {
                bestBottom = bottom;
                aboveIdx = i;
            }
        }
    }

    if (aboveIdx >= 0) {
        const NoteCard &above = m_notes[aboveIdx];
        card.x = above.x;
        card.color = above.color;
        const double snappedY = above.y + above.height + kGap;
        card.y = (y - (above.y + above.height) < 120.0) ? snappedY : std::max(snappedY, y - 24.0);
        for (int guard = 0; guard < 64; ++guard) {
            const int hit = findOverlap(card.x, card.y);
            if (hit < 0)
                break;
            card.y = m_notes[hit].y + m_notes[hit].height + kGap;
        }
    } else if (!m_notes.isEmpty()) {
        // Case 2: Clicked beside existing notes -> start a new column with a
        // distinct color so it visually represents a different group.
        int neighborIdx = -1;
        double bestDist = 1e9;
        for (int i = 0; i < m_notes.size(); ++i) {
            const NoteCard &n = m_notes[i];
            const bool sameRowBand = (y >= n.y - 24.0 && y <= n.y + n.height + 24.0);
            const double dx = std::abs(x - (n.x + n.width * 0.5));
            const double dy = std::abs(y - (n.y + n.height * 0.5));
            const double score = dx + (sameRowBand ? dy * 0.1 : dy * 2.0 + 400.0);
            if (score < bestDist) {
                bestDist = score;
                neighborIdx = i;
            }
        }

        QSet<QString> usedColors;
        for (const NoteCard &n : m_notes)
            usedColors.insert(n.color.toLower());

        QString chosenColor;
        for (const QString &c : kPalette) {
            if (!usedColors.contains(c.toLower())) {
                chosenColor = c;
                break;
            }
        }
        if (chosenColor.isEmpty()) {
            const QString neighborColor = (neighborIdx >= 0) ? m_notes[neighborIdx].color : QString();
            int idx = 0;
            for (int i = 0; i < kPalette.size(); ++i) {
                if (kPalette[i].compare(neighborColor, Qt::CaseInsensitive) == 0) {
                    idx = (i + 1) % kPalette.size();
                    break;
                }
            }
            chosenColor = kPalette[idx];
        }
        card.color = chosenColor;
        card.x = std::max(kMargin, x - kDefaultW * 0.5);
        card.y = std::max(kMargin, y - 24.0);

        if (neighborIdx >= 0) {
            const NoteCard &nb = m_notes[neighborIdx];
            if (y >= nb.y - 24.0 && y <= nb.y + nb.height + 24.0)
                card.y = nb.y;
            if (findOverlap(card.x, card.y) == neighborIdx) {
                if (x >= nb.x + nb.width * 0.5)
                    card.x = nb.x + nb.width + kGap;
                else if (nb.x - kDefaultW - kGap >= kMargin)
                    card.x = nb.x - kDefaultW - kGap;
                else
                    card.x = nb.x + nb.width + kGap;
            }
        }

        for (int guard = 0; guard < 64; ++guard) {
            const int hit = findOverlap(card.x, card.y);
            if (hit < 0)
                break;
            card.x = m_notes[hit].x + m_notes[hit].width + kGap;
        }
    } else {
        // First note on an empty corkboard.
        card.x = std::max(kMargin, x - kDefaultW * 0.5);
        card.y = std::max(kMargin, y - 24.0);
    }

    const int row = m_notes.size();
    beginInsertRows(QModelIndex(), row, row);
    m_notes.push_back(card);
    m_zOrders.push_back(m_nextZ++);
    endInsertRows();
    return card.id;
}

bool NoteModel::updateNoteText(const QString &id, const QString &title, const QString &body) {
    const int row = indexOf(id);
    if (row < 0)
        return false;
    if (m_notes[row].title == title && m_notes[row].body == body)
        return false;
    m_notes[row].title = title;
    m_notes[row].body = body;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {TitleRole, BodyRole});
    return true;
}

bool NoteModel::moveNote(const QString &id, double x, double y) {
    const int row = indexOf(id);
    if (row < 0)
        return false;
    const double nx = std::max(8.0, x);
    const double ny = std::max(8.0, y);
    if (std::abs(m_notes[row].x - nx) < 0.5 && std::abs(m_notes[row].y - ny) < 0.5)
        return false;
    m_notes[row].x = nx;
    m_notes[row].y = ny;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {XRole, YRole});
    return true;
}

bool NoteModel::resizeNote(const QString &id, double width, double height) {
    const int row = indexOf(id);
    if (row < 0)
        return false;
    const double nw = std::clamp(width, 150.0, 540.0);
    const double nh = std::clamp(height, 110.0, 2000.0);
    if (std::abs(m_notes[row].width - nw) < 0.5 && std::abs(m_notes[row].height - nh) < 0.5)
        return false;

    const double oldH = m_notes[row].height;
    m_notes[row].width = nw;
    m_notes[row].height = nh;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {WidthRole, HeightRole});

    // When a note grows taller, cascade-push any lower notes in overlapping
    // columns downward so cards never collide.
    if (nh > oldH + 0.5) {
        constexpr double kGap = 16.0;
        QVector<int> queue{row};
        QVector<bool> moved(m_notes.size(), false);
        while (!queue.isEmpty()) {
            const int cur = queue.takeFirst();
            const NoteCard &a = m_notes[cur];
            const double minBelowY = a.y + a.height + kGap;
            for (int i = 0; i < m_notes.size(); ++i) {
                if (i == cur)
                    continue;
                NoteCard &b = m_notes[i];
                const bool overlapX = b.x < (a.x + a.width + kGap - 1.0)
                                      && (b.x + b.width + kGap - 1.0) > a.x;
                if (overlapX && b.y >= a.y && b.y < minBelowY) {
                    b.y = minBelowY;
                    moved[i] = true;
                    queue.push_back(i);
                }
            }
        }
        for (int i = 0; i < moved.size(); ++i) {
            if (moved[i]) {
                const QModelIndex mi = index(i);
                emit dataChanged(mi, mi, {YRole});
            }
        }
    }

    return true;
}

double NoteModel::maxRight() const {
    double r = 0.0;
    for (const NoteCard &n : m_notes)
        r = std::max(r, n.x + n.width);
    return r;
}

double NoteModel::maxBottom() const {
    double b = 0.0;
    for (const NoteCard &n : m_notes)
        b = std::max(b, n.y + n.height);
    return b;
}

bool NoteModel::setNoteColor(const QString &id, const QString &color) {
    const int row = indexOf(id);
    if (row < 0 || color.isEmpty() || m_notes[row].color == color)
        return false;
    m_notes[row].color = color;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {ColorRole});
    return true;
}

bool NoteModel::bringToFront(const QString &id) {
    const int row = indexOf(id);
    if (row < 0)
        return false;
    m_zOrders[row] = m_nextZ++;
    const QModelIndex idx = index(row);
    emit dataChanged(idx, idx, {ZOrderRole});
    return true;
}

bool NoteModel::removeNote(const QString &id) {
    const int row = indexOf(id);
    if (row < 0)
        return false;
    beginRemoveRows(QModelIndex(), row, row);
    m_notes.removeAt(row);
    m_zOrders.removeAt(row);
    endRemoveRows();
    return true;
}

Backend::Backend(FilePicker *picker, Screenplay::FormatStyle defaultFormat, QObject *parent)
    : QObject(parent),
#if defined(Q_OS_MACOS)
      m_picker(picker ? picker : new MacOSFilePicker(this)),
#elif defined(Q_OS_WIN)
      m_picker(picker ? picker : new WindowsFilePicker(this)),
#else
      m_picker(picker ? picker : new PortalFilePicker(this)),
#endif
      m_defaultFormat(defaultFormat) {
    QSettings settings("kongmovie", "kongmovie");
    m_fontSizeHollywood = std::clamp(
        settings.value("fontSizeHollywood", kDefaultHollywoodFontPt).toInt(), kMinFontPt, kMaxFontPt);
    m_fontSizeKorean = std::clamp(
        settings.value("fontSizeKorean", kDefaultKoreanFontPt).toInt(), kMinFontPt, kMaxFontPt);
    const int defaultPos = (defaultFormat == Screenplay::FormatStyle::Korean) ? 1 : 0;
    const bool defaultFromFirst = (defaultFormat == Screenplay::FormatStyle::Korean);
    m_pageNumberPosition = std::clamp(settings.value("pageNumberPosition", defaultPos).toInt(), 0, 1);
    m_pageNumberFromFirst = settings.value("pageNumberFromFirst", defaultFromFirst).toBool();
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        m_showNavigator = settings.value("showNavigator", true).toBool();
        m_showCorkboard = settings.value("showCorkboard", false).toBool();
        m_corkboardWidth = std::max(0, settings.value("corkboardWidth", 0).toInt());
        m_autoSaveEnabled = settings.value("autoSaveEnabled", true).toBool();
    }

    m_autoSaveTimer.setSingleShot(true);
    m_autoSaveTimer.setInterval(10000);
    connect(&m_autoSaveTimer, &QTimer::timeout, this, &Backend::performAutoSave);

    m_viewStateSaveTimer.setSingleShot(true);
    m_viewStateSaveTimer.setInterval(400);
    connect(&m_viewStateSaveTimer, &QTimer::timeout, this, &Backend::flushEditorViewState);

    m_statusClearTimer.setSingleShot(true);
    m_statusClearTimer.setInterval(4500);
    connect(&m_statusClearTimer, &QTimer::timeout, this, [this] {
        if (!m_statusIsError)
            clearStatus();
    });
    connect(&m_spellChecker, &SpellChecker::revisionChanged, this, [this] {
        recomputeSpellingErrors();
        emit spellCheckChanged();
    });
    connect(&m_spellChecker, &SpellChecker::enabledChanged, this, &Backend::spellCheckChanged);

    newDocument();
}

void Backend::setActiveBlock(int index) {
    const int count = m_model.rowCount();
    if (count == 0)
        return;
    index = std::clamp(index, 0, count - 1);
    if (m_activeBlock == index)
        return;
    m_activeBlock = index;
    updateSuggestions(m_activeBlock);
    emit activeBlockChanged();
}

int Backend::activeBlockType() const {
    const auto &blocks = m_model.blocks();
    if (m_activeBlock < 0 || m_activeBlock >= blocks.size())
        return static_cast<int>(Screenplay::BlockType::Action);
    return static_cast<int>(blocks[m_activeBlock].type);
}

int Backend::activeSceneIndex() const {
    const auto &blocks = m_model.blocks();
    int sceneIdx = -1;
    int seen = -1;
    for (int i = 0; i < blocks.size() && i <= m_activeBlock; ++i) {
        if (blocks[i].type == Screenplay::BlockType::SceneHeading) {
            ++seen;
            sceneIdx = seen;
        }
    }
    return sceneIdx;
}

void Backend::setFormat(int format) {
    const auto next = (format == static_cast<int>(Screenplay::FormatStyle::Korean))
                        ? Screenplay::FormatStyle::Korean
                        : Screenplay::FormatStyle::Hollywood;
    if (m_doc.format == next)
        return;
    const int prevFont = fontSize();
    pushUndoSnapshot(false);
    m_doc.format = next;
    m_doc.hasExplicitFormat = true;
    emit formatChanged();
    if (fontSize() != prevFont)
        emit fontSizeChanged();
    emit layoutMetricsChanged();
    rebuildDerivedState();
    updateDirty();
    updateSuggestions(m_activeBlock);
    setStatus(next == Screenplay::FormatStyle::Korean ? StatusKind::FormatKorean : StatusKind::FormatHollywood);
}

void Backend::toggleFormat() {
    setFormat(m_doc.format == Screenplay::FormatStyle::Korean
                  ? static_cast<int>(Screenplay::FormatStyle::Hollywood)
                  : static_cast<int>(Screenplay::FormatStyle::Korean));
}

int Backend::fontSize() const {
    return m_doc.format == Screenplay::FormatStyle::Korean ? m_fontSizeKorean : m_fontSizeHollywood;
}

void Backend::setFontSize(int pt) {
    const int clamped = std::clamp(pt, kMinFontPt, kMaxFontPt);
    int &target = (m_doc.format == Screenplay::FormatStyle::Korean) ? m_fontSizeKorean : m_fontSizeHollywood;
    if (target == clamped)
        return;
    target = clamped;
    QSettings settings("kongmovie", "kongmovie");
    settings.setValue(m_doc.format == Screenplay::FormatStyle::Korean ? "fontSizeKorean" : "fontSizeHollywood",
                      target);
    emit fontSizeChanged();
    emit layoutMetricsChanged();
    rebuildDerivedState();
}

void Backend::setPageNumberPosition(int pos) {
    const int clamped = std::clamp(pos, 0, 1);
    if (m_pageNumberPosition == clamped)
        return;
    m_pageNumberPosition = clamped;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("pageNumberPosition", m_pageNumberPosition);
        settings.sync();
    }
    emit pageNumberOptionsChanged();
    rebuildDerivedState();
}

void Backend::setPageNumberFromFirst(bool fromFirst) {
    if (m_pageNumberFromFirst == fromFirst)
        return;
    m_pageNumberFromFirst = fromFirst;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("pageNumberFromFirst", m_pageNumberFromFirst);
        settings.sync();
    }
    emit pageNumberOptionsChanged();
    rebuildDerivedState();
}

ScreenplayPrinter::PageNumberOptions Backend::pageNumberOptions() const {
    return {
        m_pageNumberPosition == 1 ? ScreenplayPrinter::PageNumberPosition::Bottom
                                  : ScreenplayPrinter::PageNumberPosition::Top,
        m_pageNumberFromFirst,
    };
}

QString Backend::fontFamily() const {
    return ScreenplayPrinter::resolveFontFamily(m_doc.format);
}

QVariantMap Backend::pageMetrics() const {
    const auto m = ScreenplayPrinter::pageMetricsFor(m_doc.format);
    return {
        {"pageWidthPt", m.pagePt.width()},
        {"pageHeightPt", m.pagePt.height()},
        {"leftPt", m.leftPt},
        {"rightPt", m.rightPt},
        {"topPt", m.topPt},
        {"bottomPt", m.bottomPt},
        {"bodyWidthPt", m.bodyWidthPt()},
    };
}

QVariantList Backend::blockBoxes() const {
    QVariantList list;
    const double pt = fontSize();
    for (int t = 0; t <= static_cast<int>(Screenplay::BlockType::Transition); ++t) {
        const auto box = ScreenplayPrinter::blockBoxFor(
            m_doc.format, static_cast<Screenplay::BlockType>(t), pt);
        list.push_back(QVariantMap{
            {"leftPt", box.leftPt},
            {"widthPt", box.widthPt},
            {"fontPt", box.fontPt},
            {"lineHeight", box.lineHeight},
            {"spaceBeforePt", box.spaceBeforePt},
            {"bold", box.bold},
            {"italic", box.italic},
            {"uppercase", box.uppercase},
            {"alignRight", box.align == Qt::AlignRight},
        });
    }
    return list;
}

void Backend::prepareEditorDocument(QObject *quickTextDoc, int blockType, int blockIndex) {
    if (auto *qtd = qobject_cast<QQuickTextDocument *>(quickTextDoc)) {
        if (auto *doc = qtd->textDocument()) {
            doc->setDocumentMargin(0.0);
            const auto type = static_cast<Screenplay::BlockType>(Screenplay::clampType(blockType));
            auto *highlighter = doc->findChild<SpellHighlighter *>(QString(), Qt::FindDirectChildrenOnly);
            if (!highlighter)
                new SpellHighlighter(doc, &m_spellChecker, type, blockIndex);
            else {
                highlighter->setBlockIndex(blockIndex);
                highlighter->setBlockType(type);
            }
        }
    }
}

void Backend::setAutoSaveEnabled(bool enabled) {
    if (m_autoSaveEnabled == enabled)
        return;
    m_autoSaveEnabled = enabled;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("autoSaveEnabled", m_autoSaveEnabled);
        settings.sync();
    }
    if (m_autoSaveEnabled)
        scheduleAutoSaveIfNeeded();
    else
        m_autoSaveTimer.stop();
    emit autoSaveChanged();
}

void Backend::setAutoSaveIntervalMs(int ms) {
    m_autoSaveTimer.setInterval(std::max(10, ms));
    if (m_autoSaveTimer.isActive())
        m_autoSaveTimer.start();
}

void Backend::scheduleAutoSaveIfNeeded() {
    if (!m_autoSaveEnabled || !m_dirty || m_filePath.isEmpty()
        || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        m_autoSaveTimer.stop();
        return;
    }
    m_autoSaveTimer.start();
}

void Backend::performAutoSave() {
    if (!m_autoSaveEnabled || !m_dirty || m_filePath.isEmpty()
        || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        return;
    }
    saveToFile(m_filePath, true);
}

void Backend::updateEditorViewState(int cursorBlock, int cursorPos, int topBlock, double topOffset) {
    const int count = m_model.rowCount();
    if (count <= 0)
        return;
    const int clampedCursorBlock = std::clamp(cursorBlock, 0, count - 1);
    const int maxCursor = static_cast<int>(m_model.blocks()[clampedCursorBlock].text.size());
    const int clampedCursorPos = (cursorPos < 0) ? maxCursor : std::clamp(cursorPos, 0, maxCursor);
    const int clampedTopBlock = std::clamp(topBlock, 0, count - 1);

    if (m_savedCursorBlock == clampedCursorBlock && m_savedCursorPos == clampedCursorPos
        && m_savedTopBlock == clampedTopBlock && std::abs(m_savedTopOffset - topOffset) < 0.5) {
        return;
    }
    m_savedCursorBlock = clampedCursorBlock;
    m_savedCursorPos = clampedCursorPos;
    m_savedTopBlock = clampedTopBlock;
    m_savedTopOffset = topOffset;
    if (!m_filePath.isEmpty() && qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        m_viewStateSaveTimer.start();
}

void Backend::flushEditorViewState() {
    m_viewStateSaveTimer.stop();
    saveEditorViewStateNow();
}

void Backend::saveEditorViewStateNow() const {
    if (m_filePath.isEmpty() || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        return;
    const QString key = QString::fromLatin1(
        m_filePath.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    QSettings settings("kongmovie", "kongmovie");
    settings.beginGroup("viewState");
    settings.beginGroup(key);
    settings.setValue("cursorBlock", m_savedCursorBlock);
    settings.setValue("cursorPos", m_savedCursorPos);
    settings.setValue("topBlock", m_savedTopBlock);
    settings.setValue("topOffset", m_savedTopOffset);
    settings.endGroup();
    settings.endGroup();
    settings.sync();
}

void Backend::loadEditorViewStateForFile(const QString &scriptPath) {
    m_hasSavedViewState = false;
    m_savedCursorBlock = 0;
    m_savedCursorPos = 0;
    m_savedTopBlock = 0;
    m_savedTopOffset = 0.0;

    const int count = m_model.rowCount();
    if (scriptPath.isEmpty() || count <= 0 || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        return;

    const QString key = QString::fromLatin1(
        scriptPath.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    QSettings settings("kongmovie", "kongmovie");
    settings.beginGroup("viewState");
    settings.beginGroup(key);
    if (settings.contains("cursorBlock") || settings.contains("topBlock")) {
        const int cb = std::clamp(settings.value("cursorBlock", 0).toInt(), 0, count - 1);
        const int maxPos = static_cast<int>(m_model.blocks()[cb].text.size());
        const int cp = std::clamp(settings.value("cursorPos", 0).toInt(), 0, maxPos);
        const int tb = std::clamp(settings.value("topBlock", cb).toInt(), 0, count - 1);
        const double to = settings.value("topOffset", 0.0).toDouble();
        m_savedCursorBlock = cb;
        m_savedCursorPos = cp;
        m_savedTopBlock = tb;
        m_savedTopOffset = to;
        m_hasSavedViewState = (cb > 0 || cp > 0 || tb > 0 || std::abs(to) > 0.5);
    }
    settings.endGroup();
    settings.endGroup();
}

int Backend::findActiveBlock() const {
    if (m_findCurrentIndex < 0 || m_findCurrentIndex >= m_findMatches.size())
        return -1;
    return m_findMatches[m_findCurrentIndex].blockIndex;
}

int Backend::findActiveStart() const {
    if (m_findCurrentIndex < 0 || m_findCurrentIndex >= m_findMatches.size())
        return -1;
    return m_findMatches[m_findCurrentIndex].start;
}

int Backend::findActiveLength() const {
    if (m_findCurrentIndex < 0 || m_findCurrentIndex >= m_findMatches.size())
        return 0;
    return m_findMatches[m_findCurrentIndex].length;
}

void Backend::setFindQuery(const QString &query) {
    if (m_findQuery == query)
        return;
    m_findQuery = query;
    recomputeFindMatches(false);
}

void Backend::setFindCaseSensitive(bool cs) {
    if (m_findCaseSensitive == cs)
        return;
    m_findCaseSensitive = cs;
    recomputeFindMatches(true);
}

void Backend::recomputeFindMatches(bool preferCurrentPosition) {
    const int prevBlock = findActiveBlock();
    const int prevStart = findActiveStart();
    m_findMatches.clear();

    if (!m_findQuery.isEmpty()) {
        const Qt::CaseSensitivity cs = m_findCaseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
        const auto &blocks = m_model.blocks();
        for (int bi = 0; bi < blocks.size(); ++bi) {
            const QString &text = blocks[bi].text;
            int pos = 0;
            while ((pos = text.indexOf(m_findQuery, pos, cs)) >= 0) {
                m_findMatches.push_back({bi, pos, static_cast<int>(m_findQuery.size())});
                pos += std::max(1, static_cast<int>(m_findQuery.size()));
            }
        }
    }

    if (m_findMatches.isEmpty()) {
        m_findCurrentIndex = -1;
    } else if (preferCurrentPosition && prevBlock >= 0) {
        int chosen = 0;
        for (int i = 0; i < m_findMatches.size(); ++i) {
            const auto &m = m_findMatches[i];
            if (m.blockIndex > prevBlock || (m.blockIndex == prevBlock && m.start >= prevStart)) {
                chosen = i;
                break;
            }
        }
        m_findCurrentIndex = chosen;
    } else {
        // Pick first match at or after the active block for natural forward search.
        int chosen = 0;
        for (int i = 0; i < m_findMatches.size(); ++i) {
            if (m_findMatches[i].blockIndex >= m_activeBlock) {
                chosen = i;
                break;
            }
        }
        m_findCurrentIndex = chosen;
    }

    if (m_findCurrentIndex >= 0) {
        const int matchBlock = m_findMatches[m_findCurrentIndex].blockIndex;
        if (matchBlock != m_activeBlock) {
            m_activeBlock = matchBlock;
            emit activeBlockChanged();
        }
    }
    syncSearchHighlight();
    emit findChanged();
}

void Backend::syncSearchHighlight() {
    m_spellChecker.setSearchHighlight(m_findQuery, m_findCaseSensitive,
                                      findActiveBlock(), findActiveStart(), findActiveLength());
}

void Backend::findNext() {
    if (m_findMatches.isEmpty()) {
        if (!m_findQuery.isEmpty())
            recomputeFindMatches(false);
        return;
    }
    m_findCurrentIndex = (m_findCurrentIndex + 1) % m_findMatches.size();
    const int matchBlock = m_findMatches[m_findCurrentIndex].blockIndex;
    if (matchBlock != m_activeBlock) {
        m_activeBlock = matchBlock;
        emit activeBlockChanged();
    }
    syncSearchHighlight();
    emit findChanged();
}

void Backend::findPrevious() {
    if (m_findMatches.isEmpty()) {
        if (!m_findQuery.isEmpty())
            recomputeFindMatches(false);
        return;
    }
    m_findCurrentIndex = (m_findCurrentIndex - 1 + m_findMatches.size()) % m_findMatches.size();
    const int matchBlock = m_findMatches[m_findCurrentIndex].blockIndex;
    if (matchBlock != m_activeBlock) {
        m_activeBlock = matchBlock;
        emit activeBlockChanged();
    }
    syncSearchHighlight();
    emit findChanged();
}

bool Backend::replaceCurrent(const QString &replacement) {
    if (m_findQuery.isEmpty() || m_findCurrentIndex < 0 || m_findCurrentIndex >= m_findMatches.size())
        return false;
    const FindMatch match = m_findMatches[m_findCurrentIndex];
    const auto &blocks = m_model.blocks();
    if (match.blockIndex < 0 || match.blockIndex >= blocks.size())
        return false;

    QString updated = blocks[match.blockIndex].text;
    if (match.start < 0 || match.start + match.length > updated.size())
        return false;
    updated.replace(match.start, match.length, replacement);

    pushUndoSnapshot(false);
    m_model.setBlockText(match.blockIndex, updated);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();

    // Advance cleanly past the replaced span so replacing "A" with "AA" never loops on itself.
    const int resumeStart = match.start + replacement.size();
    int nextIdx = -1;
    for (int i = 0; i < m_findMatches.size(); ++i) {
        const auto &m = m_findMatches[i];
        if (m.blockIndex > match.blockIndex || (m.blockIndex == match.blockIndex && m.start >= resumeStart)) {
            nextIdx = i;
            break;
        }
    }
    if (!m_findMatches.isEmpty()) {
        m_findCurrentIndex = (nextIdx >= 0) ? nextIdx : 0;
        const int matchBlock = m_findMatches[m_findCurrentIndex].blockIndex;
        if (matchBlock != m_activeBlock) {
            m_activeBlock = matchBlock;
            emit activeBlockChanged();
        }
        syncSearchHighlight();
        emit findChanged();
    }
    return true;
}

int Backend::replaceAll(const QString &replacement) {
    if (m_findQuery.isEmpty())
        return 0;
    if (m_findMatches.isEmpty())
        recomputeFindMatches(false);
    if (m_findMatches.isEmpty())
        return 0;

    const Qt::CaseSensitivity cs = m_findCaseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    const auto blocks = m_model.blocks();
    struct Patch {
        int index;
        QString text;
    };
    QVector<Patch> patches;
    int totalReplaced = 0;

    for (int bi = 0; bi < blocks.size(); ++bi) {
        const QString &orig = blocks[bi].text;
        QString out;
        int pos = 0;
        int last = 0;
        int count = 0;
        while ((pos = orig.indexOf(m_findQuery, pos, cs)) >= 0) {
            out += orig.mid(last, pos - last);
            out += replacement;
            pos += std::max(1, static_cast<int>(m_findQuery.size()));
            last = pos;
            ++count;
        }
        if (count > 0) {
            out += orig.mid(last);
            patches.push_back({bi, out});
            totalReplaced += count;
        }
    }

    if (totalReplaced == 0)
        return 0;

    pushUndoSnapshot(false);
    for (const auto &p : patches)
        m_model.setBlockText(p.index, p.text);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    setStatus(StatusKind::ReplacedAll, {}, false, totalReplaced);
    return totalReplaced;
}

void Backend::clearFind() {
    if (m_findQuery.isEmpty() && m_findMatches.isEmpty() && m_findCurrentIndex < 0)
        return;
    m_findQuery.clear();
    m_findMatches.clear();
    m_findCurrentIndex = -1;
    syncSearchHighlight();
    emit findChanged();
}

void Backend::startSpellChecker() {
    m_spellChecker.loadDictionariesAsync();
}

void Backend::setSpellCheckEnabled(bool enabled) {
    m_spellChecker.setEnabled(enabled);
}

void Backend::setAllSelected(bool selected) {
    if (m_allSelected == selected)
        return;
    m_allSelected = selected;
    if (m_allSelected)
        dismissSuggestions();
    emit allSelectedChanged();
}

void Backend::setShowNavigator(bool show) {
    if (m_showNavigator == show)
        return;
    m_showNavigator = show;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("showNavigator", m_showNavigator);
        settings.sync();
    }
    emit workspaceLayoutChanged();
}

void Backend::setShowCorkboard(bool show) {
    if (m_showCorkboard == show)
        return;
    m_showCorkboard = show;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("showCorkboard", m_showCorkboard);
        settings.sync();
    }
    emit workspaceLayoutChanged();
}

void Backend::setCorkboardWidth(int width) {
    const int clamped = width <= 0 ? 0 : std::max(260, width);
    if (m_corkboardWidth == clamped)
        return;
    m_corkboardWidth = clamped;
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("corkboardWidth", m_corkboardWidth);
        settings.sync();
    }
    emit workspaceLayoutChanged();
}

QString Backend::plainBodyText() const {
    const auto &blocks = m_model.blocks();
    QString out;
    int sceneNum = 0;
    bool havePrev = false;
    Screenplay::BlockType prevType = Screenplay::BlockType::Action;

    for (const auto &block : blocks) {
        const QString trimmed = block.text.trimmed();
        if (trimmed.isEmpty())
            continue;

        QString piece;
        if (block.type == Screenplay::BlockType::SceneHeading) {
            ++sceneNum;
            piece = Screenplay::formatDisplayHeading(trimmed, sceneNum, m_doc.format);
        } else if (block.type == Screenplay::BlockType::Character && m_doc.format == Screenplay::FormatStyle::Hollywood) {
            piece = trimmed.toUpper();
        } else if (block.type == Screenplay::BlockType::Transition && m_doc.format == Screenplay::FormatStyle::Hollywood) {
            piece = trimmed.toUpper();
        } else {
            piece = trimmed;
        }

        if (havePrev) {
            const bool insideDialogueGroup =
                (prevType == Screenplay::BlockType::Character
                 && (block.type == Screenplay::BlockType::Parenthetical || block.type == Screenplay::BlockType::Dialogue))
                || (prevType == Screenplay::BlockType::Parenthetical && block.type == Screenplay::BlockType::Dialogue)
                || (prevType == Screenplay::BlockType::Dialogue && block.type == Screenplay::BlockType::Parenthetical);
            out += insideDialogueGroup ? QStringLiteral("\n") : QStringLiteral("\n\n");
        }
        out += piece;
        havePrev = true;
        prevType = block.type;
    }
    return out;
}

void Backend::copyAllBody() {
    if (QClipboard *cb = QGuiApplication::clipboard())
        cb->setText(plainBodyText());
    setStatus(StatusKind::CopiedAll);
}

void Backend::cutAllBody() {
    if (QClipboard *cb = QGuiApplication::clipboard())
        cb->setText(plainBodyText());
    clearAllBody();
    setStatus(StatusKind::CutAll);
}

void Backend::clearAllBody() {
    setAllSelected(false);
    pushUndoSnapshot(false);
    QVector<Screenplay::Block> emptyBlocks{{Screenplay::BlockType::SceneHeading, QString()}};
    m_model.resetBlocks(emptyBlocks);
    m_activeBlock = 0;
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(0);
    requestFocus(0, 0);
}

QString Backend::addNote(double x, double y) {
    const QString id = m_noteModel.addNote(x, y);
    emit notesChanged();
    saveNotesToSidecar();
    return id;
}

void Backend::updateNoteText(const QString &id, const QString &title, const QString &body) {
    if (m_noteModel.updateNoteText(id, title, body))
        saveNotesToSidecar();
}

void Backend::moveNote(const QString &id, double x, double y) {
    if (m_noteModel.moveNote(id, x, y)) {
        emit notesChanged();
        saveNotesToSidecar();
    }
}

void Backend::resizeNote(const QString &id, double width, double height) {
    if (m_noteModel.resizeNote(id, width, height)) {
        emit notesChanged();
        saveNotesToSidecar();
    }
}

void Backend::setNoteColor(const QString &id, const QString &color) {
    if (m_noteModel.setNoteColor(id, color))
        saveNotesToSidecar();
}

void Backend::bringNoteToFront(const QString &id) {
    m_noteModel.bringToFront(id);
}

void Backend::removeNote(const QString &id) {
    if (m_noteModel.removeNote(id)) {
        emit notesChanged();
        saveNotesToSidecar();
    }
}

void Backend::setSynopsisData(const QString &synopsis, const QString &characterNotes) {
    if (m_synopsis == synopsis && m_characterNotes == characterNotes)
        return;
    m_synopsis = synopsis;
    m_characterNotes = characterNotes;
    emit synopsisChanged();
    rebuildDerivedState();
    saveNotesToSidecar();
}

void Backend::setSynopsisAndCharacters(const QString &synopsis, const QVariantList &profiles) {
    QVariantList cleaned;
    for (const QVariant &v : profiles) {
        const QVariantMap m = v.toMap();
        const QString name = m.value(QStringLiteral("name")).toString();
        const QString role = m.value(QStringLiteral("role")).toString();
        const QString bio = m.value(QStringLiteral("bio")).toString();
        if (name.trimmed().isEmpty() && role.trimmed().isEmpty() && bio.trimmed().isEmpty())
            continue;
        cleaned.push_back(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("role"), role},
            {QStringLiteral("bio"), bio},
        });
    }
    if (m_synopsis == synopsis && m_characterProfiles == cleaned && m_characterNotes.isEmpty())
        return;
    m_synopsis = synopsis;
    m_characterProfiles = cleaned;
    m_characterNotes.clear();
    emit synopsisChanged();
    rebuildDerivedState();
    saveNotesToSidecar();
}

QStringList Backend::scriptCharacters() const {
    QStringList names;
    QSet<QString> seen;
    for (const auto &block : m_model.blocks()) {
        if (block.type != Screenplay::BlockType::Character)
            continue;
        const QString name = Screenplay::normalizeCharacter(block.text);
        if (name.isEmpty())
            continue;
        const QString key = name.toLower();
        if (seen.contains(key))
            continue;
        seen.insert(key);
        names.push_back(name);
    }
    return names;
}

QString Backend::notesFilePathFor(const QString &scriptPath) const {
    if (scriptPath.isEmpty())
        return {};
    return scriptPath + QStringLiteral(".notes.json");
}

void Backend::loadNotesForFile(const QString &scriptPath) {
    QVector<NoteCard> loaded;
    QString loadedSynopsis;
    QString loadedCharacterNotes;
    QVariantList loadedProfiles;
    const QString path = notesFilePathFor(scriptPath);
    if (!path.isEmpty()) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
            loadedSynopsis = root.value(QStringLiteral("synopsis")).toString();
            loadedCharacterNotes = root.value(QStringLiteral("characterNotes")).toString();
            const QJsonArray profArr = root.value(QStringLiteral("characterProfiles")).toArray();
            for (const QJsonValue &v : profArr) {
                const QJsonObject o = v.toObject();
                loadedProfiles.push_back(QVariantMap{
                    {QStringLiteral("name"), o.value(QStringLiteral("name")).toString()},
                    {QStringLiteral("role"), o.value(QStringLiteral("role")).toString()},
                    {QStringLiteral("bio"), o.value(QStringLiteral("bio")).toString()},
                });
            }
            if (loadedProfiles.isEmpty() && !loadedCharacterNotes.trimmed().isEmpty()) {
                loadedProfiles.push_back(QVariantMap{
                    {QStringLiteral("name"), QString()},
                    {QStringLiteral("role"), QString()},
                    {QStringLiteral("bio"), loadedCharacterNotes},
                });
            }
            const QJsonArray arr = root.value(QStringLiteral("notes")).toArray();
            for (const QJsonValue &v : arr) {
                const QJsonObject o = v.toObject();
                NoteCard card;
                card.id = o.value(QStringLiteral("id")).toString();
                if (card.id.isEmpty())
                    card.id = QStringLiteral("note_%1").arg(loaded.size() + 1);
                card.x = std::max(8.0, o.value(QStringLiteral("x")).toDouble(24.0));
                card.y = std::max(8.0, o.value(QStringLiteral("y")).toDouble(24.0));
                card.width = std::clamp(o.value(QStringLiteral("width")).toDouble(200.0), 150.0, 540.0);
                card.height = std::clamp(o.value(QStringLiteral("height")).toDouble(156.0), 110.0, 2000.0);
                card.title = o.value(QStringLiteral("title")).toString();
                card.body = o.value(QStringLiteral("body")).toString();
                card.color = o.value(QStringLiteral("color")).toString(QStringLiteral("#FFF3A8"));
                loaded.push_back(card);
            }
        }
    }
    m_noteModel.resetNotes(loaded);
    m_synopsis = loadedSynopsis;
    m_characterNotes = loadedCharacterNotes;
    m_characterProfiles = loadedProfiles;
    emit notesChanged();
    emit synopsisChanged();
}

void Backend::saveNotesToSidecar() const {
    if (m_filePath.isEmpty() || !qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT"))
        return;
    const QString path = notesFilePathFor(m_filePath);
    const auto &notes = m_noteModel.notes();
    if (notes.isEmpty() && m_synopsis.trimmed().isEmpty() && m_characterNotes.trimmed().isEmpty()
        && m_characterProfiles.isEmpty()) {
        if (QFileInfo::exists(path))
            QFile::remove(path);
        return;
    }
    QJsonArray arr;
    for (const NoteCard &n : notes) {
        arr.push_back(QJsonObject{
            {QStringLiteral("id"), n.id},
            {QStringLiteral("x"), n.x},
            {QStringLiteral("y"), n.y},
            {QStringLiteral("width"), n.width},
            {QStringLiteral("height"), n.height},
            {QStringLiteral("title"), n.title},
            {QStringLiteral("body"), n.body},
            {QStringLiteral("color"), n.color},
        });
    }
    QJsonObject root{{QStringLiteral("notes"), arr}};
    if (!m_synopsis.isEmpty())
        root.insert(QStringLiteral("synopsis"), m_synopsis);
    if (!m_characterNotes.isEmpty())
        root.insert(QStringLiteral("characterNotes"), m_characterNotes);
    if (!m_characterProfiles.isEmpty()) {
        QJsonArray profArr;
        for (const QVariant &v : m_characterProfiles) {
            const QVariantMap m = v.toMap();
            profArr.push_back(QJsonObject{
                {QStringLiteral("name"), m.value(QStringLiteral("name")).toString()},
                {QStringLiteral("role"), m.value(QStringLiteral("role")).toString()},
                {QStringLiteral("bio"), m.value(QStringLiteral("bio")).toString()},
            });
        }
        root.insert(QStringLiteral("characterProfiles"), profArr);
    }
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text) && file.write(bytes) == bytes.size())
        file.commit();
}

QVariantMap Backend::spellInfoAt(int blockIndex, int cursorPos) const {
    QVariantMap info{
        {"misspelled", false},
        {"word", QString()},
        {"start", 0},
        {"length", 0},
        {"suggestions", QStringList{}},
    };
    const auto &blocks = m_model.blocks();
    if (!m_spellChecker.enabled() || !m_spellChecker.available() || blockIndex < 0 || blockIndex >= blocks.size())
        return info;
    const auto &block = blocks[blockIndex];
    const auto misspellings = m_spellChecker.findMisspellings(block.text, block.type);
    for (const auto &m : misspellings) {
        if (cursorPos >= m.start && cursorPos <= m.start + m.length) {
            info["misspelled"] = true;
            info["word"] = m.word;
            info["start"] = m.start;
            info["length"] = m.length;
            QStringList suggs;
            if (m.isSpacing && !m.spacingSuggestion.isEmpty())
                suggs.push_back(m.spacingSuggestion);
            for (const QString &s : m_spellChecker.suggestionsFor(m.word, 6)) {
                if (!suggs.contains(s))
                    suggs.push_back(s);
                if (suggs.size() >= 6)
                    break;
            }
            info["suggestions"] = suggs;
            return info;
        }
    }
    return info;
}

void Backend::replaceSpellWord(int blockIndex, int start, int length, const QString &replacement) {
    const auto &blocks = m_model.blocks();
    if (blockIndex < 0 || blockIndex >= blocks.size() || start < 0 || length <= 0
        || start + length > blocks[blockIndex].text.size()) {
        return;
    }
    QString updated = blocks[blockIndex].text;
    updated.replace(start, length, replacement);
    pushUndoSnapshot(false);
    m_model.setBlockText(blockIndex, updated);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    if (blockIndex == m_activeBlock)
        updateSuggestions(blockIndex);
    requestFocus(blockIndex, start + replacement.size());
}

void Backend::addWordToDictionary(const QString &word) {
    m_spellChecker.addUserWord(word);
}

void Backend::ignoreSpellWord(const QString &word) {
    m_spellChecker.ignoreWord(word);
}

int Backend::autoFixAllSpelling() {
    if (!m_spellChecker.enabled() || !m_spellChecker.available())
        return 0;

    const auto blocks = m_model.blocks();
    struct BlockPatch {
        int index;
        QString text;
    };
    QVector<BlockPatch> patches;
    int fixedCount = 0;

    for (int i = 0; i < blocks.size(); ++i) {
        const auto misspellings = m_spellChecker.findMisspellings(blocks[i].text, blocks[i].type);
        if (misspellings.isEmpty())
            continue;
        QString text = blocks[i].text;
        bool blockModified = false;
        // Replace right-to-left so earlier indices stay valid.
        for (int j = misspellings.size() - 1; j >= 0; --j) {
            const auto &m = misspellings[j];
            QString replacement;
            if (m.isSpacing && !m.spacingSuggestion.isEmpty()) {
                replacement = m.spacingSuggestion;
            } else {
                const QStringList suggs = m_spellChecker.suggestionsFor(m.word, 1);
                if (!suggs.isEmpty())
                    replacement = suggs.first();
            }
            if (!replacement.isEmpty()) {
                text.replace(m.start, m.length, replacement);
                ++fixedCount;
                blockModified = true;
            }
        }
        if (blockModified)
            patches.push_back({i, text});
    }

    if (fixedCount == 0) {
        setStatus(StatusKind::SpellNothingToFix);
        return 0;
    }

    pushUndoSnapshot(false);
    for (const auto &p : patches)
        m_model.setBlockText(p.index, p.text);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    updateSuggestions(m_activeBlock);
    setStatus(StatusKind::SpellFixed, {}, false, fixedCount);
    return fixedCount;
}

QString Backend::lastFilePath() const {
    QSettings settings("kongmovie", "kongmovie");
    return settings.value("lastFilePath").toString();
}

void Backend::increaseFontSize() {
    setFontSize(fontSize() + 1);
}

void Backend::decreaseFontSize() {
    setFontSize(fontSize() - 1);
}

void Backend::resetFontSize() {
    setFontSize(static_cast<int>(ScreenplayPrinter::defaultFontPtFor(m_doc.format)));
}

QString Backend::fileName() const {
    if (m_filePath.isEmpty())
        return tr("Untitled.fountain");
    return QFileInfo(m_filePath).fileName();
}

QString Backend::statusMessage() const {
    switch (m_statusKind) {
    case StatusKind::None:
        return {};
    case StatusKind::Saved:
        return tr("Saved %1").arg(m_statusArg);
    case StatusKind::AutoSaved:
        return tr("Auto-saved %1").arg(m_statusArg);
    case StatusKind::Opened:
        return tr("Opened %1").arg(m_statusArg);
    case StatusKind::ExportedPdf:
        return tr("Exported PDF to %1").arg(m_statusArg);
    case StatusKind::ExportedHwpx:
        return tr("Exported HWPX to %1").arg(m_statusArg);
    case StatusKind::OpenFailed:
        return tr("Could not open %1").arg(m_statusArg);
    case StatusKind::SaveFailed:
        return tr("Could not save: %1").arg(m_statusArg);
    case StatusKind::ExportFailed:
        return tr("PDF export failed: %1").arg(m_statusArg);
    case StatusKind::HwpxExportFailed:
        return tr("HWPX export failed: %1").arg(m_statusArg);
    case StatusKind::DialogError:
        return m_statusArg;
    case StatusKind::FormatKorean:
        return tr("Switched to Korean format");
    case StatusKind::FormatHollywood:
        return tr("Switched to Hollywood format");
    case StatusKind::SpellFixed:
        return tr("Fixed %Ln spelling errors", "", m_statusCount);
    case StatusKind::SpellNothingToFix:
        return tr("No automatic spelling fixes available");
    case StatusKind::CopiedAll:
        return tr("Copied entire screenplay");
    case StatusKind::CutAll:
        return tr("Cut entire screenplay");
    case StatusKind::ReplacedAll:
        return tr("Replaced %Ln occurrences", "", m_statusCount);
    }
    return {};
}

void Backend::refreshTranslations() {
    emit fileChanged();
    emit statusChanged();
    rebuildDerivedState();
}

void Backend::newDocument() {
    flushEditorViewState();
    m_doc = Screenplay::Document{};
    m_doc.format = m_defaultFormat;
    m_doc.hasExplicitFormat = true;
    m_doc.blocks.push_back({Screenplay::BlockType::SceneHeading, QString()});
    m_model.resetBlocks(m_doc.blocks);
    m_noteModel.resetNotes({});
    m_synopsis.clear();
    m_characterNotes.clear();
    m_characterProfiles.clear();
    emit notesChanged();
    emit synopsisChanged();
    m_filePath.clear();
    m_undoStack.clear();
    m_redoStack.clear();
    m_lastEditBlock = -1;
    m_lastEditMs = 0;
    m_activeBlock = 0;
    m_hasSavedViewState = false;
    m_savedCursorBlock = 0;
    m_savedCursorPos = 0;
    m_savedTopBlock = 0;
    m_savedTopOffset = 0.0;
    setAllSelected(false);
    m_spellChecker.clearIgnoredWords();
    m_savedFountain = Screenplay::toFountain(m_doc);

    emit fileChanged();
    emit formatChanged();
    emit fontSizeChanged();
    emit layoutMetricsChanged();
    emit titlePageChanged();
    emit undoStateChanged();
    emit activeBlockChanged();
    rebuildDerivedState();
    updateDirty();
    clearStatus();
    requestFocus(0, 0);
}

bool Backend::loadFromFile(const QString &path) {
    flushEditorViewState();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setStatus(StatusKind::OpenFailed, QFileInfo(path).fileName(), true);
        return false;
    }
    const QString text = QString::fromUtf8(file.readAll());
    m_doc = Screenplay::parseFountain(text, m_defaultFormat);
    m_model.resetBlocks(m_doc.blocks);
    m_filePath = QFileInfo(path).absoluteFilePath();
    loadNotesForFile(m_filePath);
    loadEditorViewStateForFile(m_filePath);
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("lastFilePath", m_filePath);
        settings.sync();
    }
    m_savedFountain = Screenplay::toFountain(m_doc);
    m_undoStack.clear();
    m_redoStack.clear();
    m_lastEditBlock = -1;
    m_lastEditMs = 0;
    m_activeBlock = m_savedCursorBlock;
    setAllSelected(false);
    m_spellChecker.clearIgnoredWords();

    emit fileChanged();
    emit formatChanged();
    emit fontSizeChanged();
    emit layoutMetricsChanged();
    emit titlePageChanged();
    emit undoStateChanged();
    emit activeBlockChanged();
    rebuildDerivedState();
    updateDirty();
    setStatus(StatusKind::Opened, QFileInfo(path).fileName());
    if (m_hasSavedViewState) {
        ++m_viewRestoreId;
        emit viewStateRestoreRequested();
    } else {
        requestFocus(0, 0);
    }
    return true;
}

bool Backend::saveToFile(const QString &path, bool isAutoSave) {
    if (path.isEmpty())
        return false;
    m_autoSaveTimer.stop();
    syncDocumentFromModel();
    const QString content = Screenplay::toFountain(m_doc);

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        setStatus(StatusKind::SaveFailed, file.errorString(), true);
        return false;
    }
    const QByteArray bytes = content.toUtf8();
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        setStatus(StatusKind::SaveFailed, file.errorString(), true);
        return false;
    }

    m_filePath = QFileInfo(path).absoluteFilePath();
    saveNotesToSidecar();
    saveEditorViewStateNow();
    if (qEnvironmentVariableIsEmpty("OMARCHY_LOOK_SCREENSHOT")) {
        QSettings settings("kongmovie", "kongmovie");
        settings.setValue("lastFilePath", m_filePath);
        settings.sync();
    }
    m_savedFountain = content;
    emit fileChanged();
    updateDirty();
    setStatus(isAutoSave ? StatusKind::AutoSaved : StatusKind::Saved, QFileInfo(path).fileName());
    return true;
}

bool Backend::exportPdfToFile(const QString &path) {
    if (path.isEmpty())
        return false;
    syncDocumentFromModel();
    QString err;
    if (!ScreenplayPrinter::exportPdf(m_doc, path, &err, fontSize(), pageNumberOptions())) {
        setStatus(StatusKind::ExportFailed, err, true);
        return false;
    }
    setStatus(StatusKind::ExportedPdf, QFileInfo(path).fileName());
    return true;
}

bool Backend::exportHwpxToFile(const QString &path) {
    if (path.isEmpty())
        return false;
    syncDocumentFromModel();
    QString err;
    if (!HwpxExporter::exportHwpx(m_doc, path, &err, fontSize(), pageNumberOptions())) {
        setStatus(StatusKind::HwpxExportFailed, err, true);
        return false;
    }
    setStatus(StatusKind::ExportedHwpx, QFileInfo(path).fileName());
    return true;
}

void Backend::openWithDialog() {
    m_picker->openScript(tr("Open Screenplay"), tr("Fountain Screenplay (*.fountain *.txt)"),
                         [this](const QString &path, const QString &error) {
                             if (!error.isEmpty()) {
                                 setStatus(StatusKind::DialogError, error, true);
                                 return;
                             }
                             if (!path.isEmpty())
                                 loadFromFile(path);
                         });
}

void Backend::saveWithDialog() {
    if (!m_filePath.isEmpty()) {
        saveToFile(m_filePath);
        return;
    }
    saveAsWithDialog();
}

void Backend::saveAsWithDialog() {
    const QString suggested = m_filePath.isEmpty()
                                ? (m_doc.titlePage.title.trimmed().isEmpty()
                                       ? QString("untitled.fountain")
                                       : m_doc.titlePage.title.trimmed() + ".fountain")
                                : QFileInfo(m_filePath).fileName();
    m_picker->saveScript(tr("Save Screenplay"), suggested, tr("Fountain Screenplay (*.fountain)"),
                         [this](const QString &path, const QString &error) {
                             if (!error.isEmpty()) {
                                 setStatus(StatusKind::DialogError, error, true);
                                 return;
                             }
                             if (!path.isEmpty()) {
                                 QString target = path;
                                 if (!target.endsWith(".fountain", Qt::CaseInsensitive))
                                     target += ".fountain";
                                 saveToFile(target);
                             }
                         });
}

void Backend::exportPdfWithDialog() {
    const QString base = m_filePath.isEmpty()
                           ? (m_doc.titlePage.title.trimmed().isEmpty() ? QString("screenplay")
                                                                        : m_doc.titlePage.title.trimmed())
                           : QFileInfo(m_filePath).completeBaseName();
    m_picker->exportPdf(tr("Export PDF"), base + ".pdf", tr("PDF Document (*.pdf)"),
                        [this](const QString &path, const QString &error) {
                            if (!error.isEmpty()) {
                                setStatus(StatusKind::DialogError, error, true);
                                return;
                            }
                            if (!path.isEmpty()) {
                                QString target = path;
                                if (!target.endsWith(".pdf", Qt::CaseInsensitive))
                                    target += ".pdf";
                                exportPdfToFile(target);
                            }
                        });
}

void Backend::exportHwpxWithDialog() {
    const QString base = m_filePath.isEmpty()
                           ? (m_doc.titlePage.title.trimmed().isEmpty() ? QString("screenplay")
                                                                        : m_doc.titlePage.title.trimmed())
                           : QFileInfo(m_filePath).completeBaseName();
    m_picker->exportHwpx(tr("Export HWPX"), base + ".hwpx", tr("HWPX Document (*.hwpx)"),
                         [this](const QString &path, const QString &error) {
                             if (!error.isEmpty()) {
                                 setStatus(StatusKind::DialogError, error, true);
                                 return;
                             }
                             if (!path.isEmpty()) {
                                 QString target = path;
                                 if (!target.endsWith(".hwpx", Qt::CaseInsensitive))
                                     target += ".hwpx";
                                 exportHwpxToFile(target);
                             }
                         });
}

void Backend::clearStatus() {
    if (m_statusKind == StatusKind::None)
        return;
    m_statusKind = StatusKind::None;
    m_statusArg.clear();
    m_statusIsError = false;
    emit statusChanged();
}

void Backend::updateBlockText(int index, const QString &text) {
    const auto &blocks = m_model.blocks();
    if (index < 0 || index >= blocks.size() || blocks[index].text == text)
        return;

    const QString prevText = blocks[index].text;
    pushUndoSnapshot(true, index);
    m_model.setBlockText(index, text);

    // Smart auto-detection: typing INT./EXT./S# inside an Action line switches
    // it to a SceneHeading seamlessly.
    if (blocks[index].type == Screenplay::BlockType::Action && Screenplay::looksLikeSceneHeading(text)) {
        m_model.setBlockType(index, Screenplay::BlockType::SceneHeading);
        emit activeBlockChanged();
    } else if (blocks[index].type == Screenplay::BlockType::Dialogue
               && prevText.trimmed().isEmpty()
               && (text.trimmed().startsWith('(') || text.trimmed().startsWith(QChar(0xFF08)))) {
        // Smart auto-detection (Final Draft style): typing '(' at the start of
        // an empty Dialogue block switches it naturally to Parenthetical.
        if (text.trimmed().startsWith(QChar(0xFF08))) {
            QString normalized = text;
            const int pos = normalized.indexOf(QChar(0xFF08));
            if (pos >= 0) {
                normalized[pos] = QChar('(');
                m_model.setBlockText(index, normalized);
            }
        }
        m_model.setBlockType(index, Screenplay::BlockType::Parenthetical);
        emit activeBlockChanged();
    }

    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    if (index == m_activeBlock)
        updateSuggestions(index);
}

void Backend::setBlockType(int index, int type) {
    const auto &blocks = m_model.blocks();
    if (index < 0 || index >= blocks.size())
        return;
    const auto target = static_cast<Screenplay::BlockType>(Screenplay::clampType(type));
    if (blocks[index].type == target)
        return;
    pushUndoSnapshot(false);
    m_model.setBlockType(index, target);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
}

void Backend::handleEnter(int index, int cursorPos, const QString &currentText) {
    const auto &blocks = m_model.blocks();
    if (index < 0 || index >= blocks.size())
        return;

    pushUndoSnapshot(false);
    m_model.setBlockText(index, currentText);

    const auto currentType = blocks[index].type;
    const bool isEmpty = currentText.trimmed().isEmpty();

    // Final Draft convention: pressing Enter on an empty Character /
    // Parenthetical / Dialogue / Transition converts it back to Action.
    if (isEmpty && currentType != Screenplay::BlockType::SceneHeading
        && currentType != Screenplay::BlockType::Action) {
        m_model.setBlockType(index, Screenplay::BlockType::Action);
        syncDocumentFromModel();
        rebuildDerivedState();
        updateDirty();
        emit activeBlockChanged();
        requestFocus(index, 0);
        return;
    }

    const int splitPos = std::clamp(cursorPos, 0, static_cast<int>(currentText.size()));
    const QString before = currentText.left(splitPos);
    const QString after = currentText.mid(splitPos);

    m_model.setBlockText(index, before);
    const auto nextType = Screenplay::nextTypeOnEnter(currentType, isEmpty);
    m_model.insertBlock(index + 1, {nextType, after});

    m_activeBlock = index + 1;
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
    requestFocus(index + 1, 0);
}

void Backend::handleTab(int index, bool reverse) {
    const auto &blocks = m_model.blocks();
    if (index < 0 || index >= blocks.size())
        return;
    const auto nextType = Screenplay::nextTypeOnTab(blocks[index].type, reverse);
    setBlockType(index, static_cast<int>(nextType));
    requestFocus(index, blocks[index].text.size());
}

void Backend::handleBackspaceAtStart(int index, const QString &currentText) {
    if (index <= 0 || index >= m_model.rowCount())
        return;
    pushUndoSnapshot(false);
    const QString prevText = m_model.blocks()[index - 1].text;
    const int mergeCursor = prevText.size();
    m_model.setBlockText(index - 1, prevText + currentText);
    m_model.removeBlock(index);
    m_activeBlock = index - 1;
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
    requestFocus(index - 1, mergeCursor);
}

void Backend::addBlockAfter(int index, int type) {
    const int insertAt = std::clamp(index + 1, 0, m_model.rowCount());
    pushUndoSnapshot(false);
    const auto bt = static_cast<Screenplay::BlockType>(Screenplay::clampType(type));
    m_model.insertBlock(insertAt, {bt, QString()});
    m_activeBlock = insertAt;
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
    requestFocus(insertAt, 0);
}

void Backend::removeBlockAt(int index) {
    if (m_model.rowCount() <= 1 || index < 0 || index >= m_model.rowCount())
        return;
    pushUndoSnapshot(false);
    m_model.removeBlock(index);
    m_activeBlock = std::clamp(index - 1, 0, m_model.rowCount() - 1);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    requestFocus(m_activeBlock, m_model.blocks()[m_activeBlock].text.size());
}

void Backend::jumpToScene(int sceneIndex) {
    if (sceneIndex < 0 || sceneIndex >= m_scenes.size())
        return;
    const int blockIndex = m_scenes[sceneIndex].toMap().value("blockIndex").toInt();
    m_activeBlock = std::clamp(blockIndex, 0, m_model.rowCount() - 1);
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
    requestFocus(m_activeBlock, m_model.blocks()[m_activeBlock].text.size());
}

void Backend::moveScene(int sceneIndex, int delta) {
    if (delta == 0 || sceneIndex < 0 || sceneIndex >= m_scenes.size())
        return;
    const int targetScene = sceneIndex + delta;
    if (targetScene < 0 || targetScene >= m_scenes.size())
        return;

    const auto &blocks = m_model.blocks();
    auto sceneRange = [&](int sIdx) -> QPair<int, int> {
        const int start = m_scenes[sIdx].toMap().value("blockIndex").toInt();
        int end = blocks.size();
        for (int i = start + 1; i < blocks.size(); ++i) {
            if (blocks[i].type == Screenplay::BlockType::SceneHeading) {
                end = i;
                break;
            }
        }
        return {start, end - start};
    };

    const auto [fromStart, fromCount] = sceneRange(sceneIndex);
    const auto [toStart, toCount] = sceneRange(targetScene);
    pushUndoSnapshot(false);
    const int dest = delta < 0 ? toStart : toStart + toCount;
    m_model.moveBlockRange(fromStart, fromCount, dest);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();

    const int newBlock = m_scenes[targetScene].toMap().value("blockIndex").toInt();
    m_activeBlock = newBlock;
    emit activeBlockChanged();
    requestFocus(newBlock, 0);
}

void Backend::setTitlePage(const QString &title, const QString &credit, const QString &author,
                           const QString &draftDate, const QString &contact) {
    Screenplay::TitlePage next{title, credit, author, draftDate, contact};
    if (m_doc.titlePage == next)
        return;
    pushUndoSnapshot(false);
    m_doc.titlePage = next;
    emit titlePageChanged();
    rebuildDerivedState();
    updateDirty();
}

void Backend::applySuggestion(int index, const QString &suggestion) {
    const auto &blocks = m_model.blocks();
    if (index < 0 || index >= blocks.size() || suggestion.isEmpty())
        return;
    pushUndoSnapshot(false);
    m_model.setBlockText(index, suggestion);
    syncDocumentFromModel();
    rebuildDerivedState();
    updateDirty();
    dismissSuggestions();
    requestFocus(index, suggestion.size());
}

void Backend::dismissSuggestions() {
    if (m_suggestions.isEmpty())
        return;
    m_suggestions.clear();
    emit suggestionsChanged();
}

void Backend::requestFocus(int blockIndex, int cursorPos) {
    m_focusRequestBlock = std::clamp(blockIndex, 0, std::max(0, m_model.rowCount() - 1));
    m_focusRequestCursor = cursorPos;
    ++m_focusRequestId;
    emit focusRequested();
}

void Backend::undo() {
    if (m_undoStack.isEmpty())
        return;
    syncDocumentFromModel();
    m_redoStack.push_back(m_doc);
    const auto prev = m_undoStack.takeLast();
    m_lastEditBlock = -1;
    m_lastEditMs = 0;
    restoreSnapshot(prev, std::clamp(m_activeBlock, 0, std::max(0, static_cast<int>(prev.blocks.size()) - 1)));
    emit undoStateChanged();
}

void Backend::redo() {
    if (m_redoStack.isEmpty())
        return;
    syncDocumentFromModel();
    m_undoStack.push_back(m_doc);
    const auto next = m_redoStack.takeLast();
    m_lastEditBlock = -1;
    m_lastEditMs = 0;
    restoreSnapshot(next, std::clamp(m_activeBlock, 0, std::max(0, static_cast<int>(next.blocks.size()) - 1)));
    emit undoStateChanged();
}

void Backend::setStatus(StatusKind kind, const QString &arg, bool isError, int count) {
    m_statusKind = kind;
    m_statusArg = arg;
    m_statusCount = count;
    m_statusIsError = isError;
    emit statusChanged();
    if (!isError)
        m_statusClearTimer.start();
    else
        m_statusClearTimer.stop();
}

void Backend::recomputeSpellingErrors() {
    int count = 0;
    if (m_spellChecker.enabled() && m_spellChecker.available()) {
        for (const auto &block : m_doc.blocks)
            count += m_spellChecker.findMisspellings(block.text, block.type).size();
    }
    if (count != m_spellingErrorCount) {
        m_spellingErrorCount = count;
        emit spellCheckChanged();
    }
}

void Backend::pushUndoSnapshot(bool coalesce, int editingBlock) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (coalesce && editingBlock >= 0 && editingBlock == m_lastEditBlock
        && (now - m_lastEditMs) < kUndoCoalesceMs && !m_undoStack.isEmpty()) {
        m_lastEditMs = now;
        return;
    }
    syncDocumentFromModel();
    m_undoStack.push_back(m_doc);
    if (m_undoStack.size() > kMaxUndoSnapshots)
        m_undoStack.removeFirst();
    m_redoStack.clear();
    m_lastEditMs = now;
    m_lastEditBlock = editingBlock;
    emit undoStateChanged();
}

void Backend::syncDocumentFromModel() {
    m_doc.blocks = m_model.blocks();
    Screenplay::SynopsisData syn;
    syn.plot = m_synopsis;
    for (const QVariant &v : m_characterProfiles) {
        const QVariantMap m = v.toMap();
        Screenplay::CharacterProfile prof{
            m.value(QStringLiteral("name")).toString(),
            m.value(QStringLiteral("role")).toString(),
            m.value(QStringLiteral("bio")).toString(),
        };
        if (!prof.isEmpty())
            syn.characters.push_back(prof);
    }
    if (syn.characters.isEmpty() && !m_characterNotes.trimmed().isEmpty())
        syn.characters.push_back({QString(), QString(), m_characterNotes});
    m_doc.synopsis = syn;
}

void Backend::rebuildDerivedState() {
    syncDocumentFromModel();
    m_paginated = ScreenplayPrinter::paginate(m_doc, fontSize(), m_fontSizeHollywood, pageNumberOptions());

    // Push per-block page numbers and page-break flags to the editor model so
    // page dividers stay live and match Print Preview / PDF export 1:1.
    const int n = m_doc.blocks.size();
    QVector<int> pageNums(n, 1);
    QVector<bool> startsPage(n, false);
    int currentPage = 1;
    int lastMarkedPage = 1;
    for (int i = 0; i < n; ++i) {
        if (m_paginated.blockToPage.contains(i)) {
            currentPage = m_paginated.blockToPage.value(i);
            if (currentPage > lastMarkedPage) {
                startsPage[i] = true;
                lastMarkedPage = currentPage;
            }
        } else if (i == n - 1 && n > 1 && m_doc.blocks[i].text.trimmed().isEmpty()
                   && m_paginated.trailingEmptyPage > lastMarkedPage) {
            currentPage = m_paginated.trailingEmptyPage;
            startsPage[i] = true;
            lastMarkedPage = currentPage;
        }
        pageNums[i] = currentPage;
    }
    m_model.updatePagination(pageNums, startsPage);

    QVariantList sceneList;
    int num = 0;
    for (int i = 0; i < m_doc.blocks.size(); ++i) {
        if (m_doc.blocks[i].type != Screenplay::BlockType::SceneHeading)
            continue;
        ++num;
        const QString raw = m_doc.blocks[i].text.trimmed();
        const QString display = raw.isEmpty()
                                  ? tr("Untitled scene")
                                  : Screenplay::formatDisplayHeading(raw, num, m_doc.format);
        QVariantMap entry;
        entry["blockIndex"] = i;
        entry["sceneNumber"] = num;
        entry["heading"] = display;
        entry["page"] = m_paginated.blockToPage.value(i, 1);
        sceneList.push_back(entry);
    }

    QSet<QString> characterNames;
    for (const auto &block : m_doc.blocks) {
        if (block.type != Screenplay::BlockType::Character)
            continue;
        const QString name = Screenplay::normalizeCharacter(block.text).toLower();
        if (!name.isEmpty())
            characterNames.insert(name);
    }
    m_spellChecker.setCharacterNames(characterNames);
    recomputeSpellingErrors();
    if (!m_findQuery.isEmpty())
        recomputeFindMatches(true);

    m_scenes = sceneList;
    emit scenesChanged();
    emit statsChanged();
    emit previewChanged();
}

void Backend::updateDirty() {
    syncDocumentFromModel();
    const bool nowDirty = (Screenplay::toFountain(m_doc) != m_savedFountain);
    if (nowDirty != m_dirty) {
        m_dirty = nowDirty;
        emit dirtyChanged();
    }
    if (m_dirty)
        scheduleAutoSaveIfNeeded();
    else
        m_autoSaveTimer.stop();
}

void Backend::updateSuggestions(int index) {
    const auto &blocks = m_model.blocks();
    QStringList next;
    if (index >= 0 && index < blocks.size()) {
        const auto &b = blocks[index];
        if (b.type == Screenplay::BlockType::Character) {
            next = Screenplay::suggestCharacters(blocks, b.text, index);
        } else if (b.type == Screenplay::BlockType::SceneHeading) {
            const int sceneNum = m_model.nextSceneNumberBefore(index);
            next = Screenplay::suggestLocations(blocks, b.text, m_doc.format, sceneNum, index);
        } else if (b.type == Screenplay::BlockType::Transition) {
            next = Screenplay::suggestTransitions(blocks, b.text, m_doc.format, index);
        }
    }
    if (next == m_suggestions)
        return;
    m_suggestions = next;
    emit suggestionsChanged();
}

void Backend::restoreSnapshot(const Screenplay::Document &snapshot, int focusBlock) {
    const bool fmtChanged = (m_doc.format != snapshot.format);
    const bool tpChanged = !(m_doc.titlePage == snapshot.titlePage);
    m_doc = snapshot;
    m_model.resetBlocks(m_doc.blocks);
    m_activeBlock = std::clamp(focusBlock, 0, std::max(0, m_model.rowCount() - 1));
    if (fmtChanged) {
        emit formatChanged();
        emit fontSizeChanged();
        emit layoutMetricsChanged();
    }
    if (tpChanged)
        emit titlePageChanged();
    rebuildDerivedState();
    updateDirty();
    emit activeBlockChanged();
    updateSuggestions(m_activeBlock);
    requestFocus(m_activeBlock, m_model.blocks()[m_activeBlock].text.size());
}
