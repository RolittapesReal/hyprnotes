#include "hn/editor/note_editor.h"
#include "find_scroll.h"
#include "visual_edit.h"

#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QTimer>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QVBoxLayout>

namespace hn::editor {

void NoteEditor::initFindBar()
{
    if (m_findBar) return;
    m_findBar = new QWidget(this);
    m_findBar->setObjectName(QStringLiteral("findBar"));
    m_findBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *barLayout = new QVBoxLayout(m_findBar);
    barLayout->setContentsMargins(4, 4, 4, 4);
    auto *scroll = new QScrollArea(m_findBar);
    scroll->setObjectName(QStringLiteral("findScroll"));
    scroll->setMinimumSize(0, 0);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidgetResizable(true);
    scroll->viewport()->setObjectName(QStringLiteral("findViewport"));
    scroll->viewport()->installEventFilter(this);
    auto *controls = new QWidget;
    controls->setObjectName(QStringLiteral("findControls"));
    auto *grid = new QGridLayout(controls);
    grid->setContentsMargins(4, 4, 4, 4);
    grid->setAlignment(Qt::AlignTop);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(4);
    m_findMode = new QLabel(this);
    m_findMode->setObjectName(QStringLiteral("findMode"));
    m_findQuery = new QLineEdit(this);
    m_findQuery->setObjectName(QStringLiteral("findQuery"));
    m_findQuery->setPlaceholderText(tr("Find in note"));
    m_findQuery->setClearButtonEnabled(true);
    m_findMatchCase = new QCheckBox(tr("Match case"), this);
    m_findMatchCase->setObjectName(QStringLiteral("findMatchCase"));
    m_findReplacement = new QLineEdit(this);
    m_findReplacement->setObjectName(QStringLiteral("findReplacement"));
    m_findReplacement->setPlaceholderText(tr("Replace with"));
    m_findReplacement->setClearButtonEnabled(true);
    auto *previous = new QPushButton(tr("Previous"), this);
    auto *next = new QPushButton(tr("Next"), this);
    auto *replace = new QPushButton(tr("Replace"), this);
    auto *all = new QPushButton(tr("Replace all"), this);
    const int closeIconPx = hn::theme::uiPixels(m_theme, 16);
    auto *close = new QPushButton(hn::theme::icon(QStringLiteral("close"), m_theme.text, closeIconPx), QString(), this);
    close->setIconSize(QSize(closeIconPx, closeIconPx));
    previous->setObjectName(QStringLiteral("findPrevious"));
    next->setObjectName(QStringLiteral("findNext"));
    replace->setObjectName(QStringLiteral("findReplace"));
    all->setObjectName(QStringLiteral("findReplaceAll"));
    close->setObjectName(QStringLiteral("findClose"));
    previous->setAccessibleName(tr("Previous match"));
    next->setAccessibleName(tr("Next match"));
    replace->setAccessibleName(tr("Replace current match"));
    all->setAccessibleName(tr("Replace all matches"));
    close->setAccessibleName(tr("Close find bar"));
    for (auto *button : {previous, next, replace, all, close}) button->setToolTip(button->accessibleName());
    m_findStatus = new QLabel(this);
    m_findStatus->setObjectName(QStringLiteral("findStatus"));
    m_findStatus->setWordWrap(true);
    m_findQuery->setMinimumWidth(0);
    m_findReplacement->setMinimumWidth(0);
    grid->addWidget(m_findMode, 0, 0);
    grid->addWidget(m_findQuery, 0, 1, 1, 2);
    grid->addWidget(m_findMatchCase, 0, 3);
    grid->addWidget(m_findReplacement, 1, 0, 1, 4);
    grid->addWidget(previous, 2, 0, 1, 2);
    grid->addWidget(next, 2, 2, 1, 2);
    grid->addWidget(replace, 3, 0, 1, 2);
    grid->addWidget(all, 3, 2, 1, 2);
    grid->addWidget(m_findStatus, 4, 0, 1, 3);
    grid->addWidget(close, 4, 3);
    for (int col = 0; col < 4; ++col) grid->setColumnStretch(col, 1);
    scroll->setWidget(controls);
    connect(qApp, &QApplication::focusChanged, scroll, [scroll, controls](QWidget *, QWidget *now) {
        if (now && controls->isAncestorOf(now)) QTimer::singleShot(0, scroll, [scroll, controls] {
            QWidget *focused = QApplication::focusWidget();
            if (focused && controls->isAncestorOf(focused)) detail::ensureFindControlVisible(scroll, focused);
        });
    });
    barLayout->addWidget(scroll);
    qobject_cast<QVBoxLayout *>(layout())->insertWidget(0, m_findBar);
    if (m_theme.text.isValid()) {
        QFont barFont = font();
        if (!m_theme.fontFamily.isEmpty()) barFont.setFamily(m_theme.fontFamily);
        barFont.setPixelSize(m_theme.baseSize);
        m_findBar->setFont(barFont);
        QPalette barPalette = m_findBar->palette();
        barPalette.setColor(QPalette::Window, hn::theme::surfaces(m_theme).panel);
        barPalette.setColor(QPalette::WindowText, m_theme.text);
        m_findBar->setPalette(barPalette);
        m_findBar->setAutoFillBackground(true);
        m_findBar->setStyleSheet(QStringLiteral("QWidget#findBar, QWidget#findControls, QScrollArea#findScroll, QWidget#findViewport { background: %1; }")
            .arg(hn::theme::surfaces(m_theme).panel.name()));
    }
    m_findQuery->installEventFilter(this);
    m_findReplacement->installEventFilter(this);
    m_findBar->installEventFilter(this);
    for (auto *child : m_findBar->findChildren<QWidget *>()) child->installEventFilter(this);
    m_vis->installEventFilter(this);
    m_src->installEventFilter(this);
    updateFindGridLayout();
    connect(m_findQuery, &QLineEdit::textChanged, this, [this] { m_findStatus->clear(); updateFindBar(); });
    connect(m_findMatchCase, &QCheckBox::toggled, this, [this] { m_findStatus->clear(); });
    connect(previous, &QPushButton::clicked, this, [this] { findNext(true); });
    connect(next, &QPushButton::clicked, this, [this] { findNext(); });
    connect(replace, &QPushButton::clicked, this, &NoteEditor::replaceCurrent);
    connect(all, &QPushButton::clicked, this, [this] { replaceAll(); });
    connect(close, &QPushButton::clicked, this, &NoteEditor::closeFindBar);
    updateFindBar();
}

void NoteEditor::updateFindScrollArea()
{
    if (m_findLayoutBusy) return;
    QScopedValueRollback<bool> guard(m_findLayoutBusy, true);
    if (auto *scroll = m_findBar ? m_findBar->findChild<QScrollArea *>(QStringLiteral("findScroll")) : nullptr) {
        updateFindGridLayout();
        if (auto *controls = scroll->widget()) {
            if (controls->layout()) controls->layout()->activate();
            const int natural = controls->sizeHint().height() + 2 * scroll->frameWidth();
            const int cap = qMin(natural, qBound(80, height() / 2, 320));
            scroll->setMaximumHeight(cap);
            m_findBar->setMaximumHeight(cap + 8);
        }
    }
}

void NoteEditor::updateFindGridLayout()
{
    if (!m_findBar) return;
    auto *scroll = m_findBar->findChild<QScrollArea *>(QStringLiteral("findScroll"));
    auto *controls = scroll ? scroll->widget() : nullptr;
    auto *grid = controls ? qobject_cast<QGridLayout *>(controls->layout()) : nullptr;
    if (!grid) return;
    auto *mode = controls->findChild<QLabel *>(QStringLiteral("findMode"));
    auto *query = controls->findChild<QLineEdit *>(QStringLiteral("findQuery"));
    auto *matchCase = controls->findChild<QCheckBox *>(QStringLiteral("findMatchCase"));
    auto *replacement = controls->findChild<QLineEdit *>(QStringLiteral("findReplacement"));
    auto *previous = controls->findChild<QPushButton *>(QStringLiteral("findPrevious"));
    auto *next = controls->findChild<QPushButton *>(QStringLiteral("findNext"));
    auto *replace = controls->findChild<QPushButton *>(QStringLiteral("findReplace"));
    auto *all = controls->findChild<QPushButton *>(QStringLiteral("findReplaceAll"));
    auto *status = controls->findChild<QLabel *>(QStringLiteral("findStatus"));
    auto *close = controls->findChild<QPushButton *>(QStringLiteral("findClose"));
    if (!mode || !query || !matchCase || !replacement || !previous || !next || !replace || !all || !status || !close) return;
    // The app theme's default QLineEdit min-height is only 24 px of content.
    // At large font sizes that clips the text even though the outer field fits.
    const int fieldContentHeight = qMax(24, QFontMetrics(query->font()).height());
    const QString fieldSizing = QStringLiteral("QLineEdit { min-height: %1px; }").arg(fieldContentHeight);
    for (QLineEdit *field : {query, replacement})
        if (field->styleSheet() != fieldSizing) field->setStyleSheet(fieldSizing);
    // Reflow the tool, not the editor. At everyday widths Find uses two
    // short rows; replacement adds one row. Very narrow, large-text windows
    // retain the established scrollable single-column route.
    const int gap = grid->horizontalSpacing();
    const int wideMinimum = mode->sizeHint().width() + 160 + matchCase->sizeHint().width()
        + previous->sizeHint().width() + next->sizeHint().width()
        + close->sizeHint().width() + 5 * gap + 16;
    const int pairedMinimum = previous->sizeHint().width() + next->sizeHint().width()
        + close->sizeHint().width() + 2 * gap + 16;
    const int available = scroll->viewport()->width();
    const int tier = available >= wideMinimum ? 2 : available >= pairedMinimum ? 1 : 0;
    if (m_findWideMinimumWidth > 0 && controls->property("hnFindTier").toInt() == tier) return;
    m_findWideMinimumWidth = wideMinimum;
    m_findCompactLayout = tier != 2;
    controls->setProperty("hnFindTier", tier);
    for (int col = 0; col < 6; ++col) grid->setColumnStretch(col, 0);
    for (QWidget *widget : QList<QWidget *>{mode, query, matchCase, replacement,
                         previous, next, replace, all, status, close}) grid->removeWidget(widget);
    if (tier == 2) {
        grid->setColumnStretch(1, 1);
        grid->addWidget(mode, 0, 0);
        grid->addWidget(query, 0, 1);
        grid->addWidget(previous, 0, 2);
        grid->addWidget(next, 0, 3);
        grid->addWidget(matchCase, 0, 4);
        grid->addWidget(close, 0, 5);
        grid->addWidget(replacement, 1, 0, 1, 3);
        grid->addWidget(replace, 1, 3);
        grid->addWidget(all, 1, 4, 1, 2);
        grid->addWidget(status, 2, 0, 1, 6);
    } else if (tier == 1) {
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(1, 1);
        grid->addWidget(query, 0, 0, 1, 2);
        grid->addWidget(close, 0, 2);
        grid->addWidget(previous, 1, 0);
        grid->addWidget(next, 1, 1);
        grid->addWidget(mode, 1, 2);
        grid->addWidget(matchCase, 2, 0, 1, 3);
        grid->addWidget(replacement, 3, 0, 1, 3);
        grid->addWidget(replace, 4, 0);
        grid->addWidget(all, 4, 1, 1, 2);
        grid->addWidget(status, 5, 0, 1, 3);
    } else {
        grid->setColumnStretch(0, 1);
        int row = 0;
        for (QWidget *widget : QList<QWidget *>{mode, query, matchCase, replacement,
                             previous, next, replace, all, status, close}) grid->addWidget(widget, row++, 0);
    }
    const QList<QWidget *> tabOrder = tier == 2
        ? QList<QWidget *>{query, previous, next, matchCase, close, replacement, replace, all}
        : tier == 1
            ? QList<QWidget *>{query, close, previous, next, matchCase, replacement, replace, all}
            : QList<QWidget *>{query, matchCase, replacement, previous, next, replace, all, close};
    for (qsizetype i = 1; i < tabOrder.size(); ++i)
        QWidget::setTabOrder(tabOrder.at(i - 1), tabOrder.at(i));
    grid->activate();
}

void NoteEditor::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateFindScrollArea();
    smartRelayoutFeedback();
}

void NoteEditor::updateFindBar()
{
    if (!m_findBar) return;
    const QString modeText = m_mode == Mode::Visual ? tr("Visual") : tr("Source");
    const bool layoutChanged = m_findMode->text() != modeText || m_findReplacement->isHidden() == m_findReplace;
    m_findMode->setText(modeText);
    const bool replacing = m_findReplace;
    m_findReplacement->setVisible(replacing);
    const bool writable = !m_invalid && (m_mode == Mode::Visual ? !m_vis->isReadOnly() : !m_src->isReadOnly());
    for (auto *button : m_findBar->findChildren<QPushButton *>()) {
        if (button->accessibleName() == tr("Replace current match") || button->accessibleName() == tr("Replace all matches")) {
            button->setVisible(replacing);
            button->setEnabled(writable);
        }
    }
    if (layoutChanged) {
        m_findWideMinimumWidth = 0;
    }
    updateFindScrollArea();
}

void NoteEditor::showFind(bool replace)
{
    initFindBar();
    updateFindScrollArea();
    m_findReplace = replace;
    updateFindBar();
    m_findBar->show();
    smartRelayoutFeedback();
    m_findQuery->setFocus();
    m_findQuery->selectAll();
    if (auto *scroll = m_findBar->findChild<QScrollArea *>(QStringLiteral("findScroll")))
        QTimer::singleShot(0, scroll, [scroll, query = m_findQuery] { detail::ensureFindControlVisible(scroll, query); });
}

void NoteEditor::closeFindBar()
{
    if (!m_findBar) return;
    m_findBar->hide();
    smartRelayoutFeedback();
    activeEdit()->setFocus();
}

bool NoteEditor::findNext(bool backwards)
{
    if (!m_findBar) return false;
    const QString query = m_findQuery->text();
    if (query.isEmpty()) { m_findStatus->clear(); return false; }
    QTextDocument *doc = m_mode == Mode::Visual ? m_vis->document() : m_src->document();
    QTextCursor from = m_mode == Mode::Visual ? m_vis->textCursor() : m_src->textCursor();
    if (from.hasSelection()) from.setPosition(backwards ? from.selectionStart() : from.selectionEnd());
    QTextDocument::FindFlags flags;
    if (backwards) flags |= QTextDocument::FindBackward;
    if (m_findMatchCase->isChecked()) flags |= QTextDocument::FindCaseSensitively;
    QTextCursor found = doc->find(query, from, flags);
    if (found.isNull()) {
        from = QTextCursor(doc);
        from.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
        found = doc->find(query, from, flags);
    }
    if (found.isNull()) {
        m_findStatus->setText(tr("No match"));
        return false;
    }
    if (m_mode == Mode::Visual) m_vis->setTextCursor(found); else m_src->setTextCursor(found);
    m_findStatus->clear();
    m_findQuery->setFocus();
    return true;
}

static bool selectionMatches(const QTextCursor &cursor, const QString &query, bool matchCase)
{
    QString selected = cursor.selectedText();
    selected.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    return cursor.hasSelection() && !query.isEmpty()
        && QString::compare(selected, query, matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive) == 0;
}

static QTextCharFormat formatAt(const QTextDocument *doc, int position)
{
    const QTextBlock block = doc->findBlock(position);
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        if (fragment.isValid() && position >= fragment.position() && position < fragment.position() + fragment.length())
            return fragment.charFormat();
    }
    return block.charFormat();
}

bool NoteEditor::replaceCurrent()
{
    if (!m_findBar || m_invalid || (m_mode == Mode::Visual ? m_vis->isReadOnly() : m_src->isReadOnly())) return false;
    QTextCursor cursor = m_mode == Mode::Visual ? m_vis->textCursor() : m_src->textCursor();
    const QString query = m_findQuery->text();
    if (!selectionMatches(cursor, query, m_findMatchCase->isChecked())) {
        m_findStatus->setText(tr("Select a current match to replace"));
        return false;
    }
    auto scope = m_rec.begin(TxKind::Format, WindowMode::WholeDoc);
    const QString replacement = m_findReplacement->text();
    if (m_mode == Mode::Visual) cursor.insertText(replacement, formatAt(cursor.document(), cursor.selectionStart()));
    else cursor.insertText(replacement);
    if (m_mode == Mode::Visual) m_vis->setTextCursor(cursor); else m_src->setTextCursor(cursor);
    m_findStatus->clear();
    return true;
}

int NoteEditor::replaceAll()
{
    if (!m_findBar || m_invalid || (m_mode == Mode::Visual ? m_vis->isReadOnly() : m_src->isReadOnly())) return 0;
    const QString query = m_findQuery->text();
    if (query.isEmpty()) return 0;
    QTextDocument *doc = m_mode == Mode::Visual ? m_vis->document() : m_src->document();
    QTextDocument::FindFlags flags;
    if (m_findMatchCase->isChecked()) flags |= QTextDocument::FindCaseSensitively;
    QList<QPair<int, int>> ranges;
    QTextCursor from(doc);
    while (true) {
        QTextCursor found = doc->find(query, from, flags);
        if (found.isNull()) break;
        ranges.append({found.selectionStart(), found.selectionEnd()});
        from.setPosition(found.selectionEnd());
    }
    if (ranges.isEmpty()) { m_findStatus->setText(tr("No match")); return 0; }
    auto scope = m_rec.begin(TxKind::Format, WindowMode::WholeDoc);
    const QString replacement = m_findReplacement->text();
    for (auto it = ranges.crbegin(); it != ranges.crend(); ++it) {
        QTextCursor cursor(doc);
        cursor.setPosition(it->first);
        cursor.setPosition(it->second, QTextCursor::KeepAnchor);
        if (m_mode == Mode::Visual) cursor.insertText(replacement, formatAt(doc, it->first));
        else cursor.insertText(replacement);
    }
    m_findStatus->setText(tr("%1 replaced").arg(ranges.size()));
    return ranges.size();
}

} // namespace hn::editor
