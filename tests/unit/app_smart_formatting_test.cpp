#include "app_test_util.h"
#include "settings_dialog.h"
#include <QComboBox>
#include <QPushButton>
#include <QJsonDocument>
#include <QCheckBox>
#include <QListWidget>
#include <QScrollArea>
#include <QDir>
#include <QStyleOptionButton>
#include <QStyle>
#include <QTextBlock>

using namespace apptest;
using namespace hn::theme;

class AppSmartFormattingTest : public QObject {
    Q_OBJECT
private slots:
    void completeStickyKeepsFeedbackAndEditorReachableAtMinimumLargeText() {
        Lib lib; lib.write("one.md", "");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.fontSize = 32;
        settings.colorScheme = "dark";
        settings.smartFormatting.mode = SmartMode::Basic;
        AppPrefs prefs; prefs.fontSize = 32;
        controller.applySettings(settings, prefs);
        controller.openSticky("one.md");
        auto *window = controller.stickyOf("one.md");
        QVERIFY(window);
        window->resize(260, 180);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->activateWindow();
        auto *editor = controller.session("one.md")->editor();
        editor->focusEditor();
        auto *visual = editor->visualEdit();
        QTRY_VERIFY(visual->hasFocus());
        QTest::keyClicks(visual, "Tasks:");
        QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Call");
        QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Email");
        QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton *>("smartKeepButton"), 4000);
        QCOMPARE(window->size(), QSize(260, 180));
        const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(window->grab().save(screenshots + "/smart-sticky-dark32.png"));
        }
        for (const char *name : {"smartKeepButton", "smartUndoButton", "smartDismissButton"}) {
            auto *button = editor->findChild<QPushButton *>(QString::fromLatin1(name));
            QVERIFY(button);
            QVERIFY(window->rect().contains(QRect(button->mapTo(window, QPoint()), button->size())));
            QTRY_VERIFY(button->height() >= button->fontMetrics().height());
        }
        QTRY_VERIFY(visual->viewport()->height() >= visual->fontMetrics().height());
        QTRY_VERIFY2(visual->cursorRect().top() >= 0,
            qPrintable(QString("cursor top=%1 height=%2, viewport=%3").arg(visual->cursorRect().top()).arg(visual->cursorRect().height()).arg(visual->viewport()->height())));
        QTRY_VERIFY(visual->cursorRect().bottom() < visual->viewport()->height());
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(window->grab().save(screenshots + "/smart-sticky-dark32.png"));
        }
        const QByteArray bytes = editor->toMarkdownBytes();
        const int revision = editor->revision();
        auto *keep = editor->findChild<QPushButton *>("smartKeepButton");
        auto *undo = editor->findChild<QPushButton *>("smartUndoButton");
        QTest::keyClick(visual, Qt::Key_F6);
        QTRY_VERIFY(keep->hasFocus());
        QTest::keyClick(keep, Qt::Key_Tab);
        QVERIFY(undo->hasFocus());
        QTest::keyClick(undo, Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY(keep->hasFocus());
        QTest::keyClick(keep, Qt::Key_Escape);
        QVERIFY(visual->hasFocus());
        QCOMPARE(editor->toMarkdownBytes(), bytes);
        QCOMPARE(editor->revision(), revision);
        editor->showFind(true);
        QTRY_VERIFY(!editor->findChild<QWidget *>("smartFormattingFeedback")->isVisible());
        QVERIFY(visual->extraSelections().isEmpty());
        auto *query = editor->findChild<QWidget *>("findQuery");
        QVERIFY(query);
        QTest::keyClick(query, Qt::Key_Escape);
        QTRY_VERIFY(editor->findChild<QWidget *>("smartFormattingFeedback")->isVisible());
        QVERIFY(!visual->extraSelections().isEmpty());
        QCOMPARE(editor->toMarkdownBytes(), bytes);
        QCOMPARE(editor->revision(), revision);
    }
    void keyboardFeedbackActivationSurvivesStickyFocusCallbacks_data() {
        QTest::addColumn<int>("tabs");
        QTest::addColumn<QSize>("windowSize");
        QTest::addColumn<int>("pixels");
        const QStringList actions{"keep", "undo", "dismiss", "disable-focused", "source-focused"};
        for (int action = 0; action < actions.size(); ++action) {
            QTest::newRow(actions[action].toLatin1().constData()) << action << QSize(260, 180) << 32;
            QTest::newRow((actions[action] + "-default").toLatin1().constData()) << action << QSize(360, 300) << 14;
            QTest::newRow((actions[action] + "-roomy").toLatin1().constData()) << action << QSize(640, 480) << 32;
        }
    }
    void keyboardFeedbackActivationSurvivesStickyFocusCallbacks() {
        QFETCH(int, tabs); QFETCH(QSize, windowSize); QFETCH(int, pixels);
        Lib lib; lib.write("one.md", "");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.fontSize = pixels; settings.colorScheme = "dark";
        settings.smartFormatting.mode = SmartMode::Basic;
        AppPrefs prefs; prefs.fontSize = pixels;
        controller.applySettings(settings, prefs);
        controller.openSticky("one.md");
        auto *window = controller.stickyOf("one.md");
        QVERIFY(window); window->resize(windowSize);
        QVERIFY(QTest::qWaitForWindowExposed(window)); window->activateWindow();
        QCOMPARE(window->size(), windowSize);
        auto *editor = controller.session("one.md")->editor();
        auto *visual = editor->visualEdit(); editor->focusEditor();
        QTRY_VERIFY(visual->hasFocus());
        const int initialUnrecorded = editor->recorder().unrecorded();
        QTest::keyClicks(visual, "Tasks:"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Call"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Email");
        QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton *>("smartKeepButton"), 4000);
        QPointer<QWidget> bar = editor->findChild<QWidget *>("smartFormattingFeedback");
        const QByteArray before = editor->toMarkdownBytes();
        const QString wording = visual->toPlainText();
        const int revision = editor->revision();
        const int historyPosition = editor->history().position();
        QCOMPARE(editor->recorder().unrecorded(), initialUnrecorded);
        QTest::keyClick(visual, Qt::Key_F6);
        QTRY_VERIFY(editor->findChild<QPushButton *>("smartKeepButton")->hasFocus());
        for (int n = 0; n < (tabs < 3 ? tabs : 0); ++n) QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        auto *focused = qobject_cast<QPushButton *>(QApplication::focusWidget());
        QVERIFY(focused && bar->isAncestorOf(focused));
        if (tabs < 3) QTest::keyClick(focused, Qt::Key_Space);
        else if (tabs == 3) {
            settings.smartFormatting.mode = SmartMode::Off;
            controller.applySettings(settings, prefs);
        }
        else QVERIFY(editor->setMode(hn::editor::Mode::Source));
        QVERIFY(bar.isNull());
        if (tabs < 3) QTRY_VERIFY(visual->hasFocus());
        QCOMPARE(visual->toPlainText(), wording);
        if (tabs == 1) QVERIFY(!visual->document()->findBlockByNumber(1).textList());
        else QCOMPARE(editor->toMarkdownBytes(), before);
        if (tabs == 0 || tabs == 2 || tabs == 3) {
            QCOMPARE(editor->revision(), revision);
            QCOMPARE(editor->history().position(), historyPosition);
        }
        QCOMPARE(editor->recorder().unrecorded(), initialUnrecorded);
        QVERIFY(window->isVisible());
    }
    void compactFeedbackSharesSpaceWithOpenFormattingToolbar()
    {
        Lib lib; lib.write("one.md", "");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.fontSize = 32; settings.colorScheme = "dark";
        settings.smartFormatting.mode = SmartMode::Basic;
        AppPrefs prefs; prefs.fontSize = 32;
        controller.applySettings(settings, prefs);
        controller.openSticky("one.md");
        auto *window = controller.stickyOf("one.md");
        QVERIFY(window); window->resize(260, 180);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->activateWindow();
        window->setToolbarShown(true);
        auto *editor = controller.session("one.md")->editor();
        auto *visual = editor->visualEdit(); editor->focusEditor();
        QTRY_VERIFY(visual->hasFocus());
        QTest::keyClicks(visual, "Tasks:"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Call"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Email");
        QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton *>("smartKeepButton"), 4000);
        auto *bar = editor->findChild<QWidget *>("smartFormattingFeedback");
        auto checkVisibleControls = [&] {
            for (const char *name : {"smartKeepButton", "smartUndoButton", "smartDismissButton"}) {
                auto *button = editor->findChild<QPushButton *>(name);
                QVERIFY(button && button->isVisible());
                QTRY_VERIFY(editor->rect().contains(QRect(button->mapTo(editor, QPoint()), button->size())));
            }
            QCOMPARE(window->size(), QSize(260, 180));
            QTRY_VERIFY(visual->cursorRect().top() >= 0);
            QTRY_VERIFY(visual->cursorRect().bottom() < visual->viewport()->height());
        };
        QTRY_VERIFY(bar->isVisible());
        auto *firstKeep = editor->findChild<QPushButton *>("smartKeepButton");
        QTRY_VERIFY_WITH_TIMEOUT(editor->rect().contains(QRect(firstKeep->mapTo(editor, QPoint()), firstKeep->size())), 1000);
        checkVisibleControls();
        QTRY_VERIFY(!window->toolbarShown());
        const QByteArray bytes = editor->toMarkdownBytes();
        const int revision = editor->revision();
        window->setToolbarShown(true);
        QTRY_VERIFY(window->toolbarShown());
        QTRY_VERIFY(!bar->isVisible());
        QTest::keyClick(visual, Qt::Key_F6);
        auto *keep = editor->findChild<QPushButton *>("smartKeepButton");
        QTRY_VERIFY(keep->hasFocus());
        QTRY_VERIFY(!window->toolbarShown()); checkVisibleControls();
        auto *undo = editor->findChild<QPushButton *>("smartUndoButton");
        auto *dismiss = editor->findChild<QPushButton *>("smartDismissButton");
        QTest::keyClick(keep, Qt::Key_Tab); QVERIFY(undo->hasFocus()); checkVisibleControls();
        QTest::keyClick(undo, Qt::Key_Tab); QVERIFY(dismiss->hasFocus()); checkVisibleControls();
        QTest::keyClick(dismiss, Qt::Key_Backtab, Qt::ShiftModifier); QVERIFY(undo->hasFocus()); checkVisibleControls();
        QTest::keyClick(undo, Qt::Key_Escape); QVERIFY(visual->hasFocus());
        window->resize(640, 480); window->setToolbarShown(true);
        QTRY_VERIFY(window->toolbarShown()); QTRY_VERIFY(bar->isVisible());
        window->resize(260, 180);
        QTRY_VERIFY(!bar->isVisible());
        editor->focusEditor(); QTest::keyClick(visual, Qt::Key_F6);
        QTRY_VERIFY(bar->isVisible()); QTRY_VERIFY(keep->hasFocus()); checkVisibleControls();
        QCOMPARE(editor->toMarkdownBytes(), bytes); QCOMPARE(editor->revision(), revision);
        const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(window->grab().save(screenshots + "/compact-feedback-formatting-priority.png"));
        }
        window->setToolbarShown(true); QTRY_VERIFY(!bar->isVisible());
        QVERIFY(controller.popIn("one.md"));
        QTRY_VERIFY(controller.organizer() && editor->window() == controller.organizer());
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(editor->toMarkdownBytes(), bytes);
    }
    void feedbackButtonsFitTheApplicationStyle_data() {
        QTest::addColumn<int>("pixels");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<int>("width");
        QTest::newRow("light14") << 14 << false << 640;
        QTest::newRow("dark14") << 14 << true << 640;
        QTest::newRow("light32") << 32 << false << 640;
        QTest::newRow("dark32") << 32 << true << 640;
        QTest::newRow("compact32") << 32 << true << 260;
    }
    void feedbackButtonsFitTheApplicationStyle() {
        QFETCH(int, pixels); QFETCH(bool, dark); QFETCH(int, width);
        Lib lib; lib.write("one.md", "");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.fontSize = pixels;
        settings.colorScheme = dark ? "dark" : "light";
        settings.smartFormatting.mode = SmartMode::Basic;
        AppPrefs prefs; prefs.fontSize = pixels;
        controller.applySettings(settings, prefs);
        controller.openSticky("one.md");
        auto *window = controller.stickyOf("one.md");
        QVERIFY(window);
        window->resize(width, width == 260 ? 180 : 480);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->activateWindow();
        auto *editor = controller.session("one.md")->editor();
        editor->focusEditor();
        auto *visual = editor->visualEdit();
        QTRY_VERIFY(visual->hasFocus());
        QTest::keyClicks(visual, "Tasks:"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Call"); QTest::keyClick(visual, Qt::Key_Return);
        QTest::keyClicks(visual, "Email");
        QTRY_VERIFY_WITH_TIMEOUT(editor->findChild<QPushButton *>("smartKeepButton"), 4000);
        auto *bar = editor->findChild<QWidget *>("smartFormattingFeedback");
        QTRY_VERIFY(bar->isVisible());
        for (const char *name : {"smartKeepButton", "smartUndoButton", "smartDismissButton"}) {
            auto *button = editor->findChild<QPushButton *>(name);
            QVERIFY(button);
            button->ensurePolished();
            for (const bool focus : {false, true}) {
                if (focus) button->setFocus(); else visual->setFocus();
                QStyleOptionButton option;
                option.initFrom(button); option.text = button->text();
                option.icon = button->icon(); option.iconSize = button->iconSize();
                const QRect content = button->style()->subElementRect(QStyle::SE_PushButtonContents, &option, button);
                const QSize glyph = button->text().isEmpty() ? button->iconSize()
                    : QSize(button->fontMetrics().horizontalAdvance(button->text()), button->fontMetrics().height());
                QVERIFY2(content.width() >= glyph.width(), qPrintable(QString("%1 content width %2, glyph width %3").arg(name).arg(content.width()).arg(glyph.width())));
                QVERIFY2(content.height() >= glyph.height(), qPrintable(QString("%1 content height %2, glyph height %3").arg(name).arg(content.height()).arg(glyph.height())));
                QVERIFY(bar->rect().contains(QRect(button->mapTo(bar, QPoint()), button->size())));
            }
        }
        const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(window->grab().save(screenshots + QString("/feedback-buttons-%1-%2-%3.png").arg(pixels).arg(dark).arg(width)));
        }
    }
    void smartSettingsControlsStayReachableAtLargeText() {
        for (const int pixels : {14, 32}) {
            Lib lib;
            AppController controller(lib.opts());
            Settings settings = controller.settings();
            settings.fontSize = pixels;
            settings.colorScheme = "dark";
            AppPrefs prefs; prefs.fontSize = pixels;
            controller.applySettings(settings, prefs);
            SettingsDialog dialog(&controller);
            dialog.showTab(1);
            dialog.resize(640, 480);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            QCOMPARE(dialog.size(), QSize(640, 480));
            auto *mode = dialog.findChild<QComboBox *>("hnSmartFormattingMode");
            QVERIFY(mode);
            QScrollArea *scroll = nullptr;
            for (QWidget *parent = mode->parentWidget(); parent; parent = parent->parentWidget())
                if ((scroll = qobject_cast<QScrollArea *>(parent))) break;
            QVERIFY(scroll);
            for (const char *name : {"hnSmartFormattingMode", "hnSmartFormattingReset", "hnSmartRuleContext",
                                     "hnSmartRuleStyle", "hnSmartRuleForbid", "hnSmartRuleAdd", "hnSmartRuleRemove"}) {
                auto *control = dialog.findChild<QWidget *>(QString::fromLatin1(name));
                QVERIFY(control);
                control->setFocus();
                scroll->ensureWidgetVisible(control);
                QTRY_VERIFY(scroll->viewport()->rect().contains(QRect(control->mapTo(scroll->viewport(), QPoint()), control->size())));
                QVERIFY(control->hasFocus());
            }
            const QString screenshots = qEnvironmentVariable("HN_SCREENSHOT_DIR");
            if (!screenshots.isEmpty()) {
                QDir().mkpath(screenshots);
                QVERIFY(dialog.grab().save(screenshots + QString("/smart-settings-%1.png").arg(pixels)));
            }
        }
    }
    void fixedRulesCanBeAddedPausedAndConflictsRefused() {
        Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        auto *context = dialog.findChild<QComboBox *>("hnSmartRuleContext");
        auto *style = dialog.findChild<QComboBox *>("hnSmartRuleStyle");
        auto *forbid = dialog.findChild<QCheckBox *>("hnSmartRuleForbid");
        auto *add = dialog.findChild<QPushButton *>("hnSmartRuleAdd");
        auto *rules = dialog.findChild<QListWidget *>("hnSmartFormattingRules");
        QVERIFY(context && style && forbid && add && rules);
        context->setCurrentIndex(context->findData(int(SmartContext::Section)));
        style->setCurrentIndex(style->findData(int(SmartStyle::H2)));
        add->click();
        QCOMPARE(controller.settings().smartFormatting.rules.size(), 1);
        style->setCurrentIndex(style->findData(int(SmartStyle::H3)));
        add->click();
        QCOMPARE(controller.settings().smartFormatting.rules.size(), 1);
        QVERIFY(!dialog.note().isEmpty());
        rules->item(0)->setCheckState(Qt::Unchecked);
        QVERIFY(!controller.settings().smartFormatting.rules[0].enabled);
        context->setCurrentIndex(context->findData(-1));
        style->setCurrentIndex(style->findData(int(SmartStyle::Italic)));
        forbid->setChecked(true);
        add->click();
        QCOMPARE(controller.settings().smartFormatting.rules.size(), 2);
        const auto global = controller.settings().smartFormatting.rules[1];
        QCOMPARE(global.context, -1);
        QVERIFY(global.forbid);
        Config reloaded(lib.cfg);
        QVERIFY(reloaded.settings().smartFormatting == controller.settings().smartFormatting);
    }
    void settingsModeIsExplicitAndPersists() {
        Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        auto *mode = dialog.findChild<QComboBox *>("hnSmartFormattingMode");
        QVERIFY(mode);
        QCOMPARE(mode->count(), 4);
        QCOMPARE(mode->currentIndex(), 0);
        mode->setCurrentIndex(2);
        QCOMPARE(controller.settings().smartFormatting.mode, SmartMode::Personalized);
        Config reloaded(lib.cfg);
        QCOMPARE(reloaded.settings().smartFormatting.mode, SmartMode::Personalized);
    }
    void feedbackMergesAndBasicDoesNotTrain() {
        Lib lib; lib.write("one.md", "# One\n"); lib.write("two.md", "# Two\n");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.smartFormatting.mode = SmartMode::Personalized;
        controller.applySettings(settings, controller.prefs());
        controller.openSticky("one.md", false);
        controller.openSticky("two.md", false);
        auto *one = controller.session("one.md")->editor();
        auto *two = controller.session("two.md")->editor();
        constexpr int score = int(SmartContext::Section) * 13 + int(SmartStyle::H3);
        one->smartFormattingFeedback(SmartContext::Section, SmartStyle::H3, SmartFeedback::Manual,
                                     SmartMode::Personalized, 0);
        two->smartFormattingFeedback(SmartContext::Section, SmartStyle::H3, SmartFeedback::Keep,
                                     SmartMode::Personalized, 0);
        QCOMPARE(controller.settings().smartFormatting.scores[score], 7);
        const auto before = controller.settings().smartFormatting;
        one->smartFormattingFeedback(SmartContext::Section, SmartStyle::H3, SmartFeedback::Keep,
                                     SmartMode::Basic, 0);
        QVERIFY(controller.settings().smartFormatting == before);
        Config loaded(lib.cfg);
        QVERIFY(loaded.settings().smartFormatting == before);
        settings = controller.settings();
        settings.smartFormatting.mode = SmartMode::Basic;
        controller.applySettings(settings, controller.prefs());
        const auto basic = controller.settings().smartFormatting;
        one->smartFormattingFeedback(SmartContext::Section, SmartStyle::H3, SmartFeedback::Keep,
                                     SmartMode::Personalized, 0);
        QVERIFY(controller.settings().smartFormatting == basic);
        QCOMPARE(lib.read("one.md"), QByteArray("# One\n"));
        QCOMPARE(lib.read("two.md"), QByteArray("# Two\n"));
    }
    void resetPreservesRulesAndRejectsOutstandingFeedback() {
        Lib lib; lib.write("one.md", "# One\n");
        AppController controller(lib.opts());
        Settings settings = controller.settings();
        settings.smartFormatting.mode = SmartMode::Personalized;
        settings.smartFormatting.scores[2] = 12;
        settings.smartFormatting.seenStyles[2] = true;
        settings.smartFormatting.rules = {{int(SmartContext::Section), SmartStyle::H2, false, true}};
        controller.applySettings(settings, controller.prefs());
        controller.openSticky("one.md", false);
        auto *editor = controller.session("one.md")->editor();
        SettingsDialog dialog(&controller);
        auto *reset = dialog.findChild<QPushButton *>("hnSmartFormattingReset");
        QVERIFY(reset);
        reset->click();
        QCOMPARE(controller.settings().smartFormatting.scores[2], 0);
        QVERIFY(!controller.settings().smartFormatting.seenStyles[2]);
        QCOMPARE(controller.settings().smartFormatting.rules.size(), 1);
        constexpr int taskScore = int(SmartContext::Tasks) * 13 + int(SmartStyle::Check);
        editor->smartFormattingFeedback(SmartContext::Tasks, SmartStyle::Check, SmartFeedback::Keep,
                                        SmartMode::Personalized, 0);
        QCOMPARE(controller.settings().smartFormatting.scores[taskScore], 0);
        QVERIFY(!controller.settings().smartFormatting.seenStyles[taskScore]);
        QCOMPARE(controller.settings().smartFormatting.observations, quint32(0));
        editor->smartFormattingFeedback(SmartContext::Tasks, SmartStyle::Check, SmartFeedback::Keep,
                                        SmartMode::Personalized, 1);
        QCOMPARE(controller.settings().smartFormatting.scores[taskScore], 3);
        QVERIFY(controller.settings().smartFormatting.seenStyles[taskScore]);
    }
};

QTEST_MAIN(AppSmartFormattingTest)
#include "app_smart_formatting_test.moc"
