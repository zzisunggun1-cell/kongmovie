#include "hwpxexporter.h"

#include <QDateTime>
#include <QSaveFile>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <cstdint>

#ifdef KONGMOVIE_HAVE_ZLIB
#include <zlib.h>
#endif

namespace HwpxExporter {

namespace {

// HWPUNIT conversion: 1 pt = 100 HWPUNIT (KS X 6101).
int ptToHwp(double pt) {
    return static_cast<int>(std::llround(pt * 100.0));
}

QString xmlEscape(const QString &text) {
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&':
            out += QStringLiteral("&amp;");
            break;
        case '<':
            out += QStringLiteral("&lt;");
            break;
        case '>':
            out += QStringLiteral("&gt;");
            break;
        case '"':
            out += QStringLiteral("&quot;");
            break;
        case '\'':
            out += QStringLiteral("&apos;");
            break;
        default:
            // Strip illegal XML 1.0 control characters except tab/newline/CR.
            if (c.unicode() >= 0x20 || c == '\t' || c == '\n' || c == '\r')
                out += c;
            break;
        }
    }
    return out;
}

uint32_t crc32Bytes(const QByteArray &data) {
#ifdef KONGMOVIE_HAVE_ZLIB
    return static_cast<uint32_t>(
        ::crc32(0L, reinterpret_cast<const Bytef *>(data.constData()), static_cast<uInt>(data.size())));
#else
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char b : data)
        crc = table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
#endif
}

QByteArray rawDeflate(const QByteArray &input, bool *ok) {
    *ok = false;
#ifdef KONGMOVIE_HAVE_ZLIB
    if (input.isEmpty()) {
        *ok = true;
        return {};
    }
    z_stream strm{};
    if (deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return {};

    QByteArray out(static_cast<qsizetype>(deflateBound(&strm, static_cast<uLong>(input.size()))), Qt::Uninitialized);
    strm.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    strm.avail_in = static_cast<uInt>(input.size());
    strm.next_out = reinterpret_cast<Bytef *>(out.data());
    strm.avail_out = static_cast<uInt>(out.size());

    const int rc = deflate(&strm, Z_FINISH);
    const qsizetype written = static_cast<qsizetype>(strm.total_out);
    deflateEnd(&strm);
    if (rc != Z_STREAM_END)
        return {};
    out.resize(written);
    *ok = true;
    return out;
#else
    Q_UNUSED(input);
    return {};
#endif
}

void appendLe16(QByteArray &buf, uint16_t v) {
    buf.append(static_cast<char>(v & 0xFFu));
    buf.append(static_cast<char>((v >> 8) & 0xFFu));
}

void appendLe32(QByteArray &buf, uint32_t v) {
    buf.append(static_cast<char>(v & 0xFFu));
    buf.append(static_cast<char>((v >> 8) & 0xFFu));
    buf.append(static_cast<char>((v >> 16) & 0xFFu));
    buf.append(static_cast<char>((v >> 24) & 0xFFu));
}

struct ZipEntry {
    QByteArray name;
    QByteArray data;
    bool compress = true;
};

QByteArray buildZipArchive(const QVector<ZipEntry> &entries) {
    struct CentralRecord {
        QByteArray name;
        uint16_t method = 0;
        uint32_t crc = 0;
        uint32_t compSize = 0;
        uint32_t uncompSize = 0;
        uint32_t offset = 0;
    };

    const QDateTime now = QDateTime::currentDateTime();
    const uint16_t dosTime = static_cast<uint16_t>(
        ((now.time().hour() & 0x1F) << 11) | ((now.time().minute() & 0x3F) << 5) | ((now.time().second() / 2) & 0x1F));
    const uint16_t dosDate = static_cast<uint16_t>(
        ((std::max(1980, now.date().year()) - 1980) << 9) | ((now.date().month() & 0x0F) << 5)
        | (now.date().day() & 0x1F));

    QByteArray out;
    QVector<CentralRecord> records;
    records.reserve(entries.size());

    for (const ZipEntry &e : entries) {
        const uint32_t crc = crc32Bytes(e.data);
        uint16_t method = 0;
        QByteArray payload = e.data;
        if (e.compress) {
            bool deflatedOk = false;
            QByteArray deflated = rawDeflate(e.data, &deflatedOk);
            if (deflatedOk && deflated.size() < e.data.size()) {
                method = 8;
                payload = std::move(deflated);
            }
        }

        const uint32_t localOffset = static_cast<uint32_t>(out.size());
        // Local file header
        appendLe32(out, 0x04034B50u);
        appendLe16(out, 20);          // version needed
        appendLe16(out, 0x0800u);     // UTF-8 filename flag
        appendLe16(out, method);
        appendLe16(out, dosTime);
        appendLe16(out, dosDate);
        appendLe32(out, crc);
        appendLe32(out, static_cast<uint32_t>(payload.size()));
        appendLe32(out, static_cast<uint32_t>(e.data.size()));
        appendLe16(out, static_cast<uint16_t>(e.name.size()));
        appendLe16(out, 0); // extra length
        out.append(e.name);
        out.append(payload);

        records.push_back({e.name, method, crc, static_cast<uint32_t>(payload.size()),
                           static_cast<uint32_t>(e.data.size()), localOffset});
    }

    const uint32_t cdOffset = static_cast<uint32_t>(out.size());
    for (const CentralRecord &r : records) {
        // Central directory file header
        appendLe32(out, 0x02014B50u);
        appendLe16(out, 20);      // version made by
        appendLe16(out, 20);      // version needed
        appendLe16(out, 0x0800u); // UTF-8 filename flag
        appendLe16(out, r.method);
        appendLe16(out, dosTime);
        appendLe16(out, dosDate);
        appendLe32(out, r.crc);
        appendLe32(out, r.compSize);
        appendLe32(out, r.uncompSize);
        appendLe16(out, static_cast<uint16_t>(r.name.size()));
        appendLe16(out, 0); // extra
        appendLe16(out, 0); // comment
        appendLe16(out, 0); // disk start
        appendLe16(out, 0); // internal attrs
        appendLe32(out, 0); // external attrs
        appendLe32(out, r.offset);
        out.append(r.name);
    }

    const uint32_t cdSize = static_cast<uint32_t>(out.size()) - cdOffset;
    // End of central directory record
    appendLe32(out, 0x06054B50u);
    appendLe16(out, 0);
    appendLe16(out, 0);
    appendLe16(out, static_cast<uint16_t>(records.size()));
    appendLe16(out, static_cast<uint16_t>(records.size()));
    appendLe32(out, cdSize);
    appendLe32(out, cdOffset);
    appendLe16(out, 0);

    return out;
}

// Character property IDs in Contents/header.xml.
enum CharPrId {
    CharBody = 0,
    CharScene = 1,
    CharCharacter = 2,
    CharParen = 3,
    CharTransition = 4,
    CharTitleMain = 5,
    CharTitleMeta = 6,
};

// Paragraph property IDs in Contents/header.xml.
enum ParaPrId {
    ParaAction = 0,
    ParaScene = 1,
    ParaCharacter = 2,
    ParaParen = 3,
    ParaDialogue = 4,
    ParaTransition = 5,
    ParaTitleCenter = 6,
    ParaTitleMeta = 7,
    ParaTitleContact = 8,
    ParaKoreanPaired = 9,
};

QString buildCharPrXml(int id, int heightHwp, bool bold, bool italic, const QString &textColor, int fontId = 0) {
    QString xml;
    xml += QStringLiteral(
               "      <hh:charPr id=\"%1\" height=\"%2\" textColor=\"%3\" shadeColor=\"none\" "
               "useFontSpace=\"0\" useKerning=\"0\" symMark=\"NONE\" borderFillIDRef=\"2\">\n"
               "        <hh:fontRef hangul=\"%4\" latin=\"%4\" hanja=\"%4\" japanese=\"%4\" other=\"%4\" symbol=\"%4\" user=\"%4\"/>\n"
               "        <hh:ratio hangul=\"100\" latin=\"100\" hanja=\"100\" japanese=\"100\" other=\"100\" symbol=\"100\" user=\"100\"/>\n"
               "        <hh:spacing hangul=\"0\" latin=\"0\" hanja=\"0\" japanese=\"0\" other=\"0\" symbol=\"0\" user=\"0\"/>\n"
               "        <hh:relSz hangul=\"100\" latin=\"100\" hanja=\"100\" japanese=\"100\" other=\"100\" symbol=\"100\" user=\"100\"/>\n"
               "        <hh:offset hangul=\"0\" latin=\"0\" hanja=\"0\" japanese=\"0\" other=\"0\" symbol=\"0\" user=\"0\"/>\n")
               .arg(id)
               .arg(heightHwp)
               .arg(textColor)
               .arg(fontId);
    if (bold)
        xml += QStringLiteral("        <hh:bold/>\n");
    if (italic)
        xml += QStringLiteral("        <hh:italic/>\n");
    xml += QStringLiteral(
        "        <hh:underline type=\"NONE\" shape=\"SOLID\" color=\"#000000\"/>\n"
        "        <hh:strikeout shape=\"NONE\" color=\"#000000\"/>\n"
        "        <hh:outline type=\"NONE\"/>\n"
        "        <hh:shadow type=\"NONE\" color=\"#C0C0C0\" offsetX=\"10\" offsetY=\"10\"/>\n"
        "      </hh:charPr>\n");
    return xml;
}

QString buildParaPrXml(int id, const QString &align, double leftPt, double rightPt, double prevPt, double nextPt,
                       int lineSpacingPercent, int borderFillId, bool keepWithNext = false,
                       double intentPt = 0.0, int tabPrId = 0) {
    const int intent100 = ptToHwp(intentPt);
    const int left100 = ptToHwp(leftPt);
    const int right100 = ptToHwp(rightPt);
    const int prev100 = ptToHwp(prevPt);
    const int next100 = ptToHwp(nextPt);
    const int intent200 = intent100 * 2;
    const int left200 = left100 * 2;
    const int right200 = right100 * 2;
    const int prev200 = prev100 * 2;
    const int next200 = next100 * 2;

    return QStringLiteral(
               "      <hh:paraPr id=\"%1\" tabPrIDRef=\"%14\" condense=\"0\" fontLineHeight=\"0\" snapToGrid=\"1\" "
               "suppressLineNumbers=\"0\" checked=\"0\">\n"
               "        <hh:align horizontal=\"%2\" vertical=\"BASELINE\"/>\n"
               "        <hh:heading type=\"NONE\" idRef=\"0\" level=\"0\"/>\n"
               "        <hh:breakSetting breakLatinWord=\"KEEP_WORD\" breakNonLatinWord=\"BREAK_WORD\" "
               "widowOrphan=\"1\" keepWithNext=\"%3\" keepLines=\"0\" pageBreakBefore=\"0\" lineWrap=\"BREAK\"/>\n"
               "        <hh:autoSpacing eAsianEng=\"0\" eAsianNum=\"0\"/>\n"
               "        <hp:switch>\n"
               "          <hp:case hp:required-namespace=\"http://www.hancom.co.kr/hwpml/2016/HwpUnitChar\">\n"
               "            <hh:margin>\n"
               "              <hc:intent value=\"%15\" unit=\"HWPUNIT\"/>\n"
               "              <hc:left value=\"%4\" unit=\"HWPUNIT\"/>\n"
               "              <hc:right value=\"%5\" unit=\"HWPUNIT\"/>\n"
               "              <hc:prev value=\"%6\" unit=\"HWPUNIT\"/>\n"
               "              <hc:next value=\"%7\" unit=\"HWPUNIT\"/>\n"
               "            </hh:margin>\n"
               "            <hh:lineSpacing type=\"PERCENT\" value=\"%8\" unit=\"HWPUNIT\"/>\n"
               "          </hp:case>\n"
               "          <hp:default>\n"
               "            <hh:margin>\n"
               "              <hc:intent value=\"%16\" unit=\"HWPUNIT\"/>\n"
               "              <hc:left value=\"%9\" unit=\"HWPUNIT\"/>\n"
               "              <hc:right value=\"%10\" unit=\"HWPUNIT\"/>\n"
               "              <hc:prev value=\"%11\" unit=\"HWPUNIT\"/>\n"
               "              <hc:next value=\"%12\" unit=\"HWPUNIT\"/>\n"
               "            </hh:margin>\n"
               "            <hh:lineSpacing type=\"PERCENT\" value=\"%8\" unit=\"HWPUNIT\"/>\n"
               "          </hp:default>\n"
               "        </hp:switch>\n"
               "        <hh:border borderFillIDRef=\"%13\" offsetLeft=\"0\" offsetRight=\"0\" offsetTop=\"0\" "
               "offsetBottom=\"0\" connect=\"0\" ignoreMargin=\"0\"/>\n"
               "      </hh:paraPr>\n")
        .arg(id)
        .arg(align)
        .arg(keepWithNext ? 1 : 0)
        .arg(left100)
        .arg(right100)
        .arg(prev100)
        .arg(next100)
        .arg(lineSpacingPercent)
        .arg(left200)
        .arg(right200)
        .arg(prev200)
        .arg(next200)
        .arg(borderFillId)
        .arg(tabPrId)
        .arg(intent100)
        .arg(intent200);
}

QString buildHeaderXml(const Screenplay::Document &doc, double baseFontPt) {
    const bool korean = (doc.format == Screenplay::FormatStyle::Korean);
    const double bodyPt = std::clamp(
        baseFontPt > 0.0 ? baseFontPt : ScreenplayPrinter::defaultFontPtFor(doc.format), 7.0, 18.0);
    const auto metrics = ScreenplayPrinter::pageMetricsFor(doc.format);
    const double bodyW = metrics.bodyWidthPt();

    const auto sceneBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::SceneHeading, bodyPt);
    const auto actionBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::Action, bodyPt);
    const auto charBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::Character, bodyPt);
    const auto parenBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::Parenthetical, bodyPt);
    const auto dlgBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::Dialogue, bodyPt);
    const auto transBox = ScreenplayPrinter::blockBoxFor(doc.format, Screenplay::BlockType::Transition, bodyPt);

    const QString hangulFont = korean ? QStringLiteral("함초롬바탕") : QStringLiteral("함초롬돋움");
    const QString latinFont = korean ? QStringLiteral("함초롬바탕") : QStringLiteral("Courier New");
    const QString bodyFamily = korean ? QStringLiteral("FCAT_MYUNGJO") : QStringLiteral("FCAT_GOTHIC");
    const QString titleHangulFont = QStringLiteral("함초롬돋움");
    const QString titleLatinFont = korean ? QStringLiteral("함초롬돋움") : QStringLiteral("Courier New");

    auto fontFaceGroup = [&](const QString &lang, const QString &bodyFace, const QString &titleFace) {
        return QStringLiteral(
                   "      <hh:fontface lang=\"%1\" fontCnt=\"2\">\n"
                   "        <hh:font id=\"0\" face=\"%2\" type=\"TTF\" isEmbedded=\"0\">\n"
                   "          <hh:typeInfo familyType=\"%3\" weight=\"6\" proportion=\"4\" contrast=\"0\" "
                   "strokeVariation=\"1\" armStyle=\"1\" letterform=\"1\" midline=\"1\" xHeight=\"1\"/>\n"
                   "        </hh:font>\n"
                   "        <hh:font id=\"1\" face=\"%4\" type=\"TTF\" isEmbedded=\"0\">\n"
                   "          <hh:typeInfo familyType=\"FCAT_GOTHIC\" weight=\"6\" proportion=\"4\" contrast=\"0\" "
                   "strokeVariation=\"1\" armStyle=\"1\" letterform=\"1\" midline=\"1\" xHeight=\"1\"/>\n"
                   "        </hh:font>\n"
                   "      </hh:fontface>\n")
            .arg(lang, xmlEscape(bodyFace), bodyFamily, xmlEscape(titleFace));
    };

    QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
        "<hh:head xmlns:ha=\"http://www.hancom.co.kr/hwpml/2011/app\" "
        "xmlns:hp=\"http://www.hancom.co.kr/hwpml/2011/paragraph\" "
        "xmlns:hp10=\"http://www.hancom.co.kr/hwpml/2016/paragraph\" "
        "xmlns:hs=\"http://www.hancom.co.kr/hwpml/2011/section\" "
        "xmlns:hc=\"http://www.hancom.co.kr/hwpml/2011/core\" "
        "xmlns:hh=\"http://www.hancom.co.kr/hwpml/2011/head\" "
        "xmlns:hhs=\"http://www.hancom.co.kr/hwpml/2011/history\" "
        "xmlns:hm=\"http://www.hancom.co.kr/hwpml/2011/master-page\" "
        "xmlns:hpf=\"http://www.hancom.co.kr/schema/2011/hpf\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
        "xmlns:opf=\"http://www.idpf.org/2007/opf/\" "
        "xmlns:ooxmlchart=\"http://www.hancom.co.kr/hwpml/2016/ooxmlchart\" "
        "xmlns:hwpunitchar=\"http://www.hancom.co.kr/hwpml/2016/HwpUnitChar\" "
        "xmlns:epub=\"http://www.idpf.org/2007/ops\" "
        "xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" "
        "version=\"1.4\" secCnt=\"1\">\n"
        "  <hh:beginNum page=\"1\" footnote=\"1\" endnote=\"1\" pic=\"1\" tbl=\"1\" equation=\"1\"/>\n"
        "  <hh:refList>\n"
        "    <hh:fontfaces itemCnt=\"7\">\n");

    xml += fontFaceGroup(QStringLiteral("HANGUL"), hangulFont, titleHangulFont);
    xml += fontFaceGroup(QStringLiteral("LATIN"), latinFont, titleLatinFont);
    xml += fontFaceGroup(QStringLiteral("HANJA"), hangulFont, titleHangulFont);
    xml += fontFaceGroup(QStringLiteral("JAPANESE"), hangulFont, titleHangulFont);
    xml += fontFaceGroup(QStringLiteral("OTHER"), latinFont, titleLatinFont);
    xml += fontFaceGroup(QStringLiteral("SYMBOL"), hangulFont, titleHangulFont);
    xml += fontFaceGroup(QStringLiteral("USER"), hangulFont, titleHangulFont);

    xml += QStringLiteral(
        "    </hh:fontfaces>\n"
        "    <hh:borderFills itemCnt=\"3\">\n"
        "      <hh:borderFill id=\"1\" threeD=\"0\" shadow=\"0\" centerLine=\"NONE\" breakCellSeparateLine=\"0\">\n"
        "        <hh:slash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:backSlash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:leftBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:rightBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:topBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:bottomBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:diagonal type=\"SOLID\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "      </hh:borderFill>\n"
        "      <hh:borderFill id=\"2\" threeD=\"0\" shadow=\"0\" centerLine=\"NONE\" breakCellSeparateLine=\"0\">\n"
        "        <hh:slash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:backSlash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:leftBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:rightBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:topBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:bottomBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:diagonal type=\"SOLID\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hc:fillBrush>\n"
        "          <hc:winBrush faceColor=\"none\" hatchColor=\"#999999\" alpha=\"0\"/>\n"
        "        </hc:fillBrush>\n"
        "      </hh:borderFill>\n"
        "      <hh:borderFill id=\"3\" threeD=\"0\" shadow=\"0\" centerLine=\"NONE\" breakCellSeparateLine=\"0\">\n"
        "        <hh:slash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:backSlash type=\"NONE\" Crooked=\"0\" isCounter=\"0\"/>\n"
        "        <hh:leftBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:rightBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:topBorder type=\"NONE\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "        <hh:bottomBorder type=\"SOLID\" width=\"0.15 mm\" color=\"#B0B0B0\"/>\n"
        "        <hh:diagonal type=\"SOLID\" width=\"0.1 mm\" color=\"#000000\"/>\n"
        "      </hh:borderFill>\n"
        "    </hh:borderFills>\n"
        "    <hh:charProperties itemCnt=\"7\">\n");

    xml += buildCharPrXml(CharBody, ptToHwp(actionBox.fontPt), false, false, QStringLiteral("#000000"));
    xml += buildCharPrXml(CharScene, ptToHwp(sceneBox.fontPt), sceneBox.bold, false, QStringLiteral("#000000"));
    xml += buildCharPrXml(CharCharacter, ptToHwp(charBox.fontPt), charBox.bold, false, QStringLiteral("#000000"));
    xml += buildCharPrXml(CharParen, ptToHwp(parenBox.fontPt), false, parenBox.italic, QStringLiteral("#444444"));
    xml += buildCharPrXml(CharTransition, ptToHwp(transBox.fontPt), transBox.bold, false, QStringLiteral("#000000"));
    xml += buildCharPrXml(CharTitleMain, ptToHwp(24.0), true, false, QStringLiteral("#000000"), 1);
    xml += buildCharPrXml(CharTitleMeta, ptToHwp(11.0), false, false, QStringLiteral("#333333"), 1);

    const int koreanDlgTab100 = ptToHwp(dlgBox.leftPt);
    const int koreanDlgTab200 = koreanDlgTab100 * 2;
    xml += QStringLiteral(
               "    </hh:charProperties>\n"
               "    <hh:tabProperties itemCnt=\"2\">\n"
               "      <hh:tabPr id=\"0\" autoTabLeft=\"0\" autoTabRight=\"0\"/>\n"
               "      <hh:tabPr id=\"1\" autoTabLeft=\"0\" autoTabRight=\"0\">\n"
               "        <hp:switch>\n"
               "          <hp:case hp:required-namespace=\"http://www.hancom.co.kr/hwpml/2016/HwpUnitChar\">\n"
               "            <hh:tabItem pos=\"%1\" type=\"LEFT\" leader=\"NONE\" unit=\"HWPUNIT\"/>\n"
               "          </hp:case>\n"
               "          <hp:default>\n"
               "            <hh:tabItem pos=\"%2\" type=\"LEFT\" leader=\"NONE\"/>\n"
               "          </hp:default>\n"
               "        </hp:switch>\n"
               "      </hh:tabPr>\n"
               "    </hh:tabProperties>\n"
               "    <hh:numberings itemCnt=\"1\">\n"
               "      <hh:numbering id=\"1\" start=\"0\">\n"
               "        <hh:paraHead start=\"1\" level=\"1\" align=\"LEFT\" useInstWidth=\"1\" autoIndent=\"1\" "
               "widthAdjust=\"0\" textOffsetType=\"PERCENT\" textOffset=\"50\" numFormat=\"DIGIT\" charPrIDRef=\"4294967295\" "
               "checkable=\"0\">^1.</hh:paraHead>\n"
               "      </hh:numbering>\n"
               "    </hh:numberings>\n"
               "    <hh:paraProperties itemCnt=\"10\">\n")
               .arg(koreanDlgTab100)
               .arg(koreanDlgTab200);

    auto rightMargin = [&](const ScreenplayPrinter::BlockBox &b) {
        return std::max(0.0, bodyW - (b.leftPt + b.widthPt));
    };
    auto linePct = [korean](double factor) {
        if (korean)
            return 160;
        return std::clamp(static_cast<int>(std::llround(factor * 100.0)), 110, 220);
    };

    xml += buildParaPrXml(ParaAction, QStringLiteral("LEFT"), actionBox.leftPt, rightMargin(actionBox),
                          actionBox.spaceBeforePt, 0.0, linePct(actionBox.lineHeight), 2, false);
    xml += buildParaPrXml(ParaScene, QStringLiteral("LEFT"), sceneBox.leftPt, rightMargin(sceneBox),
                          sceneBox.spaceBeforePt, korean ? 4.0 : 0.0, linePct(sceneBox.lineHeight),
                          korean ? 3 : 2, true);
    xml += buildParaPrXml(ParaCharacter, QStringLiteral("LEFT"), charBox.leftPt, rightMargin(charBox),
                          charBox.spaceBeforePt, 0.0, linePct(charBox.lineHeight), 2, true);
    xml += buildParaPrXml(ParaParen, QStringLiteral("LEFT"), parenBox.leftPt, rightMargin(parenBox),
                          korean ? 2.0 : 0.0, 0.0, linePct(parenBox.lineHeight), 2, true);
    xml += buildParaPrXml(ParaDialogue, QStringLiteral("LEFT"), dlgBox.leftPt, rightMargin(dlgBox),
                          korean ? 2.0 : 0.0, 0.0, linePct(dlgBox.lineHeight), 2, false);
    xml += buildParaPrXml(ParaTransition, QStringLiteral("RIGHT"), transBox.leftPt, rightMargin(transBox),
                          transBox.spaceBeforePt, 0.0, linePct(transBox.lineHeight), 2, false);
    const int titleLinePct = korean ? 160 : 150;
    xml += buildParaPrXml(ParaTitleCenter, QStringLiteral("CENTER"), 0.0, 0.0, 180.0, 16.0, titleLinePct, 2, false);
    xml += buildParaPrXml(ParaTitleMeta, QStringLiteral("CENTER"), 0.0, 0.0, 8.0, 0.0, titleLinePct, 2, false);
    xml += buildParaPrXml(ParaTitleContact, QStringLiteral("LEFT"), 0.0, 0.0, 140.0, 0.0, korean ? 160 : 145, 2, false);
    // In Hancom HWPX, negative `intent` (내어쓰기) indents lines 2+ from `left`,
    // while keeping line 1 at `left`. Use left=0 + intent=-104pt so Character
    // sits flush left at 0pt and wrapped dialogue lines align cleanly at 104pt.
    xml += buildParaPrXml(ParaKoreanPaired, QStringLiteral("LEFT"), 0.0, rightMargin(dlgBox),
                          8.0, 0.0, linePct(dlgBox.lineHeight), 2, false, -dlgBox.leftPt, 1);

    xml += QStringLiteral(
        "    </hh:paraProperties>\n"
        "    <hh:styles itemCnt=\"1\">\n"
        "      <hh:style id=\"0\" type=\"PARA\" name=\"바탕글\" engName=\"Normal\" paraPrIDRef=\"0\" "
        "charPrIDRef=\"0\" nextStyleIDRef=\"0\" langID=\"1042\" lockForm=\"0\"/>\n"
        "    </hh:styles>\n"
        "  </hh:refList>\n"
        "  <hh:compatibleDocument targetProgram=\"HWP201X\">\n"
        "    <hh:layoutCompatibility/>\n"
        "  </hh:compatibleDocument>\n"
        "  <hh:docOption>\n"
        "    <hh:linkinfo path=\"\" pageInherit=\"0\" footnoteInherit=\"0\"/>\n"
        "  </hh:docOption>\n"
        "  <hh:trackchageConfig flags=\"56\"/>\n"
        "</hh:head>\n");

    return xml;
}

QString buildSection0Xml(const Screenplay::Document &doc, ScreenplayPrinter::PageNumberOptions pageNumOpts,
                         QString *previewTextOut) {
    const bool korean = (doc.format == Screenplay::FormatStyle::Korean);
    const auto metrics = ScreenplayPrinter::pageMetricsFor(doc.format);
    const int pageW = ptToHwp(metrics.pagePt.width());
    const int pageH = ptToHwp(metrics.pagePt.height());
    const int marginL = ptToHwp(metrics.leftPt);
    const int marginR = ptToHwp(metrics.rightPt);
    const int marginT = ptToHwp(metrics.topPt);
    const int marginB = ptToHwp(metrics.bottomPt);
    const int headerH = ptToHwp(28.0);
    const int footerH = ptToHwp(28.0);

    const QString pageNumPos = (pageNumOpts.position == ScreenplayPrinter::PageNumberPosition::Top)
                                 ? QStringLiteral("TOP_RIGHT")
                                 : QStringLiteral("BOTTOM_CENTER");
    const QString pageNumSideChar = (pageNumOpts.position == ScreenplayPrinter::PageNumberPosition::Bottom)
                                      ? QStringLiteral("-")
                                      : QString();

    const bool hasTitlePage = !doc.titlePage.isEmpty();
    const bool hasSynopsis = !doc.synopsis.isEmpty();
    const bool hasFrontMatter = hasTitlePage || hasSynopsis;
    const bool hideDocPage1 = hasFrontMatter || !pageNumOpts.startFromFirstPage;
    const QString pageNumCtrlXml = QStringLiteral(
                                       "      <hp:ctrl>\n"
                                       "        <hp:pageNum pos=\"%1\" formatType=\"DIGIT\" sideChar=\"%2\"/>\n"
                                       "      </hp:ctrl>\n")
                                       .arg(pageNumPos, xmlEscape(pageNumSideChar));
    const QString pageHidingCtrlXml = QStringLiteral(
        "      <hp:ctrl>\n"
        "        <hp:pageHiding hideHeader=\"0\" hideFooter=\"0\" hideMasterPage=\"0\" "
        "hideBorder=\"0\" hideFill=\"0\" hidePageNum=\"1\"/>\n"
        "      </hp:ctrl>\n");
    const QString newPageNumCtrlXml = QStringLiteral(
        "      <hp:ctrl>\n"
        "        <hp:newNum num=\"1\" numType=\"PAGE\"/>\n"
        "      </hp:ctrl>\n");

    QString secPrXml = QStringLiteral(
        "      <hp:secPr id=\"\" textDirection=\"HORIZONTAL\" spaceColumns=\"1134\" tabStop=\"8000\" "
        "tabStopVal=\"4000\" tabStopUnit=\"HWPUNIT\" outlineShapeIDRef=\"1\" memoShapeIDRef=\"0\" "
        "textVerticalWidthHead=\"0\" masterPageCnt=\"0\">\n"
        "        <hp:grid lineGrid=\"0\" charGrid=\"0\" wonggojiFormat=\"0\"/>\n"
        "        <hp:startNum pageStartsOn=\"BOTH\" page=\"0\" pic=\"0\" tbl=\"0\" equation=\"0\"/>\n"
        "        <hp:visibility hideFirstHeader=\"0\" hideFirstFooter=\"0\" hideFirstMasterPage=\"0\" "
        "border=\"SHOW_ALL\" fill=\"SHOW_ALL\" hideFirstPageNum=\"%1\" hideFirstEmptyLine=\"0\" showLineNumber=\"0\"/>\n"
        "        <hp:lineNumberShape restartType=\"0\" countBy=\"0\" distance=\"0\" startNumber=\"0\"/>\n"
        "        <hp:pagePr landscape=\"WIDELY\" width=\"%2\" height=\"%3\" gutterType=\"LEFT_ONLY\">\n"
        "          <hp:margin header=\"%4\" footer=\"%5\" gutter=\"0\" left=\"%6\" right=\"%7\" top=\"%8\" bottom=\"%9\"/>\n"
        "        </hp:pagePr>\n"
        "        <hp:footNotePr>\n"
        "          <hp:autoNumFormat type=\"DIGIT\" userChar=\"\" prefixChar=\"\" suffixChar=\")\" supscript=\"0\"/>\n"
        "          <hp:noteLine length=\"-1\" type=\"SOLID\" width=\"0.12 mm\" color=\"#000000\"/>\n"
        "          <hp:noteSpacing betweenNotes=\"283\" belowLine=\"567\" aboveLine=\"850\"/>\n"
        "          <hp:numbering type=\"CONTINUOUS\" newNum=\"1\"/>\n"
        "          <hp:placement place=\"EACH_COLUMN\" beneathText=\"0\"/>\n"
        "        </hp:footNotePr>\n"
        "        <hp:endNotePr>\n"
        "          <hp:autoNumFormat type=\"DIGIT\" userChar=\"\" prefixChar=\"\" suffixChar=\")\" supscript=\"0\"/>\n"
        "          <hp:noteLine length=\"14692344\" type=\"SOLID\" width=\"0.12 mm\" color=\"#000000\"/>\n"
        "          <hp:noteSpacing betweenNotes=\"0\" belowLine=\"567\" aboveLine=\"850\"/>\n"
        "          <hp:numbering type=\"CONTINUOUS\" newNum=\"1\"/>\n"
        "          <hp:placement place=\"END_OF_DOCUMENT\" beneathText=\"0\"/>\n"
        "        </hp:endNotePr>\n"
        "        <hp:pageBorderFill type=\"BOTH\" borderFillIDRef=\"1\" textBorder=\"PAPER\" headerInside=\"0\" "
        "footerInside=\"0\" fillArea=\"PAPER\">\n"
        "          <hp:offset left=\"1417\" right=\"1417\" top=\"1417\" bottom=\"1417\"/>\n"
        "        </hp:pageBorderFill>\n"
        "      </hp:secPr>\n"
        "      <hp:ctrl>\n"
        "        <hp:colPr id=\"\" type=\"NEWSPAPER\" layout=\"LEFT\" colCount=\"1\" sameSz=\"1\" sameGap=\"0\"/>\n"
        "      </hp:ctrl>\n")
                                 .arg(hideDocPage1 ? 1 : 0)
                                 .arg(pageW)
                                 .arg(pageH)
                                 .arg(headerH)
                                 .arg(footerH)
                                 .arg(marginL)
                                 .arg(marginR)
                                 .arg(marginT)
                                 .arg(marginB);
    if (hasFrontMatter) {
        secPrXml += pageHidingCtrlXml;
    } else {
        secPrXml += pageNumCtrlXml;
        if (!pageNumOpts.startFromFirstPage)
            secPrXml += pageHidingCtrlXml;
    }

    QString bodyStartCtrlXml;
    if (hasFrontMatter) {
        bodyStartCtrlXml = newPageNumCtrlXml + pageNumCtrlXml;
        if (!pageNumOpts.startFromFirstPage)
            bodyStartCtrlXml += pageHidingCtrlXml;
    }

    QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
        "<hs:sec xmlns:ha=\"http://www.hancom.co.kr/hwpml/2011/app\" "
        "xmlns:hp=\"http://www.hancom.co.kr/hwpml/2011/paragraph\" "
        "xmlns:hp10=\"http://www.hancom.co.kr/hwpml/2016/paragraph\" "
        "xmlns:hs=\"http://www.hancom.co.kr/hwpml/2011/section\" "
        "xmlns:hc=\"http://www.hancom.co.kr/hwpml/2011/core\" "
        "xmlns:hh=\"http://www.hancom.co.kr/hwpml/2011/head\" "
        "xmlns:hhs=\"http://www.hancom.co.kr/hwpml/2011/history\" "
        "xmlns:hm=\"http://www.hancom.co.kr/hwpml/2011/master-page\" "
        "xmlns:hpf=\"http://www.hancom.co.kr/schema/2011/hpf\" "
        "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
        "xmlns:opf=\"http://www.idpf.org/2007/opf/\" "
        "xmlns:ooxmlchart=\"http://www.hancom.co.kr/hwpml/2016/ooxmlchart\" "
        "xmlns:hwpunitchar=\"http://www.hancom.co.kr/hwpml/2016/HwpUnitChar\" "
        "xmlns:epub=\"http://www.idpf.org/2007/ops\" "
        "xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\">\n");

    QStringList previewLines;
    quint32 paraId = 1;
    bool firstPara = true;

    auto appendParagraph = [&](int paraPrId, int charPrId, const QString &text, bool pageBreak = false,
                               const QString &extraCtrlXml = {}) {
        const QStringList lines = text.split('\n');
        for (int li = 0; li < lines.size(); ++li) {
            const bool isFirstOverall = firstPara;
            firstPara = false;
            const bool brk = (li == 0) && pageBreak && !isFirstOverall;

            xml += QStringLiteral("  <hp:p id=\"%1\" paraPrIDRef=\"%2\" styleIDRef=\"0\" pageBreak=\"%3\" "
                                  "columnBreak=\"0\" merged=\"0\">\n")
                       .arg(paraId++)
                       .arg(paraPrId)
                       .arg(brk ? 1 : 0);
            xml += QStringLiteral("    <hp:run charPrIDRef=\"%1\">\n").arg(charPrId);
            if (isFirstOverall)
                xml += secPrXml;
            if (li == 0 && !extraCtrlXml.isEmpty())
                xml += extraCtrlXml;
            xml += QStringLiteral("      <hp:t>%1</hp:t>\n").arg(xmlEscape(lines[li]));
            xml += QStringLiteral("    </hp:run>\n");
            xml += QStringLiteral("  </hp:p>\n");

            if (!lines[li].trimmed().isEmpty())
                previewLines << lines[li];
        }
    };

    bool needBodyPageBreak = false;
    if (!doc.titlePage.isEmpty()) {
        const QString titleText = doc.titlePage.title.trimmed();
        if (!titleText.isEmpty())
            appendParagraph(ParaTitleCenter, CharTitleMain, titleText, false);
        if (!doc.titlePage.credit.trimmed().isEmpty())
            appendParagraph(ParaTitleMeta, CharTitleMeta, doc.titlePage.credit.trimmed(), false);
        if (!doc.titlePage.author.trimmed().isEmpty())
            appendParagraph(ParaTitleMeta, CharTitleMeta, doc.titlePage.author.trimmed(), false);
        if (!doc.titlePage.draftDate.trimmed().isEmpty())
            appendParagraph(ParaTitleMeta, CharTitleMeta, doc.titlePage.draftDate.trimmed(), false);
        if (!doc.titlePage.contact.trimmed().isEmpty())
            appendParagraph(ParaTitleContact, CharTitleMeta, doc.titlePage.contact.trimmed(), false);
        needBodyPageBreak = !firstPara;
    }

    const int koreanDlgTabW = ptToHwp(ScreenplayPrinter::blockBoxFor(
                                          doc.format, Screenplay::BlockType::Dialogue,
                                          ScreenplayPrinter::defaultFontPtFor(doc.format))
                                          .leftPt);

    struct InlineRun {
        int charPrId = CharBody;
        QString text;
        bool trailingTab = false;
    };

    auto appendRichParagraph = [&](int paraPrId, const QVector<InlineRun> &runs, bool pageBreak = false,
                                   const QString &extraCtrlXml = {}) {
        const bool isFirstOverall = firstPara;
        firstPara = false;
        const bool brk = pageBreak && !isFirstOverall;

        xml += QStringLiteral("  <hp:p id=\"%1\" paraPrIDRef=\"%2\" styleIDRef=\"0\" pageBreak=\"%3\" "
                              "columnBreak=\"0\" merged=\"0\">\n")
                   .arg(paraId++)
                   .arg(paraPrId)
                   .arg(brk ? 1 : 0);

        QString previewLine;
        for (int ri = 0; ri < runs.size(); ++ri) {
            const auto &r = runs[ri];
            xml += QStringLiteral("    <hp:run charPrIDRef=\"%1\">\n").arg(r.charPrId);
            if (isFirstOverall && ri == 0)
                xml += secPrXml;
            if (ri == 0 && !extraCtrlXml.isEmpty())
                xml += extraCtrlXml;
            if (r.trailingTab) {
                xml += QStringLiteral("      <hp:t>%1<hp:tab width=\"%2\" leader=\"0\" type=\"0\"/></hp:t>\n")
                           .arg(xmlEscape(r.text))
                           .arg(koreanDlgTabW);
                previewLine += r.text + QStringLiteral("  ");
            } else {
                xml += QStringLiteral("      <hp:t>%1</hp:t>\n").arg(xmlEscape(r.text));
                previewLine += r.text;
            }
            xml += QStringLiteral("    </hp:run>\n");
        }
        xml += QStringLiteral("  </hp:p>\n");
        if (!previewLine.trimmed().isEmpty())
            previewLines << previewLine;
    };

    if (hasSynopsis) {
        const bool brkFromTitle = needBodyPageBreak;
        appendParagraph(ParaTitleCenter, CharTitleMain, QStringLiteral("시놉시스"), brkFromTitle,
                        brkFromTitle ? pageHidingCtrlXml : QString());
        const QString plotTrimmed = doc.synopsis.plot.trimmed();
        if (!plotTrimmed.isEmpty()) {
            appendParagraph(ParaScene, CharScene, QStringLiteral("줄거리"), false);
            appendParagraph(ParaAction, CharBody, plotTrimmed, false);
        }
        QVector<Screenplay::CharacterProfile> nonEmptyChars;
        for (const auto &c : doc.synopsis.characters) {
            if (!c.isEmpty())
                nonEmptyChars.push_back(c);
        }
        if (!nonEmptyChars.isEmpty()) {
            appendParagraph(ParaScene, CharScene, QStringLiteral("등장인물"), false);
            for (const auto &c : nonEmptyChars) {
                const QString name = c.name.trimmed();
                const QString role = c.role.trimmed();
                const QString bio = c.bio.trimmed();
                if (korean && !name.isEmpty()) {
                    const QString rightText = (!role.isEmpty() && !bio.isEmpty())
                                                ? (role + QStringLiteral("\n") + bio)
                                                : (!role.isEmpty() ? role : bio);
                    const QStringList rightLines = rightText.split('\n');
                    QVector<InlineRun> firstRuns;
                    firstRuns.push_back({CharCharacter, name, true});
                    if (!rightLines.isEmpty() && !rightLines.first().isEmpty())
                        firstRuns.push_back({(!role.isEmpty()) ? CharCharacter : CharBody, rightLines.first(), false});
                    appendRichParagraph(ParaKoreanPaired, firstRuns, false);
                    for (int ri = 1; ri < rightLines.size(); ++ri) {
                        if (rightLines[ri].trimmed().isEmpty())
                            continue;
                        QVector<InlineRun> contRuns;
                        contRuns.push_back({CharBody, QString(), true});
                        contRuns.push_back({CharBody, rightLines[ri], false});
                        appendRichParagraph(ParaKoreanPaired, contRuns, false);
                    }
                } else {
                    QString header;
                    if (!name.isEmpty() && !role.isEmpty())
                        header = (korean ? name : name.toUpper()) + QStringLiteral(" (") + role + QStringLiteral(")");
                    else if (!name.isEmpty())
                        header = korean ? name : name.toUpper();
                    else if (!role.isEmpty())
                        header = role;
                    if (!header.isEmpty())
                        appendParagraph(ParaAction, CharCharacter, header, false);
                    if (!bio.isEmpty())
                        appendParagraph(ParaAction, CharBody, bio, false);
                }
            }
        }
        needBodyPageBreak = !firstPara;
    }

    auto normalizeParen = [](const QString &raw) {
        QString p = raw.trimmed();
        if (p.isEmpty())
            return p;
        if (!p.startsWith('('))
            p.prepend('(');
        if (!p.endsWith(')'))
            p.append(')');
        return p;
    };

    int sceneNum = 0;
    bool bodyEmitted = false;
    const auto &blocks = doc.blocks;
    for (int i = 0; i < blocks.size(); ++i) {
        const auto &block = blocks[i];
        const QString trimmed = block.text.trimmed();
        if (trimmed.isEmpty())
            continue;

        const bool brk = needBodyPageBreak && !bodyEmitted;
        const QString startCtrl = brk ? bodyStartCtrlXml : QString();
        bodyEmitted = true;

        // Match Korean PDF layout 1:1: Character in the left column (tab stop at
        // 104pt with hanging indent), followed inline by optional italic
        // parenthetical + space + dialogue on the very same line.
        if (korean && block.type == Screenplay::BlockType::Character) {
            QString parenBody;
            QString dlgBody;
            int j = i + 1;
            while (j < blocks.size()) {
                const auto nextType = blocks[j].type;
                if (nextType == Screenplay::BlockType::Parenthetical) {
                    const QString p = normalizeParen(blocks[j].text);
                    if (!p.isEmpty())
                        parenBody += parenBody.isEmpty() ? p : QStringLiteral(" ") + p;
                    ++j;
                } else if (nextType == Screenplay::BlockType::Dialogue) {
                    const QString d = blocks[j].text.trimmed();
                    if (!d.isEmpty())
                        dlgBody = d;
                    ++j;
                    break;
                } else {
                    break;
                }
            }
            if (j > i + 1) {
                const QStringList dlgLines = dlgBody.isEmpty() ? QStringList{} : dlgBody.split('\n');
                QVector<InlineRun> firstLineRuns;
                firstLineRuns.push_back({CharCharacter, trimmed, true});
                if (!parenBody.isEmpty()) {
                    firstLineRuns.push_back({CharParen, parenBody, false});
                    if (!dlgLines.isEmpty() && !dlgLines.first().isEmpty())
                        firstLineRuns.push_back({CharBody, QStringLiteral(" ") + dlgLines.first(), false});
                } else if (!dlgLines.isEmpty()) {
                    firstLineRuns.push_back({CharBody, dlgLines.first(), false});
                }
                appendRichParagraph(ParaKoreanPaired, firstLineRuns, brk, startCtrl);

                for (int li = 1; li < dlgLines.size(); ++li)
                    appendParagraph(ParaDialogue, CharBody, dlgLines[li], false);

                i = j - 1;
                continue;
            }
        }

        switch (block.type) {
        case Screenplay::BlockType::SceneHeading: {
            ++sceneNum;
            QString text = Screenplay::formatDisplayHeading(trimmed, sceneNum, doc.format);
            if (!korean)
                text = QStringLiteral("%1   %2").arg(sceneNum).arg(text);
            appendParagraph(ParaScene, CharScene, text, brk, startCtrl);
            break;
        }
        case Screenplay::BlockType::Action:
            appendParagraph(ParaAction, CharBody, trimmed, brk, startCtrl);
            break;
        case Screenplay::BlockType::Character:
            appendParagraph(ParaCharacter, CharCharacter, korean ? trimmed : trimmed.toUpper(), brk, startCtrl);
            break;
        case Screenplay::BlockType::Parenthetical: {
            appendParagraph(ParaParen, CharParen, normalizeParen(trimmed), brk, startCtrl);
            break;
        }
        case Screenplay::BlockType::Dialogue:
            appendParagraph(ParaDialogue, CharBody, trimmed, brk, startCtrl);
            break;
        case Screenplay::BlockType::Transition:
            appendParagraph(ParaTransition, CharTransition, korean ? trimmed : trimmed.toUpper(), brk, startCtrl);
            break;
        }
    }

    if (firstPara)
        appendParagraph(ParaAction, CharBody, QString(), false);

    xml += QStringLiteral("</hs:sec>\n");
    if (previewTextOut)
        *previewTextOut = previewLines.join('\n');
    return xml;
}

QString buildContentHpfXml(const Screenplay::Document &doc) {
    const QString title = doc.titlePage.title.trimmed().isEmpty()
                            ? QStringLiteral("KongMovie Screenplay")
                            : doc.titlePage.title.trimmed();
    return QStringLiteral(
               "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
               "<opf:package xmlns:ha=\"http://www.hancom.co.kr/hwpml/2011/app\" "
               "xmlns:hp=\"http://www.hancom.co.kr/hwpml/2011/paragraph\" "
               "xmlns:hp10=\"http://www.hancom.co.kr/hwpml/2016/paragraph\" "
               "xmlns:hs=\"http://www.hancom.co.kr/hwpml/2011/section\" "
               "xmlns:hc=\"http://www.hancom.co.kr/hwpml/2011/core\" "
               "xmlns:hh=\"http://www.hancom.co.kr/hwpml/2011/head\" "
               "xmlns:hhs=\"http://www.hancom.co.kr/hwpml/2011/history\" "
               "xmlns:hm=\"http://www.hancom.co.kr/hwpml/2011/master-page\" "
               "xmlns:hpf=\"http://www.hancom.co.kr/schema/2011/hpf\" "
               "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
               "xmlns:opf=\"http://www.idpf.org/2007/opf/\" "
               "xmlns:ooxmlchart=\"http://www.hancom.co.kr/hwpml/2016/ooxmlchart\" "
               "xmlns:hwpunitchar=\"http://www.hancom.co.kr/hwpml/2016/HwpUnitChar\" "
               "xmlns:epub=\"http://www.idpf.org/2007/ops\" "
               "xmlns:config=\"urn:oasis:names:tc:opendocument:xmlns:config:1.0\" "
               "version=\"\" unique-identifier=\"\" id=\"\">\n"
               "  <opf:metadata>\n"
               "    <opf:title>%1</opf:title>\n"
               "    <opf:language>ko</opf:language>\n"
               "  </opf:metadata>\n"
               "  <opf:manifest>\n"
               "    <opf:item id=\"header\" href=\"Contents/header.xml\" media-type=\"application/xml\"/>\n"
               "    <opf:item id=\"section0\" href=\"Contents/section0.xml\" media-type=\"application/xml\"/>\n"
               "  </opf:manifest>\n"
               "  <opf:spine>\n"
               "    <opf:itemref idref=\"header\" linear=\"yes\"/>\n"
               "    <opf:itemref idref=\"section0\" linear=\"yes\"/>\n"
               "  </opf:spine>\n"
               "</opf:package>\n")
        .arg(xmlEscape(title));
}

} // namespace

bool exportHwpx(const Screenplay::Document &doc, const QString &filePath, QString *errorOut,
                double baseFontPt, ScreenplayPrinter::PageNumberOptions pageNumOpts) {
    if (filePath.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Empty output path");
        return false;
    }

    QString previewText;
    const QString headerXml = buildHeaderXml(doc, baseFontPt);
    const QString section0Xml = buildSection0Xml(doc, pageNumOpts, &previewText);
    const QString contentHpf = buildContentHpfXml(doc);

    const QByteArray versionXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
        "<hv:HCFVersion xmlns:hv=\"http://www.hancom.co.kr/hwpml/2011/version\" "
        "tagetApplication=\"WORDPROCESSOR\" major=\"5\" minor=\"0\" micro=\"5\" buildNumber=\"0\" "
        "os=\"1\" xmlVersion=\"1.4\" application=\"KongMovie\" appVersion=\"1.0.0\"/>\n";

    const QByteArray containerXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
        "<ocf:container xmlns:ocf=\"urn:oasis:names:tc:opendocument:xmlns:container\" "
        "xmlns:hpf=\"http://www.hancom.co.kr/schema/2011/hpf\">\n"
        "  <ocf:rootfiles>\n"
        "    <ocf:rootfile full-path=\"Contents/content.hpf\" media-type=\"application/hwpml-package+xml\"/>\n"
        "    <ocf:rootfile full-path=\"Preview/PrvText.txt\" media-type=\"text/plain\"/>\n"
        "  </ocf:rootfiles>\n"
        "</ocf:container>\n";

    const QByteArray manifestXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n"
        "<odf:manifest xmlns:odf=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\"/>\n";

    // KS X 6101 requires `mimetype` to be the very first entry, stored uncompressed.
    const QVector<ZipEntry> entries{
        {"mimetype", QByteArray("application/hwp+zip"), false},
        {"version.xml", versionXml, true},
        {"META-INF/container.xml", containerXml, true},
        {"META-INF/manifest.xml", manifestXml, true},
        {"Contents/header.xml", headerXml.toUtf8(), true},
        {"Contents/section0.xml", section0Xml.toUtf8(), true},
        {"Contents/content.hpf", contentHpf.toUtf8(), true},
        {"Preview/PrvText.txt", previewText.toUtf8(), true},
    };

    const QByteArray archive = buildZipArchive(entries);

    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    if (file.write(archive) != archive.size() || !file.commit()) {
        if (errorOut)
            *errorOut = file.errorString();
        return false;
    }
    return true;
}

} // namespace HwpxExporter
