#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "settings_dialog.h"
#include <QCheckBox>
#include <QLabel>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QClipboard>
#include <QComboBox>
#include <QApplication>
#include <QFontMetricsF>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTextCursor>
#include <QTabWidget>
#include <QTabBar>
#include <QListWidget>
#include <QMessageBox>
#include <QTimer>
#include <QPushButton>
#include <QSet>
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QLineEdit>
#include <cstring>
#include <QJsonDocument>
#include <QtEndian>
#include <QTest>

using namespace apptest;
using namespace hn::app;

namespace {
bool makePrivateParent(const QString &endpoint) {
    const QString parent = QFileInfo(endpoint).absolutePath();
    return QDir().mkpath(parent) && QFile::setPermissions(parent,
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
}

QJsonObject successBody() {
    return {{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
}

QRect rectInParent(QWidget *child, QWidget *parent) {
    return QRect(child->mapTo(parent, QPoint(0, 0)), child->size());
}
}

class AssistantsSettingsTest final : public QObject {
    Q_OBJECT
private slots:
    void assistantsTabIsAppendedAndPermissionPersistsThroughController() {
        Lib lib;
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(makePrivateParent(options.readServiceEndpoint));
        AppController controller(options);
        SettingsDialog dialog(&controller);

        QCOMPARE(dialog.tabs()->count(), 6);
        QCOMPARE(dialog.tabs()->tabText(SettingsDialog::kPluginsTab), QStringLiteral("Plugins"));
        QCOMPARE(dialog.tabs()->tabText(SettingsDialog::kKeysTab), QStringLiteral("Keys"));
        QCOMPARE(dialog.tabs()->tabText(SettingsDialog::kAssistantsTab), QStringLiteral("Assistants"));
        QVERIFY(!dialog.assistantsReadBox()->isChecked());
        auto *writeBox = dialog.findChild<QCheckBox *>(QStringLiteral("hnAssistantsWriteAccess"));
        QVERIFY(writeBox);
        QCOMPARE(writeBox->text(), QStringLiteral("Allow assistant editing"));
        QVERIFY(!writeBox->isEnabled());
        QVERIFY(!writeBox->isChecked());
        QVERIFY(dialog.findChild<QLabel *>(QStringLiteral("hnAssistantsLibrary"))->text().contains(QStringLiteral("notes")));
        QVERIFY(!controller.readAccessStatus().accessEnabled);

        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();
        QTRY_VERIFY(writeBox->isVisible());
        dialog.activateWindow();
        QTRY_VERIFY(dialog.isActiveWindow());
        dialog.assistantsReadBox()->setChecked(true);
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(dialog.assistantsStatusLabel()->text().contains(QStringLiteral("pending"), Qt::CaseInsensitive));
        dialog.showTab(0);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        QVERIFY(dialog.assistantsReadBox()->isChecked());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        dialog.applyButton()->click();
        QVERIFY(controller.readAccessStatus().accessEnabled);
        QVERIFY(writeBox->isEnabled());
        writeBox->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(writeBox));
        QTest::keyClick(writeBox, Qt::Key_Space);
        QVERIFY(writeBox->isChecked());
        QVERIFY(dialog.assistantsStatusLabel()->text().contains(QStringLiteral("pending"), Qt::CaseInsensitive));
        dialog.applyButton()->click();
        QVERIFY(controller.writeAccessStatus().accessEnabled);
        QTest::keyClick(writeBox, Qt::Key_Space);
        QVERIFY(!writeBox->isChecked());
        QVERIFY(dialog.assistantsReadBox()->isChecked());
        QVERIFY(dialog.assistantsStatusLabel()->text().contains(QStringLiteral("pending"), Qt::CaseInsensitive));
        dialog.applyButton()->click();
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QCOMPARE(controller.setReadAccessEnabled(false), ReadError::None);
        QTRY_VERIFY(!dialog.assistantsReadBox()->isChecked());
        QVERIFY(!writeBox->isEnabled());
        QVERIFY(!writeBox->isChecked());
        QVERIFY(dialog.assistantsStatusLabel()->text().contains(QStringLiteral("disabled"), Qt::CaseInsensitive));

        auto *config = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsConnectionConfig"));
        QVERIFY(config);
        QVERIFY(config->toPlainText().contains(QStringLiteral("hyprnotes-mcp")));
        QVERIFY(config->toPlainText().contains(QStringLiteral("\"command\": \"hyprnotes-mcp\"")));
        QVERIFY(!config->toPlainText().contains(QStringLiteral("capability"), Qt::CaseInsensitive));
        QVERIFY(!config->toPlainText().contains(QStringLiteral("secret"), Qt::CaseInsensitive));
    }

    void failedServiceStartRestoresCheckboxAndShowsPlainError() {
        Lib lib;
        const QString endpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(makePrivateParent(endpoint));
        hn::platform::ReadService occupied;
        QVERIFY(occupied.listen(endpoint,
            [](const QJsonObject &) { return successBody(); },
            [] { return std::optional<quint64>(1); }));

        auto options = lib.opts();
        options.readServiceEndpoint = endpoint;
        AppController controller(options);
        SettingsDialog dialog(&controller);
        dialog.assistantsReadBox()->setChecked(true);
        dialog.applyButton()->click();

        QVERIFY(dialog.assistantsReadBox()->isChecked());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(dialog.note().contains(QStringLiteral("Could not enable read access")));
        QVERIFY(dialog.note().contains(QStringLiteral("local service")));
    }

    void clickingRevokeStopsListenerAndAbortsPartialRequest() {
        Lib lib;
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        options.readServiceDescriptor = lib.dir.filePath("runtime/connection.json");
        QVERIFY(makePrivateParent(options.readServiceEndpoint));
        AppController controller(options);
        SettingsDialog dialog(&controller);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();
        QTRY_VERIFY(dialog.assistantsReadBox()->isVisible());

        auto *readBox = dialog.assistantsReadBox();
        const QPoint indicatorPoint(8, readBox->height() / 2);
        QTest::mouseClick(readBox, Qt::LeftButton, Qt::NoModifier, indicatorPoint);
        QVERIFY(readBox->isChecked());
        dialog.applyButton()->click();
        QVERIFY(controller.readAccessStatus().accessEnabled);
        QVERIFY(QFileInfo::exists(options.readServiceDescriptor));
        QVERIFY(QFileInfo::exists(options.readServiceEndpoint));

        QLocalSocket pending;
        pending.connectToServer(options.readServiceEndpoint);
        QVERIFY2(pending.waitForConnected(1000), qPrintable(pending.errorString()));
        // Announce a larger frame than the bytes supplied so the request stays
        // incomplete until revocation closes the accepted peer.
        const QByteArray partialPayload = "{\"version\":1,\"id\":\"pending\"";
        QByteArray partialFrame;
        const quint32 frameSize = quint32(partialPayload.size() + 64);
        partialFrame.append(char((frameSize >> 24) & 0xff));
        partialFrame.append(char((frameSize >> 16) & 0xff));
        partialFrame.append(char((frameSize >> 8) & 0xff));
        partialFrame.append(char(frameSize & 0xff));
        partialFrame.append(partialPayload);
        QCOMPARE(pending.write(partialFrame), qint64(partialFrame.size()));
        QVERIFY(pending.flush());
        QTest::qWait(30);
        QCOMPARE(pending.state(), QLocalSocket::ConnectedState);
        QCOMPARE(pending.bytesAvailable(), qint64(0));

        QTest::mouseClick(readBox, Qt::LeftButton, Qt::NoModifier, indicatorPoint);
        QVERIFY(!readBox->isChecked());
        dialog.applyButton()->click();
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!QFileInfo::exists(options.readServiceDescriptor));
        QVERIFY(!QFileInfo::exists(options.readServiceEndpoint));
        QTRY_COMPARE(pending.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(pending.bytesAvailable(), qint64(0));

        QLocalSocket fresh;
        fresh.connectToServer(options.readServiceEndpoint);
        QVERIFY(!fresh.waitForConnected(100));
    }

    void clickingRevokeAbortsBackpressuredReadResponse() {
        Lib lib;
        lib.write(QStringLiteral("pending-read.md"), QByteArray(850024, 'x'));
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        options.readServiceDescriptor = lib.dir.filePath("runtime/connection.json");
        QVERIFY(makePrivateParent(options.readServiceEndpoint));
        AppController controller(options);
        SettingsDialog dialog(&controller);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();
        QTRY_VERIFY(dialog.assistantsReadBox()->isVisible());

        auto *readBox = dialog.assistantsReadBox();
        const QPoint indicatorPoint(8, readBox->height() / 2);
        QTest::mouseClick(readBox, Qt::LeftButton, Qt::NoModifier, indicatorPoint);
        QVERIFY(readBox->isChecked());
        dialog.applyButton()->click();
        QVERIFY(controller.readAccessStatus().accessEnabled);
        const QJsonObject request{{QStringLiteral("version"), 1},
                                  {QStringLiteral("id"), QStringLiteral("backpressure-read")},
                                  {QStringLiteral("capability"), controller.readServiceCapability()},
                                  {QStringLiteral("operation"), QStringLiteral("read_note")},
                                  {QStringLiteral("arguments"), QJsonObject{{QStringLiteral("path"), QStringLiteral("pending-read.md")}}}};
        const QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact);
        QByteArray requestFrame(4, '\0');
        const quint32 requestLength = qToBigEndian<quint32>(quint32(payload.size()));
        std::memcpy(requestFrame.data(), &requestLength, sizeof(requestLength));
        requestFrame += payload;

        QLocalSocket pending;
        pending.setReadBufferSize(4);
        pending.connectToServer(options.readServiceEndpoint);
        QVERIFY2(pending.waitForConnected(1000), qPrintable(pending.errorString()));
        QCOMPARE(pending.write(requestFrame), qint64(requestFrame.size()));
        QVERIFY(pending.flush());
        QTRY_VERIFY_WITH_TIMEOUT(pending.bytesAvailable() >= 4, 3000);
        const QByteArray responseHeader = pending.read(4);
        QCOMPARE(responseHeader.size(), 4);
        quint32 responseLength = 0;
        std::memcpy(&responseLength, responseHeader.constData(), sizeof(responseLength));
        responseLength = qFromBigEndian(responseLength);
        QVERIFY(responseLength > 850000);

        QTest::mouseClick(readBox, Qt::LeftButton, Qt::NoModifier, indicatorPoint);
        QVERIFY(!readBox->isChecked());
        dialog.applyButton()->click();
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!QFileInfo::exists(options.readServiceDescriptor));
        QVERIFY(!QFileInfo::exists(options.readServiceEndpoint));
        pending.setReadBufferSize(0);
        QTRY_COMPARE(pending.state(), QLocalSocket::UnconnectedState);

        QByteArray receivedBody = pending.readAll();
        QCoreApplication::processEvents();
        receivedBody += pending.readAll();
        QVERIFY(receivedBody.size() < qsizetype(responseLength));

        QLocalSocket fresh;
        fresh.connectToServer(options.readServiceEndpoint);
        QVERIFY(!fresh.waitForConnected(100));
    }

    void libraryChangeDoesNotReuseStagedReadGrant() {
        Lib lib;
        const QString nextLibrary = lib.dir.filePath(QStringLiteral("second-library"));
        QVERIFY(QDir().mkpath(nextLibrary));
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.assistantsReadBox()->setChecked(true);
        dialog.folderEdit()->setText(nextLibrary);
        QVERIFY(dialog.applyButton()->isEnabled());

        dialog.applyButton()->click();

        QCOMPARE(controller.notesRoot(), QDir::cleanPath(nextLibrary));
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!dialog.assistantsReadBox()->isChecked());
    }

    void externalWriteRevocationIsNotReappliedWithUnrelatedSettings() {
        Lib lib;
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        SettingsDialog dialog(&controller);
        dialog.motionBox()->setChecked(!controller.settings().reduceMotion);

        QCOMPARE(controller.setWriteAccessEnabled(false), ReadError::None);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        dialog.applyButton()->click();

        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QVERIFY(!dialog.findChild<QCheckBox *>(QStringLiteral("hnAssistantsWriteAccess"))->isChecked());
    }

    void explicitAccessRevocationSurvivesSettingsPersistenceFailure() {
        Lib lib;
        const QString blocker = lib.dir.filePath(QStringLiteral("config-parent-is-a-file"));
        { QFile file(blocker); QVERIFY(file.open(QIODevice::WriteOnly)); QVERIFY(file.write("blocker") > 0); }
        auto options = lib.opts();
        options.configPath = blocker + QStringLiteral("/config.json");
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        SettingsDialog dialog(&controller);
        dialog.assistantsReadBox()->setChecked(false);
        dialog.motionBox()->setChecked(!controller.settings().reduceMotion);

        dialog.applyButton()->click();

        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QVERIFY(dialog.applyButton()->isEnabled());
        dialog.discardButton()->click();
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
    }

    void discardClearsFailedPermissionRetryWithoutRestoringRevocation() {
        Lib lib;
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        const QString readGrant = lib.state + QStringLiteral("/mcp-read-grant.json");
        QVERIFY(QFile::remove(readGrant));
        QVERIFY(QDir().mkpath(readGrant)); // Existing non-file blocks atomic persistence.
        SettingsDialog dialog(&controller);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.assistantsReadBox()->setChecked(false);
        dialog.applyButton()->click();
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QVERIFY(dialog.applyButton()->isEnabled()); // Retry remains pending after runtime revocation.
        dialog.show();
        QTimer::singleShot(0, &dialog, [&dialog] {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(prompt);
            QAbstractButton *discard = nullptr;
            for (auto *button : prompt->buttons())
                if (button->text() == QStringLiteral("Discard")) discard = button;
            QVERIFY(discard);
            discard->click();
        });
        dialog.close(); // The dirty-close Discard path must clear retry dirtiness and finish.
        QTRY_VERIFY(!dialog.isVisible());
        QVERIFY(!dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.discardButton()->isEnabled());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QVERIFY(dialog.note().contains(QStringLiteral("may be restored")));
    }

    void assistantsPageWrapsAtLargeTextSize() {
        Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        auto settings = controller.settings();
        settings.fontSize = 32;
        auto prefs = controller.prefs(); prefs.fontSize = 32;
        controller.applySettings(settings, prefs);
        dialog.resize(520, 460);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();
        QCoreApplication::processEvents();

        auto *page = qobject_cast<QScrollArea *>(dialog.tabs()->widget(SettingsDialog::kAssistantsTab));
        QVERIFY(page);
        QVERIFY(page->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
        QCOMPARE(page->horizontalScrollBar()->maximum(), 0);
        QVERIFY(page->widget()->width() <= page->viewport()->width());
        auto *instructions = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsInstructions"));
        QVERIFY(instructions);
        QCOMPARE(instructions->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QVERIFY(instructions->width() > 0);
    }

    void assistantsReadOnlyTextShowsThreeLinesAtEveryFontSizeAndWidth() {
        Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();

        auto *config = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsConnectionConfig"));
        auto *instructions = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsInstructions"));
        auto *page = qobject_cast<QScrollArea *>(dialog.tabs()->widget(SettingsDialog::kAssistantsTab));
        QVERIFY(config && instructions && page);

        const auto verifyReadable = [&] {
            for (auto *editor : {config, instructions}) {
                QVERIFY(editor->isReadOnly());
                QVERIFY(editor->lineWrapMode() == QPlainTextEdit::WidgetWidth);
                const qreal lineSpacing = QFontMetricsF(editor->font()).lineSpacing();
                const qreal requiredHeight = editor->document()->documentMargin() * 2 + 3 * lineSpacing;
                QVERIFY(lineSpacing > 0);
                QTRY_VERIFY2(editor->viewport()->height() >= requiredHeight,
                    qPrintable(QStringLiteral("%1 shows fewer than three complete lines at %2 px: viewport %3 px, required %4 px")
                        .arg(editor->objectName()).arg(editor->font().pixelSize())
                        .arg(editor->viewport()->height()).arg(requiredHeight)));
            }
        };

        dialog.fontSpin()->setValue(14);
        dialog.applyButton()->click();
        QTRY_VERIFY(config->font().pixelSize() == 14 && instructions->font().pixelSize() == 14);
        verifyReadable();
        dialog.fontSpin()->setValue(32);
        dialog.applyButton()->click();
        QTRY_VERIFY(config->font().pixelSize() == 32 && instructions->font().pixelSize() == 32);
        verifyReadable();

        dialog.fontSpin()->setValue(14);
        dialog.applyButton()->click();
        QTRY_VERIFY(config->font().pixelSize() == 14 && instructions->font().pixelSize() == 14);
        dialog.resize(840, 720);
        QTRY_VERIFY(!dialog.findChild<QComboBox *>(QStringLiteral("hnSettingsPageSelector"))->isVisible());
        verifyReadable();
        dialog.resize(520, 460);
        QTRY_VERIFY(dialog.findChild<QComboBox *>(QStringLiteral("hnSettingsPageSelector"))->isVisible());
        verifyReadable();

        dialog.fontSpin()->setValue(32);
        dialog.applyButton()->click();
        QTRY_VERIFY(config->font().pixelSize() == 32 && instructions->font().pixelSize() == 32);
        verifyReadable();
        dialog.fontSpin()->setValue(14);
        dialog.applyButton()->click();
        QTRY_VERIFY(config->font().pixelSize() == 14 && instructions->font().pixelSize() == 14);
        verifyReadable();
    }

    void compactAssistantsControlsRemainScrollableKeyboardReachableAndCopyable() {
        Lib lib;
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        auto settings = controller.settings(); settings.fontSize = 32;
        auto prefs = controller.prefs(); prefs.fontSize = 32;
        controller.applySettings(settings, prefs);
        SettingsDialog dialog(&controller);
        dialog.resize(520, 460);
        dialog.showTab(SettingsDialog::kAssistantsTab);
        dialog.show();

        auto *selector = dialog.findChild<QComboBox *>(QStringLiteral("hnSettingsPageSelector"));
        auto *page = qobject_cast<QScrollArea *>(dialog.tabs()->widget(SettingsDialog::kAssistantsTab));
        auto *config = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsConnectionConfig"));
        auto *instructions = dialog.findChild<QPlainTextEdit *>(QStringLiteral("hnAssistantsInstructions"));
        auto *close = dialog.findChild<QPushButton *>(QStringLiteral("hnSettingsClose"));
        QVERIFY(selector && page && config && instructions && close);
        QTRY_VERIFY(selector->isVisible());
        QTRY_COMPARE(dialog.tabs()->currentIndex(), SettingsDialog::kAssistantsTab);
        QVERIFY(page->verticalScrollBar()->maximum() > 0);
        QCOMPARE(page->horizontalScrollBar()->maximum(), 0);
        QVERIFY(page->widget()->width() <= page->viewport()->width());

        // Verify one complete forward and reverse focus cycle. The selector should
        // return after every focusable Assistants control and the pinned Close button.
        selector->setFocus();
        QTRY_VERIFY(selector->hasFocus());
        QSet<QWidget *> forward;
        bool forwardWrapped = false;
        for (int step = 0; step < 24; ++step) {
            QWidget *focus = QApplication::focusWidget();
            QVERIFY(focus);
            QTest::keyClick(focus, Qt::Key_Tab);
            QTRY_VERIFY(QApplication::focusWidget() != focus);
            QWidget *next = QApplication::focusWidget();
            if (next == selector) {
                forwardWrapped = true;
                break;
            }
            forward.insert(next);
        }
        QVERIFY(forwardWrapped);
        QVERIFY(forward.contains(dialog.assistantsReadBox()));
        QVERIFY(forward.contains(dialog.findChild<QCheckBox *>(QStringLiteral("hnAssistantsWriteAccess"))));
        QVERIFY(forward.contains(config));
        QVERIFY(forward.contains(instructions));
        QVERIFY(forward.contains(close));

        QSet<QWidget *> backward;
        bool backwardWrapped = false;
        for (int step = 0; step < 24; ++step) {
            QWidget *focus = QApplication::focusWidget();
            QVERIFY(focus);
            QTest::keyClick(focus, Qt::Key_Backtab);
            QTRY_VERIFY(QApplication::focusWidget() != focus);
            QWidget *next = QApplication::focusWidget();
            if (next == selector) {
                backwardWrapped = true;
                break;
            }
            backward.insert(next);
        }
        QVERIFY(backwardWrapped);
        QVERIFY(backward.contains(dialog.assistantsReadBox()));
        QVERIFY(backward.contains(dialog.findChild<QCheckBox *>(QStringLiteral("hnAssistantsWriteAccess"))));
        QVERIFY(backward.contains(config));
        QVERIFY(backward.contains(instructions));
        QVERIFY(backward.contains(close));

        page->ensureWidgetVisible(config, 0, 0);
        QTRY_VERIFY(page->viewport()->rect().intersects(rectInParent(config, page->viewport())));
        page->verticalScrollBar()->setValue(config->mapTo(page->widget(), QPoint()).y());
        QTRY_VERIFY2(page->viewport()->rect().contains(rectInParent(config, page->viewport())),
            qPrintable(QString("configuration editor not fully visible: viewport=%1x%2 page=%3x%4 config=%5,%6 %7x%8 scroll=%9/%10 dialog=%11x%12 footer=%13x%14")
                .arg(page->viewport()->width()).arg(page->viewport()->height())
                .arg(page->widget()->width()).arg(page->widget()->height())
                .arg(rectInParent(config, page->viewport()).x()).arg(rectInParent(config, page->viewport()).y())
                .arg(config->width()).arg(config->height())
                .arg(page->verticalScrollBar()->value()).arg(page->verticalScrollBar()->maximum())
                .arg(dialog.width()).arg(dialog.height())
                .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsFooterRow"))->width())
                .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsFooterRow"))->height())));
        config->selectAll();
        QTest::keyClick(config, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), config->toPlainText());

        page->ensureWidgetVisible(instructions, 0, 0);
        QTRY_VERIFY(page->viewport()->rect().intersects(rectInParent(instructions, page->viewport())));
        page->verticalScrollBar()->setValue(instructions->mapTo(page->widget(), QPoint()).y());
        QTRY_VERIFY(page->viewport()->rect().contains(rectInParent(instructions, page->viewport())));
        instructions->setFocus();
        QTRY_VERIFY(instructions->hasFocus());
        const QString originalInstructions = instructions->toPlainText();
        auto *instructionsScroll = instructions->verticalScrollBar();
        QTRY_VERIFY(instructionsScroll->maximum() > instructionsScroll->minimum());
        instructionsScroll->setValue(instructionsScroll->maximum());
        for (int step = 0; step <= instructionsScroll->maximum() &&
             instructionsScroll->value() > instructionsScroll->minimum(); ++step)
            QTest::keyClick(instructions, Qt::Key_PageUp);
        QCOMPARE(instructionsScroll->value(), instructionsScroll->minimum());
        for (int step = 0; step <= instructionsScroll->maximum() &&
             instructionsScroll->value() < instructionsScroll->maximum(); ++step)
            QTest::keyClick(instructions, Qt::Key_PageDown);
        QCOMPARE(instructionsScroll->value(), instructionsScroll->maximum());
        QCOMPARE(instructions->toPlainText(), originalInstructions);
        instructions->selectAll();
        QTest::keyClick(instructions, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QApplication::clipboard()->text(), instructions->toPlainText());
        QVERIFY(dialog.rect().contains(rectInParent(close, &dialog)));
    }

    void compactFocusCycleUsesVisibleSelectorAcrossSizeTransitions() {
        Lib lib;
#ifdef HN_QPA_SCREEN_TEST_API
        IsolatedScreenGeometry screen;
#endif
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        auto *selector = dialog.findChild<QComboBox *>(QStringLiteral("hnSettingsPageSelector"));
        auto *navigation = dialog.findChild<QListWidget *>(QStringLiteral("hnSettingsNavigation"));
        auto *tabBar = dialog.tabs()->tabBar();
        auto *close = dialog.findChild<QPushButton *>(QStringLiteral("hnSettingsClose"));
        QVERIFY(selector && navigation && tabBar && close);

        dialog.resize(1000, 760);
        dialog.show();
        QTRY_VERIFY(navigation->isVisible());
        QVERIFY(!selector->isVisible());
        QVERIFY(!tabBar->isVisible());
        QCOMPARE(tabBar->focusPolicy(), Qt::NoFocus);
        QVERIFY(dialog.tabs()->focusProxy() == nullptr);
        navigation->setFocus();
        QTRY_VERIFY(navigation->hasFocus());

        dialog.resize(520, 460);
        QTRY_VERIFY(selector->isVisible());
        QTRY_VERIFY(!navigation->isVisible());
        QTRY_VERIFY(selector->hasFocus());
        QVERIFY(!tabBar->isVisible());
        QCOMPARE(tabBar->focusPolicy(), Qt::NoFocus);

        const auto traverseFromClose = [&](Qt::Key key, QWidget *expectedNavigation) {
            close->setFocus();
            QTRY_VERIFY(close->hasFocus());
            bool expectedNavigationReached = false;
            bool wrapped = false;
            for (int step = 0; step < 32; ++step) {
                QWidget *current = QApplication::focusWidget();
                QVERIFY(current);
                QVERIFY2(current->isVisible(), qPrintable(QStringLiteral("hidden widget received focus: %1")
                    .arg(current->objectName().isEmpty() ? current->metaObject()->className() : current->objectName())));
                QTest::keyClick(current, key);
                QTRY_VERIFY(QApplication::focusWidget() != current);
                QWidget *next = QApplication::focusWidget();
                QVERIFY(next);
                QVERIFY2(next->isVisible(), qPrintable(QStringLiteral("hidden widget received focus: %1")
                    .arg(next->objectName().isEmpty() ? next->metaObject()->className() : next->objectName())));
                QVERIFY(next != tabBar);
                expectedNavigationReached = expectedNavigationReached || next == expectedNavigation;
                if (next == close) {
                    wrapped = true;
                    break;
                }
            }
            QVERIFY(wrapped);
            QVERIFY(expectedNavigationReached);
        };

        traverseFromClose(Qt::Key_Tab, selector);
        traverseFromClose(Qt::Key_Backtab, selector);

        selector->setFocus();
        QTRY_VERIFY(selector->hasFocus());
        dialog.resize(1000, 760);
        QTRY_VERIFY(navigation->isVisible());
        QTRY_VERIFY(!selector->isVisible());
        QTRY_VERIFY(navigation->hasFocus());
        QVERIFY(!tabBar->isVisible());
        QVERIFY(dialog.tabs()->focusProxy() == nullptr);
        QCOMPARE(tabBar->focusPolicy(), Qt::NoFocus);
        traverseFromClose(Qt::Key_Tab, navigation);
        traverseFromClose(Qt::Key_Backtab, navigation);
        navigation->setFocus();
        QTRY_VERIFY(navigation->hasFocus());
        dialog.resize(520, 460);
        QTRY_VERIFY(selector->isVisible());
        QTRY_VERIFY(!navigation->isVisible());
        QTRY_VERIFY(selector->hasFocus());
        traverseFromClose(Qt::Key_Tab, selector);
        traverseFromClose(Qt::Key_Backtab, selector);
    }
};

QTEST_MAIN(AssistantsSettingsTest)
#include "app_assistants_settings_test.moc"
