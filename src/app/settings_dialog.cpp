#include "settings_dialog.h"
#include <QGuiApplication>
#include <QApplication>
#include <QStyleHints>
#include "action_row.h"
#include "plugins_page.h"
#include "hn/platform/autostart.h"
#include "ui_common.h"
#include "hn/theme/theme_io.h"
#include <QCheckBox>
#include <QButtonGroup>
#include <QAbstractItemView>
#include <QBoxLayout>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMessageBox>
#include <QGraphicsDropShadowEffect>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QPainter>
#include <QResizeEvent>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedLayout>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTabWidget>
#include <QTabBar>
#include <QTimer>
#include <QtMath>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWindow>
#include <QCloseEvent>

using namespace hn::theme;

namespace hn::app {

namespace {
// Retain radio-button semantics, but center the label without the native
// indicator's reserved gap. Equal cell widths alone do not center radio text.
class SchemeOption final : public QRadioButton {
public:
    using QRadioButton::QRadioButton;
protected:
    bool hitButton(const QPoint &position) const override { return rect().contains(position); }
    void paintEvent(QPaintEvent *) override {
        const auto &t = ui::theme();
        const auto surfaces = hn::theme::surfaces(t);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(isChecked() ? surfaces.field : underMouse() && isEnabled() ? surfaces.hover : QColor(Qt::transparent));
        painter.setPen(QPen(hasFocus() ? t.accent : isChecked() ? t.border : QColor(Qt::transparent), 1));
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), ui::chromePx(8), ui::chromePx(8));
        painter.setPen(isEnabled() ? t.text : t.muted);
        painter.drawText(rect(), Qt::AlignCenter, text());
    }
};

class SchemeControl final : public QWidget {
public:
    explicit SchemeControl(QComboBox *canonical, QWidget *parent)
        : QWidget(parent), m_combo(canonical), m_group(new QButtonGroup(this)), m_segment(new QWidget(this)) {
        setObjectName("hnSchemeControl");
        m_group->setObjectName("hnSchemeControlGroup");
        setProperty("hnRole", "layout");
        setAttribute(Qt::WA_StyledBackground, false);
        setAccessibleName(tr("Color scheme"));
        auto *outer = new QStackedLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->addWidget(m_segment);
        outer->addWidget(m_combo);
        m_group->setExclusive(true);
        auto *segmentLayout = new QHBoxLayout(m_segment);
        segmentLayout->setContentsMargins(3, 3, 3, 3);
        segmentLayout->setSpacing(0);
        const QStringList labels{tr("System"), tr("Light"), tr("Dark")};
        for (int i = 0; i < labels.size(); ++i) {
            auto *option = new SchemeOption(labels.at(i), m_segment);
            option->setObjectName(QStringLiteral("hnSchemeOption%1").arg(i));
            option->setAccessibleName(labels.at(i));
            option->setFocusPolicy(Qt::StrongFocus);
            option->setMinimumWidth(0);
            option->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            m_group->addButton(option, i);
            segmentLayout->addWidget(option, 1);
            if (i == canonical->currentIndex()) option->setChecked(true);
        }
        m_combo->setAccessibleName(tr("Color scheme"));
        m_combo->setFocusPolicy(Qt::StrongFocus);
        connect(m_group, &QButtonGroup::idClicked, this, [this](int index) {
            if (index != m_combo->currentIndex()) m_combo->setCurrentIndex(index);
        });
        connect(m_combo, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (auto *button = m_group->button(index)) button->setChecked(true);
        });
        connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, this, [this] {
            styleOptions();
            QTimer::singleShot(0, this, [this] { updateSegmentMetrics(); });
        });
        styleOptions();
        updateSegmentMetrics();
        setCompact(true);
    }
    void setCompact(bool compact) {
        auto *stack = qobject_cast<QStackedLayout *>(layout());
        if (!stack) return;
        const int page = compact ? 1 : 0;
        if (stack->currentIndex() == page) return;
        QWidget *focused = QApplication::focusWidget();
        const bool focusInCombo = focused && (focused == m_combo || m_combo->isAncestorOf(focused));
        bool focusInOptions = false;
        for (auto *button : m_group->buttons())
            focusInOptions |= focused && (focused == button || button->isAncestorOf(focused));
        if (!compact && focusInCombo) m_combo->hidePopup();
        stack->setCurrentIndex(page);
        m_combo->setFocusPolicy(compact ? Qt::StrongFocus : Qt::NoFocus);
        for (auto *button : m_group->buttons())
            button->setFocusPolicy(compact ? Qt::NoFocus : Qt::StrongFocus);
        if (compact && focusInOptions) m_combo->setFocus(Qt::OtherFocusReason);
        else if (!compact && focusInCombo) {
            auto *selected = m_group->button(m_combo->currentIndex());
            if (selected) selected->setFocus(Qt::OtherFocusReason);
        }
    }
private:
    void updateSegmentMetrics() {
        const auto buttons = m_group->buttons();
        for (auto *button : buttons) button->setMinimumWidth(0);
        int cellWidth = 0;
        for (auto *button : buttons) cellWidth = qMax(cellWidth, button->sizeHint().width());
        for (auto *button : buttons) button->setMinimumWidth(cellWidth);
        m_segment->updateGeometry();
        updateGeometry();
    }
    void styleOptions() {
        const auto &t = ui::theme();
        const auto surfaces = hn::theme::surfaces(t);
        const int segmentRadius = ui::chromePx(8);
        m_segment->setStyleSheet(QString(
            "QWidget { background: %1; border: 1px solid %2; border-radius: %3px; }"
            "QRadioButton { background: transparent; color: %4; border: 1px solid transparent; border-radius: %3px; padding: 7px 14px; }"
            "QRadioButton::indicator { width: 0px; height: 0px; }"
            "QRadioButton:checked { background: %6; border-color: %2; }"
            "QRadioButton:hover { background: %7; }"
            "QRadioButton:checked:hover { background: %6; }"
            "QRadioButton:focus { border-color: %5; }")
            .arg(surfaces.navigation.name(), t.border.name()).arg(segmentRadius)
            .arg(t.text.name(), t.accent.name()).arg(surfaces.field.name(), surfaces.hover.name()));
    }
    QComboBox *m_combo;
    QButtonGroup *m_group;
    QWidget *m_segment;
};

class SwitchCheckBox final : public QCheckBox {
public:
    explicit SwitchCheckBox(QWidget *parent) : QCheckBox(parent) {
        setAttribute(Qt::WA_StyledBackground, false);
        setAccessibleName(tr("Reduce motion"));
        setAccessibleDescription(tr("Reduce animation for state changes and transitions."));
        setProperty("hnRole", "layout");
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(sizeHint());
        connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, this, [this] {
            setMinimumSize(sizeHint());
            updateGeometry();
            update();
        });
    }
    QSize sizeHint() const override {
        const qreal scale = ui::theme().baseSize / 14.0;
        return QSize(qRound(50 * scale), qRound(28 * scale));
    }
protected:
    bool hitButton(const QPoint &position) const override { return rect().contains(position); }
    void changeEvent(QEvent *event) override {
        QCheckBox::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange)
            updateGeometry();
        update();
    }
    void paintEvent(QPaintEvent *) override {
        const auto &t = ui::theme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal scale = t.baseSize / 14.0;
        const QRectF track(2 * scale, 4 * scale, 44 * scale, 20 * scale);
        QColor fill = isEnabled()
            ? (isChecked() ? t.accent : hn::theme::surfaces(t).control)
            : hn::theme::surfaces(t).panel;
        if (underMouse() && isEnabled()) fill = fill.lighter(t.dark ? 125 : 108);
        painter.setPen(QPen(isEnabled() ? t.border : t.muted, qMax(1.0, scale)));
        painter.setBrush(fill);
        painter.drawRoundedRect(track, 10 * scale, 10 * scale);
        const qreal knobSize = 16 * scale;
        const qreal inset = 2 * scale;
        const qreal x = isChecked() ? track.right() - inset - knobSize : track.left() + inset;
        painter.setPen(QPen(t.border, qMax(1.0, scale * .7)));
        painter.setBrush(isChecked() ? t.accentText : t.surface);
        painter.drawEllipse(QRectF(x, track.top() + 2 * scale, knobSize, knobSize));
        if (hasFocus()) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(t.accent, 2));
            painter.drawRoundedRect(track.adjusted(-1, -1, 1, 1), 11, 11);
        }
    }
};

class AdaptiveSizeControl final : public QWidget {
public:
    AdaptiveSizeControl(QSpinBox *spin, ui::WrappingButton *reset, QWidget *parent)
        : QWidget(parent), m_layout(new QBoxLayout(QBoxLayout::LeftToRight, this)) {
        setObjectName("hnAppearanceTextSizeControl");
        setProperty("hnRole", "layout");
        setAttribute(Qt::WA_StyledBackground, false);
        m_layout->setContentsMargins(0, 0, 0, 0);
        m_layout->setSpacing(8);
        m_layout->addWidget(spin);
        m_layout->addWidget(reset);
        reset->setMinimumWidth(0);
        reset->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        QSizePolicy controlPolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        controlPolicy.setHeightForWidth(true);
        setSizePolicy(controlPolicy);
    }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override {
        return m_layout->hasHeightForWidth() ? m_layout->heightForWidth(width) : m_layout->sizeHint().height();
    }
    void setStacked(bool stacked) {
        m_layout->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }
private:
    QBoxLayout *m_layout;
};

class SettingRow final : public QWidget {
public:
    SettingRow(const QString &title, const QString &description, QWidget *control, QWidget *parent)
        : QWidget(parent), m_row(new QBoxLayout(QBoxLayout::LeftToRight)), m_control(control) {
        setObjectName("hnSettingsRow");
        setProperty("hnRole", "layout");
        setAttribute(Qt::WA_StyledBackground, true);
        auto *copy = new QWidget(this);
        copy->setObjectName("hnSettingsRowCopy");
        copy->setProperty("hnRole", "layout");
        copy->setMinimumWidth(0);
        copy->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        copy->setAttribute(Qt::WA_StyledBackground, true);
        auto *copyLayout = new QVBoxLayout(copy);
        copyLayout->setContentsMargins(0, 0, 12, 0);
        copyLayout->setSpacing(3);
        auto *name = new QLabel(title, copy);
        QFont nameFont = name->font();
        nameFont.setWeight(QFont::DemiBold);
        name->setFont(nameFont);
        const auto styleName = [name] {
            const auto &t = ui::theme();
            name->setStyleSheet(QString("color: %1; background: transparent; font-size: %2px; font-weight: 600;")
                .arg(t.text.name()).arg(ui::chromePx(16)));
        };
        styleName();
        QObject::connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, name, styleName);
        name->setWordWrap(true);
        copyLayout->addWidget(name);
        auto *detail = new QLabel(description, copy);
        detail->setWordWrap(true);
        detail->setTextFormat(Qt::PlainText);
        detail->setProperty("hnRole", "hint");
        const auto styleDetail = [detail] {
            detail->setStyleSheet("background: transparent;");
        };
        styleDetail();
        QObject::connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, detail, styleDetail);
        copyLayout->addWidget(detail);
        m_row->setContentsMargins(0, 12, 0, 12);
        m_row->setSpacing(16);
        m_row->addWidget(copy, 1);
        m_row->addWidget(control, 0, Qt::AlignRight | Qt::AlignVCenter);
        auto *outer = new QVBoxLayout;
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        outer->addLayout(m_row);
        auto *divider = new QFrame(this);
        divider->setObjectName("hnSettingsDivider");
        divider->setFrameShape(QFrame::HLine);
        divider->setFrameShadow(QFrame::Plain);
        outer->addWidget(divider);
        setLayout(outer);
        m_control->setMinimumWidth(0);
        QSizePolicy controlPolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        if (dynamic_cast<AdaptiveSizeControl *>(m_control)) {
            controlPolicy.setVerticalPolicy(QSizePolicy::Preferred);
            controlPolicy.setHeightForWidth(true);
        }
        m_control->setSizePolicy(controlPolicy);
        const auto setSurface = [this, copy] {
            const QString color = hn::theme::surfaces(ui::theme()).editor.name();
            setStyleSheet(QString("QWidget#hnSettingsRow { background-color: %1; }").arg(color));
            copy->setStyleSheet(QString("QWidget#hnSettingsRowCopy { background-color: %1; }").arg(color));
            updateAdaptation();
        };
        setSurface();
        connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, this, setSurface);
    }
protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        updateAdaptation();
    }
private:
    void updateAdaptation() {
        const bool stacked = qMin(width(), window()->width()) < qMax(560, fontMetrics().height() * 24) || ui::theme().baseSize >= 26;
        setMinimumWidth(0);
        QSizePolicy rowPolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        rowPolicy.setHeightForWidth(m_row->hasHeightForWidth());
        setSizePolicy(rowPolicy);
        m_row->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        const Qt::Alignment controlAlignment = stacked
            ? (dynamic_cast<AdaptiveSizeControl *>(m_control) ? Qt::Alignment() : Qt::AlignLeft)
            : Qt::AlignRight;
        m_row->setAlignment(m_control, controlAlignment);
        m_row->setSpacing(stacked ? 8 : 16);
        if (auto *scheme = dynamic_cast<SchemeControl *>(m_control)) scheme->setCompact(stacked);
        if (auto *sizeControl = dynamic_cast<AdaptiveSizeControl *>(m_control)) sizeControl->setStacked(stacked);
    }
    QBoxLayout *m_row;
    QWidget *m_control;
};

class FirstRunDialog : public QDialog {
public:
    std::function<bool()> rejectGuard;
protected:
    void paintEvent(QPaintEvent *event) override {
        QDialog::paintEvent(event);
        const auto &theme = ui::theme();
        QColor glow = theme.surface;
        glow.setAlpha(70);
        QLinearGradient gradient(rect().topLeft(), rect().bottomRight());
        gradient.setColorAt(0, glow);
        glow.setAlpha(0);
        gradient.setColorAt(1, glow);
        QPainter painter(this);
        painter.fillRect(rect(), theme.bg);
        painter.fillRect(rect(), gradient);
    }
public slots:
    void reject() override {
        if (rejectGuard && rejectGuard()) return;
        QDialog::reject();
    }
};

class FirstRunError : public QLabel {
public:
    using QLabel::QLabel;
protected:
    bool event(QEvent *event) override {
        const bool handled = QLabel::event(event);
        if (event->type() == QEvent::Resize || event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
            setMinimumHeight(qMax(0, heightForWidth(width())));
        return handled;
    }
};

QLabel *section(const QString &t, QWidget *p) {
    auto *l = new QLabel(t, p);
    l->setProperty("hnRole", "section");
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}
QLabel *hint(const QString &t, QWidget *p) {
    auto *l = new QLabel(t, p);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    l->setProperty("hnRole", "hint");
    return l;
}
void addPageHeading(QVBoxLayout *layout, const QString &title, const QString &subtitle, QWidget *parent) {
    auto *heading = new QLabel(title, parent);
    heading->setObjectName("hnSettingsPageHeading");
    heading->setWordWrap(true);
    layout->addWidget(heading);
    auto *detail = hint(subtitle, parent);
    detail->setObjectName("hnSettingsPageSubtitle");
    layout->addWidget(detail);
    const auto styleHeading = [heading, detail] {
        const auto &t = ui::theme();
        heading->setStyleSheet(QString("color: %1; font-size: %2px; font-weight: 600;")
            .arg(t.text.name()).arg(ui::chromePx(25)));
        detail->setStyleSheet(QString("color: %1; font-size: %2px;")
            .arg(t.muted.name()).arg(ui::chromePx(14)));
    };
    styleHeading();
    QObject::connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, heading, styleHeading);
    layout->addSpacing(8);
}
void addSettingRow(QVBoxLayout *layout, const QString &title, const QString &description,
                   QWidget *control, QWidget *parent) {
    layout->addWidget(new SettingRow(title, description, control, parent));
}
QWidget *page(QVBoxLayout **out, QWidget *parent) {
    auto *w = new QWidget(parent);
    w->setObjectName("hnSettingsContent");
    *out = new QVBoxLayout(w);
    (*out)->setContentsMargins(24, 24, 24, 24);
    (*out)->setSpacing(8);
    return w;
}
QWidget *scrollPage(QWidget *content) {
    auto *scroll = new QScrollArea(content->parentWidget());
    scroll->setObjectName("hnSettingsScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setObjectName("hnSettingsViewport");
    scroll->setWidget(content);
    return scroll;
}
} // namespace

QString firstRunFolderError(const QString &path) {
    if (path.trimmed().isEmpty()) return {};
    QFileInfo candidate(QFileInfo(path.trimmed()).absoluteFilePath());
    while (!candidate.exists() && candidate.absolutePath() != candidate.filePath())
        candidate.setFile(candidate.absolutePath());
    return candidate.exists() && !candidate.isDir()
        ? QObject::tr("Choose a directory for your notes. Existing files cannot be used as folders.") : QString();
}

QString runFirstRunDialog(const QString &suggested) {
    FirstRunDialog d;
    d.setObjectName("hnFirstRunDialog");
    d.setWindowTitle(QObject::tr("Welcome to Hyprnotes"));
    d.setWindowIcon(ui::appIcon());
    // A tiling compositor may stretch the dialog to a whole screen: keep the content in a centered column.
    auto *outer = new QHBoxLayout(&d);
    auto *card = new QWidget(&d);
    card->setObjectName("hnFirstRunPanel");
    card->setMaximumWidth(600);
    card->setAttribute(Qt::WA_StyledBackground, true);
    auto *shadow = new QGraphicsDropShadowEffect(card);
    shadow->setBlurRadius(32);
    shadow->setOffset(0, 8);
    card->setGraphicsEffect(shadow);
    outer->setContentsMargins(16, 16, 16, 16);
    outer->addStretch(1);
    outer->addWidget(card, 100, Qt::AlignVCenter);
    outer->addStretch(1);
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(24, 24, 24, 24);
    cardLayout->setSpacing(8);
    const auto restylePanel = [card, shadow, &d] {
        const auto &theme = ui::theme();
        QColor shadowColor = theme.dark ? theme.bg.darker(200) : theme.text;
        shadowColor.setAlpha(theme.dark ? 160 : 42);
        shadow->setColor(shadowColor);
        card->setStyleSheet(QString("#hnFirstRunPanel { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
                                    "#hnFirstRunContent, #hnFirstRunScroll, #hnFirstRunViewport, #hnFirstRunActions { background: %1; }")
            .arg(theme.surface.name(), theme.border.name())
            .arg(theme.radius));
        d.update();
    };
    restylePanel();
    QObject::connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, &d, restylePanel);
    auto *scroll = new QScrollArea(card);
    scroll->setObjectName("hnFirstRunScroll");
    scroll->viewport()->setObjectName("hnFirstRunViewport");
    scroll->setAccessibleName(QObject::tr("Notes folder setup"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *content = new QWidget;
    content->setObjectName("hnFirstRunContent");
    auto *l = new QVBoxLayout(content);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    l->setAlignment(Qt::AlignTop);
    auto *h = new QLabel(QObject::tr("Where should your notes live?"), content);
    h->setProperty("hnRole", "heading");
    h->setWordWrap(true);
    l->addWidget(h);
    l->addWidget(hint(QObject::tr("Notes are plain Markdown files in a folder you control, so any sync tool or Git can manage them."), content));
    l->addSpacing(16);
    auto *folderLabel = new QLabel(QObject::tr("Notes folder"), content);
    folderLabel->setProperty("hnRole", "section");
    l->addWidget(folderLabel);
    auto *row = new QHBoxLayout;
    auto *edit = new QLineEdit(suggested, content);
    folderLabel->setBuddy(edit);
    edit->setAccessibleName(QObject::tr("Notes folder"));
    edit->setMinimumWidth(0);
    const auto updateFolderPathDescription = [edit](const QString &path) {
        edit->setToolTip("<qt>" + path.toHtmlEscaped() + "</qt>");
        edit->setAccessibleDescription(path);
    };
    updateFolderPathDescription(edit->text());
    QObject::connect(edit, &QLineEdit::textChanged, &d, updateFolderPathDescription);
    auto *browse = new QPushButton(QObject::tr("Browse…"), content);
    row->addWidget(edit, 1);
    row->addWidget(browse);
    l->addLayout(row);
    auto *folderError = new FirstRunError(content);
    folderError->setTextFormat(Qt::PlainText);
    folderError->setWordWrap(true);
    folderError->setObjectName("hnFirstRunFolderError");
    folderError->setProperty("hnRole", "danger");
    auto errorPolicy = folderError->sizePolicy();
    errorPolicy.setHorizontalPolicy(QSizePolicy::Ignored);
    folderError->setSizePolicy(errorPolicy);
    folderError->hide();
    l->addWidget(folderError);
    const auto showFolderError = [&](const QString &path) {
        const QString error = firstRunFolderError(path);
        if (error.isEmpty()) { folderError->hide(); return false; }
        folderError->setText(error);
        folderError->show();
        edit->setFocus();
        edit->selectAll();
        return true;
    };
    d.rejectGuard = [&] { return showFolderError(suggested); };
    l->addSpacing(16);
    l->addWidget(hint(QObject::tr("Closing this dialog uses the default notes folder."), content));
    scroll->setWidget(content);
    cardLayout->addWidget(scroll, 1);
    auto *box = new ui::ActionRow(card);
    box->setObjectName("hnFirstRunActions");
    auto *close = new ui::WrappingButton(QObject::tr("Close"), card);
    close->setObjectName("hnFirstRunClose");
    auto *ok = new ui::WrappingButton(QObject::tr("Use this folder"), card);
    box->addButton(close);
    box->addButton(ok);
    ok->setProperty("hnRole", "primary");
    ok->setDefault(true);
    auto *divider = new QFrame(card);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Plain);
    const auto restyleDivider = [divider] {
        divider->setStyleSheet(QString("color: %1;").arg(ui::theme().border.name()));
    };
    restyleDivider();
    QObject::connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, &d, restyleDivider);
    cardLayout->addWidget(divider);
    cardLayout->addWidget(box);
    QObject::connect(browse, &QPushButton::clicked, &d, [&] {
        const QString p = ui::chooseDirectory(&d, QObject::tr("Notes folder"), edit->text());
        if (!p.isEmpty()) edit->setText(p);
    });
    QObject::connect(ok, &QPushButton::clicked, &d, [&] {
        const QString path = edit->text().trimmed();
        if (showFolderError(path.isEmpty() ? suggested : path)) return;
        d.accept();
    });
    QObject::connect(close, &QPushButton::clicked, &d, &FirstRunDialog::reject);
    d.setMinimumWidth(480);
    return d.exec() == QDialog::Accepted && !edit->text().trimmed().isEmpty() ? edit->text().trimmed() : QString();
}

SettingsDialog::SettingsDialog(AppController *c, QWidget *parent) : QDialog(parent), m_c(c), m_baseline(c->settings()), m_draft(m_baseline) {
    setWindowTitle(tr("Settings"));
    setWindowIcon(ui::appIcon());
    setMinimumSize(520, 460);
    resize(840, 720);
    setAcceptDrops(true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel(tr("Settings"), this);
    m_title->setObjectName("hnSettingsTitle");
    m_title->setProperty("hnRole", "heading");
    m_title->setContentsMargins(24, 16, 24, 8);
    lay->addWidget(m_title);
    auto *pageArea = new QWidget(this);
    pageArea->setObjectName("hnSettingsPageArea");
    auto *pageLayout = new QHBoxLayout(pageArea);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(0);
    m_navigationWell = new QWidget(pageArea);
    m_navigationWell->setObjectName("hnSettingsNavigationWell");
    m_navigationWell->setAttribute(Qt::WA_StyledBackground, true);
    m_navigationWell->setFixedWidth(184);
    auto *navigationLayout = new QVBoxLayout(m_navigationWell);
    navigationLayout->setContentsMargins(12, 16, 12, 16);
    navigationLayout->setSpacing(0);
    auto *navigationTitle = new QLabel(tr("Settings"), m_navigationWell);
    QFont navigationFont = navigationTitle->font();
    navigationFont.setWeight(QFont::DemiBold);
    navigationTitle->setFont(navigationFont);
    navigationTitle->setContentsMargins(8, 0, 8, 12);
    const auto styleNavigationTitle = [navigationTitle] {
        const auto &t = ui::theme();
        navigationTitle->setStyleSheet(QString("color: %1; font-size: %2px; font-weight: 600;")
            .arg(t.text.name()).arg(ui::chromePx(22)));
    };
    styleNavigationTitle();
    connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, navigationTitle, styleNavigationTitle);
    navigationLayout->addWidget(navigationTitle);
    m_pageNavigation = new QListWidget(m_navigationWell);
    m_pageNavigation->setObjectName("hnSettingsNavigation");
    m_pageNavigation->setAccessibleName(tr("Settings pages"));
    m_pageNavigation->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pageNavigation->setFocusPolicy(Qt::StrongFocus);
    m_pageNavigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pageNavigation->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    navigationLayout->addWidget(m_pageNavigation);
    pageLayout->addWidget(m_navigationWell);
    m_tabs = new QTabWidget(pageArea);
    m_tabs->setAccessibleName(tr("Settings pages"));
    m_tabs->addTab(tabAppearance(), tr("Appearance"));
    m_tabs->addTab(tabNotes(), tr("Notes"));
    m_tabs->addTab(tabBehavior(), tr("Behavior"));
    auto *pluginsContent = new QWidget(this);
    pluginsContent->setObjectName("hnSettingsContent");
    auto *pluginsLayout = new QVBoxLayout(pluginsContent);
    pluginsLayout->setContentsMargins(24, 24, 24, 24);
    pluginsLayout->setSpacing(8);
    addPageHeading(pluginsLayout, tr("Plugins"), tr("Plugin preference values stay pending until Apply. Installation, removal, enable, disable and reload commands take effect immediately."), pluginsContent);
    m_pluginsPage = new PluginsPage(m_c, pluginsContent);   // lists plugins and migrated mods; its manager is created on first show
    m_pluginsPage->setSettingsDraftMode(true);
    connect(m_pluginsPage, &PluginsPage::pendingSettingsChanged, this, &SettingsDialog::updateDraftState);
    pluginsLayout->addWidget(m_pluginsPage, 1);
    m_tabs->addTab(pluginsContent, tr("Plugins"));
    m_tabs->addTab(tabKeys(), tr("Keys"));
    m_tabs->addTab(tabAssistants(), tr("Assistants"));
    for (auto *combo : {m_scheme, m_theme}) {
        combo->installEventFilter(this);
        combo->view()->installEventFilter(this);
        combo->view()->window()->installEventFilter(this);
    }
    for (int i = 0; i < m_tabs->count(); ++i)
        if (auto *scroll = qobject_cast<QScrollArea *>(m_tabs->widget(i)))
            scroll->setAccessibleName(tr("%1 settings").arg(m_tabs->tabText(i)));
    m_pageSelector = new QComboBox(this);
    m_pageSelector->setObjectName("hnSettingsPageSelector");
    m_pageSelector->setAccessibleName(tr("Settings pages"));
    m_pageSelector->setFocusPolicy(Qt::StrongFocus);
    for (int i = 0; i < m_tabs->count(); ++i) m_pageSelector->addItem(m_tabs->tabText(i));
    m_pageSelector->setCurrentIndex(m_tabs->currentIndex());
    m_pageSelector->installEventFilter(this);
    m_pageSelector->view()->installEventFilter(this);
    m_pageSelector->view()->window()->installEventFilter(this);
    m_pageSelector->hide();
    lay->addWidget(m_pageSelector);
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *item = new QListWidgetItem(m_tabs->tabText(i), m_pageNavigation);
        item->setData(Qt::UserRole, i);
    }
    pageLayout->addWidget(m_tabs, 1);
    lay->addWidget(pageArea, 1);
    m_tabs->tabBar()->hide();
    m_tabs->tabBar()->setFocusPolicy(Qt::NoFocus);
    m_tabs->setFocusPolicy(Qt::NoFocus);
    m_tabs->setFocusProxy(nullptr);
    connect(m_pageNavigation, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index >= 0 && index != m_tabs->currentIndex()) m_tabs->setCurrentIndex(index);
    });
    connect(m_pageSelector, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0 && index != m_tabs->currentIndex()) m_tabs->setCurrentIndex(index);
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        const QSignalBlocker blocker(m_pageSelector);
        m_pageSelector->setCurrentIndex(index);
        const QSignalBlocker navigationBlocker(m_pageNavigation);
        m_pageNavigation->setCurrentRow(index);
        if (index == kAssistantsTab) refreshAssistantsAccess();
    });
    const auto styleNavigation = [this] {
        const auto &t = ui::theme();
        const auto s = hn::theme::surfaces(t);
        m_tabs->setStyleSheet(QString("QTabWidget::pane { background: %1; border: none; }").arg(s.editor.name()));
        for (int index = 0; index < m_tabs->count(); ++index) {
            if (auto *scroll = qobject_cast<QScrollArea *>(m_tabs->widget(index))) {
                const QString color = s.editor.name();
                scroll->setStyleSheet(QString("QScrollArea#hnSettingsScroll { background: %1; border: none; }").arg(color));
                scroll->viewport()->setStyleSheet(QString("QWidget#hnSettingsViewport { background: %1; }").arg(color));
                if (auto *content = scroll->widget())
                    content->setStyleSheet(QString("QWidget#hnSettingsContent { background: %1; }").arg(color));
            }
        }
        m_navigationWell->setStyleSheet(QString("#hnSettingsNavigationWell { background: %1; border-right: 1px solid %2; }")
            .arg(s.navigation.name(), s.quietBoundary.name()));
        m_pageNavigation->setStyleSheet(QString(
            "QListWidget { background: transparent; border: none; outline: none; color: %1; }"
            "QListWidget::item { padding: 9px 10px; border-radius: %5px; }"
            "QListWidget::item:hover { background: %2; }"
            "QListWidget::item:selected { background: %3; color: %1; }"
            "QListWidget::item:selected:focus { border: 1px solid %4; }"
            "QListWidget:focus { border: none; outline: none; }")
            .arg(t.text.name(), s.hover.name(), s.active.name(), t.accent.name()).arg(ui::chromePx(8)));
        for (auto *divider : findChildren<QFrame *>("hnSettingsDivider"))
            divider->setStyleSheet(QString("color: %1;").arg(s.quietBoundary.name()));
        const int navigationIconPx = ui::chromePx(16);
        m_pageNavigation->setIconSize(QSize(navigationIconPx, navigationIconPx));
        const QStringList icons{"appearance", "note", "settings", "plugin", "key", "shield"};
        for (int i = 0; i < m_pageNavigation->count(); ++i)
            m_pageNavigation->item(i)->setIcon(ui::icon(icons.value(i), t.muted, ui::chromePx(16)));
        QTimer::singleShot(0, this, [this] { updatePageNavigation(); });
    };
    styleNavigation();
    connect(m_c, &AppController::themeChanged, this, styleNavigation);
    m_pageNavigation->setCurrentRow(m_tabs->currentIndex());
    auto *fade = new ui::FadeOverlay(m_tabs->currentWidget()->parentWidget());
    fade->setDuration(160);
    connect(m_tabs, &QTabWidget::currentChanged, this,
        [this, fade, previous = QPointer<QWidget>(m_tabs->currentWidget())](int) mutable {
            const auto snapshot = previous ? fade->snapshot(previous) : QPixmap{};
            previous = m_tabs->currentWidget();
            fade->play(snapshot);
        });
    m_note = new QLabel(this);
    m_note->setContentsMargins(24, 0, 24, 0);
    m_note->setWordWrap(true);
    m_note->setTextFormat(Qt::PlainText);
    m_note->hide();
    lay->addWidget(m_note);
    connect(m_c, &AppController::readAccessChanged, this, &SettingsDialog::refreshAssistantsAccess);
    connect(m_c, &AppController::smartFormattingChanged, this, &SettingsDialog::refreshSmartFormattingControls);
    refreshAssistantsAccess();
    auto *footer = new ui::ActionRow(this);
    footer->setObjectName("hnSettingsActionRow");
    m_apply = new ui::WrappingButton(tr("Apply"), this);
    m_apply->setObjectName("hnSettingsApply");
    m_apply->setAutoDefault(false);
    m_apply->setProperty("hnRole", "primary");
    m_apply->style()->unpolish(m_apply);
    m_apply->style()->polish(m_apply);
    m_discard = new ui::WrappingButton(tr("Discard"), this);
    m_discard->setObjectName("hnSettingsDiscard");
    m_discard->setAutoDefault(false);
    m_reset = new ui::WrappingButton(tr("Reset to defaults"), this);
    m_reset->setObjectName("hnSettingsReset");
    m_reset->setAutoDefault(false);
    m_reset->setFlat(true);
    const auto styleReset = [this] { m_reset->setFont(ui::chromeFont(12)); };
    styleReset();
    connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, m_reset, styleReset);
    auto *closeBtn = new ui::WrappingButton(tr("Close"), this);
    footer->addButton(m_discard);
    footer->addButton(m_apply);
    footer->addButton(closeBtn);
    closeBtn->setObjectName("hnSettingsClose");
    // The style's stock close icon is unreadable on light themes; use the themed glyph and retint on theme change.
    auto tintClose = [closeBtn] {
        const int iconPx = ui::chromePx(12);
        closeBtn->setIcon(ui::icon("close", ui::theme().text, iconPx));
        closeBtn->setIconSize(QSize(iconPx, iconPx));
    };
    tintClose();
    connect(m_c, &AppController::themeChanged, closeBtn, tintClose);
    connect(closeBtn, &QPushButton::clicked, this, &SettingsDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, [this] {
        stageCurrentWidgetValues();
        if (!m_draftDirty) return;
        const Settings current = m_c->settings();
        Settings candidate = current;
        bool conflict = false;
        auto merge = [this, &current, &candidate, &conflict](auto member) {
            if (m_draft.*member != m_baseline.*member) {
                if (current.*member != m_baseline.*member && current.*member != m_draft.*member) conflict = true;
                candidate.*member = m_draft.*member;
            }
            else candidate.*member = current.*member;
        };
        merge(&Settings::theme); merge(&Settings::colorScheme); merge(&Settings::notesFolder);
        merge(&Settings::trayEnabled); merge(&Settings::fontSize); merge(&Settings::keybindings);
        merge(&Settings::toolbar); merge(&Settings::stickySize); merge(&Settings::stickyMin);
        merge(&Settings::organizerSize); merge(&Settings::reduceMotion); merge(&Settings::organizerFloating);
        if (m_draft.smartFormatting.mode != m_baseline.smartFormatting.mode) {
            if (current.smartFormatting.mode != m_baseline.smartFormatting.mode && current.smartFormatting.mode != m_draft.smartFormatting.mode) conflict = true;
            candidate.smartFormatting.mode = m_draft.smartFormatting.mode;
        }
        if (m_draft.smartFormatting.rules != m_baseline.smartFormatting.rules) {
            if (current.smartFormatting.rules != m_baseline.smartFormatting.rules && current.smartFormatting.rules != m_draft.smartFormatting.rules) conflict = true;
            candidate.smartFormatting.rules = m_draft.smartFormatting.rules;
        }
        if (conflict) {
            m_baseline = current; m_draft = candidate;
            restoreDraft(m_draft);
            m_baselineFolderText = m_baseline.notesFolder.isEmpty() ? m_c->notesRoot() : m_baseline.notesFolder;
            showNote(tr("Settings changed elsewhere while you were editing. Review the staged values, then Apply or Discard."));
            return;
        }
        auto prefs = m_c->prefs(); prefs.fontSize = candidate.fontSize;
        QStringList failures;
        const bool folderEdited = m_draftFolderText != m_baselineFolderText;
        const bool folderValid = !m_draftFolderText.trimmed().isEmpty() && QDir::isAbsolutePath(m_draftFolderText.trimmed()) &&
            firstRunFolderError(m_draftFolderText).isEmpty();
        if (folderEdited && !folderValid) failures << tr("Choose a valid absolute folder for your notes. Your change is still pending.");
        const bool changedLibrary = QDir::cleanPath(m_baseline.notesFolder) != QDir::cleanPath(candidate.notesFolder);
        bool coreApplied = candidate == current;
        if (!failures.isEmpty()) coreApplied = false;
        else if (!coreApplied) {
            showNote({});
            coreApplied = m_c->applySettingsChecked(candidate, prefs);
            if (!coreApplied && m_note->text().isEmpty()) failures << tr("Settings could not be saved. Your changes are still pending.");
        }
        const bool requestedReadAccess = m_draftReadAccess, requestedWriteAccess = m_draftWriteAccess;
        const bool requestedAutostart = m_draftAutostart;
        if (coreApplied) {
            m_baseline = m_c->settings(); m_draft = m_baseline;
            restoreDraft(m_baseline);
        }
        m_draftReadAccess = requestedReadAccess; m_draftWriteAccess = requestedWriteAccess;
        m_draftAutostart = requestedAutostart;
        if (!m_pluginsPage->applyPendingSettings(&failures)) { /* failed plugin values remain staged */ }
        hn::platform::Autostart autostart;
        if (m_draftAutostart != m_baselineAutostart) {
            const auto result = m_draftAutostart ? autostart.enable() : autostart.disable();
            if (result.ok) m_baselineAutostart = m_draftAutostart; else failures << result.message;
        }
        ReadStatus currentRead = m_c->readAccessStatus();
        WriteStatus currentWrite = m_c->writeAccessStatus();
        const bool folderCommitAllowed = !changedLibrary && coreApplied;
        bool readRevocationAttempted = false;
        if (!requestedReadAccess && (currentRead.accessEnabled || m_readRevocationRetry)) {
            readRevocationAttempted = true;
            const auto error = m_c->setReadAccessEnabled(false);
            m_readRevocationRetry = error == ReadError::PersistenceFailure;
            if (m_readRevocationRetry) m_unsavedReadRevocation = true;
            else if (error == ReadError::None) m_unsavedReadRevocation = false;
            if (error != ReadError::None) failures << readAccessErrorText(error);
        }
        currentRead = m_c->readAccessStatus(); currentWrite = m_c->writeAccessStatus();
        if (!requestedWriteAccess && (currentWrite.accessEnabled || m_writeRevocationRetry || readRevocationAttempted)) {
            const auto error = m_c->setWriteAccessEnabled(false);
            m_writeRevocationRetry = error == ReadError::PersistenceFailure;
            if (m_writeRevocationRetry) m_unsavedWriteRevocation = true;
            else if (error == ReadError::None) m_unsavedWriteRevocation = false;
            if (error != ReadError::None) failures << writeAccessErrorText(error);
        }
        if (folderCommitAllowed && requestedReadAccess && !currentRead.accessEnabled) {
            const auto error = m_c->setReadAccessEnabled(true);
            if (error != ReadError::None) failures << readAccessErrorText(error);
        }
        currentRead = m_c->readAccessStatus(); currentWrite = m_c->writeAccessStatus();
        if (folderCommitAllowed && requestedReadAccess && requestedWriteAccess && currentRead.accessEnabled && !currentWrite.accessEnabled) {
            const auto error = m_c->setWriteAccessEnabled(true);
            if (error != ReadError::None) failures << writeAccessErrorText(error);
        }
        currentRead = m_c->readAccessStatus(); currentWrite = m_c->writeAccessStatus();
        if (changedLibrary && coreApplied) {
            m_baselineReadAccess = m_draftReadAccess = false;
            m_baselineWriteAccess = m_draftWriteAccess = false;
        } else {
            m_baselineReadAccess = currentRead.accessEnabled;
            m_baselineWriteAccess = currentWrite.accessEnabled;
            m_draftReadAccess = requestedReadAccess;
            m_draftWriteAccess = requestedWriteAccess;
        }
        updateDraftState();
        if (!failures.isEmpty()) showNote((m_note->text().isEmpty() ? QString() : m_note->text() + QLatin1Char('\n')) + failures.join(QLatin1Char('\n')));
    });
    connect(m_discard, &QPushButton::clicked, this, [this] { discardDraftChanges(); });
    connect(m_reset, &QPushButton::clicked, this, [this] {
        auto defaults = hn::theme::Config::defaults();
        defaults.notesFolder = m_baseline.notesFolder;
        const auto learning = m_c->settings().smartFormatting;
        defaults.smartFormatting.scores = learning.scores;
        defaults.smartFormatting.seenStyles = learning.seenStyles;
        defaults.smartFormatting.observations = learning.observations;
        restoreDraft(defaults);
        m_draftReadAccess = m_draftWriteAccess = false;
        m_draftAutostart = m_autostart && !m_autostart->isEnabled() ? m_baselineAutostart : false;
        if (m_assistantsRead) { const QSignalBlocker blocker(m_assistantsRead); m_assistantsRead->setChecked(false); }
        if (m_assistantsWrite) { const QSignalBlocker blocker(m_assistantsWrite); m_assistantsWrite->setChecked(false); }
        if (m_autostart) { const QSignalBlocker blocker(m_autostart); m_autostart->setChecked(m_draftAutostart); }
        m_pluginsPage->resetPendingSettings();
        refreshAssistantsAccess();
        updateDraftState();
    });
    auto *footerRow = new QWidget(this);
    footerRow->setObjectName("hnSettingsFooterRow");
    footerRow->setAttribute(Qt::WA_StyledBackground, false);
    auto *footerLayout = new QVBoxLayout(footerRow);
    footerLayout->setContentsMargins(24, 8, 24, 16);
    footerLayout->setSpacing(6);
    auto *autosave = new QLabel(tr("No changes"), footerRow);
    autosave->setObjectName("hnSettingsPendingHint");
    autosave->setProperty("hnRole", "hint");
    autosave->setToolTip(tr("Settings changes stay pending until Apply."));
    autosave->setWordWrap(true);
    const auto stylePendingHint = [autosave] {
        autosave->setFont(ui::chromeFont(12));
        autosave->setStyleSheet(QStringLiteral("font-size: %1px;").arg(ui::chromePx(12)));
    };
    stylePendingHint();
    connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, autosave, stylePendingHint);
    footerLayout->addWidget(autosave);
    auto *statusRow = new QWidget(footerRow);
    statusRow->setObjectName("hnSettingsStatusRow");
    auto *statusLayout = new QHBoxLayout(statusRow);
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->addWidget(autosave, 1);
    statusLayout->addWidget(m_reset, 0, Qt::AlignRight | Qt::AlignVCenter);
    footerLayout->addWidget(statusRow);
    QWidget::setTabOrder(m_reset, m_discard);
    setTabOrder(m_discard, m_apply);
    setTabOrder(m_apply, closeBtn);
    footerLayout->addWidget(footer, 0, Qt::AlignRight);
    lay->addWidget(footerRow);
    connect(m_c, &AppController::themeChanged, this, [this] {
        if (!m_draftDirty) { m_baseline = m_c->settings(); restoreDraft(m_baseline); }
    });
    connect(m_c, &AppController::errorOccurred, this, &SettingsDialog::showNote);
    m_loading = false;
    updateDraftState();
}

bool SettingsDialog::event(QEvent *event) {
    const bool handled = QDialog::event(event);
    if (event->type() == QEvent::ScreenChangeInternal || event->type() == QEvent::LayoutRequest)
        fitAvailableScreen();
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange || event->type() == QEvent::LayoutRequest) {
        if (!m_pageNavigationPending) {
            m_pageNavigationPending = true;
            QTimer::singleShot(0, this, [this] { m_pageNavigationPending = false; updatePageNavigation(); });
        }
    }
    return handled;
}

void SettingsDialog::showEvent(QShowEvent *event) {
    QDialog::showEvent(event);
    if (windowHandle()) windowHandle()->installEventFilter(this);
    fitAvailableScreen();
    updatePageNavigation();
}

void SettingsDialog::reject() {
    if (!m_draftDirty) { QDialog::reject(); return; }
    QMessageBox box(QMessageBox::Question, tr("Pending settings"),
        tr("You have unapplied settings. What would you like to do?"), QMessageBox::NoButton, this);
    auto *applyChoice = box.addButton(tr("Apply"), QMessageBox::AcceptRole);
    auto *discardChoice = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    auto *keepChoice = box.addButton(tr("Keep editing"), QMessageBox::RejectRole);
    box.setDefaultButton(keepChoice);
    box.setEscapeButton(keepChoice);
    box.exec();
    if (box.clickedButton() == applyChoice) {
        m_apply->click();
        if (!m_draftDirty) QDialog::reject();
    } else if (box.clickedButton() == discardChoice) {
        discardDraftChanges();
        if (!m_readRevocationRetry && !m_writeRevocationRetry) QDialog::reject();
        else showNote(tr("Assistant revocation could not be saved yet. Keep Settings open and Apply again to retry."));
    }
}

void SettingsDialog::closeEvent(QCloseEvent *event) {
    if (!m_draftDirty) { QDialog::closeEvent(event); return; }
    event->ignore();
    reject();
}

void SettingsDialog::resizeEvent(QResizeEvent *event) {
    QDialog::resizeEvent(event);
    updatePageNavigation();
}

void SettingsDialog::updatePageNavigation() {
    if (!m_tabs || !m_pageSelector || !m_tabs->tabBar()) return;
    const int selectorMinHeight = m_pageSelector->fontMetrics().height() + 8;
    const bool selectorHeightChanged = m_pageSelector->minimumHeight() != selectorMinHeight;
    if (selectorHeightChanged) {
        m_pageSelector->setMinimumHeight(selectorMinHeight);
        m_pageSelector->updateGeometry();
    }
    const QFontMetrics metrics(m_pageNavigation->font());
    // Ask the active item delegate for its full styled width. Font advances
    // alone miss the item padding, focus treatment, and delegate insets used
    // by QListWidget, which can elide labels after a theme size change.
    int itemWidth = m_pageNavigation->sizeHintForColumn(0);
    if (m_pageNavigation->count() > 0) {
        QListWidgetItem *widestItem = m_pageNavigation->item(0);
        for (int row = 1; row < m_pageNavigation->count(); ++row) {
            auto *candidate = m_pageNavigation->item(row);
            if (metrics.horizontalAdvance(candidate->text()) > metrics.horizontalAdvance(widestItem->text()))
                widestItem = candidate;
        }
        QStyleOptionViewItem option;
        option.initFrom(m_pageNavigation);
        option.rect = QRect(0, 0, itemWidth, metrics.height() + 20);
        option.widget = m_pageNavigation;
        option.font = m_pageNavigation->font();
        option.fontMetrics = metrics;
        option.text = widestItem->text();
        option.features |= QStyleOptionViewItem::HasDisplay;
        option.icon = widestItem->icon();
        option.features |= QStyleOptionViewItem::HasDecoration;
        option.decorationSize = m_pageNavigation->iconSize().isValid()
            ? m_pageNavigation->iconSize() : QSize(ui::chromePx(16), ui::chromePx(16));
        option.state |= QStyle::State_Enabled | QStyle::State_Selected | QStyle::State_HasFocus;
        QStyle *style = m_pageNavigation->style();
        const QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &option, m_pageNavigation);
        const int drawMargin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, &option, m_pageNavigation) + 1;
        const int paintableWidth = textRect.width() - 2 * drawMargin;
        const int labelWidth = metrics.horizontalAdvance(widestItem->text());
        // The delegate size hint excludes the one-pixel border in the focused
        // selected-item rule. Account for the actual styled text draw rect so
        // a scrollbar cannot turn a just-fitting item into an elided label.
        itemWidth += qMax(0, labelWidth - paintableWidth);
    }
    const QMargins wellMargins = m_navigationWell->layout()->contentsMargins();
    const int navigationChrome = wellMargins.left() + wellMargins.right() + 1
        + m_pageNavigation->verticalScrollBar()->sizeHint().width();
    const int navigationWidth = qMax(184, itemWidth + navigationChrome + ui::chromePx(2));
    if (m_navigationWell->width() != navigationWidth) m_navigationWell->setFixedWidth(navigationWidth);
    const int usefulPageWidth = qMax(400, metrics.height() * 12);
    const int compactAt = qMax(720, navigationWidth + usefulPageWidth);
    const bool compact = width() < compactAt;
    if (m_title) m_title->setVisible(compact);
    bool pageHeadingVisibilityChanged = false;
    for (auto *heading : findChildren<QLabel *>("hnSettingsPageHeading")) {
        if (heading->isHidden() == compact) continue;
        heading->setVisible(!compact);
        pageHeadingVisibilityChanged = true;
    }
    for (auto *subtitle : findChildren<QLabel *>("hnSettingsPageSubtitle")) {
        if (subtitle->isHidden() == compact) continue;
        subtitle->setVisible(!compact);
        pageHeadingVisibilityChanged = true;
    }
    const bool tightKeys = compact && height() <= 500 && ui::chromePx(14) >= 24;
    bool pageSpacingChanged = false;
    if (m_keys) {
        if (m_keys->horizontalHeader()->isHidden() == tightKeys) {
            m_keys->horizontalHeader()->setVisible(!tightKeys);
            pageSpacingChanged = true;
        }
        if (auto *keysHint = findChild<QLabel *>(QStringLiteral("hnKeysHint"))) {
            if (keysHint->isHidden() != tightKeys) pageSpacingChanged = true;
            keysHint->setVisible(!tightKeys);
        }
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        auto *scroll = qobject_cast<QScrollArea *>(m_tabs->widget(index));
        auto *content = scroll ? scroll->widget() : m_tabs->widget(index);
        auto *contentLayout = content ? qobject_cast<QVBoxLayout *>(content->layout()) : nullptr;
        if (!contentLayout) continue;
        const int verticalPageMargin = compact ? (tightKeys && index == kKeysTab ? 0 : 16) : 24;
        const QMargins targetMargins(24, verticalPageMargin, 24, verticalPageMargin);
        if (contentLayout->contentsMargins() != targetMargins) {
            contentLayout->setContentsMargins(targetMargins);
            pageSpacingChanged = true;
        }
        if (contentLayout->count() > 2) {
            if (auto *headingGap = contentLayout->itemAt(2)->spacerItem()) {
                const int targetGapHeight = compact ? 0 : 8;
                if (headingGap->sizeHint().height() != targetGapHeight) pageSpacingChanged = true;
                headingGap->changeSize(0, targetGapHeight, QSizePolicy::Minimum, QSizePolicy::Fixed);
            }
        }
        if (pageSpacingChanged) contentLayout->invalidate();
    }
    const bool modeChanged = compact != m_pageSelector->isVisible();
    if (modeChanged) {
        QWidget *focus = QApplication::focusWidget();
        const bool selectorHadFocus = focus == m_pageSelector;
        const bool navigationHadFocus = focus && m_pageNavigation->isAncestorOf(focus);
        m_navigationWell->setVisible(!compact);
        m_pageSelector->setVisible(compact);
        if (compact && navigationHadFocus) m_pageSelector->setFocus(Qt::OtherFocusReason);
        else if (!compact && selectorHadFocus) m_pageNavigation->setFocus(Qt::OtherFocusReason);
    }
    if (modeChanged || selectorHeightChanged || pageHeadingVisibilityChanged || pageSpacingChanged) {
        if (m_tabs->layout()) m_tabs->layout()->activate();
        if (layout()) layout()->activate();
    }
    const auto fitText = [](QPlainTextEdit *editor, int defaultMaximum) {
        if (!editor || editor->height() <= 0 || editor->viewport()->height() <= 0) return;
        const int chrome = qMax(0, editor->height() - editor->viewport()->height());
        const int textHeight = qCeil(editor->document()->documentMargin() * 2 +
            QFontMetricsF(editor->font()).lineSpacing() * 3);
        const int requiredHeight = chrome + textHeight;
        editor->setMinimumHeight(requiredHeight);
        editor->setMaximumHeight(qMax(defaultMaximum, requiredHeight));
    };
    fitText(m_assistantsConfig, 112);
    fitText(m_assistantsInstructions, 88);
}

void SettingsDialog::fitAvailableScreen() {
    if (m_fittingScreen || !screen()) return;
    m_fittingScreen = true;
    if (m_screen != screen()) {
        disconnect(m_screenGeometryConnection);
        m_screen = screen();
        m_screenGeometryConnection = connect(screen(), &QScreen::availableGeometryChanged, this,
                                               [this] { fitAvailableScreen(); });
    }
    const QRect available = screen()->availableGeometry();
    if (available.isEmpty()) { m_fittingScreen = false; return; }
    QSize clientArea = available.size();
    if (windowHandle()) {
        const QMargins frame = windowHandle()->frameMargins();
        clientArea -= QSize(frame.left() + frame.right(), frame.top() + frame.bottom());
    }
    clientArea = clientArea.expandedTo(QSize(1, 1));
    setMinimumSize(qMin(520, clientArea.width()), qMin(460, clientArea.height()));
    setMaximumSize(clientArea);
    resize(qMin(width(), clientArea.width()), qMin(height(), clientArea.height()));
    const QRect frame = frameGeometry();
    const int x = qBound(available.left(), frame.x(), qMax(available.left(), available.right() + 1 - frame.width()));
    const int y = qBound(available.top(), frame.y(), qMax(available.top(), available.bottom() + 1 - frame.height()));
    if (frame.topLeft() != QPoint(x, y)) move(x, y);
    m_fittingScreen = false;
}

QWidget *SettingsDialog::tabAppearance() {
    QVBoxLayout *l;
    auto *w = page(&l, this);
    const auto s = m_c->settings();
    addPageHeading(l, tr("Appearance"), tr("Make your workspace feel familiar."), w);
    m_theme = new QComboBox(w);
    m_theme->setMinimumWidth(190);
    addSettingRow(l, tr("Theme"), tr("Colors and surfaces throughout the app."), m_theme, w);
    l->addSpacing(8);
    // Keep the combo canonical for persistence and compact layouts; SchemeControl exposes one native route at a time.
    m_scheme = new QComboBox(w);
    m_scheme->addItems({tr("System"), tr("Light"), tr("Dark")});
    m_scheme->setCurrentIndex(s.colorScheme == "light" ? 1 : s.colorScheme == "dark" ? 2 : 0);
    m_scheme->setMinimumWidth(190);
    auto *schemeControl = new SchemeControl(m_scheme, w);
    addSettingRow(l, tr("Color scheme"), tr("System follows your desktop appearance."), schemeControl, w);
    l->addSpacing(8);
    auto *trow = new ui::ActionRow(w);
    auto *imp = new ui::WrappingButton(tr("Import theme…"), w);
    auto *exp = new ui::WrappingButton(tr("Export current theme…"), w);
    m_removeTheme = new ui::WrappingButton(tr("Remove"), w);
    m_removeTheme->setToolTip(tr("Apply a different theme before removing the currently applied theme."));
    for (QPushButton *button : QList<QPushButton *>{imp, exp, m_removeTheme}) button->setAutoDefault(false);
    trow->addButton(imp);
    trow->addButton(exp);
    trow->addButton(m_removeTheme);
    l->addSpacing(8);
    m_font = new QSpinBox(w);
    m_font->setAccessibleName(tr("Text size in pixels"));
    auto *fontValue = m_font->findChild<QLineEdit *>();
    fontValue->setAccessibleName(tr("Text size in pixels"));
    fontValue->setAlignment(Qt::AlignCenter);
    m_font->setRange(8, 32);
    m_font->setSuffix(tr(" px"));
    m_font->setValue(m_c->theme().baseSize);
    auto *reset = new ui::WrappingButton(tr("Use theme text size"), w);
    reset->setObjectName("hnThemeDefaultSize");
    reset->setAutoDefault(false);
    reset->setFlat(true);
    auto *sizeControl = new AdaptiveSizeControl(m_font, reset, w);
    addSettingRow(l, tr("Text size"), tr("Scales the interface and note text."), sizeControl, w);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_draft.fontSize = 0;
        const QSignalBlocker blocker(m_font);
        m_font->setValue(m_c->theme().baseSize);
        updateDraftState();
    });
    l->addSpacing(8);
    m_motion = new SwitchCheckBox(w);
    m_motion->setChecked(s.reduceMotion);
    addSettingRow(l, tr("Reduce motion"), tr("Keep state changes clear with less animation."), m_motion, w);
    l->addSpacing(12);
    l->addWidget(section(tr("Theme files"), w));
    l->addWidget(trow);
    l->addWidget(hint(tr("Import a Hyprnotes theme (.json), a base16 scheme (.yaml) or a VS Code color theme (.json), or drop the file here. Selecting a theme stays pending until Apply. Choosing a bundled dark preset switches to Dark; in Light mode dark presets use Modernist colors."), w));
    l->addStretch(1);
    refreshThemes(s.theme);
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this] {
        const QString id = m_theme->currentText();
        m_removeTheme->setEnabled(!isBuiltinTheme(id));
        // A dark-only preset shows its own palette only in Dark mode: picking one while the UI resolves to light switches to Dark.
        const bool systemDark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
        const bool lightNow = m_scheme->currentIndex() == 1 || (m_scheme->currentIndex() == 0 && !systemDark);
        if (isBuiltinTheme(id) && id.compare(QStringLiteral("modernist"), Qt::CaseInsensitive) != 0 && lightNow) {
            QSignalBlocker b(m_scheme);
            m_scheme->setCurrentIndex(2);
        }
        apply();
    });
    connect(imp, &QPushButton::clicked, this, [this] {
        const QString p = ui::chooseOpenFile(this, tr("Import theme"), QString(), tr("Themes (*.json *.yaml *.yml)"));
        if (!p.isEmpty()) importThemeFile(p);
    });
    connect(exp, &QPushButton::clicked, this, [this] {
        const QString p = ui::chooseSaveFile(this, tr("Export theme"), m_theme->currentText() + ".json", tr("Theme (*.json)"));
        if (!p.isEmpty()) exportThemeTo(p);
    });
    connect(m_removeTheme, &QPushButton::clicked, this, [this] {
        QMessageBox box(QMessageBox::Question, tr("Remove theme"),
            tr("Delete the theme \"%1\"?").arg(m_theme->currentText()), QMessageBox::Yes | QMessageBox::No, this);
        box.setDefaultButton(QMessageBox::No);
        box.setEscapeButton(box.button(QMessageBox::No));
        if (box.exec() == QMessageBox::Yes) removeSelectedTheme();
    });
    connect(m_scheme, &QComboBox::currentIndexChanged, this, [this] { apply(); });
    connect(m_font, &QSpinBox::valueChanged, this, [this] { apply(true); });
    connect(m_motion, &QCheckBox::toggled, this, [this] { apply(); });
    return scrollPage(w);
}

QWidget *SettingsDialog::tabNotes() {
    QVBoxLayout *l;
    auto *w = page(&l, this);
    addPageHeading(l, tr("Notes"), tr("Keep capture simple. Add structure when you want it."), w);
    const QString configuredFolder = m_c->settings().notesFolder;
    m_folder = new QLineEdit(configuredFolder.isEmpty() ? m_c->notesRoot() : configuredFolder, w);
    m_folder->setAccessibleName(tr("Notes folder"));
    auto *browse = new QPushButton(tr("Browse…"), w);
    auto *folderControl = new QWidget(w);
    folderControl->setAttribute(Qt::WA_StyledBackground, false);
    folderControl->setProperty("hnRole", "layout");
    auto *row = new QHBoxLayout(folderControl);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addWidget(m_folder, 1);
    row->addWidget(browse);
    addSettingRow(l, tr("Notes folder"), tr("Plain Markdown files in a folder you control. The selected folder takes effect when you Apply; a restart may be required while notes are open."), folderControl, w);
    buildSmartFormattingControls(l, w);
    l->addStretch(1);
    m_baselineFolderText = m_draftFolderText = m_folder->text().trimmed();
    connect(m_folder, &QLineEdit::textChanged, this, [this] { apply(); });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString p = ui::chooseDirectory(this, tr("Notes folder"), m_folder->text());
        if (!p.isEmpty()) { m_folder->setText(p); apply(); }
    });
    return scrollPage(w);
}

QWidget *SettingsDialog::tabBehavior() {
    QVBoxLayout *l;
    auto *w = page(&l, this);
    addPageHeading(l, tr("Behavior"), tr("Choose how Hyprnotes fits into your day."), w);
    m_tray = new QCheckBox(tr("Keep in tray"), w);
    m_tray->setChecked(m_c->settings().trayEnabled);
    addSettingRow(l, tr("Tray"), tr("Keep Hyprnotes in the tray when the organizer is closed. Needs a status-notifier host such as Waybar's tray module. Without one, closing the organizer closes it normally."), m_tray, w);
    l->addSpacing(16);
    m_autostart = new QCheckBox(tr("Start at login"), w);
    hn::platform::Autostart as;
    const auto st = as.state();
    m_autostart->setChecked(st != hn::platform::Autostart::State::Off);
    m_baselineAutostart = m_draftAutostart = st != hn::platform::Autostart::State::Off;
    if (st == hn::platform::Autostart::State::ExternallyManaged) {
        m_autostart->setEnabled(false);
        addSettingRow(l, tr("Startup"), tr("Startup is managed by an entry you created (%1). Hyprnotes will not change it.").arg(as.filePath()), m_autostart, w);
    } else addSettingRow(l, tr("Startup"), tr("Start Hyprnotes in the background when you log in."), m_autostart, w);
    l->addStretch(1);
    connect(m_tray, &QCheckBox::toggled, this, [this] { apply(); });
    connect(m_autostart, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading) return;
        m_draftAutostart = on;
        updateDraftState();
    });
    return scrollPage(w);
}

QWidget *SettingsDialog::tabKeys() {
    QVBoxLayout *l;
    auto *w = page(&l, this);
    addPageHeading(l, tr("Keys"), tr("Set shortcuts for actions and review fixed shortcuts."), w);
    m_keys = new QTableWidget(0, 2, w);
    m_keys->setMinimumHeight(0);
    auto keyTablePolicy = m_keys->sizePolicy();
    keyTablePolicy.setVerticalPolicy(QSizePolicy::Ignored);
    m_keys->setSizePolicy(keyTablePolicy);
    m_keys->setAccessibleName(tr("Keyboard shortcuts"));
    m_keys->setAccessibleDescription(tr("The left column lists actions and the right column contains their shortcuts. Clear a field to unbind it."));
    m_keys->setToolTip(tr("Clear a shortcut field to unbind it."));
    m_keys->installEventFilter(this);
    m_keys->setHorizontalHeaderLabels({tr("Action"), tr("Shortcut")});
    m_keys->verticalHeader()->hide();
    m_keys->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    connect(m_keys->horizontalHeader(), &QHeaderView::sectionResized, this, [this] { resizeKeyRows(); });
    m_keys->setSelectionMode(QAbstractItemView::NoSelection);
    const auto kb = m_c->effectiveBindings();
    auto addRow = [&](const QString &id, const QString &label, const QKeySequence &ks, const QString &pluginDefault) {
        const int r = m_keys->rowCount();
        m_keys->insertRow(r);
        auto *name = new QTableWidgetItem(label);
        name->setData(Qt::UserRole, id);
        name->setData(Qt::UserRole + 1, pluginDefault);
        name->setData(Qt::UserRole + 2, ks.toString(QKeySequence::PortableText));   // shown value: only a changed row is saved
        name->setFlags(Qt::ItemIsEnabled);
        m_keys->setItem(r, 0, name);
        auto *ed = new QKeySequenceEdit(ks, m_keys);   // few fixed rows: acceptable, unlike the note list
        ed->setAccessibleName(label);
        ed->findChild<QLineEdit *>()->setAccessibleName(label);
        ed->setMaximumSequenceLength(1);
        ed->installEventFilter(this);
        m_keys->setCellWidget(r, 1, ed);
        connect(ed, &QKeySequenceEdit::editingFinished, this, [this] { apply(); });
    };
    for (const auto &a : ui::actionNames()) addRow(a.first, tr(a.second.toUtf8().constData()), kb.value(a.first), {});
    if (m_c->plugins().active()) {   // plugin commands share the same keybinding system
        const auto pk = m_c->plugins().pluginKeys();
        for (const auto &a : m_c->plugins().commands())
            addRow(QStringLiteral("plugin:") + a.qid, tr("Plugin: %1: %2").arg(a.pluginName, a.title), pk.value(QStringLiteral("plugin:") + a.qid), a.key);
    }
    const auto addReference = [this](const QString &label, const QString &shortcut, const QString &context) {
        const int row = m_keys->rowCount();
        m_keys->insertRow(row);
        auto *name = new QTableWidgetItem(label);
        auto *key = new QTableWidgetItem(shortcut);
        for (auto *item : {name, key}) {
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            item->setToolTip(context);
        }
        m_keys->setItem(row, 0, name);
        m_keys->setItem(row, 1, key);
    };
    const auto fixed = tr("Fixed shortcut.");
    addReference(tr("Open Keys settings"), QStringLiteral("F1"), fixed);
    addReference(tr("Rename note (organizer)"), QStringLiteral("F2"), fixed);
    addReference(tr("Hide toolbar"), QStringLiteral("Esc"), fixed);
    const auto typing = tr("Type at the start of a line in visual mode.");
    addReference(tr("Type a heading"), tr("# + Space"), typing);
    addReference(tr("Type a bulleted list"), tr("- + Space"), typing);
    addReference(tr("Type a task"), tr("[ ] + Space"), typing);
    addReference(tr("Type a quote"), tr("> + Space"), typing);
    resizeKeyRows();
    l->addWidget(m_keys, 1);
    auto *keysHint = hint(tr("Clear a field to unbind."), w);
    keysHint->setObjectName(QStringLiteral("hnKeysHint"));
    l->addWidget(keysHint);
    return w;
}

QWidget *SettingsDialog::tabAssistants() {
    QVBoxLayout *l;
    auto *w = page(&l, this);
    l->setContentsMargins(24, 20, 24, 20);
    l->setSpacing(8);
    addPageHeading(l, tr("Assistants"), tr("Control how connected assistants can work with your notes."), w);
    l->addWidget(section(tr("Read access"), w));
    m_assistantsLibrary = hint({}, w);
    m_assistantsLibrary->setObjectName(QStringLiteral("hnAssistantsLibrary"));
    l->addWidget(m_assistantsLibrary);
    m_assistantsRead = new QCheckBox(tr("Allow read access"), w);
    m_assistantsRead->setObjectName(QStringLiteral("hnAssistantsReadAccess"));
    l->addWidget(m_assistantsRead);
    m_assistantsWrite = new QCheckBox(tr("Allow assistant editing"), w);
    m_assistantsWrite->setObjectName(QStringLiteral("hnAssistantsWriteAccess"));
    m_assistantsWrite->setAccessibleName(tr("Allow assistant editing"));
    m_assistantsWrite->setEnabled(false);
    l->addWidget(m_assistantsWrite);
    l->addWidget(hint(tr("Read access and assistant editing are separate permissions. For append or update, read the note again to get a fresh writeRevision."), w));
    m_assistantsStatus = hint({}, w);
    m_assistantsStatus->setObjectName(QStringLiteral("hnAssistantsAccessStatus"));
    l->addWidget(m_assistantsStatus);
    l->addSpacing(8);
    l->addWidget(section(tr("Connection"), w));
    l->addWidget(hint(tr("Add this server to your MCP client. The app supplies its private local connection automatically; no token or secret belongs in client settings."), w));
    m_assistantsConfig = new QPlainTextEdit(w);
    m_assistantsConfig->setObjectName(QStringLiteral("hnAssistantsConnectionConfig"));
    m_assistantsConfig->setAccessibleName(tr("MCP connection configuration"));
    m_assistantsConfig->setReadOnly(true);
    m_assistantsConfig->setFocusPolicy(Qt::StrongFocus);
    m_assistantsConfig->setTabChangesFocus(true);
    m_assistantsConfig->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_assistantsConfig->setMaximumHeight(112);
    m_assistantsConfig->setPlainText(QStringLiteral(
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"hyprnotes-mcp\": {\n"
        "      \"command\": \"hyprnotes-mcp\"\n"
        "    }\n"
        "  }\n"
        "}"));
    l->addWidget(m_assistantsConfig);
    l->addWidget(hint(tr("Tools: get_status, search_notes, read_note, create_note, append_note, update_note, get_operation_status. Editing requires the separate permission above."), w));
    m_assistantsInstructions = new QPlainTextEdit(w);
    m_assistantsInstructions->setObjectName(QStringLiteral("hnAssistantsInstructions"));
    m_assistantsInstructions->setAccessibleName(tr("Assistant usage instructions"));
    m_assistantsInstructions->setReadOnly(true);
    m_assistantsInstructions->setFocusPolicy(Qt::StrongFocus);
    m_assistantsInstructions->setTabChangesFocus(true);
    m_assistantsInstructions->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_assistantsInstructions->setMaximumHeight(88);
    m_assistantsInstructions->setPlainText(tr("Use get_status for writeEpoch and a new operationId for each new write. Use read_note for a fresh writeRevision before append or update. After a timeout, call get_operation_status with the same key; if its epoch expired, reread or search and reconcile before starting a new intent."));
    l->addWidget(m_assistantsInstructions);
    l->addStretch(1);
    connect(m_assistantsRead, &QCheckBox::toggled, this, [this](bool enabled) {
        if (m_loading) return;
        m_draftReadAccess = enabled;
        if (!enabled) m_draftWriteAccess = false;
        updateDraftState();
        refreshAssistantsAccess();
    });
    connect(m_assistantsWrite, &QCheckBox::toggled, this, [this](bool enabled) {
        if (m_loading) return;
        m_draftWriteAccess = enabled;
        updateDraftState();
        refreshAssistantsAccess();
    });
    return scrollPage(w);
}

void SettingsDialog::refreshAssistantsAccess() {
    if (!m_assistantsRead || !m_assistantsWrite || !m_assistantsStatus || !m_assistantsLibrary) return;
    const ReadStatus status = m_c->readAccessStatus();
    const WriteStatus writeStatus = m_c->writeAccessStatus();
    const QString libraryName = QFileInfo(m_c->notesRoot()).fileName();
    m_assistantsLibrary->setText(tr("Current library: %1").arg(libraryName.isEmpty() ? tr("Notes") : libraryName));
    if (!m_accessStatusKnown) {
        m_baselineReadAccess = m_draftReadAccess = status.accessEnabled;
        m_baselineWriteAccess = m_draftWriteAccess = writeStatus.accessEnabled;
        m_accessStatusKnown = true;
    } else {
        if (m_lastEffectiveReadAccess && !status.accessEnabled) {
            m_baselineReadAccess = m_draftReadAccess = false;
            m_baselineWriteAccess = m_draftWriteAccess = false;
        } else if (m_lastEffectiveWriteAccess && !writeStatus.accessEnabled) {
            m_baselineWriteAccess = m_draftWriteAccess = false;
        }
        if (m_draftReadAccess == m_baselineReadAccess)
            m_baselineReadAccess = m_draftReadAccess = status.accessEnabled;
        if (m_draftWriteAccess == m_baselineWriteAccess)
            m_baselineWriteAccess = m_draftWriteAccess = writeStatus.accessEnabled;
    }
    m_lastEffectiveReadAccess = status.accessEnabled;
    m_lastEffectiveWriteAccess = writeStatus.accessEnabled;
    { const QSignalBlocker blocker(m_assistantsRead); m_assistantsRead->setChecked(m_draftReadAccess); }
    { const QSignalBlocker blocker(m_assistantsWrite); m_assistantsWrite->setChecked(m_draftWriteAccess); }
    m_assistantsWrite->setEnabled(m_draftReadAccess);
    m_assistantsStatus->setText((m_draftReadAccess != status.accessEnabled || m_draftWriteAccess != writeStatus.accessEnabled)
        ? tr("Access changes are pending. Effective permissions remain unchanged until Apply.")
        : !status.accessEnabled
            ? tr("Read access is disabled. Assistant editing permission is unavailable.")
        : writeStatus.accessEnabled
            ? tr("Read access and assistant editing permission are enabled for this library.")
            : tr("Read access is enabled. Assistant editing permission is disabled."));
}

QString SettingsDialog::writeAccessErrorText(ReadError error) const {
    switch (error) {
    case ReadError::None: return {};
    case ReadError::Disabled: return tr("Could not enable assistant editing because read access is disabled.");
    case ReadError::PersistenceFailure: return tr("Could not change assistant editing permission because it could not be saved.");
    case ReadError::LibraryChanged: return tr("Could not enable assistant editing because the notes library changed.");
    case ReadError::InvalidPath: return tr("Could not change assistant editing permission because the library path is invalid.");
    case ReadError::Missing: return tr("Could not change assistant editing permission because the library is missing.");
    case ReadError::NotMarkdown: return tr("Could not change assistant editing permission for this content.");
    case ReadError::Unreadable: return tr("Could not enable assistant editing because the library is unreadable.");
    case ReadError::TooLarge: return tr("Could not change assistant editing permission because the content exceeds the limit.");
    case ReadError::ServiceUnavailable: return tr("Could not enable assistant editing because the local service could not start.");
    case ReadError::Io: return tr("Could not change assistant editing permission because of a local I/O error.");
    case ReadError::UnsupportedPlatform: return tr("Assistant editing permission is unavailable on this platform.");
    case ReadError::InvalidUtf8: return tr("Could not change assistant editing permission because the content is not valid UTF-8.");
    }
    return tr("Could not change assistant editing permission.");
}

QString SettingsDialog::readAccessErrorText(ReadError error) const {
    switch (error) {
    case ReadError::None: return {};
    case ReadError::Disabled: return tr("Could not enable read access: access is unavailable.");
    case ReadError::PersistenceFailure: return tr("Could not change read access because the permission could not be saved.");
    case ReadError::ServiceUnavailable: return tr("Could not enable read access because the local service could not start.");
    case ReadError::LibraryChanged: return tr("Could not enable read access because the notes library changed.");
    case ReadError::InvalidPath: return tr("Could not change read access because the library path is invalid.");
    case ReadError::Missing: return tr("Could not change read access because the library is missing.");
    case ReadError::NotMarkdown: return tr("Could not change read access because the requested content is not Markdown.");
    case ReadError::Unreadable: return tr("Could not change read access because the library is not readable.");
    case ReadError::TooLarge: return tr("Could not change read access because the content exceeds the read limit.");
    case ReadError::Io: return tr("Could not change read access because of a local I/O error.");
    case ReadError::UnsupportedPlatform: return tr("Read access is unavailable on this platform.");
    case ReadError::InvalidUtf8: return tr("Could not change read access because the content is not valid UTF-8.");
    }
    return tr("Could not change read access.");
}

void SettingsDialog::refreshThemes(const QString &select) {
    QSignalBlocker b(m_theme);
    m_theme->clear();
    m_theme->addItems(hn::theme::listThemes());
    const int i = m_theme->findText(select);
    m_theme->setCurrentIndex(i < 0 ? 0 : i);
    m_removeTheme->setEnabled(!isBuiltinTheme(m_theme->currentText()));
}

void SettingsDialog::syncAppearanceFromController() {
    const QSignalBlocker fontBlock(m_font), schemeBlock(m_scheme), motionBlock(m_motion);
    const auto settings = m_c->settings();
    m_font->setValue(m_c->theme().baseSize);
    m_scheme->setCurrentIndex(settings.colorScheme == "light" ? 1 : settings.colorScheme == "dark" ? 2 : 0);
    m_motion->setChecked(settings.reduceMotion);
    refreshThemes(settings.theme);
    QTimer::singleShot(0, this, [this] { updatePageNavigation(); });
}

void SettingsDialog::resizeKeyRows() {
    m_keys->resizeRowsToContents();
    for (int r = 0; r < m_keys->rowCount(); ++r)
        if (auto *editor = m_keys->cellWidget(r, 1))
            m_keys->setRowHeight(r, qMax(m_keys->rowHeight(r), editor->sizeHint().height() + 2));
}

bool SettingsDialog::eventFilter(QObject *watched, QEvent *event) {
    for (auto *combo : {m_pageSelector, m_scheme, m_theme}) {
        if (!combo) continue;
        const bool popupVisible = combo->view()->isVisible();
        const bool popupTarget = watched == combo || watched == combo->view() ||
            watched == combo->view()->window() || watched == windowHandle();
        const bool focusedCombo = combo->isVisible() && combo->hasFocus();
        const bool target = popupVisible ? popupTarget
            : focusedCombo && (watched == combo || watched == windowHandle());
        if (!target) continue;
        if (event->type() == QEvent::ShortcutOverride) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                key->accept();
                return true;
            }
        }
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (popupVisible) {
                    // Commit the highlighted row before hiding the popup; platform routing can
                    // deliver the confirmation to the parent dialog instead of the combo.
                    const QModelIndex selected = combo->view()->currentIndex();
                    if (selected.isValid() && selected.model() == combo->model())
                        combo->setCurrentIndex(selected.row());
                    combo->hidePopup();
                }
                key->accept();
                return true;
            }
        }
    }
    if (auto *editor = qobject_cast<QKeySequenceEdit *>(watched); editor && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            focusNextPrevChild(key->key() != Qt::Key_Backtab && !key->modifiers().testFlag(Qt::ShiftModifier));
            return true;
        }
    }
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange || event->type() == QEvent::Show) {
        // Theme notification precedes sliced QSS/font polish. Measure after the editors receive it.
        if (!m_keysResizePending) {
            m_keysResizePending = true;
            QTimer::singleShot(0, this, [this] { m_keysResizePending = false; resizeKeyRows(); });
        }
    }
    return QDialog::eventFilter(watched, event);
}

QString SettingsDialog::note() const { return m_note->text(); }

void SettingsDialog::showNote(const QString &message) {
    m_note->setText(message);
    m_note->setVisible(!message.isEmpty());
}

bool SettingsDialog::importThemeFile(const QString &path) {
    QString name, error;
    QStringList warnings;
    if (!hn::theme::importTheme(path, &name, &error, &warnings)) {
        showNote(tr("Theme not imported: %1").arg(error)); return false;
    }
    refreshThemes(name);
    m_draft.theme = name;
    const bool systemDark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    const bool lightNow = m_scheme->currentIndex() == 1 || (m_scheme->currentIndex() == 0 && !systemDark);
    if (isBuiltinTheme(name) && name.compare(QStringLiteral("modernist"), Qt::CaseInsensitive) != 0 && lightNow)
        m_scheme->setCurrentIndex(2);
    apply();
    showNote(tr("Imported theme \"%1\". Selection is pending until Apply.%2").arg(name,
        warnings.isEmpty() ? QString() : QStringLiteral("\n") + warnings.join(QStringLiteral("\n"))));
    return true;
}

bool SettingsDialog::exportThemeTo(const QString &path) {
    QString err;
    const bool ok = hn::theme::exportTheme(m_theme->currentText(), path, &err);
    showNote(ok ? tr("Exported \"%1\" to %2.").arg(m_theme->currentText(), path) : tr("Export failed: %1").arg(err));
    return ok;
}

bool SettingsDialog::removeSelectedTheme() {
    const QString name = m_theme->currentText();
    if (name == m_baseline.theme || name == m_c->settings().theme) {
        showNote(tr("Choose and apply another theme before removing \"%1\".").arg(name)); return false;
    }
    QString err;
    if (!hn::theme::removeTheme(name, &err)) { showNote(tr("Could not remove: %1").arg(err)); return false; }
    refreshThemes("modernist");
    if (m_draft.theme == name) { m_draft.theme = QStringLiteral("modernist"); apply(); }
    showNote(tr("Removed theme \"%1\". Any fallback selection is pending until Apply.").arg(name));
    return true;
}

void SettingsDialog::showTab(int i) { m_tabs->setCurrentIndex(i); }

void SettingsDialog::dragEnterEvent(QDragEnterEvent *e) {
    if (!AppController::themeFileFromMime(e->mimeData()).isEmpty() || !AppController::pluginPathFromMime(e->mimeData()).isEmpty()) e->acceptProposedAction();
}

void SettingsDialog::dropEvent(QDropEvent *e) {
    if (const QString p = AppController::themeFileFromMime(e->mimeData()); !p.isEmpty()) { e->acceptProposedAction(); importThemeFile(p); return; }
    if (const QString p = AppController::pluginPathFromMime(e->mimeData()); !p.isEmpty()) {
        e->acceptProposedAction();
        showTab(kPluginsTab);
        QTimer::singleShot(0, this, [this, p] { m_pluginsPage->installPath(p); });   // after the drop handler returns: the consent dialog is modal
    }
}

void SettingsDialog::apply(bool fontEdited) {
    if (m_loading) return;
    Settings s = m_draft;
    s.theme = m_theme->currentText().isEmpty() ? s.theme : m_theme->currentText();
    s.colorScheme = m_scheme->currentIndex() == 1 ? "light" : m_scheme->currentIndex() == 2 ? "dark" : "system";
    s.reduceMotion = m_motion->isChecked();
    s.trayEnabled = m_tray->isChecked();
    const QString folder = m_folder->text().trimmed();
    m_draftFolderText = folder;
    if (QDir::isAbsolutePath(folder)) {
        const QString clean = QDir::cleanPath(folder);
        s.notesFolder = (clean == QDir::cleanPath(m_c->notesRoot()) && m_baseline.notesFolder != clean)
            ? m_baseline.notesFolder : clean;
    }
    for (int r = 0; r < m_keys->rowCount(); ++r) {
        const QString id = m_keys->item(r, 0)->data(Qt::UserRole).toString();
        if (id.isEmpty()) continue; // fixed shortcuts and Markdown typing tips are reference rows
        const QKeySequence ks = static_cast<QKeySequenceEdit *>(m_keys->cellWidget(r, 1))->keySequence();
        const QString portable = ks.toString(QKeySequence::PortableText);
        const QString defaultValue = id.startsWith(QLatin1String("plugin:"))
            ? m_keys->item(r, 0)->data(Qt::UserRole + 1).toString()
            : ui::defaultKey(id).toString(QKeySequence::PortableText);
        if (portable == defaultValue) s.keybindings.remove(id);
        else if (m_baseline.keybindings.contains(id) &&
                 portable == m_baseline.keybindings.value(id).toString(QKeySequence::PortableText))
            s.keybindings[id] = m_baseline.keybindings.value(id);
        else s.keybindings[id] = ks;
    }
    if (fontEdited) s.fontSize = m_font->value();
    m_draft = s;
    updateDraftState();
}

void SettingsDialog::updateDraftState() {
    m_draftDirty = !(m_draft == m_baseline) || m_draftReadAccess != m_baselineReadAccess ||
        m_draftWriteAccess != m_baselineWriteAccess || m_draftAutostart != m_baselineAutostart ||
        (m_pluginsPage && m_pluginsPage->hasPendingSettings()) || m_draftFolderText != m_baselineFolderText ||
        m_readRevocationRetry || m_writeRevocationRetry;
    if (m_apply) m_apply->setEnabled(m_draftDirty);
    if (m_discard) m_discard->setEnabled(m_draftDirty);
    if (auto *hint = findChild<QLabel *>("hnSettingsPendingHint"))
        hint->setText(m_draftDirty ? tr("Pending") : tr("No changes"));
}

void SettingsDialog::stageCurrentWidgetValues() {
    if (m_loading) return;
    m_font->interpretText();
    apply(false);
}

void SettingsDialog::restoreDraft(const Settings &settings) {
    m_draft = settings;
    const QSignalBlocker b1(m_scheme), b2(m_theme), b3(m_font), b4(m_motion), b5(m_tray), b6(m_folder);
    m_scheme->setCurrentIndex(settings.colorScheme == "light" ? 1 : settings.colorScheme == "dark" ? 2 : 0);
    if (auto *group = findChild<QButtonGroup *>(QStringLiteral("hnSchemeControlGroup")))
        if (auto *button = group->button(m_scheme->currentIndex())) button->setChecked(true);
    m_font->setValue(settings.fontSize ? settings.fontSize : m_c->theme().baseSize);
    m_motion->setChecked(settings.reduceMotion);
    m_tray->setChecked(settings.trayEnabled);
    m_draftReadAccess = m_baselineReadAccess;
    m_draftWriteAccess = m_baselineWriteAccess;
    if (m_assistantsRead) { const QSignalBlocker blocker(m_assistantsRead); m_assistantsRead->setChecked(m_draftReadAccess); }
    if (m_assistantsWrite) { const QSignalBlocker blocker(m_assistantsWrite); m_assistantsWrite->setChecked(m_draftWriteAccess); }
    m_draftAutostart = m_baselineAutostart;
    if (m_autostart) { const QSignalBlocker blocker(m_autostart); m_autostart->setChecked(m_draftAutostart); }
    m_folder->setText(settings.notesFolder.isEmpty() ? m_c->notesRoot() : settings.notesFolder);
    m_draftFolderText = m_baselineFolderText = m_folder->text().trimmed();
    if (m_keys) {
        const auto pluginKeys = m_c->plugins().pluginKeys();
        for (int row = 0; row < m_keys->rowCount(); ++row) {
            const QString id = m_keys->item(row, 0)->data(Qt::UserRole).toString();
            if (id.isEmpty()) continue;
            auto *editor = qobject_cast<QKeySequenceEdit *>(m_keys->cellWidget(row, 1));
            if (!editor) continue;
            QKeySequence value;
            if (settings.keybindings.contains(id)) value = settings.keybindings.value(id);
            else if (id.startsWith(QLatin1String("plugin:"))) value = QKeySequence(m_keys->item(row, 0)->data(Qt::UserRole + 1).toString());
            else value = ui::defaultKey(id);
            editor->setKeySequence(value);
            m_keys->item(row, 0)->setData(Qt::UserRole + 2, value.toString(QKeySequence::PortableText));
        }
    }
    refreshThemes(settings.theme);
    refreshSmartFormattingControls();
    updateDraftState();
}

void SettingsDialog::discardDraftChanges() {
    const bool readRevocationWasUnsaved = m_unsavedReadRevocation || m_readRevocationRetry;
    const bool writeRevocationWasUnsaved = m_unsavedWriteRevocation || m_writeRevocationRetry;
    // Discard cancels retry intent, but never restores permissions that were already revoked at runtime.
    m_readRevocationRetry = m_writeRevocationRetry = false;
    if (m_pluginsPage) m_pluginsPage->discardPendingSettings();
    m_baseline = m_c->settings();
    hn::platform::Autostart autostart;
    m_baselineAutostart = m_draftAutostart = autostart.state() != hn::platform::Autostart::State::Off;
    m_accessStatusKnown = false;
    refreshAssistantsAccess();
    restoreDraft(m_baseline);
    updateDraftState();
    if (readRevocationWasUnsaved || writeRevocationWasUnsaved)
        showNote(tr("Assistant access is disabled for this run, but its revocation could not be saved. It may be restored the next time the app starts."));
}

} // namespace hn::app
