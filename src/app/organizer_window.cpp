#include <QDragEnterEvent>
#include <QDropEvent>
#include "organizer_window.h"
#include "panel_dock.h"
#include "controller.h"
#include "settings_dialog.h"
#include "hn/platform/window_identity.h"
#include "ui_common.h"
#include "action_row.h"
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QShortcut>
#include <QToolTip>
#include <QHelpEvent>
#include <QCloseEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStackedLayout>
#include <QVBoxLayout>

using namespace hn::core;

namespace hn::app {

namespace {
void reserveSearchClearButtonSpace(QLineEdit *search, const ui::IconButton *clearButton) {
    constexpr int edgeInset = 4;
    constexpr int textGap = 4;
    const QMargins margins = search->textMargins();
    const int right = clearButton->width() + edgeInset + textGap;
    if (margins.right() != right)
        search->setTextMargins(margins.left(), margins.top(), right, margins.bottom());
}
} // namespace

// 72 px pane header: title, folder + hairline tag chips (click a chip to filter), colour swatch, pop-out and more.
class PaneHeader : public QWidget {
public:
    friend class hn::app::OrganizerWindow;
    ui::ElidedLabel *title;
    QWidget *pop = nullptr, *more = nullptr, *toggle = nullptr;
    QColor color;
    QString folder, fallback;
    QStringList tags;
    std::function<void(const QString &)> onTag;
    std::function<void(const QPoint &)> onColor;
    explicit PaneHeader(QWidget *p) : QWidget(p) {
        setMouseTracking(true);
        title = new ui::ElidedLabel(this);
        connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, this, [this] { relayout(); update(); });
        relayout();
    }
    int titleHeight() const { return qMax(24, QFontMetrics(ui::chromeFont(16, QFont::DemiBold)).height()); }
    int metaY() const { return 10 + titleHeight() + 2; }
    int metaHeight() const { return qMax(18, QFontMetrics(ui::chromeFont(11)).height() + 4); }
    int actionsLeft() const {
        int space = 12 + (more ? more->width() : 32) + 4 + (pop ? pop->width() : 32) + 16 + ui::chromePx(20) + 20;
        if (toggle && toggle->isVisibleTo(this)) space += toggle->width() + 4;
        return width() - space;
    }
    QRect swatchRect() const {
        const int side = ui::chromePx(12);
        const int right = width() - 12 - (more ? more->width() : 32) - 4 - (pop ? pop->width() : 32) - 16;
        return QRect(right - side, (height() - side) / 2, side, side);
    }
    QRect swatchHitRect() const {
        const int side = qMax(24, ui::chromePx(28));
        return QRect(swatchRect().center().x() - side / 2, (height() - side) / 2, side, side);
    }
protected:
    bool event(QEvent *e) override {
        if (e->type() == QEvent::ToolTip && swatchHitRect().contains(static_cast<QHelpEvent *>(e)->pos())) {
            QToolTip::showText(static_cast<QHelpEvent *>(e)->globalPos(), QObject::tr("Note colour"), this);
            return true;
        }
        return QWidget::event(e);
    }
    void resizeEvent(QResizeEvent *) override { relayout(); }
    void relayout() {
        setFixedHeight(qMax(62, metaY() + metaHeight() + 8));
        title->setTextFont(ui::chromeFont(16, QFont::DemiBold));
        title->setGeometry(20, 10, qMax(0, actionsLeft() - 20), titleHeight());
        int right = width() - 12;
        for (QWidget *button : {more, pop}) if (button) {
            right -= button->width(); button->move(right, (height() - button->height()) / 2); right -= 4;
        }
        if (toggle) toggle->move(actionsLeft() + 4, (height() - toggle->height()) / 2);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        int h = -1;
        for (int i = 0; i < m_hits.size(); ++i) if (m_hits[i].contains(e->position().toPoint())) h = i;
        const bool onSwatch = swatchHitRect().contains(e->position().toPoint());
        setCursor(h >= 0 || onSwatch ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (h != m_hover) { m_hover = h; update(); }
    }
    void leaveEvent(QEvent *) override { if (m_hover >= 0) { m_hover = -1; update(); } }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        const QPoint pt = e->position().toPoint();
        for (int i = 0; i < m_hits.size(); ++i) if (m_hits[i].contains(pt) && onTag) { onTag(tags[i]); return; }
        if (swatchHitRect().contains(pt) && onColor) onColor(mapToGlobal(swatchHitRect().bottomLeft() + QPoint(-8, 8)));
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto &t = ui::theme();
        const auto surfaces = hn::theme::surfaces(t);
        p.fillRect(rect(), surfaces.editor);
        p.fillRect(QRect(0, height() - 1, width(), 1), surfaces.quietBoundary);
        const QRect sw = swatchRect();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t.border, 1));
        p.setBrush(color.isValid()?color:ui::noteColor(0));
        p.drawEllipse(sw.adjusted(0, 0, -1, -1));
        int x = 20;
        const int right = actionsLeft();
        if (!folder.isEmpty()) {
            p.setFont(ui::chromeLabelFont(10));
            p.setPen(t.muted);
            const QString f = p.fontMetrics().elidedText(folder, Qt::ElideRight, qMax(0, right - x));
            p.drawText(QRect(x, metaY(), qMax(0, right - x), metaHeight()), Qt::AlignVCenter | Qt::AlignLeft, f);
            x += p.fontMetrics().horizontalAdvance(f) + 12;
        }
        m_hits.clear();
        if (!tags.isEmpty()) m_hits = ui::paintTagChips(&p, QRect(x, metaY(), qMax(0, right - x), metaHeight()), tags, m_hover);
        else if (folder.isEmpty()) {
            p.setFont(ui::chromeFont(12));
            p.setPen(t.muted);
            p.drawText(QRect(x, metaY(), qMax(0, right - x), metaHeight()), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(fallback, Qt::ElideRight, qMax(0, right - x)));
        }
    }
private:
    QVector<QRect> m_hits;
    int m_hover = -1;
};

OrganizerWindow::OrganizerWindow(AppController *c) : QWidget(nullptr, Qt::Window), m_c(c) {
    const auto id = hn::platform::WindowIdentity::create(hn::platform::Role::Organizer);
    hn::platform::applyIdentity(this, id);   // before show()
    m_token = id.token;
    setWindowIcon(ui::appIcon());
    setMinimumSize(480, 420);
    resize(c->settings().organizerSize);

    m_model = new NoteListModel(this);
    m_model->colorOf = [c](const QString &r) { return c->noteColor(r); };
    m_model->colorValueOf = [c](const QString &r) { return c->noteColorValue(r); };
    m_model->isOpen = [c](const QString &r) { return c->stickyOf(r) != nullptr; };
    m_railModel = new RailModel(this);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    m_recoveryNoticeCard = new QWidget(this);
    m_recoveryNoticeCard->setObjectName("hnRecoveryNoticeCard");
    auto *noticeLayout = new QHBoxLayout(m_recoveryNoticeCard);
    noticeLayout->setContentsMargins(16, 8, 16, 8);
    noticeLayout->setSpacing(12);
    m_recoveryNotice = new QLabel(m_recoveryNoticeCard);
    m_recoveryNotice->setObjectName("hnRecoveryNotice");
    m_recoveryNotice->setTextFormat(Qt::PlainText);
    m_recoveryNotice->setWordWrap(true);
    m_recoveryNotice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_recoveryNotice->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    m_dismissRecoveryNotice = new QPushButton(tr("Dismiss"), m_recoveryNoticeCard);
    m_dismissRecoveryNotice->setObjectName("hnDismissRecoveryNotice");
    m_dismissRecoveryNotice->setAccessibleName(tr("Dismiss recovery notice"));
    m_dismissRecoveryNotice->setCursor(Qt::PointingHandCursor);
    m_dismissRecoveryNotice->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    noticeLayout->addWidget(m_recoveryNotice, 1);
    noticeLayout->addWidget(m_dismissRecoveryNotice, 0, Qt::AlignTop);
    connect(m_dismissRecoveryNotice, &QPushButton::clicked, this, [this] { m_c->dismissRecoveryNotice(); });
    outer->addWidget(m_recoveryNoticeCard);
    m_recoveryNoticeCard->hide();

    auto *content = new QWidget(this);
    auto *root = new QHBoxLayout(content);
    m_root = root;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->setSizeConstraint(QLayout::SetNoConstraint);
    auto vline = [this] { auto *l = new QWidget(this); l->setFixedWidth(1); l->setObjectName("hnVLine"); return l; };

    // ---- rail
    m_railToggle = new ui::IconButton("folder", tr("Folders and tags"), this, 32);
    m_railToggle->setObjectName("hnRailToggle");
    m_railToggle->setCheckable(true);
    m_railToggle->hide();
    root->addWidget(m_railToggle, 0, Qt::AlignTop);
    connect(m_railToggle, &QAbstractButton::clicked, this, [this](bool on) {
        m_railOpen = on; allocateColumns();
        if (on) m_rail->setFocus(Qt::TabFocusReason); else m_search->setFocus(Qt::TabFocusReason);
    });
    auto *railCol = m_railCol = new QWidget(this);
    railCol->setObjectName("hnRailColumn");
    railCol->setFixedWidth(184);
    auto *rl = new QVBoxLayout(railCol);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(0);
    auto *brand = new QWidget(railCol);
    brand->setFixedHeight(64);
    brand->setObjectName("hnBrand");
    auto *bl = new QHBoxLayout(brand);
    bl->setContentsMargins(16, 0, 8, 0);
    auto *mark = new QLabel(brand);
    mark->setPixmap(ui::appIcon().pixmap(QSize(20, 20), devicePixelRatioF()));
    auto *name = new QLabel(tr("Hyprnotes"), brand);
    name->setObjectName("hnBrandName");
    name->setMinimumWidth(0);
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_appMenuBtn = new ui::IconButton("more", tr("App menu"), brand, 28);
    m_settingsBtn = new ui::IconButton("settings", tr("Settings"), railCol, 28);
    m_settingsBtn->setLabel(tr("Settings"));
    m_settingsBtn->setObjectName("hnSettingsButton");
    bl->addWidget(mark);
    bl->addSpacing(8);
    bl->addWidget(name, 1);
    bl->addWidget(m_appMenuBtn);
    rl->addWidget(brand);
    m_mobileRailBackBtn = new QPushButton(tr("Back to notes"), railCol);
    m_mobileRailBackBtn->setObjectName("hnMobileRailBackButton");
    connect(m_mobileRailBackBtn, &QPushButton::clicked, this, [this] {
        m_mobileLibraryVisible = false;
        allocateColumns();
        m_search->setFocus(Qt::TabFocusReason);
    });
    rl->addWidget(m_mobileRailBackBtn);
    m_newBtn = new QPushButton(tr("New note"), railCol);
    m_newBtn->setObjectName("hnNewNoteButton");
    m_newBtn->setCursor(Qt::PointingHandCursor);
    m_newBtn->setToolTip(tr("New note (Ctrl+N)"));
    auto *nb = new QWidget(railCol);
    auto *nbl = new QVBoxLayout(nb);
    nbl->setContentsMargins(16, 8, 16, 8);
    nbl->addWidget(m_newBtn);
    rl->addWidget(nb);
    m_rail = new QListView(railCol);
    m_rail->setModel(m_railModel);
    m_rail->setItemDelegate(new RailDelegate(m_rail));
    m_rail->setFrameShape(QFrame::NoFrame);
    m_rail->setStyleSheet("QListView { border: none; } QListView::item { border: none; padding: 0; }");
    m_rail->setMouseTracking(true);
    m_rail->viewport()->setProperty("hnRowHover", true);
    m_rail->setUniformItemSizes(false);
    m_rail->setAccessibleName(tr("Folders and tags"));
    rl->addWidget(m_rail, 1);
    auto *settingsRow = new QWidget(railCol);
    auto *settingsLayout = new QHBoxLayout(settingsRow);
    settingsLayout->setContentsMargins(12, 8, 12, 12);
    settingsLayout->addWidget(m_settingsBtn, 0, Qt::AlignLeft);
    rl->addWidget(settingsRow);
    root->addWidget(railCol);
    m_railLine = vline(); root->addWidget(m_railLine);

    // ---- list
    auto *listCol = m_listCol = new QWidget(this);
    listCol->setObjectName("hnListColumn");
    listCol->setFixedWidth(304);
    auto *ll = new QVBoxLayout(listCol);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(0);
    m_mobileListNav = new QWidget(listCol);
    m_mobileListNav->setObjectName("hnMobileListNavigation");
    auto *mobileListLayout = new QVBoxLayout(m_mobileListNav);
    mobileListLayout->setContentsMargins(12, 8, 12, 4);
    mobileListLayout->setSpacing(0);
    auto *mobileActions = new ui::ActionRow(m_mobileListNav);
    mobileListLayout->addWidget(mobileActions);
    m_mobileLibraryBtn = new ui::WrappingButton(tr("Library"), mobileActions);
    m_mobileLibraryBtn->setObjectName("hnMobileLibraryButton");
    m_mobileLibraryBtn->setAccessibleName(tr("Folders and tags"));
    m_mobileNewBtn = new ui::WrappingButton(tr("New note"), mobileActions);
    m_mobileNewBtn->setObjectName("hnMobileNewNoteButton");
    m_mobileSettingsBtn = new ui::WrappingButton(tr("Settings"), mobileActions);
    m_mobileSettingsBtn->setObjectName("hnMobileSettingsButton");
    connect(m_mobileLibraryBtn, &QPushButton::clicked, this, [this] {
        m_mobileLibraryVisible = true;
        allocateColumns();
        m_rail->setFocus(Qt::TabFocusReason);
    });
    connect(m_mobileNewBtn, &QPushButton::clicked, this, [this] { m_c->newNote(m_folder, true); });
    connect(m_mobileSettingsBtn, &QPushButton::clicked, this, [this] { m_c->showSettings(this); });
    mobileActions->addButton(m_mobileLibraryBtn);
    mobileActions->addButton(m_mobileNewBtn);
    mobileActions->addButton(m_mobileSettingsBtn);
    m_mobileBackBtn = new ui::WrappingButton(tr("Back to note"), mobileActions);
    m_mobileBackBtn->setObjectName("hnBackToNoteButton");
    m_mobileBackBtn->setCursor(Qt::PointingHandCursor);
    m_mobileBackBtn->setAccessibleName(tr("Back to note"));
    mobileActions->addButton(m_mobileBackBtn);
    ll->addWidget(m_mobileListNav);
    auto *searchRow = new QWidget(listCol);
    auto *sl = new QVBoxLayout(searchRow);
    sl->setContentsMargins(16, 16, 16, 0);
    m_search = new QLineEdit(searchRow);
    m_search->setPlaceholderText(tr("Search"));
    m_search->setTextMargins(8 + ui::chromePx(16) + 8, 0, 24, 0);   // room for the painted search icon and the clear button
    m_searchIcon = new QLabel(m_search);
    m_searchIcon->setObjectName("hnSearchIcon");
    m_searchIcon->setGeometry(8, 8, ui::chromePx(16), ui::chromePx(16));
    m_searchIcon->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_clearBtn = new ui::IconButton("close", tr("Clear search"), m_search, 24);
    reserveSearchClearButtonSpace(m_search, m_clearBtn);
    m_search->installEventFilter(this);
    m_clearBtn->hide();
    connect(m_clearBtn, &QAbstractButton::clicked, m_search, &QLineEdit::clear);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &t) { m_clearBtn->setVisible(!t.isEmpty()); });
    m_search->setFixedHeight(32);
    m_search->setAccessibleName(tr("Search notes"));
    sl->addWidget(m_search);
    ll->addWidget(searchRow);
    m_listTitle = new QLabel(tr("All notes"), listCol);
    m_listTitle->setObjectName("hnListTitle");
    m_listTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_listTitle->setContentsMargins(16, 8, 16, 0);
    ll->addWidget(m_listTitle);
    m_listSubtitle = new QLabel(tr("Recently changed"), listCol);
    m_listSubtitle->setObjectName("hnListSubtitle");
    m_listSubtitle->setContentsMargins(16, 0, 16, 8);
    ll->addWidget(m_listSubtitle);
    m_count = new ui::ElidedLabel(listCol);
    m_count->setObjectName("hnLoadedCount");
    m_count->setFixedHeight(22);
    auto *countRow = new QWidget(listCol);
    countRow->setObjectName("hnHeadLine");   // closes the 72 px column header with a hairline (see restyle)
    auto *cl = new QHBoxLayout(countRow);
    cl->setContentsMargins(16, 0, 16, 1);
    cl->addWidget(m_count);
    countRow->setFixedHeight(22);
    auto *stackHost = new QWidget(listCol);
    m_listStack = new QStackedLayout(stackHost);
    m_list = new QListView(stackHost);
    m_list->setModel(m_model);
    auto *delegate = new NoteDelegate(m_list);
    m_list->setItemDelegate(delegate);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setStyleSheet("QListView { border: none; } QListView::item { border: none; padding: 0; }");
    m_list->setMouseTracking(true);
    m_list->viewport()->setProperty("hnRowHover", true);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QModelIndex i = m_list->indexAt(pos);
        if (!i.isValid()) return;
        m_list->setCurrentIndex(i);
        m_c->showNoteContextMenu(i.data(NoteListModel::RelRole).toString(), m_list->viewport()->mapToGlobal(pos), this);
    });
    m_list->setUniformItemSizes(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setAccessibleName(tr("Notes"));
    m_listEmpty = new ui::EmptyState(stackHost);
    m_listStack->addWidget(m_list);
    m_listStack->addWidget(m_listEmpty);
    ll->addWidget(stackHost, 1);
    ll->addWidget(countRow);
    root->addWidget(listCol);
    root->addWidget(vline());

    // ---- editor region
    auto *edHost = m_editorCol = new QWidget(this);
    edHost->setObjectName("hnEditorColumn");
    edHost->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_mobileEditorNav = new QWidget(edHost);
    m_mobileEditorNav->setObjectName("hnMobileEditorNavigation");
    auto *mobileEditorLayout = new QHBoxLayout(m_mobileEditorNav);
    mobileEditorLayout->setContentsMargins(12, 8, 12, 4);
    m_mobileNotesBtn = new QPushButton(tr("Notes"), m_mobileEditorNav);
    m_mobileNotesBtn->setObjectName("hnShowNotesButton");
    m_mobileNotesBtn->setCursor(Qt::PointingHandCursor);
    m_mobileNotesBtn->setAccessibleName(tr("Notes"));
    mobileEditorLayout->addWidget(m_mobileNotesBtn, 0, Qt::AlignLeft);
    connect(m_mobileNotesBtn, &QPushButton::clicked, this, [this] { setMobileNotesVisible(true); });
    connect(m_mobileBackBtn, &QPushButton::clicked, this, [this] { setMobileNotesVisible(false); });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *old, QWidget *) {
        if (old && (old == m_pane || (m_pane && m_pane->isAncestorOf(old)))) m_documentFocus = old;
    });
    m_mobileListNav->hide();
    m_mobileEditorNav->hide();
    auto *editorColumnLayout = new QVBoxLayout(edHost);
    editorColumnLayout->setContentsMargins(0, 0, 0, 0);
    editorColumnLayout->setSpacing(0);
    editorColumnLayout->addWidget(m_mobileEditorNav);
    auto *editorStackHost = new QWidget(edHost);
    m_editorStack = new QStackedLayout(editorStackHost);
    m_editorEmpty = new ui::EmptyState(editorStackHost);
    m_elsewherePanel = new ui::EmptyState(editorStackHost);
    m_pane = new QWidget(editorStackHost);
    m_pane->setObjectName("hnEditorPane");
    auto *pl = new QVBoxLayout(m_pane);
    pl->setContentsMargins(0, 0, 0, 0);
    pl->setSpacing(0);
    m_header = new PaneHeader(m_pane);
    m_popBtn = new ui::IconButton("sticky", tr("Move to sticky window"), m_header, 32);
    m_moreBtn = new ui::IconButton("more", tr("Note actions"), m_header, 32);
    m_dockToggle = new DockToggle(m_header);
    m_dockToggle->hide();
    m_header->toggle = m_dockToggle;
    connect(m_dockToggle, &QAbstractButton::clicked, this, [this] { setDockVisible(!dockVisible()); });
    m_header->pop = m_popBtn;
    m_header->more = m_moreBtn;
    m_header->onTag = [this](const QString &tag) { setFilter({}, tag); };
    m_header->onColor = [this](const QPoint &g) { pickColor(g); };
    pl->addWidget(m_header);
    m_toolbarSlot = new QWidget(m_pane);
    m_toolbarSlot->setObjectName("hnToolbarSlot");
    m_toolbarLay = new QVBoxLayout(m_toolbarSlot);
    m_toolbarLay->setContentsMargins(0, 0, 0, 0);
    pl->addWidget(m_toolbarSlot);
    m_slot = new QWidget(m_pane);
    m_slot->setObjectName("hnEditorSlot");
    m_slotLay = new QVBoxLayout(m_slot);
    m_slotLay->setContentsMargins(0, 0, 0, 0);
    pl->addWidget(m_slot, 1);
    m_status = new StatusStrip(c, m_pane);
    m_status->setModeControlsEnabled(true);
    pl->addWidget(m_status);
    m_fade = new ui::FadeOverlay(m_pane);
    m_editorStack->addWidget(m_editorEmpty);
    m_editorStack->addWidget(m_pane);
    m_editorStack->addWidget(m_elsewherePanel);
    editorColumnLayout->addWidget(editorStackHost, 1);
    root->addWidget(edHost, 1);
    outer->addWidget(content, 1);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(kDebounceMs);
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(kDebounceMs);
    connect(&m_debounce, &QTimer::timeout, this, [this] { runSearch(0); });
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] {
        rebuildRail();
        runSearch(0, true);
    });   // a refresh starts a new canonical pagination prefix
    connect(m_search, &QLineEdit::textChanged, this, [this] { m_debounce.start(); });   // coalesces typing; superseded queries never run
    connect(m_model, &NoteListModel::fetchRequested, this, [this](int off) { runSearch(off); });
    connect(delegate, &NoteDelegate::openInWindow, this, [this](const QString &r) { m_c->openSticky(r, true); m_list->viewport()->update(); });
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &cur) {
        if (m_syncing || !cur.isValid()) return;
        m_c->openInOrganizer(cur.data(NoteListModel::RelRole).toString());
    });
    connect(m_list, &QListView::doubleClicked, this, [this](const QModelIndex &i) { m_c->openSticky(i.data(NoteListModel::RelRole).toString(), true); });
    connect(m_rail->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &cur) {
        if (m_syncing || !cur.isValid()) return;
        const RailItem &it = m_railModel->item(cur.row());
        m_folder = it.kind == RailItem::Folder ? it.key : QString();
        m_tag = it.kind == RailItem::Tag ? it.key : QString();
        runSearch(0);
    });
    connect(m_newBtn, &QPushButton::clicked, this, [this] { m_c->newNote(m_folder, true); });
    connect(m_listEmpty, &ui::EmptyState::primaryClicked, this, [this] {
        if (m_emptyRetriesSearch) {
            for (auto *button : m_listEmpty->findChildren<QPushButton *>())
                if (button->text() == tr("Retry")) button->setEnabled(false);
            runSearchNow();
        } else if (m_emptyClearsFilters) {
            m_search->clear();
            m_debounce.stop();
            setFilter({}, {});
            m_search->setFocus();
        } else m_c->newNote(m_folder, true);
    });
    connect(m_editorEmpty, &ui::EmptyState::primaryClicked, this, [this] { m_c->newNote(m_folder, true); });
    connect(m_elsewherePanel, &ui::EmptyState::primaryClicked, this, [this] { m_c->openSticky(m_elsewhere, true); });
    connect(m_elsewherePanel, &ui::EmptyState::secondaryClicked, this, [this] { m_c->popIn(m_elsewhere); });
    connect(m_popBtn, &QAbstractButton::clicked, this, [this] { if (m_session) m_c->popOut(m_session->rel()); });
    connect(m_moreBtn, &QAbstractButton::clicked, this, &OrganizerWindow::showMoreMenu);
    connect(m_settingsBtn, &QAbstractButton::clicked, this, [this] { m_c->showSettings(this); });
    connect(m_appMenuBtn, &QAbstractButton::clicked, this, [this] {
        QMenu m(this);
        const QKeySequence searchAllKey = m_c->effectiveBindings().value(QStringLiteral("search-all-notes"));
        const QString searchAllLabel = tr("Search all notes") + (searchAllKey.isEmpty() ? QString() : QStringLiteral("\t") + searchAllKey.toString(QKeySequence::NativeText));
        connect(m.addAction(searchAllLabel), &QAction::triggered, this, [this] { focusSearch(); });
        m.addSeparator();
        connect(m.addAction(tr("Settings…")), &QAction::triggered, this, [this] { m_c->showSettings(this); });
        connect(m.addAction(tr("Plugins…")), &QAction::triggered, this, [this] { m_c->showSettings(this, SettingsDialog::kPluginsTab); });
        if (m_c->plugins().hasPanels()) {
            auto *pa = m.addAction(tr("Panels"));
            pa->setCheckable(true);
            pa->setChecked(dockVisible());
            connect(pa, &QAction::triggered, this, [this](bool on) { setDockVisible(on); });
        }
        m_c->populateToolsMenu(&m, m_session.data());
        m.addSeparator();
        connect(m.addAction(tr("Quit Hyprnotes")), &QAction::triggered, this, [this] { m_c->requestQuit(); });
        m.exec(m_appMenuBtn->mapToGlobal(QPoint(0, m_appMenuBtn->height())));
    });
    connect(c, &AppController::notesChanged, this, [this] { refresh(); });
    connect(c, &AppController::noteOpened, this, [this] { m_list->viewport()->update(); });
    connect(c, &AppController::noteClosed, this, [this] { m_list->viewport()->update(); });
    connect(c, &AppController::noteColorChanged, this, [this] { m_list->viewport()->update(); m_header->color = m_session ? m_c->noteColorValue(m_session->rel()) : ui::noteColor(0); m_header->update(); });
    connect(c, &AppController::noteRenamed, this, [this] { refresh(); updateHeader(); });
    connect(c, &AppController::themeChanged, this, [this] {
        restyle();
        for (auto *w : findChildren<QWidget *>()) w->update();
        updateStacks();
        updateHeader();
    });
    if (auto *idx = c->index()) {
        connect(idx, &LibraryIndex::searchFinished, this, [this](const SearchPage &p) { onPage(p); });
        connect(idx, &LibraryIndex::synced, this, [this] { refresh(); });
        connect(idx, &LibraryIndex::pathUpdated, this, [this] { refresh(); });
    }
    restyle();
    auto *help = new QShortcut(QKeySequence(Qt::Key_F1), this);
    connect(help, &QShortcut::activated, this, [this] { m_c->showShortcuts(this); });
    setAcceptDrops(true);
    m_list->installEventFilter(this);   // "?" opens Keys settings wherever it is not a typed character
    m_rail->installEventFilter(this);
    m_c->bindShortcuts(this, [this] { return m_session.data(); });
    auto *rn = new QAction(this);
    rn->setShortcut(QKeySequence(Qt::Key_F2));
    addAction(rn);
    connect(rn, &QAction::triggered, this, &OrganizerWindow::rename);
    auto *panelKey = new QShortcut(QKeySequence("Ctrl+Shift+L"), this);
    connect(panelKey, &QShortcut::activated, this, [this] { if (m_c->plugins().hasPanels()) setDockVisible(!dockVisible()); });
    connect(&c->plugins(), &PluginService::panelsChanged, this, [this] { syncDock(); });
    rebuildRail();
    updateStacks();
    updateHeader();
    runSearch(0);
    syncDock();
    allocateColumns();
}

void OrganizerWindow::allocateColumns(int dockWidth) {
    if (!m_editorCol) return;
    const int responsiveWidth = width() - 2;
    const int mobileAt = qMax(680, ui::chromePx(560));
    int dockReservedWidth = 0;
    if (dockVisible()) {
        const int preferred = dockWidth >= 0 ? dockWidth : m_c->dockPrefs().width;
        const int maximum = qMax(int(PanelDock::kMinW), width() - 32 - 160 - 280 - 3);
        dockReservedWidth = qBound(int(PanelDock::kMinW), preferred, maximum) + 1;
    }
    const bool mobileWidth = responsiveWidth - dockReservedWidth < mobileAt;
    if (dockVisible() && mobileWidth) {
        m_dock->setFixedWidth(qMax(0, responsiveWidth));
        if (m_dockLine) m_dockLine->hide();
    } else if (dockVisible()) {
        // Preference is persistent; this allocation is only a temporary space constraint.
        const int preferred = dockWidth >= 0 ? dockWidth : m_c->dockPrefs().width;
        const int maximum = qMax(int(PanelDock::kMinW), width() - 32 - 160 - 280 - 3);
        m_dock->setFixedWidth(qBound(int(PanelDock::kMinW), preferred, maximum));
    }
    const int available = responsiveWidth - (dockVisible() && !mobileWidth ? m_dock->width() + 1 : 0);
    const int threePaneAt = qMax(1024, ui::chromePx(560));
    const bool wasMobile = m_mobileLayout;
    const bool enteringMobile = !wasMobile && mobileWidth;
    const bool leavingMobile = wasMobile && !mobileWidth;
    QWidget *focusedBeforeLayout = QApplication::focusWidget();
    const bool focusWasInList = focusedBeforeLayout && (focusedBeforeLayout == m_listCol || m_listCol->isAncestorOf(focusedBeforeLayout) ||
                                                         focusedBeforeLayout == m_railCol || m_railCol->isAncestorOf(focusedBeforeLayout));
    if (enteringMobile && focusedBeforeLayout && m_pane && (focusedBeforeLayout == m_pane || m_pane->isAncestorOf(focusedBeforeLayout)))
        m_documentFocus = focusedBeforeLayout;
    m_mobileLayout = mobileWidth;
    if (leavingMobile) m_mobileLibraryVisible = false;
    m_compactRail = available < threePaneAt;
    if (enteringMobile) {
        if (!m_session && m_elsewhere.isEmpty()) m_mobileNotesVisible = true;
        else m_mobileNotesVisible = focusWasInList;
    }
    m_mobileListNav->setVisible(m_mobileLayout && m_mobileNotesVisible && !m_mobileLibraryVisible);
    m_mobileEditorNav->setVisible(m_mobileLayout);
    m_railToggle->setVisible(m_compactRail && !m_mobileLayout);
    m_railToggle->setChecked(m_compactRail && !m_mobileLayout && m_railOpen);
    m_railCol->setVisible(!m_compactRail || (!m_mobileLayout && m_railOpen));
    m_railLine->setVisible(!m_compactRail);
    m_listCol->setVisible(m_mobileLayout ? m_mobileNotesVisible : (!m_compactRail || !m_railOpen));
    m_editorCol->setVisible(!m_mobileLayout || !m_mobileNotesVisible);
    if (m_mobileLayout) {
        const bool panelPage = dockVisible();
        m_railCol->setVisible(!panelPage && m_mobileLibraryVisible);
        m_railLine->hide();
        m_railCol->setFixedWidth(qMax(0, available));
        m_mobileRailBackBtn->setVisible(m_mobileLibraryVisible);
        m_listCol->setVisible(!panelPage && m_mobileNotesVisible && !m_mobileLibraryVisible);
        m_listCol->setFixedWidth(qMax(0, available));
        m_railToggle->hide();
        m_editorCol->setVisible(!panelPage && !m_mobileNotesVisible && !m_mobileLibraryVisible);
        if (panelPage && m_dockLine) m_dockLine->hide();
    } else if (m_compactRail) {
        m_mobileRailBackBtn->hide();
        const int list = qBound(192, available - 32 - qMax(280, ui::chromePx(280)), 304);
        m_railCol->setFixedWidth(160);
        m_listCol->setFixedWidth(list);
    } else {
        m_mobileRailBackBtn->hide();
        const int rail = qBound(160, available - qMax(360, ui::chromePx(360)) - 254, qMax(160, ui::chromePx(184)));
        m_railCol->setFixedWidth(rail);
        m_listCol->setFixedWidth(qBound(254, available - rail - qMax(360, ui::chromePx(360)), 320));
    }
    if (auto *brandName = findChild<QLabel *>("hnBrandName")) {
        const int required = brandName->fontMetrics().horizontalAdvance(brandName->text());
        const int availableName = m_railCol->width() - 24 - 20 - 8 - m_appMenuBtn->width();
        brandName->setVisible(availableName >= required);
    }
    m_mobileNotesBtn->setEnabled(m_session || !m_model->rowCount());
    m_mobileBackBtn->setEnabled(m_session != nullptr);
    m_mobileBackBtn->setVisible(m_session != nullptr);
    m_root->invalidate();
    m_root->activate();
    updateWritingMeasure();
    if (enteringMobile && focusedBeforeLayout && !focusedBeforeLayout->isVisible()) {
        if (m_mobileNotesVisible) m_search->setFocus(Qt::TabFocusReason);
        else if (m_session && m_documentFocus) m_documentFocus->setFocus(Qt::TabFocusReason);
    }
}

void OrganizerWindow::setMobileNotesVisible(bool visible, bool focus) {
    if (!m_mobileLayout || visible == m_mobileNotesVisible) return;
    if (visible) {
        QWidget *focused = QApplication::focusWidget();
        if (focused && (focused == m_pane || m_pane->isAncestorOf(focused))) m_documentFocus = focused;
    }
    m_mobileNotesVisible = visible;
    allocateColumns();
    if (!focus) return;
    if (visible) {
        if (m_search->isVisible()) m_search->setFocus(Qt::TabFocusReason);
        else m_list->setFocus(Qt::TabFocusReason);
    } else if (m_documentFocus && m_documentFocus->isVisible()) {
        m_documentFocus->setFocus(Qt::TabFocusReason);
    } else if (m_session) {
        m_session->editor()->setFocus(Qt::TabFocusReason);
    }
}

void OrganizerWindow::updateWritingMeasure() {
    if (!m_slotLay || !m_toolbarLay || !m_editorCol) return;
    const int excess = qMax(0, m_editorCol->width() - ui::chromePx(920));
    const int inset = m_editorCol->width() >= ui::chromePx(700) ? qMax(ui::chromePx(24), excess / 2) : 0;
    m_slotLay->setContentsMargins(inset, 0, inset, 0);
    m_toolbarLay->setContentsMargins(inset, 0, inset, 0);
}

void OrganizerWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    allocateColumns();
}

bool OrganizerWindow::dockVisible() const { return m_dock && m_dock->isVisibleTo(this); }

void OrganizerWindow::syncDock() {
    const bool has = m_c->plugins().hasPanels();
    if (!has) {
        if (m_dock) {
            delete m_dock; m_dock = nullptr;
            delete m_dockLine; m_dockLine = nullptr;
        }
        m_dockToggle->hide();
        m_header->relayout();
        allocateColumns();
        return;
    }
    m_dockToggle->show();
    if (!m_dock) {
        const DockPrefs pr = m_c->dockPrefs();
        m_dock = new PanelDock(m_c, this);
        m_dockLine = new QWidget(this);
        m_dockLine->setFixedWidth(1);
        m_dockLine->setObjectName("hnVLine");
        m_dockLine->setStyleSheet(QString("background: %1;").arg(ui::theme().border.name()));
        m_root->addWidget(m_dockLine);
        m_root->addWidget(m_dock);
        m_dock->setFixedWidth(pr.width);
        m_dock->hide();
        m_dockLine->hide();
        m_dock->setSession(m_session.data());
        connect(m_dock, &PanelDock::closeRequested, this, [this] { setDockVisible(false); });
        connect(m_dock, &PanelDock::widthChosen, this, [this](int w) {
            DockPrefs p = m_c->dockPrefs();
            p.width = w;
            m_c->setDockPrefs(p);
            allocateColumns();
        });
        connect(m_dock, &PanelDock::widthPreviewed, this, &OrganizerWindow::allocateColumns);
        if (pr.visible) setDockVisible(true);
    }
    m_dockToggle->setChecked(dockVisible());
    m_header->relayout();
    allocateColumns();
}

void OrganizerWindow::setDockVisible(bool on) {
    if (!m_dock || on == dockVisible()) { if (m_dockToggle) m_dockToggle->setChecked(dockVisible()); return; }
    if (on) {
        m_dockLine->show();
        m_dock->show();
        m_dock->setSession(m_session.data());
        m_dock->refresh();
    } else {
        m_dock->hide();
        m_dockLine->hide();
    }
    m_dockToggle->setChecked(on);
    DockPrefs p = m_c->dockPrefs();
    p.visible = on;
    m_c->setDockPrefs(p);
    allocateColumns();
}

void OrganizerWindow::dragEnterEvent(QDragEnterEvent *e) {
    if (!AppController::themeFileFromMime(e->mimeData()).isEmpty() || !AppController::pluginPathFromMime(e->mimeData()).isEmpty()) e->acceptProposedAction();
}

// A dropped theme file imports and applies; shown in the status strip. (The text editor itself keeps its own drop handling.)
void OrganizerWindow::dropEvent(QDropEvent *e) {
    if (const QString pp = AppController::pluginPathFromMime(e->mimeData()); !pp.isEmpty()) {
        e->acceptProposedAction();
        QTimer::singleShot(0, this, [this, pp] {   // install, then the consent dialog (modal) - never inside the drop handler
            QString msg;
            m_c->plugins().install(pp, this, &msg);
            m_status->flash(msg);
        });
        return;
    }
    const QString p = AppController::themeFileFromMime(e->mimeData());
    if (p.isEmpty()) return;
    e->acceptProposedAction();
    QString msg;
    m_c->importThemeFile(p, &msg);
    m_status->flash(msg.section('\n', 0, 0) + (msg.contains('\n') ? " (+warnings)" : QString()));
}

OrganizerWindow::~OrganizerWindow() { detachSession(); }

bool OrganizerWindow::eventFilter(QObject *o, QEvent *e) {
    if (o == m_search && e->type() == QEvent::Resize) {
        reserveSearchClearButtonSpace(m_search, m_clearBtn);
        m_clearBtn->move(qMax(0, m_search->width() - m_clearBtn->width() - 4), (m_search->height() - m_clearBtn->height()) / 2);
        const int iconPx = ui::chromePx(16);
        m_searchIcon->setGeometry(8, (m_search->height() - iconPx) / 2, iconPx, iconPx);
    }
    if (o == m_rail && m_compactRail && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        m_railOpen = false; allocateColumns(); m_railToggle->setFocus(); return true;
    }
    if ((o == m_list || o == m_rail) && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Question) {
        m_c->showShortcuts(this);
        return true;
    }
    return QWidget::eventFilter(o, e);
}

void OrganizerWindow::pickColor(const QPoint &global) {
    if (!m_session) return;
    const QString rel = m_session->rel();
    auto *pop = new ui::SwatchPopover(m_c->noteColor(rel), m_c->noteState().customColor(rel), m_c->customNoteColors(), this);
    connect(pop, &ui::SwatchPopover::picked, this, [this, rel](int i) { m_c->setNoteColor(rel, i); });
    connect(pop, &ui::SwatchPopover::customPicked, this, [this, rel](const QColor &color) { m_c->setNoteCustomColor(rel, color); });
    pop->popup(global);
}

void OrganizerWindow::restyle() {
    const auto &t = ui::theme();
    const auto surfaces = hn::theme::surfaces(t);
    m_railCol->setStyleSheet(QString("QWidget#hnRailColumn { background: %1; }").arg(surfaces.navigation.name()));
    m_listCol->setStyleSheet(QString("QWidget#hnListColumn { background: %1; }").arg(surfaces.list.name()));
    m_rail->setStyleSheet(QString("QListView { background: %1; border: none; } QListView::item { border: none; padding: 0; }")
                             .arg(surfaces.navigation.name()));
    m_list->setStyleSheet(QString("QListView { background: %1; border: none; } QListView::item { border: none; padding: 0; }")
                             .arg(surfaces.list.name()));
    m_recoveryNoticeCard->setStyleSheet(QString("QWidget#hnRecoveryNoticeCard { background: %1; border-bottom: 1px solid %2; }")
                                           .arg(surfaces.panel.name(), surfaces.quietBoundary.name()));
    m_recoveryNotice->setFont(ui::chromeFont(12));
    m_recoveryNotice->setStyleSheet(QString("color: %1; background: transparent;").arg(t.text.name()));
    m_dismissRecoveryNotice->setFont(ui::chromeFont(11, QFont::DemiBold));
    m_dismissRecoveryNotice->setStyleSheet(QString(
        "QPushButton { color: %1; background: transparent; border: 1px solid %2; padding: 6px 10px; }"
        "QPushButton:focus { border: 2px solid %3; }")
        .arg(t.text.name(), t.border.name(), t.accent.name()));
    m_editorCol->setStyleSheet(QString("QWidget#hnEditorColumn, QWidget#hnEditorPane, QWidget#hnEditorSlot, QWidget#hnToolbarSlot { background: %1; }").arg(surfaces.editor.name()));
    m_newBtn->setStyleSheet(QString(
        "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: %6px; padding: 0 12px; text-align: left; }"
        "QPushButton:hover { background: %4; } QPushButton:pressed { background: %5; }"
        "QPushButton:focus { border: 2px solid %7; padding: 0 11px; }")
        .arg(surfaces.control.name(), t.text.name(), surfaces.quietBoundary.name(), surfaces.hover.name(),
             surfaces.pressed.name()).arg(t.radius).arg(t.accent.name()));
    const int newIconPx = ui::chromePx(16);
    m_newBtn->setIcon(ui::icon("plus", t.text, newIconPx));
    m_newBtn->setIconSize(QSize(newIconPx, newIconPx));
    m_newBtn->setText(tr("New note"));
    m_newBtn->setAccessibleName(tr("New note"));
    const int searchIconPx = ui::chromePx(16);
    m_search->setTextMargins(8 + searchIconPx + 8, 0, 24, 0);
    m_searchIcon->setGeometry(8, (m_search->height() - searchIconPx) / 2, searchIconPx, searchIconPx);
    m_searchIcon->setPixmap(ui::icon("search", t.muted, searchIconPx).pixmap(QSize(searchIconPx, searchIconPx), devicePixelRatioF()));
    for (auto *w : findChildren<QWidget *>("hnBrand")) w->setStyleSheet(QString("QWidget#hnBrand { border-bottom: 1px solid %1; }").arg(surfaces.quietBoundary.name()));
    for (auto *w : findChildren<QWidget *>("hnHeadLine")) w->setStyleSheet(QString("QWidget#hnHeadLine { border-top: 1px solid %1; }").arg(surfaces.quietBoundary.name()));
    for (auto *l : findChildren<QWidget *>("hnVLine")) l->setStyleSheet(QString("background: %1;").arg(surfaces.quietBoundary.name()));
    if (auto *n = findChild<QLabel *>("hnBrandName")) { n->setFont(ui::chromeFont(12, QFont::DemiBold)); n->setStyleSheet("background: transparent;"); n->setAccessibleName(tr("Hyprnotes")); n->setToolTip(tr("Hyprnotes")); }
    if (m_listTitle) { m_listTitle->setFont(ui::chromeFont(16, QFont::DemiBold)); m_listTitle->setStyleSheet(QString("color: %1; background: transparent;").arg(t.text.name())); }
    if (m_listSubtitle) {
        m_listSubtitle->setFont(ui::chromeLabelFont(10));
        m_listSubtitle->setStyleSheet(QString("color: %1; background: transparent;").arg(t.muted.name()));
    }
    m_search->setFont(ui::chromeFont(13));
    m_search->setFixedHeight(qMax(32, m_search->fontMetrics().height() + 12));
    reserveSearchClearButtonSpace(m_search, m_clearBtn);
    m_count->setTextFont(ui::chromeLabelFont(10));
    const int countHeight = qMax(24, QFontMetrics(ui::chromeLabelFont(10)).height() + 8);
    m_count->setFixedHeight(countHeight);
    if (m_count->parentWidget()) m_count->parentWidget()->setFixedHeight(countHeight);
    m_newBtn->setFixedHeight(qMax(40, QFontMetrics(ui::chromeFont(14, QFont::Bold)).height() + 16));
    m_header->relayout();
    for (auto *brand : findChildren<QWidget *>("hnBrand")) brand->setFixedHeight(m_header->height());
    m_list->doItemsLayout(); m_rail->doItemsLayout();
    allocateColumns();
}

void OrganizerWindow::present(bool focus) {
    if (!isVisible()) { setAttribute(Qt::WA_ShowWithoutActivating, !focus); show(); }
    if (focus) { raise(); activateWindow(); m_c->focusOrganizerWindow(); }
}

void OrganizerWindow::hideEvent(QHideEvent *e) {
    m_c->forgetOrganizerWindow(m_token);
    QWidget::hideEvent(e);
}

void OrganizerWindow::setRecoveryNotice(const QString &message) {
    m_recoveryNotice->setText(message);
    m_recoveryNotice->setToolTip(message);
    m_recoveryNotice->setAccessibleName(message);
    m_recoveryNoticeCard->setVisible(!message.isEmpty());
}

void OrganizerWindow::focusSearch() {
    if (m_mobileLayout) {
        m_mobileLibraryVisible = false;
        m_mobileNotesVisible = true;
        allocateColumns();
    }
    if (m_compactRail && m_railOpen) {
        m_railOpen = false;
        allocateColumns();
    }
    m_search->setFocus();
    m_search->selectAll();
}

void OrganizerWindow::refresh() {
    m_rebasePending = true;
    m_rebaseRequestId = 0;
    m_refreshTimer.start();
}

void OrganizerWindow::setFilter(const QString &folder, const QString &tag) {
    m_folder = folder;
    m_tag = tag;
    syncSelection();
    runSearch(0);
}

void OrganizerWindow::closeEvent(QCloseEvent *e) {
    if (m_c->organizerCloseRequested()) e->accept(); else e->ignore();
}

void OrganizerWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), ui::theme().bg);
    if (!m_titled) { m_titled = true; QTimer::singleShot(0, this, [this] { setWindowTitle(tr("Hyprnotes")); }); }
}

// ---------------------------------------------------------------- search / list
void OrganizerWindow::runSearch(int offset, bool keepExtent) {
    auto *idx = m_c->index();
    const int requestedOffset = offset;
    const bool rebase = m_rebasePending && offset > 0;
    if (rebase) {
        offset = 0;
        keepExtent = true;
    }
    IndexQuery q;
    q.text = m_search->text().trimmed();
    q.folder = m_folder;
    q.tag = m_tag;
    const int extent = rebase ? qMax(m_model->rowCount(), requestedOffset + int(NoteListModel::kPage)) : m_model->rowCount();
    q.limit = keepExtent && offset == 0
        ? qBound(int(NoteListModel::kPage), extent, int(NoteListModel::kMaxRows))
        : int(NoteListModel::kPage);
    q.offset = offset;
    ++m_searches;
    m_lastOffset = offset;
    m_lastId = idx->search(q);
    if (m_rebasePending && offset == 0) m_rebaseRequestId = m_lastId;
}

// The index only stores snippets for text queries; list rows get a first-lines preview read lazily
// (first 700 bytes, at most 100 files per page, cached by path+mtime, never more than 500 entries).
static QString previewFor(const QString &abs) {
    QFile f(abs);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QString text = QString::fromUtf8(f.read(700));
    static const QRegularExpression lead(QStringLiteral("^(\\s*(#+\\s|>|[-*+]\\s(\\[[ xX]\\]\\s)?|\\d+\\.\\s))+"));
    static const QRegularExpression marks(QStringLiteral("[*_`]+"));
    QStringList parts;
    bool first = true;
    for (QString line : text.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty()) continue;
        const bool heading = line.startsWith('#') && line.size() > 1 && (line[1] == ' ' || line[1] == '#');
        if (first && heading) { first = false; continue; }
        first = false;
        const QStringList tok = line.split(' ', Qt::SkipEmptyParts);
        bool tagsOnly = true;
        for (const auto &t : tok) tagsOnly = tagsOnly && t.startsWith('#') && t.size() > 1;
        if (tagsOnly) continue;
        line.remove(lead);
        line.remove(marks);
        parts << line;
        if (parts.join(' ').size() > 140) break;
    }
    return parts.join(' ').simplified().left(140);
}

void OrganizerWindow::onPage(const SearchPage &page0) {
    SearchPage page = page0;
    for (auto &r : page.rows) {
        if (!r.snippet.isEmpty()) { r.snippet.remove('[').remove(']'); continue; }
        const QString key = r.relPath;
        if (auto *hit = m_previews.object(key); hit && hit->first == r.mtimeMs) { r.snippet = hit->second; continue; }
        r.snippet = previewFor(m_c->repo().absolutePath(r.relPath));
        m_previews.insert(key, new QPair<qint64, QString>(r.mtimeMs, r.snippet));
    }
    if (page.id != m_lastId) return;   // superseded
    if (m_rebasePending && page.id != m_rebaseRequestId) return;
    const bool append = m_lastOffset > 0;
    if (m_rebasePending && page.id == m_rebaseRequestId && !append && page.error.isEmpty()) {
        m_rebasePending = false;
        m_rebaseRequestId = 0;
    }
    m_searchError = page.error;
    m_emptyRetriesSearch = false;
    m_emptyClearsFilters = false;
    for (auto *button : m_listEmpty->findChildren<QPushButton *>())
        if (button->text() == tr("Retry")) button->setEnabled(true);
    QList<IndexRow> rows = page.rows;
    if (!append && page.error.isEmpty()) rows = LibraryIndex::mergeDirty(rows, m_c->dirtyDocs(), m_search->text().trimmed());
    if (append) m_model->appendRows(rows, page.hasMore); else m_model->setRows(rows, page.hasMore);
    m_model->fetchFinished();
    const int n = m_model->rowCount();
    m_count->setTextFont(ui::chromeLabelFont(10));
    m_count->setColor(ui::theme().muted);
    m_count->setText((m_model->hasMore() || m_model->truncated())
                         ? tr("%1 loaded · more available").arg(n) : tr("%1 loaded").arg(n));
    m_total = n;
    QString heading = tr("All notes");
    if (!m_folder.isEmpty()) heading = m_folder.section('/', -1);
    else if (!m_tag.isEmpty()) heading = QStringLiteral("#%1").arg(m_tag);
    else if (!m_search->text().trimmed().isEmpty()) heading = tr("Search results");
    m_listTitle->setText(heading);
    m_listTitle->setToolTip(heading);
    m_listTitle->setAccessibleName(heading);
    if (!page.error.isEmpty()) {   // never show an unavailable index as "0 NOTES"
        const bool unavailable = page.error.startsWith(QLatin1String("SQLite")) || page.error.startsWith(QLatin1String("index unavailable"));
        m_count->setText(unavailable ? tr("Search unavailable") : tr("Search failed"));
        m_count->setToolTip(page.error);
    } else {
        m_count->setToolTip(QString());
    }
    syncSelection();
    updateStacks();
}

void OrganizerWindow::rebuildRail() {
    auto *idx = m_c->index();
    QList<RailItem> items;
    items.append({RailItem::Header, tr("Library"), {}, -1, 0});
    items.append({RailItem::All, tr("All notes"), {}, idx->count(), 0});
    const QStringList folders = idx->folders();
    if (!folders.isEmpty()) {
        items.append({RailItem::Header, tr("Folders"), {}, -1, 0});
        for (const auto &f : folders) items.append({RailItem::Folder, f.section('/', -1), f, -1, int(f.count('/'))});
    }
    const auto tags = idx->tags();
    if (!tags.isEmpty()) {
        items.append({RailItem::Header, tr("Tags"), {}, -1, 0});
        for (const auto &t : tags) items.append({RailItem::Tag, "#" + t.first, t.first, t.second, 0});
    }
    m_syncing = true;
    m_railModel->setItems(items);
    m_syncing = false;
    syncSelection();
}

void OrganizerWindow::syncSelection() {
    m_syncing = true;
    int r = !m_folder.isEmpty() ? m_railModel->rowOf(RailItem::Folder, m_folder) : !m_tag.isEmpty() ? m_railModel->rowOf(RailItem::Tag, m_tag) : m_railModel->rowOf(RailItem::All, {});
    if (r >= 0) m_rail->setCurrentIndex(m_railModel->index(r));
    const int row = m_session ? m_model->rowOf(m_session->rel()) : (m_elsewhere.isEmpty() ? -1 : m_model->rowOf(m_elsewhere));
    if (row >= 0) m_list->setCurrentIndex(m_model->index(row)); else m_list->selectionModel()->clearCurrentIndex();
    m_syncing = false;
}

void OrganizerWindow::updateStacks() {
    const bool searching = !m_search->text().trimmed().isEmpty() || !m_folder.isEmpty() || !m_tag.isEmpty();
    if (m_model->rowCount() == 0 && m_lastId) {
        if (!m_searchError.isEmpty()) {
            m_emptyRetriesSearch = true;
            m_emptyClearsFilters = false;
            const bool unavailable = m_searchError.startsWith(QLatin1String("SQLite")) || m_searchError.startsWith(QLatin1String("index unavailable"));
            m_listEmpty->setContent(ui::Art::Search,
                                    unavailable ? tr("Search unavailable") : tr("Search failed"),
                                    unavailable ? tr("The search index is unavailable. Try again.") : tr("The search could not be completed. Try again."),
                                    tr("Retry"));
        } else if (searching) {
            m_emptyRetriesSearch = false;
            m_emptyClearsFilters = true;
            m_listEmpty->setContent(ui::Art::Search, tr("No matches"), tr("Try a different search or clear your filters."), tr("Clear filters"));
        }
        else m_listEmpty->setContent(ui::Art::Stack, tr("Nothing here yet"), tr("Notes are plain Markdown files in your folder. Start with one."), tr("New note"));
        m_listStack->setCurrentWidget(m_listEmpty);
    } else {
        m_emptyRetriesSearch = false;
        m_emptyClearsFilters = false;
        m_listStack->setCurrentWidget(m_list);
    }

    if (m_session) m_editorStack->setCurrentWidget(m_pane);
    else if (!m_elsewhere.isEmpty() && m_c->stickyOf(m_elsewhere)) {
        m_elsewherePanel->setContent(ui::Art::Stickies, tr("Open in a sticky window"), tr("“%1” is being edited in its own window, so there is only ever one editor for it.")
                                         .arg(QFileInfo(m_elsewhere).completeBaseName()), tr("Show sticky window"), tr("Move to Organizer"));
        m_editorStack->setCurrentWidget(m_elsewherePanel);
    } else {
        if (m_total == 0 && !searching) m_editorEmpty->setContent(ui::Art::Note, tr("Write something worth keeping"), tr("One note, one Markdown file. Format with the toolbar or type Markdown."));
        else m_editorEmpty->setContent(ui::Art::Shapes, tr("Pick a note"), tr("Choose one from the list, or press Ctrl+N to start a new one."));
        m_editorStack->setCurrentWidget(m_editorEmpty);
    }
}

// ---------------------------------------------------------------- editor region
QPixmap OrganizerWindow::transitionSnapshot() { return m_fade->snapshot(); }

void OrganizerWindow::attachSession(NoteSession *s, const QPixmap &previous) {
    if (m_session == s) return;
    detachSession();
    m_session = s;
    m_elsewhere.clear();
    if (m_mobileLayout) { m_mobileNotesVisible = false; m_mobileLibraryVisible = false; }
    m_slotLay->addWidget(s->editor());
    m_toolbarLay->addWidget(s->toolbar());
    s->editor()->show();
    s->toolbar()->show();
    m_status->setSession(s);
    if (m_dock) m_dock->setSession(s);
    m_titleConn = connect(s, &NoteSession::titleChanged, this, [this] { updateHeader(); refresh(); });
    updateHeader();
    updateStacks();
    allocateColumns();
    syncSelection();
    m_fade->play(previous);
}

void OrganizerWindow::detachSession() {
    if (!m_session) return;
    for (QWidget *w : {static_cast<QWidget *>(m_session->editor()), static_cast<QWidget *>(m_session->toolbar())}) {
        if (w->parentWidget() == m_slot || w->parentWidget() == m_toolbarSlot) { w->hide(); w->setParent(nullptr); }
    }
    disconnect(m_titleConn);
    m_session = nullptr;
    m_status->setSession(nullptr);
    if (m_dock) m_dock->setSession(nullptr);
    updateStacks();
}

void OrganizerWindow::noteReleased(const QString &rel) {
    if (m_elsewhere != rel) return;
    m_elsewhere.clear();
    updateStacks();
    syncSelection();
}

void OrganizerWindow::showElsewhere(const QString &rel) {
    detachSession();
    m_elsewhere = rel;
    if (m_mobileLayout) { m_mobileNotesVisible = false; m_mobileLibraryVisible = false; }
    updateStacks();
    allocateColumns();
    syncSelection();
}

void OrganizerWindow::updateHeader() {
    if (!m_session) return;
    const QString t = m_session->title().isEmpty() ? tr("Untitled") : m_session->title();
    m_header->title->setText(t);
    m_header->title->setTextFont(ui::chromeFont(16, QFont::DemiBold));
    m_header->folder = m_session->folder();
    m_header->tags = m_session->tags();
    m_header->fallback = QFileInfo(m_session->rel()).fileName();
    m_header->color = m_c->noteColorValue(m_session->rel());
    m_header->update();
}

void OrganizerWindow::rename() {
    if (!m_session) return;
    m_c->promptRename(m_session->rel(), this);
}

void OrganizerWindow::editTags() {
    if (!m_session) return;
    m_c->promptEditTags(m_session->rel(), this);
}

void OrganizerWindow::showMoreMenu() {
    if (!m_session) return;
    QMenu m(this);
    connect(m.addAction(ui::icon("more"), tr("Rename…  F2")), &QAction::triggered, this, &OrganizerWindow::rename);
    connect(m.addAction(ui::icon("tag"), tr("Edit tags…")), &QAction::triggered, this, &OrganizerWindow::editTags);
    m_c->populateNoteMenu(&m, m_session->rel(), true);
    m.exec(m_moreBtn->mapToGlobal(QPoint(0, m_moreBtn->height())));
}

} // namespace hn::app
