#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "settings_dialog.h"

#include <QCheckBox>
#include <QAbstractButton>
#include <QApplication>
#include <QCoreApplication>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <utility>

using namespace hn::app;

namespace {
QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

QKeySequenceEdit *keyEditor(SettingsDialog &dialog, const QString &id) {
    auto *table = dialog.keysTable();
    for (int row = 0; row < table->rowCount(); ++row) {
        if (table->item(row, 0)->data(Qt::UserRole).toString() == id)
            return qobject_cast<QKeySequenceEdit *>(table->cellWidget(row, 1));
    }
    return nullptr;
}

SettingsDialog *visibleSettingsDialog() {
    for (QWidget *widget : QApplication::topLevelWidgets())
        if (auto *dialog = qobject_cast<SettingsDialog *>(widget); dialog && dialog->isVisible()) return dialog;
    return nullptr;
}

struct PendingPromptDriver {
    QTimer timer;
    QString choice;
    bool escape = false;
    bool found = false;
    bool targetButtonFound = false;
    bool keepEditingIsDefault = false;

    PendingPromptDriver(QString buttonText, bool pressEscape = false)
        : choice(std::move(buttonText)), escape(pressEscape) {}

    void arm() {
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!prompt) {
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    auto *candidate = qobject_cast<QMessageBox *>(widget);
                    if (candidate && candidate->windowTitle() == QStringLiteral("Pending settings")) {
                        prompt = candidate;
                        break;
                    }
                }
            }
            if (!prompt) return;
            found = true;
            for (QAbstractButton *button : prompt->buttons()) {
                if (button->text() == QStringLiteral("Keep editing"))
                    keepEditingIsDefault = prompt->defaultButton() == button;
                if (!escape && button->text() == choice) {
                    button->click();
                    targetButtonFound = !prompt->isVisible();
                    if (!targetButtonFound) prompt->reject();
                    return;
                }
            }
            if (escape) {
                QTest::keyClick(prompt, Qt::Key_Escape);
                targetButtonFound = !prompt->isVisible();
                if (!targetButtonFound) prompt->reject();
                return;
            }
            prompt->reject(); // Always leave the nested modal loop before assertions.
        });
        timer.start(0);
    }
};
}

class SettingsTransactionTest final : public QObject {
    Q_OBJECT
private slots:
    void noOpAndEditThenRevertStayClean() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        const auto original = controller.settings();
        const auto originalDisk = contents(lib.cfg);
        SettingsDialog dialog(&controller);

        QVERIFY(!dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.discardButton()->isEnabled());
        dialog.schemeBox()->setCurrentIndex(original.colorScheme == "light" ? 2 : 1);
        QVERIFY(dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);

        dialog.schemeBox()->setCurrentIndex(original.colorScheme == "light" ? 1
            : original.colorScheme == "dark" ? 2 : 0);
        QVERIFY(!dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.discardButton()->isEnabled());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);
    }

    void pagesStageUntilApplyAndDiscardUsesLatestAppliedBaseline() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        const auto initial = controller.settings();
        SettingsDialog dialog(&controller);
        const auto originalDisk = contents(lib.cfg);

        dialog.schemeBox()->setCurrentIndex(initial.colorScheme == "light" ? 2 : 1);
        dialog.motionBox()->setChecked(!initial.reduceMotion);
        dialog.trayBox()->setChecked(!initial.trayEnabled);
        dialog.showTab(1); // Notes: smart formatting is also part of the settings draft.
        auto *smartMode = dialog.findChild<QComboBox *>(QStringLiteral("hnSmartFormattingMode"));
        QVERIFY(smartMode);
        const int stagedMode = initial.smartFormatting.mode == hn::theme::SmartMode::Off ? 1 : 0;
        smartMode->setCurrentIndex(stagedMode);
        dialog.showTab(SettingsDialog::kKeysTab);
        auto *bold = keyEditor(dialog, QStringLiteral("bold"));
        QVERIFY(bold);
        bold->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+B")));
        QVERIFY(dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings(), initial);
        QCOMPARE(contents(lib.cfg), originalDisk);

        dialog.applyButton()->click();
        const auto applied = controller.settings();
        QCOMPARE(applied.colorScheme, initial.colorScheme == "light" ? QString("dark") : QString("light"));
        QCOMPARE(applied.reduceMotion, !initial.reduceMotion);
        QCOMPARE(applied.trayEnabled, !initial.trayEnabled);
        QCOMPARE(applied.smartFormatting.mode, hn::theme::SmartMode(stagedMode));
        QCOMPARE(applied.keybindings.value(QStringLiteral("bold")), QKeySequence(QStringLiteral("Ctrl+Alt+B")));
        QVERIFY(contents(lib.cfg) != originalDisk);
        QVERIFY(!dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.discardButton()->isEnabled());

        dialog.motionBox()->setChecked(initial.reduceMotion);
        dialog.trayBox()->setChecked(initial.trayEnabled);
        dialog.showTab(1);
        smartMode->setCurrentIndex(int(initial.smartFormatting.mode));
        dialog.discardButton()->click();
        QCOMPARE(controller.settings(), applied);
        QCOMPARE(dialog.motionBox()->isChecked(), applied.reduceMotion);
        QCOMPARE(dialog.trayBox()->isChecked(), applied.trayEnabled);
        QCOMPARE(smartMode->currentIndex(), int(applied.smartFormatting.mode));
        QCOMPARE(dialog.schemeBox()->currentIndex(), applied.colorScheme == "light" ? 1 : 2);
        QCOMPARE(keyEditor(dialog, QStringLiteral("bold"))->keySequence(), applied.keybindings.value(QStringLiteral("bold")));
        QVERIFY(!dialog.applyButton()->isEnabled());
    }

    void resetStagesDefaultsAndPreservesLibraryFiles() {
        PolishProfile profile;
        apptest::Lib lib;
        lib.write("kept.md", "# Keep this note\n");
        AppController controller(lib.opts());
        auto custom = controller.settings();
        custom.colorScheme = "dark";
        custom.fontSize = 21;
        custom.reduceMotion = true;
        custom.trayEnabled = false;
        custom.keybindings.insert(QStringLiteral("bold"), QKeySequence(QStringLiteral("Ctrl+Alt+B")));
        custom.smartFormatting.scores[1] = 7; // Sections / Heading 1 is a supported learned preference.
        custom.smartFormatting.seenStyles[1] = true;
        custom.smartFormatting.observations = 12;
        controller.applySettings(custom, controller.prefs());
        const QString library = controller.notesRoot();
        const auto beforeReset = controller.settings();

        SettingsDialog dialog(&controller);
        dialog.resetButton()->click();
        auto expected = hn::theme::Config::defaults();
        expected.notesFolder = beforeReset.notesFolder;
        QCOMPARE(controller.settings(), beforeReset);
        QCOMPARE(dialog.folderEdit()->text(), library);
        QCOMPARE(lib.read("kept.md"), QByteArray("# Keep this note\n"));
        QVERIFY(dialog.applyButton()->isEnabled());

        dialog.discardButton()->click();
        QCOMPARE(controller.settings(), beforeReset);
        QCOMPARE(dialog.fontSpin()->value(), beforeReset.fontSize ? beforeReset.fontSize : controller.theme().baseSize);

        dialog.resetButton()->click();
        dialog.applyButton()->click();
        const auto applied = controller.settings();
        QCOMPARE(applied.theme, expected.theme);
        QCOMPARE(applied.colorScheme, expected.colorScheme);
        QCOMPARE(applied.fontSize, expected.fontSize);
        QCOMPARE(applied.reduceMotion, expected.reduceMotion);
        QCOMPARE(applied.trayEnabled, expected.trayEnabled);
        QCOMPARE(applied.keybindings, expected.keybindings);
        QCOMPARE(applied.smartFormatting.mode, expected.smartFormatting.mode);
        QCOMPARE(applied.smartFormatting.rules, expected.smartFormatting.rules);
        QVERIFY(applied.smartFormatting.scores == beforeReset.smartFormatting.scores);
        QVERIFY(applied.smartFormatting.seenStyles == beforeReset.smartFormatting.seenStyles);
        QCOMPARE(applied.smartFormatting.observations, beforeReset.smartFormatting.observations);
        QCOMPARE(applied.notesFolder, beforeReset.notesFolder);
        QCOMPARE(controller.notesRoot(), library);
        QCOMPARE(lib.read("kept.md"), QByteArray("# Keep this note\n"));
    }

    void nonConflictingExternalChangesMergeAndSameFieldConflictCanBeDiscarded() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto initial = controller.settings();
        initial.colorScheme = QStringLiteral("system");
        controller.applySettings(initial, controller.prefs());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();

        dialog.motionBox()->setChecked(!original.reduceMotion);
        auto external = controller.settings();
        external.theme = QStringLiteral("dracula");
        controller.applySettings(external, controller.prefs());
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().theme, QStringLiteral("dracula"));
        QCOMPARE(controller.settings().reduceMotion, !original.reduceMotion);
        QVERIFY(!dialog.applyButton()->isEnabled());

        dialog.schemeBox()->setCurrentIndex(controller.settings().colorScheme == "light" ? 2 : 1);
        const int stagedScheme = dialog.schemeBox()->currentIndex();
        external = controller.settings();
        external.colorScheme = stagedScheme == 1 ? QStringLiteral("dark") : QStringLiteral("light");
        controller.applySettings(external, controller.prefs());
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().colorScheme, external.colorScheme);
        QVERIFY(dialog.applyButton()->isEnabled());
        QVERIFY(dialog.note().contains(QStringLiteral("changed elsewhere"), Qt::CaseInsensitive));

        dialog.discardButton()->click();
        QCOMPARE(controller.settings().colorScheme, external.colorScheme);
        QCOMPARE(dialog.schemeBox()->currentIndex(), external.colorScheme == "light" ? 1 : 2);
        QVERIFY(!dialog.applyButton()->isEnabled());
    }

    void invalidFolderRemainsPendingWithoutChangingRuntimeOrConfig() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        const auto originalDisk = contents(lib.cfg);
        const QString invalid = QStringLiteral("relative-library-folder");

        dialog.folderEdit()->setText(invalid);
        QVERIFY(dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);

        dialog.applyButton()->click();
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);
        QVERIFY(dialog.applyButton()->isEnabled());
        QVERIFY(dialog.folderEdit()->text() == invalid);
        QVERIFY(dialog.note().contains(QStringLiteral("folder"), Qt::CaseInsensitive));
    }

    void failedConfigWriteKeepsDraftAndRuntimeUnchanged() {
        PolishProfile profile;
        apptest::Lib lib;
        const QString blocker = lib.dir.filePath(QStringLiteral("config-parent-is-a-file"));
        {
            QFile file(blocker);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write("blocker") > 0);
        }
        auto options = lib.opts();
        options.configPath = blocker + QStringLiteral("/config.json");
        AppController controller(options);
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        dialog.schemeBox()->setCurrentIndex(original.colorScheme == "light" ? 2 : 1);
        QVERIFY(dialog.applyButton()->isEnabled());

        dialog.applyButton()->click();
        QCOMPARE(controller.settings(), original);
        QVERIFY(dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.note().isEmpty());
    }

    void escapeOnPendingPromptKeepsDraftAndRuntime() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        const auto originalDisk = contents(lib.cfg);
        dialog.show();
        dialog.motionBox()->setChecked(!original.reduceMotion);
        QVERIFY(dialog.applyButton()->isEnabled());

        PendingPromptDriver prompt(QStringLiteral("Keep editing"), true);
        prompt.arm();
        QTest::keyClick(&dialog, Qt::Key_Escape);
        prompt.timer.stop();

        QVERIFY(prompt.found);
        QVERIFY(prompt.targetButtonFound);
        QVERIFY(prompt.keepEditingIsDefault);
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);
    }

    void windowCloseWithDiscardClosesWithoutApplying() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        const auto originalDisk = contents(lib.cfg);
        dialog.show();
        dialog.motionBox()->setChecked(!original.reduceMotion);

        PendingPromptDriver prompt(QStringLiteral("Discard"));
        prompt.arm();
        dialog.close();
        prompt.timer.stop();

        QVERIFY(prompt.found);
        QVERIFY(prompt.targetButtonFound);
        QVERIFY(!dialog.isVisible());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(lib.cfg), originalDisk);
    }

    void controllerReopensSettingsAfterDiscardClose() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        QWidget host;
        host.show();
        controller.showSettings(&host);
        QTRY_VERIFY(visibleSettingsDialog());
        QPointer<SettingsDialog> dialog = visibleSettingsDialog();
        QVERIFY(dialog);
        QVERIFY(!dialog->applyButton()->isEnabled());
        QVERIFY(!dialog->discardButton()->isEnabled());

        const auto original = controller.settings();
        dialog->motionBox()->setChecked(!original.reduceMotion);
        QVERIFY(dialog->applyButton()->isEnabled());
        PendingPromptDriver prompt(QStringLiteral("Discard"));
        prompt.arm();
        dialog->close();
        prompt.timer.stop();

        QVERIFY(prompt.found);
        QVERIFY(prompt.targetButtonFound);
        QVERIFY(!dialog->isVisible());
        QCOMPARE(controller.settings(), original);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();

        controller.showSettings(&host);
        QCoreApplication::processEvents();
        QVERIFY(dialog && dialog->isVisible());
        QVERIFY(!dialog->applyButton()->isEnabled());
        QVERIFY(!dialog->discardButton()->isEnabled());
        QCOMPARE(controller.settings(), original);

        QVERIFY(dialog->close()); // No pending changes: ordinary close must not prompt.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        QVERIFY(dialog.isNull());
    }

    void closeButtonCanApplyAndClose() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        const auto originalDisk = contents(lib.cfg);
        dialog.show();
        dialog.motionBox()->setChecked(!original.reduceMotion);
        auto *close = dialog.findChild<QPushButton *>(QStringLiteral("hnSettingsClose"));
        QVERIFY(close);

        PendingPromptDriver prompt(QStringLiteral("Apply"));
        prompt.arm();
        close->click();
        prompt.timer.stop();

        QVERIFY(prompt.found);
        QVERIFY(prompt.targetButtonFound);
        QVERIFY(!dialog.isVisible());
        QCOMPARE(controller.settings().reduceMotion, !original.reduceMotion);
        QVERIFY(contents(lib.cfg) != originalDisk);
        QVERIFY(!dialog.applyButton()->isEnabled());
    }

    void failedCloseApplyLeavesDialogOpenWithDraft() {
        PolishProfile profile;
        apptest::Lib lib;
        const QString blocker = lib.dir.filePath(QStringLiteral("config-parent-is-a-file"));
        {
            QFile file(blocker);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write("blocker") > 0);
        }
        auto options = lib.opts();
        options.configPath = blocker + QStringLiteral("/config.json");
        AppController controller(options);
        SettingsDialog dialog(&controller);
        const auto original = controller.settings();
        dialog.show();
        dialog.motionBox()->setChecked(!original.reduceMotion);

        PendingPromptDriver prompt(QStringLiteral("Apply"));
        prompt.arm();
        dialog.close();
        prompt.timer.stop();

        QVERIFY(prompt.found);
        QVERIFY(prompt.targetButtonFound);
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.note().isEmpty());
        QCOMPARE(controller.settings(), original);
        QCOMPARE(contents(blocker), QByteArray("blocker"));
    }
};

QTEST_MAIN(SettingsTransactionTest)
#include "app_settings_transaction_test.moc"
