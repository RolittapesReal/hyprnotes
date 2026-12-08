#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "status_strip.h"
#include "action_row.h"
#include "command_palette.h"
#include <QScreen>
#include <QFontMetrics>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextCursor>
#include <QToolButton>
#include <QTimer>
#include <unistd.h>

using namespace apptest;
namespace ui = hn::app::ui;

class AppLayoutPolishTest : public QObject {
    Q_OBJECT
    hn::theme::Theme m_savedTheme;
    void checkActions(StickyWindow *window, const QStringList &names) {
        auto *status = window->status();
        auto *scroll = status->findChild<QScrollArea *>();
        QList<QRect> occupied;
        for (const auto &name : names) {
            auto *button = status->button(name);
            QVERIFY(button && button->isVisible());
            const QRect r = inWidget(button, button->parentWidget());
            for (const QRect &other : occupied) QVERIFY(!r.intersects(other));
            occupied << r;
            const int needed = QFontMetrics(button->font()).boundingRect(
                QRect(0, 0, button->width() - 24, 10000), Qt::TextWordWrap, button->text()).height();
            QVERIFY2(button->height() >= needed + 8, qPrintable(name + " clipped text"));
            button->setFocus(Qt::TabFocusReason);
            if (scroll) QTRY_VERIFY(scroll->viewport()->rect().contains(inWidget(button, scroll->viewport())));
            QTRY_VERIFY(status->rect().contains(inWidget(button, status)));
            QTRY_VERIFY2(window->rect().contains(inWidget(button, window)),
                qPrintable(QString("button=%1 y=%2 height=%3 statusY=%4 statusH=%5 headerH=%6 windowH=%7")
                    .arg(name).arg(inWidget(button, window).y()).arg(button->height())
                    .arg(status->y()).arg(status->height()).arg(window->header()->height()).arg(window->height())));
        }
        QVERIFY(window->rect().contains(inWidget(status, window)));
        status->button(names.first())->setFocus(Qt::TabFocusReason);
        for (int i = 1; i < names.size(); ++i) {
            QTest::keyClick(status->button(names[i - 1]), Qt::Key_Tab);
            QTRY_VERIFY(status->button(names[i])->hasFocus());
            if (scroll) QTRY_VERIFY(scroll->viewport()->rect().contains(inWidget(status->button(names[i]), scroll->viewport())));
        }
    }
private slots:
    void initTestCase() {
        const auto theme = hn::theme::loadTheme("modernist", false);
        ui::setTheme(theme); hn::theme::applyTheme(theme);
    }
    void init() { m_savedTheme = ui::theme(); }
    void cleanup() { ui::setTheme(m_savedTheme); hn::theme::applyTheme(m_savedTheme); }
    void paintedChromeTracksTextPreference() {
        auto theme = hn::theme::loadTheme("modernist", false);
        theme.baseSize = 14; ui::setTheme(theme); hn::theme::applyTheme(theme);
        NoteDelegate note; RailDelegate rail;
        RailModel railModel; railModel.setItems({{RailItem::All, "All notes", {}, 3, 0}});
        const auto index = railModel.index(0);
        const int smallNote = note.sizeHint({}, {}).height();
        const int smallRail = rail.sizeHint({}, index).height();
        QWidget host;
        ui::IconButton button("more", "Actions", &host, 32);
        host.show(); QCoreApplication::processEvents();
        const auto smallButton = button.size();
        theme.baseSize = 32; ui::setTheme(theme); hn::theme::applyTheme(theme);
        QCoreApplication::processEvents();
        QVERIFY(note.sizeHint({}, {}).height() > smallNote);
        QVERIFY(rail.sizeHint({}, index).height() > smallRail);
        QVERIFY(button.height() > smallButton.height());
        theme.baseSize = 14; ui::setTheme(theme); hn::theme::applyTheme(theme);
        QCoreApplication::processEvents();
        QCOMPARE(note.sizeHint({}, {}).height(), smallNote);
        QCOMPARE(rail.sizeHint({}, index).height(), smallRail);
        QCOMPARE(button.size(), smallButton);
    }
    void organizerFindKeepsStatusAndScrollbarsCompactAfterTextReset() {
        Lib lib;
        lib.write("Sunday.md", "# A slower Sunday\n\nA few things to carry into Monday.\n\n## At home\n\n- [ ] Book the dentist\n- [ ] Pick up the parcel\n\n#home #planning\n");
        AppController controller(lib.opts()); controller.showOrganizer();
        controller.openInOrganizer("Sunday.md");
        auto *window = controller.organizer();
        auto *editor = window->currentSession()->editor();
        for (int size : {14, 32, 18}) {
            auto settings = controller.settings(); settings.fontSize = size; settings.colorScheme = "dark";
            controller.applySettings(settings, controller.prefs());
            QCoreApplication::processEvents();
        }
        const auto before = editor->toMarkdownBytes();
        window->resize(960, 520); editor->showFind(false);
        QCoreApplication::processEvents();
        QTRY_COMPARE(window->model()->rowCount(), 1);
        auto *status = window->status();
        auto *vertical = editor->visualEdit()->verticalScrollBar();
        auto *bar = editor->findChild<QWidget *>("findBar");
        QVERIFY(bar);
        qInfo() << "Native-size metrics" << window->size() << "editor" << editor->geometry()
                << "find" << bar->geometry() << "status" << status->geometry()
                << "scrollbar" << vertical->geometry() << vertical->sizeHint();
        QVERIFY(status->height() <= status->fontMetrics().height() * 2 + 16);
        QVERIFY(vertical->width() <= qMax(16, editor->fontMetrics().height()));
        QVERIFY(!inWidget(bar, window).intersects(inWidget(status, window)));
        QCOMPARE(editor->toMarkdownBytes(), before);
        const QString output = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!output.isEmpty()) {
            for (auto *fade : window->findChildren<ui::FadeOverlay *>()) QTRY_VERIFY(!fade->running());
            QVERIFY(window->grab().save(output + "/organizer-find-960x520-18.png"));
        }
    }
    void organizerModeChoicesSyncWithoutChangingContentAndYieldToRecoveryStatus() {
        Lib lib;
        lib.write("a.md", "# A note\n\nSelection remains intact.\n");
        AppController controller(lib.opts());
        controller.showOrganizer();
        controller.openInOrganizer("a.md");
        auto *window = controller.organizer();
        auto *session = window->currentSession();
        QVERIFY(session);
        session->setTiming({60000, 60000});
        window->resize(1200, 700);
        QCoreApplication::processEvents();
        auto *status = window->status();
        auto *visual = status->findChild<QPushButton *>("hnModeVisual");
        auto *source = status->findChild<QPushButton *>("hnModeSource");
        QVERIFY(visual && source);
        QTRY_VERIFY(visual->isVisible() && source->isVisible());
        QTRY_VERIFY(status->height() <= hn::app::StatusStrip::kRow + 1);
        QVERIFY(visual->isCheckable() && source->isCheckable());
        QCOMPARE(visual->accessibleName(), QString("Visual editing mode"));
        QCOMPARE(source->accessibleName(), QString("Source editing mode"));

        const QByteArray original = session->editor()->toMarkdownBytes();
        auto cursor = session->editor()->visualEdit()->textCursor();
        const int selectionStart = session->editor()->visualEdit()->toPlainText().indexOf("Selection");
        QVERIFY(selectionStart >= 0);
        cursor.setPosition(selectionStart);
        cursor.setPosition(selectionStart + 9, QTextCursor::KeepAnchor);
        session->editor()->visualEdit()->setTextCursor(cursor);
        QTest::mouseClick(source, Qt::LeftButton);
        QTRY_COMPARE(session->editor()->mode(), hn::editor::Mode::Source);
        QVERIFY(source->isChecked());
        QVERIFY(!visual->isChecked());
        QCOMPARE(session->editor()->toMarkdownBytes(), original);
        QCOMPARE(session->editor()->visualEdit()->textCursor().selectedText(), QString("Selection"));
        QVERIFY(status->detailText().contains("Source mode"));

        QVERIFY(session->editor()->setMode(hn::editor::Mode::Visual));
        QTRY_VERIFY(visual->isChecked());
        QCOMPARE(session->editor()->toMarkdownBytes(), original);
        QTest::mouseClick(source, Qt::LeftButton);
        QTRY_COMPARE(session->editor()->mode(), hn::editor::Mode::Source);

        window->resize(480, 520);
        QCoreApplication::processEvents();
        auto *back = window->findChild<QPushButton *>("hnBackToNoteButton");
        if (back && back->isVisible()) QTest::mouseClick(back, Qt::LeftButton);
        QTRY_VERIFY(!visual->isVisible() && !source->isVisible());
        QTRY_VERIFY(status->findChild<QLabel *>("hnSourceBadge")->isVisible());
        QVERIFY(status->detailText().contains("Source mode"));

        QTest::keyClicks(session->editor()->activeEdit(), " local");
        lib.write("a.md", "# External version\n");
        controller.repo().reconcileNow();
        QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Conflict, 8000);
        QTRY_VERIFY(status->actionsVisible());
        QVERIFY(status->button("reload")->isVisible());
        QVERIFY(status->button("copy")->isVisible());
        QVERIFY(status->button("replace")->isVisible());
        QVERIFY(!visual->isVisible() && !source->isVisible());
    }
    void scaledWindowsKeepContentAndControlsInside_data() {
        QTest::addColumn<int>("fontSize"); QTest::addColumn<bool>("dark");
        for (int size : {8, 14, 32}) for (bool dark : {false, true})
            QTest::newRow(qPrintable(QString("%1-%2").arg(size).arg(dark ? "dark" : "light"))) << size << dark;
    }
    void scaledWindowsKeepContentAndControlsInside() {
        QFETCH(int, fontSize); QFETCH(bool, dark);
        Lib lib;
        lib.write("projects/identity.md", "# A distinctive project note\n\nSome useful text.\n\n#one #two #three #four #five #six #seven #eight\n");
        lib.write("another.md", "# Another note\n\nSecond note.\n");
        AppController controller(lib.opts()); controller.showOrganizer();
        auto *organizer = controller.organizer();
        controller.openInOrganizer("projects/identity.md");
        organizer->resize(720, 480);
        auto settings = controller.settings(); settings.fontSize = fontSize;
        settings.colorScheme = dark ? "dark" : "light";
        controller.applySettings(settings, controller.prefs());
        QCoreApplication::processEvents();
        QTRY_COMPARE(organizer->model()->rowCount(), 2);
        QCOMPARE(organizer->size(), QSize(720, 480));
        auto *editor = organizer->findChild<QWidget *>("hnEditorColumn"); QVERIFY(editor);
        auto *title = editor->findChild<ui::ElidedLabel *>(); QVERIFY(title);
        QVERIFY2(title->width() >= 48, qPrintable(QString("title width %1").arg(title->width())));
        QVERIFY(editor->rect().contains(inWidget(title, editor)));
        const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        const auto suffix = QString("%1-%2.png").arg(fontSize).arg(dark ? "dark" : "light");
        if (!output.isEmpty()) QVERIFY(organizer->grab().save(output + "/organizer-720-" + suffix));
        controller.openSticky("projects/identity.md");
        auto *sticky = controller.stickyOf("projects/identity.md"); sticky->resize(260, 180);
        QCoreApplication::processEvents();
        QCOMPARE(sticky->size(), QSize(260, 180));
        QVERIFY(sticky->rect().contains(inWidget(sticky->header(), sticky)));
        QVERIFY(sticky->rect().contains(inWidget(sticky->status(), sticky)));
        if (!output.isEmpty()) QVERIFY(sticky->grab().save(output + "/sticky-260-" + suffix));
    }
    void compactOrganizerNavigationKeepsFullNamesAvailableAtLargeText() {
        Lib lib; lib.write("a.md", "# Alpha\n");
        AppController controller(lib.opts()); controller.showOrganizer();
        auto *organizer = controller.organizer();
        organizer->resize(720, 520);
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        QCoreApplication::processEvents();
        QCOMPARE(organizer->size(), QSize(720, 520));

        auto *rail = organizer->findChild<QWidget *>("hnRailColumn"); QVERIFY(rail);
        auto *toggle = organizer->findChild<ui::IconButton *>("hnRailToggle"); QVERIFY(toggle);
        if (toggle->isVisible()) {
            toggle->click(); // expose the compact rail before checking its contents
        } else {
            auto *library = organizer->findChild<QPushButton *>("hnMobileLibraryButton");
            QVERIFY(library && library->isVisible());
            QTest::mouseClick(library, Qt::LeftButton);
        }
        QCoreApplication::processEvents();
        auto *brand = organizer->findChild<QLabel *>("hnBrandName"); QVERIFY(brand);
        QPushButton *newNote = nullptr;
        for (auto *candidate : rail->findChildren<QPushButton *>())
            if (candidate->accessibleName() == QStringLiteral("New note")) newNote = candidate;
        QVERIFY(newNote);
        QCOMPARE(newNote->text(), QStringLiteral("New note"));
        QVERIFY(newNote->fontMetrics().horizontalAdvance(newNote->text()) + newNote->iconSize().width() + 40 <= newNote->width());
        const QString fullBrand = QStringLiteral("Hyprnotes");
        QVERIFY2(brand->fontMetrics().horizontalAdvance(fullBrand) <= brand->width() ||
                 (!brand->isVisible() && brand->accessibleName() == fullBrand && brand->toolTip() == fullBrand),
                 "the brand name must fit or remain available as an accessible compact label");

        QModelIndex allNotes;
        for (int row = 0; row < organizer->rail()->model()->rowCount(); ++row) {
            const auto index = organizer->rail()->model()->index(row, 0);
            if (index.data(Qt::DisplayRole).toString() == QStringLiteral("All notes")) { allNotes = index; break; }
        }
        QVERIFY(allNotes.isValid());
        QCOMPARE(allNotes.data(Qt::AccessibleTextRole).toString(), QStringLiteral("All notes"));
        QCOMPARE(allNotes.data(Qt::ToolTipRole).toString(), QStringLiteral("All notes"));
        const QFont railFont = ui::chromeFont(13, QFont::DemiBold);
        const int countWidth = QFontMetrics(ui::chromeFont(12)).horizontalAdvance(QStringLiteral("1"));
        const int labelSpace = organizer->rail()->viewport()->width() - 32 - ui::chromePx(16) - 10 - countWidth - 8;
        QVERIFY2(QFontMetrics(railFont).horizontalAdvance(QStringLiteral("All notes")) <= labelSpace,
                 "the compact rail must leave enough draw space for the full All notes label");
        const auto screenshotDir = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshotDir.isEmpty()) QVERIFY(organizer->grab().save(screenshotDir + "/organizer-navigation-compact-32.png"));

        organizer->resize(1920, 520);
        QCoreApplication::processEvents();
        QVERIFY(organizer->rail()->viewport()->width() >= 184);
        QVERIFY2(brand->fontMetrics().horizontalAdvance(fullBrand) <= brand->width() ||
                 (!brand->isVisible() && brand->accessibleName() == fullBrand && brand->toolTip() == fullBrand),
                 "the wide organizer must fit or disclose the full brand name");
        const int wideLabelSpace = organizer->rail()->viewport()->width() - 32 - ui::chromePx(16) - 10 - countWidth - 8;
        QVERIFY2(QFontMetrics(railFont).horizontalAdvance(QStringLiteral("All notes")) <= wideLabelSpace,
                 "the wide organizer must leave enough draw space for the full All notes label");
        QCOMPARE(newNote->text(), QStringLiteral("New note"));
        auto *search = organizer->searchEdit();
        const QMargins textMargins = search->textMargins();
        QVERIFY2(search->fontMetrics().horizontalAdvance(search->placeholderText()) + textMargins.left() + textMargins.right() + 16 <= search->width(),
                 "The search hint must fit at large text sizes");
        if (!screenshotDir.isEmpty()) QVERIFY(organizer->grab().save(screenshotDir + "/organizer-navigation-wide-32.png"));
        settings.fontSize = 8;
        controller.applySettings(settings, controller.prefs());
        QCoreApplication::processEvents();
        QCOMPARE(rail->width(), 160);
        QVERIFY(organizer->rect().contains(inWidget(rail, organizer)));
    }
    void stickyLargeTextKeepsHeaderActionsAndIdentityReachable() {
        Lib lib; lib.write("a.md", "# A descriptive note title\n\nBody\n");
        AppController controller(lib.opts()); controller.openSticky("a.md");
        auto *window = controller.stickyOf("a.md"); window->resize(260, 180);
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        QCoreApplication::processEvents();
        auto *header = window->header();
        auto *title = header->findChild<ui::ElidedLabel *>(); QVERIFY(title);
        QVERIFY(title->width() >= 48);
        QCOMPARE(title->accessibleName(), QString("A descriptive note title"));
        QList<QRect> occupied{title->geometry()};
        for (auto *button : header->findChildren<QAbstractButton *>()) {
            if (!button->isVisible()) continue;
            QVERIFY2(header->rect().contains(button->geometry()), qPrintable(button->accessibleName()));
            for (const auto &other : occupied) QVERIFY(!other.intersects(button->geometry()));
            occupied << button->geometry();
        }
        auto *actions = header->findChild<ui::IconButton *>("hnStickyWindowActions");
        QVERIFY(actions && actions->isVisible());
        auto *menu = actions->findChild<QMenu *>(); QVERIFY(menu);
        QStringList names;
        for (auto *action : menu->actions()) names << action->text();
        QVERIFY(names.contains("Move to Organizer"));
        QVERIFY(names.contains("Show on all workspaces"));
        for (auto *action : menu->actions())
            if (action->text() == "Show on all workspaces") action->trigger();
        QCOMPARE(window->workspaceMode(), hn::platform::WorkspaceMode::AllWorkspaces);
        for (auto *action : menu->actions())
            if (action->text() == "Move to Organizer") { action->trigger(); break; }
        QVERIFY(!controller.stickyOf("a.md"));
        QVERIFY(controller.organizer());
        QCOMPARE(controller.organizer()->currentSession()->rel(), QString("a.md"));
    }
    void noMatchesOffersAWorkingClearFiltersAction() {
        Lib lib; lib.write("work/a.md", "# Alpha\n"); lib.write("b.md", "# Beta\n");
        AppController controller(lib.opts()); controller.showOrganizer();
        auto *organizer = controller.organizer();
        QTRY_COMPARE(organizer->model()->rowCount(), 2);
        organizer->setFilter("missing-folder", "missing-tag");
        organizer->searchEdit()->setText("no-such-note"); organizer->runSearchNow();
        QTRY_COMPARE(organizer->model()->rowCount(), 0);
        QPushButton *clear = nullptr;
        ui::EmptyState *empty = nullptr;
        for (auto *state : organizer->findChildren<ui::EmptyState *>())
            if (state->isVisible())
                for (auto *button : state->findChildren<QPushButton *>())
                    if (button->isVisible() && button->text() == "Clear filters") { clear = button; empty = state; }
        QVERIFY(clear);
        if (const auto out = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !out.isEmpty())
            QVERIFY(empty->grab().save(out + "/no-matches.png"));
        clear->setFocus(Qt::TabFocusReason);
        QTest::keyClick(clear, Qt::Key_Space);
        bool openedDialog = false;
        QTimer::singleShot(0, &controller, [&] {
            if (auto *modal = QApplication::activeModalWidget()) { openedDialog = true; modal->close(); }
        });
        clear->click(); // repeated activation while replacement results are still queued
        QCoreApplication::processEvents();
        QVERIFY(!openedDialog);
        QVERIFY(organizer->searchEdit()->text().isEmpty());
        QTRY_COMPARE(organizer->model()->rowCount(), 2);
        QCOMPARE(controller.openNotes().size(), 0); // recovery action must not create a note
    }
    void stickyHeaderStaysReadable_data() {
        QTest::addColumn<bool>("dark"); QTest::addColumn<int>("width");
        for (bool dark : {false, true}) for (int width : {260, 420, 640})
            QTest::newRow(qPrintable(QString("%1-%2").arg(dark ? "dark" : "light").arg(width))) << dark << width;
    }
    void stickyHeaderStaysReadable() {
        QFETCH(bool, dark); QFETCH(int, width);
        Lib lib; lib.write("a.md", "# A note with a longer title\n\nA little room to write.\n");
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.colorScheme = dark ? "dark" : "light";
        controller.applySettings(settings, controller.prefs());
        controller.openSticky("a.md"); auto *window = controller.stickyOf("a.md");
        window->resize(width, 300); QCoreApplication::processEvents();
        QCOMPARE(window->header()->height(), 32);
        auto *title = window->header()->findChild<ui::ElidedLabel *>();
        QVERIFY(title); QVERIFY(title->width() >= 48);
        QList<QRect> occupied{title->geometry()};
        for (auto *button : window->header()->findChildren<QAbstractButton *>()) {
            if (!button->isVisible()) continue;
            QVERIFY(window->header()->rect().contains(button->geometry()));
            for (const auto &other : occupied) QVERIFY(!other.intersects(button->geometry()));
            occupied << button->geometry();
        }
        QCOMPARE(window->chip()->text(), QString("This workspace"));
        window->chip()->click(); QCOMPARE(window->chip()->text(), QString("Pinned"));
        QCoreApplication::processEvents();
        QVERIFY(title->width() >= 48);
        if (window->chip()->isVisible()) {
            QVERIFY(!title->geometry().intersects(window->chip()->geometry()));
            for (auto *button : window->header()->findChildren<QAbstractButton *>())
                if (button != window->chip() && button->isVisible())
                    QVERIFY(!window->chip()->geometry().intersects(button->geometry()));
        } else {
            QVERIFY(window->header()->findChild<ui::IconButton *>("hnStickyWindowActions")->isVisible());
        }
        window->setToolbarShown(true);
        ui::IconButton *format = nullptr;
        for (auto *button : window->header()->findChildren<ui::IconButton *>())
            if (button->accessibleName() == "Formatting toolbar") format = button;
        QVERIFY(format); QCOMPARE(format->toolTip(), QString("Hide formatting toolbar (Esc)"));
        window->setToolbarShown(false);
        QCOMPARE(format->toolTip(), QString("Show formatting toolbar"));
        QCoreApplication::processEvents();
        if (const auto out = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !out.isEmpty())
            QVERIFY(window->grab().save(out + QString("/sticky-%1-%2.png").arg(dark ? "dark" : "light").arg(width)));
    }
    void commandPaletteFitsTinyHostAndRethemesSearch() {
        auto theme = hn::theme::loadTheme("modernist", false); ui::setTheme(theme); hn::theme::applyTheme(theme);
        QWidget host; host.resize(260, 180); host.show();
        QList<hn::app::CommandPalette::Item> items;
        for (int i = 0; i < 20; ++i) items << hn::app::CommandPalette::Item{QString::number(i), QString("Command %1").arg(i), "Plugin", "Ctrl+P"};
        QString selected;
        auto *palette = hn::app::CommandPalette::toggle(&host, items, [&](const QString &id) { selected = id; });
        QTRY_VERIFY(host.rect().contains(palette->geometry()));
        QTest::keyClick(palette->input(), Qt::Key_PageDown);
        QVERIFY(palette->currentId() != "0");
        theme = hn::theme::loadTheme("dracula", true); theme.baseSize = 32;
        ui::setTheme(theme); hn::theme::applyTheme(theme);
        QTRY_COMPARE(host.styleSheet(), hn::theme::styleSheetFor(theme));
        QTRY_COMPARE(palette->input()->palette().color(QPalette::Text), theme.text);
        QTRY_VERIFY(host.rect().contains(palette->geometry()));
        QVERIFY(palette->input()->height() >= palette->input()->fontMetrics().height() + 8);
        if (const auto dir = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !dir.isEmpty()) QVERIFY(host.grab().save(dir + "/palette-260-32.png"));
        const auto expected = palette->currentId();
        QTest::keyClick(palette->input(), Qt::Key_Return); QCOMPARE(selected, expected);
    }
    void swatchPopupClampsToScreenAndKeepsKeyboardChoice() {
        QWidget host; host.show();
        auto *popup = new ui::SwatchPopover(0, &host); QSignalSpy picked(popup, &ui::SwatchPopover::picked);
        const QRect screen = host.screen()->availableGeometry();
        popup->popup(screen.bottomRight() - QPoint(4, 4));
        QVERIFY(screen.contains(popup->geometry()));
        QTest::keyClick(popup, Qt::Key_Right); QTest::keyClick(popup, Qt::Key_Return);
        QCOMPARE(picked.count(), 1); QCOMPARE(picked.first().first().toInt(), 1);
    }
    void wrappingActionsInvalidateAndKeepStyleStatesReadable() {
        auto theme = hn::theme::loadTheme("modernist", false);
        hn::theme::applyTheme(theme); ui::setTheme(theme);
        ui::ActionRow row;
        auto *first = new ui::WrappingButton("Save mine as copy");
        auto *second = new ui::WrappingButton("Replace disk");
        row.addButton(first); row.addButton(second);
        row.resize(220, 240); row.show();
        QTRY_COMPARE(row.styleSheet(), hn::theme::styleSheetFor(theme));
        QTRY_VERIFY(!first->geometry().intersects(second->geometry()));
        second->hide();
        QTRY_COMPARE(row.heightForWidth(220), first->heightForWidth(220));
        first->setText("Save my considerably longer unsaved note as a separate local copy");
        QFont large = first->font(); large.setPixelSize(32); first->setFont(large);
        QTRY_COMPARE(first->height(), first->heightForWidth(first->width()));
        QVERIFY(first->height() > 80);
        first->setText("Readable");
        row.resize(220, 240);
        QTRY_COMPARE(first->height(), first->heightForWidth(first->width()));
        QTest::mouseMove(first, first->rect().center());
        const QImage hovered = first->grab().toImage();
        int lightInk = 0;
        for (int y = 8; y < hovered.height() - 8; ++y) for (int x = 12; x < hovered.width() - 12; ++x)
            if (hovered.pixelColor(x, y).lightness() > 220) ++lightInk;
        QVERIFY2(lightInk > 25, "Hovered wrapped button must retain contrasting text");
        second->show();
        QTRY_VERIFY(!first->geometry().intersects(second->geometry()));
    }
    void failedActionsRemainReachableAndRetrySaves() {
        if (geteuid() == 0) QSKIP("root ignores directory permissions");
        Lib lib; lib.write("a.md", "original\n");
        AppController c(lib.opts()); auto *s = c.openSticky("a.md"); s->setTiming({100, 300});
        QVERIFY(QFile::setPermissions(lib.notes, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        typeText(s, "local"); QTRY_COMPARE(s->state(), NoteSession::State::Failed);
        auto *w = c.stickyOf("a.md"); w->resize(260, 180);
        checkActions(w, {"retry", "discard"});
        QVERIFY(QFile::setPermissions(lib.notes, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        w->status()->button("retry")->click(); QTRY_COMPARE(s->state(), NoteSession::State::Clean);
        QVERIFY(lib.read("a.md").contains("local"));
        QTRY_VERIFY(w->status()->height() <= 40);
    }
    void conflictChoicesFitAtNarrowWidths_data() {
        QTest::addColumn<int>("fontSize");
        QTest::addColumn<QSize>("size");
        for (int font : {14, 18, 32}) for (QSize size : {QSize(260, 180), QSize(260, 300), QSize(360, 300), QSize(560, 480)})
            QTest::newRow(qPrintable(QString("%1-%2x%3").arg(font).arg(size.width()).arg(size.height()))) << font << size;
    }
    void conflictChoicesFitAtNarrowWidths() {
        QFETCH(int, fontSize); QFETCH(QSize, size);
        Lib lib; lib.write("a.md", "original\n");
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = fontSize;
        controller.applySettings(settings, controller.prefs());
        auto *session = controller.openSticky("a.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        session->editor()->setMode(hn::editor::Mode::Source);
        QTest::keyClicks(session->editor()->sourceEdit(), "local ");
        lib.write("a.md", "external\n"); controller.repo().reconcileNow();
        QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Conflict, 8000);
        auto *window = controller.stickyOf("a.md");
        window->resize(size);
        QTRY_COMPARE(window->size(), size);
        QTRY_COMPARE(window->styleSheet(), hn::theme::styleSheetFor(controller.theme()));
        checkActions(window, {"reload", "copy", "replace"});
        if (const auto dir = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !dir.isEmpty())
            QVERIFY(window->grab().save(dir + QString("/conflict-%1-%2x%3.png").arg(fontSize).arg(size.width()).arg(size.height())));
        for (auto *a : window->status()->findChildren<QLabel *>())
            for (auto *b : window->status()->findChildren<QLabel *>())
                if (a != b && a->isVisible() && b->isVisible()) QVERIFY(!a->geometry().intersects(b->geometry()));
        auto *status = window->status();
        QCOMPARE(status->button("reload")->text(), QString("Reload from disk"));
        QCOMPARE(status->button("copy")->text(), QString("Save mine as copy"));
        QCOMPARE(status->button("replace")->text(), QString("Replace disk"));
        status->button("copy")->setFocus(Qt::TabFocusReason);
        QTest::keyClick(status->button("copy"), Qt::Key_Space);
        QTRY_COMPARE(session->state(), NoteSession::State::Clean);
        QCOMPARE(lib.read("a.md"), QByteArray("external\n"));
        QVERIFY(lib.read("a (local copy).md").contains("local"));
        QTRY_VERIFY(!status->actionsVisible());
        QVERIFY(status->height() < 100);
    }
    void removedActionsFitAndCollapseAfterRecreate() {
        Lib lib; lib.write("a.md", "original\n");
        AppController controller(lib.opts());
        auto *s = controller.openSticky("a.md"); s->setTiming({60000, 60000});
        typeText(s, "local");
        QVERIFY(QFile::remove(lib.notes + "/a.md")); controller.repo().reconcileNow();
        QTRY_COMPARE(s->state(), NoteSession::State::Removed);
        auto *w = controller.stickyOf("a.md"); w->resize(260, 180);
        QTRY_COMPARE(w->size(), QSize(260, 180));
        checkActions(w, {"recreate", "discard"});
        w->status()->button("recreate")->click();
        QTRY_COMPARE(s->state(), NoteSession::State::Clean);
        QTRY_VERIFY(w->status()->height() <= 40);
    }
    void organizerColumnsHonorRequestedWidth_data() {
        QTest::addColumn<QSize>("size");
        for (QSize s : {QSize(720, 480), QSize(900, 640), QSize(1100, 740)})
            QTest::newRow(qPrintable(QString::number(s.width()))) << s;
    }
    void organizerColumnsHonorRequestedWidth() {
        QFETCH(QSize, size);
        Lib lib; lib.write("a.md", "alpha\n"); lib.write("b.md", "beta\n");
        AppController c(lib.opts()); c.showOrganizer(); auto *o = c.organizer();
        for (bool selected : {false, true}) {
            if (selected) c.openInOrganizer("a.md");
            o->resize(size); QTRY_COMPARE(o->size(), size);
            auto *rail = o->findChild<QWidget *>("hnRailColumn");
            auto *list = o->findChild<QWidget *>("hnListColumn");
            auto *editor = o->findChild<QWidget *>("hnEditorColumn");
            QVERIFY(rail && list && editor);
            for (auto *column : {rail, list, editor})
                if (column->isVisible()) QVERIFY(o->rect().contains(inWidget(column, o)));
            for (auto pair : {qMakePair(rail, list), qMakePair(rail, editor), qMakePair(list, editor)})
                if (pair.first->isVisible() && pair.second->isVisible())
                    QVERIFY(!inWidget(pair.first, o).intersects(inWidget(pair.second, o)));
            if (editor->isVisible()) QTRY_VERIFY(editor->width() >= 280);
            o->searchEdit()->setText("beta");
            QTRY_COMPARE(o->model()->rowCount(), 1);
            QVERIFY(list->rect().contains(inWidget(o->searchEdit(), list)));
            auto *clear = o->searchEdit()->findChild<QAbstractButton *>();
            QVERIFY(clear && clear->isVisible());
            QVERIFY(o->searchEdit()->rect().contains(clear->geometry()));
            QTest::mouseClick(clear, Qt::LeftButton);
            QTRY_VERIFY(o->searchEdit()->text().isEmpty());
            QTRY_COMPARE(o->model()->rowCount(), 2);
        }
    }
    void compactEmptyStateKeepsTextAndActionsInside_data() {
        QTest::addColumn<int>("fontSize");
        QTest::newRow("14") << 14;
        QTest::newRow("32") << 32;
    }
    void compactEmptyStateKeepsTextAndActionsInside() {
        QFETCH(int, fontSize);
        auto theme = hn::theme::loadTheme("modernist", false); theme.baseSize = fontSize;
        ui::setTheme(theme); hn::theme::applyTheme(theme);
        ui::EmptyState empty;
        empty.setContent(ui::Art::Note, "A long title for a small pane", "Keep this useful explanation readable.", "Create a new note", "Choose another folder");
        empty.resize(184, 400); empty.show(); empty.activateWindow();
        QTRY_COMPARE(empty.size(), QSize(184, 400));
        QTRY_COMPARE(empty.styleSheet(), hn::theme::styleSheetFor(theme));
        auto *scroll = empty.findChild<QScrollArea *>();
        QWidget *content = scroll ? scroll->widget() : &empty;
        QWidget *viewport = scroll ? scroll->viewport() : &empty;
        for (auto *child : content->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
            if (child->isVisible()) QVERIFY2(content->rect().contains(child->geometry()), qPrintable(child->metaObject()->className()));
        const auto labels = empty.findChildren<QLabel *>();
        QCOMPARE(labels.size(), 2);
        QCOMPARE(labels[0]->text(), QString("A long title for a small pane"));
        QCOMPARE(labels[1]->text(), QString("Keep this useful explanation readable."));
        QCOMPARE(labels[0]->font().pixelSize(), fontSize + 4);
        QCOMPARE(labels[1]->font().pixelSize(), qMax(13, fontSize - 1));
        for (auto *label : labels) {
            QVERIFY(label->wordWrap());
            QVERIFY(label->height() >= label->heightForWidth(label->width()));
        }
        const auto buttons = empty.findChildren<QPushButton *>();
        QCOMPARE(buttons.size(), 2);
        for (auto *button : buttons) {
            QVERIFY(button->isVisible());
            QCOMPARE(button->font().pixelSize(), fontSize);
            QVERIFY(button->height() >= button->heightForWidth(button->width()));
        }
        if (fontSize == 32) {
            QVERIFY(scroll);
            QVERIFY(empty.rect().contains(inWidget(scroll, &empty)));
            QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
            QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
            scroll->setFocus(Qt::TabFocusReason);
            QTRY_VERIFY(scroll->hasFocus());
            QTest::keyClick(scroll, Qt::Key_PageDown);
            QCOMPARE(scroll->verticalScrollBar()->value(), scroll->verticalScrollBar()->maximum());
            QTest::keyClick(scroll, Qt::Key_PageUp);
            QCOMPARE(scroll->verticalScrollBar()->value(), 0);
            QVERIFY(viewport->rect().contains(inWidget(labels.first(), viewport)));
        } else if (scroll) QCOMPARE(scroll->verticalScrollBar()->maximum(), 0);
        buttons.first()->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(buttons.first()->hasFocus());
        QTRY_VERIFY(viewport->rect().contains(inWidget(buttons.first(), viewport)));
        QTest::keyClick(buttons.first(), Qt::Key_Tab);
        QTRY_VERIFY(buttons.last()->hasFocus());
        QTRY_VERIFY(viewport->rect().contains(inWidget(buttons.last(), viewport)));
        QSignalSpy primary(&empty, &ui::EmptyState::primaryClicked), secondary(&empty, &ui::EmptyState::secondaryClicked);
        QTest::keyClick(buttons.last(), Qt::Key_Space); QCOMPARE(secondary.count(), 1);
        QTest::keyClick(buttons.last(), Qt::Key_Backtab);
        QTRY_VERIFY(buttons.first()->hasFocus());
        QTRY_VERIFY(viewport->rect().contains(inWidget(buttons.first(), viewport)));
        QTest::keyClick(buttons.first(), Qt::Key_Space); QCOMPARE(primary.count(), 1);
        if (scroll) {
            empty.resize(184, 1200); QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
            empty.resize(184, 400);
            if (fontSize == 32) QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
            theme.baseSize = 14; ui::setTheme(theme); hn::theme::applyTheme(theme);
            QTRY_COMPARE(scroll->verticalScrollBar()->maximum(), 0);
        }
    }
    void stickyKeyboardFormattingRevealsAndFocusesToolbar() {
        Lib lib; lib.write("a.md", "hello world\n");
        AppController c(lib.opts()); auto *s = c.openSticky("a.md"); auto *w = c.stickyOf("a.md");
        ui::IconButton *format = nullptr;
        for (auto *button : w->findChildren<ui::IconButton *>())
            if (button->accessibleName() == "Formatting toolbar") format = button;
        QVERIFY(format);
        QTRY_VERIFY(w->isActiveWindow());
        format->setFocus(Qt::TabFocusReason); QTRY_VERIFY(format->hasFocus());
        QTest::keyClick(format, Qt::Key_Space);
        QVERIFY(w->toolbarShown());
        QVERIFY(s->toolbar()->isAncestorOf(QApplication::focusWidget()));
    }
};
int main(int argc, char **argv) {
    PolishProfile profile;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv); app.setQuitOnLastWindowClosed(false);
    AppLayoutPolishTest test; return QTest::qExec(&test, argc, argv);
}
#include "app_layout_polish_test.moc"
