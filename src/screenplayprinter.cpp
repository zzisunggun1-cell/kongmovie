#include "screenplayprinter.h"
#include "backend.h"

#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QMarginsF>
#include <QPaintDevice>
#include <QPageLayout>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>

namespace ScreenplayPrinter {

namespace {

struct Metrics {
    QSizeF pagePt;
    double left;
    double right;
    double top;
    double bottom;
    double bodyWidth() const { return pagePt.width() - left - right; }
    double bodyHeight() const { return pagePt.height() - top - bottom; }
};

Metrics metricsFor(Screenplay::FormatStyle format) {
    if (format == Screenplay::FormatStyle::Korean) {
        // A4 in points (210 × 297 mm)
        return {{595.28, 841.89}, 64.0, 64.0, 68.0, 64.0};
    }
    // US Letter in points (8.5 × 11 in)
    return {{612.0, 792.0}, 108.0, 72.0, 72.0, 68.0};
}

QFont resolveFont(Screenplay::FormatStyle format, double pointSize, bool bold = false, bool italic = false) {
    QFont font;
    if (format == Screenplay::FormatStyle::Korean) {
        for (const QString &family : {QString("Noto Sans CJK KR"), QString("NanumGothic"),
                                      QString("Malgun Gothic"), QString("Sans Serif")}) {
            if (QFontDatabase::hasFamily(family)) {
                font.setFamily(family);
                break;
            }
        }
        font.setPointSizeF(pointSize);
    } else {
        QString chosen;
        for (const QString &family : {QString("Courier Prime"), QString("Liberation Mono"),
                                      QString("Adwaita Mono"), QString("JetBrainsMono Nerd Font")}) {
            if (QFontDatabase::hasFamily(family)) {
                chosen = family;
                break;
            }
        }
        font.setFamily(chosen.isEmpty() ? QString("Monospace") : chosen);
        font.setStyleHint(QFont::TypeWriter);
        font.setFixedPitch(true);
        font.setPointSizeF(pointSize);
    }
    font.setBold(bold);
    font.setItalic(italic);
    // Use point size directly so QPainter scaling produces identical line breaks
    // in both ScreenplayPagePreview (screen DPI) and QPdfWriter (PDF DPI).
    font.setStyleStrategy(QFont::PreferMatch);
    return font;
}

// Reference 72-DPI paint device so paginate() measures glyphs in true PDF
// points (1 unit == 1/72 in), independent of the host screen's logical DPI.
const QImage &ref72DpiDevice() {
    static const QImage img = [] {
        QImage i(1, 1, QImage::Format_ARGB32);
        const int dpm = qRound(72.0 / 0.0254);
        i.setDotsPerMeterX(dpm);
        i.setDotsPerMeterY(dpm);
        return i;
    }();
    return img;
}

QFont fontForDevice(const QFont &basePtFont, QPaintDevice *device) {
    // Convert a true PDF-point size (72 DPI) into the target painter device's
    // logical DPI so on-screen Print Preview matches PDF export 1:1.
    const double deviceDpi = (device && device->logicalDpiY() > 1.0) ? device->logicalDpiY() : 72.0;
    if (std::abs(deviceDpi - 72.0) < 0.5)
        return basePtFont;
    QFont adjusted = basePtFont;
    adjusted.setPointSizeF(basePtFont.pointSizeF() * (72.0 / deviceDpi));
    return adjusted;
}

double measureWrappedHeight(const QString &text, const QFont &font, double maxWidth, double lineHeightFactor,
                            Qt::Alignment align = Qt::AlignLeft) {
    if (text.isEmpty() || maxWidth <= 1.0)
        return font.pointSizeF() * lineHeightFactor;

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(align);

    const QImage &ref = ref72DpiDevice();
    const QFontMetricsF fm(font, const_cast<QImage *>(&ref));
    const double lineHeight = std::max(fm.height(), font.pointSizeF() * lineHeightFactor);
    double total = 0.0;
    const QStringList paragraphs = text.split('\n');
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            total += lineHeight;
            continue;
        }
        QTextLayout layout(para, font, const_cast<QImage *>(&ref));
        layout.setTextOption(option);
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(maxWidth);
            total += lineHeight;
        }
        layout.endLayout();
    }
    return total;
}

void drawWrappedText(QPainter *painter, const QString &text, const QFont &font, const QRectF &rect,
                     double lineHeightFactor, const QColor &color, Qt::Alignment align = Qt::AlignLeft) {
    painter->save();
    const QFont drawFont = fontForDevice(font, painter->device());
    painter->setFont(drawFont);
    painter->setPen(color);

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(align);

    const QFontMetricsF fm(drawFont, painter->device());
    const double lineHeight = std::max(fm.height(), font.pointSizeF() * lineHeightFactor);
    double y = rect.top();
    const QStringList paragraphs = text.split('\n');
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            y += lineHeight;
            continue;
        }
        QTextLayout layout(para, drawFont, painter->device());
        layout.setTextOption(option);
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(rect.width());
            line.setPosition(QPointF(rect.left(), y));
            y += lineHeight;
        }
        layout.endLayout();
        layout.draw(painter, QPointF(0, 0));
    }
    painter->restore();
}

struct MeasuredBlock {
    PlacedItem item;
    double spaceBefore = 0.0;
    bool keepWithNext = false;
};

int countWords(const QString &text) {
    static const QRegularExpression wordRe(R"(\S+)");
    int count = 0;
    for (auto it = wordRe.globalMatch(text); it.hasNext(); it.next())
        ++count;
    return count;
}

} // namespace

PaginatedScript paginate(const Screenplay::Document &doc, double baseFontPt) {
    PaginatedScript out;
    out.format = doc.format;
    out.baseFontPt = std::clamp(baseFontPt, 7.0, 18.0);
    const double bodyPt = out.baseFontPt;
    const double headingPt = bodyPt + 0.5;
    const double parenPt = std::max(6.5, bodyPt - 0.5);
    const Metrics m = metricsFor(doc.format);
    out.pageSizePt = m.pagePt;
    out.titlePage = doc.titlePage;

    if (!doc.titlePage.isEmpty()) {
        PageLayout title;
        title.pageNumber = 0;
        title.isTitlePage = true;
        out.pages.push_back(title);
    }

    QVector<MeasuredBlock> items;
    int sceneNumber = 0;
    QSet<QString> uniqueCharacters;
    int dialogueCount = 0;
    int wordCount = 0;

    const auto &blocks = doc.blocks;
    for (int i = 0; i < blocks.size(); ++i) {
        const auto &b = blocks[i];
        const QString trimmed = b.text.trimmed();
        wordCount += countWords(trimmed);

        if (b.type == Screenplay::BlockType::SceneHeading)
            ++sceneNumber;
        if (b.type == Screenplay::BlockType::Character && !trimmed.isEmpty())
            uniqueCharacters.insert(Screenplay::normalizeCharacter(trimmed).toLower());
        if (b.type == Screenplay::BlockType::Dialogue && !trimmed.isEmpty())
            ++dialogueCount;

        if (trimmed.isEmpty() && blocks.size() > 1)
            continue;

        MeasuredBlock mb;
        mb.item.blockIndex = i;
        mb.item.type = b.type;

        if (doc.format == Screenplay::FormatStyle::Korean) {
            // Classic Korean screenplay layout: Character name in left column
            // beside its dialogue (and optional inline parenthetical).
            if (b.type == Screenplay::BlockType::Character) {
                QString charName = trimmed;
                QString body;
                int j = i + 1;
                while (j < blocks.size()) {
                    const auto nextType = blocks[j].type;
                    if (nextType == Screenplay::BlockType::Parenthetical) {
                        const QString p = blocks[j].text.trimmed();
                        if (!p.isEmpty()) {
                            wordCount += countWords(p);
                            const QString paren = p.startsWith('(') ? p : "(" + p + ")";
                            body += body.isEmpty() ? paren : "\n" + paren;
                        }
                        mb.item.extraBlockIndices.push_back(j);
                        ++j;
                    } else if (nextType == Screenplay::BlockType::Dialogue) {
                        const QString d = blocks[j].text.trimmed();
                        if (!d.isEmpty()) {
                            wordCount += countWords(d);
                            ++dialogueCount;
                            body += body.isEmpty() ? d : " " + d;
                        }
                        mb.item.extraBlockIndices.push_back(j);
                        ++j;
                        break;
                    } else {
                        break;
                    }
                }
                if (j > i + 1) {
                    mb.item.characterLabel = charName;
                    mb.item.text = body;
                    mb.item.pairedWithDialogue = true;
                    const double colWidth = m.bodyWidth() - 104.0;
                    mb.item.height = std::max(
                        measureWrappedHeight(charName, resolveFont(doc.format, bodyPt, true), 92.0, 1.5),
                        measureWrappedHeight(body, resolveFont(doc.format, bodyPt, false), colWidth, 1.5));
                    mb.spaceBefore = items.isEmpty() ? 0.0 : 8.0;
                    items.push_back(mb);
                    i = j - 1;
                    continue;
                }
            }

            switch (b.type) {
            case Screenplay::BlockType::SceneHeading:
                mb.item.sceneNumber = sceneNumber;
                mb.item.text = Screenplay::formatDisplayHeading(trimmed, sceneNumber, doc.format);
                mb.item.height = measureWrappedHeight(mb.item.text, resolveFont(doc.format, headingPt, true),
                                                      m.bodyWidth(), 1.45)
                               + 6.0;
                mb.spaceBefore = items.isEmpty() ? 0.0 : 20.0;
                mb.keepWithNext = true;
                break;
            case Screenplay::BlockType::Action:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt), m.bodyWidth(), 1.55);
                mb.spaceBefore = items.isEmpty() ? 0.0 : 10.0;
                break;
            case Screenplay::BlockType::Character:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt, true), m.bodyWidth(), 1.4);
                mb.spaceBefore = items.isEmpty() ? 0.0 : 10.0;
                mb.keepWithNext = true;
                break;
            case Screenplay::BlockType::Parenthetical:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, parenPt, false, true),
                                                      m.bodyWidth() - 104.0, 1.45);
                mb.spaceBefore = 4.0;
                mb.keepWithNext = true;
                break;
            case Screenplay::BlockType::Dialogue:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt),
                                                      m.bodyWidth() - 104.0, 1.5);
                mb.spaceBefore = 4.0;
                break;
            case Screenplay::BlockType::Transition:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt, true),
                                                      m.bodyWidth(), 1.45, Qt::AlignRight);
                mb.spaceBefore = 16.0;
                break;
            }
        } else {
            // Hollywood Final Draft layout (Courier-style monospace, US Letter).
            const double prevWasDialogue = !items.isEmpty()
                                         && (items.last().item.type == Screenplay::BlockType::Character
                                             || items.last().item.type == Screenplay::BlockType::Parenthetical
                                             || items.last().item.type == Screenplay::BlockType::Dialogue);
            switch (b.type) {
            case Screenplay::BlockType::SceneHeading:
                mb.item.sceneNumber = sceneNumber;
                mb.item.text = Screenplay::formatDisplayHeading(trimmed, sceneNumber, doc.format);
                mb.item.height = measureWrappedHeight(mb.item.text, resolveFont(doc.format, bodyPt, true),
                                                      m.bodyWidth(), 1.25);
                mb.spaceBefore = items.isEmpty() ? 0.0 : 22.0;
                mb.keepWithNext = true;
                break;
            case Screenplay::BlockType::Action:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt), m.bodyWidth(), 1.25);
                mb.spaceBefore = items.isEmpty() ? 0.0 : 12.0;
                break;
            case Screenplay::BlockType::Character:
                mb.item.text = trimmed.toUpper();
                mb.item.height = measureWrappedHeight(mb.item.text, resolveFont(doc.format, bodyPt, true),
                                                      m.bodyWidth() - 150.0, 1.2);
                mb.spaceBefore = items.isEmpty() ? 0.0 : 14.0;
                mb.keepWithNext = true;
                break;
            case Screenplay::BlockType::Parenthetical: {
                QString p = trimmed;
                if (!p.startsWith('('))
                    p = "(" + p;
                if (!p.endsWith(')'))
                    p += ")";
                mb.item.text = p;
                mb.item.height = measureWrappedHeight(p, resolveFont(doc.format, parenPt), 190.0, 1.2);
                mb.spaceBefore = prevWasDialogue ? 0.0 : 12.0;
                mb.keepWithNext = true;
                break;
            }
            case Screenplay::BlockType::Dialogue:
                mb.item.text = trimmed;
                mb.item.height = measureWrappedHeight(trimmed, resolveFont(doc.format, bodyPt), 252.0, 1.25);
                mb.spaceBefore = prevWasDialogue ? 0.0 : 12.0;
                break;
            case Screenplay::BlockType::Transition:
                mb.item.text = trimmed.toUpper();
                mb.item.height = measureWrappedHeight(mb.item.text, resolveFont(doc.format, bodyPt),
                                                      m.bodyWidth(), 1.25, Qt::AlignRight);
                mb.spaceBefore = 16.0;
                break;
            }
        }
        items.push_back(mb);
    }

    // Flow items into pages with simple keepWithNext (widow/orphan) protection.
    PageLayout currentPage;
    currentPage.pageNumber = 1;
    double y = 0.0;
    const double maxY = m.bodyHeight();

    for (int i = 0; i < items.size(); ++i) {
        const MeasuredBlock &mb = items[i];
        double gap = (y == 0.0) ? 0.0 : mb.spaceBefore;
        double required = gap + mb.item.height;
        if (mb.keepWithNext && i + 1 < items.size()) {
            const MeasuredBlock &next = items[i + 1];
            required += next.spaceBefore + std::min(next.item.height, 42.0);
        }
        if (y > 0.0 && y + required > maxY) {
            out.pages.push_back(currentPage);
            currentPage = PageLayout{};
            currentPage.pageNumber = out.pages.isEmpty() ? 1 : (out.pages.last().pageNumber + 1);
            y = 0.0;
            gap = 0.0;
        }
        PlacedItem placed = mb.item;
        placed.y = m.top + y + gap;
        currentPage.items.push_back(placed);
        out.blockToPage[placed.blockIndex] = currentPage.pageNumber;
        for (int extraIdx : placed.extraBlockIndices)
            out.blockToPage[extraIdx] = currentPage.pageNumber;
        y += gap + placed.height;
    }

    if (!currentPage.items.isEmpty() || out.pages.isEmpty())
        out.pages.push_back(currentPage);

    int contentPages = 0;
    for (const auto &p : out.pages)
        if (!p.isTitlePage)
            ++contentPages;
    contentPages = std::max(1, contentPages);

    out.stats.pageCount = contentPages;
    out.stats.sceneCount = sceneNumber;
    out.stats.dialogueCount = dialogueCount;
    out.stats.characterCount = uniqueCharacters.size();
    out.stats.wordCount = wordCount;
    // Standard rule of thumb: ~1 screenplay page ≈ 1 minute of screen time.
    out.stats.estimatedMinutes = std::max(1, contentPages);
    return out;
}

void paintPage(QPainter *painter, const PaginatedScript &script, int pageIndex,
               const QRectF &targetRect, bool drawPaperShadow) {
    if (pageIndex < 0 || pageIndex >= script.pages.size())
        return;

    const PageLayout &page = script.pages[pageIndex];
    const Metrics m = metricsFor(script.format);
    const double scaleX = targetRect.width() / m.pagePt.width();
    const double scaleY = targetRect.height() / m.pagePt.height();
    const double scale = std::min(scaleX, scaleY);
    const double drawnW = m.pagePt.width() * scale;
    const double drawnH = m.pagePt.height() * scale;
    const double offsetX = targetRect.left() + (targetRect.width() - drawnW) * 0.5;
    const double offsetY = targetRect.top() + (targetRect.height() - drawnH) * 0.5;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);

    if (drawPaperShadow) {
        painter->fillRect(QRectF(offsetX + 3, offsetY + 4, drawnW, drawnH), QColor(0, 0, 0, 48));
    }
    painter->fillRect(QRectF(offsetX, offsetY, drawnW, drawnH), QColor("#FFFFFF"));

    painter->translate(offsetX, offsetY);
    painter->scale(scale, scale);

    const QColor ink("#1A1A1A");
    const QColor muted("#555555");
    const QColor rule("#D6D6D6");

    const double bodyPt = script.baseFontPt;
    const double headingPt = bodyPt + 0.5;
    const double parenPt = std::max(6.5, bodyPt - 0.5);

    if (page.isTitlePage) {
        const auto &tp = script.titlePage;
        const double w = m.bodyWidth();
        const double centerY = m.pagePt.height() * 0.36;

        QFont titleFont = resolveFont(script.format, script.format == Screenplay::FormatStyle::Korean ? bodyPt * 2.2 : bodyPt * 1.8, true);
        drawWrappedText(painter, tp.title.isEmpty() ? QStringLiteral("UNTITLED") : tp.title, titleFont,
                        QRectF(m.left, centerY, w, 120.0), 1.35, ink, Qt::AlignHCenter);

        double metaY = centerY + 64.0;
        if (!tp.credit.isEmpty()) {
            drawWrappedText(painter, tp.credit, resolveFont(script.format, bodyPt + 1.0),
                            QRectF(m.left, metaY, w, 40.0), 1.3, muted, Qt::AlignHCenter);
            metaY += 28.0;
        }
        if (!tp.author.isEmpty()) {
            drawWrappedText(painter, tp.author, resolveFont(script.format, bodyPt + 2.0, true),
                            QRectF(m.left, metaY, w, 60.0), 1.35, ink, Qt::AlignHCenter);
        }

        double bottomY = m.pagePt.height() - m.bottom - 72.0;
        if (!tp.draftDate.isEmpty()) {
            drawWrappedText(painter, tp.draftDate, resolveFont(script.format, bodyPt),
                            QRectF(m.left, bottomY, w, 40.0), 1.3, muted, Qt::AlignLeft);
        }
        if (!tp.contact.isEmpty()) {
            drawWrappedText(painter, tp.contact, resolveFont(script.format, parenPt),
                            QRectF(m.left, bottomY - 12.0, w, 72.0), 1.3, muted, Qt::AlignRight);
        }

        painter->restore();
        return;
    }

    // Standard screenplay page number at top-right (pages 2+).
    if (page.pageNumber >= 2) {
        QFont numFont = resolveFont(script.format, bodyPt);
        drawWrappedText(painter, QString("%1.").arg(page.pageNumber), numFont,
                        QRectF(m.left, 34.0, m.bodyWidth(), 20.0), 1.0, muted, Qt::AlignRight);
    }

    for (const PlacedItem &item : page.items) {
        if (script.format == Screenplay::FormatStyle::Korean) {
            if (item.pairedWithDialogue) {
                drawWrappedText(painter, item.characterLabel, resolveFont(script.format, bodyPt, true),
                                QRectF(m.left, item.y, 92.0, item.height + 8.0), 1.5, ink, Qt::AlignLeft);
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left + 104.0, item.y, m.bodyWidth() - 104.0, item.height + 8.0),
                                1.5, ink, Qt::AlignLeft);
                continue;
            }
            switch (item.type) {
            case Screenplay::BlockType::SceneHeading:
                drawWrappedText(painter, item.text, resolveFont(script.format, headingPt, true),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.45, ink);
                painter->setPen(QPen(rule, 0.75));
                painter->drawLine(QPointF(m.left, item.y + item.height - 2.0),
                                  QPointF(m.left + m.bodyWidth(), item.y + item.height - 2.0));
                break;
            case Screenplay::BlockType::Action:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.55, ink);
                break;
            case Screenplay::BlockType::Character:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt, true),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.4, ink);
                break;
            case Screenplay::BlockType::Parenthetical:
                drawWrappedText(painter, item.text, resolveFont(script.format, parenPt, false, true),
                                QRectF(m.left + 104.0, item.y, m.bodyWidth() - 104.0, item.height + 4.0),
                                1.45, muted);
                break;
            case Screenplay::BlockType::Dialogue:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left + 104.0, item.y, m.bodyWidth() - 104.0, item.height + 4.0),
                                1.5, ink);
                break;
            case Screenplay::BlockType::Transition:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt, true),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.45, ink, Qt::AlignRight);
                break;
            }
        } else {
            switch (item.type) {
            case Screenplay::BlockType::SceneHeading:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt, true),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.25, ink);
                break;
            case Screenplay::BlockType::Action:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left, item.y, m.bodyWidth(), item.height + 4.0), 1.25, ink);
                break;
            case Screenplay::BlockType::Character:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt, true),
                                QRectF(m.left + 150.0, item.y, m.bodyWidth() - 150.0, item.height + 4.0), 1.2, ink);
                break;
            case Screenplay::BlockType::Parenthetical:
                drawWrappedText(painter, item.text, resolveFont(script.format, parenPt),
                                QRectF(m.left + 112.0, item.y, 190.0, item.height + 4.0), 1.2, muted);
                break;
            case Screenplay::BlockType::Dialogue:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left + 72.0, item.y, 252.0, item.height + 4.0), 1.25, ink);
                break;
            case Screenplay::BlockType::Transition:
                drawWrappedText(painter, item.text, resolveFont(script.format, bodyPt),
                                QRectF(m.left, item.y, m.bodyWidth() - 4.0, item.height + 4.0), 1.25, ink,
                                Qt::AlignRight);
                break;
            }
        }
    }

    painter->restore();
}

bool exportPdf(const Screenplay::Document &doc, const QString &path, QString *errorOut,
               double baseFontPt) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }

    const PaginatedScript script = paginate(doc, baseFontPt);
    QPdfWriter writer(&file);
    writer.setCreator("KongMovie");
    writer.setTitle(doc.titlePage.title.isEmpty() ? QStringLiteral("Screenplay") : doc.titlePage.title);
    writer.setPageSize(doc.format == Screenplay::FormatStyle::Korean
                           ? QPageSize(QPageSize::A4)
                           : QPageSize(QPageSize::Letter));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    writer.setResolution(72); // 1 pixel == 1 point, matching paginate() exactly.

    QPainter painter(&writer);
    if (!painter.isActive()) {
        file.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("PDF painter failed to start.");
        return false;
    }

    const QRectF pageRect(0, 0, script.pageSizePt.width(), script.pageSizePt.height());
    for (int i = 0; i < script.pages.size(); ++i) {
        if (i > 0)
            writer.newPage();
        paintPage(&painter, script, i, pageRect, false);
    }
    painter.end();

    if (!file.commit()) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    return true;
}

} // namespace ScreenplayPrinter

ScreenplayPagePreview::ScreenplayPagePreview(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void ScreenplayPagePreview::setDocumentBackend(QObject *backend) {
    if (m_backend == backend)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;
    if (auto *b = qobject_cast<Backend *>(m_backend)) {
        connect(b, &Backend::previewChanged, this, [this] { update(); });
    }
    emit documentBackendChanged();
    update();
}

void ScreenplayPagePreview::setPageIndex(int index) {
    if (m_pageIndex == index)
        return;
    m_pageIndex = index;
    emit pageIndexChanged();
    update();
}

void ScreenplayPagePreview::paint(QPainter *painter) {
    auto *b = qobject_cast<Backend *>(m_backend);
    if (!b)
        return;
    const auto &paginated = b->paginated();
    if (m_pageIndex < 0 || m_pageIndex >= paginated.pages.size())
        return;
    ScreenplayPrinter::paintPage(painter, paginated, m_pageIndex, boundingRect().adjusted(8, 8, -8, -8), true);
}
