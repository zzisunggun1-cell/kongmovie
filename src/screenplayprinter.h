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
    QString characterLabel; // Used in Korean side-by-side dialogue rows.
    int sceneNumber = 0;
    double y = 0.0;
    double height = 0.0;
    bool pairedWithDialogue = false; // Character/parenthetical painted beside dialogue in Korean format.
    QVector<int> extraBlockIndices;  // Paired blocks so blockToPage stays accurate on multi-page Korean scripts.
    bool isTitlePage = false;
};

struct PageLayout {
    int pageNumber = 1; // 0 = title page
    bool isTitlePage = false;
    QVector<PlacedItem> items;
};

struct PaginatedScript {
    Screenplay::FormatStyle format = Screenplay::FormatStyle::Hollywood;
    QSizeF pageSizePt{612.0, 792.0}; // Letter or A4 in points (1/72 inch)
    double baseFontPt = 10.0;
    Screenplay::TitlePage titlePage;
    QVector<PageLayout> pages;
    QHash<int, int> blockToPage; // Maps block index -> content page number (1-based)
    Screenplay::ScriptStats stats;
};

// Shared layout engine: computes exact page breaks and positions used by both
// the on-screen Print Preview item and PDF export.
PaginatedScript paginate(const Screenplay::Document &doc, double baseFontPt = 10.0);

// Shared vector painter: draws one page onto `painter` within target rectangle
// (in points, scaled uniformly to fit target).
void paintPage(QPainter *painter, const PaginatedScript &script, int pageIndex,
               const QRectF &targetRect, bool drawPaperShadow = false);

// Exports the script to a PDF file atomically using QSaveFile + QPdfWriter.
bool exportPdf(const Screenplay::Document &doc, const QString &path, QString *errorOut = nullptr,
               double baseFontPt = 10.0);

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
