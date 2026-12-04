#include "editor_test_util.h"

#include <QPushButton>
#include <QLabel>
#include <QToolButton>
#include <QScrollBar>
#include <QDir>
#include <QAbstractTextDocumentLayout>
#include "hn/editor/formatting_toolbar.h"

using namespace hntest;
using hn::theme::SmartMode;
using hn::theme::SmartFormatting;

namespace {
SmartFormatting options(SmartMode mode)
{
    SmartFormatting s;
    s.mode = mode;
    return s;
}

QPushButton *feedbackButton(NoteEditor &ed, const char *name)
{
    return ed.findChild<QPushButton *>(QString::fromLatin1(name));
}
}

class EditorSmartFormattingTest : public QObject {
    Q_OBJECT
private slots:
    void typingArmsOneFormattingStepAndKeepsCursor()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        const int cursor = f.v->textCursor().position();
        const QString wording = f.plain();
        const QString before = f.md();
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(f.v));
        QCOMPARE(f.plain(), wording);
        QCOMPARE(f.v->textCursor().position(), cursor);
        const QString after = f.md();
        QVERIFY2(after != before, qPrintable(after));
        QVERIFY(f.ed.canUndo());
        QVERIFY(f.ed.undo());
        QCOMPARE(f.plain(), wording);
        QCOMPARE(f.md(), before);
        QVERIFY(f.ed.redo());
        QCOMPARE(f.plain(), wording);
        QCOMPARE(f.md(), after);
        QVERIFY(f.ed.recorder().unrecorded() == 0);
    }

    void openingPastingImeAndSelectionDoNotArm()
    {
        Fx loaded(QByteArray("Tasks:\nCall\nEmail"));
        loaded.ed.setSmartFormatting(options(SmartMode::Basic));
        const QByteArray loadedBefore = loaded.ed.toMarkdownBytes();
        const int loadedRevision = loaded.ed.revision();
        const bool loadedModified = loaded.ed.isModified();
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(loaded.ed, "smartKeepButton"));
        QCOMPARE(loaded.ed.toMarkdownBytes(), loadedBefore);
        QCOMPARE(loaded.ed.revision(), loadedRevision);
        QCOMPARE(loaded.ed.isModified(), loadedModified);

        Fx pasted;
        pasted.ed.setSmartFormatting(options(SmartMode::Basic));
        QApplication::clipboard()->setText(QStringLiteral("Tasks:\nCall\nEmail"));
        pasted.key(Qt::Key_V, Qt::ControlModifier);
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(pasted.ed, "smartKeepButton"));

        Fx ime;
        ime.ed.setSmartFormatting(options(SmartMode::Basic));
        ime.commit(QStringLiteral("Tasks:\nCall\nEmail"));
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(ime.ed, "smartKeepButton"));

        Fx selected;
        selected.ed.setSmartFormatting(options(SmartMode::Basic));
        selected.text(QStringLiteral("Tasks:\nCall\nEmail"));
        selected.select(0, 2);
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(selected.ed, "smartKeepButton"));
    }

    void sourceFindAndDisabledModeRemainLiteral()
    {
        Fx source;
        source.ed.setSmartFormatting(options(SmartMode::Basic));
        QVERIFY(source.ed.setMode(Mode::Source));
        source.text(QStringLiteral("Tasks:\nCall\nEmail"));
        const QString sourceBefore = source.ed.sourceEdit()->toPlainText();
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(source.ed, "smartKeepButton"));
        QCOMPARE(source.ed.sourceEdit()->toPlainText(), sourceBefore);
        QVERIFY(source.ed.setMode(Mode::Visual));

        Fx find;
        find.ed.setSmartFormatting(options(SmartMode::Basic));
        find.ed.showFind();
        find.text(QStringLiteral("Tasks:\nCall\nEmail"));
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(find.ed, "smartKeepButton"));

        Fx disabled;
        disabled.text(QStringLiteral("Tasks:\nCall\nEmail"));
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(disabled.ed, "smartKeepButton"));
    }

    void keepAndTargetedUndoPreserveLaterTyping()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        auto *keep = feedbackButton(f.ed, "smartKeepButton");
        QVERIFY(keep);
        keep->click();
        QVERIFY(!feedbackButton(f.ed, "smartKeepButton"));

        Fx g;
        g.ed.setSmartFormatting(options(SmartMode::Basic));
        g.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(g.ed, "smartUndoButton"), 4000);
        const QString afterAuto = g.plain();
        QTextCursor cursor(g.v->document());
        cursor.movePosition(QTextCursor::End);
        g.v->setTextCursor(cursor);
        g.key(Qt::Key_Return);
        g.key(Qt::Key_Return); // leave the generated list before making unrelated text
        g.text(QStringLiteral("Later note"));
        const QString beforeFeedbackUndo = g.plain();
        auto *undo = feedbackButton(g.ed, "smartUndoButton");
        QVERIFY(undo);
        undo->click();
        QCOMPARE(g.plain(), beforeFeedbackUndo);
        QVERIFY(g.v->extraSelections().isEmpty());
        QVERIFY(!g.v->document()->findBlockByNumber(1).textList());
        QVERIFY(!g.v->document()->findBlockByNumber(2).textList());
        QVERIFY(g.plain().startsWith(afterAuto));
        QVERIFY(g.md().contains(QStringLiteral("Later note")));
        QVERIFY(g.ed.canUndo());
    }

    void targetedUndoRefusesOverlappingManualCorrection()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        QSignalSpy feedback(&f.ed, &NoteEditor::smartFormattingFeedback);
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
        QTextBlock firstTask = f.v->document()->findBlockByNumber(1);
        QTextCursor edit(f.v->document());
        edit.setPosition(firstTask.position() + firstTask.text().size() - 1);
        edit.setPosition(firstTask.position() + firstTask.text().size(), QTextCursor::KeepAnchor);
        f.v->setTextCursor(edit);
        f.text(QStringLiteral("X"));
        const QString corrected = f.plain();
        auto *undo = feedbackButton(f.ed, "smartUndoButton");
        QVERIFY(undo && undo->isEnabled());
        undo->click();
        QVERIFY(!undo->isEnabled());
        QVERIFY(f.ed.findChild<QLabel *>(QStringLiteral("smartFormattingMessage"))->text().contains(QStringLiteral("changed later")));
        QCOMPARE(f.plain(), corrected);
        QVERIFY(f.v->document()->findBlockByNumber(1).textList());
        QCOMPARE(feedback.count(), 0);
    }

    void basicNestingFollowsTypedIndentationAndUndoesExactly()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Items:\nFirst\n  Child\nSecond"));
        const QString before = f.md();
        const QString wording = f.plain();
        const int cursor = f.v->textCursor().position();
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        const QTextBlock first = f.v->document()->findBlockByNumber(1);
        const QTextBlock child = f.v->document()->findBlockByNumber(2);
        const QTextBlock second = f.v->document()->findBlockByNumber(3);
        QVERIFY(first.textList());
        QVERIFY(child.textList());
        QVERIFY(second.textList());
        QVERIFY(child.textList()->format().indent() > first.textList()->format().indent());
        QCOMPARE(second.textList()->format().indent(), first.textList()->format().indent());
        QCOMPARE(f.plain(), wording);
        QCOMPARE(f.v->textCursor().position(), cursor);
        QVERIFY(f.ed.undo());
        QCOMPARE(f.md(), before);
        QVERIFY(!f.v->document()->findBlockByNumber(1).textList());
        QVERIFY(!f.v->document()->findBlockByNumber(2).textList());
        QVERIFY(!f.v->document()->findBlockByNumber(3).textList());
        QVERIFY(f.ed.redo());
        QVERIFY(f.v->document()->findBlockByNumber(2).textList()->format().indent() >
                f.v->document()->findBlockByNumber(1).textList()->format().indent());
    }

    void switchingToSourceCancelsPendingFeedback()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
        QVERIFY(f.ed.setMode(Mode::Source));
        QVERIFY(!feedbackButton(f.ed, "smartUndoButton"));
        QVERIFY(!feedbackButton(f.ed, "smartKeepButton"));
    }

    void unavailableEditorRefusesFeedbackUndoWithoutChangingHistory()
    {
        for (const bool readOnly : {false, true}) {
            Fx f;
            f.ed.setSmartFormatting(options(SmartMode::Basic));
            QSignalSpy feedback(&f.ed, &NoteEditor::smartFormattingFeedback);
            f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
            QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
            const int historyCount = f.ed.history().count();
            const int historyPosition = f.ed.history().position();
            const QString text = f.plain();
            const int revision = f.ed.revision();
            if (readOnly) f.v->setReadOnly(true);
            else f.v->setEnabled(false);
            QPointer<QPushButton> undo = feedbackButton(f.ed, "smartUndoButton");
            QVERIFY(undo);
            undo->click();
            QVERIFY(undo);
            QVERIFY(!undo->isEnabled());
            QCOMPARE(f.plain(), text);
            QCOMPARE(f.ed.history().count(), historyCount);
            QCOMPARE(f.ed.history().position(), historyPosition);
            QCOMPARE(f.ed.revision(), revision);
            QVERIFY(f.v->document()->findBlockByNumber(1).textList());
            QCOMPARE(feedback.count(), 0);
        }
    }

    void ignoredHintCanBeReplacedByANewCue()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        QSignalSpy feedback(&f.ed, &NoteEditor::smartFormattingFeedback);
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartDismissButton"), 4000);
        QCOMPARE(f.ed.findChild<QLabel *>(QStringLiteral("smartFormattingMessage"))->text(), QStringLiteral("Applied a checklist"));
        f.key(Qt::Key_Return);
        f.key(Qt::Key_Return);
        f.text(QStringLiteral("Items:\nApples\nBread"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartDismissButton"), 4000);
        QTRY_COMPARE(f.ed.findChild<QLabel *>(QStringLiteral("smartFormattingMessage"))->text(), QStringLiteral("Applied a bulleted list"));
        QCOMPARE(feedback.count(), 0); // replacing an ignored hint is neutral
        QVERIFY(f.v->document()->findBlockByNumber(5).textList());
    }

    void targetedUndoSuppressesUnchangedPassage()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Overview:\nScope\nOwner"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 2);
        auto *undo = feedbackButton(f.ed, "smartUndoButton");
        undo->click();
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 0);
        f.moveEnd();
        f.key(Qt::Key_Return);
        f.text(QStringLiteral("More detail"));
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(f.ed, "smartUndoButton"));
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 0);
    }

    void ordinaryUndoAlsoSuppressesTheUnchangedAutomaticPassage_data()
    {
        QTest::addColumn<QString>("feedbackAction");
        QTest::newRow("visible") << QString();
        QTest::newRow("dismissed") << QStringLiteral("smartDismissButton");
        QTest::newRow("kept") << QStringLiteral("smartKeepButton");
    }

    void ordinaryUndoAlsoSuppressesTheUnchangedAutomaticPassage()
    {
        QFETCH(QString, feedbackAction);
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Overview:\nScope\nOwner"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
        if (!feedbackAction.isEmpty()) feedbackButton(f.ed, feedbackAction.toLatin1().constData())->click();
        QVERIFY(f.ed.undo());
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 0);
        QVERIFY(!feedbackButton(f.ed, "smartUndoButton"));
        f.moveEnd();
        f.key(Qt::Key_Return);
        f.text(QStringLiteral("More detail"));
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(f.ed, "smartUndoButton"));
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 0);
    }

    void feedbackFinishesBeforeObserversCanDisableFormatting()
    {
        for (const char *action : {"smartKeepButton", "smartUndoButton"}) {
            Fx f;
            f.ed.setSmartFormatting(options(SmartMode::Personalized));
            connect(&f.ed, &NoteEditor::smartFormattingFeedback, &f.ed, [&f] {
                f.ed.setSmartFormatting(options(SmartMode::Off));
            });
            f.text(QStringLiteral("Overview:\nScope\nOwner"));
            QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, action), 4000);
            auto *button = feedbackButton(f.ed, action);
            button->setFocus();
            QTest::keyClick(button, Qt::Key_Space);
            QVERIFY(!feedbackButton(f.ed, action));
            QCOMPARE(QApplication::focusWidget(), static_cast<QWidget *>(f.v));
        }
    }

    void focusLossCancelsIdleFormattingEvenAfterFocusReturns()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Overview:\nScope\nOwner"));
        f.v->clearFocus();
        f.v->setFocus();
        QTest::qWait(2200);
        QVERIFY(!feedbackButton(f.ed, "smartUndoButton"));
        QCOMPARE(f.v->document()->begin().blockFormat().headingLevel(), 0);
    }

    void basicFeedbackDoesNotTrainAndDismissIsNeutral()
    {
        Fx f;
        SmartFormatting basic = options(SmartMode::Basic);
        QSignalSpy feedback(&f.ed, &NoteEditor::smartFormattingFeedback);
        f.ed.setSmartFormatting(basic);
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        feedbackButton(f.ed, "smartKeepButton")->click();
        QCOMPARE(feedback.count(), 1);
        const QList<QVariant> args = feedback.takeFirst();
        QCOMPARE(args.size(), 5);
        QCOMPARE(qvariant_cast<hn::theme::SmartFeedback>(args.at(2)), hn::theme::SmartFeedback::Keep);
        QCOMPARE(qvariant_cast<SmartMode>(args.at(3)), basic.mode);

        Fx dismissed;
        dismissed.ed.setSmartFormatting(options(SmartMode::Basic));
        QSignalSpy ignored(&dismissed.ed, &NoteEditor::smartFormattingFeedback);
        dismissed.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(dismissed.ed, "smartDismissButton"), 4000);
        feedbackButton(dismissed.ed, "smartDismissButton")->click();
        QCOMPARE(ignored.count(), 0);
    }

    void onlyExplicitUserFormattingIsRecorded()
    {
        Fx keyboard;
        keyboard.ed.setSmartFormatting(options(SmartMode::Personalized));
        QSignalSpy manual(&keyboard.ed, &NoteEditor::smartFormattingFeedback);
        keyboard.text(QStringLiteral("write this"));
        keyboard.select(0, 10);
        keyboard.key(Qt::Key_B, Qt::ControlModifier);
        QCOMPARE(manual.count(), 1);
        const auto args = manual.takeFirst();
        QCOMPARE(qvariant_cast<hn::theme::SmartFeedback>(args.at(2)), hn::theme::SmartFeedback::Manual);
        QCOMPARE(qvariant_cast<SmartMode>(args.at(3)), SmartMode::Personalized);

        Fx programmatic;
        programmatic.ed.setSmartFormatting(options(SmartMode::Personalized));
        QSignalSpy pluginCall(&programmatic.ed, &NoteEditor::smartFormattingFeedback);
        programmatic.text(QStringLiteral("write this"));
        programmatic.select(0, 10);
        programmatic.ed.toggleInline(InlineStyle::Bold); // ordinary editor/plugin command is not explicit user intent
        QCOMPARE(pluginCall.count(), 0);

        Fx toolbarFx;
        toolbarFx.ed.setSmartFormatting(options(SmartMode::Personalized));
        QSignalSpy toolbarManual(&toolbarFx.ed, &NoteEditor::smartFormattingFeedback);
        toolbarFx.text(QStringLiteral("toolbar style"));
        toolbarFx.select(0, 13);
        FormattingToolbar toolbar(&toolbarFx.ed);
        toolbar.show();
        auto *bold = toolbar.findChild<QToolButton *>(QStringLiteral("bold"));
        QVERIFY(bold);
        QTest::mouseClick(bold, Qt::LeftButton);
        QCOMPARE(toolbarManual.count(), 1);
        QCOMPARE(qvariant_cast<hn::theme::SmartFeedback>(toolbarManual.takeFirst().at(2)), hn::theme::SmartFeedback::Manual);
    }

    void feedbackSitsBelowPassageAndHighlightIsPresentationOnly_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void feedbackSitsBelowPassageAndHighlightIsPresentationOnly()
    {
        QFETCH(bool, dark);
        Fx f;
        f.ed.setTheme(hn::theme::loadTheme(QString(), dark));
        const int unrecordedBefore = f.ed.recorder().unrecorded();
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        auto *bar = f.ed.findChild<QWidget *>("smartFormattingFeedback");
        QVERIFY(bar);
        QTextCursor end(f.v->document()->lastBlock());
        end.movePosition(QTextCursor::EndOfBlock);
        const QRect last = f.v->cursorRect(end).translated(f.v->viewport()->mapTo(&f.ed, QPoint()));
        QTRY_VERIFY(bar->geometry().top() >= last.bottom());
        QVERIFY(bar->geometry().top() <= last.bottom() + 12);
        QVERIFY(bar->width() < f.ed.width() / 2);
        const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(f.ed.grab().save(screenshots + (dark ? "/feedback-local-dark.png" : "/feedback-local-light.png")));
        }
        const auto selected = f.v->extraSelections();
        QVERIFY(!selected.isEmpty());
        QVERIFY(selected.first().format.background().color().alpha() > 0);
        const QByteArray bytes = f.ed.toMarkdownBytes();
        const int revision = f.ed.revision();
        const int position = f.ed.history().position();
        feedbackButton(f.ed, "smartKeepButton")->click();
        QVERIFY(f.v->extraSelections().isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), bytes);
        QCOMPARE(f.ed.revision(), revision);
        QCOMPARE(f.ed.history().position(), position);
        QCOMPARE(f.ed.recorder().unrecorded(), unrecordedBefore);
    }

    void localHighlightClearsOnDismissDisableAndSourceSwitch()
    {
        for (int action = 0; action < 3; ++action) {
            Fx f;
            f.ed.setSmartFormatting(options(SmartMode::Basic));
            f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
            QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
            QVERIFY(!f.v->extraSelections().isEmpty());
            const QByteArray bytes = f.ed.toMarkdownBytes();
            const int revision = f.ed.revision();
            if (action == 0) feedbackButton(f.ed, "smartDismissButton")->click();
            else if (action == 1) f.ed.setSmartFormatting(options(SmartMode::Off));
            else QVERIFY(f.ed.setMode(Mode::Source));
            QVERIFY(f.v->extraSelections().isEmpty());
            if (action != 2) {
                QCOMPARE(f.ed.toMarkdownBytes(), bytes);
                QCOMPARE(f.ed.revision(), revision);
            }
            QCOMPARE(f.ed.recorder().unrecorded(), 0);
        }
    }

    void feedbackFollowsScrollAndDoesNotCoverLaterText()
    {
        QByteArray initial;
        for (int n = 0; n < 40; ++n) initial += "Existing paragraph.\n\n";
        Fx f(initial);
        f.moveEnd();
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("\nTasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        auto *bar = f.ed.findChild<QWidget *>("smartFormattingFeedback");
        QVERIFY(bar);
        f.v->verticalScrollBar()->setValue(0);
        QTRY_VERIFY(!bar->isVisible());
        f.v->verticalScrollBar()->setValue(f.v->verticalScrollBar()->maximum());
        QTRY_VERIFY(bar->isVisible());
        const QString before = f.plain();
        f.moveEnd();
        f.key(Qt::Key_Return); f.key(Qt::Key_Return);
        f.text(QStringLiteral("Later unrelated paragraph."));
        QTRY_VERIFY(bar->property("smartFeedbackDocked").toBool());
        const QRect view(f.v->viewport()->mapTo(&f.ed, QPoint()), f.v->viewport()->size());
        QVERIFY(bar->geometry().top() >= view.bottom());
        QVERIFY(f.plain().startsWith(before));
        QCOMPARE(f.ed.recorder().unrecorded(), 0);
    }

    void feedbackMovesAsideWhenAnExistingEmptyParagraphGetsText_data()
    {
        QTest::addColumn<int>("enters");
        QTest::newRow("continued-checklist") << 1;
        QTest::newRow("separate-paragraph") << 2;
    }

    void feedbackMovesAsideWhenAnExistingEmptyParagraphGetsText()
    {
        QFETCH(int, enters);
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartUndoButton"), 4000);
        auto *bar = f.ed.findChild<QWidget *>("smartFormattingFeedback");
        QVERIFY(bar);
        QVERIFY(!bar->property("smartFeedbackDocked").toBool());
        for (int n = 0; n < enters; ++n) {
            f.key(Qt::Key_Return);
            QTest::qWait(50); // Settle each empty block before typing into it.
        }
        const QSizeF emptySize = f.v->document()->documentLayout()->documentSize();
        f.text(QStringLiteral("Later note"));
        QCOMPARE(f.v->document()->documentLayout()->documentSize(), emptySize);
        QTRY_VERIFY(bar->property("smartFeedbackDocked").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!bar->geometry().intersects(
            f.v->cursorRect().translated(f.v->viewport()->mapTo(&f.ed, QPoint()))), 500);
        const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(f.ed.grab().save(screenshots + QString("/settled-later-text-%1.png").arg(enters)));
        }
        const QString beforeUndo = f.plain();
        feedbackButton(f.ed, "smartUndoButton")->click();
        QCOMPARE(f.plain(), beforeUndo);
        QVERIFY(f.md().contains(QStringLiteral("Later note")));
        if (enters == 1) {
            // A new member changes the generated list's topology; preserve the
            // entire list and explain refusal rather than undo through later work.
            QVERIFY(f.v->document()->findBlockByNumber(1).textList());
            QVERIFY(!feedbackButton(f.ed, "smartUndoButton")->isEnabled());
        } else {
            QVERIFY(!f.v->document()->findBlockByNumber(1).textList());
            QVERIFY(f.v->extraSelections().isEmpty());
        }
        QCOMPARE(f.ed.recorder().unrecorded(), 0);
    }

    void feedbackHasKeyboardEntryWithoutTakingListTab()
    {
        Fx f;
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        const QByteArray bytes = f.ed.toMarkdownBytes();
        const int revision = f.ed.revision();
        const int position = f.v->textCursor().position();
        const int anchor = f.v->textCursor().anchor();
        auto *keep = feedbackButton(f.ed, "smartKeepButton");
        auto *undo = feedbackButton(f.ed, "smartUndoButton");
        auto *dismiss = feedbackButton(f.ed, "smartDismissButton");
        f.key(Qt::Key_F6);
        QTRY_VERIFY(keep->hasFocus());
        QTest::keyClick(keep, Qt::Key_Tab);
        QVERIFY(undo->hasFocus());
        QTest::keyClick(undo, Qt::Key_Tab);
        QVERIFY(dismiss->hasFocus());
        QTest::keyClick(dismiss, Qt::Key_Tab);
        QVERIFY(keep->hasFocus());
        QTest::keyClick(keep, Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY(dismiss->hasFocus());
        QTest::keyClick(dismiss, Qt::Key_Escape);
        QVERIFY(f.v->hasFocus());
        QCOMPARE(f.ed.toMarkdownBytes(), bytes);
        QCOMPARE(f.ed.revision(), revision);
        QCOMPARE(f.v->textCursor().position(), position);
        QCOMPARE(f.v->textCursor().anchor(), anchor);
        f.key(Qt::Key_F6);
        QTRY_VERIFY(keep->hasFocus());
        QTest::keyClick(keep, Qt::Key_Space);
        QVERIFY(f.v->hasFocus());
        QVERIFY(!feedbackButton(f.ed, "smartKeepButton"));
        const int indent = f.v->textCursor().block().textList()->format().indent();
        f.key(Qt::Key_Tab);
        QVERIFY(f.v->textCursor().block().textList()->format().indent() > indent);
    }

    void feedbackFitsCompactLargeTextAndKeepsKeyboardAccess()
    {
        Fx f;
        hn::theme::Theme theme;
        theme.baseSize = 32;
        theme.fontFamily = QApplication::font().family();
        theme.surface = QColor(Qt::white);
        theme.text = QColor(Qt::black);
        f.ed.setTheme(theme);
        f.ed.resize(260, 180);
        f.ed.setSmartFormatting(options(SmartMode::Basic));
        f.text(QStringLiteral("Tasks:\nCall the dentist\nEmail Sam"));
        QTRY_VERIFY_WITH_TIMEOUT(feedbackButton(f.ed, "smartKeepButton"), 4000);
        QCOMPARE(f.ed.size(), QSize(260, 180));
        QWidget *bar = f.ed.findChild<QWidget *>(QStringLiteral("smartFormattingFeedback"));
        QVERIFY(bar);
        QVERIFY(bar->isVisible());
        const QRect editorRect(QPoint(0, 0), f.ed.size());
        QVERIFY(editorRect.contains(bar->geometry()));
        auto *dismiss = feedbackButton(f.ed, "smartDismissButton");
        QVERIFY(dismiss);
        QCOMPARE(dismiss->accessibleName(), QStringLiteral("Dismiss"));
        auto *keep = feedbackButton(f.ed, "smartKeepButton");
        auto *undo = feedbackButton(f.ed, "smartUndoButton");
        QVERIFY(undo);
        for (QWidget *button : {static_cast<QWidget *>(keep), static_cast<QWidget *>(undo), static_cast<QWidget *>(dismiss)})
            QVERIFY(bar->rect().contains(button->geometry()));
        keep->setFocus();
        QTest::keyClick(keep, Qt::Key_Space);
        QVERIFY(!feedbackButton(f.ed, "smartKeepButton"));
    }
};

QTEST_MAIN(EditorSmartFormattingTest)
#include "editor_smart_formatting_test.moc"
