#pragma once

#include "pdf.hpp"

namespace fw3::text {

enum class PdfOcrStatus { none, recognizing, unavailable, empty, failed };

// Runs off the UI thread and initializes WinRT for this call.
PdfOcrStatus recognize_pdf_page(const PdfDocument& pdf, uint32_t page, std::vector<PdfCharacter>& characters);

} // namespace fw3::text
