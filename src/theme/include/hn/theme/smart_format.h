#pragma once

#include <QJsonObject>
#include <QMetaType>
#include <QVector>
#include <array>

namespace hn::theme {

enum class SmartMode { Off, Basic, Personalized, Explore };
enum class SmartContext { Section, Items, Tasks, Steps, Quote, Emphasis };
enum class SmartStyle { None, H1, H2, H3, H4, H5, H6, Bullet, Ordered, Check, Quote, Bold, Italic };
enum class SmartFeedback { Keep, Undo, Manual };

struct SmartRule {
    // -1 applies to every context (useful for prohibitions).
    int context = -1;
    SmartStyle style = SmartStyle::None;
    bool forbid = false;
    bool enabled = true;
    bool operator==(const SmartRule &) const = default;
};
using Rule = SmartRule;

struct SmartFormatting {
    SmartMode mode = SmartMode::Off;
    QVector<SmartRule> rules;
    // Context-major: score[context * 13 + style]. Values are bounded to [-32, 32].
    std::array<int, 78> scores{};
    // Explicitly seen styles stay familiar after preference-score decay.
    std::array<bool, 78> seenStyles{};
    quint32 observations = 0; // Explicit observations since the last 64-observation decay.
    bool operator==(const SmartFormatting &) const = default;
};

bool validateSmartFormatting(const SmartFormatting &settings, QString *error = nullptr);
bool smartStyleCompatible(SmartContext context, SmartStyle style);
QJsonObject smartFormattingToJson(const SmartFormatting &settings);
bool smartFormattingFromJson(const QJsonObject &json, SmartFormatting &settings, QString *error = nullptr);

} // namespace hn::theme

Q_DECLARE_METATYPE(hn::theme::SmartMode)
Q_DECLARE_METATYPE(hn::theme::SmartContext)
Q_DECLARE_METATYPE(hn::theme::SmartStyle)
Q_DECLARE_METATYPE(hn::theme::SmartFeedback)
