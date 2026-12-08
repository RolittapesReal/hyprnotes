#include "ui_common.h"
#include "action_row.h"
#include <QEvent>
#include <QFocusEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QFileDialog>
#include <QAbstractItemView>
#include <QComboBox>
#include <QFrame>
#include <QMenu>
#include <QLabel>
#include <QRegion>
#include <QTimer>
#include <QPersistentModelIndex>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QSlider>
#include <QRegularExpressionValidator>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QWindow>

namespace hn::app::ui {

namespace {
hn::theme::Theme g_theme;
hn::theme::AnimationPolicy g_anim;

void roundComboPopupViewport(QAbstractItemView *view) {
    if (!view) return;
    QWidget *popup = view->window();
    if (popup->windowType() != Qt::Popup || !qobject_cast<QComboBox *>(popup->parentWidget())) return;
    QWidget *viewport = view->viewport();
    const int radius = qMin(hn::theme::popupRadius(theme()), qMin(viewport->width(), viewport->height()) / 2);
    if (radius <= 0) {
        viewport->clearMask();
        return;
    }
    QPainterPath shape;
    shape.addRoundedRect(QRectF(viewport->rect()), radius, radius);
    viewport->setMask(QRegion(shape.toFillPolygon().toPolygon()));
}

// Keep popup input native: only the reveal is painted above it, and that
// layer never takes focus or intercepts an action.
class MenuMotion final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *object, QEvent *event) override {
        auto *menu = qobject_cast<QMenu *>(object);
        auto *view = qobject_cast<QAbstractItemView *>(object);
        auto *widget = qobject_cast<QWidget *>(object);
        auto *viewportOwner = widget ? qobject_cast<QAbstractItemView *>(widget->parentWidget()) : nullptr;
        if (viewportOwner && viewportOwner->viewport() != widget) viewportOwner = nullptr;
        const bool popupShapeEvent = event->type() == QEvent::Polish
            || event->type() == QEvent::Resize || event->type() == QEvent::Show;
        if (widget && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress
                       || event->type() == QEvent::FocusIn || event->type() == QEvent::Wheel
                       || event->type() == QEvent::EnabledChange)) {
            if (auto *fade = widget->findChild<FadeOverlay *>(QStringLiteral("hnHoverReveal"), Qt::FindDirectChildrenOnly))
                fade->cancel();
            if (view)
                if (auto *fade = view->viewport()->findChild<FadeOverlay *>(QStringLiteral("hnHoverReveal"), Qt::FindDirectChildrenOnly))
                    fade->cancel();
        }
        if (auto *button = qobject_cast<QAbstractButton *>(object);
            button && button->isEnabled() && !button->isDown()
            && (event->type() == QEvent::Enter || event->type() == QEvent::Leave)) {
            const bool entering = event->type() == QEvent::Enter;
            const bool current = button->testAttribute(Qt::WA_UnderMouse);
            // Qt sets UnderMouse before delivering Enter/Leave. Capture the
            // previous appearance, then let the native button paint its new state.
            button->setAttribute(Qt::WA_UnderMouse, !entering);
            revealHover(button);
            button->setAttribute(Qt::WA_UnderMouse, current);
        }
        if (event->type() == QEvent::Polish || event->type() == QEvent::EnabledChange) {
            if (auto *button = qobject_cast<QAbstractButton *>(object))
                button->setCursor(button->isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
            if (auto *combo = qobject_cast<QComboBox *>(object); combo && !combo->isEditable())
                combo->setCursor(combo->isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        }
        if (viewportOwner && event->type() == QEvent::MouseMove) {
            const auto index = viewportOwner->indexAt(static_cast<QMouseEvent *>(event)->position().toPoint());
            const bool action = viewportOwner->isEnabled() && index.isValid()
                && index.flags().testFlag(Qt::ItemIsEnabled) && index.flags().testFlag(Qt::ItemIsSelectable);
            widget->setCursor(action ? Qt::PointingHandCursor : Qt::ArrowCursor);
            if (widget->property("hnRowHover").toBool()) {
                const QPersistentModelIndex next = action ? QPersistentModelIndex(index) : QPersistentModelIndex();
                if (next != widget->property("hnHoveredIndex").value<QPersistentModelIndex>()) {
                    widget->setProperty("hnHoveredIndex", QVariant::fromValue(next));
                    revealHover(widget);
                }
            }
        }
        if (viewportOwner && event->type() == QEvent::Leave) {
            widget->unsetCursor();
            if (widget->property("hnRowHover").toBool()) {
                widget->setProperty("hnHoveredIndex", QVariant::fromValue(QPersistentModelIndex()));
                revealHover(widget);
            }
        }
        if (menu && event->type() == QEvent::MouseMove) {
            const auto *action = menu->actionAt(static_cast<QMouseEvent *>(event)->position().toPoint());
            menu->setCursor(action && action->isEnabled() && !action->isSeparator() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        }
        // Set this before QWidget creates the popup's platform window. A
        // stylesheet radius alone still leaves an opaque backing surface.
        if (event->type() == QEvent::Polish) {
            if (menu) {
                menu->setAttribute(Qt::WA_TranslucentBackground);
                return false;
            }
            auto *popup = qobject_cast<QWidget *>(object);
            if (popup && popup->windowType() == Qt::Popup
                && qobject_cast<QComboBox *>(popup->parentWidget())) {
                popup->setAttribute(Qt::WA_TranslucentBackground);
                popup->setAutoFillBackground(false);
                QPalette palette = popup->palette();
                palette.setColor(QPalette::Window, Qt::transparent);
                popup->setPalette(palette);
                if (auto *frame = qobject_cast<QFrame *>(popup)) {
                    frame->setFrameShape(QFrame::NoFrame);
                    frame->setLineWidth(0);
                }
            }
        }
        if (popupShapeEvent) {
            if (view) roundComboPopupViewport(view);
            else if (viewportOwner) roundComboPopupViewport(viewportOwner);
        }
        if (!menu || event->type() != QEvent::Show || animation().reduceMotion) return false;
        auto *fade = menu->findChild<FadeOverlay *>(QStringLiteral("hnMenuReveal"), Qt::FindDirectChildrenOnly);
        if (!fade) {
            fade = new FadeOverlay(menu);
            fade->setObjectName(QStringLiteral("hnMenuReveal"));
            fade->setDuration(140);
        }
        fade->play();
        return false;
    }
private:
    void revealHover(QWidget *target) {
        if (animation().reduceMotion || !target->isVisible() || m_capturing) return;
        auto *fade = target->findChild<FadeOverlay *>(QStringLiteral("hnHoverReveal"), Qt::FindDirectChildrenOnly);
        if (!fade) {
            fade = new FadeOverlay(target);
            fade->setObjectName(QStringLiteral("hnHoverReveal"));
            fade->setDuration(110);
        }
        m_capturing = true;
        const auto previous = fade->snapshot();
        m_capturing = false;
        const int generation = fade->property("hnHoverGeneration").toInt() + 1;
        fade->setProperty("hnHoverGeneration", generation);
        QTimer::singleShot(0, fade, [fade, previous, generation] {
            if (fade->property("hnHoverGeneration").toInt() == generation) fade->play(previous);
        });
    }
    bool m_capturing = false;
};

void prepareResponsiveFileDialog(QFileDialog &dialog) {
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setLabelText(QFileDialog::FileName, dialog.fileMode() == QFileDialog::Directory
        ? QObject::tr("&Folder:") : QObject::tr("&Name:"));
    dialog.setLabelText(QFileDialog::FileType, QObject::tr("&Type:"));
    for (const auto *name : {"lookInCombo", "fileTypeCombo"}) {
        if (auto *combo = dialog.findChild<QComboBox *>(QLatin1String(name))) {
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setMinimumContentsLength(QLatin1String(name) == QLatin1String("fileTypeCombo") ? 3 : 10);
            if (QLatin1String(name) == QLatin1String("fileTypeCombo")) {
                auto policy = combo->sizePolicy();
                policy.setHorizontalPolicy(QSizePolicy::MinimumExpanding);
                combo->setSizePolicy(policy);
            }
            QObject::connect(combo, &QComboBox::currentTextChanged, combo, &QWidget::setToolTip);
            combo->setToolTip(combo->currentText());
        }
    }
    for (const auto *name : {"fileNameLabel", "fileTypeLabel"}) {
        if (auto *label = dialog.findChild<QLabel *>(QLatin1String(name))) {
            label->setWordWrap(true);
            label->setMinimumWidth(0);
            auto policy = label->sizePolicy();
            policy.setHorizontalPolicy(QSizePolicy::Minimum);
            policy.setHeightForWidth(true);
            label->setSizePolicy(policy);
        }
    }
}

QString runFileDialog(QFileDialog &dialog) {
    prepareResponsiveFileDialog(dialog);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}
}

const hn::theme::Theme &theme() { return g_theme; }
void setTheme(const hn::theme::Theme &t) {
    g_theme = t;
    for (auto *widget : QApplication::allWidgets())
        if (auto *view = qobject_cast<QAbstractItemView *>(widget)) roundComboPopupViewport(view);
    emit themeNotifier()->changed(); // Presentation tokens are ready; window polish is still sliced.
}
hn::theme::AnimationPolicy &animation() { return g_anim; }
ThemeNotifier *themeNotifier() {
    static QPointer<ThemeNotifier> notifier;
    if (!notifier) {
        notifier = new ThemeNotifier(qApp);
        if (qApp) qApp->installEventFilter(new MenuMotion(notifier));
    }
    return notifier;
}
void setReducedMotion(bool reduced) {
    animation().reduceMotion = reduced;
    if (reduced)
        for (auto *widget : QApplication::allWidgets())
            if (auto *fade = qobject_cast<FadeOverlay *>(widget)) fade->cancel();
}

QString chooseOpenFile(QWidget *parent, const QString &title, const QString &directory, const QString &filter) {
    QFileDialog dialog(parent, title, directory, filter);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::ExistingFile);
    return runFileDialog(dialog);
}

QString chooseSaveFile(QWidget *parent, const QString &title, const QString &fileName, const QString &filter) {
    QFileDialog dialog(parent, title, {}, filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.selectFile(fileName);
    return runFileDialog(dialog);
}

QString chooseDirectory(QWidget *parent, const QString &title, const QString &directory) {
    QFileDialog dialog(parent, title, directory);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    return runFileDialog(dialog);
}

QIcon appIcon() {
    static QIcon ic;
    if (!ic.isNull()) return ic;
    // The same note mark is used in the launcher, tray and both color schemes.
    for (int px : {16, 20, 22, 24, 32, 48, 64, 128, 256}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(px / 16.0, px / 16.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#AC4936"));
        p.drawRoundedRect(QRectF(0, 0, 16, 16), 3, 3);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawRoundedRect(QRectF(4.5, 3, 7, 10), 1, 1);
        p.drawLine(QPointF(6.5, 5.5), QPointF(9.5, 5.5));
        p.drawLine(QPointF(6.5, 8), QPointF(9.5, 8));
        p.drawLine(QPointF(6.5, 10.5), QPointF(8.5, 10.5));
        ic.addPixmap(pm);
    }
    return ic;
}

QIcon icon(const QString &name, const QColor &tint, int px) {
    return hn::theme::icon(name, tint.isValid() ? tint : g_theme.text, px);
}

QFont uiFont(int px, int weight) {
    QFont f(g_theme.fontFamily.isEmpty() ? QStringLiteral("sans-serif") : g_theme.fontFamily);
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}

QFont labelFont(int px) {
    QFont f = hn::theme::labelFont(g_theme);
    if (px > 0) f.setPixelSize(px);
    return f;
}

int chromePx(int referencePx) { return hn::theme::uiPixels(theme(), referencePx); }
QFont chromeFont(int referencePx, int weight) { return uiFont(qMax(8, chromePx(referencePx)), weight); }
QFont chromeLabelFont(int referencePx) { return labelFont(qMax(8, chromePx(referencePx))); }

QColor noteColor(int index) { return g_theme.noteAccent[qBound(0, index, 5)]; }

QString relativeTime(const QDateTime &t) {
    const qint64 s = t.secsTo(QDateTime::currentDateTime());
    if (s < 60) return QObject::tr("now");
    if (s < 3600) return QObject::tr("%1m").arg(s / 60);
    if (s < 86400) return QObject::tr("%1h").arg(s / 3600);
    if (s < 7 * 86400) return t.toString("ddd");
    if (t.date().year() == QDate::currentDate().year()) return t.toString("d MMM");
    return t.toString("d MMM yy");
}

const QList<QPair<QString, QString>> &actionNames() {
    static const QList<QPair<QString, QString>> n{
        {"new-note", "New note"}, {"toggle-organizer", "Show or hide organizer"}, {"search", "Find in note"}, {"replace", "Replace in note"}, {"search-all-notes", "Search all notes"}, {"toggle-source", "Toggle source mode"},
        {"command-palette", "Command palette"},
        {"bold", "Bold"}, {"italic", "Italic"}, {"strike", "Strikethrough"}, {"code", "Inline code"}, {"link", "Link"}, {"h1", "Heading"},
        {"list-ul", "Bulleted list"}, {"list-ol", "Numbered list"}, {"check", "Checklist"}, {"quote", "Quote"}};
    return n;
}

QKeySequence defaultKey(const QString &id) {
    if (id == "command-palette") return QKeySequence("Ctrl+Shift+P");
    if (id == "search-all-notes") return QKeySequence("Ctrl+Shift+F");
    if (id == "replace") return QKeySequence("Ctrl+H");
    return {};
}

QVector<QRect> paintTagChips(QPainter *p, const QRect &r, const QStringList &tags, int hover, bool onSelection) {
    QVector<QRect> hits;
    const auto &t = theme();
    const auto role = hn::theme::surfaces(t);
    const QFont f = chromeFont(11, QFont::DemiBold);
    const QFontMetrics fm(f);
    p->save();
    p->setFont(f);
    int x = r.left();
    for (int i = 0; i < tags.size(); ++i) {
        const QString txt = "#" + tags[i];
        const int w = fm.horizontalAdvance(txt) + 12;
        const QString more = QObject::tr("+%1").arg(tags.size() - i);
        const int moreW = fm.horizontalAdvance(more) + 12;
        if (x + w > r.right() + 1) {
            if (x + moreW <= r.right() + 1) {
                const QRect c(x, r.top(), moreW, r.height());
                p->setPen(QPen(role.quietBoundary, 1)); p->setBrush(Qt::NoBrush);
                p->drawRoundedRect(c.adjusted(0, 0, -1, -1), t.radius, t.radius);
                p->setPen(t.muted); p->drawText(c, Qt::AlignCenter, more);
            }
            break;
        }
        const QRect c(x, r.top(), w, r.height());
        if (i == hover) p->fillRect(c, role.hover);
        p->setPen(QPen(role.quietBoundary, 1));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(c.adjusted(0, 0, -1, -1), t.radius, t.radius);
        p->setPen(onSelection ? t.text : t.muted);
        p->drawText(c, Qt::AlignCenter, txt);
        hits << c;
        x += w + 4;
    }
    p->restore();
    return hits;
}

void paintFocusRing(QPainter *p, const QRect &r) {
    p->save();
    p->setPen(QPen(theme().accent, 2));
    p->setBrush(Qt::NoBrush);
    p->setRenderHint(QPainter::Antialiasing, theme().radius > 0);
    p->drawRoundedRect(r.adjusted(1, 1, -1, -1), theme().radius, theme().radius);
    p->restore();
}

QString accentButtonStyle() {
    const auto &t = g_theme;
    return QString("QPushButton { background: %1; color: %2; border: none; border-radius: %5px; padding: 0 16px; min-height: 40px; font-weight: 700; text-align: left; }"
                   "QPushButton:hover { background: %3; color: %4; }"
                   "QPushButton:pressed { background: %3; color: %4; }"
                   "QPushButton:focus { border: 2px solid %3; padding: 0 14px; }")
        .arg(t.accent.name(), t.accentText.name(), t.text.name(), t.bg.name()).arg(t.radius);
}

// ---------------------------------------------------------------- IconButton
IconButton::IconButton(const QString &iconName, const QString &tip, QWidget *parent, int size)
    : QAbstractButton(parent), m_icon(iconName), m_size(size, size), m_referenceSide(size) {
    setToolTip(tip);
    setAccessibleName(tip);
    setFixedSize(m_size);
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    connect(themeNotifier(), &ThemeNotifier::changed, this, [this] { syncMetrics(); update(); });
    syncMetrics();
}

void IconButton::syncMetrics() {
    const int side = qMax(m_referenceSide, chromePx(16) + qMax(4, m_referenceSide - 16));
    const int labelWidth = m_label.isEmpty() ? 0 : QFontMetrics(chromeFont(12, QFont::DemiBold)).horizontalAdvance(m_label) + 8;
    m_size = QSize(side + labelWidth, side);
    setFixedSize(m_size);
}

void IconButton::focusInEvent(QFocusEvent *e) {
    m_kbd = e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason;   // ring for keyboard users only
    QAbstractButton::focusInEvent(e);
}

void IconButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = theme();
    QColor fg = t.text;
    p.setRenderHint(QPainter::Antialiasing, t.radius > 0);
    auto fill = [&](const QColor &color) { p.setPen(Qt::NoPen); p.setBrush(color); p.drawRoundedRect(rect(), t.radius, t.radius); };
    if (!isEnabled()) fg = t.muted;
    const auto role = hn::theme::surfaces(t);
    if (isDown()) { fill(role.pressed); }
    else if (underMouse() && isEnabled()) fill(role.hover);
    else if (isChecked()) { fill(role.active); p.fillRect(QRect(4, height() - 2, width() - 8, 2), t.accent); }
    const int iconSide = qMin(chromePx(16), qMin(width(), height()) - 4);
    const QIcon ic = ui::icon(m_icon, fg, iconSide);
    const QPixmap pm = ic.pixmap(QSize(iconSide, iconSide), devicePixelRatioF());
    const int leftPad = 4;
    if (!m_label.isEmpty()) {
        p.drawPixmap(leftPad, (height() - iconSide) / 2, pm);
        p.setPen(fg);
        p.setFont(chromeFont(12, QFont::DemiBold));
        p.drawText(QRect(leftPad + iconSide + 4, 0, width() - leftPad - iconSide - 8, height()), Qt::AlignVCenter | Qt::AlignLeft, m_label);
    } else {
        p.drawPixmap((width() - iconSide) / 2, (height() - iconSide) / 2, pm);
    }
    if (hasFocus() && m_kbd) {
        paintFocusRing(&p, rect());
    }
}

// ---------------------------------------------------------------- ChipButton
QSize ChipButton::sizeHint() const {
    QFontMetrics fm(chromeFont(11, QFont::DemiBold));
    return {fm.horizontalAdvance(text()) + (m_icon.isEmpty() ? 16 : chromePx(12) + 22), qMax(20, fm.height() + 6)};
}

void ChipButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = theme();
    const QColor fg = t.muted;
    p.setRenderHint(QPainter::Antialiasing, t.radius > 0);
    const auto role = hn::theme::surfaces(t);
    p.setBrush(m_filled ? role.selected : (underMouse() ? role.hover : Qt::transparent));
    p.setPen(QPen(role.quietBoundary, 1));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), t.radius, t.radius);
    int x = 8;
    if (!m_icon.isEmpty()) {
        const int iconSide = chromePx(12);
        const QColor iconColor = m_filled ? t.accent : fg;
        p.drawPixmap(x - 2, (height() - iconSide) / 2, ui::icon(m_icon, iconColor, iconSide).pixmap(QSize(iconSide, iconSide), devicePixelRatioF()));
        x += iconSide + 4;
    }
    p.setPen(fg);
    p.setFont(chromeFont(11, QFont::DemiBold));
    p.drawText(QRect(x, 0, width() - x - 6, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
    if (hasFocus() && m_kbd) paintFocusRing(&p, rect());
}

// ---------------------------------------------------------------- ElidedLabel
void ElidedLabel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setFont(font());
    p.setPen(m_color.isValid() ? m_color : theme().text);
    p.drawText(rect(), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
}

// ---------------------------------------------------------------- FadeOverlay
FadeOverlay::FadeOverlay(QWidget *target) : QWidget(target), m_target(target) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    target->installEventFilter(this);
    hide();
    m_anim.setStartValue(255);
    m_anim.setEndValue(0);
    connect(&m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) { m_alpha = v.toInt(); update(); });
    m_anim.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_anim, &QVariantAnimation::finished, this, &FadeOverlay::cancel);
}

void FadeOverlay::cancel() {
    setProperty("hnHoverGeneration", property("hnHoverGeneration").toInt() + 1);
    m_anim.stop();
    m_alpha = 0;
    hide();
    m_previous = {};
}

QPixmap FadeOverlay::snapshot(QWidget *source) {
    cancel();
    if (animation().reduceMotion || !m_target->isVisible()) return {};
    return (source ? source : m_target)->grab();
}

void FadeOverlay::play(const QPixmap &previous) {
    cancel();
    const int d = m_duration == 0 ? 0 : animation().duration(m_duration);
    if (d == 0 || !m_target->isVisible()) return;
    setGeometry(m_target->rect());
    m_alpha = 255;
    m_previous = previous;
    m_anim.setDuration(d);
    show();
    raise();
    m_anim.start();
}

bool FadeOverlay::eventFilter(QObject *o, QEvent *e) {
    if (o == m_target && e->type() == QEvent::Resize) {
        cancel();
        setGeometry(m_target->rect());
    }
    if (o == m_target && e->type() == QEvent::Hide) cancel();
    return false;
}

void FadeOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (qobject_cast<QMenu *>(m_target)) {
        const int radius = hn::theme::popupRadius(theme());
        if (radius > 0) {
            QPainterPath clip;
            clip.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
            p.setClipPath(clip);
        }
    }
    if (!m_previous.isNull()) {
        p.setOpacity(m_alpha / 255.0);
        p.drawPixmap(rect(), m_previous);
        return;
    }
    QColor c = qobject_cast<QMenu *>(m_target) ? hn::theme::surfaces(theme()).overlay : theme().bg;
    c.setAlpha(m_alpha);
    p.fillRect(rect(), c);
}

// ---------------------------------------------------------------- EmptyState
class EmptyState::ArtWidget : public QWidget {
public:
    explicit ArtWidget(QWidget *p) : QWidget(p) { setFixedSize(176, 112); setAttribute(Qt::WA_TransparentForMouseEvents); }
    Art art = Art::Stack;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const qreal scale = qMin(width() / 176.0, height() / 112.0);
        p.translate((width() - 176 * scale) / 2, (height() - 112 * scale) / 2);
        p.scale(scale, scale);
        const auto &t = theme();
        p.setRenderHint(QPainter::Antialiasing);
        const QPen line(t.text, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
        const QPen soft(t.border, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
        auto sq = [&](QRectF r, const QColor &fill, const QPen &pen) { p.setPen(pen); p.setBrush(fill); p.drawRect(r); };
        switch (art) {
        case Art::Stack:
            p.translate(8, 0);
            sq({40, 28, 96, 72}, t.bg, soft);
            sq({32, 20, 96, 72}, t.bg, soft);
            sq({24, 12, 96, 72}, t.surface, line);
            p.fillRect(QRectF(36, 28, 40, 6), t.text);
            p.fillRect(QRectF(36, 42, 64, 3), t.border);
            p.fillRect(QRectF(36, 52, 52, 3), t.border);
            p.fillRect(QRectF(36, 62, 28, 3), t.border);
            p.fillRect(QRectF(112, 72, 24, 24), t.accent);
            break;
        case Art::Search:
            p.setPen(QPen(t.muted, 2, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(t.surface);
            p.drawEllipse(QRectF(57, 24, 44, 44));
            p.drawLine(QPointF(95, 62), QPointF(116, 83));
            p.setPen(QPen(t.border, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(69, 42), QPointF(89, 42));
            p.drawLine(QPointF(69, 50), QPointF(83, 50));
            break;
        case Art::Note:
            sq({48, 8, 80, 96}, t.surface, line);
            p.fillRect(QRectF(48, 8, 10, 96), t.accent);
            p.fillRect(QRectF(68, 28, 44, 6), t.text);
            p.fillRect(QRectF(68, 44, 48, 3), t.border);
            p.fillRect(QRectF(68, 54, 40, 3), t.border);
            p.fillRect(QRectF(68, 64, 44, 3), t.border);
            p.fillRect(QRectF(68, 74, 20, 3), t.border);
            break;
        case Art::Stickies:
            sq({20, 24, 72, 72}, t.noteAccent[2], line);
            sq({84, 12, 72, 72}, t.surface, line);
            p.fillRect(QRectF(84, 12, 8, 72), t.noteAccent[1]);
            p.fillRect(QRectF(102, 30, 40, 5), t.text);
            p.fillRect(QRectF(102, 44, 40, 3), t.border);
            p.fillRect(QRectF(102, 54, 28, 3), t.border);
            p.setPen(Qt::NoPen); p.setBrush(t.accent);
            p.drawEllipse(QRectF(36, 40, 16, 16));
            break;
        case Art::Shapes:
            sq({24, 40, 56, 56}, t.accent, Qt::NoPen);
            p.setPen(line); p.setBrush(t.surface);
            p.drawEllipse(QRectF(72, 16, 64, 64));
            sq({104, 64, 40, 32}, t.bg, line);
            break;
        }
    }
};

EmptyState::EmptyState(QWidget *parent) : QWidget(parent) {
    setAutoFillBackground(false);
    m_scroll = new QScrollArea(this);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(false);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::StrongFocus);
    m_content = new QWidget;
    m_art = new ArtWidget(m_content);
    m_title = new QLabel(m_content);
    m_title->setWordWrap(true);
    m_body = new QLabel(m_content);
    m_body->setWordWrap(true);
    m_body->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_title->setAlignment(Qt::AlignHCenter);
    m_primary = new WrappingButton({}, m_content);
    m_primary->setProperty("hnRole", "primary");
    m_secondary = new WrappingButton({}, m_content);
    m_secondary->setFlat(true);
    m_primary->setCursor(Qt::PointingHandCursor);
    m_secondary->setCursor(Qt::PointingHandCursor);
    m_scroll->setWidget(m_content);
    m_content->installEventFilter(this);
    m_scroll->viewport()->installEventFilter(this);
    for (auto *child : m_content->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) child->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (now && m_content->isAncestorOf(now)) m_scroll->ensureWidgetVisible(now, 0, 0);
    });
    connect(themeNotifier(), &ThemeNotifier::changed, this, &EmptyState::restyle);
    connect(m_primary, &QPushButton::clicked, this, &EmptyState::primaryClicked);
    connect(m_secondary, &QPushButton::clicked, this, &EmptyState::secondaryClicked);
    restyle();
}

void EmptyState::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    relayout();
}

void EmptyState::relayout() {
    if (m_layingOut) return;
    m_layingOut = true;
    m_scroll->setGeometry(rect());
    int contentW = width();
    int contentH = layoutContent(contentW);
    if (contentH > height()) {
        contentW = qMax(1, width() - m_scroll->verticalScrollBar()->sizeHint().width());
        contentH = layoutContent(contentW);
    }
    m_content->resize(contentW, contentH);
    m_layingOut = false;
}

bool EmptyState::eventFilter(QObject *watched, QEvent *event) {
    if ((watched == m_scroll->viewport() && event->type() == QEvent::Resize)
        || event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange || event->type() == QEvent::LayoutRequest)
        relayout();
    return false;
}

int EmptyState::layoutContent(int contentW) {
    const int margin = width() < 240 ? 8 : 24;
    const int w = qMax(1, qMin(280, contentW - 2 * margin));
    const int titleH = qMax(0, m_title->heightForWidth(w)), bodyH = qMax(0, m_body->heightForWidth(w));
    int textH = titleH + bodyH + 8;
    for (auto *b : {m_primary, m_secondary}) if (!b->isHidden()) textH += b->heightForWidth(w) + 8;
    const int artH = qMax(0, qMin(m_art->art == Art::Search ? 80 : 112, height() - 2 * margin - textH - 16));
    m_art->setFixedSize(qMin(176, w), artH);
    // Once the artwork reaches zero, retain the full text/action height in the
    // scrollable content rather than placing the remaining controls off-pane.
    const int contentH = qMax(height(), textH + 2 * margin);
    int y = qMax(margin, (contentH - textH - artH - (artH ? 16 : 0)) / 2);
    m_art->move((contentW - m_art->width()) / 2, y); y += artH + (artH ? 16 : 0);
    m_title->setGeometry((contentW - w) / 2, y, w, titleH); y += titleH + 8;
    m_body->setGeometry((contentW - w) / 2, y, w, bodyH); y += bodyH;
    for (auto *b : {m_primary, m_secondary}) if (!b->isHidden()) {
        y += 8; const int h = b->heightForWidth(w);
        b->setGeometry((contentW - w) / 2, y, w, h); y += h;
    }
    return contentH;
}

void EmptyState::restyle() {
    const auto &t = theme();
    m_title->setFont(uiFont(t.baseSize + 4, QFont::Bold));
    m_body->setFont(uiFont(qMax(13, t.baseSize - 1)));
    for (auto *button : {m_primary, m_secondary}) button->setFont(uiFont(t.baseSize, QFont::DemiBold));
    m_title->setStyleSheet(QString("color: %1; background: transparent;").arg(t.text.name()));
    m_body->setStyleSheet(QString("color: %1; background: transparent;").arg(t.muted.name()));
    relayout(); update();
}

void EmptyState::setContent(Art art, const QString &title, const QString &body, const QString &primary, const QString &secondary) {
    m_art->art = art;
    m_art->update();
    m_title->setText(title);
    m_body->setText(body);
    m_primary->setText(primary);
    m_primary->setVisible(!primary.isEmpty());
    m_secondary->setText(secondary);
    m_secondary->setVisible(!secondary.isEmpty());
    relayout();
}

} // namespace hn::app::ui

namespace hn::app::ui {

// ---------------------------------------------------------------- SwatchPopover
namespace { constexpr int kSw = 24, kSwGap = 8, kSwPad = 16; }

namespace {
class SvField final : public QWidget {
public:
    explicit SvField(QWidget *parent = nullptr) : QWidget(parent) { setFocusPolicy(Qt::StrongFocus); setAccessibleName(tr("Saturation and brightness")); setAccessibleDescription(tr("Use arrow keys to adjust saturation and brightness.")); setMinimumSize(180, 110); setFixedHeight(180); }
    QColor color() const { return QColor::fromHsv(m_hue, m_sat, m_value); }
    void setHue(int h) { m_hue = h; update(); }
    void setColor(const QColor &c) { if (c.isValid()) { m_hue = c.hsvHue() < 0 ? 0 : c.hsvHue(); m_sat = c.hsvSaturation(); m_value = c.value(); update(); } }
    std::function<void(QColor)> changed;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip; clip.addRoundedRect(rect(),chromePx(6),chromePx(6)); p.setClipPath(clip);
        QLinearGradient horizontal(0,0,width(),0); horizontal.setColorAt(0,Qt::white); horizontal.setColorAt(1,QColor::fromHsv(m_hue,255,255));
        p.fillRect(rect(),horizontal); QLinearGradient vertical(0,0,0,height()); vertical.setColorAt(0,QColor(0,0,0,0)); vertical.setColorAt(1,QColor(0,0,0,255)); p.fillRect(rect(),vertical); p.setClipping(false);
        const QPoint pos(m_sat*qMax(0,width()-1)/255,(255-m_value)*qMax(0,height()-1)/255);
        p.setBrush(Qt::NoBrush); p.setPen(QPen(Qt::black,chromePx(4))); p.drawEllipse(pos,chromePx(7),chromePx(7)); p.setPen(QPen(Qt::white,chromePx(2))); p.drawEllipse(pos,chromePx(7),chromePx(7));
        if(hasFocus()){ p.setPen(QPen(theme().accent,chromePx(2))); p.drawRoundedRect(rect().adjusted(1,1,-2,-2),chromePx(6),chromePx(6)); }
    }
    void focusInEvent(QFocusEvent *e) override { QWidget::focusInEvent(e); update(); }
    void focusOutEvent(QFocusEvent *e) override { QWidget::focusOutEvent(e); update(); }
    void mousePressEvent(QMouseEvent *e) override { if(e->button()==Qt::LeftButton)setPoint(e->position().toPoint()); }
    void mouseMoveEvent(QMouseEvent *e) override { if (e->buttons() & Qt::LeftButton) setPoint(e->position().toPoint()); }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key()==Qt::Key_Left) m_sat=qMax(0,m_sat-2); else if (e->key()==Qt::Key_Right) m_sat=qMin(255,m_sat+2);
        else if (e->key()==Qt::Key_Up) m_value=qMin(255,m_value+2); else if (e->key()==Qt::Key_Down) m_value=qMax(0,m_value-2); else { QWidget::keyPressEvent(e); return; }
        update(); if (changed) changed(color());
    }
private:
    void setPoint(QPoint p) { m_sat=qBound(0,p.x()*255/qMax(1,width()-1),255); m_value=255-qBound(0,p.y()*255/qMax(1,height()-1),255); update(); if(changed) changed(color()); }
    int m_hue=0,m_sat=255,m_value=255;
};

QColor runCustomColorPicker(QWidget *parent, const QColor &initial) {
    class PickerDialog final : public QDialog {
    public: PickerDialog():QDialog(nullptr,Qt::Tool|Qt::FramelessWindowHint){setObjectName("hnCustomColorPicker");setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_DeleteOnClose,false);setWindowModality(Qt::ApplicationModal);}
    protected: void paintEvent(QPaintEvent *) override {QPainter p(this);p.setRenderHint(QPainter::Antialiasing);const auto s=hn::theme::surfaces(theme());p.setBrush(s.overlay);p.setPen(s.boundary);p.drawRoundedRect(rect().adjusted(0,0,-1,-1),hn::theme::popupRadius(theme()),hn::theme::popupRadius(theme()));}
    } dialog;
    dialog.setWindowTitle(QObject::tr("Add a note colour")); dialog.setAccessibleName(dialog.windowTitle()); dialog.setAttribute(Qt::WA_DeleteOnClose, false);
    dialog.setStyleSheet(QString("QDialog, QWidget { color:%1; }").arg(theme().text.name()));
    auto *outer=new QVBoxLayout(&dialog); outer->setContentsMargins(8,8,8,8); outer->setSpacing(0);
    auto *scroll=new QScrollArea(&dialog); scroll->setWidgetResizable(true); scroll->setFrameShape(QFrame::NoFrame); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); scroll->setStyleSheet("QScrollArea { background: transparent; border: none; } QScrollArea QWidget#qt_scrollarea_viewport { background: transparent; border: none; }"); scroll->viewport()->setAutoFillBackground(false); outer->addWidget(scroll);
    auto *body=new QWidget(scroll); body->setObjectName("hnColourPickerBody"); body->setAttribute(Qt::WA_TranslucentBackground); body->setStyleSheet("QWidget#hnColourPickerBody { background: transparent; }"); auto *layout=new QVBoxLayout(body); layout->setContentsMargins(16,12,16,12); layout->setSpacing(10);
    auto *titleRow=new QWidget(body); auto *titleLayout=new QHBoxLayout(titleRow); titleLayout->setContentsMargins(0,0,0,0); titleLayout->setSpacing(8);
    auto *title=new QLabel(QObject::tr("Add a note colour"),titleRow); title->setAccessibleName(title->text()); title->setFont(chromeFont(15,QFont::DemiBold)); title->setWordWrap(true); title->setMinimumWidth(0); titleLayout->addWidget(title,1);
    auto *closeButton=new IconButton("close",QObject::tr("Cancel colour selection"),titleRow,28); closeButton->setAccessibleName(QObject::tr("Close colour picker")); titleLayout->addWidget(closeButton,0,Qt::AlignTop); layout->addWidget(titleRow);
    auto *sv=new SvField(body); sv->setObjectName("hnColorSv"); sv->setColor(initial.isValid()?initial:QColor("#d9483b")); sv->setFixedHeight(180); layout->addWidget(sv);
    auto *hue=new QSlider(Qt::Horizontal,body); hue->setRange(0,359); hue->setAccessibleName(QObject::tr("Hue")); hue->setStyleSheet("QSlider::groove:horizontal { height: 12px; border-radius: 6px; background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 red, stop:.17 yellow, stop:.33 lime, stop:.5 cyan, stop:.67 blue, stop:.83 magenta, stop:1 red); } QSlider::handle:horizontal { width: 14px; margin: -4px 0; border-radius: 7px; background: white; border: 2px solid #333; }"); hue->setValue(sv->color().hsvHue()); layout->addWidget(hue);
    auto *hexLabel=new QLabel(QObject::tr("Hex colour"),body); hexLabel->setBuddy(nullptr); layout->addWidget(hexLabel);
    auto *row=new QHBoxLayout; auto *hex=new QLineEdit(body); hex->setObjectName("hnColorHex"); hex->setAccessibleName(QObject::tr("Hex colour")); hex->setPlaceholderText("#RRGGBB"); hex->setMaxLength(7); hex->setValidator(new QRegularExpressionValidator(QRegularExpression("^#[0-9A-Fa-f]{6}$"),hex)); hex->setMinimumWidth(0); hex->setFont(chromeFont(13)); hex->ensurePolished(); const int hexHeight=QFontMetrics(hex->font()).height()+12; hex->setMinimumHeight(hexHeight); hex->setStyleSheet(QString("QLineEdit { min-height: %1px; }").arg(hexHeight)); hexLabel->setBuddy(hex); row->addWidget(hex,1);
    auto *preview=new QLabel(body); preview->setAccessibleName(QObject::tr("Colour preview")); preview->setFixedSize(32,32); row->addWidget(preview); layout->addLayout(row);
    auto *validation=new QLabel(body); validation->setAccessibleName(QObject::tr("Hex colour validation")); validation->setWordWrap(true); validation->setMinimumWidth(0); validation->setStyleSheet(QString("color:%1").arg(theme().danger.name())); validation->hide(); layout->addWidget(validation);
    auto *sample=new QLabel(QObject::tr("Example note"),body); sample->setAccessibleName(QObject::tr("Example note preview")); sample->setAlignment(Qt::AlignVCenter|Qt::AlignLeft); sample->setIndent(12); sample->setMinimumHeight(qMax(chromePx(40),QFontMetrics(chromeFont(13)).height()+16)); layout->addWidget(sample);
    auto *footer=new ActionRow(body); footer->setObjectName("hnColorActions");
    auto *cancel=new WrappingButton(QObject::tr("Cancel"),footer); cancel->setAccessibleName(cancel->text());
    auto *add=new WrappingButton(QObject::tr("Add colour"),footer); add->setObjectName("hnConfirmNoteColor"); add->setAccessibleName(add->text()); add->setProperty("hnRole","primary"); add->style()->unpolish(add); add->style()->polish(add); add->setDefault(true);
    footer->addButton(cancel); footer->addButton(add); layout->addWidget(footer); scroll->setWidget(body);
    QColor selected=initial.isValid()?initial:sv->color();
    const QColor neutral=hn::theme::surfaces(theme()).control;
    auto sync=[&](QColor c){ if(!c.isValid()) return; selected=c; add->setEnabled(true); preview->setStyleSheet(QString("background:%1;border:1px solid %2;border-radius:4px").arg(c.name(),theme().border.name())); sample->setStyleSheet(QString("background:%1;color:%2;border:1px solid %3;border-radius:%4px").arg(neutral.name(),theme().text.name(),theme().border.name()).arg(chromePx(7))); sample->setText(QStringLiteral("<span style=\"color:%1\">●</span>&nbsp;%2").arg(c.name(),QObject::tr("Example note"))); const QSignalBlocker b(hex); hex->setText(c.name()); validation->hide(); };
    sv->changed=sync;
    QObject::connect(hue,&QSlider::valueChanged,&dialog,[&](int h){ sv->setHue(h); sync(sv->color()); });
    QObject::connect(hex,&QLineEdit::textChanged,&dialog,[&](const QString &v){ QColor c(v); const bool valid=QRegularExpression("^#[0-9A-Fa-f]{6}$").match(v).hasMatch()&&c.isValid(); add->setEnabled(valid); validation->setText(valid?QString():QObject::tr("Enter a valid six-digit hex colour.")); validation->setVisible(!valid); if(valid){ sv->setColor(c); {const QSignalBlocker b(hue); hue->setValue(c.hsvHue());} sync(c); } });
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(closeButton,&QAbstractButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(add,&QPushButton::clicked,&dialog,[&dialog,add]{if(add->isEnabled())dialog.accept();});
    sync(selected); dialog.adjustSize();
    QRect bounds=QGuiApplication::screenAt(QCursor::pos())?QGuiApplication::screenAt(QCursor::pos())->availableGeometry():QGuiApplication::primaryScreen()->availableGeometry();
    const int preferredWidth=qMax(344,qMin(480,chromePx(344)));
    const int width=qMax(160,qMin(bounds.width()-24,preferredWidth));
    dialog.setFixedWidth(width); scroll->setFixedWidth(width-16); scroll->setFixedHeight(qMax(80,qMin(dialog.sizeHint().height(),bounds.height()-96))); dialog.setFixedHeight(qMin(dialog.sizeHint().height(),bounds.height()-24));
    QWidget *owner=parent;
    while(owner&&owner->windowType()==Qt::Popup) owner=owner->parentWidget();
    if(owner&&owner->window()&&owner->window()->windowHandle()) {
        dialog.winId();
        dialog.windowHandle()->setTransientParent(owner->window()->windowHandle());
    }
    auto *screen=QGuiApplication::screenAt(QCursor::pos()); if(screen){ auto p=QCursor::pos(); p.setX(qBound(bounds.left(),p.x(),bounds.right()-dialog.width()+1)); p.setY(qBound(bounds.top(),p.y(),bounds.bottom()-dialog.height()+1)); dialog.move(p); }
    return dialog.exec()==QDialog::Accepted?selected:QColor();
}

void invokeCustomPicker(SwatchPopover *popover, const QColor &current) {
    QPointer<SwatchPopover> guard(popover);
    if(!guard) return;
    guard->setAttribute(Qt::WA_DeleteOnClose,false);
    guard->hide();
    const QColor chosen=runCustomColorPicker(guard.data(),current);
    if(!guard) return;
    guard->setAttribute(Qt::WA_DeleteOnClose,true);
    if(chosen.isValid()){emit guard->customPicked(chosen);guard->close();}
    else {guard->show();guard->setFocus();}
}
}

SwatchPopover::SwatchPopover(int current, QWidget *parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint), m_current(qBound(0, current, 5)), m_focus(qBound(0, current, 5)) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setFixedSize(2 * kSwPad + 6 * kSw + 5 * kSwGap, 80);
    setAccessibleName(tr("Note colour"));
    connect(themeNotifier(), &ThemeNotifier::changed, this, qOverload<>(&QWidget::update));
}

SwatchPopover::SwatchPopover(int current, const QColor &currentCustom, const QStringList &customColors, QWidget *parent)
    : SwatchPopover(current,parent) {
    m_extended=true; m_currentCustom=currentCustom; m_customColors=customColors;
    const QFont paletteFont=chromeFont(11);
    const int paletteLabelHeight=QFontMetrics(paletteFont).height();
    m_titleHeight=paletteLabelHeight;
    m_swatchTop=qMax(50,12+m_titleHeight+14);
    m_sectionDivider=m_swatchTop+30+12;
    m_customLabelTop=m_sectionDivider+8;
    m_customTop=m_customLabelTop+paletteLabelHeight+8;
    const int customRowHeight=qMax(38,30+8);
    setFixedSize(344,m_customTop+((m_customColors.size()+7)/7)*customRowHeight+12);
    for (int i=0;i<6;++i) {
        auto *button=new QPushButton(this); button->setGeometry(swatch(i).adjusted(-4,-4,4,4));
        button->setAccessibleName(tr("Note colour %1").arg(colorName(i))); button->setToolTip(colorName(i));
        button->setFocusPolicy(Qt::TabFocus); button->setStyleSheet("QPushButton { background: transparent; border: 1px solid transparent; border-radius: 8px; padding: 0; min-width: 0; min-height: 0; } QPushButton:hover { background: transparent; border: 2px solid palette(mid); } QPushButton:focus { background: transparent; border: 2px solid palette(highlight); }");
        button->installEventFilter(this);
        connect(button,&QPushButton::clicked,this,[this,i]{emit picked(i);close();}); m_presetButtons.append(button);
    }
    const int addIndex=m_customColors.size(); const QPoint addPos(20+(addIndex%7)*40,m_customTop+(addIndex/7)*customRowHeight);
    m_addColorButton=new QPushButton(this); m_addColorButton->setObjectName("hnAddNoteColor"); m_addColorButton->setIcon(ui::icon("plus",theme().text,16)); m_addColorButton->setIconSize(QSize(16,16)); m_addColorButton->setMinimumSize(0,0); m_addColorButton->setMaximumSize(30,30); m_addColorButton->setGeometry(addPos.x(),addPos.y(),30,30); m_addColorButton->setAccessibleName(tr("Add a note colour")); m_addColorButton->setToolTip(tr("Add a note colour")); m_addColorButton->setFocusPolicy(Qt::TabFocus); m_addColorButton->setStyleSheet("QPushButton { min-width: 0; min-height: 0; padding: 0; background: palette(button); border: 1px solid palette(mid); border-radius: 8px; } QPushButton:hover { background: palette(mid); } QPushButton:focus { border: 2px solid palette(highlight); }");
    m_addColorButton->installEventFilter(this);
    connect(m_addColorButton,&QPushButton::clicked,this,[this]{invokeCustomPicker(this,m_currentCustom);});
    for(int i=0;i<m_customColors.size();++i){ auto *button=new QPushButton(this); button->setGeometry(customSwatch(i).adjusted(-4,-4,4,4)); button->setAccessibleName(tr("Saved note colour %1").arg(QColor(m_customColors[i]).name())); button->setAccessibleDescription(QColor(m_customColors[i]).name()); button->setToolTip(QColor(m_customColors[i]).name()); button->setFocusPolicy(Qt::TabFocus); button->setStyleSheet("QPushButton { background: transparent; border: 1px solid transparent; border-radius: 7px; min-width: 0; min-height: 0; padding: 0; } QPushButton:hover { background: transparent; border: 2px solid palette(mid); } QPushButton:focus { background: transparent; border: 2px solid palette(highlight); }"); button->installEventFilter(this); connect(button,&QPushButton::clicked,this,[this,i]{emit customPicked(QColor(m_customColors[i]));close();}); m_customButtons.append(button); }
    for(int i=0;i<m_presetButtons.size();++i) QWidget::setTabOrder(m_presetButtons[i],i+1<m_presetButtons.size()?static_cast<QWidget *>(m_presetButtons[i+1]):(!m_customButtons.isEmpty()?static_cast<QWidget *>(m_customButtons.first()):static_cast<QWidget *>(m_addColorButton)));
    for(int i=0;i<m_customButtons.size();++i) QWidget::setTabOrder(m_customButtons[i],i+1<m_customButtons.size()?static_cast<QWidget *>(m_customButtons[i+1]):static_cast<QWidget *>(m_addColorButton));
}

QString SwatchPopover::colorName(int i) {
    static const char *n[6] = {QT_TR_NOOP("Red"), QT_TR_NOOP("Blue"), QT_TR_NOOP("Yellow"), QT_TR_NOOP("Green"), QT_TR_NOOP("Black"), QT_TR_NOOP("White")};
    return QObject::tr(n[qBound(0, i, 5)]);
}

QRect SwatchPopover::swatch(int i) const { return m_extended ? QRect(20+i*50,m_swatchTop,30,30) : QRect(kSwPad + i * (kSw + kSwGap), 40, kSw, kSw); }
QRect SwatchPopover::customSwatch(int i) const { return QRect(20+(i%7)*40,m_customTop+(i/7)*qMax(38,30+8),30,30); }

int SwatchPopover::at(const QPoint &p) const {
    for (int i = 0; i < 6; ++i) if (swatch(i).adjusted(-4, -4, 4, 4).contains(p)) return i;
    if (m_extended) {
        if (m_addColorButton && m_addColorButton->geometry().adjusted(-2,-2,2,2).contains(p)) return 6 + m_customColors.size();
        for(int i=0;i<m_customColors.size();++i) if(customSwatch(i).adjusted(-3,-3,3,3).contains(p)) return 6+i;
    }
    return -1;
}

void SwatchPopover::popup(const QPoint &g) {
    auto *screen = QGuiApplication::screenAt(g);
    if (!screen) screen = this->screen();
    const QRect bounds = screen->availableGeometry();
    if(m_extended) resize(qMin(width(),bounds.width()-8),qMin(height(),bounds.height()-8));
    move(qBound(bounds.left(), g.x(), qMax(bounds.left(), bounds.right() - width() + 1)),
         qBound(bounds.top(), g.y(), qMax(bounds.top(), bounds.bottom() - height() + 1)));
    show();
    setFocus();
}

void SwatchPopover::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = theme();
    const auto role = hn::theme::surfaces(t);
    p.setRenderHint(QPainter::Antialiasing, hn::theme::popupRadius(t) > 0);
    p.setBrush(role.overlay);
    p.setPen(role.boundary);
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), hn::theme::popupRadius(t), hn::theme::popupRadius(t));
    p.setFont(m_extended?chromeFont(11):labelFont(10));
    p.setPen(t.muted);
    p.drawText(QRect(kSwPad, 8, width() - 2 * kSwPad, m_titleHeight+8), Qt::AlignVCenter | Qt::AlignLeft, tr("Note colour"));
    p.setPen(t.text);
    p.setFont(m_extended?chromeFont(11,QFont::DemiBold):uiFont(11, QFont::DemiBold));
    QString shownName=m_currentCustom.isValid()?m_currentCustom.name():colorName(m_focus);
    if(m_hover>=6&&m_hover<6+m_customColors.size()) shownName=m_customColors[m_hover-6];
    else if(m_hover==6+m_customColors.size()) shownName=tr("Add a note colour");
    else if(m_hover>=0) shownName=colorName(m_hover);
    p.drawText(QRect(kSwPad, 8, width() - 2 * kSwPad, m_titleHeight+8), Qt::AlignVCenter | Qt::AlignRight, shownName);
    if(m_extended){p.setPen(role.boundary);p.drawLine(16,m_sectionDivider,width()-16,m_sectionDivider);}
    p.setBrush(Qt::NoBrush);
    for (int i = 0; i < 6; ++i) {
        const QRect r = swatch(i);
        if(m_extended){QPainterPath shape;shape.addRoundedRect(r,chromePx(5),chromePx(5));p.fillPath(shape,noteColor(i));}else p.fillRect(r,noteColor(i));
        p.setPen(QPen(t.border, 1));
        if(m_extended) p.drawRoundedRect(r,chromePx(5),chromePx(5)); else p.drawRect(r.adjusted(0, 0, -1, -1));
        if (!m_currentCustom.isValid() && i == m_current) {   // current preset colour: solid ring
            p.setPen(QPen(t.text, 2));
            p.drawRect(r.adjusted(-3, -3, 2, 2));
        } else if (i == m_hover) {
            p.setPen(QPen(t.muted, 1));
            p.drawRect(r.adjusted(-3, -3, 2, 2));
        }
        if (i == m_focus && hasFocus()) {   // keyboard cursor: accent underline
            p.fillRect(QRect(r.left(), r.bottom() + 5, r.width(), 2), t.accent);
        }
    }
    if (m_extended) {
        p.setFont(chromeFont(11)); p.setPen(t.muted); p.drawText(QRect(kSwPad,m_customLabelTop,width()-2*kSwPad,m_titleHeight+4),Qt::AlignVCenter|Qt::AlignLeft,tr("Your colours"));
        for(int i=0;i<m_customColors.size();++i){ QRect r=customSwatch(i); QColor c(m_customColors[i]); QPainterPath shape;shape.addRoundedRect(r,chromePx(5),chromePx(5));p.fillPath(shape,c);p.setPen(QPen(t.border,1));p.drawPath(shape); if(c.name()==m_currentCustom.name()){p.setPen(QPen(t.text,2));p.drawRoundedRect(r.adjusted(-3,-3,3,3),chromePx(6),chromePx(6));} }
    }
}

void SwatchPopover::mouseMoveEvent(QMouseEvent *e) {
    const int h = at(e->position().toPoint());
    setCursor(h>=0?Qt::PointingHandCursor:Qt::ArrowCursor);
    if (h != m_hover) { m_hover = h; update(); }
}

void SwatchPopover::mousePressEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (i < 0) { QWidget::mousePressEvent(e); return; }
    if (m_extended && i >= 6) {
        QColor chosen;
        if (i == 6 + m_customColors.size()) {invokeCustomPicker(this,m_currentCustom);return;}
        else chosen=QColor(m_customColors[i-6]);
        if(chosen.isValid()){ emit customPicked(chosen); close(); }
        return;
    }
    emit picked(i);
    close();
}

void SwatchPopover::keyPressEvent(QKeyEvent *e) {
    if (m_extended && (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal)) {
        invokeCustomPicker(this,m_currentCustom);
        return;
    }
    if (m_extended && e->key() >= Qt::Key_7 && e->key() <= Qt::Key_9) {
        const int customIndex=e->key()-Qt::Key_7;
        if (customIndex<m_customColors.size()) { emit customPicked(QColor(m_customColors[customIndex])); close(); return; }
    }
    switch (e->key()) {
    case Qt::Key_Left: m_focus = (m_focus + 5) % 6; m_hover = -1; update(); return;
    case Qt::Key_Right: m_focus = (m_focus + 1) % 6; m_hover = -1; update(); return;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space: emit picked(m_focus); close(); return;
    case Qt::Key_Escape: close(); return;
    default:
        if (e->key() >= Qt::Key_1 && e->key() <= Qt::Key_6) { emit picked(e->key() - Qt::Key_1); close(); return; }
    }
    QWidget::keyPressEvent(e);
}

bool SwatchPopover::eventFilter(QObject *object, QEvent *event) {
    if(m_extended&&event->type()==QEvent::KeyPress) {
        auto *button=qobject_cast<QPushButton *>(object);
        auto *key=static_cast<QKeyEvent *>(event);
        QVector<QPointer<QPushButton>> buttons=m_presetButtons;
        buttons+=m_customButtons;
        if(m_addColorButton) buttons.append(m_addColorButton);
        const int index=buttons.indexOf(button);
        if(index>=0) {
            if(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter||key->key()==Qt::Key_Space) {
                button->click();
                return true;
            }
            if(key->key()==Qt::Key_Left||key->key()==Qt::Key_Right) {
                const int delta=key->key()==Qt::Key_Left?-1:1;
                const int next=(index+delta+buttons.size())%buttons.size();
                buttons[next]->setFocus(Qt::TabFocusReason);
                return true;
            }
        }
    }
    return QWidget::eventFilter(object,event);
}

} // namespace hn::app::ui
