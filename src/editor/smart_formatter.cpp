#include <hn/editor/smart_formatter.h>

#include <algorithm>
#include <QRegularExpression>

namespace hn::editor {
namespace {
using namespace hn::theme;
constexpr int contextCount = 6;
constexpr int styleCount = 13;

QString cleanLine(const QString &line) { return line.trimmed(); }

bool isPlain(const QString &line) {
    if (line.contains(QChar::Null)) return false;
    const auto s = line.trimmed();
    if (s.isEmpty()) return false;
    if (s.startsWith(QLatin1Char('#')) || s.startsWith(QLatin1Char('>')) || s.startsWith(QLatin1Char('-')) ||
        s.startsWith(QLatin1Char('*')) || s.startsWith(QLatin1Char('+')) || s.startsWith(QLatin1Char('`')) ||
        s.startsWith(QLatin1Char('[')) || s.startsWith(QLatin1Char('!'))) return false;
    if (s.contains(QStringLiteral("**")) || s.contains(QStringLiteral("__")) || s.contains(QStringLiteral("~~")) ||
        s.contains(QStringLiteral("[[")) || s.contains(QStringLiteral("![")) || s.contains(QStringLiteral("$$"))) return false;
    return true;
}

bool cueTitle(QString title, const QStringList &words) {
    title = title.trimmed();
    if (title.endsWith(QLatin1Char(':'))) title.chop(1);
    title = title.trimmed().toCaseFolded();
    for (QString word : words) {
        if (word.endsWith(QLatin1Char(':'))) word.chop(1);
        if (title == word.toCaseFolded()) return true;
    }
    return false;
}

bool prohibited(const SmartFormatting &settings, SmartContext context, SmartStyle style) {
    for (const auto &rule : settings.rules) {
        if (!rule.enabled) continue;
        if (rule.forbid && rule.style == style && (rule.context == -1 || rule.context == static_cast<int>(context))) return true;
    }
    return false;
}

int scoreIndex(SmartContext context, SmartStyle style) {
    return static_cast<int>(context) * styleCount + static_cast<int>(style);
}

SmartStyle defaultStyle(SmartContext context) {
    switch (context) {
    case SmartContext::Section: return SmartStyle::H2;
    case SmartContext::Items: return SmartStyle::Bullet;
    case SmartContext::Tasks: return SmartStyle::Check;
    case SmartContext::Steps: return SmartStyle::Ordered;
    case SmartContext::Quote: return SmartStyle::Quote;
    case SmartContext::Emphasis: return SmartStyle::Bold;
    }
    return SmartStyle::None;
}

} // namespace

std::optional<Recognition> recognizePlainLines(const QStringList &lines) {
    if (lines.isEmpty() || lines.size() > 8) return std::nullopt;
    int totalUnits = 0;
    for (const auto &line : lines) {
        totalUnits += line.size();
        if (totalUnits > 4096 || !isPlain(line)) return std::nullopt;
    }
    if (lines.size() < 3) return std::nullopt;

    const QString title = cleanLine(lines.at(0));
    if (!title.endsWith(QLatin1Char(':')) || title.size() > 80) return std::nullopt;
    int wordCount = title.chopped(1).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
    if (wordCount < 1 || wordCount > 6) return std::nullopt;
    for (int i = 1; i < lines.size(); ++i)
        if (cleanLine(lines.at(i)).size() > 120) return std::nullopt;

    SmartContext context = SmartContext::Section;
    int start = 0;
    int count = 1;
    if (cueTitle(title, {QStringLiteral("important:"), QStringLiteral("note:"), QStringLiteral("remember:")})) {
        context = SmartContext::Emphasis;
    } else if (cueTitle(title, {QStringLiteral("tasks:"), QStringLiteral("task list:"), QStringLiteral("todo:"),
                         QStringLiteral("to-do:"), QStringLiteral("actions:"), QStringLiteral("action items:")})) {
        context = SmartContext::Tasks; start = 1; count = lines.size() - 1;
    } else if (cueTitle(title, {QStringLiteral("steps:"), QStringLiteral("procedure:"), QStringLiteral("instructions:")})) {
        context = SmartContext::Steps; start = 1; count = lines.size() - 1;
    } else if (cueTitle(title, {QStringLiteral("items:"), QStringLiteral("ingredients:"), QStringLiteral("packing list:")})) {
        context = SmartContext::Items; start = 1; count = lines.size() - 1;
    } else if (cueTitle(title, {QStringLiteral("quote:"), QStringLiteral("quotation:")})) {
        context = SmartContext::Quote; start = 1; count = lines.size() - 1;
    }
    if (count < ((context == SmartContext::Section || context == SmartContext::Emphasis) ? 1 : 2)) return std::nullopt;
    const int inlinePrefix = context == SmartContext::Emphasis ? static_cast<int>(title.size()) : -1;
    return Recognition{context, start, count, inlinePrefix};
}

SmartStyle chooseStyle(const SmartFormatting &settings, const Recognition &recognition, quint8 eligibleOpportunity) {
    if (!validateSmartFormatting(settings) || settings.mode == SmartMode::Off || static_cast<int>(recognition.context) < 0 ||
        static_cast<int>(recognition.context) >= contextCount) return SmartStyle::None;

    // Fixed rules are considered before learned preferences or built-in choices.
    for (const auto &rule : settings.rules) {
        if (!rule.enabled || rule.forbid || rule.context != static_cast<int>(recognition.context)) continue;
        if (smartStyleCompatible(recognition.context, rule.style) && !prohibited(settings, recognition.context, rule.style)) return rule.style;
    }

    SmartStyle chosen = defaultStyle(recognition.context);
    if (settings.mode == SmartMode::Personalized || settings.mode == SmartMode::Explore) {
        int bestPreference = -1000;
        for (int raw = static_cast<int>(SmartStyle::H1); raw <= static_cast<int>(SmartStyle::Italic); ++raw) {
            const auto candidate = static_cast<SmartStyle>(raw);
            if (smartStyleCompatible(recognition.context, candidate) && !prohibited(settings, recognition.context, candidate))
                bestPreference = std::max(bestPreference, settings.scores[static_cast<size_t>(scoreIndex(recognition.context, candidate))]);
        }
        if (bestPreference < 0) return SmartStyle::None;
        int best = -1000;
        for (int raw = static_cast<int>(SmartStyle::H1); raw <= static_cast<int>(SmartStyle::Italic); ++raw) {
            const auto candidate = static_cast<SmartStyle>(raw);
            if (!smartStyleCompatible(recognition.context, candidate) || prohibited(settings, recognition.context, candidate)) continue;
            const int baseline = candidate == defaultStyle(recognition.context) ? 1 : 0;
            const int score = baseline + settings.scores[static_cast<size_t>(scoreIndex(recognition.context, candidate))];
            if (score > best) { best = score; chosen = candidate; }
        }
        if (best == -1000) return SmartStyle::None;
    }
    if (prohibited(settings, recognition.context, chosen)) {
        chosen = SmartStyle::None;
        int best = -1000;
        for (int raw = static_cast<int>(SmartStyle::H1); raw <= static_cast<int>(SmartStyle::Italic); ++raw) {
            const auto candidate = static_cast<SmartStyle>(raw);
            if (!smartStyleCompatible(recognition.context, candidate) || prohibited(settings, recognition.context, candidate)) continue;
            const int score = (candidate == defaultStyle(recognition.context) ? 1 : 0) +
                              (settings.mode == SmartMode::Basic ? 0 : settings.scores[static_cast<size_t>(scoreIndex(recognition.context, candidate))]);
            if (score > best) { best = score; chosen = candidate; }
        }
        if (best == -1000) return SmartStyle::None;
    }

    // Explore presents one unfamiliar compatible option per four opportunities.
    if (settings.mode == SmartMode::Explore && (eligibleOpportunity % 4) == 0) {
        std::array<SmartStyle, 6> candidates{};
        size_t candidateCount = 0;
        switch (recognition.context) {
        case SmartContext::Section:
            candidates = {SmartStyle::H3, SmartStyle::H2, SmartStyle::H4, SmartStyle::H1, SmartStyle::H5, SmartStyle::H6};
            candidateCount = 6; break;
        case SmartContext::Items:
            candidates[0] = SmartStyle::Ordered; candidates[1] = SmartStyle::Bullet; candidateCount = 2; break;
        case SmartContext::Tasks:
            candidates[0] = SmartStyle::Bullet; candidates[1] = SmartStyle::Check; candidateCount = 2; break;
        case SmartContext::Steps:
            candidates[0] = SmartStyle::Check; candidates[1] = SmartStyle::Ordered; candidateCount = 2; break;
        case SmartContext::Emphasis:
            candidates[0] = SmartStyle::Italic; candidates[1] = SmartStyle::Bold; candidateCount = 2; break;
        case SmartContext::Quote: break;
        }
        for (size_t i = 0; i < candidateCount; ++i) {
            const SmartStyle novelty = candidates[i];
            const size_t index = static_cast<size_t>(scoreIndex(recognition.context, novelty));
            if (novelty == chosen || prohibited(settings, recognition.context, novelty) ||
                settings.scores[index] != 0 || settings.seenStyles[index]) continue;
            chosen = novelty;
            break;
        }
    }
    return chosen;
}

void observeFeedback(SmartFormatting &settings, SmartContext context, SmartStyle style, SmartFeedback feedback) {
    if ((settings.mode != SmartMode::Personalized && settings.mode != SmartMode::Explore) ||
        (feedback != SmartFeedback::Keep && feedback != SmartFeedback::Undo && feedback != SmartFeedback::Manual) ||
        static_cast<int>(context) < 0 || static_cast<int>(context) >= contextCount ||
        !validateSmartFormatting(settings) || !smartStyleCompatible(context, style) || prohibited(settings, context, style)) return;
    for (const auto &rule : settings.rules)
        if (rule.enabled && !rule.forbid && rule.context == static_cast<int>(context)) return;

    const int delta = feedback == SmartFeedback::Keep ? 3 : feedback == SmartFeedback::Undo ? -4 : 4;
    const size_t index = static_cast<size_t>(scoreIndex(context, style));
    settings.seenStyles[index] = true;
    settings.scores[index] = std::clamp(settings.scores[index] + delta, -32, 32);
    if (++settings.observations == 64) {
        for (int &score : settings.scores) score /= 2;
        settings.observations = 0;
    }
}

} // namespace hn::editor
