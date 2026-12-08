#include "app_test_util.h"
#include "hn/core/markdown_codec.h"
#include <QClipboard>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QTextBlock>
#include <QTextCursor>
#include <QPushButton>
#include "status_strip.h"

using namespace apptest;
using hn::editor::Mode;

static bool sameMarkdownSemantics(const QByteArray &expected, const QByteArray &actual)
{
    return hn::core::semanticTokens(QString::fromUtf8(expected))
        == hn::core::semanticTokens(QString::fromUtf8(actual));
}

class EditorLifecycleTest : public QObject {
    Q_OBJECT
private slots:
    void modeChoicesSaveAndReopenWithoutRewritingUntouchedMarkdown()
    {
        Lib l;
        const QByteArray original = "# Sunday\n\nThe bookshop opens next Saturday.\nAsk about bringing the desk lamp.\n";
        l.write("a.md", original);
        AppController controller(l.opts());
        controller.showOrganizer();
        auto *session = controller.openInOrganizer("a.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        auto *window = controller.organizer();
        window->resize(1440, 900);
        auto *source = window->status()->findChild<QPushButton *>("hnModeSource");
        auto *visual = window->status()->findChild<QPushButton *>("hnModeVisual");
        QVERIFY(source && visual);
        QTRY_VERIFY(source->isVisible() && visual->isVisible());
        for (Mode mode : {Mode::Source, Mode::Visual, Mode::Source, Mode::Visual}) {
            QTest::mouseClick(mode == Mode::Source ? source : visual, Qt::LeftButton);
            QCOMPARE(session->editor()->mode(), mode);
            QCOMPARE(session->editor()->toMarkdownBytes(), original);
            session->flush();
            QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Clean, 4000);
            QCOMPARE(l.read("a.md"), original);
        }
        controller.closeNote("a.md");
        QTRY_VERIFY_WITH_TIMEOUT(!controller.session("a.md"), 4000);
        session = controller.openInOrganizer("a.md");
        QVERIFY(session);
        QCOMPARE(session->editor()->toMarkdownBytes(), original);

        auto *editor = session->editor();
        QVERIFY(editor->setMode(Mode::Source));
        QTextCursor end = editor->sourceEdit()->textCursor();
        end.movePosition(QTextCursor::End);
        editor->sourceEdit()->setTextCursor(end);
        QTest::keyClick(editor->sourceEdit(), Qt::Key_Exclam);
        const QByteArray edited = original + '!';
        QCOMPARE(editor->toMarkdownBytes(), edited);
        QVERIFY(editor->undo());
        QCOMPARE(editor->toMarkdownBytes(), original);
        QVERIFY(editor->redo());
        QCOMPARE(editor->toMarkdownBytes(), edited);
        session->flush();
        QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Clean, 4000);
        QCOMPARE(l.read("a.md"), edited);
        controller.closeNote("a.md");
        QTRY_VERIFY_WITH_TIMEOUT(!controller.session("a.md"), 4000);
        session = controller.openInOrganizer("a.md");
        QVERIFY(session);
        QCOMPARE(session->editor()->toMarkdownBytes(), edited);
    }

    void refusedVisualSwitchKeepsModeChoiceSynchronized()
    {
        Lib l;
        const QByteArray unsupported =
            "---\n"
            "title: Field notes\n"
            "---\n\n"
            "# Schedule\n\n"
            "| Stop | Time |\n|:--|--:|\n| Station | 09:15 |\n";
        l.write("field-notes.md", unsupported);

        AppController controller(l.opts());
        controller.showOrganizer();
        auto *session = controller.openInOrganizer("field-notes.md");
        QVERIFY(session);
        QCOMPARE(session->editor()->mode(), Mode::Source);
        auto *window = controller.organizer();
        window->resize(1440, 900);
        auto *source = window->status()->findChild<QPushButton *>("hnModeSource");
        auto *visual = window->status()->findChild<QPushButton *>("hnModeVisual");
        QVERIFY(source && visual);
        QTRY_VERIFY(source->isVisible() && visual->isVisible());
        QSignalSpy refused(session->editor(), &hn::editor::NoteEditor::switchRefused);

        QVERIFY(source->isChecked());
        QCOMPARE(session->editor()->toMarkdownBytes(), unsupported);
        QTest::mouseClick(visual, Qt::LeftButton);
        QTRY_COMPARE(refused.size(), 1);
        QVERIFY(!refused.takeFirst().at(0).toString().trimmed().isEmpty());
        QCOMPARE(session->editor()->mode(), Mode::Source);
        QTRY_VERIFY(source->isChecked());
        QVERIFY(!visual->isChecked());
        QCOMPARE(session->editor()->toMarkdownBytes(), unsupported);
        QCOMPARE(l.read("field-notes.md"), unsupported);
    }

    void sourceVisualFenceKeepsBlockLanguageAndMonospacedRendering()
    {
        Lib l;
        const QByteArray original =
            "# Scratch E: recovery cycle\n"
            "First soft line\n"
            "second line\n\n"
            "- [ ] parent item\n"
            "  - [x] completed child\n"
            "- sibling\n\n"
            "A link: [fixture](../Reading/List.md#reading)\n"
            "```text\n"
            "value = <alpha> & \"beta\"\n"
            "second line\n"
            "```\n"
            "#stress #keyboard\n";
        l.write("scratch-E.md", original);

        AppController controller(l.opts());
        auto *session = controller.openSticky("scratch-E.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        auto *editor = session->editor();
        QVERIFY(editor->setMode(Mode::Source));
        QVERIFY(editor->setMode(Mode::Visual));
        QCOMPARE(editor->toMarkdownBytes(), original);

        // A mode-only history entry is intentional: it remains undoable while
        // exact source bytes are preserved in either representation.
        QVERIFY(editor->canUndo());
        QVERIFY(editor->undo());
        QCOMPARE(editor->mode(), Mode::Source);
        QCOMPARE(editor->toMarkdownBytes(), original);
        QVERIFY(editor->redo());
        QCOMPARE(editor->mode(), Mode::Visual);
        QCOMPARE(editor->toMarkdownBytes(), original);

        QList<QTextBlock> codeBlocks;
        for (QTextBlock block = editor->visualEdit()->document()->begin(); block.isValid(); block = block.next()) {
            if (block.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) codeBlocks.append(block);
        }
        QCOMPARE(codeBlocks.size(), 2);
        for (const QTextBlock &block : codeBlocks) {
            QCOMPARE(block.blockFormat().stringProperty(QTextFormat::BlockCodeFence), QStringLiteral("`"));
            QCOMPARE(block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage), QStringLiteral("text"));
            QVERIFY(block.charFormat().fontFixedPitch());
            QVERIFY(!block.charFormat().fontFamilies().toStringList().isEmpty());
            const QFont resolved = block.charFormat().font().resolve(editor->visualEdit()->document()->defaultFont());
            const QFontMetricsF metrics(resolved);
            QVERIFY2(qAbs(metrics.horizontalAdvance(QStringLiteral("iiii"))
                          - metrics.horizontalAdvance(QStringLiteral("WWWW"))) < 0.01,
                     qPrintable(QFontInfo(resolved).family()));
            int codeFragments = 0;
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                if (fragment.text().isEmpty()) continue;
                QVERIFY(fragment.charFormat().fontFixedPitch());
                const QFont runFont = fragment.charFormat().font().resolve(editor->visualEdit()->document()->defaultFont());
                const QFontMetricsF runMetrics(runFont);
                QVERIFY2(qAbs(runMetrics.horizontalAdvance(QStringLiteral("iiii"))
                              - runMetrics.horizontalAdvance(QStringLiteral("WWWW"))) < 0.01,
                         qPrintable(QFontInfo(runFont).family()));
                ++codeFragments;
            }
            QVERIFY(codeFragments > 0);
        }

        QTextCursor edit(codeBlocks.first());
        edit.movePosition(QTextCursor::EndOfBlock);
        edit.insertText(QStringLiteral("!"));
        const QByteArray edited = editor->toMarkdownBytes();
        const QByteArray expectedEdited =
            "# Scratch E: recovery cycle\n\n"
            "First soft line second line\n\n"
            "- [ ] parent item\n"
            "  - [x] completed child\n"
            "- sibling\n\n"
            "A link: [fixture](../Reading/List.md#reading)\n\n"
            "```text\n"
            "value = <alpha> & \"beta\"!\n"
            "second line\n"
            "```\n\n"
            "#stress #keyboard\n";
        QCOMPARE(edited, expectedEdited);
        QCOMPARE(editor->visualEdit()->document()->findBlockByNumber(codeBlocks.first().blockNumber())
                     .blockFormat().stringProperty(QTextFormat::BlockCodeLanguage), QStringLiteral("text"));

        session->flush();
        QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Clean, 4000);
        QCOMPARE(l.read("scratch-E.md"), expectedEdited);
        controller.closeNote("scratch-E.md");
        QTRY_VERIFY_WITH_TIMEOUT(!controller.session("scratch-E.md"), 4000);
        auto *reopened = controller.openSticky("scratch-E.md");
        QVERIFY(reopened);
        QCOMPARE(reopened->editor()->toMarkdownBytes(), expectedEdited);
        int reopenedCodeBlocks = 0;
        for (QTextBlock block = reopened->editor()->visualEdit()->document()->begin(); block.isValid(); block = block.next()) {
            if (!block.blockFormat().hasProperty(QTextFormat::BlockCodeFence)) continue;
            ++reopenedCodeBlocks;
            QCOMPARE(block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage), QStringLiteral("text"));
            int codeFragments = 0;
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                if (fragment.text().isEmpty()) continue;
                QVERIFY(fragment.charFormat().fontFixedPitch());
                const QFont runFont = fragment.charFormat().font().resolve(
                    reopened->editor()->visualEdit()->document()->defaultFont());
                const QFontMetricsF runMetrics(runFont);
                QVERIFY(qAbs(runMetrics.horizontalAdvance(QStringLiteral("iiii"))
                             - runMetrics.horizontalAdvance(QStringLiteral("WWWW"))) < 0.01);
                ++codeFragments;
            }
            QVERIFY(codeFragments > 0);
        }
        QCOMPARE(reopenedCodeBlocks, 2);
        QCOMPARE(l.read("scratch-E.md"), expectedEdited);
    }

    void organizerHandoffsAndResponsiveModeChangesPreserveComplexNotes()
    {
        Lib l;
        const QByteArray untouched =
            "# Saturday route\n\n"
            "> Keep the **old bridge** in the plan; see [map](https://example.test/map).\n\n"
            "- [ ] Check `platform-3` before leaving\n"
            "  - [x] Pack the spare battery\n"
            "\n"
            "```text\n"
            "  cargo run --release\n"
            "  preserve this indentation\n"
            "```\n";
        const QByteArray scratch =
            "# Scratchpad\n\n"
            "Keep **bold**, `code`, [links](https://example.test), and list structure.\n\n"
            "- first\n"
            "- second\n";
        l.write("field-notes.md", untouched);
        l.write("scratch.md", scratch);

        AppController controller(l.opts());
        controller.showOrganizer();
        auto *window = controller.organizer();
        auto *field = controller.openInOrganizer("field-notes.md");
        QVERIFY(field);
        field->setTiming({60000, 60000});
        QCOMPARE(field->editor()->toMarkdownBytes(), untouched);

        auto *source = window->status()->findChild<QPushButton *>("hnModeSource");
        auto *visual = window->status()->findChild<QPushButton *>("hnModeVisual");
        auto *showNotes = window->findChild<QPushButton *>("hnShowNotesButton");
        auto *backToNote = window->findChild<QPushButton *>("hnBackToNoteButton");
        QVERIFY(source && visual && showNotes && backToNote);
        window->resize(1440, 900);
        QTRY_VERIFY(source->isVisible() && visual->isVisible());

        // Mix format reconstruction with compact and wide organizer routes, then
        // hand the same session out and back while queued layout updates settle.
        for (int pass = 0; pass < 3; ++pass) {
            window->resize(1440, 900);
            QTRY_VERIFY(source->isVisible() && visual->isVisible());
            QVERIFY(source->isEnabled() && visual->isEnabled());
            QTest::mouseClick(pass % 2 ? visual : source, Qt::LeftButton);
            QTRY_COMPARE(field->editor()->mode(), pass % 2 ? Mode::Visual : Mode::Source);
            QCOMPARE(field->editor()->toMarkdownBytes(), untouched);
            window->resize(pass == 1 ? QSize(480, 520) : QSize(1440, 900));
            QCoreApplication::processEvents();
            QCOMPARE(field->editor()->toMarkdownBytes(), untouched);
            window->resize(480, 520);
            QCoreApplication::processEvents();
            QTest::mouseClick(showNotes, Qt::LeftButton);
            QCoreApplication::processEvents();
            QCOMPARE(window->currentSession(), field);
            QTest::mouseClick(backToNote, Qt::LeftButton);
            QCoreApplication::processEvents();
            QCOMPARE(window->currentSession(), field);
            QCOMPARE(field->editor()->toMarkdownBytes(), untouched);

            auto settings = controller.settings();
            settings.fontSize = 32;
            settings.colorScheme = pass % 2 ? QStringLiteral("dark") : QStringLiteral("light");
            auto prefs = controller.prefs();
            prefs.fontSize = 32;
            controller.applySettings(settings, prefs);
            QTRY_COMPARE(controller.theme().baseSize, 32);
            QCOMPARE(field->editor()->toMarkdownBytes(), untouched);
            settings.fontSize = 14;
            settings.colorScheme = pass % 2 ? QStringLiteral("light") : QStringLiteral("dark");
            prefs.fontSize = 14;
            controller.applySettings(settings, prefs);
            QTRY_COMPARE(controller.theme().baseSize, 14);
            QCOMPARE(field->editor()->toMarkdownBytes(), untouched);
        }

        auto *draft = controller.openInOrganizer("scratch.md");
        QVERIFY(draft);
        QVERIFY(draft != field);
        QTRY_VERIFY(!controller.session("field-notes.md"));
        QCOMPARE(l.read("field-notes.md"), untouched);
        QCOMPARE(draft->editor()->toMarkdownBytes(), scratch);
        QVERIFY(draft->editor()->setMode(Mode::Source));
        auto *sourceEdit = draft->editor()->sourceEdit();
        QTextCursor insert = sourceEdit->textCursor();
        insert.movePosition(QTextCursor::End);
        insert.movePosition(QTextCursor::PreviousCharacter);
        sourceEdit->setTextCursor(insert);
        QTest::keyClicks(sourceEdit, " reviewed");
        const QByteArray edited = scratch.left(scratch.size() - 1) + " reviewed\n";
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);
        QCOMPARE(l.read("field-notes.md"), untouched);

        QVERIFY(draft->editor()->undo());
        QCOMPARE(draft->editor()->toMarkdownBytes(), scratch);
        QVERIFY(draft->editor()->redo());
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);
        window->resize(1440, 900);
        QTRY_VERIFY(visual->isVisible() && visual->isEnabled());
        QTest::mouseClick(visual, Qt::LeftButton);
        QCOMPARE(draft->editor()->mode(), Mode::Visual);
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);
        QVERIFY(draft->editor()->undo());
        QCOMPARE(draft->editor()->mode(), Mode::Source);
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);
        QVERIFY(draft->editor()->redo());
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);

        auto *stickySession = controller.openSticky("scratch.md");
        QCOMPARE(stickySession, draft);
        QVERIFY(controller.stickyOf("scratch.md"));
        QVERIFY(sessionsMatchWindows(controller));
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);
        QVERIFY(controller.popIn("scratch.md"));
        QCOMPARE(controller.session("scratch.md"), draft);
        QCOMPARE(window->currentSession(), draft);
        QVERIFY(sessionsMatchWindows(controller));
        QCOMPARE(draft->editor()->toMarkdownBytes(), edited);

        draft->flush();
        QTRY_COMPARE_WITH_TIMEOUT(draft->state(), NoteSession::State::Clean, 4000);
        QCOMPARE(l.read("scratch.md"), edited);
        QCOMPARE(l.read("field-notes.md"), untouched);

        controller.closeNote("scratch.md");
        QTRY_VERIFY_WITH_TIMEOUT(!controller.session("scratch.md"), 4000);
        auto *reopened = controller.openInOrganizer("scratch.md");
        QVERIFY(reopened);
        QCOMPARE(reopened->rel(), QStringLiteral("scratch.md"));
        QCOMPARE(reopened->editor()->toMarkdownBytes(), edited);
        QCOMPARE(l.read("field-notes.md"), untouched);
    }

    void markdownEditsAutosaveAndReopenThroughSession()
    {
        Lib l;
        const QByteArray initial = "# Sprint\n\nKickoff notes.\n\n";
        l.write("a.md", initial);

        AppController c(l.opts());
        NoteSession *s = c.openSticky("a.md");
        QVERIFY(s);
        s->setTiming({100, 1000});

        auto *ed = s->editor();
        QCOMPARE(ed->mode(), Mode::Visual);
        QTextEdit *visual = ed->visualEdit();
        QTextCursor end = visual->textCursor();
        end.movePosition(QTextCursor::End);
        visual->setTextCursor(end);

        const QByteArray pasted =
            "- Plan\n"
            "  - [ ] ship **draft** with [guide](https://example.test/guide)\n"
            "  - [ ] review\n";
        QApplication::clipboard()->setText(QString::fromUtf8(pasted));
        ed->pasteAsMarkdown();

        const QByteArray afterPaste = initial + pasted;
        QVERIFY(sameMarkdownSemantics(afterPaste, ed->toMarkdownBytes()));
        QVERIFY(visual->toPlainText().contains(QStringLiteral("ship draft with guide")));

        QTextBlock task;
        for (QTextBlock block = visual->document()->begin(); block.isValid(); block = block.next()) {
            if (block.text().contains(QStringLiteral("ship draft"))) {
                task = block;
                break;
            }
        }
        QVERIFY(task.isValid());
        QTextCursor taskCursor(task);
        taskCursor.setPosition(task.position() + 2);
        visual->setTextCursor(taskCursor);
        QTest::keyClick(visual, Qt::Key_Return, Qt::ControlModifier);

        const QByteArray afterToggle =
            "# Sprint\n\nKickoff notes.\n\n"
            "- Plan\n"
            "  - [x] ship **draft** with [guide](https://example.test/guide)\n"
            "  - [ ] review\n";
        QVERIFY(sameMarkdownSemantics(afterToggle, ed->toMarkdownBytes()));
        QVERIFY(ed->toMarkdownBytes().contains("- [x] ship"));

        QVERIFY(ed->setMode(Mode::Source));
        auto *source = ed->sourceEdit();
        QTextCursor sourceEnd = source->textCursor();
        sourceEnd.movePosition(QTextCursor::End);
        source->setTextCursor(sourceEnd);
        QTest::keyClick(source, Qt::Key_Return);
        const QString beforeTypingSource = source->toPlainText();
        const QByteArray beforeTypingMarkdown = ed->toMarkdownBytes();
        {
            auto typing = ed->recorder().begin(hn::editor::TxKind::Typing, hn::editor::WindowMode::WholeDoc);
            QVERIFY(typing.active());
            typeText(s, "Reviewed in source.");
        }
        const QString afterTypingSource = source->toPlainText();
        const QByteArray afterTypingMarkdown = ed->toMarkdownBytes();
        QVERIFY(source->toPlainText().endsWith(QStringLiteral("Reviewed in source.")));
        const QByteArray expected = afterToggle + "\nReviewed in source.\n";
        QVERIFY(sameMarkdownSemantics(expected, ed->toMarkdownBytes()));

        // Test the text edit itself before testing the separate, undoable mode switch.
        QVERIFY(ed->undo());
        QCOMPARE(ed->mode(), Mode::Source);
        QCOMPARE(source->toPlainText(), beforeTypingSource);
        QCOMPARE(ed->toMarkdownBytes(), beforeTypingMarkdown);
        QVERIFY(ed->redo());
        QCOMPARE(ed->mode(), Mode::Source);
        QCOMPARE(source->toPlainText(), afterTypingSource);
        QCOMPARE(ed->toMarkdownBytes(), afterTypingMarkdown);
        QVERIFY(source->toPlainText().endsWith(QStringLiteral("Reviewed in source.")));

        QVERIFY(ed->setMode(Mode::Visual));
        QVERIFY(ed->visualEdit()->toPlainText().contains(QStringLiteral("Reviewed in source.")));
        QVERIFY(ed->undo());
        QCOMPARE(ed->mode(), Mode::Source);
        QCOMPARE(source->toPlainText(), afterTypingSource);
        QCOMPARE(ed->toMarkdownBytes(), afterTypingMarkdown);
        QVERIFY(ed->redo());
        QCOMPARE(ed->mode(), Mode::Visual);
        QVERIFY(ed->visualEdit()->toPlainText().contains(QStringLiteral("Reviewed in source.")));
        QVERIFY(sameMarkdownSemantics(expected, ed->toMarkdownBytes()));
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), NoteSession::State::Clean, 4000);
        QVERIFY(sameMarkdownSemantics(expected, l.read("a.md")));

        c.closeNote("a.md");
        QTRY_VERIFY_WITH_TIMEOUT(!c.session("a.md"), 4000);

        NoteSession *reopened = c.openSticky("a.md");
        QVERIFY(reopened);
        QCOMPARE(reopened->editor()->mode(), Mode::Visual);
        QVERIFY(sameMarkdownSemantics(expected, reopened->editor()->toMarkdownBytes()));
        QVERIFY(reopened->editor()->visualEdit()->toPlainText().contains(QStringLiteral("Reviewed in source.")));
        QVERIFY(reopened->editor()->toMarkdownBytes().contains("- [x] ship **draft** with [guide](https://example.test/guide)"));
    }
};

QTEST_MAIN(EditorLifecycleTest)
#include "app_editor_lifecycle_test.moc"
