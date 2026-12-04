#include "controller.h"
#include <hn/editor/smart_formatter.h>
#include <utility>

namespace hn::app {

void AppController::applySmartFormattingToSessions() {
    for (auto *session : std::as_const(m_sessions))
        session->editor()->setSmartFormatting(m_settings.smartFormatting, m_smartFormattingGeneration);
}

void AppController::acceptSmartFormattingFeedback(hn::theme::SmartContext context, hn::theme::SmartStyle style,
                                                hn::theme::SmartFeedback feedback, hn::theme::SmartMode originMode,
                                                quint64 generation) {
    using hn::theme::SmartMode;
    if (generation != m_smartFormattingGeneration ||
        (originMode != SmartMode::Personalized && originMode != SmartMode::Explore) ||
        (m_settings.smartFormatting.mode != SmartMode::Personalized && m_settings.smartFormatting.mode != SmartMode::Explore)) return;
    auto next = m_settings;
    hn::editor::observeFeedback(next.smartFormatting, context, style, feedback);
    if (next.smartFormatting != m_settings.smartFormatting) applySettings(next, prefs());
}

void AppController::resetSmartFormattingPreferences() {
    auto next = m_settings;
    next.smartFormatting.scores.fill(0);
    next.smartFormatting.seenStyles.fill(false);
    next.smartFormatting.observations = 0;
    ++m_smartFormattingGeneration;
    applySettings(next, prefs());
    applySmartFormattingToSessions();
    emit smartFormattingChanged();
}

} // namespace hn::app
