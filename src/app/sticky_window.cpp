#include "sticky_window.h"
#include "controller.h"
#include "panel_dock.h"
#include "ui_common.h"
#include <QCloseEvent>
#include <QApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <QScreen>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>

using namespace hn::platform;

namespace hn::app {

// Everything but the buttons and chip is a drag handle (native compositor move).
class StickyHeader : public QWidget {
public:
    std::function<void(const QPoint &)> onContext;
    ui::ElidedLabel *title;
    explicit StickyHeader(QWidget *parent) : QWidget(parent) {
        setFixedHeight(StickyWindow::kHeader);
        setCursor(Qt::SizeAllCursor);
        title = new ui::ElidedLabel(this);
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) { if (auto *wh = window()->windowHandle()) wh->startSystemMove(); }
        e->accept();
    }
    void contextMenuEvent(QContextMenuEvent *e) override { if (onContext) onContext(e->globalPos()); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto s = hn::theme::surfaces(ui::theme());
        p.fillRect(rect(), s.panel);
        p.fillRect(QRect(0, height() - 1, width(), 1), s.quietBoundary);
    }
};

StickyWindow::StickyWindow(AppController *c, NoteSession *s)
    : QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint), m_c(c), m_session(s), m_id(WindowIdentity::create(Role::Sticky)) {
    // Identity first: the initial title "hyprnotes-sticky:<token>" is what compositor rules match (before show()).
    applyIdentity(this, m_id);
    setWindowIcon(ui::appIcon());
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    const auto st = c->settings();
    setMinimumSize(st.stickyMin);
    resize(st.stickySize);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(kEdge, kEdge, kEdge, kEdge);
    root->setSpacing(0);

    m_header = new StickyHeader(this);
    auto *h = new QHBoxLayout(m_header);
    h->setContentsMargins(8, 0, 0, 0);
    h->setSpacing(0);
    m_chip = new ui::ChipButton(m_header);
    m_format = new ui::IconButton("format", tr("Formatting toolbar"), m_header, kHeader);
    m_format->setToolTip(tr("Show formatting toolbar"));
    m_format->setCheckable(true);
    m_format->installEventFilter(this);
    m_popIn = new ui::IconButton("organizer", tr("Move to Organizer"), m_header, kHeader);
    m_close = new ui::IconButton("close", tr("Close note"), m_header, kHeader);
    m_windowActions = new ui::IconButton("more", tr("Window actions"), m_header, kHeader);
    m_windowActions->setObjectName("hnStickyWindowActions");
    auto *windowMenu = new QMenu(m_windowActions);
    connect(windowMenu->addAction(tr("Move to Organizer")), &QAction::triggered, this, [this] { m_c->popIn(m_session->rel()); });
    auto *pin = windowMenu->addAction(tr("Show on all workspaces"));
    pin->setCheckable(true);
    connect(windowMenu, &QMenu::aboutToShow, this, [this, pin] { pin->setChecked(m_mode == WorkspaceMode::AllWorkspaces); });
    connect(pin, &QAction::triggered, this, [this](bool on) {
        m_c->setWorkspaceMode(m_session->rel(), on ? WorkspaceMode::AllWorkspaces : WorkspaceMode::ThisWorkspace);
    });
    m_panelsAction = windowMenu->addAction(tr("Plugin panels"));
    connect(m_panelsAction, &QAction::triggered, this, [this] { openPanels(); });
    connect(m_windowActions, &QAbstractButton::clicked, this, [this, windowMenu] {
        windowMenu->popup(m_windowActions->mapToGlobal(QPoint(0, m_windowActions->height())));
    });
    h->addWidget(m_header->title, 1);
    h->addWidget(m_chip);
    h->addSpacing(4);
    h->addWidget(m_format);
    h->addSpacing(4); // editing tools and window actions form separate groups
    h->addWidget(m_popIn);
    h->addWidget(m_windowActions);
    h->addWidget(m_close);
    m_windowActions->hide();
    root->addWidget(m_header);

    m_slot = new QWidget(this);
    // At the minimum height, let the editor yield space to scrollable recovery controls.
    m_slot->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    m_slotLay = new QVBoxLayout(m_slot);
    m_slotLay->setContentsMargins(0, 0, 0, 0);
    root->addWidget(m_slot, 1);

    m_toolbarHost = new QWidget(this);   // below the editor: toggling never moves or reflows the text above it
    m_toolbarLay = new QVBoxLayout(m_toolbarHost);
    m_toolbarLay->setContentsMargins(0, 0, 0, 0);
    m_toolbarHost->hide();
    root->addWidget(m_toolbarHost);
    m_fade = new ui::FadeOverlay(m_toolbarHost);

    m_status = new StatusStrip(c, this);
    root->addWidget(m_status);

    connect(m_close, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_popIn, &QAbstractButton::clicked, this, [this] { m_c->popIn(m_session->rel()); });
    connect(m_format, &QAbstractButton::toggled, this, [this](bool on) { setToolbarShown(on); });
    connect(m_chip, &QAbstractButton::clicked, this, [this] {
        m_c->setWorkspaceMode(m_session->rel(), m_mode == WorkspaceMode::ThisWorkspace ? WorkspaceMode::AllWorkspaces : WorkspaceMode::ThisWorkspace);
    });
    m_header->onContext = [this](const QPoint &g) { m_c->showNoteContextMenu(m_session->rel(), g, this, true); };
    connect(s, &NoteSession::titleChanged, this, &StickyWindow::refreshTitle);
    connect(&c->plugins(), &PluginService::panelsChanged, this, [this] { syncPanels(); });
    connect(c, &AppController::noteColorChanged, this, [this](const QString &r) { if (r == m_session->rel()) update(); });
    connect(c, &AppController::themeChanged, this, [this] {
        refreshTitle();
        updateChip();
        updateHeaderLayout();
        for (auto *w : findChildren<QWidget *>()) w->update();
        update();
    });
    setWorkspaceMode(WorkspaceMode::ThisWorkspace);
    syncPanels();
    refreshTitle();
    m_status->setSession(s);
    attach();
    updateHeaderLayout();
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) { updateStatusBudget(now); });
    const auto revealFeedback = [this] {
        if (!m_session || m_session->editor()->parentWidget() != m_slot) return;
        if (toolbarShown() && !feedbackAndToolbarFit()) setToolbarShown(false);
        if (layout()) layout()->activate();
        updateStatusBudget(QApplication::focusWidget());
    };
    connect(s->editor(), &hn::editor::NoteEditor::smartFormattingApplied, this, revealFeedback);
    connect(s->editor(), &hn::editor::NoteEditor::smartFeedbackFocusRequested, this, revealFeedback);
    c->bindShortcuts(this, [this] { return m_session; });
    auto *help = new QShortcut(QKeySequence(Qt::Key_F1), this);
    connect(help, &QShortcut::activated, this, [this] { m_c->showShortcuts(this); });
    auto *context = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F10), this);
    connect(context, &QShortcut::activated, this, [this] {
        m_c->showNoteContextMenu(m_session->rel(), m_header->mapToGlobal(QPoint(8, m_header->height())), this, true);
    });
}

StickyWindow::~StickyWindow() { detach(); }

// The header button exists only while some plugin has a panel; the popup is created per opening and destroyed on close.
void StickyWindow::syncPanels() {
    const bool has = m_c->plugins().hasPanels();
    if (has && !m_panels) {
        m_panels = new DockToggle(m_header);
        m_panels->setCheckable(false);
        static_cast<QHBoxLayout *>(m_header->layout())->insertWidget(2, m_panels);   // before the workspace chip... after the title
        connect(m_panels, &QAbstractButton::clicked, this, [this] { if (m_popup) m_popup->close(); else openPanels(); });
    } else if (!has && m_panels) {
        if (m_popup) m_popup->close();
        delete m_panels;
        m_panels = nullptr;
    }
    m_panelsAction->setVisible(has);
    updateHeaderLayout();
}

PanelDock *StickyWindow::openPanels() {
    if (!m_c->plugins().hasPanels()) return nullptr;
    if (m_popup) return m_popup;
    auto *d = new PanelDock(m_c, this, true);
    d->setAttribute(Qt::WA_DeleteOnClose);
    const QRect bounds = screen()->availableGeometry();
    d->setFixedSize(qMin(bounds.width(), qBound(int(PanelDock::kMinW), width() - 2 * kEdge, 360)),
                    qMin(bounds.height(), qMax(200, height() - m_header->height() - 2 * kEdge)));
    d->setSession(m_session.data());
    connect(d, &PanelDock::closeRequested, d, &QWidget::close);
    const QPoint desired = mapToGlobal(QPoint(width() - kEdge - d->width(), kEdge + m_header->height()));
    d->move(qBound(bounds.left(), desired.x(), bounds.right() - d->width() + 1),
            qBound(bounds.top(), desired.y(), bounds.bottom() - d->height() + 1));
    d->show();
    d->view()->setFocus();
    m_popup = d;
    return d;
}

QWidget *StickyWindow::header() const { return m_header; }

void StickyWindow::attach() {
    if (!m_session || m_session->editor()->parentWidget() == m_slot) return;
    m_slotLay->addWidget(m_session->editor());
    m_session->editor()->installEventFilter(this);
    m_toolbarLay->addWidget(m_session->toolbar());
    m_session->editor()->show();
    m_session->toolbar()->show();
}

void StickyWindow::detach() {
    if (!m_session) return;
    const bool ownedEditor = m_session->editor()->parentWidget() == m_slot;
    for (QWidget *w : {static_cast<QWidget *>(m_session->editor()), static_cast<QWidget *>(m_session->toolbar())}) {
        if (w->parentWidget() == m_slot || w->parentWidget() == m_toolbarHost) {
            w->removeEventFilter(this);
            w->hide();
            w->setParent(nullptr);
        }
    }
    // Hiding an attached focused editor emits focusChanged; release the old
    // window's space policy only after that editor has been reparented away.
    if (ownedEditor) m_session->editor()->setSmartFeedbackSuppressed(false);
}

void StickyWindow::present(bool focus) {
    if (!isVisible()) {
        setAttribute(Qt::WA_ShowWithoutActivating, !focus);   // passive session restore must not steal focus
        show();
    }
    if (focus) {
        raise();
        activateWindow();
        m_session->editor()->focusEditor();
    }
}

bool StickyWindow::toolbarShown() const { return m_toolbarHost->isVisibleTo(const_cast<StickyWindow *>(this)); }

void StickyWindow::setToolbarShown(bool on) {
    if (on == toolbarShown()) return;
    m_format->setChecked(on);
    m_format->setToolTip(on ? tr("Hide formatting toolbar (Esc)") : tr("Show formatting toolbar"));
    m_toolbarHost->setVisible(on);
    updateStatusBudget(QApplication::focusWidget());
    if (on) m_fade->play();
    if (auto *ed = m_session->editor(); ed) ed->focusEditor();
}

bool StickyWindow::eventFilter(QObject *watched, QEvent *event) {
    if (m_session && watched == m_session->editor()) {
        if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::ChildAdded
            || event->type() == QEvent::Show || event->type() == QEvent::Hide || event->type() == QEvent::Resize)
            QTimer::singleShot(0, this, [this] { updateStatusBudget(QApplication::focusWidget()); });
    }
    if (watched == m_format && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Space || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            setToolbarShown(true);
            m_session->toolbar()->focusFirstControl();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void StickyWindow::setWorkspaceMode(WorkspaceMode m) {
    m_mode = m;
    m_chip->setFilled(m == WorkspaceMode::AllWorkspaces);
    m_chip->setIconName(m == WorkspaceMode::AllWorkspaces ? "pin" : "");
    updateChip();
}

void StickyWindow::updateChip() {
    const bool all = m_mode == WorkspaceMode::AllWorkspaces;
    m_chip->setText(all ? tr("Pinned") : tr("This workspace"));
    m_chip->setToolTip(all ? tr("Shown on all workspaces (pinned). Click for this workspace only.") : tr("Shown on this workspace only. Click to show on all workspaces."));
    m_chip->setAccessibleName(m_chip->toolTip());
    m_chip->setFixedSize(m_chip->sizeHint());
    m_chip->setFont(ui::chromeLabelFont(10));
    updateHeaderLayout();
}

void StickyWindow::updateHeaderLayout() {
    if (!m_header || !m_windowActions) return;
    // Keep the labelled disclosure in comfortable windows; a measured compact
    // route retains the tooltip and keyboard name without squeezing the title.
    const bool labelledFormat = width() >= ui::chromePx(520);
    m_format->setLabel(labelledFormat ? tr("Format") : QString());
    const int side = qMax(m_format->height(), qMax(m_popIn->height(), m_close->height()));
    m_header->setFixedHeight(qMax(kHeader, qMax(side, QFontMetrics(ui::chromeFont(13, QFont::Bold)).height() + 8)));
    const int required = 8 + 48 + m_chip->sizeHint().width() + 8 + m_format->width() + m_popIn->width() + m_close->width()
        + (m_panels ? m_panels->width() : 0);
    const bool compact = required > width() - 2 * kEdge;
    m_chip->setVisible(!compact);
    m_popIn->setVisible(!compact);
    if (m_panels) m_panels->setVisible(!compact);
    m_windowActions->setVisible(compact);
    if (auto *layout = m_header->layout()) { layout->invalidate(); layout->activate(); }
    updateStatusBudget(QApplication::focusWidget());
}

bool StickyWindow::feedbackAndToolbarFit() const {
    if (!m_session || !layout()) return true;
    auto *editor = m_session->editor();
    auto *feedback = editor->findChild<QWidget *>(QStringLiteral("smartFormattingFeedback"));
    if (!feedback) return true;
    const auto margins = layout()->contentsMargins();
    const int available = height() - margins.top() - margins.bottom() - m_header->height();
    const int line = qMax(editor->activeEdit()->fontMetrics().height() + 4, editor->activeEdit()->minimumSizeHint().height());
    const int spacing = editor->layout() ? qMax(0, editor->layout()->spacing()) : 0;
    return available >= qMax(m_toolbarHost->height(), m_toolbarHost->sizeHint().height())
        + feedback->sizeHint().height() + line + spacing;
}

void StickyWindow::updateStatusBudget(QWidget *focused) {
    if (!m_status || !m_header || !m_session || !layout()) return;
    auto *editor = m_session->editor();
    if (editor->parentWidget() != m_slot) return;
    editor->setSmartFeedbackSuppressed(toolbarShown() && !feedbackAndToolbarFit());
    const auto margins = layout()->contentsMargins();
    const int available = qMax(0, height() - margins.top() - margins.bottom() - m_header->height()
        - (m_toolbarHost->isVisible() ? m_toolbarHost->height() : 0));
    QWidget *edit = editor->activeEdit();
    const int editorLine = qMax(edit->fontMetrics().height() + 4, edit->minimumSizeHint().height());
    int budget = -1;
    QWidget *bar = editor->findChild<QWidget *>(QStringLiteral("findBar"));
    QWidget *smartBar = editor->findChild<QWidget *>(QStringLiteral("smartFormattingFeedback"));
    if (smartBar && smartBar->isVisible() && !(focused && m_status->isAncestorOf(focused))) {
        const int spacing = editor->layout() ? qMax(0, editor->layout()->spacing()) : 0;
        budget = qMax(0, available - smartBar->sizeHint().height() - editorLine - spacing);
    } else if (bar && bar->isVisible() && focused && bar->isAncestorOf(focused)) {
        auto *scroll = bar->findChild<QScrollArea *>(QStringLiteral("findScroll"));
        if (scroll && editor->layout() && bar->layout()) {
            const int controlHeight = qMax(focused->height(), focused->sizeHint().height());
            const auto barMargins = bar->layout()->contentsMargins();
            const int scrollFrame = 2 * scroll->frameWidth();
            const int horizontalBar = scroll->horizontalScrollBar()->isVisible()
                ? scroll->horizontalScrollBar()->sizeHint().height() : 0;
            const int editorSpacing = editor->layout()->spacing() > 0 ? editor->layout()->spacing() : 0;
            const int reserve = barMargins.top() + barMargins.bottom() + scrollFrame + horizontalBar
                + controlHeight + editorLine + editorSpacing;
            budget = qMax(0, available - reserve);
        }
    } else if (bar && bar->isVisible() && focused && m_status->isAncestorOf(focused)) {
        const int controlHeight = qMax(focused->height(), focused->sizeHint().height());
        budget = qMin(available, controlHeight + 3);
    } else if (focused) {
        if (focused == edit || edit->isAncestorOf(focused)) {
            budget = qMax(0, available - editorLine);
        }
    }
    if (budget >= 0) budget = qMin(budget, available);
    m_status->setHeightBudget(budget);
}

void StickyWindow::refreshTitle() {
    if (!m_session || !m_header || !m_header->title) return;
    const QString t = m_session->title();
    m_header->title->setText(t.isEmpty() ? tr("Untitled") : t);
    m_header->title->setTextFont(ui::chromeFont(13, QFont::Bold));
    m_header->title->setColor(isActiveWindow() ? ui::theme().text : ui::theme().muted);
    if (m_titled) setWindowTitle(m_header->title->text());   // only after the initial identity title was mapped
}

// ---------------------------------------------------------------- painting / chrome
void StickyWindow::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        refreshTitle();
        update();
    }
}

void StickyWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto &t = ui::theme();
    const auto surfaces = hn::theme::surfaces(t);
    p.fillRect(rect(), surfaces.editor);
    p.setPen(isActiveWindow() ? surfaces.boundary : surfaces.quietBoundary);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    p.fillRect(QRect(1, 0, qMax(0, width() - 2), 2), m_c->noteColorValue(m_session->rel()));
    if (!m_titled) {
        m_titled = true;   // first frame committed: from now on the window title may follow the note
        QTimer::singleShot(0, this, [this] { refreshTitle(); setWindowTitle(m_header->title->text()); });
    }
}

Qt::Edges StickyWindow::edgesAt(const QPoint &p) const {
    Qt::Edges e;
    if (p.x() < kEdge) e |= Qt::LeftEdge;
    if (p.x() >= width() - kEdge) e |= Qt::RightEdge;
    if (p.y() < kEdge) e |= Qt::TopEdge;
    if (p.y() >= height() - kEdge) e |= Qt::BottomEdge;
    return e;
}

void StickyWindow::mouseMoveEvent(QMouseEvent *e) {
    const Qt::Edges ed = edgesAt(e->position().toPoint());
    if (ed == (Qt::LeftEdge | Qt::TopEdge) || ed == (Qt::RightEdge | Qt::BottomEdge)) setCursor(Qt::SizeFDiagCursor);
    else if (ed == (Qt::RightEdge | Qt::TopEdge) || ed == (Qt::LeftEdge | Qt::BottomEdge)) setCursor(Qt::SizeBDiagCursor);
    else if (ed & (Qt::LeftEdge | Qt::RightEdge)) setCursor(Qt::SizeHorCursor);
    else if (ed & (Qt::TopEdge | Qt::BottomEdge)) setCursor(Qt::SizeVerCursor);
    else unsetCursor();
}

void StickyWindow::mousePressEvent(QMouseEvent *e) {
    const Qt::Edges ed = edgesAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && ed && windowHandle()) windowHandle()->startSystemResize(ed);   // native compositor resize
}

void StickyWindow::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    if (m_popup) { m_popup->close(); m_popup = nullptr; }
    updateChip();
    updateStatusBudget(QApplication::focusWidget());
    if (isVisible()) m_c->stickyGeometryChanged(m_session->rel());
}
void StickyWindow::moveEvent(QMoveEvent *e) {
    QWidget::moveEvent(e);
    if (m_popup) { m_popup->close(); m_popup = nullptr; }
    if (isVisible()) m_c->stickyGeometryChanged(m_session->rel());
}

void StickyWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape) { if (toolbarShown()) setToolbarShown(false); return; }
    QWidget::keyPressEvent(e);
}

void StickyWindow::closeEvent(QCloseEvent *e) {
    if (m_transferred || m_c->exiting()) { e->accept(); return; }
    e->ignore();                          // the controller closes it once the save path allows
    m_c->closeStickyByUser(m_session->rel());
}

} // namespace hn::app
