#include "app_test_util.h"
#include "ui_common.h"
#include "panel_dock.h"
#include "ui_polish_test_util.h"
#include <QDir>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QScrollBar>

using namespace apptest;
namespace ui = hn::app::ui;

class AppOrganizerResponsiveTest : public QObject {
    Q_OBJECT
private slots:
    void focusedCaretRemainsInViewportAcrossResponsiveResize_data() {
        QTest::addColumn<bool>("source");
        QTest::addColumn<int>("fontSize");
        for (bool source : {false, true}) for (int px : {14, 32})
            QTest::newRow(qPrintable(QString("%1-%2").arg(source ? "source" : "visual").arg(px))) << source << px;
    }
    void focusedCaretRemainsInViewportAcrossResponsiveResize() {
        QFETCH(bool, source); QFETCH(int, fontSize);
        Lib lib;
        const QByteArray bytes = "# A slower Sunday\n\nA few things I do not want to carry into Monday.\n\n"
            "## At home\n\n- [ ] Book the dentist\n- [ ] Pick up the parcel on the way home\n"
            "- [ ] Make something with the tomatoes\n\n## Things to come back to\n\n"
            "The bookshop on the corner has a repair cafe next Saturday.\nAsk about bringing the desk lamp.\n\n"
            "[Reading list](../Reading/List.md)\n\n#home #planning\n";
        lib.write("Sunday.md", bytes);
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = fontSize; settings.colorScheme = "light";
        auto prefs = controller.prefs(); prefs.fontSize = fontSize; controller.applySettings(settings, prefs);
        controller.showOrganizer();
        auto *session = controller.openInOrganizer("Sunday.md"); QVERIFY(session);
        auto *editor = session->editor();
        if (source) QVERIFY(editor->setMode(hn::editor::Mode::Source));
        auto *window = controller.organizer(); window->resize(948,510);
        QCoreApplication::processEvents(); editor->focusEditor();
        auto *active = editor->activeEdit(); QTRY_VERIFY(active->hasFocus());
        auto currentCursor = [&] { return source ? editor->sourceEdit()->textCursor() : editor->visualEdit()->textCursor(); };
        auto cursorRect = [&] { return source ? editor->sourceEdit()->cursorRect() : editor->visualEdit()->cursorRect(); };
        auto *viewport = source ? editor->sourceEdit()->viewport() : editor->visualEdit()->viewport();
        auto cursor = currentCursor(); cursor.movePosition(QTextCursor::End);
        if (source) { editor->sourceEdit()->setTextCursor(cursor); editor->sourceEdit()->ensureCursorVisible(); }
        else { editor->visualEdit()->setTextCursor(cursor); editor->visualEdit()->ensureCursorVisible(); }
        QTRY_VERIFY(viewport->rect().contains(cursorRect()));
        const int position = currentCursor().position(), revision = editor->revision();
        for (const QSize size : {QSize(640,510),QSize(948,650),QSize(640,510),QSize(948,510)}) {
            window->resize(size); QTRY_COMPARE(window->size(),size);
            QTRY_VERIFY(active->hasFocus());
            QVERIFY(active->isVisible() && viewport->isVisible());
            QCOMPARE(QApplication::focusWidget(),active);
            QTRY_VERIFY2(viewport->rect().contains(cursorRect()), "Focused caret moved outside the resized editor viewport");
            QCOMPARE(currentCursor().position(),position); QCOMPARE(editor->revision(),revision);
            QCOMPARE(editor->toMarkdownBytes(),bytes);
        }
        // Preserve a reader's scroll when another visible control owns focus.
        auto *scroll = source ? editor->sourceEdit()->verticalScrollBar() : editor->visualEdit()->verticalScrollBar();
        QWidget *readingFocus = window->searchEdit();
        if (!readingFocus->isVisible()) readingFocus = window->findChild<QPushButton *>("hnShowNotesButton");
        QVERIFY(readingFocus && readingFocus->isVisible());
        readingFocus->setFocus(); QTRY_COMPARE(QApplication::focusWidget(),readingFocus);
        scroll->setValue(0);
        window->resize(948,650); QCoreApplication::processEvents();
        QCOMPARE(scroll->value(),0); QCOMPARE(QApplication::focusWidget(),readingFocus);
        QCOMPARE(currentCursor().position(),position); QCOMPARE(editor->toMarkdownBytes(),bytes);
    }

    void compactNavigationKeepsAllActionLabelsReadable() {
        Lib lib; lib.write("a.md", "# Alpha\n\nBody\n");
        AppController controller(lib.opts()); controller.showOrganizer();
        controller.openInOrganizer("a.md"); auto *window = controller.organizer();
        for (int px : {14,32,14}) {
            auto settings=controller.settings();settings.fontSize=px;
            auto prefs=controller.prefs();prefs.fontSize=px;controller.applySettings(settings,prefs);
            window->resize(640,510);QCoreApplication::processEvents();
            auto *notes=window->findChild<QPushButton *>("hnShowNotesButton");
            QVERIFY(notes && notes->isVisible());QTest::mouseClick(notes,Qt::LeftButton);
            auto *nav=window->findChild<QWidget *>("hnMobileListNavigation");QTRY_VERIFY(nav && nav->isVisible());
            QVERIFY(window->rect().contains(inWidget(nav,window)));
            for(const char *name : {"hnMobileLibraryButton","hnMobileNewNoteButton","hnMobileSettingsButton","hnBackToNoteButton"}) {
                auto *button=window->findChild<QPushButton *>(name);QVERIFY(button && button->isVisible());
                QVERIFY(button->parentWidget()->rect().contains(button->geometry()));
                QVERIFY2(button->fontMetrics().horizontalAdvance(button->text())+24<=button->width(),
                         qPrintable(QString("%1 is clipped at %2 px in compact navigation").arg(button->text()).arg(px)));
            }
            auto *back=window->findChild<QPushButton *>("hnBackToNoteButton");QTest::mouseClick(back,Qt::LeftButton);
            QTRY_VERIFY(window->currentSession()->editor()->isVisible());
            QCOMPARE(window->currentSession()->editor()->toMarkdownBytes(),QByteArray("# Alpha\n\nBody\n"));
        }
    }

    void organizerActionIconsTrackInterfaceTextSize() {
        Lib lib; lib.write("a.md", "# Alpha\n\nBody\n");
        AppController controller(lib.opts());
        auto initialSettings = controller.settings(); initialSettings.fontSize = 32;
        auto initialPrefs = controller.prefs(); initialPrefs.fontSize = 32;
        controller.applySettings(initialSettings, initialPrefs);
        controller.showOrganizer();
        controller.openInOrganizer("a.md");
        auto *window = controller.organizer();
        auto *newNote = window->findChild<QPushButton *>("hnNewNoteButton");
        QVERIFY(newNote);
        auto *searchIcon = window->findChild<QLabel *>("hnSearchIcon");
        QVERIFY(searchIcon);
        QVERIFY(newNote->height() >= QFontMetrics(hn::app::ui::chromeFont(14, QFont::Bold)).height() + 16);
        for (int px : {14, 32, 14}) {
            auto settings = controller.settings(); settings.fontSize = px;
            auto prefs = controller.prefs(); prefs.fontSize = px;
            controller.applySettings(settings, prefs);
            QCOMPARE(controller.theme().baseSize, px);
            const int iconPx = hn::theme::uiPixels(controller.theme(), 16);
            QCOMPARE(newNote->iconSize(), QSize(iconPx, iconPx));
            QVERIFY(newNote->icon().availableSizes().contains(QSize(iconPx, iconPx)));
            QCOMPARE(searchIcon->pixmap(Qt::ReturnByValue).deviceIndependentSize(), QSizeF(iconPx, iconPx));
        }
    }

    void compactEmptyOrganizerStartsOnNotesAndExposesLibraryAndSettings() {
        Lib lib;
        lib.write("projects/a.md", "# Alpha\n");
        lib.write("b.md", "# Beta\n");
        AppController controller(lib.opts());
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        organizer->resize(480, 520);
        QCoreApplication::processEvents();
        auto *list = organizer->findChild<QWidget *>("hnListColumn");
        auto *editor = organizer->findChild<QWidget *>("hnEditorColumn");
        QVERIFY(list && editor);
        QVERIFY(list->isVisible());
        QVERIFY(!editor->isVisible());
        QTRY_COMPARE(organizer->model()->rowCount(), 2);
        QVERIFY(organizer->findChild<QPushButton *>("hnMobileNewNoteButton")->isVisible());
        QVERIFY(organizer->findChild<QPushButton *>("hnMobileSettingsButton")->isVisible());
        QTest::mouseClick(organizer->findChild<QPushButton *>("hnMobileLibraryButton"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(organizer->findChild<QWidget *>("hnRailColumn")->isVisible());
        QVERIFY(!list->isVisible());
        const auto screenshotDir = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshotDir.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshotDir));
            QVERIFY(organizer->grab().save(screenshotDir + "/organizer-responsive-480-empty.png"));
        }
    }

    void loadedCountDisclosesAdditionalSearchResults() {
        Lib lib;
        for (int i = 0; i < 105; ++i)
            lib.write(QStringLiteral("note-%1.md").arg(i, 3, 10, QLatin1Char('0')), "# Note\n");
        AppController controller(lib.opts());
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        QTRY_COMPARE(organizer->model()->rowCount(), 100);
        auto *count = organizer->findChild<ui::ElidedLabel *>("hnLoadedCount");
        QVERIFY(count);
        QVERIFY(count->text().contains("100 loaded"));
        QVERIFY(count->text().contains("more available"));
    }

    void notesRoutePreservesSearchSelectionDraftAndCaret() {
        Lib lib;
        lib.write("a.md", "# A note\n\nneedle in the draft\n");
        lib.write("b.md", "# Another note\n\nOther content\n");
        AppController controller(lib.opts());
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        controller.openInOrganizer("a.md");
        QTRY_VERIFY(organizer->currentSession());
        organizer->resize(480, 520);
        QCoreApplication::processEvents();

        auto *editorColumn = organizer->findChild<QWidget *>("hnEditorColumn");
        auto *listColumn = organizer->findChild<QWidget *>("hnListColumn");
        auto *showNotes = organizer->findChild<QPushButton *>("hnShowNotesButton");
        auto *backToNote = organizer->findChild<QPushButton *>("hnBackToNoteButton");
        QVERIFY(editorColumn && listColumn && showNotes && backToNote);
        QVERIFY(editorColumn->isVisible());
        QVERIFY(!listColumn->isVisible());
        QVERIFY(showNotes->isVisible());

        auto *editWidget = organizer->currentSession()->editor()->activeEdit();
        QVERIFY(editWidget);
        editWidget->setFocus(Qt::OtherFocusReason);
        if (auto *edit = qobject_cast<QTextEdit *>(editWidget)) {
            auto cursor = edit->textCursor(); cursor.movePosition(QTextCursor::End); edit->setTextCursor(cursor);
        } else if (auto *edit = qobject_cast<QPlainTextEdit *>(editWidget)) {
            auto cursor = edit->textCursor(); cursor.movePosition(QTextCursor::End); edit->setTextCursor(cursor);
        } else {
            QFAIL("Active editor must expose a text cursor");
        }
        const auto originalBytes = organizer->currentSession()->editor()->toMarkdownBytes();
        QTest::keyClicks(editWidget, " local");
        int caretBefore = -1;
        if (auto *edit = qobject_cast<QTextEdit *>(editWidget)) caretBefore = edit->textCursor().position();
        else if (auto *edit = qobject_cast<QPlainTextEdit *>(editWidget)) caretBefore = edit->textCursor().position();
        const auto contentBefore = organizer->currentSession()->editor()->toMarkdownBytes();
        const int revisionBefore = organizer->currentSession()->editor()->revision();
        QVERIFY(contentBefore != originalBytes);
        QVERIFY(organizer->currentSession()->editor()->canUndo());

        organizer->searchEdit()->setText("needle");
        organizer->runSearchNow();
        QTRY_COMPARE(organizer->model()->rowCount(), 1);
        QTest::mouseClick(showNotes, Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!editorColumn->isVisible());
        QVERIFY(listColumn->isVisible());
        QCOMPARE(organizer->searchEdit()->text(), QStringLiteral("needle"));
        QCOMPARE(organizer->model()->index(organizer->list()->currentIndex().row(), 0)
                     .data(hn::app::NoteListModel::RelRole).toString(), QStringLiteral("a.md"));
        auto *library = organizer->findChild<QPushButton *>("hnMobileLibraryButton");
        QVERIFY(library);
        QTest::mouseClick(library, Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(organizer->findChild<QWidget *>("hnRailColumn")->isVisible());
        QVERIFY(!listColumn->isVisible());
        QCOMPARE(organizer->searchEdit()->text(), QStringLiteral("needle"));
        QTest::mouseClick(organizer->findChild<QPushButton *>("hnMobileRailBackButton"), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(listColumn->isVisible());

        QTest::mouseClick(backToNote, Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(editorColumn->isVisible());
        QVERIFY(!listColumn->isVisible());
        QCOMPARE(organizer->currentSession()->editor()->toMarkdownBytes(), contentBefore);
        QCOMPARE(organizer->currentSession()->editor()->revision(), revisionBefore);
        QVERIFY(organizer->currentSession()->editor()->canUndo());
        QTRY_VERIFY(editWidget->hasFocus());
        if (auto *edit = qobject_cast<QTextEdit *>(editWidget)) QCOMPARE(edit->textCursor().position(), caretBefore);
        else if (auto *edit = qobject_cast<QPlainTextEdit *>(editWidget)) QCOMPARE(edit->textCursor().position(), caretBefore);

        organizer->resize(960, 520);
        QCoreApplication::processEvents();
        QVERIFY(editorColumn->isVisible());
        QVERIFY(listColumn->isVisible());
        QVERIFY(organizer->findChild<ui::IconButton *>("hnRailToggle")->isVisible());
        QCOMPARE(organizer->searchEdit()->text(), QStringLiteral("needle"));
        QCOMPARE(organizer->currentSession()->editor()->toMarkdownBytes(), contentBefore);
        QCOMPARE(organizer->currentSession()->editor()->revision(), revisionBefore);
        editWidget->setFocus(Qt::OtherFocusReason);
        organizer->resize(520, 520);
        QCoreApplication::processEvents();
        QVERIFY(editorColumn->isVisible());
        QVERIFY(!listColumn->isVisible());
        organizer->resize(960, 520);
        QCoreApplication::processEvents();
        QVERIFY(editorColumn->isVisible());
        QVERIFY(listColumn->isVisible());
        QTRY_VERIFY(editWidget->hasFocus());
        QCOMPARE(organizer->currentSession()->editor()->toMarkdownBytes(), contentBefore);
        QCOMPARE(organizer->currentSession()->editor()->revision(), revisionBefore);
    }

    void compactDockUsesOwnRouteAndKeepsPreferenceUntilDismissed() {
        Lib lib;
        lib.write("a.md", "# A note\n\nKeep this visible.\n");
        AppController controller(lib.opts());
        controller.plugins().manager();
        controller.plugins().hub()->showPanel("fixture:responsive", "Responsive panel", "link");
        auto prefs = controller.dockPrefs(); prefs.width = 360; prefs.visible = false;
        controller.setDockPrefs(prefs);
        controller.showOrganizer();
        controller.openInOrganizer("a.md");
        auto *organizer = controller.organizer();
        organizer->resize(720, 520);
        organizer->setDockVisible(true);
        QTRY_VERIFY(organizer->dock() && organizer->dock()->isVisible());
        auto *editor = organizer->findChild<QWidget *>("hnEditorColumn");
        auto *list = organizer->findChild<QWidget *>("hnListColumn");
        QVERIFY(editor && list);
        QVERIFY(!editor->isVisible());
        QVERIFY(!list->isVisible());
        QVERIFY(organizer->rect().contains(inWidget(organizer->dock(), organizer)));
        QCOMPARE(organizer->dock()->width(), organizer->width() - 2);
        QCOMPARE(controller.dockPrefs().width, 360);
        QVERIFY(controller.dockPrefs().visible);

        organizer->resize(480, 520);
        QCoreApplication::processEvents();
        QVERIFY(!editor->isVisible());
        QCOMPARE(organizer->dock()->width(), organizer->width() - 2);
        QCOMPARE(controller.dockPrefs().width, 360);
        QVERIFY(controller.dockPrefs().visible);

        QTest::mouseClick(organizer->dock()->closeButton(), Qt::LeftButton);
        QCoreApplication::processEvents();
        QVERIFY(!organizer->dockVisible());
        QVERIFY(organizer->findChild<QPushButton *>("hnShowNotesButton")->isVisible());
        QVERIFY(editor->isVisible());
        QCOMPARE(organizer->currentSession()->rel(), QStringLiteral("a.md"));
        QVERIFY(!controller.dockPrefs().visible);
    }

    void repeatedLibraryResizeKeepsFocusOnVisibleControlsAndDraftIntact() {
        Lib lib;
        const QByteArray original = "# Boundary note\n\nTwo lines stay separate.\nSecond line.\n";
        lib.write("boundary.md", original);
        AppController controller(lib.opts());
        controller.showOrganizer();
        auto *session = controller.openInOrganizer("boundary.md");
        QVERIFY(session);
        auto *organizer = controller.organizer();
        auto *editor = session->editor();
        const int revision = editor->revision();
        for (int pass = 0; pass < 4; ++pass) {
            auto settings = controller.settings();
            auto prefs = controller.prefs();
            settings.fontSize = prefs.fontSize = pass % 2 ? 32 : 14;
            settings.colorScheme = pass % 2 ? "dark" : "light";
            controller.applySettings(settings, prefs);
            organizer->resize(1440, 900);
            QCoreApplication::processEvents();
            editor->activeEdit()->setFocus(Qt::OtherFocusReason);
            QTRY_VERIFY(editor->activeEdit()->hasFocus());
            organizer->resize(480, 520);
            QCoreApplication::processEvents();
            auto *notes = organizer->findChild<QPushButton *>("hnShowNotesButton");
            QVERIFY(notes && notes->isVisible());
            QTest::mouseClick(notes, Qt::LeftButton);
            auto *library = organizer->findChild<QPushButton *>("hnMobileLibraryButton");
            QVERIFY(library && library->isVisible());
            QTest::mouseClick(library, Qt::LeftButton);
            auto *back = organizer->findChild<QPushButton *>("hnMobileRailBackButton");
            QVERIFY(back && back->isVisible());
            back->setFocus(Qt::TabFocusReason);
            QTRY_VERIFY(back->hasFocus());
            // Library's compact Back control disappears on leaving the route.
            // Keyboard users must retain a visible destination after each resize.
            for (QSize size : {QSize(680, 520), QSize(681, 520), QSize(682, 520),
                               QSize(683, 520), QSize(1024, 520), QSize(1025, 520),
                               QSize(1026, 520), QSize(1440, 900), QSize(960, 520)}) {
                organizer->resize(size);
                QCoreApplication::processEvents();
                QCOMPARE(organizer->size(), size);
                QTRY_VERIFY(QApplication::focusWidget());
                QVERIFY2(QApplication::focusWidget()->isVisible(),
                         qPrintable(QApplication::focusWidget()->objectName()));
                QCOMPARE(organizer->currentSession(), session);
                QCOMPARE(editor->toMarkdownBytes(), original);
                QCOMPARE(editor->revision(), revision);
            }
        }
        session->flush();
        QTRY_COMPARE(session->state(), NoteSession::State::Clean);
        QCOMPARE(lib.read("boundary.md"), original);
    }

    void ultrawideKeepsWritingMeasureAndDraftStable() {
        Lib lib; lib.write("wide.md", "# A wide workspace\n\nKeep the writing close.\n");
        AppController controller(lib.opts());
        controller.showOrganizer(); controller.openInOrganizer("wide.md");
        auto *organizer = controller.organizer();
        auto *editor = organizer->currentSession()->editor();
        QTest::keyClicks(editor->activeEdit(), "Local draft ");
        const QByteArray bytes = editor->toMarkdownBytes();
        const int revision = editor->revision();
        QVERIFY(editor->canUndo());
        for (QSize size : {QSize(3440, 1440), QSize(3840, 1080), QSize(960, 520)}) {
            organizer->resize(size); QCoreApplication::processEvents();
            QCOMPARE(organizer->size(), size);
            QVERIFY(editor->isVisible());
            QVERIFY(editor->width() <= ui::chromePx(920));
            QVERIFY(editor->width() >= 280);
            QVERIFY(organizer->rect().contains(inWidget(editor, organizer)));
            QCOMPARE(editor->toMarkdownBytes(), bytes);
            QCOMPARE(editor->revision(), revision);
            QVERIFY(editor->canUndo());
        }
    }
    void responsiveLayoutsCanCaptureLightAndDark() {
        const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (output.isEmpty()) QSKIP("HN_SCREENSHOT_DIR is unset; screenshot capture is optional");
        QVERIFY(QDir().mkpath(output));
        for (bool dark : {false, true}) {
            Lib lib;
            lib.write("projects/identity.md", "# A slower Sunday\n\nA few things I don’t want to carry into Monday.\n\n- [ ] Book the dentist\n- [ ] Pick up the parcel\n");
            lib.write("personal/apartment.md", "# Apartment ideas\n\nA lamp for the corner. Less stuff.\n");
            lib.write("personal/friday.md", "# Notes from Friday\n\nWalked through the next steps.\n");
            lib.write("personal/sauce.md", "# A good tomato sauce\n\nTomatoes, garlic, a little patience.\n");
            lib.write("reading/list.md", "# Reading list\n\nThe books people keep mentioning.\n");
            lib.write("personal/remember.md", "# Small things to remember\n\nLittle things, before I forget.\n");
            lib.write("personal/weekend.md", "# Weekend in the hills\n\nTrain times and somewhere to stay.\n");
            AppController controller(lib.opts());
            auto settings = controller.settings();
            settings.colorScheme = dark ? "dark" : "light";
            controller.applySettings(settings, controller.prefs());
            controller.showOrganizer();
            controller.openInOrganizer("projects/identity.md");
            auto *organizer = controller.organizer();
            QTRY_VERIFY(organizer->currentSession());
            QTRY_COMPARE(organizer->model()->rowCount(), 7);
            for (const QSize size : {QSize(1440, 900), QSize(960, 520), QSize(640, 720), QSize(480, 520), QSize(3440, 1440), QSize(3840, 1080)}) {
                organizer->resize(size);
                QCoreApplication::processEvents();
                const QString mode = dark ? QStringLiteral("dark") : QStringLiteral("light");
                if (size.width() == 480) {
                    auto *back = organizer->findChild<QPushButton *>("hnBackToNoteButton");
                    if (back && back->isVisible()) QTest::mouseClick(back, Qt::LeftButton);
                    QCoreApplication::processEvents();
                    QVERIFY(organizer->findChild<QWidget *>("hnEditorColumn")->isVisible());
                }
                for (auto *fade : organizer->findChildren<ui::FadeOverlay *>()) QTRY_VERIFY(!fade->running());
                const QString path = QStringLiteral("%1/organizer-responsive-%2x%3-%4.png")
                                         .arg(output).arg(size.width()).arg(size.height()).arg(mode);
                QVERIFY2(organizer->grab().save(path), qPrintable(path));
            }
        }
    }
};

int main(int argc, char **argv) {
    PolishProfile profile;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    AppOrganizerResponsiveTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "app_organizer_responsive_test.moc"
