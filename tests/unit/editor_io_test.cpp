#include "editor_test_util.h"

using namespace hntest;

static const QByteArray kBom("\xEF\xBB\xBF");

class IoTest : public QObject {
    Q_OBJECT
private slots:
    void supportedNoteOpensVisualAndIsNotRewritten()
    {
        const QByteArray src = "# Title\n\nhello **w** and _e_\n\n- a\n- b\n";
        Fx f(src);
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QVERIFY(f.ed.modeReason().isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), src);   // byte-identical: opening never canonicalizes
        QVERIFY(!f.ed.isModified());
    }
    void underscoresKeepEmphasisSemantics()
    {
        Fx f("snake_case_word _em_ __strong__ a\\*b\n");
        QCOMPARE(f.ed.mode(), Mode::Visual);
        f.moveEnd();
        f.text("!");   // forces a re-export
        const QString m = f.md();
        QVERIFY2(f.ed.mode() == Mode::Visual, "still visual");
        QVERIFY2(m.contains(QStringLiteral("snake_case_word")), qPrintable(m));
        QVERIFY2(m.contains(QStringLiteral("**strong**")), qPrintable(m));
        QVERIFY2(m.contains(QStringLiteral("*em*")) || m.contains(QStringLiteral("_em_")), qPrintable(m));
        QVERIFY(!m.contains(QStringLiteral("<u>")));
        QVERIFY(sameSemantics(m, QStringLiteral("snake_case_word _em_ __strong__ a\\*b!\n")));
    }
    void saveReopenSemanticEquality()
    {
        Fx f;
        f.text("# Plan\nintro **bold** *it* ~~old~~ `code`\n- one\ntwo\n\t");
        f.text("nested\n\n\n> quote\n\n1. first\nsecond\n\n- [ ] todo\n");
        f.key(Qt::Key_Return);
        f.text("```py\nprint(1)\n\nend");
        const QByteArray a = f.ed.toMarkdownBytes();
        QVERIFY(!a.isEmpty());
        Fx g(a);
        QVERIFY2(g.ed.mode() == Mode::Visual, qPrintable(g.ed.modeReason()));
        QCOMPARE(g.plain(), f.plain());
        QCOMPARE(g.v->document()->blockCount(), f.v->document()->blockCount());
        g.moveEnd();
        g.text("x");
        g.key(Qt::Key_Backspace);   // edit + revert forces a fresh export
        QVERIFY2(sameSemantics(QString::fromUtf8(a), g.md()), qPrintable(QString::fromUtf8(a) + "\n---\n" + g.md()));
        QVERIFY(sameSemantics(QString::fromUtf8(a), f.md()));
    }
    void unsupportedContentOpensInSourceWithBytesPreserved()
    {
        const QList<QPair<QByteArray, QString>> cases = {
            {"| a | b |\n|---|---|\n| 1 | 2 |\n", "table"},
            {"text <div>html</div>\n", "html"},
            {"---\ntitle: x\n---\n\nbody\n", "front matter"},
            {"![img](a.png)\n", "image"},
            {"note[^1]\n\n[^1]: fn\n", "footnote"},
            {"$$x^2$$\n", "math"},
        };
        for (const auto &c : cases) {
            Fx f(c.first);
            QVERIFY2(f.ed.mode() == Mode::Source, c.second.toLatin1().constData());
            QVERIFY2(!f.ed.modeReason().isEmpty(), c.second.toLatin1().constData());
            QCOMPARE(f.ed.toMarkdownBytes(), c.first);
            QCOMPARE(f.ed.sourceEdit()->toPlainText().toUtf8(), c.first);
        }
    }
    void largeNoteOpensInSource()
    {
        QByteArray big;
        while (big.size() <= 256 * 1024) big += "line of text for the large note\n\n";
        Fx f(big);
        QCOMPARE(f.ed.mode(), Mode::Source);
        QVERIFY(!f.ed.modeReason().isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), big);
    }
    void sourceSavePreservesBomAndNewlines()
    {
        const QByteArray src = kBom + "| a |\r\n|---|\r\n| 1 |\r\n\r\ntail\r\n";
        Fx f(src);
        QCOMPARE(f.ed.mode(), Mode::Source);
        QCOMPARE(f.ed.toMarkdownBytes(), src);
        QTextCursor c = f.ed.sourceEdit()->textCursor();
        c.movePosition(QTextCursor::End);
        f.ed.sourceEdit()->setTextCursor(c);
        f.text("X");
        QCOMPARE(f.ed.toMarkdownBytes(), kBom + "| a |\r\n|---|\r\n| 1 |\r\n\r\ntail\r\nX");
        // visual notes keep their convention as well
        Fx g(kBom + "hello\r\n\r\nworld\r\n");
        QCOMPARE(g.ed.mode(), Mode::Visual);
        g.moveEnd();
        g.text("!");
        const QByteArray out = g.ed.toMarkdownBytes();
        QVERIFY(out.startsWith(kBom));
        QVERIFY2(out.contains("\r\n") && !out.contains("\r\r") && !QByteArray(out).replace("\r\n", "").contains('\n'), out.toHex().constData());
    }
    void undoableMarkdownReplacementPreservesExactBytes()
    {
        const QByteArray original = "hello\r\n";
        Fx f(original);
        QVERIFY(f.ed.mode() == Mode::Visual);
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(original + "tail"));
        QCOMPARE(f.ed.toMarkdownBytes(), original + "tail"); // no synthesized final newline
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), original);
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), original + "tail");
    }
    void replacementKeepsUnsupportedMarkdownInSourceAndRestoresMode()
    {
        Fx f("hello\n");
        const QByteArray replacement = kBom + "| a |\r\n|---|\r\n| b |";
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        QCOMPARE(f.ed.mode(), Mode::Source);
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("hello\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
    }
    void replacementNoOpAndInvalidInputAreAtomic()
    {
        const QByteArray original = "hello\n";
        Fx f(original);
        const int rev = f.ed.revision();
        const int count = f.ed.history().count();
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(original));
        QCOMPARE(f.ed.revision(), rev);
        QCOMPARE(f.ed.history().count(), count);
        QString error;
        QVERIFY(!f.ed.replaceMarkdownBytesUndoably(QByteArray("bad\xff", 4), &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), original);
        QCOMPARE(f.ed.revision(), rev);
        QVERIFY(!f.ed.replaceMarkdownBytesUndoably(QByteArray(1024 * 1024 + 1, 'x'), &error));
        QCOMPARE(f.ed.toMarkdownBytes(), original);
        QCOMPARE(f.ed.revision(), rev);

        Fx ro(QByteArray("bad\xff", 4));
        const QByteArray invalidOriginal = ro.ed.toMarkdownBytes();
        QVERIFY(!ro.ed.replaceMarkdownBytesUndoably("valid", &error));
        QCOMPARE(ro.ed.toMarkdownBytes(), invalidOriginal);
    }
    void sourceReplacementIsExactAndManualEditInvalidatesCache()
    {
        const QByteArray initial = "| a |\n|---|\n| b |\n";
        Fx f(initial);
        QCOMPARE(f.ed.mode(), Mode::Source);
        const QByteArray replacement = kBom + "| x |\r\n|---|\r\n| y |";
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
        QTextCursor c(f.ed.sourceEdit()->document());
        c.movePosition(QTextCursor::End);
        f.ed.sourceEdit()->setTextCursor(c);
        f.text("!");
        QCOMPARE(f.ed.toMarkdownBytes(), kBom + "| x |\r\n|---|\r\n| y |!");
    }
    void replacementPreservesEarlierFormattingHistory()
    {
        Fx f("one\ntwo\n");
        f.ed.toggleList(ListKind::Bullet);
        QVERIFY(f.ed.toMarkdownBytes().contains("- one"));
        f.select(0, 3);
        f.ed.toggleInline(InlineStyle::Bold);
        const QByteArray beforeReplace = f.ed.toMarkdownBytes();
        QVERIFY(f.ed.replaceMarkdownBytesUndoably("replacement"));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), beforeReplace);
        QVERIFY(f.ed.undo());
        QVERIFY(!f.ed.toMarkdownBytes().contains("**one**"));
        QVERIFY(f.ed.toMarkdownBytes().contains("- one"));
        QVERIFY(f.ed.redo());
        QVERIFY(f.ed.toMarkdownBytes().contains("**one**"));
        QVERIFY(f.ed.undo());
        QVERIFY(f.ed.undo());
        QVERIFY(!f.ed.toMarkdownBytes().contains("- one"));
        QVERIFY(f.ed.redo());
        QVERIFY(f.ed.redo());
        QVERIFY(f.ed.toMarkdownBytes().contains("**one**"));
    }
    void replacementSignalsObserveCoherentBytes()
    {
        Fx f("hello\n");
        const QByteArray replacement = "| a |\n|---|\n| b |";
        QList<QByteArray> modeBytes, contentBytes;
        connect(&f.ed, &NoteEditor::modeChanged, &f.ed, [&](Mode, const QString &) { modeBytes.append(f.ed.toMarkdownBytes()); });
        connect(&f.ed, &NoteEditor::contentChanged, &f.ed, [&](int) { contentBytes.append(f.ed.toMarkdownBytes()); });
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        QVERIFY(!modeBytes.isEmpty());
        QCOMPARE(modeBytes.last(), replacement);
        QCOMPARE(contentBytes.size(), 1);
        QCOMPARE(contentBytes.last(), replacement);
    }
    void failedSpillLeavesReplacementAndExistingHistoryUntouched()
    {
        QByteArray original;
        for (int i = 0; i < 18000; ++i) original += QByteArray(60, 'a') + '\n';
        Fx f(original);
        QCOMPARE(f.ed.mode(), Mode::Source);
        f.ed.history().setSpillDir(QStringLiteral("/nonexistent/definitely/not/here"));
        QTextCursor c(f.ed.sourceEdit()->document());
        c.movePosition(QTextCursor::End);
        f.ed.sourceEdit()->setTextCursor(c);
        f.text("x");
        QVERIFY(f.ed.undo());
        QVERIFY(f.ed.canRedo());
        const int rev = f.ed.revision();
        const Mode mode = f.ed.mode();
        const QByteArray target(1024 * 1024, 'b');
        QString error;
        QVERIFY(!f.ed.replaceMarkdownBytesUndoably(target, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), original);
        QCOMPARE(f.ed.revision(), rev);
        QCOMPARE(f.ed.mode(), mode);
        QVERIFY(f.ed.canRedo());
        QVERIFY(f.ed.redo());
        QVERIFY(f.ed.toMarkdownBytes().endsWith("x"));
    }
    void oversizedReplacementSpillsAndRemainsUndoable()
    {
        QTemporaryDir dir;
        QByteArray original;
        for (int i = 0; i < 18000; ++i) original += QByteArray(60, 'a') + '\n';
        Fx f(original);
        f.ed.history().setSpillDir(dir.path());
        const QByteArray replacement(1024 * 1024, 'b');
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        QVERIFY(f.ed.history().spilledCount() >= 1);
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.toMarkdownBytes(), original);
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
    }
    void replacementUndoKeepsOrderedListIdentityForEarlierFormatUndo()
    {
        Fx f("1. one\n2. two\n");
        QCOMPARE(f.ed.mode(), Mode::Visual);
        f.select(0, 3);
        f.ed.toggleInline(InlineStyle::Bold);
        QVERIFY(f.ed.toMarkdownBytes().contains("**one**"));
        QVERIFY(!f.ed.toMarkdownBytes().contains("**two**"));
        QVERIFY(f.ed.replaceMarkdownBytesUndoably("replacement"));
        QVERIFY(f.ed.undo());
        QVERIFY(f.ed.undo());
        auto checkList = [&] {
            QTextBlock first = f.v->document()->findBlockByNumber(0);
            QTextBlock second = f.v->document()->findBlockByNumber(1);
            QVERIFY(first.textList());
            QVERIFY(second.textList());
            QCOMPARE(first.textList(), second.textList());
            QCOMPARE(second.textList()->itemNumber(second), 1);
        };
        checkList();
        QVERIFY(sameSemantics(f.md(), QStringLiteral("1. one\n2. two\n")));
        QVERIFY(f.ed.redo());
        QVERIFY(f.ed.toMarkdownBytes().contains("**one**"));
        checkList();
        QVERIFY(f.ed.undo());
        QVERIFY(!f.ed.toMarkdownBytes().contains("**one**"));
        checkList();
    }
    void repeatedReplacementKeepsOrderedListIdentityForEarlierFormatUndo()
    {
        Fx f("1. one\n2. two\n");
        f.select(0, 3);
        f.ed.toggleInline(InlineStyle::Bold);
        QVERIFY(f.ed.replaceMarkdownBytesUndoably("replacement one"));
        QVERIFY(f.ed.undo());
        QVERIFY(f.ed.replaceMarkdownBytesUndoably("replacement two"));
        QVERIFY(f.ed.undo());
        QVERIFY(f.ed.undo());

        const QTextBlock first = f.v->document()->findBlockByNumber(0);
        const QTextBlock second = f.v->document()->findBlockByNumber(1);
        QVERIFY(first.textList());
        QVERIFY(second.textList());
        QCOMPARE(first.textList(), second.textList());
        QCOMPARE(second.textList()->itemNumber(second), 1);
    }
    void sourceFallbackPreservesCursorSelectionAgainstNewDocument()
    {
        Fx f("hello world\n");
        f.select(2, 7);
        const QByteArray unsupported = "| alpha |\n|---|\n| beta |";
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(unsupported));
        QCOMPARE(f.ed.mode(), Mode::Source);
        const QTextCursor c = f.ed.sourceEdit()->textCursor();
        QCOMPARE(c.selectionStart(), 2);
        QCOMPARE(c.selectionEnd(), 7);
        QCOMPARE(c.selectedText(), QStringLiteral("alpha"));
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QCOMPARE(f.ed.visualEdit()->textCursor().selectionStart(), 2);
        QCOMPARE(f.ed.visualEdit()->textCursor().selectionEnd(), 7);
    }
    void modeChangedObserverEditIsNotHiddenByReplacementCache()
    {
        Fx f("hello\n");
        const QByteArray replacement = "| a |\n|---|\n| b |";
        int inserts = 0;
        connect(&f.ed, &NoteEditor::modeChanged, &f.ed, [&](Mode mode, const QString &) {
            if (mode != Mode::Source || inserts) return;
            ++inserts;
            QTextCursor c(f.ed.sourceEdit()->document());
            c.movePosition(QTextCursor::End);
            f.ed.sourceEdit()->setTextCursor(c);
            f.text("!");
        });
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        QCOMPARE(inserts, 1);
        QCOMPARE(f.ed.toMarkdownBytes(), replacement + "!");
        QVERIFY(f.ed.undo()); // the observer's ordinary edit is the top history entry
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("hello\n"));
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), replacement);
        QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.toMarkdownBytes(), replacement + "!");
    }
    void modeChangedObserverEditDuringUndoIsNotHiddenByCache()
    {
        Fx f("hello\n");
        const QByteArray replacement = "| a |\n|---|\n| b |";
        QVERIFY(f.ed.replaceMarkdownBytesUndoably(replacement));
        bool inserted = false;
        connect(&f.ed, &NoteEditor::modeChanged, &f.ed, [&](Mode mode, const QString &) {
            if (mode != Mode::Visual || inserted) return;
            inserted = true;
            QTextCursor c(f.ed.visualEdit()->document());
            c.movePosition(QTextCursor::End);
            f.ed.visualEdit()->setTextCursor(c);
            f.text("!");
        });
        QVERIFY(f.ed.undo());
        QVERIFY(inserted);
        QVERIFY(f.ed.toMarkdownBytes().endsWith("!\n"));
    }
    void markSavedOverridesReplacementCacheAndKeepsDefaultExactBytes()
    {
        Fx f("hello\n");
        QVERIFY(f.ed.replaceMarkdownBytesUndoably("replacement"));
        f.ed.markSaved("transformed");
        QVERIFY(!f.ed.isModified());
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("transformed"));
        f.moveEnd();
        f.text("!");
        QCOMPARE(f.ed.toMarkdownBytes(), QByteArray("replacement!\n"));

        Fx g("hello\n");
        QVERIFY(g.ed.replaceMarkdownBytesUndoably("replacement"));
        g.ed.markSaved();
        QVERIFY(!g.ed.isModified());
        QCOMPARE(g.ed.toMarkdownBytes(), QByteArray("replacement"));
    }
    void invalidUtf8IsReadOnlyAndPreserved()
    {
        const QByteArray src = QByteArray("ab\xff\xfe cd\n");
        Fx f(src);
        QCOMPARE(f.ed.mode(), Mode::Source);
        QVERIFY(f.ed.isReadOnly() && f.ed.hasInvalidUtf8());
        QVERIFY(f.ed.sourceEdit()->isReadOnly());
        f.text("zzz");
        f.key(Qt::Key_Backspace);
        QCOMPARE(f.ed.toMarkdownBytes(), src);
        QSignalSpy refused(&f.ed, &NoteEditor::switchRefused);
        QVERIFY(!f.ed.setMode(Mode::Visual));
        QCOMPARE(refused.count(), 1);
        f.ed.convertInvalidUtf8();   // explicit action
        QVERIFY(!f.ed.isReadOnly());
        QVERIFY(f.ed.isModified());
        QVERIFY(f.ed.toMarkdownBytes().contains("\xEF\xBF\xBD"));
        f.text("ok");
        QVERIFY(f.ed.sourceEdit()->toPlainText().contains(QStringLiteral("ok")));
    }
    void softAndHardBreaksStayVisual()
    {
        const QByteArray src = "line one  \nline two\n\nsoft\nwrapped\n";
        Fx f(src);
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QCOMPARE(f.ed.toMarkdownBytes(), src);   // opening never rewrites
        QVERIFY(f.v->document()->blockCount() == 2);   // hard break stays inside one block
    }
    void quotedListRoundTripsInVisualMode()
    {
        const QByteArray src = "> - item one\n> - two\n";
        Fx f(src);
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QVERIFY(f.ed.modeReason().isEmpty());
        QCOMPARE(f.ed.toMarkdownBytes(), src);
        QVERIFY(sameSemantics(QString::fromUtf8(src), f.md()));
        f.moveEnd();
        f.text(QStringLiteral("!"));
        const QString edited = f.md();
        QVERIFY2(f.ed.mode() == Mode::Visual, qPrintable(f.ed.modeReason()));
        QCOMPARE(edited, QStringLiteral("> - item one\n> - two!\n"));
        Fx reopened(edited.toUtf8());
        QCOMPARE(reopened.ed.mode(), Mode::Visual);
        QCOMPARE(reopened.plain(), f.plain());
        QVERIFY(sameSemantics(edited, reopened.md()));
    }
    void modeSwitchIsUndoable()
    {
        Fx f;
        QSignalSpy modes(&f.ed, &NoteEditor::modeChanged);
        f.text("hello **w**");
        QVERIFY(f.ed.setMode(Mode::Source));
        QCOMPARE(f.ed.mode(), Mode::Source);
        QCOMPARE(f.ed.sourceEdit()->toPlainText(), QStringLiteral("hello **w**\n"));
        f.moveEnd();
        QTextCursor c = f.ed.sourceEdit()->textCursor();
        c.movePosition(QTextCursor::End);
        f.ed.sourceEdit()->setTextCursor(c);
        f.text("\ntail");
        QCOMPARE(f.ed.sourceEdit()->toPlainText(), QStringLiteral("hello **w**\n\ntail"));
        QVERIFY(f.ed.setMode(Mode::Visual));
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QVERIFY(f.plain().contains(QStringLiteral("tail")));
        // undo: visual->source, source typing, source->visual, then the visual typing itself
        QVERIFY(f.ed.undo());
        QCOMPARE(f.ed.mode(), Mode::Source);
        QCOMPARE(f.ed.sourceEdit()->toPlainText(), QStringLiteral("hello **w**\n\ntail"));
        int srcUndos = 0;
        while (f.ed.mode() == Mode::Source && f.ed.sourceEdit()->toPlainText() != QStringLiteral("hello **w**\n")) { QVERIFY(f.ed.undo()); ++srcUndos; }
        QVERIFY(srcUndos >= 1);   // Enter and the typed word are separate steps
        QVERIFY(f.ed.undo());     // source -> visual switch
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QCOMPARE(f.plain(), QStringLiteral("hello w"));
        QVERIFY(f.ed.undo());   // the auto-format
        QCOMPARE(f.plain(), QStringLiteral("hello **w**"));
        while (f.ed.canRedo()) QVERIFY(f.ed.redo());
        QCOMPARE(f.ed.mode(), Mode::Visual);
        QVERIFY(f.plain().contains(QStringLiteral("tail")));
        QCOMPARE(f.ed.recorder().unrecorded(), 0);
        QVERIFY(modes.count() >= 6);
    }
    void failedSwitchToVisualKeepsSource()
    {
        Fx f;
        f.ed.setMode(Mode::Source);
        f.text("| a |\n|---|\n| 1 |\n");
        QSignalSpy refused(&f.ed, &NoteEditor::switchRefused);
        QVERIFY(!f.ed.setMode(Mode::Visual));
        QCOMPARE(refused.count(), 1);
        QCOMPARE(f.ed.mode(), Mode::Source);
        QCOMPARE(f.ed.sourceEdit()->toPlainText(), QStringLiteral("| a |\n|---|\n| 1 |\n"));
    }
    void untouchedSourceSwitchKeepsExactText()
    {
        Fx g("a\n\n*b*\n");
        QCOMPARE(g.ed.mode(), Mode::Visual);
        g.ed.setMode(Mode::Source);
        QCOMPARE(g.ed.sourceEdit()->toPlainText(), QStringLiteral("a\n\n*b*\n"));   // unedited note shows its exact bytes
    }
};

QTEST_MAIN(IoTest)
#include "editor_io_test.moc"
