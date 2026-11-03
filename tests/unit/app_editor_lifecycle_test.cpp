#include "app_test_util.h"
#include "hn/core/markdown_codec.h"
#include <QClipboard>
#include <QTextBlock>
#include <QTextCursor>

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
