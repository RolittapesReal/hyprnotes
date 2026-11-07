#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "settings_dialog.h"
#include <hn/theme/theme_io.h>
#include <QCheckBox>
#include <QComboBox>
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QApplication>
#include <QHeaderView>
#include <QFileDialog>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QLayout>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QTimer>
#include <QWindow>

using namespace hn::app;

namespace {
QString sizeTheme(PolishProfile &profile) {
    const QString path = profile.dir.filePath("size.json");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) qFatal("Cannot write theme fixture");
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"name", "size-fixture"},
        {"light", QJsonObject{{"baseSize", 15}}}, {"dark", QJsonObject{{"baseSize", 19}}}}).toJson());
    return path;
}

}

class SettingsPolishTest : public QObject {
    Q_OBJECT
private slots:
    // A stale displayed size must never become an override through an unrelated edit.
    void importedDefaultSizeIsShownWithoutCreatingAnOverride() {
        PolishProfile profile;
        const QString path = sizeTheme(profile);
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings();
        settings.colorScheme = "light";
        settings.fontSize = 0;
        auto prefs = controller.prefs(); prefs.fontSize = 0;
        controller.applySettings(settings, prefs);
        SettingsDialog dialog(&controller);
        dialog.show();
        QVERIFY(dialog.importThemeFile(path));
        const QString imported = dialog.note();
        QCOMPARE(controller.theme().baseSize, 15);
        QCOMPARE(dialog.fontSpin()->value(), 15);
        QCOMPARE(controller.settings().fontSize, 0);
        dialog.motionBox()->setChecked(!dialog.motionBox()->isChecked());
        QCOMPARE(controller.settings().fontSize, 0);
        QCOMPARE(dialog.note(), imported);
        dialog.schemeBox()->setCurrentIndex(2);
        QCOMPARE(controller.theme().baseSize, 19);
        QCOMPARE(dialog.fontSpin()->value(), 19);
        QCOMPARE(controller.settings().fontSize, 0);
        QCOMPARE(dialog.note(), imported);
        dialog.fontSpin()->setValue(18);
        QCOMPARE(controller.settings().fontSize, 18);
        dialog.themeBox()->setCurrentIndex(dialog.themeBox()->findText("nord"));
        QCOMPARE(dialog.fontSpin()->value(), 18);
        QCOMPARE(controller.settings().fontSize, 18);
    }

    void externalChangesAndDefaultResetPreserveMessagesWithoutApplyLoops() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.show();
        QVERIFY(dialog.importThemeFile(sizeTheme(profile)));
        const QString message = dialog.note();
        QVERIFY(!message.isEmpty());
        QSignalSpy changed(&controller, &AppController::themeChanged);
        for (int px : {8, 18, 32}) {
            auto settings = controller.settings();
            settings.fontSize = px;
            settings.colorScheme = "dark";
            controller.applySettings(settings, controller.prefs());
            QCOMPARE(dialog.fontSpin()->value(), px);
            QCOMPARE(dialog.schemeBox()->currentIndex(), 2);
            QCOMPARE(dialog.note(), message);
        }
        QCOMPARE(changed.size(), 3);
        auto *reset = dialog.findChild<QPushButton *>("hnThemeDefaultSize");
        QVERIFY(reset);
        reset->click();
        QCOMPARE(controller.settings().fontSize, 0);
        QCOMPARE(controller.prefs().fontSize, 0);
        QCOMPARE(dialog.fontSpin()->value(), 19);
        dialog.trayBox()->setChecked(!dialog.trayBox()->isChecked());
        QCOMPARE(controller.settings().fontSize, 0);

        // The real config watcher also updates an already open dialog.
        hn::theme::Config external(lib.cfg);
        auto settings = controller.settings();
        settings.theme = "dracula"; settings.colorScheme = "light"; settings.fontSize = 8;
        QVERIFY(external.save(settings));
        QTRY_COMPARE(controller.settings().theme, QString("dracula"));
        QTRY_COMPARE(dialog.fontSpin()->value(), 8);
        QCOMPARE(dialog.themeBox()->currentText(), QString("dracula"));
        QCOMPARE(dialog.schemeBox()->currentIndex(), 1);
        dialog.motionBox()->setChecked(!dialog.motionBox()->isChecked());
        QCOMPARE(controller.settings().fontSize, 8);
    }

    void settingsMinimumSizeHasScrollableAppearanceAndClose() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();
        QTRY_COMPARE(dialog.size(), QSize(520, 460));
        auto *scroll = qobject_cast<QScrollArea *>(dialog.tabs()->widget(0));
        QVERIFY(scroll);
        QVERIFY(scroll->widgetResizable());
        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        scroll->ensureWidgetVisible(dialog.motionBox());
        QTRY_VERIFY(scroll->viewport()->rect().contains(inWidget(dialog.motionBox(), scroll->viewport())));
        auto *close = dialog.findChild<QPushButton *>("hnSettingsClose");
        auto *title = dialog.findChild<QLabel *>("hnSettingsTitle");
        QVERIFY(close && title && close->isVisible() && title->isVisible());
        QVERIFY(dialog.rect().contains(inWidget(close, &dialog)));
        QTest::mouseClick(close, Qt::LeftButton);
        QTRY_VERIFY(!dialog.isVisible());
    }

    void compactPageSelectorKeepsAllPagesReachableAcrossResizeAndReset_data() {
        QTest::addColumn<bool>("animateCombo");
        QTest::newRow("combo-animation-disabled") << false;
        QTest::newRow("combo-animation-enabled") << true;
    }

    void compactPageSelectorKeepsAllPagesReachableAcrossResizeAndReset() {
        QFETCH(bool, animateCombo);
        PolishProfile profile;
        IsolatedScreenGeometry screen;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();

        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        auto *title = dialog.findChild<QLabel *>("hnSettingsTitle");
        QVERIFY(selector);
        QVERIFY(title);
        QTRY_VERIFY(selector->isVisible());
        QCOMPARE(selector->count(), 6);
        QVERIFY(!dialog.tabs()->tabBar()->isVisible());
        QCOMPARE(selector->accessibleName(), QString("Settings pages"));
        for (int index = 0; index < selector->count(); ++index) {
            selector->setCurrentIndex(index);
            QTRY_COMPARE(dialog.tabs()->currentIndex(), index);
            QCOMPARE(selector->currentIndex(), index);
            QApplication::processEvents();
            for (auto *fade : dialog.findChildren<hn::app::ui::FadeOverlay *>())
                QTRY_VERIFY(!fade->running());
            const QRect selectorRect = inWidget(selector, &dialog);
            const QRect titleRect = inWidget(title, &dialog);
            QVERIFY(dialog.rect().contains(selectorRect));
            QVERIFY(selector->height() >= selector->fontMetrics().height() + 8);
            QVERIFY(!selectorRect.intersects(titleRect));
            if (const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !output.isEmpty())
                QVERIFY(dialog.grab().save(output + QString("/settings-520-32-page%1.png").arg(index)));
        }

        selector->setFocus();
        QTest::keyClick(selector, Qt::Key_Home);
        QTRY_COMPARE(dialog.tabs()->currentIndex(), 0);
        QTest::keyClick(selector, Qt::Key_Down);
        QTRY_COMPARE(dialog.tabs()->currentIndex(), 1);
        const bool previousGeneralEffect = QApplication::isEffectEnabled(Qt::UI_General);
        QApplication::setEffectEnabled(Qt::UI_General, true);
        const bool previousComboEffect = QApplication::isEffectEnabled(Qt::UI_AnimateCombo);
        const auto restoreEffects = qScopeGuard([=] {
            QApplication::setEffectEnabled(Qt::UI_AnimateCombo, previousComboEffect);
            QApplication::setEffectEnabled(Qt::UI_General, previousGeneralEffect);
        });
        QApplication::setEffectEnabled(Qt::UI_AnimateCombo, animateCombo);
        selector->showPopup();
        auto *popup = selector->view();
        QTRY_VERIFY(popup->isVisible());
        const QRect pluginsItem = popup->visualRect(popup->model()->index(3, 0));
        QVERIFY(pluginsItem.isValid());
        QTRY_VERIFY(popup->viewport()->rect().contains(pluginsItem));
        QTest::mouseClick(popup->viewport(), Qt::LeftButton, Qt::NoModifier, pluginsItem.center());
        QTRY_COMPARE(dialog.tabs()->currentIndex(), 3);

        dialog.resize(840, 720);
        QTRY_COMPARE(selector->isVisible(), !dialog.tabs()->tabBar()->isVisible());
        QCOMPARE(dialog.tabs()->currentIndex(), 3);
        dialog.resize(520, 460);
        QTRY_VERIFY(selector->isVisible());
        QCOMPARE(selector->currentIndex(), 3);

        auto *reset = dialog.findChild<QPushButton *>("hnThemeDefaultSize");
        QVERIFY(reset);
        reset->click();
        QTRY_COMPARE(dialog.fontSpin()->value(), controller.theme().baseSize);
        dialog.resize(840, 720);
        QTRY_COMPARE(dialog.width(), 840);
        QTRY_VERIFY(!selector->isVisible());
        QTRY_VERIFY(dialog.tabs()->tabBar()->isVisible());
        QCOMPARE(dialog.tabs()->currentIndex(), 3);
        QApplication::processEvents();
        for (auto *fade : dialog.findChildren<hn::app::ui::FadeOverlay *>())
            QTRY_VERIFY(!fade->running());
        auto *tabBar = dialog.tabs()->tabBar();
        const QRect tabBarRect = inWidget(tabBar, &dialog);
        QVERIFY(dialog.rect().contains(tabBarRect));
        QVERIFY(tabBarRect.width() > 0 && tabBarRect.height() > 0);
        QVERIFY(tabBar->tabRect(0).isValid());
        if (const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !output.isEmpty())
            QVERIFY(dialog.grab().save(output + "/settings-840-reset.png"));
    }

    void compactSelectorHomeReturnStaysOnPageNavigation() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();
        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        QVERIFY(selector);
        QTRY_VERIFY(selector->isVisible());
        QApplication::processEvents();

        // Start on Keys; pointer selection of every page is covered in the companion reachability test.
        selector->setCurrentIndex(4);
        QTRY_COMPARE(dialog.tabs()->currentIndex(), 4);
        QTest::mouseClick(selector, Qt::LeftButton);
        auto *view = selector->view();
        QTRY_VERIFY(view->isVisible());
        QTRY_VERIFY(QGuiApplication::focusWindow());

        // Watch for and dismiss the file chooser if Return escapes the selector and activates Import.
        bool importDialogOpened = false;
        QTimer modalGuard;
        modalGuard.setInterval(10);
        connect(&modalGuard, &QTimer::timeout, &dialog, [&] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                if (auto *fileDialog = qobject_cast<QFileDialog *>(widget)) {
                    importDialogOpened = true;
                    fileDialog->reject();
                    return;
                }
            }
        });
        QTest::mouseClick(selector, Qt::LeftButton);
        QTRY_VERIFY(view->isVisible());
        modalGuard.start();
        QTest::keyClick(QGuiApplication::focusWindow(), Qt::Key_Home);
        QTest::keyClick(QGuiApplication::focusWindow(), Qt::Key_Return);
        QTest::qWait(30);
        modalGuard.stop();

        QVERIFY2(!importDialogOpened, "Home then Return activated Import theme instead of selecting a Settings page");
        QCOMPARE(dialog.tabs()->currentIndex(), 0);
        QCOMPARE(selector->currentIndex(), 0);
    }

    void compactSelectorConsumesParentRoutedConfirmationWhilePopupOpen() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();
        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        QVERIFY(selector);
        QTRY_VERIFY(selector->isVisible());
        QTRY_VERIFY(dialog.windowHandle());

        auto exerciseParentRoutedConfirm = [&](int startingIndex, Qt::Key confirmKey) {
            selector->setCurrentIndex(startingIndex);
            QTRY_COMPARE(dialog.tabs()->currentIndex(), startingIndex);
            bool importDialogOpened = false;
            QTimer modalGuard;
            modalGuard.setInterval(10);
            connect(&modalGuard, &QTimer::timeout, &dialog, [&] {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *fileDialog = qobject_cast<QFileDialog *>(widget)) {
                        importDialogOpened = true;
                        fileDialog->reject();
                        return;
                    }
                }
            });

            selector->showPopup();
            auto *view = selector->view();
            QTRY_VERIFY(view->isVisible());
            QTRY_VERIFY(QGuiApplication::focusWindow());
            modalGuard.start();
            // Home goes to the focused popup surface; confirmation is then routed to the
            // parent dialog surface to model the live compositor's leaked key delivery.
            QTest::keyClick(QGuiApplication::focusWindow(), Qt::Key_Home);
            QTRY_VERIFY(view->isVisible());
            QTest::keyClick(dialog.windowHandle(), confirmKey);
            QTest::qWait(30);
            modalGuard.stop();

            QVERIFY2(!importDialogOpened, "Settings page confirmation reached Import theme on the dialog surface");
            QCOMPARE(selector->currentIndex(), 0);
            QCOMPARE(dialog.tabs()->currentIndex(), 0);
            QVERIFY(!view->isVisible());
        };

        for (int startingIndex : {0, 4})
            for (Qt::Key confirmKey : {Qt::Key_Return, Qt::Key_Enter})
                exerciseParentRoutedConfirm(startingIndex, confirmKey);

        dialog.activateWindow();
        QTRY_VERIFY(dialog.isActiveWindow());
        auto *defaultButton = new QPushButton("Default action", &dialog);
        defaultButton->setDefault(true);
        dialog.layout()->addWidget(defaultButton);
        defaultButton->show();
        defaultButton->setFocus();
        QTRY_VERIFY(defaultButton->isVisible());
        QTRY_VERIFY(defaultButton->hasFocus());
        QSignalSpy defaultActivated(defaultButton, &QPushButton::clicked);
        QTest::keyClick(dialog.windowHandle(), Qt::Key_Return);
        QTRY_COMPARE(defaultActivated.count(), 1);
        defaultButton->setDefault(false);
        defaultButton->setAutoDefault(false);

        auto *closeButton = dialog.findChild<QPushButton *>("hnSettingsClose");
        QVERIFY(closeButton);
        closeButton->setFocus();
        QTRY_VERIFY(closeButton->hasFocus());
        QTest::keyClick(dialog.windowHandle(), Qt::Key_Return);
        QTRY_VERIFY(!dialog.isVisible());
    }

    void compactSelectorHomeThenParentRoutedConfirmWhileClosedStaysOnPageNavigation() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();
        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        QVERIFY(selector);
        QTRY_VERIFY(selector->isVisible());
        QTRY_VERIFY(dialog.windowHandle());

        auto exerciseClosedSelectorConfirm = [&](int startingIndex, Qt::Key confirmKey) {
            dialog.activateWindow();
            QTRY_VERIFY(dialog.isActiveWindow());
            selector->setCurrentIndex(startingIndex);
            QTRY_COMPARE(dialog.tabs()->currentIndex(), startingIndex);
            selector->setFocus();
            QTRY_VERIFY(selector->hasFocus());
            QVERIFY(!selector->view()->isVisible());

            bool importDialogOpened = false;
            QTimer modalGuard;
            modalGuard.setInterval(10);
            connect(&modalGuard, &QTimer::timeout, &dialog, [&] {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *fileDialog = qobject_cast<QFileDialog *>(widget)) {
                        importDialogOpened = true;
                        fileDialog->reject();
                        return;
                    }
                }
            });

            QTest::keyClick(dialog.windowHandle(), Qt::Key_Home);
            QCOMPARE(selector->currentIndex(), 0);
            QCOMPARE(dialog.tabs()->currentIndex(), 0);
            QVERIFY(!selector->view()->isVisible());
            modalGuard.start();
            QTest::keyClick(dialog.windowHandle(), confirmKey);
            QTest::qWait(30);
            modalGuard.stop();

            QVERIFY2(!importDialogOpened, "Home on the closed Settings selector left Return/Enter able to activate Import theme");
            QCOMPARE(selector->currentIndex(), 0);
            QCOMPARE(dialog.tabs()->currentIndex(), 0);
            QVERIFY(!selector->view()->isVisible());
        };

        for (int startingIndex : {0, 4})
            for (Qt::Key confirmKey : {Qt::Key_Return, Qt::Key_Enter})
                exerciseClosedSelectorConfirm(startingIndex, confirmKey);
    }

    void searchClearButtonReservesItsScaledWidthInTextMargins() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        QVERIFY(organizer);
        organizer->resize(900, 640);
        auto *search = organizer->searchEdit();
        auto *clear = search->findChild<QAbstractButton *>();
        QVERIFY(clear);
        QTRY_VERIFY(clear->width() > 24);
        const int reservedMargin = search->textMargins().right();
        QVERIFY2(reservedMargin >= clear->width() + 8,
            qPrintable(QString("right margin %1 must reserve clear button width %2 plus insets")
                .arg(reservedMargin).arg(clear->width())));
        QVERIFY(!clear->isVisible());

        search->setText("notes");
        QTRY_VERIFY(clear->isVisible());
        QCOMPARE(search->textMargins().right(), reservedMargin);
        QVERIFY(search->rect().contains(clear->geometry()));
    }

    void keysIncludeFixedReferenceWithoutSavingItAsBindings() {
        PolishProfile profile;
        apptest::Lib lib; AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const QMap<QString, QString> expected{
            {"Open Keys settings", "F1"}, {"Rename note (organizer)", "F2"},
            {"Hide toolbar", "Esc"}, {"Type a heading", "# + Space"},
            {"Type a bulleted list", "- + Space"}, {"Type a task", "[ ] + Space"},
            {"Type a quote", "> + Space"}};
        QMap<QString, QString> actual;
        auto *table = dialog.keysTable();
        for (int row = 0; row < table->rowCount(); ++row) {
            auto *name = table->item(row, 0);
            if (!name->data(Qt::UserRole).toString().isEmpty()) continue;
            QVERIFY(!table->cellWidget(row, 1));
            QVERIFY(!(name->flags() & Qt::ItemIsEditable));
            auto *key = table->item(row, 1); QVERIFY(key);
            QVERIFY(!(key->flags() & Qt::ItemIsEditable));
            actual.insert(name->text(), key->text());
        }
        QCOMPARE(actual, expected);
        auto *editor = qobject_cast<QKeySequenceEdit *>(table->cellWidget(0, 1)); QVERIFY(editor);
        editor->setKeySequence(QKeySequence("Ctrl+Alt+N"));
        QVERIFY(QMetaObject::invokeMethod(editor, "editingFinished", Qt::DirectConnection));
        QCOMPARE(controller.settings().keybindings.value("new-note"), QKeySequence("Ctrl+Alt+N"));
        for (auto it = expected.cbegin(); it != expected.cend(); ++it)
            QVERIFY(!controller.settings().keybindings.contains(it.key()));
        QVERIFY(!controller.settings().keybindings.contains(QString()));
    }

    void largeTextPagesAndKeysRemainReachable() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.show();
        for (int px : {8, 18, 32}) {
            auto settings = controller.settings(); settings.fontSize = px;
            controller.applySettings(settings, controller.prefs());
            QTRY_COMPARE(dialog.fontSpin()->font().pixelSize(), px);
            QTRY_COMPARE(dialog.size(), QSize(520, 460));
            for (int index : {0, 1, 2}) {
                dialog.showTab(index);
                auto *scroll = qobject_cast<QScrollArea *>(dialog.tabs()->widget(index));
                QVERIFY(scroll && scroll->widgetResizable());
                QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
                QTRY_VERIFY(scroll->widget()->width() <= scroll->viewport()->width());
            }
            dialog.showTab(4);
            auto *table = dialog.keysTable();
            QVERIFY(!qobject_cast<QScrollArea *>(dialog.tabs()->widget(4)));
            for (int row = 0; row < table->rowCount(); ++row) {
                auto *editor = qobject_cast<QKeySequenceEdit *>(table->cellWidget(row, 1));
                if (!editor) {
                    QVERIFY(table->item(row, 0)->data(Qt::UserRole).toString().isEmpty());
                    QVERIFY(!(table->item(row, 1)->flags() & Qt::ItemIsEditable));
                    table->scrollToItem(table->item(row, 0));
                    QTRY_VERIFY2(table->viewport()->rect().contains(table->visualItemRect(table->item(row, 0))),
                        qPrintable(QString("px=%1 row=%2 label=%3 rect=%4,%5 %6x%7 viewport=%8x%9")
                            .arg(px).arg(row).arg(table->item(row, 0)->text())
                            .arg(table->visualItemRect(table->item(row, 0)).x()).arg(table->visualItemRect(table->item(row, 0)).y())
                            .arg(table->visualItemRect(table->item(row, 0)).width()).arg(table->visualItemRect(table->item(row, 0)).height())
                            .arg(table->viewport()->width()).arg(table->viewport()->height())));
                    QTRY_VERIFY(table->viewport()->rect().contains(table->visualItemRect(table->item(row, 1))));
                    continue;
                }
                QTRY_VERIFY(table->rowHeight(row) >= editor->sizeHint().height());
                table->scrollToItem(table->item(row, 0));
                QTRY_VERIFY2(table->viewport()->rect().contains(inWidget(editor, table->viewport())),
                    qPrintable(QString("px=%1 row=%2 editor=%3,%4 %5x%6 viewport=%7x%8")
                        .arg(px).arg(row).arg(editor->x()).arg(editor->y()).arg(editor->width()).arg(editor->height())
                        .arg(table->viewport()->width()).arg(table->viewport()->height())));
            }
        }
        dialog.showTab(0);
        auto *scroll = qobject_cast<QScrollArea *>(dialog.tabs()->widget(0));
        const auto buttons = scroll->findChildren<QPushButton *>();
        QPushButton *import = nullptr, *exportButton = nullptr;
        for (auto *b : buttons) {
            if (b->text() == "Import theme…") import = b;
            if (b->text() == "Export current theme…") exportButton = b;
        }
        QVERIFY(import && exportButton);
        QTRY_VERIFY(inWidget(exportButton, scroll->widget()).top() > inWidget(import, scroll->widget()).top());
        for (auto *b : {import, exportButton, dialog.removeThemeButton()}) {
            scroll->ensureWidgetVisible(b, 0, 0);
            QTRY_VERIFY(scroll->viewport()->rect().contains(inWidget(b, scroll->viewport())));
            QVERIFY(b->height() >= b->fontMetrics().height() + 8);
        }
    }

    void pickingDarkPresetInLightModeSwitchesToDark() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.colorScheme = "light"; settings.theme = "modernist";
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.show();
        dialog.themeBox()->setCurrentIndex(dialog.themeBox()->findText("catppuccin-mocha"));
        QCOMPARE(controller.settings().theme, QString("catppuccin-mocha"));
        QCOMPARE(controller.settings().colorScheme, QString("dark"));
        QCOMPARE(dialog.schemeBox()->currentIndex(), 2);
        QTRY_VERIFY(controller.theme().bg.lightness() < 80);
    }

    void liveRolesAndImportFailureKeepStateAndBuiltinProtection() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.show();
        for (const QString &scheme : {QString("dark"), QString("light"), QString("dark")}) {
            auto settings = controller.settings(); settings.colorScheme = scheme;
            controller.applySettings(settings, controller.prefs());
            int labels = 0;
            for (auto *label : dialog.tabs()->widget(0)->findChildren<QLabel *>()) {
                const QString role = label->property("hnRole").toString();
                if (role != "hint" && role != "section") continue;
                ++labels;
                QTRY_COMPARE(label->palette().color(QPalette::WindowText), controller.theme().muted);
            }
            QVERIFY(labels >= 5);
        }
        for (const QString &id : {QString("modernist"), QString("catppuccin-mocha"), QString("tokyo-night"),
                                  QString("dracula"), QString("nord"), QString("gruvbox-dark"), QString("one-dark")}) {
            dialog.themeBox()->setCurrentIndex(dialog.themeBox()->findText(id));
            QVERIFY(!dialog.removeThemeButton()->isEnabled());
            QCOMPARE(controller.settings().colorScheme, QString("dark"));
            QCOMPARE(controller.settings().fontSize, 0);
        }
        const auto before = controller.settings();
        QVERIFY(!dialog.importThemeFile(profile.dir.filePath("missing.json")));
        QCOMPARE(controller.settings(), before);
        QCOMPARE(dialog.themeBox()->currentText(), before.theme);
        const QString failure = dialog.note();
        QVERIFY(failure.contains("not imported"));
        auto settings = before; settings.colorScheme = "light";
        controller.applySettings(settings, controller.prefs());
        QCOMPARE(dialog.note(), failure);
        const QString copy = profile.dir.filePath("copy.json");
        QVERIFY(dialog.exportThemeTo(copy));
        QVERIFY(dialog.importThemeFile(copy));
        QVERIFY(dialog.removeThemeButton()->isEnabled());
        QVERIFY(dialog.removeSelectedTheme());
        QCOMPARE(controller.settings().theme, QString("modernist"));
        QCOMPARE(controller.settings().colorScheme, QString("light"));
        QCOMPARE(controller.settings().fontSize, 0);
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    SettingsPolishTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "app_settings_polish_test.moc"
