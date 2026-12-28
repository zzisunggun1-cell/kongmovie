#pragma once

#include "screenplay.h"
#include "screenplayprinter.h"

#include <QString>

namespace HwpxExporter {

// Exports the screenplay to a KS X 6101 standard Hangul (.hwpx) archive that
// opens natively in Hancom Office Hangul (2014 and later) with A4 margins,
// title page, scene headings, indentation, transitions, and page numbers.
bool exportHwpx(const Screenplay::Document &doc, const QString &filePath, QString *errorOut = nullptr,
                double baseFontPt = 0.0, ScreenplayPrinter::PageNumberOptions pageNumOpts = {});

} // namespace HwpxExporter
