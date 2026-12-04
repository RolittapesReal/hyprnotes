#include "editor_test_util.h"

#include <QCheckBox>
#include <QDir>
#include <QImage>
#include <QLineEdit>
#include <QLabel>
#include <QProcessEnvironment>
#include <QScrollArea>
#include <QPushButton>
#include <QTextBlock>
#include <QTextFragment>
#include <QScrollBar>
#include "hn/theme/theme.h"

using namespace hntest;

class FindReplaceTest : public QObject {
    Q_OBJECT
private slots:
    void visualLiteralWrappingAndEmptyQuery()
    {
        Fx f("Alpha alpha");
        f.ed.showFind();
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        QVERIFY(query);
        const QByteArray before = f.ed.toMarkdownBytes();
        const int rev = f.ed.revision();
        query->setText("ALPHA");
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("Alpha"));
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("alpha"));
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("Alpha"));
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), rev);
        query->clear();
        QVERIFY(!f.ed.findNext());
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), rev);
    }

    void backwardsWrapAndCaseOption()
    {
        Fx f("HELLO hello");
        f.ed.showFind();
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *matchCase = f.ed.findChild<QCheckBox *>("findMatchCase");
        QVERIFY(query && matchCase);
        query->setText("hello");
        QVERIFY(f.ed.findNext(true));
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("hello"));
        QVERIFY(f.ed.findNext(true));
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("HELLO"));
        matchCase->setChecked(true);
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.v->textCursor().selectedText(), QStringLiteral("hello"));
        QVERIFY(f.ed.findNext());   // the sole case-sensitive result wraps to itself
    }

    void sourceSearchUsesLiteralMarkdown()
    {
        Fx f("**Hello** hello");
        QVERIFY(f.ed.setMode(Mode::Source));
        f.ed.showFind();
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *matchCase = f.ed.findChild<QCheckBox *>("findMatchCase");
        QVERIFY(query && matchCase);
        query->setText("**hello**");
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.ed.sourceEdit()->textCursor().selectedText(), QStringLiteral("**Hello**"));
        matchCase->setChecked(true);
        QVERIFY(!f.ed.findNext());
    }

    void replaceCurrentRevalidatesAndKeepsOneTransaction()
    {
        Fx f("one one");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText("one");
        replacement->setText("two");
        QVERIFY(f.ed.findNext());
        f.v->moveCursor(QTextCursor::End);
        const QByteArray before = f.ed.toMarkdownBytes();
        const int history = f.ed.history().count();
        const int revision = f.ed.revision();
        QVERIFY(!f.ed.replaceCurrent());
        QCOMPARE(f.ed.history().count(), history);
        QCOMPARE(f.ed.revision(), revision);
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QVERIFY(f.v->textCursor().selectedText().isEmpty());
        QVERIFY(f.ed.findNext());
        query->setText("different");
        const QTextCursor selection = f.v->textCursor();
        QVERIFY(!f.ed.replaceCurrent());
        QCOMPARE(f.v->textCursor().selectionStart(), selection.selectionStart());
        QCOMPARE(f.v->textCursor().selectionEnd(), selection.selectionEnd());
    }

    void changingCaseInvalidatesAFormerMatchWithoutMovingIt()
    {
        Fx f("One");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        auto *matchCase = f.ed.findChild<QCheckBox *>("findMatchCase");
        QVERIFY(query && replacement && matchCase);
        query->setText("one");
        replacement->setText("two");
        QVERIFY(f.ed.findNext());
        const QTextCursor selection = f.v->textCursor();
        const QByteArray before = f.ed.toMarkdownBytes();
        const int revision = f.ed.revision();
        const int history = f.ed.history().count();
        matchCase->setChecked(true);
        QVERIFY(!f.ed.replaceCurrent());
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), revision);
        QCOMPARE(f.ed.history().count(), history);
        QCOMPARE(f.v->textCursor().selectionStart(), selection.selectionStart());
        QCOMPARE(f.v->textCursor().selectionEnd(), selection.selectionEnd());
    }

    void replaceAllUsesOriginalMatchesAndOneUndo()
    {
        Fx f("cat cat");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText("cat");
        replacement->setText("catcat");
        QCOMPARE(f.ed.replaceAll(), 2);
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("catcat catcat\n"));
        QCOMPARE(f.ed.history().count(), 1);
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("cat cat\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("catcat catcat\n"));
    }

    void sourceReplaceUndoRedoRetainsNewlineAndBom()
    {
        Fx f(QByteArray("\xEF\xBB\xBF" "alpha\r\nbeta\r\n"));
        QVERIFY(f.ed.setMode(Mode::Source));
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText("alpha");
        replacement->setText("omega");
        QCOMPARE(f.ed.replaceAll(), 1);
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("\xEF\xBB\xBF" "omega\r\nbeta\r\n"));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("\xEF\xBB\xBF" "alpha\r\nbeta\r\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("\xEF\xBB\xBF" "omega\r\nbeta\r\n"));
    }

    void visualReplacementInheritsMatchStartFormatAndLinkTarget()
    {
        Fx f("plain **bold** [alpha](https://example.test)\n");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText("bold");
        replacement->setText("joined");
        QVERIFY(f.ed.findNext());
        QVERIFY(f.ed.replaceCurrent());
        QVERIFY(f.ed.toMarkdownBytes().contains("**joined**"));
        const QByteArray beforeLink = f.ed.toMarkdownBytes();
        query->setText("alpha");
        replacement->setText("label");
        QVERIFY(f.ed.findNext());
        QVERIFY(f.ed.replaceCurrent());
        const QByteArray afterLink = f.ed.toMarkdownBytes();
        QVERIFY(afterLink.contains("[label](https://example.test)"));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), beforeLink);
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), afterLink);
    }

    void replacementAcrossFormatsUsesTheStartingFormat()
    {
        Fx f("**bold** plain\n");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText("bold plain");
        replacement->setText("joined");
        QVERIFY(f.ed.findNext());
        QVERIFY(f.ed.replaceCurrent());
        const QByteArray after = f.ed.toMarkdownBytes();
        QVERIFY(after.contains("**joined**"));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("**bold** plain\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), after);
    }

    void unicodeQueryAndReplacement()
    {
        Fx f("naïve 🦊 naïve\n");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        query->setText(QStringLiteral("naïve"));
        replacement->setText(QStringLiteral("東京"));
        QCOMPARE(f.ed.replaceAll(), 2);
        const QByteArray after = f.ed.toMarkdownBytes();
        QVERIFY(after.contains(QStringLiteral("東京 🦊 東京\n").toUtf8()));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("naïve 🦊 naïve\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), after);
    }

    void emptyAndNoMatchReplacementDoNothing()
    {
        Fx f("keep");
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *replacement = f.ed.findChild<QLineEdit *>("findReplacement");
        QVERIFY(query && replacement);
        const int revision = f.ed.revision();
        const QByteArray before = f.ed.toMarkdownBytes();
        QCOMPARE(f.ed.replaceAll(), 0);
        query->setText("missing");
        QCOMPARE(f.ed.replaceAll(), 0);
        QVERIFY(!f.ed.findNext());
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), revision);
        QCOMPARE(f.ed.history().count(), 0);
    }

    void invalidUtf8AllowsFindButRefusesReplacement()
    {
        Fx f(QByteArray("bad\xFF text", 9));
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        QVERIFY(query);
        query->setText("text");
        QVERIFY(f.ed.findNext());
        const int history = f.ed.history().count();
        QVERIFY(!f.ed.replaceCurrent());
        QCOMPARE(f.ed.replaceAll(), 0);
        QCOMPARE(f.ed.history().count(), history);
        QVERIFY(f.ed.isReadOnly());
    }

    void widgetReadonlyDisablesAndRefusesReplacement()
    {
        Fx f("one");
        f.ed.visualEdit()->setReadOnly(true);
        f.ed.showFind(true);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        QPushButton *replaceAll = nullptr;
        for (auto *button : f.ed.findChildren<QPushButton *>())
            if (button->accessibleName() == QStringLiteral("Replace all matches")) replaceAll = button;
        QVERIFY(query && replaceAll);
        QVERIFY(!replaceAll->isEnabled());
        query->setText("one");
        QVERIFY(f.ed.findNext());
        QVERIFY(f.ed.replaceAll() == 0);
        QVERIFY(f.ed.toMarkdownBytes() == QByteArray("one"));
    }

    void visibleBarRebindsAfterModeSwitchAndLoad()
    {
        Fx f("visual");
        f.ed.showFind();
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        auto *mode = f.ed.findChild<QLabel *>("findMode");
        QVERIFY(query && mode);
        QVERIFY(f.ed.setMode(Mode::Source));
        QCOMPARE(mode->text(), QStringLiteral("Source"));
        query->setText("visual");
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.ed.sourceEdit()->textCursor().selectedText(), QStringLiteral("visual"));
        f.ed.load("source-again");
        QCOMPARE(mode->text(), QStringLiteral("Visual"));
        query->setText("again");
        QVERIFY(f.ed.findNext());
        QCOMPARE(f.ed.visualEdit()->textCursor().selectedText(), QStringLiteral("again"));
    }

    void narrowAndLargeThemeKeepControlsInsideBar_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("fontSize");
        QTest::addColumn<bool>("dark");
        QTest::newRow("sticky-compact-light") << 260 << 180 << 32 << false;
        QTest::newRow("sticky-compact-dark") << 260 << 180 << 32 << true;
        QTest::newRow("editor-normal-light") << 640 << 480 << 14 << false;
        QTest::newRow("editor-normal-dark") << 640 << 480 << 14 << true;
    }

    void narrowAndLargeThemeKeepControlsInsideBar()
    {
        QFETCH(int, width);
        QFETCH(int, height);
        QFETCH(int, fontSize);
        QFETCH(bool, dark);
        Fx f("searchable note");
        auto theme = hn::theme::loadTheme(QStringLiteral("modernist"), dark);
        theme.baseSize = fontSize;
        hn::theme::applyTheme(theme);
        f.ed.setTheme(theme);
        f.ed.resize(width, height);
        f.ed.showFind(true);
        QCoreApplication::processEvents();
        QWidget *bar = f.ed.findChild<QWidget *>("findBar");
        auto *scroll = f.ed.findChild<QScrollArea *>("findScroll");
        QVERIFY(bar && bar->isVisible());
        QVERIFY(scroll);
        QCOMPARE(f.ed.width(), width);
        QCOMPARE(f.ed.height(), height);
        QVERIFY(bar->height() < height);
        for (auto *control : bar->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (!control->isVisible()) continue;
            QVERIFY(control->geometry().left() >= 0);
            QVERIFY(control->geometry().right() < bar->width());
            QVERIFY(control->geometry().top() >= 0);
            QVERIFY(control->geometry().bottom() < bar->height());
        }
        if (width < 300) QVERIFY(scroll->verticalScrollBar()->maximum() > 0);
        else {
            QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
            for (auto *button : bar->findChildren<QPushButton *>()) QVERIFY(button->isVisible());
        }
        const QString out = QProcessEnvironment::systemEnvironment().value(QStringLiteral("HN_SCREENSHOT_DIR"));
        if (!out.isEmpty()) {
            QDir().mkpath(out);
            QVERIFY(f.ed.grab().save(QDir(out).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".png")));
        }
    }

    void escapeClosesBarAndReturnsEditorFocus()
    {
        Fx f("find me");
        f.ed.showFind();
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        QVERIFY(query);
        QTest::keyClick(query, Qt::Key_Escape);
        QVERIFY(!f.ed.findChild<QWidget *>("findBar")->isVisible());
        QCOMPARE(QApplication::focusWidget(), f.ed.activeEdit());
    }

    void escapeClosesFromEveryKeyboardControl_data()
    {
        QTest::addColumn<QString>("control");
        QTest::newRow("match-case") << QStringLiteral("case");
        QTest::newRow("previous-button") << QStringLiteral("previous");
        QTest::newRow("replace-button") << QStringLiteral("replace");
        QTest::newRow("scroll-area") << QStringLiteral("scroll");
    }

    void escapeClosesFromEveryKeyboardControl()
    {
        QFETCH(QString, control);
        Fx f("escape leaves note unchanged");
        f.ed.showFind(true);
        QWidget *target = nullptr;
        auto *scroll = f.ed.findChild<QScrollArea *>("findScroll");
        if (control == "case") target = f.ed.findChild<QCheckBox *>("findMatchCase");
        else if (control == "scroll") target = scroll;
        else {
            for (auto *button : f.ed.findChildren<QPushButton *>()) {
                const QString name = button->accessibleName();
                if ((control == "previous" && name == "Previous match")
                    || (control == "replace" && name == "Replace current match")) target = button;
            }
        }
        QVERIFY(target);
        if (scroll && target != scroll) scroll->ensureWidgetVisible(target);
        target->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        QCOMPARE(QApplication::focusWidget(), target);
        const QByteArray before = f.ed.toMarkdownBytes();
        const int revision = f.ed.revision();
        QTest::keyClick(target, Qt::Key_Escape);
        QVERIFY(!f.ed.findChild<QWidget *>("findBar")->isVisible());
        QCOMPARE(QApplication::focusWidget(), f.ed.activeEdit());
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), revision);
    }

    void editorEscapeSurvivesLinkHookTeardown()
    {
        Fx f("find remains active");
        f.ed.showFind();
        f.ed.setWikiLinksEnabled(true);
        f.ed.setWikiLinksEnabled(false);
        auto *query = f.ed.findChild<QLineEdit *>("findQuery");
        QVERIFY(query);
        query->setText("find");
        QVERIFY(f.ed.findNext());
        const QByteArray before = f.ed.toMarkdownBytes();
        const int revision = f.ed.revision();
        f.ed.activeEdit()->setFocus();
        QCoreApplication::processEvents();
        QTest::keyClick(f.ed.activeEdit(), Qt::Key_Escape);
        QVERIFY(!f.ed.findChild<QWidget *>("findBar")->isVisible());
        QCOMPARE(f.ed.toMarkdownBytes(), before);
        QCOMPARE(f.ed.revision(), revision);
    }
};

QTEST_MAIN(FindReplaceTest)
#include "editor_find_replace_test.moc"
