#include "settings_dialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace hn::app {
using namespace hn::theme;

namespace {
QString contextName(int context) {
    const QStringList names{QObject::tr("Sections"), QObject::tr("Items"), QObject::tr("Tasks"),
                            QObject::tr("Steps"), QObject::tr("Quotes"), QObject::tr("Emphasis")};
    return context < 0 ? QObject::tr("All contexts") : names.value(context);
}
QString styleName(SmartStyle style) {
    const QStringList names{{}, QObject::tr("Heading 1"), QObject::tr("Heading 2"), QObject::tr("Heading 3"),
                            QObject::tr("Heading 4"), QObject::tr("Heading 5"), QObject::tr("Heading 6"),
                            QObject::tr("Bullets"), QObject::tr("Numbered list"), QObject::tr("Checklist"),
                            QObject::tr("Quote"), QObject::tr("Bold"), QObject::tr("Italic")};
    return names.value(int(style));
}
QLabel *wrapped(const QString &text, QWidget *parent, const char *role = "hint") {
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("hnRole", role);
    return label;
}
}

void SettingsDialog::buildSmartFormattingControls(QVBoxLayout *layout, QWidget *parent) {
    layout->addSpacing(16);
    layout->addWidget(wrapped(tr("Smart formatting"), parent, "section"));
    m_smartMode = new QComboBox(parent);
    m_smartMode->setObjectName("hnSmartFormattingMode");
    m_smartMode->setAccessibleName(tr("Smart formatting mode"));
    m_smartMode->addItems({tr("Off"), tr("Basic"), tr("Personalized"), tr("Explore")});
    m_smartMode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_smartMode->setMinimumContentsLength(8);
    layout->addWidget(m_smartMode);
    layout->addWidget(wrapped(tr("Formats clear patterns after a pause in Visual mode. Basic uses fixed rules. Personalized learns your explicit formatting choices. Explore occasionally offers a different supported style. Keep or Undo gives feedback; ignoring a change teaches nothing."), parent));
    layout->addWidget(wrapped(tr("Learning stays on this device as small preference counters. Note text, filenames and typing histories are not stored for learning. Source mode stays literal."), parent));
    auto *reset = new QPushButton(tr("Reset learned preferences"), parent);
    reset->setObjectName("hnSmartFormattingReset");
    reset->setAutoDefault(false);
    reset->setToolTip(tr("Resets immediately; Discard will not undo this."));
    layout->addWidget(reset);
    layout->addWidget(wrapped(tr("This reset takes effect immediately. Discard will not undo it."), parent));
    layout->addWidget(wrapped(tr("Fixed rules"), parent, "section"));
    layout->addWidget(wrapped(tr("Fixed rules override personalization and exploration. Uncheck a rule to pause it. Conflicting rules cannot be saved."), parent));
    m_smartRules = new QListWidget(parent);
    m_smartRules->setObjectName("hnSmartFormattingRules");
    m_smartRules->setAccessibleName(tr("Fixed formatting rules"));
    m_smartRules->setWordWrap(true);
    m_smartRules->setTextElideMode(Qt::ElideNone);
    m_smartRules->setMinimumHeight(80);
    m_smartRules->setMaximumHeight(220);
    layout->addWidget(m_smartRules);
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    auto *context = new QComboBox(parent);
    context->setObjectName("hnSmartRuleContext");
    context->setAccessibleName(tr("Rule context"));
    context->addItem(contextName(-1), -1);
    for (int i = 0; i < 6; ++i) context->addItem(contextName(i), i);
    context->setCurrentIndex(1);
    auto *style = new QComboBox(parent);
    style->setObjectName("hnSmartRuleStyle");
    style->setAccessibleName(tr("Rule formatting style"));
    for (int i = 1; i < 13; ++i) style->addItem(styleName(SmartStyle(i)), i);
    style->setCurrentIndex(1);
    for (auto *combo : {context, style}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
    }
    form->addRow(tr("When"), context);
    form->addRow(tr("Style"), style);
    layout->addLayout(form);
    auto *forbid = new QCheckBox(tr("Never use this style"), parent);
    forbid->setAccessibleName(tr("Never use the selected style in the selected context"));
    forbid->setObjectName("hnSmartRuleForbid");
    layout->addWidget(forbid);
    auto *add = new QPushButton(tr("Add fixed rule"), parent);
    add->setObjectName("hnSmartRuleAdd");
    add->setAutoDefault(false);
    auto *remove = new QPushButton(tr("Remove selected rule"), parent);
    remove->setObjectName("hnSmartRuleRemove");
    remove->setAutoDefault(false);
    layout->addWidget(add);
    layout->addWidget(remove);
    refreshSmartFormattingControls();
    connect(m_smartMode, &QComboBox::currentIndexChanged, this, [this](int index) {
        auto options = m_draft.smartFormatting;
        options.mode = SmartMode(index);
        saveSmartFormatting(options);
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        m_c->resetSmartFormattingPreferences();
        showNote(tr("Learned preferences reset. Fixed rules were kept."));
    });
    connect(add, &QPushButton::clicked, this, [this, context, style, forbid] {
        auto options = m_draft.smartFormatting;
        options.rules.append({context->currentData().toInt(), SmartStyle(style->currentData().toInt()), forbid->isChecked(), true});
        saveSmartFormatting(options);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const int row = m_smartRules->currentRow();
        auto options = m_draft.smartFormatting;
        if (row < 0 || row >= options.rules.size()) return;
        options.rules.removeAt(row);
        saveSmartFormatting(options);
    });
    connect(m_smartRules, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        const int row = m_smartRules->row(item);
        auto options = m_draft.smartFormatting;
        if (row < 0 || row >= options.rules.size()) return;
        options.rules[row].enabled = item->checkState() == Qt::Checked;
        saveSmartFormatting(options);
    });
}

void SettingsDialog::saveSmartFormatting(const SmartFormatting &options) {
    QString error;
    if (!validateSmartFormatting(options, &error)) {
        showNote(error);
        refreshSmartFormattingControls();
        return;
    }
    m_draft.smartFormatting = options;
    updateDraftState();
    refreshSmartFormattingControls();
    showNote({});
}

void SettingsDialog::refreshSmartFormattingControls() {
    if (!m_smartMode || !m_smartRules) return;
    const auto options = m_draft.smartFormatting;
    const QSignalBlocker modeBlocker(m_smartMode), ruleBlocker(m_smartRules);
    m_smartMode->setCurrentIndex(int(options.mode));
    const int selected = m_smartRules->currentRow();
    m_smartRules->clear();
    for (const auto &rule : options.rules) {
        auto *item = new QListWidgetItem(contextName(rule.context) + '\n' +
            (rule.forbid ? tr("Never use %1") : tr("Use %1")).arg(styleName(rule.style)), m_smartRules);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(item->text());
    }
    if (selected >= 0 && selected < m_smartRules->count()) m_smartRules->setCurrentRow(selected);
}

} // namespace hn::app
