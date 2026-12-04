#pragma once

#include <hn/theme/smart_format.h>
#include <QStringList>
#include <optional>

namespace hn::editor {

struct Recognition {
    hn::theme::SmartContext context = hn::theme::SmartContext::Section;
    int startLine = 0;
    int lineCount = 0;
    int inlinePrefixLength = -1;
};

// Reads only transient plain lines and never stores or returns their text.
std::optional<Recognition> recognizePlainLines(const QStringList &lines);

// Selects a compatible, non-prohibited style. None means no formatting proposal.
hn::theme::SmartStyle chooseStyle(const hn::theme::SmartFormatting &settings,
                                  const Recognition &recognition,
                                  quint8 eligibleOpportunity = 0);

// Applies explicit Keep/Undo/manual feedback to bounded aggregate preference state.
void observeFeedback(hn::theme::SmartFormatting &settings,
                     hn::theme::SmartContext context,
                     hn::theme::SmartStyle style,
                     hn::theme::SmartFeedback feedback);

} // namespace hn::editor
