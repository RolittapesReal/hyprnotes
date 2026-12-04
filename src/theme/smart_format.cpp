#include <hn/theme/smart_format.h>

#include <QJsonArray>
#include <QJsonValue>
#include <algorithm>
#include <iterator>
#include <limits>

namespace hn::theme {
namespace {
constexpr int contextCount = 6;
constexpr int styleCount = 13;

bool validContext(int context) { return context == -1 || (context >= 0 && context < contextCount); }
bool validStyle(SmartStyle style) {
    const int value = static_cast<int>(style);
    return value >= static_cast<int>(SmartStyle::H1) && value < styleCount;
}
bool compatibleImpl(SmartContext context, SmartStyle style) {
    switch (context) {
    case SmartContext::Section: return style >= SmartStyle::H1 && style <= SmartStyle::H6;
    case SmartContext::Items: return style == SmartStyle::Bullet || style == SmartStyle::Ordered;
    case SmartContext::Tasks: return style == SmartStyle::Check || style == SmartStyle::Bullet;
    case SmartContext::Steps: return style == SmartStyle::Ordered || style == SmartStyle::Check;
    case SmartContext::Quote: return style == SmartStyle::Quote;
    case SmartContext::Emphasis: return style == SmartStyle::Bold || style == SmartStyle::Italic;
    }
    return false;
}
bool exactInt(const QJsonValue &value, int &out) {
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    if (number < static_cast<double>(std::numeric_limits<int>::min()) ||
        number > static_cast<double>(std::numeric_limits<int>::max()) || number != static_cast<int>(number)) return false;
    out = static_cast<int>(number);
    return true;
}
bool fail(QString *error, const QString &message) {
    if (error) *error = message;
    return false;
}
} // namespace

bool smartStyleCompatible(SmartContext context, SmartStyle style) { return compatibleImpl(context, style); }

bool validateSmartFormatting(const SmartFormatting &settings, QString *error) {
    if (static_cast<int>(settings.mode) < static_cast<int>(SmartMode::Off) ||
        static_cast<int>(settings.mode) > static_cast<int>(SmartMode::Explore))
        return fail(error, QStringLiteral("invalid smart formatting mode"));
    if (settings.rules.size() > 16) return fail(error, QStringLiteral("at most 16 fixed rules are allowed"));
    if (settings.observations >= 64) return fail(error, QStringLiteral("observation phase is out of range"));
    for (int score : settings.scores)
        if (score < -32 || score > 32) return fail(error, QStringLiteral("preference score is out of range"));

    int enforced[contextCount];
    std::fill(std::begin(enforced), std::end(enforced), -1);
    for (const auto &rule : settings.rules) {
        if (!validContext(rule.context) || !validStyle(rule.style))
            return fail(error, QStringLiteral("fixed rule has an invalid context or style"));
        if (rule.context >= 0 && !smartStyleCompatible(static_cast<SmartContext>(rule.context), rule.style))
            return fail(error, QStringLiteral("fixed rule style is incompatible with its context"));
        if (!rule.forbid && rule.context < 0)
            return fail(error, QStringLiteral("an enforced rule must name a context"));
        if (!rule.enabled) continue;
        if (rule.forbid) continue;
        int &selected = enforced[rule.context];
        const int style = static_cast<int>(rule.style);
        if (selected >= 0 && selected != style)
            return fail(error, QStringLiteral("conflicting enforced rules for one context"));
        selected = style;
    }
    for (int context = 0; context < contextCount; ++context) {
        if (enforced[context] < 0) continue;
        const auto selectedStyle = static_cast<SmartStyle>(enforced[context]);
        for (const auto &rule : settings.rules) {
            if (rule.enabled && rule.forbid && rule.style == selectedStyle &&
                (rule.context == -1 || rule.context == context))
                return fail(error, QStringLiteral("an enforced style is also prohibited"));
        }
    }
    if (error) error->clear();
    return true;
}

QJsonObject smartFormattingToJson(const SmartFormatting &settings) {
    QJsonArray rules;
    for (const auto &rule : settings.rules) {
        QJsonObject item;
        item.insert(QStringLiteral("context"), rule.context);
        item.insert(QStringLiteral("style"), static_cast<int>(rule.style));
        item.insert(QStringLiteral("forbid"), rule.forbid);
        item.insert(QStringLiteral("enabled"), rule.enabled);
        rules.append(item);
    }
    QJsonArray scores;
    for (int score : settings.scores) scores.append(score);
    QJsonArray seenStyles;
    for (bool seen : settings.seenStyles) seenStyles.append(seen);
    QJsonObject json;
    json.insert(QStringLiteral("mode"), static_cast<int>(settings.mode));
    json.insert(QStringLiteral("rules"), rules);
    json.insert(QStringLiteral("scores"), scores);
    json.insert(QStringLiteral("seenStyles"), seenStyles);
    json.insert(QStringLiteral("observations"), static_cast<int>(settings.observations));
    return json;
}

bool smartFormattingFromJson(const QJsonObject &json, SmartFormatting &settings, QString *error) {
    static const QStringList allowed{QStringLiteral("mode"), QStringLiteral("rules"), QStringLiteral("scores"), QStringLiteral("seenStyles"),
                                     QStringLiteral("observations")};
    for (auto it = json.begin(); it != json.end(); ++it)
        if (!allowed.contains(it.key())) return fail(error, QStringLiteral("unknown smart formatting field"));

    SmartFormatting parsed;
    if (json.contains(QStringLiteral("mode"))) {
        int value;
        if (!exactInt(json.value(QStringLiteral("mode")), value) || value < 0 || value > 3)
            return fail(error, QStringLiteral("invalid smart formatting mode"));
        parsed.mode = static_cast<SmartMode>(value);
    }
    if (json.contains(QStringLiteral("rules"))) {
        const auto value = json.value(QStringLiteral("rules"));
        if (!value.isArray() || value.toArray().size() > 16)
            return fail(error, QStringLiteral("invalid fixed rules"));
        for (const auto &entry : value.toArray()) {
            if (!entry.isObject()) return fail(error, QStringLiteral("invalid fixed rule"));
            const auto object = entry.toObject();
            static const QStringList ruleFields{QStringLiteral("context"), QStringLiteral("style"), QStringLiteral("forbid"), QStringLiteral("enabled")};
            for (auto it = object.begin(); it != object.end(); ++it)
                if (!ruleFields.contains(it.key())) return fail(error, QStringLiteral("unknown fixed rule field"));
            int context = -1, style = 0;
            if (!exactInt(object.value(QStringLiteral("context")), context) ||
                !exactInt(object.value(QStringLiteral("style")), style) ||
                !object.value(QStringLiteral("forbid")).isBool() ||
                (object.contains(QStringLiteral("enabled")) && !object.value(QStringLiteral("enabled")).isBool()))
                return fail(error, QStringLiteral("invalid fixed rule fields"));
            parsed.rules.push_back({context, static_cast<SmartStyle>(style), object.value(QStringLiteral("forbid")).toBool(),
                                    object.contains(QStringLiteral("enabled")) ? object.value(QStringLiteral("enabled")).toBool() : true});
        }
    }
    if (json.contains(QStringLiteral("scores"))) {
        const auto value = json.value(QStringLiteral("scores"));
        if (!value.isArray() || value.toArray().size() != static_cast<int>(parsed.scores.size()))
            return fail(error, QStringLiteral("invalid preference score array"));
        int index = 0;
        for (const auto &entry : value.toArray()) {
            int score;
            if (!exactInt(entry, score) || score < -32 || score > 32)
                return fail(error, QStringLiteral("preference score is out of range"));
            parsed.scores[static_cast<size_t>(index++)] = score;
        }
    }
    if (json.contains(QStringLiteral("seenStyles"))) {
        const auto value = json.value(QStringLiteral("seenStyles"));
        if (!value.isArray() || value.toArray().size() != static_cast<int>(parsed.seenStyles.size()))
            return fail(error, QStringLiteral("invalid seen-style array"));
        int index = 0;
        for (const auto &entry : value.toArray()) {
            if (!entry.isBool()) return fail(error, QStringLiteral("invalid seen-style value"));
            parsed.seenStyles[static_cast<size_t>(index++)] = entry.toBool();
        }
    }
    if (json.contains(QStringLiteral("observations"))) {
        int value;
        if (!exactInt(json.value(QStringLiteral("observations")), value) || value < 0 || value >= 64)
            return fail(error, QStringLiteral("invalid observation phase"));
        parsed.observations = static_cast<quint32>(value);
    }
    if (!validateSmartFormatting(parsed, error)) return false;
    settings = parsed;
    return true;
}

} // namespace hn::theme
