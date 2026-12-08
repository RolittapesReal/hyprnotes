#include "status_strip.h"
#include "controller.h"
#include "action_row.h"
#include <QApplication>
#include <QButtonGroup>
#include <QScrollArea>
#include <QScrollBar>
#include <QHBoxLayout>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

using namespace hn::editor;

namespace hn::app {

namespace {
class StateDot : public QWidget {
public:
    QColor color;
    bool saved = false;
    explicit StateDot(QWidget *p) : QWidget(p) { setFixedSize(8, 8); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (saved) {
            painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(QPolygonF{QPointF(1, 4), QPointF(3, 6), QPointF(7, 1.5)});
        } else {
            painter.setPen(Qt::NoPen); painter.setBrush(color);
            painter.drawEllipse(QRectF(1, 1, 6, 6));
        }
    }
};
}

StatusStrip::StatusStrip(AppController *c, QWidget *parent) : QWidget(parent), m_c(c) {
    setObjectName("hnStatusStrip");
    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName("hnStatusScroll");
    m_scroll->viewport()->setObjectName("hnStatusViewport");
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidgetResizable(false);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    m_content = new QWidget;
    m_content->setObjectName("hnStatusContent");
    m_content->installEventFilter(this);
    m_scroll->setWidget(m_content);
    auto *row = m_content;
    m_dot = new StateDot(row);
    m_label = new QLabel(row);
    m_label->setObjectName("hnSaveState");
    m_label->setWordWrap(true);
    m_detail = new ui::ElidedLabel(row);
    m_chip = new QLabel(tr("Source"), row);
    m_chip->setObjectName("hnSourceBadge");
    m_hint = new QLabel(tr("F1 · Keys"), row);
    m_hint->setObjectName("hnShortcutHint");
    m_hint->setToolTip(tr("Settings → Keys (F1)"));
    m_modeGroup = new QButtonGroup(this);
    m_modeGroup->setExclusive(true);
    m_modeVisual = new QPushButton(tr("Visual"), row);
    m_modeVisual->setObjectName("hnModeVisual");
    m_modeVisual->setAccessibleName(tr("Visual editing mode"));
    m_modeVisual->setCheckable(true);
    m_modeSource = new QPushButton(tr("Source"), row);
    m_modeSource->setObjectName("hnModeSource");
    m_modeSource->setAccessibleName(tr("Source editing mode"));
    m_modeSource->setCheckable(true);
    for (auto *button : {m_modeVisual, m_modeSource}) {
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::StrongFocus);
        m_modeGroup->addButton(button);
    }
    connect(m_modeVisual, &QPushButton::clicked, this, [this] {
        if (!m_s || m_s->editor()->mode() == Mode::Visual) return;
        m_s->editor()->setMode(Mode::Visual);
        m_s->editor()->activeEdit()->setFocus(Qt::MouseFocusReason);
    });
    connect(m_modeSource, &QPushButton::clicked, this, [this] {
        if (!m_s || m_s->editor()->mode() == Mode::Source) return;
        m_s->editor()->setMode(Mode::Source);
        m_s->editor()->activeEdit()->setFocus(Qt::MouseFocusReason);
    });
    auto *actions = new ui::ActionRow(m_content);
    m_actions = actions;
    m_actions->installEventFilter(this);
    auto add = [&](const QString &name, const QString &text, std::function<void()> fn) {
        auto *b = new ui::WrappingButton(text, m_actions);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("hnName", name);
        connect(b, &QPushButton::clicked, this, [fn] { fn(); });
        m_buttons.insert(name, b);
        actions->addButton(b);
    };
    add("retry", tr("Retry"), [this] { if (m_s) m_s->retry(); });
    add("reload", tr("Reload from disk"), [this] { if (m_s) m_s->reload(); });
    add("copy", tr("Save mine as copy"), [this] { if (m_s) m_s->saveLocalCopy(); });
    add("replace", tr("Replace disk"), [this] { if (m_s) m_s->replaceDisk(); });
    add("recreate", tr("Recreate file"), [this] { if (m_s) m_s->recreate(); });
    add("discard", tr("Discard edits"), [this] { if (m_s) m_c->discardNote(m_s->rel()); });
    m_actions->hide();
    if (parent) parent->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (now && m_content->isAncestorOf(now)) m_scroll->ensureWidgetVisible(now, 0, 0);
    });
    m_flashTimer.setSingleShot(true);
    m_flashTimer.setInterval(6000);
    connect(&m_flashTimer, &QTimer::timeout, this, [this] { m_flash.clear(); refresh(); });
    connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, this, &StatusStrip::refresh);
    refresh();
}

QPushButton *StatusStrip::button(const QString &name) const { return m_buttons.value(name); }

void StatusStrip::setModeControlsEnabled(bool enabled) {
    if (m_modeControlsEnabled == enabled) return;
    m_modeControlsEnabled = enabled;
    refresh();
}

void StatusStrip::setSession(NoteSession *s) {
    for (const auto &c : std::as_const(m_conns)) disconnect(c);
    m_conns.clear();
    m_s = s;
    if (s) {
        m_conns << connect(s, &NoteSession::statusChanged, this, &StatusStrip::refresh);
        m_conns << connect(s->editor(), &NoteEditor::modeChanged, this, &StatusStrip::refresh);
        m_conns << connect(s->editor(), &NoteEditor::switchRefused, this, &StatusStrip::flash);
    }
    refresh();
}

void StatusStrip::setHeightBudget(int height) {
    if (m_heightBudget == height) return;
    m_heightBudget = height;
    relayout();
}

void StatusStrip::flash(const QString &message) {
    m_flash = message;
    m_flashTimer.start();
    refresh();
}

void StatusStrip::refresh() {
    if (m_refreshBusy) return;
    m_refreshBusy = true;
    const auto &t = ui::theme();
    const auto surfaces = hn::theme::surfaces(t);
    setStyleSheet(QStringLiteral("QWidget#hnStatusStrip, QScrollArea#hnStatusScroll, QWidget#hnStatusViewport, QWidget#hnStatusContent { background: %1; }")
        .arg(hn::theme::surfaces(t).panel.name()));
    using St = NoteSession::State;
    m_label->setFont(ui::labelFont(qMax(10, t.baseSize - 5)));
    m_detail->setTextFont(ui::uiFont(qMax(12, t.baseSize - 2)));
    m_chip->setFont(ui::labelFont(qMax(9, t.baseSize - 5)));
    m_hint->setFont(ui::labelFont(qMax(9, t.baseSize - 5)));
    for (auto *button : m_buttons) button->setFont(ui::uiFont(t.baseSize, QFont::DemiBold));
    for (auto *button : {m_modeVisual, m_modeSource}) {
        button->setFont(ui::labelFont(qMax(10, t.baseSize - 4)));
        button->setStyleSheet(QString(
            "QPushButton { color: %1; background: transparent; border: 1px solid transparent; min-height: 0; padding: 0 8px; }"
            "QPushButton:hover { background: %2; }"
            "QPushButton:checked { color: %3; background: %4; border-color: %5; }"
            "QPushButton:focus { border: 2px solid %6; padding: 0 7px; }")
            .arg(t.muted.name(), surfaces.hover.name(), t.text.name(), surfaces.control.name(),
                 surfaces.quietBoundary.name(), t.accent.name()));
        button->setFixedHeight(qMax(18, button->fontMetrics().height() + 4));
    }
    m_hint->setStyleSheet(QString("color: %1; background: transparent;").arg(t.muted.name()));
    QString label, detail;
    QColor labelColor = t.muted;
    bool problem = false;
    QStringList show;
    if (m_s) {
        label = m_s->stateLabel();
        detail = m_s->detail();
        switch (m_s->state()) {
        case St::Failed: problem = true; show = {"retry", "discard"}; labelColor = t.danger; break;
        case St::Conflict: problem = true; show = {"reload", "copy", "replace"}; labelColor = t.danger; break;
        case St::Removed: problem = true; show = {"recreate", "discard"}; labelColor = t.danger; break;
        default: break;
        }
        const bool source = m_s->editor()->mode() == Mode::Source;
        m_modeVisual->setChecked(!source);
        m_modeSource->setChecked(source);
        if (detail.isEmpty() && source) detail = m_s->editor()->modeReason();
        m_chip->setStyleSheet(QString("background: %1; color: %2; border: 1px solid %3; padding: 1px 6px;")
                                  .arg(surfaces.control.name(), t.muted.name(), surfaces.quietBoundary.name()));
    } else {
        m_chip->hide();
    }
    if (!m_flash.isEmpty()) detail = m_flash;
    m_label->setStyleSheet(QString("color: %1; background: transparent;").arg(labelColor.name()));
    m_label->setText(label);
    m_detail->setText(detail);
    m_detail->setColor(problem ? t.text : t.muted);
    for (auto it = m_buttons.begin(); it != m_buttons.end(); ++it) it.value()->setVisible(show.contains(it.key()));
    m_actions->setVisible(problem);
    setAccessibleName(tr("Save status: %1 %2").arg(label, detail));
    relayout();
    QColor dc = t.muted;
    if (m_s) {
        switch (m_s->state()) {
        case St::Clean: dc = t.success; break;
        case St::Dirty: dc = t.muted; break;
        case St::Saving: dc = t.text; break;
        default: dc = t.danger; break;
        }
    }
    static_cast<StateDot *>(m_dot)->color = dc;
    static_cast<StateDot *>(m_dot)->saved = m_s && m_s->state() == St::Clean;
    m_dot->update();
    update();
    m_refreshBusy = false;
}

int StatusStrip::layoutContent(int width) {
    const int pad = 8, gap = 8, available = qMax(1, width - 2 * pad);
    const bool modeChoices = !m_modeVisual->isHidden() && !m_modeSource->isHidden();
    const int modeGap = 2;
    const int modeWidth = modeChoices ? m_modeVisual->sizeHint().width() + modeGap + m_modeSource->sizeHint().width() : 0;
    const int labelW = qMin(available - 16 - (modeChoices ? modeWidth + gap : 0), m_label->sizeHint().width());
    const int labelH = qMax(kRow - 8, m_label->heightForWidth(qMax(1, labelW)));
    m_dot->move(pad, 4 + (labelH - 8) / 2);
    m_label->setGeometry(pad + 16, 4, qMax(1, labelW), labelH);
    int x = pad + 16 + labelW + gap, y = 4, rowH = labelH;
    for (auto *item : {m_chip, m_hint}) {
        if (item->isHidden()) continue;
        const QSize size = item->sizeHint().boundedTo(QSize(available, 10000));
        if (x + size.width() > width - pad - modeWidth - (modeChoices ? gap : 0)) { x = pad; y += rowH + 4; rowH = 0; }
        item->setGeometry(x, y, size.width(), size.height());
        x += size.width() + gap; rowH = qMax(rowH, size.height());
    }
    if (modeChoices) {
        const int visualWidth = m_modeVisual->sizeHint().width();
        const int sourceWidth = m_modeSource->sizeHint().width();
        const int top = 4 + qMax(0, (labelH - m_modeVisual->height()) / 2);
        const int right = width - pad;
        m_modeSource->setGeometry(right - sourceWidth, top, sourceWidth, m_modeSource->height());
        m_modeVisual->setGeometry(right - sourceWidth - modeGap - visualWidth, top, visualWidth, m_modeVisual->height());
        rowH = qMax(rowH, m_modeVisual->height());
    }
    int bottom = y + rowH + 4;
    // Details are supplementary, unlike the state and destructive action labels.
    const bool detail = !m_detail->text().isEmpty();
    m_detail->setVisible(detail);
    if (detail) { m_detail->setGeometry(pad, bottom, available, m_detail->sizeHint().height()); bottom += m_detail->height(); }
    if (!m_actions->isHidden()) {
        const int h = m_actions->heightForWidth(available);
        m_actions->setGeometry(pad, bottom + 4, available, h);
        bottom += h + 12;
    }
    return qMax(kRow, bottom);
}

void StatusStrip::relayout() {
    if (m_layoutBusy) return;
    m_layoutBusy = true;
    const bool modeChoices = m_modeControlsEnabled && m_s && m_actions->isHidden() && width() >= ui::chromePx(560) && ui::theme().baseSize <= 18;
    QWidget *focused = QApplication::focusWidget();
    if (!modeChoices && m_s && (focused == m_modeVisual || focused == m_modeSource))
        m_s->editor()->activeEdit()->setFocus(Qt::OtherFocusReason);
    m_modeVisual->setVisible(modeChoices);
    m_modeSource->setVisible(modeChoices);
    m_chip->setVisible(m_s && m_s->editor()->mode() == Mode::Source && !modeChoices);
    m_hint->setVisible(!modeChoices);
    // Keep room for the sticky header and an editor line, even at the 260x180 minimum.
    const int budget = m_heightBudget < 0
        ? qMax(40, (parentWidget() ? parentWidget()->height() : 300) - 72)
        : qMax(0, m_heightBudget);
    int contentW = width();
    int natural = layoutContent(contentW);
    if (natural + 1 > budget) {
        contentW = qMax(1, width() - m_scroll->verticalScrollBar()->sizeHint().width());
        natural = layoutContent(contentW);
    }
    setFixedHeight(qMin(natural + 1, budget));
    m_scroll->setGeometry(0, 1, width(), qMax(0, height() - 1));
    m_content->resize(contentW, natural);
    if (QWidget *focused = QApplication::focusWidget(); focused && m_content->isAncestorOf(focused))
        m_scroll->ensureWidgetVisible(focused, 0, 0);
    m_layoutBusy = false;
}

void StatusStrip::resizeEvent(QResizeEvent *) { refresh(); }
bool StatusStrip::eventFilter(QObject *, QEvent *event) {
    switch (event->type()) {
    case QEvent::Resize: case QEvent::LayoutRequest: case QEvent::FontChange: case QEvent::StyleChange: relayout(); break;
    default: break;
    }
    return false;
}

void StatusStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = ui::theme();
    const auto surfaces = hn::theme::surfaces(t);
    p.fillRect(rect(), surfaces.panel);
    p.fillRect(QRect(0, 0, width(), 1), surfaces.quietBoundary);
}

} // namespace hn::app
