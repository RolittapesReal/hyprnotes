#include "hn/editor/note_editor.h"

#include <QApplication>
#include <QAbstractTextDocumentLayout>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionButton>
#include <QShortcut>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QTextBlock>
#include <QTextList>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

#include "hn/editor/smart_formatter.h"
#include "visual_edit.h"

namespace hn::editor {
using namespace hn::theme;
namespace {
using namespace hn::theme;

constexpr int kIdleMs = 2000;
constexpr int kMaxBlocks = 8;
constexpr int kMaxUnits = 4096;
constexpr int kSmartHighlight = QTextFormat::UserProperty + 709;

bool isCompatible(SmartContext context, SmartStyle style)
{
    return smartStyleCompatible(context, style);
}

struct Passage {
    Recognition recognition;
    int firstBlock = 0;
};

std::optional<Passage> recognizeAt(QTextDocument *doc, int blockNumber)
{
    if (!doc || blockNumber < 0 || blockNumber >= doc->blockCount()) return std::nullopt;
    const int first = qMax(0, blockNumber - kMaxBlocks + 1);
    QStringList lines;
    int units = 0;
    for (int n = first; n <= blockNumber; ++n) {
        const QString line = doc->findBlockByNumber(n).text();
        units += line.size();
        if (units > kMaxUnits) return std::nullopt;
        lines.append(line);
    }
    // Only suffixes ending at the edited block are eligible. This lets a cue work even
    // when unrelated nearby prose precedes it, without scanning outside the fixed bound.
    for (int i = int(lines.size()) - 3; i >= 0; --i) {
        const auto recognition = recognizePlainLines(lines.mid(i));
        if (!recognition) continue;
        return Passage{*recognition, first + i};
    }
    return std::nullopt;
}

bool plainBlock(const QTextBlock &b)
{
    if (!b.isValid() || b.text().trimmed().isEmpty() || b.text().contains(QChar::LineSeparator) || b.textList()) return false;
    const QTextBlockFormat bf = b.blockFormat();
    if (bf.headingLevel() || bf.hasProperty(QTextFormat::BlockQuoteLevel) ||
        bf.hasProperty(QTextFormat::BlockCodeFence) || bf.hasProperty(QTextFormat::BlockNonBreakableLines)) return false;
    for (auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextCharFormat f = it.fragment().charFormat();
        if (f.isAnchor() || f.isImageFormat() || f.fontFixedPitch() || f.fontWeight() != QFont::Normal || f.fontItalic() ||
        f.fontStrikeOut()) return false;
    }
    return true;
}

bool styleForBlock(const QTextBlock &b, SmartStyle &style)
{
    const int heading = b.blockFormat().headingLevel();
    if (heading >= 1 && heading <= 6) { style = static_cast<SmartStyle>(static_cast<int>(SmartStyle::H1) + heading - 1); return true; }
    if (b.blockFormat().hasProperty(QTextFormat::BlockQuoteLevel)) { style = SmartStyle::Quote; return true; }
    if (QTextList *list = b.textList()) {
        if (b.blockFormat().marker() == QTextBlockFormat::MarkerType::Unchecked ||
            b.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked) style = SmartStyle::Check;
        else style = list->format().style() == QTextListFormat::ListDecimal ? SmartStyle::Ordered : SmartStyle::Bullet;
        return true;
    }
    QTextCharFormat f = b.charFormat();
    if (f.fontWeight() >= QFont::Bold) style = SmartStyle::Bold;
    else if (f.fontItalic()) style = SmartStyle::Italic;
    else return false;
    return true;
}

SmartStyle styleAt(NoteEditor &editor)
{
    SmartStyle style = SmartStyle::None;
    QTextEdit *visual = editor.visualEdit();
    if (styleForBlock(visual->textCursor().block(), style)) return style;
    if (editor.inlineActive(InlineStyle::Bold)) return SmartStyle::Bold;
    if (editor.inlineActive(InlineStyle::Italic)) return SmartStyle::Italic;
    return SmartStyle::None;
}

QString styleName(SmartStyle s)
{
    switch (s) {
    case SmartStyle::H1: return QObject::tr("heading 1");
    case SmartStyle::H2: return QObject::tr("heading 2");
    case SmartStyle::H3: return QObject::tr("heading 3");
    case SmartStyle::H4: return QObject::tr("heading 4");
    case SmartStyle::H5: return QObject::tr("heading 5");
    case SmartStyle::H6: return QObject::tr("heading 6");
    case SmartStyle::Bullet: return QObject::tr("a bulleted list");
    case SmartStyle::Ordered: return QObject::tr("a numbered list");
    case SmartStyle::Check: return QObject::tr("a checklist");
    case SmartStyle::Quote: return QObject::tr("a quote");
    case SmartStyle::Bold: return QObject::tr("bold text");
    case SmartStyle::Italic: return QObject::tr("italic text");
    case SmartStyle::None: break;
    }
    return QObject::tr("formatting");
}

struct CharFormatAt {
    QTextCharFormat format;
};

struct SmartBlock {
    QTextBlock block;
    QString text;
    QTextBlockFormat beforeBlock;
    QTextCharFormat beforeBlockChar;
    QVector<CharFormatAt> beforeChars;
    QTextBlockFormat appliedBlock;
    QTextCharFormat appliedBlockChar;
    QVector<CharFormatAt> appliedChars;
    int appliedListId = -1;
    QTextListFormat appliedListFormat;
};

QVector<CharFormatAt> charFormats(const QTextBlock &b)
{
    QVector<CharFormatAt> result;
    result.reserve(b.text().size());
    for (int i = 0; i < b.text().size(); ++i) {
        QTextCursor c(b);
        c.setPosition(b.position() + i);
        c.setPosition(b.position() + i + 1, QTextCursor::KeepAnchor);
        result.append({c.charFormat()});
    }
    return result;
}

void setCharFormats(const QTextBlock &b, const QVector<CharFormatAt> &formats)
{
    for (int i = 0; i < formats.size(); ++i) {
        QTextCursor c(b);
        c.setPosition(b.position() + i);
        c.setPosition(b.position() + i + 1, QTextCursor::KeepAnchor);
        c.setCharFormat(formats.at(i).format);
    }
}

bool matches(const SmartBlock &snap)
{
    const QTextBlock b = snap.block;
    if (!b.isValid() || b.text() != snap.text || b.blockFormat() != snap.appliedBlock ||
        b.charFormat() != snap.appliedBlockChar || charFormats(b).size() != snap.appliedChars.size()) return false;
    const auto actual = charFormats(b);
    for (int i = 0; i < actual.size(); ++i) if (actual.at(i).format != snap.appliedChars.at(i).format) return false;
    if (snap.appliedListId < 0) return b.textList() == nullptr;
    QTextList *list = b.textList();
    if (!list || list->objectIndex() != snap.appliedListId || list->format() != snap.appliedListFormat) return false;
    return true;
}

} // namespace

struct NoteEditor::SmartImpl {
    struct Suppressed { QTextBlock block; QString text; };
    SmartFormatting settings;
    quint64 generation = 0;
    QTimer timer;
    int armedRevision = -1;
    QTextDocument *armedDocument = nullptr;
    quint8 opportunities = 0;
    bool applying = false;
    bool presentationQueued = false;
    bool undoUnsafe = false;
    bool undoRecorded = false;
    SmartContext context = SmartContext::Section;
    SmartStyle style = SmartStyle::None;
    SmartMode originMode = SmartMode::Off;
    quint64 pendingGeneration = 0;
    QVector<SmartBlock> baseline;
    QTextBlock feedbackAnchor;
    QWidget *bar = nullptr;
    QShortcut *focusShortcut = nullptr;
    QLabel *message = nullptr;
    QPushButton *keep = nullptr;
    QPushButton *undo = nullptr;
    QPushButton *dismiss = nullptr;
    QVector<Suppressed> suppressed;
    QMetaObject::Connection focusConnection;
    QVector<QMetaObject::Connection> presentationConnections;

    void clearFeedback(NoteEditor &editor) {
        QWidget *previous = std::exchange(bar, nullptr);
        message = nullptr;
        keep = undo = dismiss = nullptr;
        baseline.clear();
        feedbackAnchor = QTextBlock();
        if (focusShortcut) focusShortcut->setEnabled(false);
        if (!previous) return;
        if (auto *outer = qobject_cast<QVBoxLayout *>(editor.layout())) outer->removeWidget(previous);
        // Focus changes during destruction can make the containing window scan
        // this editor. Detach the still-live subtree before deleting its children.
        previous->hide();
        previous->setParent(nullptr);
        delete previous;
    }

    void suppress(const QTextBlock &block) {
        if (!block.isValid() || block.text().size() > kMaxUnits) return;
        for (auto &entry : suppressed) {
            if (entry.block == block) { entry.text = block.text(); return; }
        }
        if (suppressed.size() == 32) suppressed.removeFirst();
        suppressed.append({block, block.text()});
    }
    bool isSuppressed(const QTextBlock &block) {
        for (qsizetype i = suppressed.size(); i-- > 0;) {
            const auto &entry = suppressed[i];
            if (!entry.block.isValid() || entry.block.text() != entry.text) suppressed.removeAt(i);
            else if (entry.block == block) return true;
        }
        return false;
    }
};

void NoteEditor::destroySmart()
{
    SmartImpl *previous = std::exchange(m_smart, nullptr);
    if (!previous) return;
    previous->timer.stop();
    disconnect(previous->focusConnection);
    for (const auto &connection : previous->presentationConnections) disconnect(connection);
    previous->clearFeedback(*this);
    delete previous->focusShortcut;
    delete previous;
    smartRelayoutFeedback();
}

void NoteEditor::smartCancelPending(bool dismissFeedback)
{
    if (!m_smart) return;
    SmartImpl &s = *m_smart;
    s.timer.stop();
    s.armedDocument = nullptr;
    s.armedRevision = -1;
    if (dismissFeedback) s.clearFeedback(*this);
    if (dismissFeedback) { s.suppressed.clear(); smartRelayoutFeedback(); }
}

void NoteEditor::smartThemeChanged()
{
    if (!m_smart || !m_smart->bar) return;
    SmartImpl &s = *m_smart;
    QFont f = font();
    if (!m_theme.fontFamily.isEmpty()) f.setFamily(m_theme.fontFamily);
    if (m_theme.baseSize > 0) f.setPixelSize(m_theme.baseSize);
    s.bar->setFont(f);
    QPalette pal = s.bar->palette();
    if (m_theme.surface.isValid()) {
        pal.setColor(QPalette::Window, hn::theme::surfaces(m_theme).control);
        pal.setColor(QPalette::Button, hn::theme::surfaces(m_theme).control);
    }
    if (m_theme.text.isValid()) {
        pal.setColor(QPalette::WindowText, m_theme.text);
        pal.setColor(QPalette::ButtonText, m_theme.text);
    }
    s.bar->setPalette(pal);
    const auto surfaces = hn::theme::surfaces(m_theme);
    s.bar->setStyleSheet(QStringLiteral(
        "QWidget#smartFormattingFeedback { background: %1; border: 1px solid %2; border-radius: %3px; }"
        "QWidget#smartFormattingFeedback QLabel { background: transparent; color: %4; }"
        "QWidget#smartFormattingFeedback QPushButton { background: transparent; border: 1px solid transparent; padding: 3px 8px; }"
        "QWidget#smartFormattingFeedback QPushButton:hover { background: %5; }"
        "QWidget#smartFormattingFeedback QPushButton:pressed { background: %6; }"
        "QWidget#smartFormattingFeedback QPushButton:focus { border-color: %7; }")
        .arg(surfaces.control.name(), surfaces.quietBoundary.name()).arg(m_theme.radius)
        .arg(m_theme.muted.name(), surfaces.hover.name(), surfaces.pressed.name(), m_theme.accent.name()));
    smartRelayoutFeedback();
}

void NoteEditor::smartViewportResized(bool shrinking)
{
    if (!m_smart || !m_smart->bar) return;
    QTimer::singleShot(0, this, [this, shrinking] {
        if (!m_smart || !m_smart->bar) return;
        // Footer/status reflow can shrink the viewport after the formatter runs.
        // Preserve the focused typing line once that layout has settled.
        if (shrinking && m_vis->hasFocus()) m_vis->ensureCursorVisible();
        smartRelayoutFeedback();
    });
}

void NoteEditor::setSmartFeedbackSuppressed(bool suppressed)
{
    if (m_smartFeedbackSuppressed == suppressed) return;
    m_smartFeedbackSuppressed = suppressed;
    smartRelayoutFeedback();
}

void NoteEditor::smartRelayoutFeedback()
{
    // Extra selections paint feedback without changing document formats, bytes or history.
    if (m_smart && m_smart->focusShortcut)
        m_smart->focusShortcut->setEnabled(m_smart->bar && m_mode == Mode::Visual && !(m_findBar && m_findBar->isVisible()));
    auto selections = m_vis->extraSelections();
    for (qsizetype i = selections.size(); i-- > 0;)
        if (selections[i].format.property(kSmartHighlight).toBool()) selections.removeAt(i);
    if (!m_smart || !m_smart->bar || m_mode != Mode::Visual || (m_findBar && m_findBar->isVisible())) {
        if (m_smart && m_smart->bar) m_smart->bar->hide();
        m_vis->setExtraSelections(selections);
        return;
    }
    auto &s = *m_smart;
    QColor tint = m_theme.accent.isValid() ? m_theme.accent : palette().color(QPalette::Highlight);
    tint.setAlpha(26);
    for (const auto &snap : s.baseline) {
        if (!snap.block.isValid()) continue;
        QTextEdit::ExtraSelection highlight;
        highlight.cursor = QTextCursor(snap.block);
        highlight.cursor.setPosition(snap.block.position() + qMin(snap.text.size(), snap.block.text().size()), QTextCursor::KeepAnchor);
        highlight.format.setBackground(tint);
        highlight.format.setProperty(kSmartHighlight, true);
        selections.append(highlight);
    }
    m_vis->setExtraSelections(selections);
    if (m_smartFeedbackSuppressed) { s.bar->hide(); return; }
    if (s.baseline.isEmpty() || !s.baseline.first().block.isValid() || !s.baseline.last().block.isValid()) {
        s.bar->hide();
        return;
    }
    const QRect viewport(m_vis->viewport()->mapTo(this, QPoint()), m_vis->viewport()->size());
    const QTextBlock anchor = s.feedbackAnchor.isValid() ? s.feedbackAnchor : s.baseline.last().block;
    QTextCursor first(s.baseline.first().block), last(anchor);
    last.movePosition(QTextCursor::EndOfBlock);
    const QPoint offset = m_vis->viewport()->mapTo(this, QPoint());
    const QRect start = m_vis->cursorRect(first).translated(offset);
    const QRect end = m_vis->cursorRect(last).translated(offset);
    if (end.bottom() < viewport.top() || end.top() > viewport.bottom()) {
        s.bar->hide();
        return;
    }
    const int x = qMax(viewport.left() + 4, start.left());
    const int availableWidth = qMax(0, viewport.right() - x - 4);
    s.message->hide();
    const QVector<QPushButton *> buttons{s.keep, s.undo, s.dismiss};
    const auto prepareButton = [this, &s](QPushButton *button, bool compact) {
        const bool dismiss = button == s.dismiss;
        const QString text = dismiss ? tr("Dismiss") : button == s.keep ? tr("Keep") : tr("Undo");
        button->setText(compact || dismiss ? QString() : text);
        button->setToolTip(button == s.keep ? tr("Keep formatting (F6 opens feedback)") : text);
        button->setIcon(compact || dismiss ? hn::theme::icon(dismiss ? "close" : button == s.keep ? "check" : "undo",
            m_theme.text.isValid() ? m_theme.text : palette().color(QPalette::WindowText), 20) : QIcon());
        button->setIconSize(QSize(20, 20));
        button->ensurePolished();
        // Include the actual styled font, padding, borders and icon contents.
        // Hand-measured fixed dimensions clipped the app's semibold buttons.
        QSize fit = button->sizeHint();
        if (button->text().isEmpty()) {
            QStyleOptionButton option;
            option.initFrom(button);
            option.icon = button->icon(); option.iconSize = button->iconSize();
            const QSize content(button->iconSize().width(), qMax(button->iconSize().height(), button->fontMetrics().height()));
            fit = fit.expandedTo(button->style()->sizeFromContents(QStyle::CT_PushButton, &option, content, button));
        }
        return fit.expandedTo(QSize(32, 32));
    };
    QVector<QSize> labelled;
    const auto margins = s.bar->layout()->contentsMargins();
    int labelledWidth = margins.left() + margins.right() + 2 * s.bar->layout()->spacing();
    for (auto *button : buttons) {
        const QSize size = prepareButton(button, false);
        labelled.append(size);
        labelledWidth += size.width();
    }
    const bool compact = availableWidth < labelledWidth;
    for (qsizetype i = 0; i < buttons.size(); ++i)
        buttons[i]->setFixedSize(compact ? prepareButton(buttons[i], true) : labelled[i]);
    s.bar->setFixedSize(s.bar->layout()->sizeHint());
    const int y = end.bottom() + 6;
    const QRect proposed(x, y, s.bar->width(), s.bar->height());
    bool overlap = false;
    for (QTextBlock next = anchor.next(); next.isValid(); next = next.next()) {
        const QRect line = m_vis->cursorRect(QTextCursor(next)).translated(offset);
        if (line.top() > proposed.bottom()) break;
        if (!next.text().isEmpty() && line.bottom() >= proposed.top()) { overlap = true; break; }
    }
    auto *outer = qobject_cast<QVBoxLayout *>(layout());
    const bool docked = outer && outer->indexOf(s.bar) >= 0;
    // Small windows and following text get a left-aligned footer instead of an
    // overlay obscuring editable content. In ordinary space the row stays local.
    const bool needsFooter = overlap || proposed.bottom() > viewport.bottom() || proposed.right() > viewport.right();
    if (needsFooter) {
        s.bar->setProperty("smartFeedbackDocked", true);
        if (!docked && outer) outer->addWidget(s.bar, 0, Qt::AlignLeft);
    } else {
        s.bar->setProperty("smartFeedbackDocked", false);
        if (docked) outer->removeWidget(s.bar);
        s.bar->move(proposed.topLeft());
    }
    s.bar->show();
    s.bar->raise();
}

void NoteEditor::smartHistoryUndoCompleted(int firstBlock, int blockCount)
{
    if (!m_smart || m_mode != Mode::Visual) return;
    auto &s = *m_smart;
    // Undo is an explicit correction even after its hint has been dismissed or
    // superseded. Keep only bounded, transient passage anchors, never history copies.
    for (int n = firstBlock; n < firstBlock + blockCount; ++n)
        s.suppress(m_vis->document()->findBlockByNumber(n));
    bool overlaps = false;
    for (const auto &snap : s.baseline)
        overlaps = overlaps || (snap.block.isValid() && snap.block.blockNumber() >= firstBlock &&
                                snap.block.blockNumber() < firstBlock + blockCount);
    if (!s.bar || !overlaps) return;
    s.clearFeedback(*this);
    smartRelayoutFeedback();
}

void NoteEditor::setSmartFormatting(const SmartFormatting &settings, quint64 generation)
{
    if (settings.mode == SmartMode::Off || !validateSmartFormatting(settings)) {
        destroySmart();
        return;
    }
    if (!m_smart) {
        m_smart = new SmartImpl;
        m_smart->focusShortcut = new QShortcut(QKeySequence(Qt::Key_F6), m_vis);
        m_smart->focusShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        m_smart->focusShortcut->setEnabled(false);
        connect(m_smart->focusShortcut, &QShortcut::activated, this, [this] {
            if (!m_smart || !m_smart->bar || !m_smart->feedbackAnchor.isValid()) return;
            emit smartFeedbackFocusRequested();
            if (!m_smart || !m_smart->bar) return;
            QTextCursor anchor(m_smart->feedbackAnchor);
            anchor.movePosition(QTextCursor::EndOfBlock);
            const QRect rect = m_vis->cursorRect(anchor);
            if (!m_vis->viewport()->rect().contains(rect)) {
                auto *scroll = m_vis->verticalScrollBar();
                scroll->setValue(scroll->value() + rect.center().y() - m_vis->viewport()->height() / 2);
            }
            smartRelayoutFeedback();
            if (m_smart->bar->isVisible()) m_smart->keep->setFocus(Qt::ShortcutFocusReason);
        });
        m_smart->timer.setSingleShot(true);
        connect(&m_smart->timer, &QTimer::timeout, this, [this] { smartTyped(); });
        m_smart->presentationConnections.append(connect(m_vis->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { smartRelayoutFeedback(); }));
        m_smart->presentationConnections.append(connect(m_vis->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this] { smartRelayoutFeedback(); }));
        const auto queuePresentation = [this] {
            if (!m_smart || !m_smart->bar || m_smart->presentationQueued) return;
            m_smart->presentationQueued = true;
            QTimer::singleShot(0, this, [this] {
                if (!m_smart) return;
                m_smart->presentationQueued = false;
                smartRelayoutFeedback();
            });
        };
        // Filling an existing empty paragraph may not change document height.
        // Follow content as well as geometry, after the recorded edit has settled.
        m_smart->presentationConnections.append(connect(m_vis->document(), &QTextDocument::contentsChanged, this, queuePresentation));
        m_smart->presentationConnections.append(connect(m_vis->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, queuePresentation));
        m_smart->focusConnection = connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
            if (m_smart && now != m_vis) smartCancelPending(false);
        });
    }
    SmartImpl &s = *m_smart;
    const bool policyChanged = s.settings.mode != settings.mode || s.settings.rules != settings.rules;
    if (policyChanged) {
        s.timer.stop();
        s.armedDocument = nullptr;
        s.armedRevision = -1;
    }
    if (s.generation != generation) {
        s.timer.stop();
        s.armedDocument = nullptr;
        s.armedRevision = -1;
    }
    s.settings = settings;
    s.generation = generation;
}

void NoteEditor::smartTyped()
{
    if (!m_smart) return;
    SmartImpl &s = *m_smart;
    if (s.settings.mode == SmartMode::Off || m_mode != Mode::Visual || m_invalid || m_loading ||
        !m_vis->isEnabled() || m_vis->isReadOnly() || m_vis->imePreedit() || m_vis->textCursor().hasSelection() ||
        (m_findBar && m_findBar->isVisible()) || !m_vis->hasFocus() || !window()->isActiveWindow() ||
        s.applying) return;

    const QTextCursor cursor = m_vis->textCursor();
    QTextBlock triggerBlock = cursor.block();
    if (triggerBlock.text().isEmpty() && triggerBlock.previous().isValid()) triggerBlock = triggerBlock.previous();
    if (caretInCode() || triggerBlock.textList() || !plainBlock(triggerBlock)) return;
    s.timer.stop();
    s.armedDocument = m_vis->document();
    s.armedRevision = m_rec.revision();
    const int expectedRevision = s.armedRevision;
    QTextDocument *expectedDocument = s.armedDocument;
    const int expectedPosition = cursor.position();
    const int expectedAnchor = cursor.anchor();
    const int expectedBlock = triggerBlock.blockNumber();
    s.timer.disconnect(this);
    connect(&s.timer, &QTimer::timeout, this, [this, expectedRevision, expectedDocument, expectedPosition, expectedAnchor, expectedBlock] {
        if (!m_smart || !m_vis || m_mode != Mode::Visual || m_invalid || m_loading || !m_vis->isEnabled() ||
            m_vis->isReadOnly() || m_vis->imePreedit() || m_vis->textCursor().hasSelection() ||
            (m_findBar && m_findBar->isVisible()) || !m_vis->hasFocus() || !window()->isActiveWindow() ||
            m_vis->document() != expectedDocument || m_rec.revision() != expectedRevision ||
            m_vis->textCursor().position() != expectedPosition || m_vis->textCursor().anchor() != expectedAnchor ||
            caretInCode()) return;

        SmartImpl &state = *m_smart;
        const auto passage = recognizeAt(m_vis->document(), expectedBlock);
        if (!passage) return;
        const int first = passage->firstBlock + passage->recognition.startLine;
        const int last = first + passage->recognition.lineCount - 1;
        if (last >= m_vis->document()->blockCount() || passage->recognition.lineCount <= 0 ||
            passage->recognition.lineCount > kMaxBlocks) return;
        QTextBlock firstBlock = m_vis->document()->findBlockByNumber(first);
        QTextBlock lastBlock = m_vis->document()->findBlockByNumber(last);
        for (QTextBlock b = firstBlock; b.isValid() && b.blockNumber() <= last; b = b.next())
            if (!plainBlock(b) || state.isSuppressed(b)) return;
        // Lists can merge with adjacent lists when Qt creates a list, so leave those passages alone.
        if ((firstBlock.previous().isValid() && firstBlock.previous().textList()) ||
            (lastBlock.next().isValid() && lastBlock.next().textList())) return;

        const SmartStyle style = chooseStyle(state.settings, passage->recognition, state.opportunities++ % 4);
        if (style == SmartStyle::None) return;
        if (state.bar) state.clearFeedback(*this);
        state.context = passage->recognition.context;
        state.style = style;
        state.originMode = state.settings.mode;
        state.pendingGeneration = state.generation;
        state.baseline.clear();
        state.feedbackAnchor = m_vis->document()->findBlockByNumber(expectedBlock);
        for (QTextBlock b = firstBlock; b.isValid() && b.blockNumber() <= last; b = b.next()) {
            SmartBlock snap;
            snap.block = b;
            snap.text = b.text();
            snap.beforeBlock = b.blockFormat();
            snap.beforeBlockChar = b.charFormat();
            snap.beforeChars = charFormats(b);
            state.baseline.append(std::move(snap));
        }

        const int cursorPos = m_vis->textCursor().position();
        const int cursorAnchor = m_vis->textCursor().anchor();
        m_rec.history().breakMerge();
        auto autoScope = m_rec.beginBlocks(TxKind::Format, first, last);
        QTextCursor selection(m_vis->document());
        selection.setPosition(firstBlock.position());
        selection.setPosition(lastBlock.position() + lastBlock.length() - 1, QTextCursor::KeepAnchor);
        m_vis->setTextCursor(selection);
        state.applying = true;
        if (style >= SmartStyle::H1 && style <= SmartStyle::H6) {
            setBlockStyle(static_cast<BlockStyle>(static_cast<int>(BlockStyle::H1) + static_cast<int>(style) - static_cast<int>(SmartStyle::H1)));
        } else if (style == SmartStyle::Quote) setBlockStyle(BlockStyle::Quote);
        else if (style == SmartStyle::Bullet) toggleList(ListKind::Bullet);
        else if (style == SmartStyle::Ordered) toggleList(ListKind::Ordered);
        else if (style == SmartStyle::Check) toggleList(ListKind::Check);
        else if (style == SmartStyle::Bold) toggleInline(InlineStyle::Bold);
        else if (style == SmartStyle::Italic) toggleInline(InlineStyle::Italic);
        state.applying = false;
        QTextCursor restored(m_vis->document());
        restored.setPosition(cursorAnchor);
        restored.setPosition(cursorPos, QTextCursor::KeepAnchor);
        m_vis->setTextCursor(restored);
        autoScope = {};
        for (SmartBlock &snap : state.baseline) {
            snap.appliedBlock = snap.block.blockFormat();
            snap.appliedBlockChar = snap.block.charFormat();
            snap.appliedChars = charFormats(snap.block);
            if (QTextList *list = snap.block.textList()) {
                snap.appliedListId = list->objectIndex();
                snap.appliedListFormat = list->format();
            }
        }

        auto *outer = qobject_cast<QVBoxLayout *>(layout());
        if (!outer) { state.baseline.clear(); return; }
        auto *bar = new QWidget(this);
        bar->setObjectName(QStringLiteral("smartFormattingFeedback"));
        bar->setAccessibleName(tr("Smart formatting feedback"));
        bar->setAccessibleDescription(tr("Applied %1. Press F6 to review; Escape returns to the note.").arg(styleName(style)));
        bar->setToolTip(tr("Applied %1. Press F6 to review; Escape returns to the note.").arg(styleName(style)));
        bar->setAutoFillBackground(true);
        QPalette pal = bar->palette();
        pal.setColor(QPalette::Window, m_theme.surface.isValid() ? hn::theme::surfaces(m_theme).control : palette().color(QPalette::Window));
        pal.setColor(QPalette::WindowText, m_theme.text.isValid() ? m_theme.text : palette().color(QPalette::WindowText));
        bar->setPalette(pal);
        auto *rows = new QHBoxLayout(bar);
        rows->setContentsMargins(6, 3, 6, 3);
        rows->setSpacing(2);
        auto *message = new QLabel(tr("Applied %1").arg(styleName(style)), bar);
        message->setObjectName(QStringLiteral("smartFormattingMessage"));
        message->setMinimumWidth(0);
        message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        message->setWordWrap(true);
        rows->addWidget(message, 1);
        auto makeButton = [this, bar, rows](const QString &text, const QString &name) {
            auto *button = new QPushButton(text, bar);
            button->setObjectName(name);
            button->setAccessibleName(text);
            button->installEventFilter(this);
            rows->addWidget(button);
            return button;
        };
        auto *keep = makeButton(tr("Keep"), QStringLiteral("smartKeepButton"));
        auto *undo = makeButton(tr("Undo"), QStringLiteral("smartUndoButton"));
        auto *dismiss = new QPushButton(QStringLiteral("×"), bar);
        dismiss->setObjectName(QStringLiteral("smartDismissButton"));
        dismiss->setAccessibleName(tr("Dismiss"));
        dismiss->installEventFilter(this);
        dismiss->setToolTip(tr("Dismiss"));
        dismiss->setFixedWidth(40);
        rows->addWidget(dismiss);
        state.bar = bar;
        state.message = message;
        state.keep = keep;
        state.undo = undo;
        state.dismiss = dismiss;
        m_vis->ensureCursorVisible();
        smartThemeChanged();
        outer->activate();
        m_vis->ensureCursorVisible();
        smartRelayoutFeedback();

        connect(keep, &QPushButton::clicked, this, [this] {
            if (!m_smart || !m_smart->bar) return;
            SmartImpl &p = *m_smart;
            bool unchanged = !p.baseline.isEmpty();
            for (const SmartBlock &snap : p.baseline) unchanged = unchanged && matches(snap);
            const bool learn = unchanged && p.pendingGeneration == p.generation;
            const auto context = p.context;
            const auto style = p.style;
            const auto origin = p.originMode;
            const auto generation = p.pendingGeneration;
            const bool restoreFocus = p.bar->isAncestorOf(QApplication::focusWidget()) && window()->isActiveWindow();
            p.clearFeedback(*this);
            smartRelayoutFeedback();
            if (restoreFocus) focusEditor();
            if (learn) emit smartFormattingFeedback(context, style, SmartFeedback::Keep, origin, generation);
        });
        connect(undo, &QPushButton::clicked, this, [this] {
            if (!m_smart || !m_smart->bar) return;
            SmartImpl &p = *m_smart;
            if (m_mode != Mode::Visual || m_invalid || m_loading || m_rec.document() != m_vis->document() ||
                !m_vis->isEnabled() || m_vis->isReadOnly()) {
                p.undo->setEnabled(false);
                p.message->setText(tr("Formatting cannot be changed while this editor is unavailable."));
                p.bar->setToolTip(p.message->text());
                p.bar->setAccessibleDescription(p.message->text());
                return;
            }
            bool safe = !p.baseline.isEmpty();
            for (const SmartBlock &snap : p.baseline) safe = safe && matches(snap);
            if (safe) {
                QHash<int, int> expectedCounts;
                QHash<int, QTextList *> actualLists;
                for (const SmartBlock &snap : p.baseline) {
                    if (snap.appliedListId < 0) continue;
                    ++expectedCounts[snap.appliedListId];
                    actualLists.insert(snap.appliedListId, snap.block.textList());
                }
                for (auto it = expectedCounts.cbegin(); it != expectedCounts.cend(); ++it) {
                    QTextList *list = actualLists.value(it.key(), nullptr);
                    if (!list || list->count() != it.value()) { safe = false; break; }
                }
            }
            if (!safe) {
                p.undoUnsafe = true;
                p.undo->setEnabled(false);
                p.message->setText(tr("Formatting changed later; it cannot be safely undone here."));
                p.bar->setToolTip(p.message->text());
                p.bar->setAccessibleDescription(p.message->text());
                return;
            }
            const int first = p.baseline.first().block.blockNumber();
            const int last = p.baseline.last().block.blockNumber();
            const int pos = m_vis->textCursor().position(), anchor = m_vis->textCursor().anchor();
            m_rec.history().breakMerge();
            auto scope = m_rec.beginBlocks(TxKind::Format, first, last);
            for (const SmartBlock &snap : p.baseline) {
                QTextBlock b = snap.block;
                if (QTextList *list = b.textList()) list->remove(b);
                QTextCursor bc(b);
                bc.setBlockFormat(snap.beforeBlock);
                bc.setBlockCharFormat(snap.beforeBlockChar);
                setCharFormats(b, snap.beforeChars);
                p.suppress(b);
            }
            QTextCursor restored(m_vis->document());
            restored.setPosition(anchor);
            restored.setPosition(pos, QTextCursor::KeepAnchor);
            m_vis->setTextCursor(restored);
            scope = {};
            p.undoRecorded = true;
            const bool learn = p.pendingGeneration == p.generation;
            const auto context = p.context;
            const auto style = p.style;
            const auto origin = p.originMode;
            const auto generation = p.pendingGeneration;
            const bool restoreFocus = p.bar->isAncestorOf(QApplication::focusWidget()) && window()->isActiveWindow();
            p.clearFeedback(*this);
            smartRelayoutFeedback();
            if (restoreFocus) focusEditor();
            if (learn) emit smartFormattingFeedback(context, style, SmartFeedback::Undo, origin, generation);
        });
        connect(dismiss, &QPushButton::clicked, this, [this] {
            if (!m_smart || !m_smart->bar) return;
            SmartImpl &p = *m_smart;
            const bool restoreFocus = p.bar->isAncestorOf(QApplication::focusWidget()) && window()->isActiveWindow();
            p.clearFeedback(*this);
            smartRelayoutFeedback();
            if (restoreFocus) focusEditor();
        });
        emit smartFormattingApplied();
    });
    s.timer.start(kIdleMs);
}

void NoteEditor::smartManual(SmartStyle style)
{
    if (m_smart && !m_smart->applying && m_mode == Mode::Visual && m_vis->isEnabled() && !m_vis->isReadOnly())
        m_smart->suppress(m_vis->textCursor().block());
    if (!m_smart || m_smart->applying || m_mode != Mode::Visual || m_invalid || m_loading ||
        !m_vis->isEnabled() || m_vis->isReadOnly() || style == SmartStyle::None || (m_smart->settings.mode != SmartMode::Personalized && m_smart->settings.mode != SmartMode::Explore)) return;
    auto passage = recognizeAt(m_vis->document(), m_vis->textCursor().blockNumber());
    SmartContext context;
    if (passage && isCompatible(passage->recognition.context, style)) context = passage->recognition.context;
    else {
        switch (style) {
        case SmartStyle::H1: case SmartStyle::H2: case SmartStyle::H3: case SmartStyle::H4: case SmartStyle::H5: case SmartStyle::H6:
            context = SmartContext::Section; break;
        case SmartStyle::Bullet: context = SmartContext::Items; break;
        case SmartStyle::Ordered: context = SmartContext::Steps; break;
        case SmartStyle::Check: context = SmartContext::Tasks; break;
        case SmartStyle::Quote: context = SmartContext::Quote; break;
        case SmartStyle::Bold: case SmartStyle::Italic: context = SmartContext::Emphasis; break;
        case SmartStyle::None: return;
        default: return;
        }
    }
    if (!isCompatible(context, style)) return;
    emit smartFormattingFeedback(context, style, SmartFeedback::Manual,
                                 m_smart->settings.mode, m_smart->generation);
}

void NoteEditor::runUserFormatting(const std::function<void()> &command)
{
    if (!command) return;
    SmartStyle before = m_mode == Mode::Visual ? styleAt(*this) : SmartStyle::None;
    const int revision = m_rec.revision();
    command();
    if (m_mode != Mode::Visual) return;
    if (m_smart && m_rec.revision() != revision) m_smart->suppress(m_vis->textCursor().block());
    const SmartStyle after = styleAt(*this);
    if (after != SmartStyle::None && after != before) smartManual(after);
}

} // namespace hn::editor
