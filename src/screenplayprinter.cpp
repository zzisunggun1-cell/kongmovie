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
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>

namespace ScreenplayPrinter {

namespace {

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

    const QImage &ref = ref72DpiDevice();
    const QFontMetricsF fm(font, const_cast<QImage *>(&ref));
    const double lineHeight = std::max(fm.height(), font.pointSizeF() * lineHeightFactor);
    return lineHeight * std::max(1, static_cast<int>(wrappedLines(text, font, maxWidth, align).size()));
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

double firstLineAscent(const QString &text, const QFont &font, QPaintDevice *device, double maxWidth) {
    const QString firstPara = text.section('\n', 0, 0);
    if (firstPara.isEmpty())
        return QFontMetricsF(font, device).ascent();
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout layout(firstPara, font, device);
    layout.setTextOption(option);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    double asc = QFontMetricsF(font, device).ascent();
    if (line.isValid()) {
        line.setLineWidth(std::max(1.0, maxWidth));
        asc = line.ascent();
    }
    layout.endLayout();
    return asc;
}

QString normalizeParen(const QString &raw) {
    QString p = raw.trimmed();
    if (p.isEmpty())
        return p;
    if (!p.startsWith('('))
        p.prepend('(');
    if (!p.endsWith(')'))
        p.append(')');
    return p;
}

double measurePairedKoreanHeight(const QString &parenText, const QString &dlgText,
                                 const QFont &parenFont, const QFont &dlgFont,
                                 double maxWidth, double lineHeightFactor,
                                 Qt::Alignment align = Qt::AlignLeft) {
    if (parenText.isEmpty())
        return measureWrappedHeight(dlgText, dlgFont, maxWidth, lineHeightFactor, align);
    if (dlgText.isEmpty())
        return measureWrappedHeight(parenText, parenFont, maxWidth, lineHeightFactor, align);

    const QImage &ref = ref72DpiDevice();
    const QFontMetricsF fm(dlgFont, const_cast<QImage *>(&ref));
    const double lineHeight = std::max(fm.height(), dlgFont.pointSizeF() * lineHeightFactor);

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(align);

    QTextCharFormat parenFmt;
    parenFmt.setFont(parenFont);

    const QString combined = parenText + QStringLiteral(" ") + dlgText;
    const int parenLen = parenText.size();
    int offset = 0;
    int lineCount = 0;
    const QStringList paragraphs = combined.split('\n');
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            ++lineCount;
            offset += 1;
            continue;
        }
        QTextLayout layout(para, dlgFont, const_cast<QImage *>(&ref));
        layout.setTextOption(option);
        if (offset < parenLen) {
            const int len = std::min(static_cast<int>(para.size()), parenLen - offset);
            QTextLayout::FormatRange range;
            range.start = 0;
            range.length = len;
            range.format = parenFmt;
            layout.setFormats({range});
        }
        layout.beginLayout();
        while (true) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(maxWidth);
            ++lineCount;
        }
        layout.endLayout();
        offset += para.size() + 1;
    }
    return lineHeight * std::max(1, lineCount);
}

void drawPairedKoreanText(QPainter *painter, const QString &parenText, const QString &dlgText,
                          const QFont &parenFont, const QFont &dlgFont, const QRectF &rect,
                          double lineHeightFactor, const QColor &parenColor, const QColor &dlgColor,
                          Qt::Alignment align = Qt::AlignLeft) {
    if (parenText.isEmpty()) {
        drawWrappedText(painter, dlgText, dlgFont, rect, lineHeightFactor, dlgColor, align);
        return;
    }
    if (dlgText.isEmpty()) {
        drawWrappedText(painter, parenText, parenFont, rect, lineHeightFactor, parenColor, align);
        return;
    }

    painter->save();
    const QFont drawParenFont = fontForDevice(parenFont, painter->device());
    const QFont drawDlgFont = fontForDevice(dlgFont, painter->device());
    painter->setFont(drawDlgFont);
    painter->setPen(dlgColor);

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(align);

    QTextCharFormat parenFmt;
    parenFmt.setFont(drawParenFont);
    parenFmt.setForeground(parenColor);

    const QFontMetricsF fm(drawDlgFont, painter->device());
    const double lineHeight = std::max(fm.height(), dlgFont.pointSizeF() * lineHeightFactor);
    double y = rect.top();
    const QString combined = parenText + QStringLiteral(" ") + dlgText;
    const int parenLen = parenText.size();
    int offset = 0;
    const QStringList paragraphs = combined.split('\n');
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            y += lineHeight;
            offset += 1;
            continue;
        }
        QTextLayout layout(para, drawDlgFont, painter->device());
        layout.setTextOption(option);
        if (offset < parenLen) {
            const int len = std::min(static_cast<int>(para.size()), parenLen - offset);
            QTextLayout::FormatRange range;
            range.start = 0;
            range.length = len;
            range.format = parenFmt;
            layout.setFormats({range});
        }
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
        offset += para.size() + 1;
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

double defaultFontPtFor(Screenplay::FormatStyle format) {
    return format == Screenplay::FormatStyle::Korean ? 10.0 : 12.0;
}

PageMetrics pageMetricsFor(Screenplay::FormatStyle format) {
    // Both Hollywood and Korean formats use ISO A4 in points (210 × 297 mm).
    if (format == Screenplay::FormatStyle::Korean) {
        return {{595.28, 841.89}, 64.0, 64.0, 68.0, 64.0};
    }
    // Keep the exact 432 pt (60 chars at 12 pt monospace) Hollywood text column on A4.
    return {{595.28, 841.89}, 96.0, 67.28, 72.0, 68.0};
}

BlockBox blockBoxFor(Screenplay::FormatStyle format, Screenplay::BlockType type, double baseFontPt) {
    const double bodyPt = std::clamp(baseFontPt > 0.0 ? baseFontPt : defaultFontPtFor(format), 7.0, 18.0);
    const double parenPt = std::max(6.5, bodyPt - 0.5);
    const PageMetrics m = pageMetricsFor(format);
    const double bodyW = m.bodyWidthPt();

    BlockBox box;
    box.fontPt = bodyPt;

    if (format == Screenplay::FormatStyle::Korean) {
        switch (type) {
        case Screenplay::BlockType::SceneHeading:
            box.leftPt = 0.0;
            box.widthPt = bodyW;
            box.fontPt = bodyPt;
            box.lineHeight = 1.45;
            box.spaceBeforePt = 20.0;
            box.bold = true;
            break;
        case Screenplay::BlockType::Action:
            box.leftPt = 0.0;
            box.widthPt = bodyW;
            box.lineHeight = 1.55;
            box.spaceBeforePt = 10.0;
            break;
        case Screenplay::BlockType::Character:
            box.leftPt = 0.0;
            box.widthPt = bodyW;
            box.lineHeight = 1.4;
            box.spaceBeforePt = 10.0;
            box.bold = true;
            break;
        case Screenplay::BlockType::Parenthetical:
            box.leftPt = 104.0;
            box.widthPt = bodyW - 104.0;
            box.fontPt = parenPt;
            box.lineHeight = 1.45;
            box.spaceBeforePt = 4.0;
            box.italic = true;
            break;
        case Screenplay::BlockType::Dialogue:
            box.leftPt = 104.0;
            box.widthPt = bodyW - 104.0;
            box.lineHeight = 1.5;
            box.spaceBeforePt = 4.0;
            break;
        case Screenplay::BlockType::Transition:
            box.leftPt = 0.0;
            box.widthPt = bodyW;
            box.lineHeight = 1.45;
            box.spaceBeforePt = 16.0;
            box.bold = true;
            box.align = Qt::AlignRight;
            break;
        }
        return box;
    }

    // Hollywood Final Draft layout (Courier-style monospace, US Letter).
    switch (type) {
    case Screenplay::BlockType::SceneHeading:
        box.leftPt = 0.0;
        box.widthPt = bodyW;
        box.lineHeight = 1.25;
        box.spaceBeforePt = 22.0;
        box.bold = true;
        box.uppercase = true;
        break;
    case Screenplay::BlockType::Action:
        box.leftPt = 0.0;
        box.widthPt = bodyW;
        box.lineHeight = 1.25;
        box.spaceBeforePt = 12.0;
        break;
    case Screenplay::BlockType::Character:
        box.leftPt = 150.0;
        box.widthPt = bodyW - 150.0;
        box.lineHeight = 1.2;
        box.spaceBeforePt = 14.0;
        box.bold = true;
        box.uppercase = true;
        break;
    case Screenplay::BlockType::Parenthetical:
        box.leftPt = 112.0;
        box.widthPt = 190.0;
        box.fontPt = parenPt;
        box.lineHeight = 1.2;
        box.spaceBeforePt = 12.0;
        break;
    case Screenplay::BlockType::Dialogue:
        box.leftPt = 72.0;
        box.widthPt = 252.0;
        box.lineHeight = 1.25;
        box.spaceBeforePt = 12.0;
        break;
    case Screenplay::BlockType::Transition:
        box.leftPt = 0.0;
        box.widthPt = bodyW - 4.0;
        box.lineHeight = 1.25;
        box.spaceBeforePt = 16.0;
        box.uppercase = true;
        box.align = Qt::AlignRight;
        break;
    }
    return box;
}

QString resolveFontFamily(Screenplay::FormatStyle format) {
    // Use QFontDatabase::families() rather than hasFamily(), because fontconfig
    // may satisfy hasFamily() via a proportional fallback (e.g. "Courier Prime"
    // resolving to Inter) that diverges from the editor's font lookup.
    static const QStringList installed = QFontDatabase::families();
    auto findInstalled = [&](const QStringList &candidates, const QString &fallback) {
        for (const QString &candidate : candidates) {
            for (const QString &family : installed) {
                if (family.compare(candidate, Qt::CaseInsensitive) == 0)
                    return family;
            }
        }
        return fallback;
    };

    if (format == Screenplay::FormatStyle::Korean) {
        return findInstalled({QStringLiteral("Apple SD Gothic Neo"), QStringLiteral("Noto Sans CJK KR"),
                              QStringLiteral("NanumGothic"), QStringLiteral("Malgun Gothic"),
                              QStringLiteral("Sans Serif")},
                             QStringLiteral("Sans Serif"));
    }
    return findInstalled({QStringLiteral("Courier Prime"), QStringLiteral("Courier New"),
                          QStringLiteral("Courier"), QStringLiteral("Liberation Mono"),
                          QStringLiteral("Adwaita Mono"), QStringLiteral("Menlo"),
                          QStringLiteral("JetBrainsMono Nerd Font")},
                         QStringLiteral("Monospace"));
}

QFont resolveFont(Screenplay::FormatStyle format, double pointSize, bool bold, bool italic) {
    QFont font;
    font.setFamily(resolveFontFamily(format));
    if (format == Screenplay::FormatStyle::Hollywood) {
        font.setStyleHint(QFont::TypeWriter);
        font.setFixedPitch(true);
    }
    font.setPointSizeF(pointSize);
    font.setBold(bold);
    font.setItalic(italic);
    // Disable hinting so glyph advances scale linearly across the editor,
    // screen preview (96 DPI), and PDF export (72 DPI), keeping line breaks 1:1.
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setStyleStrategy(QFont::PreferMatch);
    return font;
}

QStringList wrappedLines(const QString &text, const QFont &font, double maxWidth, Qt::Alignment align) {
    if (text.isEmpty() || maxWidth <= 1.0)
        return {text};

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(align);

    const QImage &ref = ref72DpiDevice();
    QStringList out;
    const QStringList paragraphs = text.split('\n');
    for (const QString &para : paragraphs) {
        if (para.isEmpty()) {
            out << QString();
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
            out << para.mid(line.textStart(), line.textLength());
        }
        layout.endLayout();
    }
    return out;
}

PaginatedScript paginate(const Screenplay::Document &doc, double baseFontPt,
                         double hollywoodRefFontPt, PageNumberOptions pageNumOpts) {
    PaginatedScript out;
    out.format = doc.format;
    out.pageNumberOptions = pageNumOpts;
    const double resolvedBase = baseFontPt > 0.0 ? baseFontPt : defaultFontPtFor(doc.format);
    out.baseFontPt = std::clamp(resolvedBase, 7.0, 18.0);
    const double bodyPt = out.baseFontPt;
    const PageMetrics m = pageMetricsFor(doc.format);
    out.pageSizePt = m.pagePt;
    out.titlePage = doc.titlePage;

    if (!doc.titlePage.isEmpty()) {
        PageLayout title;
        title.pageNumber = 0;
        title.isTitlePage = true;
        out.pages.push_back(title);
    }

    if (!doc.synopsis.isEmpty()) {
        struct MeasuredSynopsis {
            SynopsisItem item;
            double spaceBefore = 0.0;
            bool keepWithNext = false;
        };

        const bool korean = (doc.format == Screenplay::FormatStyle::Korean);
        const double bodyW = m.bodyWidthPt();
        const double maxSynY = m.bodyHeightPt();
        const double bodyLH = korean ? 1.6 : 1.35;
        const QFont mainTitleFont = resolveFont(doc.format, bodyPt, true);
        const QFont sectionFont = resolveFont(doc.format, bodyPt, true);
        const QFont bodyFont = resolveFont(doc.format, bodyPt);
        const QFont boldBodyFont = resolveFont(doc.format, bodyPt, true);

        QVector<MeasuredSynopsis> synItems;

        // Left-aligned main title ("시놉시스") at body font size with bottom divider room.
        {
            MeasuredSynopsis title;
            title.item.kind = SynopsisItemKind::MainTitle;
            title.item.text = QStringLiteral("시놉시스");
            title.item.height = measureWrappedHeight(title.item.text, mainTitleFont, bodyW, 1.35, Qt::AlignLeft) + 8.0;
            title.spaceBefore = 0.0;
            title.keepWithNext = true;
            synItems.push_back(title);
        }

        const QString plotTrimmed = doc.synopsis.plot.trimmed();
        if (!plotTrimmed.isEmpty()) {
            MeasuredSynopsis heading;
            heading.item.kind = SynopsisItemKind::SectionHeading;
            heading.item.text = QStringLiteral("줄거리");
            heading.item.height = measureWrappedHeight(heading.item.text, sectionFont, bodyW, 1.35) + 4.0;
            heading.spaceBefore = 18.0;
            heading.keepWithNext = true;
            synItems.push_back(heading);

            const QStringList rawLines = plotTrimmed.split('\n');
            bool prevWasBlank = false;
            bool firstPara = true;
            for (const QString &line : rawLines) {
                if (line.trimmed().isEmpty()) {
                    prevWasBlank = true;
                    continue;
                }
                MeasuredSynopsis para;
                para.item.kind = SynopsisItemKind::Paragraph;
                para.item.text = line;
                para.item.height = measureWrappedHeight(line, bodyFont, bodyW, bodyLH);
                para.spaceBefore = firstPara ? 8.0 : (prevWasBlank ? 10.0 : 4.0);
                synItems.push_back(para);
                prevWasBlank = false;
                firstPara = false;
            }
        }

        QVector<Screenplay::CharacterProfile> nonEmptyChars;
        for (const auto &c : doc.synopsis.characters) {
            if (!c.isEmpty())
                nonEmptyChars.push_back(c);
        }
        if (!nonEmptyChars.isEmpty()) {
            MeasuredSynopsis heading;
            heading.item.kind = SynopsisItemKind::SectionHeading;
            heading.item.text = QStringLiteral("등장인물");
            heading.item.height = measureWrappedHeight(heading.item.text, sectionFont, bodyW, 1.35) + 4.0;
            heading.spaceBefore = plotTrimmed.isEmpty() ? 18.0 : 22.0;
            heading.keepWithNext = true;
            synItems.push_back(heading);

            for (int ci = 0; ci < nonEmptyChars.size(); ++ci) {
                const auto &c = nonEmptyChars[ci];
                const QString name = c.name.trimmed();
                const QString role = c.role.trimmed();
                const QString bio = c.bio.trimmed();

                MeasuredSynopsis entry;
                entry.item.kind = SynopsisItemKind::CharacterEntry;
                entry.item.characterName = name;
                entry.item.characterRole = role;
                entry.item.text = bio;
                entry.spaceBefore = (ci == 0) ? 10.0 : (korean ? 12.0 : 14.0);

                if (korean) {
                    if (!name.isEmpty()) {
                        const double leftH = measureWrappedHeight(name, boldBodyFont, 92.0, 1.5);
                        const double rightW = std::max(40.0, bodyW - 104.0);
                        double rightH = 0.0;
                        if (!role.isEmpty())
                            rightH += measureWrappedHeight(role, boldBodyFont, rightW, 1.45);
                        if (!bio.isEmpty()) {
                            if (rightH > 0.0)
                                rightH += 3.0;
                            rightH += measureWrappedHeight(bio, bodyFont, rightW, 1.55);
                        }
                        entry.item.height = std::max(leftH, rightH);
                    } else {
                        double h = 0.0;
                        if (!role.isEmpty())
                            h += measureWrappedHeight(role, boldBodyFont, bodyW, 1.45);
                        if (!bio.isEmpty()) {
                            if (h > 0.0)
                                h += 3.0;
                            h += measureWrappedHeight(bio, bodyFont, bodyW, 1.55);
                        }
                        entry.item.height = h;
                    }
                } else {
                    // Hollywood monospace single-column style: bold header + indented bio.
                    QString header;
                    if (!name.isEmpty() && !role.isEmpty())
                        header = name.toUpper() + QStringLiteral(" (") + role + QStringLiteral(")");
                    else if (!name.isEmpty())
                        header = name.toUpper();
                    else if (!role.isEmpty())
                        header = role;

                    double h = 0.0;
                    if (!header.isEmpty())
                        h += measureWrappedHeight(header, boldBodyFont, bodyW, 1.3);
                    if (!bio.isEmpty()) {
                        if (h > 0.0)
                            h += 3.0;
                        const double bioW = header.isEmpty() ? bodyW : std::max(40.0, bodyW - 24.0);
                        h += measureWrappedHeight(bio, bodyFont, bioW, 1.3);
                    }
                    entry.item.height = h;
                }
                synItems.push_back(entry);
            }
        }

        PageLayout synPage;
        synPage.pageNumber = 0;
        synPage.isSynopsisPage = true;
        double synY = 0.0;
        for (int i = 0; i < synItems.size(); ++i) {
            const auto &ms = synItems[i];
            double gap = (synY == 0.0) ? 0.0 : ms.spaceBefore;
            double required = gap + ms.item.height;
            if (ms.keepWithNext && i + 1 < synItems.size()) {
                const auto &next = synItems[i + 1];
                required += next.spaceBefore + std::min(next.item.height, 42.0);
            }
            if (synY > 0.0 && synY + required > maxSynY) {
                out.pages.push_back(synPage);
                synPage = PageLayout{};
                synPage.pageNumber = 0;
                synPage.isSynopsisPage = true;
                synY = 0.0;
                gap = 0.0;
            }
            SynopsisItem placed = ms.item;
            placed.y = m.topPt + synY + gap;
            synPage.synopsisItems.push_back(placed);
            synY += gap + placed.height;
        }
        if (!synPage.synopsisItems.isEmpty())
            out.pages.push_back(synPage);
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
                QString parenBody;
                QString dlgBody;
                int j = i + 1;
                while (j < blocks.size()) {
                    const auto nextType = blocks[j].type;
                    if (nextType == Screenplay::BlockType::Parenthetical) {
                        const QString p = normalizeParen(blocks[j].text);
                        if (!p.isEmpty()) {
                            wordCount += countWords(p);
                            parenBody += parenBody.isEmpty() ? p : "\n" + p;
                        }
                        mb.item.extraBlockIndices.push_back(j);
                        ++j;
                    } else if (nextType == Screenplay::BlockType::Dialogue) {
                        const QString d = blocks[j].text.trimmed();
                        if (!d.isEmpty()) {
                            wordCount += countWords(d);
                            ++dialogueCount;
                            dlgBody = d;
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
                    mb.item.pairedParenthetical = parenBody;
                    mb.item.text = dlgBody;
                    mb.item.pairedWithDialogue = true;
                    const BlockBox dlgBox = blockBoxFor(doc.format, Screenplay::BlockType::Dialogue, bodyPt);
                    const BlockBox parenBox = blockBoxFor(doc.format, Screenplay::BlockType::Parenthetical, bodyPt);
                    const BlockBox charBox = blockBoxFor(doc.format, Screenplay::BlockType::Character, bodyPt);
                    mb.item.height = std::max(
                        measureWrappedHeight(charName, resolveFont(doc.format, charBox.fontPt, charBox.bold),
                                             92.0, 1.5),
                        measurePairedKoreanHeight(
                            parenBody, dlgBody,
                            resolveFont(doc.format, parenBox.fontPt, parenBox.bold, parenBox.italic),
                            resolveFont(doc.format, dlgBox.fontPt, dlgBox.bold, dlgBox.italic),
                            dlgBox.widthPt, dlgBox.lineHeight, dlgBox.align));
                    mb.spaceBefore = items.isEmpty() ? 0.0 : 8.0;
                    items.push_back(mb);
                    i = j - 1;
                    continue;
                }
            }

            const BlockBox box = blockBoxFor(doc.format, b.type, bodyPt);
            if (b.type == Screenplay::BlockType::SceneHeading) {
                mb.item.text = Screenplay::formatDisplayHeading(trimmed, sceneNumber, doc.format);
                mb.item.sceneNumber = sceneNumber;
            } else if (b.type == Screenplay::BlockType::Parenthetical) {
                mb.item.text = normalizeParen(trimmed);
            } else {
                mb.item.text = trimmed;
            }
            mb.item.height = measureWrappedHeight(mb.item.text,
                                                  resolveFont(doc.format, box.fontPt, box.bold, box.italic),
                                                  box.widthPt, box.lineHeight, box.align)
                           + (b.type == Screenplay::BlockType::SceneHeading ? 6.0 : 0.0);
            mb.spaceBefore = (items.isEmpty() && (b.type == Screenplay::BlockType::SceneHeading
                                                  || b.type == Screenplay::BlockType::Action
                                                  || b.type == Screenplay::BlockType::Character))
                               ? 0.0
                               : box.spaceBeforePt;
            mb.keepWithNext = (b.type == Screenplay::BlockType::SceneHeading
                               || b.type == Screenplay::BlockType::Character
                               || b.type == Screenplay::BlockType::Parenthetical);
        } else {
            // Hollywood Final Draft layout (Courier-style monospace, US Letter).
            const bool prevWasDialogue = !items.isEmpty()
                                         && (items.last().item.type == Screenplay::BlockType::Character
                                             || items.last().item.type == Screenplay::BlockType::Parenthetical
                                             || items.last().item.type == Screenplay::BlockType::Dialogue);
            const BlockBox box = blockBoxFor(doc.format, b.type, bodyPt);
            if (b.type == Screenplay::BlockType::SceneHeading) {
                mb.item.sceneNumber = sceneNumber;
                mb.item.text = Screenplay::formatDisplayHeading(trimmed, sceneNumber, doc.format);
            } else if (b.type == Screenplay::BlockType::Character || b.type == Screenplay::BlockType::Transition) {
                mb.item.text = trimmed.toUpper();
            } else if (b.type == Screenplay::BlockType::Parenthetical) {
                QString p = trimmed;
                if (!p.startsWith('('))
                    p = "(" + p;
                if (!p.endsWith(')'))
                    p += ")";
                mb.item.text = p;
            } else {
                mb.item.text = trimmed;
            }
            mb.item.height = measureWrappedHeight(mb.item.text,
                                                  resolveFont(doc.format, box.fontPt, box.bold, box.italic),
                                                  box.widthPt, box.lineHeight, box.align);
            if (b.type == Screenplay::BlockType::Parenthetical || b.type == Screenplay::BlockType::Dialogue)
                mb.spaceBefore = prevWasDialogue ? 0.0 : box.spaceBeforePt;
            else
                mb.spaceBefore = items.isEmpty() ? 0.0 : box.spaceBeforePt;
            mb.keepWithNext = (b.type == Screenplay::BlockType::SceneHeading
                               || b.type == Screenplay::BlockType::Character
                               || b.type == Screenplay::BlockType::Parenthetical);
        }
        items.push_back(mb);
    }

    // Flow items into pages with simple keepWithNext (widow/orphan) protection.
    PageLayout currentPage;
    currentPage.pageNumber = 1;
    double y = 0.0;
    const double maxY = m.bodyHeightPt();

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
        placed.y = m.topPt + y + gap;
        currentPage.items.push_back(placed);
        out.blockToPage[placed.blockIndex] = currentPage.pageNumber;
        for (int extraIdx : placed.extraBlockIndices)
            out.blockToPage[extraIdx] = currentPage.pageNumber;
        y += gap + placed.height;
    }

    if (!currentPage.items.isEmpty() || out.pages.isEmpty())
        out.pages.push_back(currentPage);

    const double remainingPt = maxY - y;
    const double minNewBlockPt = bodyPt * 1.25 + 24.0;
    out.trailingEmptyPage = (y > 0.0 && remainingPt < minNewBlockPt)
                              ? (currentPage.pageNumber + 1)
                              : currentPage.pageNumber;

    int contentPages = 0;
    for (const auto &p : out.pages)
        if (!p.isTitlePage && !p.isSynopsisPage)
            ++contentPages;
    contentPages = std::max(1, contentPages);

    out.stats.pageCount = contentPages;
    out.stats.sceneCount = sceneNumber;
    out.stats.dialogueCount = dialogueCount;
    out.stats.characterCount = uniqueCharacters.size();
    out.stats.wordCount = wordCount;
    // Standard rule of thumb: ~1 Hollywood screenplay page ≈ 1 minute of screen time.
    // Unify Korean format to the same Hollywood-page estimate so switching formats
    // keeps estimated runtime consistent.
    if (doc.format == Screenplay::FormatStyle::Korean) {
        Screenplay::Document hollywoodRef = doc;
        hollywoodRef.format = Screenplay::FormatStyle::Hollywood;
        hollywoodRef.synopsis = {};
        const double refPt = (hollywoodRefFontPt > 0.0)
                               ? hollywoodRefFontPt
                               : defaultFontPtFor(Screenplay::FormatStyle::Hollywood);
        out.stats.estimatedMinutes = std::max(1, paginate(hollywoodRef, refPt).stats.pageCount);
    } else {
        out.stats.estimatedMinutes = std::max(1, contentPages);
    }
    return out;
}

void paintPage(QPainter *painter, const PaginatedScript &script, int pageIndex,
               const QRectF &targetRect, bool drawPaperShadow) {
    if (pageIndex < 0 || pageIndex >= script.pages.size())
        return;

    const PageLayout &page = script.pages[pageIndex];
    const PageMetrics m = pageMetricsFor(script.format);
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
    const double parenPt = std::max(6.5, bodyPt - 0.5);

    if (page.isTitlePage) {
        const auto &tp = script.titlePage;
        const double w = m.bodyWidthPt();
        const double centerY = m.pagePt.height() * 0.36;

        QFont titleFont = resolveFont(script.format, script.format == Screenplay::FormatStyle::Korean ? bodyPt * 2.2 : bodyPt * 1.8, true);
        drawWrappedText(painter, tp.title.isEmpty() ? QStringLiteral("UNTITLED") : tp.title, titleFont,
                        QRectF(m.leftPt, centerY, w, 120.0), 1.35, ink, Qt::AlignHCenter);

        double metaY = centerY + 64.0;
        if (!tp.credit.isEmpty()) {
            drawWrappedText(painter, tp.credit, resolveFont(script.format, bodyPt + 1.0),
                            QRectF(m.leftPt, metaY, w, 40.0), 1.3, muted, Qt::AlignHCenter);
            metaY += 28.0;
        }
        if (!tp.author.isEmpty()) {
            drawWrappedText(painter, tp.author, resolveFont(script.format, bodyPt + 2.0, true),
                            QRectF(m.leftPt, metaY, w, 60.0), 1.35, ink, Qt::AlignHCenter);
        }

        double bottomY = m.pagePt.height() - m.bottomPt - 72.0;
        if (!tp.draftDate.isEmpty()) {
            drawWrappedText(painter, tp.draftDate, resolveFont(script.format, bodyPt),
                            QRectF(m.leftPt, bottomY, w, 40.0), 1.3, muted, Qt::AlignLeft);
        }
        if (!tp.contact.isEmpty()) {
            drawWrappedText(painter, tp.contact, resolveFont(script.format, parenPt),
                            QRectF(m.leftPt, bottomY - 12.0, w, 72.0), 1.3, muted, Qt::AlignRight);
        }

        painter->restore();
        return;
    }

    if (page.isSynopsisPage) {
        const bool korean = (script.format == Screenplay::FormatStyle::Korean);
        const double bodyW = m.bodyWidthPt();
        const double bodyLH = korean ? 1.6 : 1.35;
        const QFont mainTitleFont = resolveFont(script.format, bodyPt, true);
        const QFont sectionFont = resolveFont(script.format, bodyPt, true);
        const QFont bodyFont = resolveFont(script.format, bodyPt);
        const QFont boldBodyFont = resolveFont(script.format, bodyPt, true);

        for (const SynopsisItem &si : page.synopsisItems) {
            switch (si.kind) {
            case SynopsisItemKind::MainTitle: {
                drawWrappedText(painter, si.text, mainTitleFont,
                                QRectF(m.leftPt, si.y, bodyW, si.height), 1.35, ink, Qt::AlignLeft);
                painter->setPen(QPen(korean ? rule : QColor("#B0B0B0"), 0.85));
                painter->drawLine(QPointF(m.leftPt, si.y + si.height - 3.0),
                                  QPointF(m.leftPt + bodyW, si.y + si.height - 3.0));
                break;
            }
            case SynopsisItemKind::SectionHeading: {
                drawWrappedText(painter, si.text, sectionFont,
                                QRectF(m.leftPt, si.y, bodyW, si.height + 4.0), 1.35, ink, Qt::AlignLeft);
                painter->setPen(QPen(rule, 0.6));
                painter->drawLine(QPointF(m.leftPt, si.y + si.height - 1.5),
                                  QPointF(m.leftPt + bodyW, si.y + si.height - 1.5));
                break;
            }
            case SynopsisItemKind::Paragraph: {
                drawWrappedText(painter, si.text, bodyFont,
                                QRectF(m.leftPt, si.y, bodyW, si.height + 6.0), bodyLH, ink, Qt::AlignLeft);
                break;
            }
            case SynopsisItemKind::CharacterEntry: {
                if (korean) {
                    if (!si.characterName.isEmpty()) {
                        drawWrappedText(painter, si.characterName, boldBodyFont,
                                        QRectF(m.leftPt, si.y, 92.0, si.height + 6.0), 1.5, ink, Qt::AlignLeft);
                        const double rightX = m.leftPt + 104.0;
                        const double rightW = std::max(40.0, bodyW - 104.0);
                        double curY = si.y;
                        if (!si.characterRole.isEmpty()) {
                            const double roleH = measureWrappedHeight(si.characterRole, boldBodyFont, rightW, 1.45);
                            drawWrappedText(painter, si.characterRole, boldBodyFont,
                                            QRectF(rightX, curY, rightW, roleH + 6.0), 1.45, muted, Qt::AlignLeft);
                            curY += roleH + 3.0;
                        }
                        if (!si.text.isEmpty()) {
                            drawWrappedText(painter, si.text, bodyFont,
                                            QRectF(rightX, curY, rightW, std::max(12.0, si.y + si.height - curY + 8.0)),
                                            1.55, ink, Qt::AlignLeft);
                        }
                    } else {
                        double curY = si.y;
                        if (!si.characterRole.isEmpty()) {
                            const double roleH = measureWrappedHeight(si.characterRole, boldBodyFont, bodyW, 1.45);
                            drawWrappedText(painter, si.characterRole, boldBodyFont,
                                            QRectF(m.leftPt, curY, bodyW, roleH + 6.0), 1.45, muted, Qt::AlignLeft);
                            curY += roleH + 3.0;
                        }
                        if (!si.text.isEmpty()) {
                            drawWrappedText(painter, si.text, bodyFont,
                                            QRectF(m.leftPt, curY, bodyW, std::max(12.0, si.y + si.height - curY + 8.0)),
                                            1.55, ink, Qt::AlignLeft);
                        }
                    }
                } else {
                    QString header;
                    if (!si.characterName.isEmpty() && !si.characterRole.isEmpty())
                        header = si.characterName.toUpper() + QStringLiteral(" (") + si.characterRole + QStringLiteral(")");
                    else if (!si.characterName.isEmpty())
                        header = si.characterName.toUpper();
                    else if (!si.characterRole.isEmpty())
                        header = si.characterRole;

                    double curY = si.y;
                    if (!header.isEmpty()) {
                        const double headH = measureWrappedHeight(header, boldBodyFont, bodyW, 1.3);
                        drawWrappedText(painter, header, boldBodyFont,
                                        QRectF(m.leftPt, curY, bodyW, headH + 6.0), 1.3, ink, Qt::AlignLeft);
                        curY += headH + 3.0;
                    }
                    if (!si.text.isEmpty()) {
                        const double bioX = header.isEmpty() ? m.leftPt : (m.leftPt + 24.0);
                        const double bioW = header.isEmpty() ? bodyW : std::max(40.0, bodyW - 24.0);
                        drawWrappedText(painter, si.text, bodyFont,
                                        QRectF(bioX, curY, bioW, std::max(12.0, si.y + si.height - curY + 8.0)),
                                        1.3, ink, Qt::AlignLeft);
                    }
                }
                break;
            }
            }
        }

        painter->restore();
        return;
    }

    // Page numbers follow the user's chosen position (top-right "1." or
    // bottom-center "-1-") and whether to start numbering from page 1 or page 2.
    const bool showPageNum = script.pageNumberOptions.startFromFirstPage
                               ? (page.pageNumber >= 1)
                               : (page.pageNumber >= 2);
    if (showPageNum) {
        QFont numFont = resolveFont(script.format, bodyPt);
        if (script.pageNumberOptions.position == PageNumberPosition::Bottom) {
            drawWrappedText(painter, QString("-%1-").arg(page.pageNumber), numFont,
                            QRectF(m.leftPt, m.pagePt.height() - m.bottomPt * 0.58, m.bodyWidthPt(), 20.0),
                            1.0, muted, Qt::AlignHCenter);
        } else {
            drawWrappedText(painter, QString("%1.").arg(page.pageNumber), numFont,
                            QRectF(m.leftPt, 34.0, m.bodyWidthPt(), 20.0),
                            1.0, muted, Qt::AlignRight);
        }
    }

    for (const PlacedItem &item : page.items) {
        if (script.format == Screenplay::FormatStyle::Korean && item.pairedWithDialogue) {
            const BlockBox dlgBox = blockBoxFor(script.format, Screenplay::BlockType::Dialogue, bodyPt);
            const BlockBox parenBox = blockBoxFor(script.format, Screenplay::BlockType::Parenthetical, bodyPt);
            const BlockBox charBox = blockBoxFor(script.format, Screenplay::BlockType::Character, bodyPt);
            drawWrappedText(painter, item.characterLabel,
                            resolveFont(script.format, charBox.fontPt, charBox.bold),
                            QRectF(m.leftPt, item.y, 92.0, item.height + 8.0), 1.5, ink, Qt::AlignLeft);
            drawPairedKoreanText(painter, item.pairedParenthetical, item.text,
                                 resolveFont(script.format, parenBox.fontPt, parenBox.bold, parenBox.italic),
                                 resolveFont(script.format, dlgBox.fontPt, dlgBox.bold, dlgBox.italic),
                                 QRectF(m.leftPt + dlgBox.leftPt, item.y, dlgBox.widthPt, item.height + 8.0),
                                 dlgBox.lineHeight, muted, ink, dlgBox.align);
            continue;
        }
        const BlockBox box = blockBoxFor(script.format, item.type, bodyPt);
        const QColor color = (item.type == Screenplay::BlockType::Parenthetical) ? muted : ink;
        drawWrappedText(painter, item.text,
                        resolveFont(script.format, box.fontPt, box.bold, box.italic),
                        QRectF(m.leftPt + box.leftPt, item.y, box.widthPt, item.height + 4.0),
                        box.lineHeight, color, box.align);
        if (script.format == Screenplay::FormatStyle::Hollywood
            && item.type == Screenplay::BlockType::SceneHeading && item.sceneNumber > 0) {
            // Standard Final Draft shooting-script scene numbers in left & right margins,
            // baseline-aligned to the heading's first line (works for both Latin and CJK headings).
            const QString numStr = QString::number(item.sceneNumber);
            const QFont headingFont = resolveFont(script.format, box.fontPt, box.bold, box.italic);
            const QFont numFont = resolveFont(script.format, box.fontPt, true);
            const QFont drawHeadingFont = fontForDevice(headingFont, painter->device());
            const QFont drawNumFont = fontForDevice(numFont, painter->device());
            const double headingAsc = firstLineAscent(item.text, drawHeadingFont, painter->device(), box.widthPt);
            const double numAsc = firstLineAscent(numStr, drawNumFont, painter->device(), 60.0);
            const double alignedY = item.y + (headingAsc - numAsc);

            // Give generous 32 pt separation on the left margin and clean right margin alignment.
            drawWrappedText(painter, numStr, numFont,
                            QRectF(20.0, alignedY, m.leftPt - 52.0, item.height + 4.0),
                            box.lineHeight, ink, Qt::AlignRight);
            drawWrappedText(painter, numStr, numFont,
                            QRectF(m.leftPt + m.bodyWidthPt() + 18.0, alignedY, m.rightPt - 26.0, item.height + 4.0),
                            box.lineHeight, ink, Qt::AlignLeft);
        }
        if (script.format == Screenplay::FormatStyle::Korean
            && item.type == Screenplay::BlockType::SceneHeading) {
            painter->setPen(QPen(rule, 0.75));
            painter->drawLine(QPointF(m.leftPt, item.y + item.height - 2.0),
                              QPointF(m.leftPt + m.bodyWidthPt(), item.y + item.height - 2.0));
        }
    }

    painter->restore();
}

bool exportPdf(const Screenplay::Document &doc, const QString &path, QString *errorOut,
               double baseFontPt, PageNumberOptions pageNumOpts) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }

    const PaginatedScript script = paginate(doc, baseFontPt, 0.0, pageNumOpts);
    QPdfWriter writer(&file);
    writer.setCreator("KongMovie");
    writer.setTitle(doc.titlePage.title.isEmpty() ? QStringLiteral("Screenplay") : doc.titlePage.title);
    writer.setPageSize(QPageSize(QPageSize::A4));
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
