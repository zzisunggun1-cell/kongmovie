#pragma once

#include "screenplay.h"

#include <QColor>
#include <QHash>
#include <QPageSize>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QSizeF>
#include <QString>
#include <QVector>

class Backend;

namespace ScreenplayPrinter {

struct PlacedItem {
    int blockIndex = -1;
    Screenplay::BlockType type = Screenplay::BlockType::Action;
    QString text;
    QString characterLabel;      // Used in Korean side-by-side dialogue rows.
    QString pairedParenthetical; // Leading parenthetical(s) styled italic inline before Korean dialogue.
    int sceneNumber = 0;
    double y = 0.0;
    double height = 0.0;
    bool pairedWithDialogue = false; // Character/parenthetical painted beside dialogue in Korean format.
    QVector<int> extraBlockIndices;  // Paired blocks so blockToPage stays accurate on multi-page Korean scripts.
    bool isTitlePage = false;
};

enum class SynopsisItemKind {
    MainTitle,
    SectionHeading,
    Paragraph,
    CharacterEntry,
};

struct SynopsisItem {
    SynopsisItemKind kind = SynopsisItemKind::Paragraph;
    QString text;
    QString characterName;
    QString characterRole;
    double y = 0.0;
    double height = 0.0;
};

struct PageLayout {
    int pageNumber = 1; // 0 = title page or synopsis page (front matter)
    bool isTitlePage = false;
    bool isSynopsisPage = false;
    QVector<PlacedItem> items;
    QVector<SynopsisItem> synopsisItems;
};

enum class PageNumberPosition {
    Top = 0,    // Top-right ("1.", "2.")
    Bottom = 1, // Bottom-center ("-1-", "-2-")
};

struct PageNumberOptions {
    PageNumberPosition position = PageNumberPosition::Bottom;
    bool startFromFirstPage = true;
};

struct PaginatedScript {
    Screenplay::FormatStyle format = Screenplay::FormatStyle::Hollywood;
    QSizeF pageSizePt{595.28, 841.89}; // A4 in points (1/72 inch)
    double baseFontPt = 10.0;
    PageNumberOptions pageNumberOptions;
    Screenplay::TitlePage titlePage;
    QVector<PageLayout> pages;
    QHash<int, int> blockToPage; // Maps block index -> content page number (1-based)
    int trailingEmptyPage = 1;   // Page number an empty trailing block would start on
    Screenplay::ScriptStats stats;
};

struct BlockBox {
    double leftPt = 0.0;      // Offset from body left margin (m.left) in points
    double widthPt = 0.0;     // Exact wrapping width in points
    double fontPt = 12.0;     // Exact font size in points
    double lineHeight = 1.25; // Line height factor
    double spaceBeforePt = 0.0;
    bool bold = false;
    bool italic = false;
    bool uppercase = false;
    Qt::Alignment align = Qt::AlignLeft;
};

struct PageMetrics {
    QSizeF pagePt{612.0, 792.0};
    double leftPt = 108.0;
    double rightPt = 72.0;
    double topPt = 72.0;
    double bottomPt = 68.0;
    double bodyWidthPt() const { return pagePt.width() - leftPt - rightPt; }
    double bodyHeightPt() const { return pagePt.height() - topPt - bottomPt; }
};

// Default body font size (points) for each screenplay format.
double defaultFontPtFor(Screenplay::FormatStyle format);

// Shared page geometry, font resolution, and per-block wrapping boxes used by
// the editor, the on-screen Print Preview, and PDF export.
PageMetrics pageMetricsFor(Screenplay::FormatStyle format);
BlockBox blockBoxFor(Screenplay::FormatStyle format, Screenplay::BlockType type, double baseFontPt);
QString resolveFontFamily(Screenplay::FormatStyle format);
QFont resolveFont(Screenplay::FormatStyle format, double pointSize, bool bold = false, bool italic = false);
QStringList wrappedLines(const QString &text, const QFont &font, double maxWidth,
                         Qt::Alignment align = Qt::AlignLeft);

// Shared layout engine: computes exact page breaks and positions used by both
// the on-screen Print Preview item and PDF export.
PaginatedScript paginate(const Screenplay::Document &doc, double baseFontPt = 0.0,
                         double hollywoodRefFontPt = 0.0,
                         PageNumberOptions pageNumOpts = {});

// Shared vector painter: draws one page onto `painter` within target rectangle
// (in points, scaled uniformly to fit target).
void paintPage(QPainter *painter, const PaginatedScript &script, int pageIndex,
               const QRectF &targetRect, bool drawPaperShadow = false);

// Exports the script to a PDF file atomically using QSaveFile + QPdfWriter.
bool exportPdf(const Screenplay::Document &doc, const QString &path, QString *errorOut = nullptr,
               double baseFontPt = 0.0, PageNumberOptions pageNumOpts = {});

} // namespace ScreenplayPrinter

// QML item that paints a single page of the live screenplay using the exact
// same layout/paint routines as PDF export.
class ScreenplayPagePreview : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *documentBackend READ documentBackend WRITE setDocumentBackend NOTIFY documentBackendChanged)
    Q_PROPERTY(int pageIndex READ pageIndex WRITE setPageIndex NOTIFY pageIndexChanged)

public:
    explicit ScreenplayPagePreview(QQuickItem *parent = nullptr);

    QObject *documentBackend() const { return m_backend; }
    void setDocumentBackend(QObject *backend);

    int pageIndex() const { return m_pageIndex; }
    void setPageIndex(int index);

    void paint(QPainter *painter) override;

signals:
    void documentBackendChanged();
    void pageIndexChanged();

private:
    QObject *m_backend = nullptr;
    int m_pageIndex = 0;
};
