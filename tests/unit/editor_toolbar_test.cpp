#include <QLineEdit>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "editor_test_util.h"
#include "hn/editor/formatting_toolbar.h"
#include "hn/theme/theme.h"

using namespace hntest;

struct TbFx {
    QWidget host;
    QVBoxLayout *lay;
    FormattingToolbar *tb;
    NoteEditor *ed;
    QTextEdit *v;
    TbFx()
    {
        lay = new QVBoxLayout(&host);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(0);
        ed = new NoteEditor;
        tb = new FormattingToolbar(ed);
        lay->addWidget(tb);
        lay->addWidget(ed, 1);
        host.resize(640, 400);
        host.show();
        (void)QTest::qWaitForWindowExposed(&host);
        host.activateWindow();
        ed->load({});
        v = ed->visualEdit();
        ed->focusEditor();
        QTest::qWait(20);
    }
    QToolButton *btn(const char *name) { return tb->findChild<QToolButton *>(QString::fromLatin1(name)); }
    void click(const char *name) { QTest::mouseClick(btn(name), Qt::LeftButton); }
    QAction *menuAction(const char *menu, const QString &text)
    {
        for (QAction *a : tb->findChild<QMenu *>(QString::fromLatin1(menu))->actions()) if (a->text() == text) return a;
        return nullptr;
    }
    void typeText(const QString &s) { QTest::keyClicks(v, s); }
};

class ToolbarTest : public QObject {
    Q_OBJECT
private slots:
    void openStyleMenuUsesPressedTextContrastAtBothScales()
    {
        for (bool dark : {false, true}) for (int px : {14, 32}) {
            TbFx f;
            auto theme = hn::theme::loadTheme("modernist", dark); theme.baseSize = px;
            f.tb->setTheme(theme); f.host.resize(1600, 500);
            QCoreApplication::processEvents();
            auto *button = f.btn("style");
            QVERIFY(button->isVisible());
            QImage open;
            QTimer::singleShot(30, button, [&] { open = button->grab().toImage(); button->menu()->close(); });
            button->showMenu();
            QVERIFY(!open.isNull());
            int ink = 0;
            // Inside the label region, excluding the chevron, outline, and panel background.
            const qreal ratio = open.devicePixelRatio();
            for (int y = qRound(4 * ratio); y < open.height() - qRound(4 * ratio); ++y)
                for (int x = qRound(8 * ratio); x < open.width() - qRound((16 + button->iconSize().width()) * ratio); ++x) {
                    const QColor pixel = open.pixelColor(x, y);
                    if (qAbs(pixel.red() - theme.accentText.red()) + qAbs(pixel.green() - theme.accentText.green())
                        + qAbs(pixel.blue() - theme.accentText.blue()) < 35) ++ink;
                }
            QVERIFY2(ink > 10, qPrintable(QString("Pressed label lacks theme contrast: dark=%1, size=%2").arg(dark).arg(px)));
        }
    }
    void clickableControlsUsePointerAndStylePopupAlignsWithItsTrigger()
    {
        TbFx f;
        for (const char *name : {"style", "bold", "italic", "bullet", "numbered", "checklist", "link", "more"})
            QCOMPARE(f.btn(name)->cursor().shape(), Qt::PointingHandCursor);
        auto *style = f.btn("style");
        auto *menu = style->menu();
        bool observed = false;
        int popupLeft = 0;
        QTimer::singleShot(30, menu, [&] {
            observed = menu->isVisible();
            popupLeft = menu->geometry().left();
            menu->close();
        });
        style->showMenu();
        QVERIFY(observed);
        QCOMPARE(popupLeft, style->mapToGlobal(QPoint(0, style->height())).x());
    }

    void buttonsPreserveSelectionAndFocus()
    {
        TbFx f;
        f.typeText(QStringLiteral("hello world"));
        QTextCursor c(f.v->document());
        c.setPosition(0);
        c.setPosition(5, QTextCursor::KeepAnchor);
        f.v->setTextCursor(c);
        QVERIFY(f.v->hasFocus());
        const QRect geomBefore = f.ed->geometry();
        const QSize viewBefore = f.v->viewport()->size();
        const int tbH = f.tb->height();

        for (const char *name : {"bold", "italic", "bold", "italic", "bullet", "bullet", "numbered", "numbered", "checklist", "checklist"}) {
            f.click(name);
            QCOMPARE(f.v->textCursor().selectionStart(), 0);
            QCOMPARE(f.v->textCursor().selectionEnd(), 5);
            QVERIFY2(f.v->hasFocus(), name);
            QVERIFY2(QApplication::focusWidget() == f.v, name);
        }
        QCOMPARE(f.ed->geometry(), geomBefore);
        QCOMPARE(f.v->viewport()->size(), viewBefore);
        QCOMPARE(f.tb->height(), tbH);
        QCOMPARE(f.tb->height(), FormattingToolbar::kHeight);
        QCOMPARE(QString::fromUtf8(f.ed->toMarkdownBytes()), QStringLiteral("hello world\n") /* all toggled back off */);
    }
    void commandsApplyAndUndo()
    {
        TbFx f;
        f.typeText(QStringLiteral("hello world"));
        f.v->selectAll();
        f.click("bold");
        QVERIFY(f.btn("bold")->isChecked());
        QCOMPARE(QString::fromUtf8(f.ed->toMarkdownBytes()), QStringLiteral("**hello world**\n"));
        f.click("italic");
        QVERIFY(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("***hello world***")));
        f.ed->undo();
        QCOMPARE(QString::fromUtf8(f.ed->toMarkdownBytes()), QStringLiteral("**hello world**\n"));
        f.click("checklist");
        QVERIFY(f.btn("checklist")->isChecked());
        QVERIFY2(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("- [ ] ")), "checklist");
        f.menuAction("styleMenu", QStringLiteral("Heading 2"))->trigger();   // a heading is not a list item
        QVERIFY(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("## ")));
        QVERIFY(f.v->hasFocus());
        f.menuAction("moreMenu", QStringLiteral("Strikethrough"))->trigger();
        QVERIFY(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("~~")));
        f.menuAction("moreMenu", QStringLiteral("Heading 5"))->trigger();
        QVERIFY(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("##### ")));
        f.menuAction("moreMenu", QStringLiteral("Code block"))->trigger();
        QVERIFY(QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QStringLiteral("```")));
        QCOMPARE(f.ed->recorder().unrecorded(), 0);
    }
    void noSelectionSetsTypingFormat()
    {
        TbFx f;
        f.click("bold");
        f.typeText(QStringLiteral("x"));
        f.click("bold");
        f.typeText(QStringLiteral("y"));
        QCOMPARE(QString::fromUtf8(f.ed->toMarkdownBytes()), QStringLiteral("**x**y\n"));
        QVERIFY(f.v->hasFocus());
    }
    void overflowSourceToggleKeepsLayout()
    {
        TbFx f;
        f.typeText(QStringLiteral("abc"));
        const int h = f.tb->height();
        f.menuAction("moreMenu", QStringLiteral("Switch to source mode"))->trigger();
        QCOMPARE(f.ed->mode(), Mode::Source);
        QCOMPARE(f.tb->height(), h);
        QVERIFY(!f.btn("bold")->isEnabled());
        QVERIFY(f.btn("more")->isEnabled());
        QVERIFY(f.ed->sourceEdit()->hasFocus());
        QVERIFY(f.menuAction("moreMenu", QStringLiteral("Switch to visual mode")));
        f.menuAction("moreMenu", QStringLiteral("Switch to visual mode"))->trigger();
        QCOMPARE(f.ed->mode(), Mode::Visual);
        QVERIFY(f.btn("bold")->isEnabled());
    }
    void accessibilityAndIcons()
    {
        TbFx f;
        const auto buttons = f.tb->findChildren<QToolButton *>();
        QCOMPARE(buttons.size(), 8);
        for (auto *b : buttons) {
            QVERIFY2(!b->toolTip().isEmpty(), qPrintable(b->objectName()));
            QVERIFY2(!b->accessibleName().isEmpty(), qPrintable(b->objectName()));
            QVERIFY2(!b->icon().isNull(), qPrintable(b->objectName()));
            QCOMPARE(b->focusPolicy(), Qt::TabFocus);
        }
        QVERIFY(f.btn("bold")->toolTip().contains(QStringLiteral("Ctrl+B")));
        QCOMPARE(f.btn("bold")->accessibleName(), QStringLiteral("Bold"));
    }
    void toolbarMetricsTrackThemeAndReset()
    {
        TbFx f;
        const auto baseline = hn::theme::Theme();
        const QRect baselineBold = f.btn("bold")->geometry();
        const QSize baselineIcon = f.btn("bold")->iconSize();
        const QSize baselineGlyph = f.btn("bold")->icon().actualSize(QSize(128, 128));
        const int baselineFont = f.tb->font().pixelSize();
        const int baselineHeight = f.tb->height();

        auto large = baseline;
        large.baseSize = 32;
        f.host.hide();
        f.tb->setTheme(large);
        f.host.show();
        (void)QTest::qWaitForWindowExposed(&f.host);
        QCoreApplication::processEvents();
        QVERIFY(f.btn("bold")->iconSize().width() > baselineIcon.width());
        const QSize largeGlyph = f.btn("bold")->icon().actualSize(QSize(128, 128));
        QVERIFY(largeGlyph.width() > baselineGlyph.width());
        QCOMPARE(f.tb->font().pixelSize(), 32);
        QVERIFY(f.btn("bold")->width() > baselineBold.width());
        QVERIFY(f.tb->height() > baselineHeight);
        for (auto *button : f.tb->findChildren<QToolButton *>())
            QVERIFY2(f.tb->rect().contains(button->geometry()), qPrintable(button->objectName()));

        f.tb->setTheme(baseline);
        QCOMPARE(f.btn("bold")->iconSize(), baselineIcon);
        QCOMPARE(f.btn("bold")->icon().actualSize(QSize(128, 128)), baselineGlyph);
        QCOMPARE(f.tb->font().pixelSize(), baselineFont);
        QCOMPARE(f.btn("bold")->geometry().size(), baselineBold.size());
        QCOMPARE(f.tb->height(), baselineHeight);
    }
    void formattingMenusHaveVisibleLabelsAtEverydayWidth()
    {
        TbFx f;
        f.host.resize(1000, 600);
        QCoreApplication::processEvents();
        for (const char *name : {"style", "more"}) {
            auto *button = f.btn(name);
            QVERIFY(button->isVisible());
            QVERIFY(!button->text().isEmpty());
            QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
            QVERIFY(button->width() >= button->fontMetrics().horizontalAdvance(button->text()) + button->iconSize().width() + 16);
        }
        QCOMPARE(f.btn("style")->text(), QStringLiteral("Text style"));
        QCOMPARE(f.btn("more")->text(), QStringLiteral("More formatting"));
    }
    void narrowToolbarKeepsEveryActionReachable()
    {
        TbFx f;
        f.lay->removeWidget(f.tb);
        f.tb->setParent(&f.host);
        f.tb->setGeometry(0, 0, 72, f.tb->height());
        QCoreApplication::processEvents();
        auto *more = f.btn("more");
        QVERIFY(more->isVisible());
        QVERIFY(f.tb->rect().contains(more->geometry()));
        const QStringList reachable = {
            QStringLiteral("Bold"), QStringLiteral("Italic"), QStringLiteral("Text style"),
            QStringLiteral("Bulleted list"), QStringLiteral("Numbered list"),
            QStringLiteral("Checklist"), QStringLiteral("Link")};
        for (const QString &label : reachable) {
            bool found = false;
            for (QAction *action : f.tb->moreMenu()->actions())
                if (action->text() == label || (label == QStringLiteral("Text style") && action->menu())) {
                    found = action->isVisible();
                }
            QVERIFY2(found, qPrintable(label));
        }
        for (auto *button : f.tb->findChildren<QToolButton *>())
            if (button->isVisible()) QVERIFY2(f.tb->rect().contains(button->geometry()), qPrintable(button->objectName()));

        auto large = hn::theme::Theme();
        large.baseSize = 32;
        f.tb->setTheme(large);
        f.tb->setGeometry(0, 0, 260, f.tb->height());
        QCoreApplication::processEvents();
        QVERIFY(f.tb->rect().contains(more->geometry()));
        QVERIFY(!f.btn("style")->isVisible());  // large text reserves More; style stays available inside it
        const QList<QPair<QString, QString>> controls = {
            {QStringLiteral("bold"), QStringLiteral("Bold")},
            {QStringLiteral("italic"), QStringLiteral("Italic")},
            {QStringLiteral("style"), QStringLiteral("Text style")},
            {QStringLiteral("bullet"), QStringLiteral("Bulleted list")},
            {QStringLiteral("numbered"), QStringLiteral("Numbered list")},
            {QStringLiteral("checklist"), QStringLiteral("Checklist")},
            {QStringLiteral("link"), QStringLiteral("Link")}};
        for (const auto &entry : controls) {
            auto *button = f.btn(entry.first.toLatin1().constData());
            bool inMenu = false;
            for (QAction *action : f.tb->moreMenu()->actions())
                if (action->text() == entry.second || (entry.second == QStringLiteral("Text style") && action->menu()))
                    inMenu = action->isVisible();
            QVERIFY2(button->isVisible() || inMenu, qPrintable(entry.first));
            if (button->isVisible()) QVERIFY2(f.tb->rect().contains(button->geometry()), qPrintable(entry.first));
        }
    }
    void themeAppliesWithoutMarkupInMarkdown()
    {
        TbFx f;
        f.typeText(QStringLiteral("themed text"));
        const QString before = QString::fromUtf8(f.ed->toMarkdownBytes());
        for (bool dark : {false, true}) {
            const auto t = hn::theme::loadTheme(QStringLiteral("modernist"), dark);
            f.ed->setTheme(t);
            f.tb->setTheme(t);
            QCOMPARE(f.v->document()->defaultFont().pixelSize(), t.baseSize);
            QCOMPARE(f.v->document()->defaultFont().weight(), QFont::Normal);
            QCOMPARE(int(f.v->document()->documentMargin()), t.padding);
            QVERIFY(f.v->styleSheet().contains(hn::theme::surfaces(t).editor.name()));
            QVERIFY(qAbs(f.v->document()->begin().blockFormat().lineHeight() - t.lineHeight * 100) < 0.5);
            QCOMPARE(QString::fromUtf8(f.ed->toMarkdownBytes()), before);   // styling never reaches the file
            f.typeText(QStringLiteral("!"));
            QVERIFY2(!QString::fromUtf8(f.ed->toMarkdownBytes()).contains(QLatin1Char('<')), "no html/markup");
            f.ed->undo();
        }
        QCOMPARE(f.tb->height(), FormattingToolbar::kHeight);
    }
    void unfocusedEditorHasNoCaretTimer()
    {
        TbFx f;
        f.typeText(QStringLiteral("x"));
        QLineEdit other;
        other.show();
        (void)QTest::qWaitForWindowExposed(&other);
        other.activateWindow();
        other.setFocus();
        QTest::qWait(30);
        QVERIFY(!f.v->hasFocus());
        // QWidgetTextControl only runs its blink timer while it has focus; the editor adds no timers of its own.
        QCOMPARE(f.ed->findChildren<QTimer *>().size(), 0);
    }
};

QTEST_MAIN(ToolbarTest)
#include "editor_toolbar_test.moc"
