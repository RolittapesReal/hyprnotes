#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "settings_dialog.h"
#include "action_row.h"
#include "ui_common.h"
#include <hn/theme/theme_io.h>
#include <QCheckBox>
#include <QComboBox>
#include <QAbstractItemView>
#include <QAbstractButton>
#include <QApplication>
#include <QHeaderView>
#include <QFileDialog>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLayout>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QTimer>
#include <QWindow>
#include <QtMath>
#include <utility>
#include <tuple>

using namespace hn::app;

namespace {
class ItemTextRectProbe final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    mutable QStyleOptionViewItem appearanceOption;
    mutable bool sawAppearance = false;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        if (index.row() == 0) {
            appearanceOption = option;
            initStyleOption(&appearanceOption, index);
            sawAppearance = true;
        }
        QStyledItemDelegate::paint(painter, option, index);
    }
};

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
    void settingsChangesStayDraftUntilApply() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        const auto original = controller.settings().colorScheme;
        dialog.schemeBox()->setCurrentIndex(original == "dark" ? 1 : 2);
        QCOMPARE(controller.settings().colorScheme, original);
        QVERIFY(dialog.applyButton()->isEnabled());
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().colorScheme, original == "dark" ? QString("light") : QString("dark"));
        QVERIFY(!dialog.applyButton()->isEnabled());
        dialog.schemeBox()->setCurrentIndex(original == "dark" ? 2 : 1);
        QVERIFY(dialog.applyButton()->isEnabled());
        dialog.discardButton()->click();
        QCOMPARE(dialog.schemeBox()->currentIndex(), original == "dark" ? 1 : 2);
        QVERIFY(dialog.findChild<QRadioButton *>(QStringLiteral("hnSchemeOption%1").arg(original == "dark" ? 1 : 2))->isChecked());
        QCOMPARE(controller.settings().colorScheme, original == "dark" ? QString("light") : QString("dark"));
    }

    void resetSynchronizesVisibleSegmentedScheme() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto applied = controller.settings();
        applied.colorScheme = hn::theme::Config::defaults().colorScheme == QStringLiteral("dark")
            ? QStringLiteral("light") : QStringLiteral("dark");
        controller.applySettings(applied, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resetButton()->click();
        const int expected = hn::theme::Config::defaults().colorScheme == QStringLiteral("dark") ? 2 :
            hn::theme::Config::defaults().colorScheme == QStringLiteral("light") ? 1 : 0;
        QCOMPARE(dialog.schemeBox()->currentIndex(), expected);
        QVERIFY(dialog.findChild<QRadioButton *>(QStringLiteral("hnSchemeOption%1").arg(expected))->isChecked());
        QVERIFY(dialog.applyButton()->isEnabled());
    }

    void externallyAppliedSameDraftValueBecomesNewBaseline() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.schemeBox()->setCurrentIndex(2);
        QVERIFY(dialog.applyButton()->isEnabled());
        auto external = controller.settings(); external.colorScheme = QStringLiteral("dark");
        controller.applySettings(external, controller.prefs());
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().colorScheme, QStringLiteral("dark"));
        QCOMPARE(dialog.schemeBox()->currentIndex(), 2);
        QVERIFY(!dialog.applyButton()->isEnabled());
        QVERIFY(!dialog.discardButton()->isEnabled());
    }

    void schemeLabelsArePaintedAtTheCenterOfEachSegment() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 14; settings.colorScheme = "light";
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(1000, 760); dialog.show();
        QTest::qWait(180);
        for (int index = 0; index < 3; ++index) {
            auto *option = dialog.findChild<QRadioButton *>(QString("hnSchemeOption%1").arg(index));
            QVERIFY(option && option->isVisible());
            option->clearFocus();
            const QImage image = option->grab().toImage().convertToFormat(QImage::Format_ARGB32);
            const QColor ink = controller.theme().text;
            QRect bounds;
            for (int y = 4; y < image.height() - 4; ++y)
                for (int x = 4; x < image.width() - 4; ++x) {
                    const QColor pixel = image.pixelColor(x, y);
                    if (qAbs(pixel.red() - ink.red()) + qAbs(pixel.green() - ink.green()) + qAbs(pixel.blue() - ink.blue()) < 45)
                        bounds |= QRect(x, y, 1, 1);
                }
            QVERIFY(!bounds.isEmpty());
            const qreal ratio = image.devicePixelRatio();
            const qreal inkCenter = (bounds.left() + bounds.right() + 1) / (2.0 * ratio);
            QVERIFY2(qAbs(inkCenter - option->width() / 2.0) <= 2.0,
                     qPrintable(QString("%1 painted text center %2; cell center %3")
                         .arg(option->text()).arg(inkCenter).arg(option->width() / 2.0)));
        }
    }

    void themeFileActionsRemainUnclippedAcrossScaleAndResize() {
        PolishProfile profile;
#ifdef HN_QPA_SCREEN_TEST_API
        IsolatedScreenGeometry isolatedScreen;
#endif
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.show();
        for (int px : {14, 32, 18, 14}) {
            auto settings = controller.settings(); settings.fontSize = px; settings.colorScheme = "light";
            auto prefs = controller.prefs(); prefs.fontSize = px;
            controller.applySettings(settings, prefs);
            for (const QSize size : {QSize(1000, 760), QSize(640, 480)}) {
                dialog.resize(size);
                QTRY_COMPARE(dialog.size(), size);
                QCoreApplication::processEvents();
                int checked = 0;
                for (auto *button : dialog.findChildren<QPushButton *>()) {
                    auto *row = dynamic_cast<hn::app::ui::ActionRow *>(button->parentWidget());
                    if (!row || !button->isVisible() ||
                        (!button->text().contains("theme") && button != dialog.removeThemeButton())) continue;
                    ++checked;
                    qInfo() << "Theme action" << px << size << button->text()
                            << "button" << button->geometry() << "row" << row->size()
                            << "styled minimum" << button->minimumSize()
                            << "row hint" << row->sizeHint() << "heightForWidth" << row->heightForWidth(row->width());
                    QTRY_VERIFY2(row->rect().contains(button->geometry()),
                                 qPrintable(QString("%1 clips in its action row at %2 px, %3x%4")
                                     .arg(button->text()).arg(px).arg(size.width()).arg(size.height())));
                }
                QCOMPARE(checked, 3); // All theme-file actions remain intact, including below the scroll fold.
            }
        }
    }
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
        QCOMPARE(controller.theme().baseSize, 14);
        QCOMPARE(dialog.fontSpin()->value(), 14);
        QCOMPARE(controller.settings().fontSize, 0);
        dialog.motionBox()->setChecked(!dialog.motionBox()->isChecked());
        QCOMPARE(controller.settings().fontSize, 0);
        QCOMPARE(dialog.note(), imported);
        dialog.applyButton()->click();
        QCOMPARE(controller.theme().baseSize, 15);
        dialog.schemeBox()->setCurrentIndex(2);
        QCOMPARE(controller.theme().baseSize, 15);
        QCOMPARE(dialog.fontSpin()->value(), 15);
        QCOMPARE(controller.settings().fontSize, 0);
        dialog.applyButton()->click();
        QCOMPARE(controller.theme().baseSize, 19);
        QCOMPARE(dialog.fontSpin()->value(), 19);
        dialog.fontSpin()->setValue(18);
        QCOMPARE(controller.settings().fontSize, 0);
        dialog.applyButton()->click();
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
        dialog.applyButton()->click();
        QSignalSpy changed(&controller, &AppController::themeChanged);
        for (int px : {8, 18, 32}) {
            auto settings = controller.settings();
            settings.fontSize = px;
            settings.colorScheme = "dark";
            controller.applySettings(settings, controller.prefs());
            QCOMPARE(dialog.fontSpin()->value(), px);
            QCOMPARE(dialog.schemeBox()->currentIndex(), 2);
            QVERIFY(dialog.note().isEmpty());
        }
        QCOMPARE(changed.size(), 3);
        auto *reset = dialog.findChild<QPushButton *>("hnThemeDefaultSize");
        QVERIFY(reset);
        reset->click();
        QCOMPARE(controller.settings().fontSize, 32);
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().fontSize, 0);
        QCOMPARE(controller.prefs().fontSize, 0);
        QCOMPARE(dialog.fontSpin()->value(), 19);
        dialog.trayBox()->setChecked(!dialog.trayBox()->isChecked());
        QCOMPARE(controller.settings().fontSize, 0);
        dialog.discardButton()->click();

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

    void settingsFooterFitsAtOrdinaryAndLargeTextWidths() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        auto *row = static_cast<ui::ActionRow *>(dialog.findChild<QWidget *>("hnSettingsActionRow"));
        QVERIFY(row);
        const QString captureDir = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!captureDir.isEmpty()) QVERIFY(QDir().mkpath(captureDir));
        for (const auto &entry : {std::pair{14, QSize(520, 460)}, std::pair{32, QSize(520, 460)}, std::pair{32, QSize(640, 480)}}) {
            auto settings = controller.settings();
            settings.colorScheme = entry.first == 32 ? "dark" : "light";
            settings.fontSize = entry.first;
            controller.applySettings(settings, controller.prefs());
            dialog.resize(entry.second);
            dialog.show();
            dialog.motionBox()->setChecked(!dialog.motionBox()->isChecked());
            QTRY_COMPARE(dialog.fontSpin()->value(), entry.first);
            QTRY_COMPARE(dialog.fontSpin()->font().pixelSize(), entry.first);
            QTRY_COMPARE(dialog.resetButton()->font().pixelSize(), ui::chromePx(12));
            QVERIFY(dialog.applyButton()->isEnabled());
            QTRY_VERIFY(row->width() > 0);
            QTRY_VERIFY(row->height() >= 32);
            auto *pendingHint = dialog.findChild<QLabel *>(QStringLiteral("hnSettingsPendingHint"));
            QVERIFY(pendingHint);
            QCOMPARE(pendingHint->text(), QStringLiteral("Pending"));
            QTRY_COMPARE(pendingHint->font().pixelSize(), ui::chromePx(12));
            const QList<QPushButton *> controls{dialog.discardButton(), dialog.applyButton(), dialog.findChild<QPushButton *>("hnSettingsClose")};
            for (auto *control : controls) QTRY_VERIFY2(row->rect().contains(control->geometry()),
                qPrintable(QStringLiteral("%1 row=%2 parent=%3 button=%4 hint=%5")
                    .arg(control->text())
                    .arg(QStringLiteral("%1,%2 %3x%4").arg(row->x()).arg(row->y()).arg(row->width()).arg(row->height()))
                    .arg(QStringLiteral("%1x%2").arg(row->parentWidget()->width()).arg(row->parentWidget()->height()))
                    .arg(QStringLiteral("%1,%2 %3x%4").arg(control->x()).arg(control->y()).arg(control->width()).arg(control->height()))
                    .arg(QStringLiteral("%1x%2").arg(control->sizeHint().width()).arg(control->sizeHint().height()))));
            auto *statusRow = dialog.findChild<QWidget *>("hnSettingsStatusRow");
            QVERIFY(statusRow && statusRow->rect().contains(dialog.resetButton()->geometry()));
            if (entry.first == 32)
                qInfo() << "Settings footer geometry" << entry.second << "footer" << statusRow->parentWidget()->size()
                        << "status" << statusRow->size() << "hint" << pendingHint->geometry()
                        << "reset" << dialog.resetButton()->geometry() << "action" << row->size();
            QPushButton *closeControl = dialog.findChild<QPushButton *>("hnSettingsClose");
            QVERIFY(closeControl);
            dialog.resetButton()->setFocus();
            QTRY_VERIFY(dialog.resetButton()->hasFocus());
            QTest::keyClick(dialog.resetButton(), Qt::Key_Tab);
            QTRY_VERIFY(dialog.discardButton()->hasFocus());
            QTest::keyClick(dialog.discardButton(), Qt::Key_Tab);
            QTRY_VERIFY(dialog.applyButton()->hasFocus());
            QTest::keyClick(dialog.applyButton(), Qt::Key_Tab);
            QTRY_VERIFY(closeControl->hasFocus());
            const auto *close = controls.last();
            const int iconWidth = close->icon().isNull() ? 0 : close->iconSize().width() + 8;
            QVERIFY(QFontMetrics(close->font()).horizontalAdvance(close->text()) <= close->width() - 24 - iconWidth);
            for (int i = 0; i < controls.size(); ++i)
                for (int j = i + 1; j < controls.size(); ++j)
                    QVERIFY(!controls.at(i)->geometry().intersects(controls.at(j)->geometry()));
            if (!captureDir.isEmpty() && (entry.first == 14 || entry.second.width() == 640)) {
                const QString filename = QString("settings-footer-%1px-%2.png").arg(entry.first).arg(entry.second.width());
                QVERIFY(dialog.grab().save(QDir(captureDir).filePath(filename)));
            }
            dialog.discardButton()->click();
        }
    }

    void settingsCloseIconTracksInterfaceTextSizeWhileOpen() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(1000, 760);
        dialog.show();
        auto *close = dialog.findChild<QPushButton *>("hnSettingsClose");
        auto *navigation = dialog.findChild<QListWidget *>("hnSettingsNavigation");
        QVERIFY(close && navigation);
        for (int px : {14, 32, 14}) {
            auto settings = controller.settings(); settings.fontSize = px;
            auto prefs = controller.prefs(); prefs.fontSize = px;
            controller.applySettings(settings, prefs);
            const int iconPx = hn::app::ui::chromePx(12);
            QCOMPARE(close->iconSize(), QSize(iconPx, iconPx));
            QVERIFY(close->icon().availableSizes().contains(QSize(iconPx, iconPx)));
            const int navigationIconPx = hn::app::ui::chromePx(16);
            QCOMPARE(navigation->iconSize(), QSize(navigationIconPx, navigationIconPx));
            QVERIFY(dialog.isVisible());
        }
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
        auto *navigation = dialog.findChild<QListWidget *>("hnSettingsNavigation");
        auto *title = dialog.findChild<QLabel *>("hnSettingsTitle");
        QVERIFY(selector);
        QVERIFY(navigation);
        QVERIFY(title);
        QTRY_VERIFY(selector->isVisible());
        QCOMPARE(selector->count(), 6);
        QVERIFY(!dialog.tabs()->tabBar()->isVisible());
        QVERIFY(!navigation->isVisible());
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

        dialog.resize(1366, 768);
        QTRY_VERIFY(!selector->isVisible());
        QTRY_VERIFY(navigation->isVisible());
        QCOMPARE(dialog.tabs()->currentIndex(), 3);
        navigation->setFocus();
        QTRY_VERIFY(navigation->hasFocus());
        dialog.resize(520, 460);
        QTRY_VERIFY(selector->isVisible());
        QTRY_VERIFY(!navigation->isVisible());
        QTRY_VERIFY(selector->hasFocus());
        QCOMPARE(selector->currentIndex(), 3);
        dialog.resize(1366, 768);
        QTRY_VERIFY(navigation->isVisible());
        QTRY_VERIFY(navigation->hasFocus());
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
        QTRY_VERIFY(navigation->isVisible());
        QVERIFY(!dialog.tabs()->tabBar()->isVisible());
        QCOMPARE(dialog.tabs()->currentIndex(), 3);
        QApplication::processEvents();
        for (auto *fade : dialog.findChildren<hn::app::ui::FadeOverlay *>())
            QTRY_VERIFY(!fade->running());
        const QRect navigationRect = inWidget(navigation, &dialog);
        QVERIFY(dialog.rect().contains(navigationRect));
        QVERIFY(navigationRect.width() > 0 && navigationRect.height() > 0);
        QCOMPARE(navigation->count(), 6);
        if (const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !output.isEmpty())
            QVERIFY(dialog.grab().save(output + "/settings-840-reset.png"));
    }

    void wideNavigationRecalculatesForLargeThemeText() {
        PolishProfile profile;
        IsolatedScreenGeometry screen;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(840, 720);
        dialog.show();
        auto *navigation = dialog.findChild<QListWidget *>("hnSettingsNavigation");
        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        QVERIFY(navigation && selector);
        ItemTextRectProbe probe(navigation);
        navigation->setItemDelegate(&probe);
        for (int fontSize : {18, 32, 18, 32}) {
            auto settings = controller.settings();
            settings.fontSize = fontSize;
            settings.colorScheme = "light";
            controller.applySettings(settings, controller.prefs());
            QTRY_COMPARE(controller.theme().baseSize, fontSize);
            for (int height : {720, 460, 720}) {
                dialog.resize(840, height);
                QTRY_VERIFY(navigation->isVisible());
                QTRY_VERIFY(!selector->isVisible());
                const int requiredItemWidth = navigation->sizeHintForColumn(0);
                QTRY_VERIFY(navigation->viewport()->width() >= requiredItemWidth);
                QVERIFY2(navigation->viewport()->width() >= requiredItemWidth,
                         qPrintable(QString("Navigation viewport %1 is narrower than the styled page label width %2 at %3 px and %4 px high")
                             .arg(navigation->viewport()->width()).arg(requiredItemWidth)
                             .arg(fontSize).arg(height)));
                if (fontSize == 32) {
                    navigation->setCurrentRow(0);
                    navigation->setFocus();
                    dialog.grab();
                    QVERIFY(probe.sawAppearance);
                    const auto &option = probe.appearanceOption;
                    const QRect textRect = option.widget->style()->subElementRect(
                        QStyle::SE_ItemViewItemText, &option, option.widget);
                    const int drawMargin = option.widget->style()->pixelMetric(
                        QStyle::PM_FocusFrameHMargin, &option, option.widget) + 1;
                    const QFontMetrics paintMetrics(option.font);
                    const int usableTextWidth = textRect.width() - 2 * drawMargin;
                    for (int row = 0; row < navigation->count(); ++row) {
                        const QString label = navigation->item(row)->text();
                        const int textWidth = paintMetrics.horizontalAdvance(label);
                        QVERIFY2(textWidth <= usableTextWidth,
                                 qPrintable(QString("%1 needs %2 px but Qt's item draw area is %3 px (text rect %4 minus %5 px paint margins) at 840x%6")
                                     .arg(label).arg(textWidth).arg(usableTextWidth)
                                     .arg(textRect.width()).arg(drawMargin).arg(height)));
                    }
                }
                QCOMPARE(navigation->count(), 6);
                if (fontSize == 32) {
                    const QString output = qEnvironmentVariable("HN_SCREENSHOT_DIR");
                    if (!output.isEmpty()) QVERIFY(dialog.grab().save(output + QString("/settings-840x%1-32-labels.png").arg(height)));
                }
            }
        }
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

    void appearanceComboEnterNeverLaunchesImportTheme() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(840, 720);
        dialog.show();
        auto *scheme = dialog.schemeBox();
        auto *system = dialog.findChild<QRadioButton *>("hnSchemeOption0");
        QVERIFY(scheme);
        QVERIFY(system);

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
        QTRY_VERIFY(system->isVisible());
        system->setFocus();
        QTRY_VERIFY(system->hasFocus());
        modalGuard.start();
        QTest::keyClick(system, Qt::Key_Return);
        QTest::qWait(30);
        QTest::keyClick(system, Qt::Key_Enter);
        QTest::qWait(30);
        dialog.resize(520, 460);
        QTRY_VERIFY(scheme->isVisible());
        scheme->setFocus();
        QTRY_VERIFY(scheme->hasFocus());
        QTest::keyClick(scheme, Qt::Key_Home);
        QTest::keyClick(scheme, Qt::Key_Return);
        QTest::keyClick(scheme, Qt::Key_Enter);
        QTest::qWait(30);
        modalGuard.stop();

        QVERIFY2(!importDialogOpened, "Enter on the focused color scheme selector opened Import theme");
        QCOMPARE(scheme->currentIndex(), 0);
    }

    void settingsResponsiveNavigationCaptures() {
        PolishProfile profile;
        IsolatedScreenGeometry screen;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(1000, 760);
        dialog.show();
        const QString output = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (output.isEmpty()) QSKIP("Set HN_SCREENSHOT_DIR to capture isolated Settings previews");
        auto *navigation = dialog.findChild<QListWidget *>("hnSettingsNavigation");
        auto *selector = dialog.findChild<QComboBox *>("hnSettingsPageSelector");
        QVERIFY(navigation && selector);
        dialog.schemeBox()->setCurrentIndex(1);
        dialog.resize(1000, 760);
        QTRY_VERIFY(!selector->isVisible());
        QTRY_VERIFY(navigation->isVisible());
        for (int page = 0; page < dialog.tabs()->count(); ++page) {
            dialog.showTab(page);
            QCOMPARE(dialog.tabs()->currentIndex(), page);
            for (auto *fade : dialog.findChildren<hn::app::ui::FadeOverlay *>())
                QTRY_VERIFY(!fade->running());
            const QString path = QString("%1/settings-light-default-wide-page%2.png").arg(output).arg(page);
            QVERIFY2(dialog.grab().save(path), qPrintable(QString("Could not save %1").arg(path)));
        }
        dialog.showTab(0);
        for (const auto &[schemeIndex, mode] : {std::pair{1, QString("light")}, std::pair{2, QString("dark")}}) {
            dialog.schemeBox()->setCurrentIndex(schemeIndex);
            dialog.fontSpin()->setValue(18);
            dialog.applyButton()->click();
            QTRY_COMPARE(controller.theme().baseSize, 18);
            dialog.resize(1000, 760);
            const QString path = QString("%1/settings-%2-18-wide-appearance.png").arg(output, mode);
            QVERIFY2(dialog.grab().save(path), qPrintable(QString("Could not save %1").arg(path)));
        }
        dialog.schemeBox()->setCurrentIndex(1);
        dialog.fontSpin()->setValue(32);
        dialog.applyButton()->click();
        QTRY_COMPARE(controller.theme().baseSize, 32);
        for (const auto &[size, suffix] : {std::pair{QSize(1000, 760), QString("wide")},
                                            std::pair{QSize(640, 520), QString("tile")}}) {
            dialog.resize(size);
            const bool compact = size.width() == 640;
            QTRY_COMPARE(selector->isVisible(), compact);
            QTRY_COMPARE(navigation->isVisible(), !compact);
            const QString path = QString("%1/settings-light-32-%2-appearance.png").arg(output, suffix);
            QVERIFY2(dialog.grab().save(path), qPrintable(QString("Could not save %1").arg(path)));
        }
        for (const auto &[schemeIndex, fontSize, mode] : {
                 std::tuple{1, 14, QString("light")}, std::tuple{2, 32, QString("dark")}}) {
            dialog.schemeBox()->setCurrentIndex(schemeIndex);
            dialog.fontSpin()->setValue(fontSize);
            dialog.applyButton()->click();
            QTRY_COMPARE(controller.theme().baseSize, fontSize);
            for (const auto &[size, suffix] : {std::pair{QSize(640, 480), QString("640x480")},
                                                std::pair{QSize(960, 520), QString("960x520")}}) {
                dialog.resize(size);
                QTRY_VERIFY(dialog.width() == size.width());
                for (auto *fade : dialog.findChildren<hn::app::ui::FadeOverlay *>())
                    QTRY_VERIFY(!fade->running());
                const QString path = QString("%1/settings-afterfix-%2-%3-%4.png")
                    .arg(output, mode, QString::number(fontSize), suffix);
                QVERIFY2(dialog.grab().save(path), qPrintable(QString("Could not save %1").arg(path)));
                if (fontSize == 32) {
                    auto *appearance = qobject_cast<QScrollArea *>(dialog.tabs()->widget(0));
                    auto *reset = dialog.findChild<QPushButton *>("hnThemeDefaultSize");
                    QVERIFY(appearance && reset);
                    appearance->ensureWidgetVisible(reset, 0, 0);
                    QTRY_VERIFY(appearance->viewport()->rect().contains(inWidget(reset, appearance->viewport())));
                    const QString resetPath = QString("%1/settings-afterfix-dark-32-%2-reset.png")
                        .arg(output, suffix);
                    QVERIFY2(dialog.grab().save(resetPath), qPrintable(QString("Could not save %1").arg(resetPath)));
                }
            }
        }
    }

    void settingsRowsKeepTheirControlsAndStackAtNarrowWidth() {
        PolishProfile profile;
        IsolatedScreenGeometry screen;
        apptest::Lib lib;
        AppController controller(lib.opts());
        SettingsDialog dialog(&controller);
        dialog.resize(1000, 760);
        dialog.show();
        QTRY_COMPARE(dialog.size(), QSize(1000, 760));
        auto *row = dialog.tabs()->currentWidget()->findChild<QWidget *>("hnSettingsRow");
        QVERIFY(row && row->isVisible());
        auto *rowLayout = qobject_cast<QVBoxLayout *>(row->layout());
        QVERIFY(rowLayout && rowLayout->count() > 0);
        auto *adaptive = qobject_cast<QBoxLayout *>(rowLayout->itemAt(0)->layout());
        QVERIFY(adaptive);
        QTRY_COMPARE(adaptive->direction(), QBoxLayout::LeftToRight);
        QVERIFY(dialog.findChildren<QWidget *>("hnSettingsRow").size() >= 4);
        auto *scheme = dialog.schemeBox();
        auto *selectedScheme = dialog.findChild<QRadioButton *>("hnSchemeOption0");
        auto *title = dialog.findChild<QLabel *>("hnSettingsTitle");
        QVERIFY(scheme && selectedScheme);
        QVERIFY(title);
        QTRY_VERIFY(selectedScheme->isVisible());
        QTRY_VERIFY(!title->isVisible());
        QVERIFY(!scheme->isVisible());
        selectedScheme->setFocus();
        QTRY_VERIFY(selectedScheme->hasFocus());
        dialog.resize(520, 460);
        QTRY_COMPARE(adaptive->direction(), QBoxLayout::TopToBottom);
        QTRY_VERIFY(title->isVisible());
        QTRY_VERIFY(scheme->isVisible());
        QTRY_VERIFY(!selectedScheme->isVisible());
        QTRY_VERIFY(scheme->hasFocus());
        dialog.resize(1000, 760);
        QTRY_VERIFY(selectedScheme->isVisible());
        QTRY_VERIFY(!scheme->isVisible());
        QTRY_VERIFY(selectedScheme->hasFocus());
        for (int page = 0; page < dialog.tabs()->count(); ++page) {
            dialog.showTab(page);
            QVERIFY(dialog.tabs()->currentWidget());
        }
        QVERIFY(dialog.schemeBox());
        QVERIFY(dialog.themeBox());
        QVERIFY(dialog.removeThemeButton());
        QVERIFY(dialog.motionBox());
    }

    void appearanceControlsStayAlignedAndReachable_data() {
        QTest::addColumn<int>("fontPx");
        QTest::addColumn<QSize>("windowSize");
        QTest::newRow("14-wide") << 14 << QSize(1000, 760);
        QTest::newRow("14-compact") << 14 << QSize(640, 480);
        QTest::newRow("32-wide") << 32 << QSize(1000, 760);
        QTest::newRow("32-compact") << 32 << QSize(640, 480);
    }

    void appearanceControlsStayAlignedAndReachable() {
        QFETCH(int, fontPx);
        QFETCH(QSize, windowSize);
        PolishProfile profile;
        IsolatedScreenGeometry screen;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings();
        settings.fontSize = fontPx;
        settings.colorScheme = "light";
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        dialog.resize(windowSize);
        dialog.show();
        QTRY_COMPARE(dialog.size(), windowSize);

        auto *number = dialog.fontSpin()->findChild<QLineEdit *>();
        QVERIFY(number);
        QTRY_COMPARE(dialog.fontSpin()->value(), fontPx);

        auto *area = qobject_cast<QScrollArea *>(dialog.tabs()->widget(0));
        auto *footer = dialog.findChild<QWidget *>("hnSettingsFooterRow");
        QVERIFY(area && footer);
        QTRY_VERIFY(area->viewport()->height() > 0);
        const QRect viewportInDialog = inWidget(area->viewport(), &dialog);
        const QRect footerInDialog = inWidget(footer, &dialog);
        QVERIFY2(!viewportInDialog.intersects(footerInDialog), "Fixed footer must sit below the scroll viewport");
        const QRect motionBeforeScroll = inWidget(dialog.motionBox(), area->viewport());
        if (!area->viewport()->rect().contains(motionBeforeScroll))
            QVERIFY(area->verticalScrollBar()->maximum() > 0);
        dialog.motionBox()->setFocus(Qt::OtherFocusReason);
        QTRY_VERIFY(dialog.motionBox()->hasFocus());
        area->ensureWidgetVisible(dialog.motionBox());
        QTRY_VERIFY2(area->viewport()->rect().contains(inWidget(dialog.motionBox(), area->viewport())),
                     "Reduce motion must be reachable by scrolling above the footer");
        QVERIFY(!inWidget(dialog.motionBox(), &dialog).intersects(footerInDialog));

        auto *reset = dialog.findChild<QPushButton *>("hnThemeDefaultSize");
        QVERIFY(reset);
        QTRY_VERIFY(reset->width() > 0);
        QTRY_VERIFY2(QFontMetrics(reset->font()).horizontalAdvance(reset->text()) <= reset->width() - 24,
                     "Theme text size reset should stay on one line at 14 px and 32 px");
        QVERIFY(number->alignment().testFlag(Qt::AlignHCenter));

        if (fontPx == 14 && windowSize.width() == 1000) {
            auto *system = dialog.findChild<QRadioButton *>("hnSchemeOption0");
            auto *light = dialog.findChild<QRadioButton *>("hnSchemeOption1");
            auto *dark = dialog.findChild<QRadioButton *>("hnSchemeOption2");
            QVERIFY(system && light && dark);
            const QWidget *segments = light->parentWidget();
            QTRY_VERIFY(system->isVisible() && light->isVisible() && dark->isVisible());
            QVERIFY(qAbs(system->width() - light->width()) <= 1);
            QVERIFY(qAbs(light->width() - dark->width()) <= 1);
            for (auto *option : {system, light, dark}) {
                QStyleOptionButton styleOption;
                styleOption.initFrom(option);
                styleOption.text = option->text();
                styleOption.features = QStyleOptionButton::None;
                const QRect textBounds = option->style()->subElementRect(
                    QStyle::SE_RadioButtonContents, &styleOption, option);
                QVERIFY2(QFontMetrics(option->font()).horizontalAdvance(option->text()) <= textBounds.width(),
                         qPrintable(QString("Scheme label '%1' exceeds its styled segment bounds").arg(option->text())));
            }
            const int groupCenter = segments->rect().center().x();
            const int selectedCenter = light->geometry().center().x();
            QVERIFY2(qAbs(groupCenter - selectedCenter) <= 1,
                     "Equal-width scheme segments should center Light in the control");
        }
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
        QVERIFY(!dialog.applyButton()->isEnabled());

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
        QVERIFY(dialog.applyButton()->isEnabled());
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().keybindings.value("new-note"), QKeySequence("Ctrl+Alt+N"));
        for (auto it = expected.cbegin(); it != expected.cend(); ++it)
            QVERIFY(!controller.settings().keybindings.contains(it.key()));
        QVERIFY(!controller.settings().keybindings.contains(QString()));
    }

    void revertingCustomKeyToBaselineClearsPendingEdit() {
        PolishProfile profile;
        apptest::Lib lib;
        AppController controller(lib.opts());
        auto settings = controller.settings();
        settings.keybindings[QStringLiteral("new-note")] = QKeySequence(QStringLiteral("Ctrl+Alt+B"));
        controller.applySettings(settings, controller.prefs());
        SettingsDialog dialog(&controller);
        auto *editor = qobject_cast<QKeySequenceEdit *>(dialog.keysTable()->cellWidget(0, 1));
        QVERIFY(editor);
        editor->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+I")));
        QVERIFY(QMetaObject::invokeMethod(editor, "editingFinished", Qt::DirectConnection));
        QVERIFY(dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings().keybindings.value(QStringLiteral("new-note")), QKeySequence(QStringLiteral("Ctrl+Alt+B")));
        editor->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+B")));
        QVERIFY(QMetaObject::invokeMethod(editor, "editingFinished", Qt::DirectConnection));
        QCOMPARE(dialog.keysTable()->item(0, 0)->data(Qt::UserRole).toString(), QStringLiteral("new-note"));
        QVERIFY(!dialog.applyButton()->isEnabled());
        QCOMPARE(controller.settings().keybindings.value(QStringLiteral("new-note")), QKeySequence(QStringLiteral("Ctrl+Alt+B")));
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
                        .arg(table->viewport()->width()).arg(table->viewport()->height()) +
                        QStringLiteral(" table=%1,%2 %3x%4 page=%5x%6 tabs=%7x%8 pageArea=%9x%10 footer=%11x%12")
                            .arg(table->x()).arg(table->y()).arg(table->width()).arg(table->height())
                            .arg(table->parentWidget()->width()).arg(table->parentWidget()->height())
                            .arg(dialog.tabs()->width()).arg(dialog.tabs()->height())
                            .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsPageArea"))->width())
                            .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsPageArea"))->height())
                            .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsFooterRow"))->width())
                            .arg(dialog.findChild<QWidget *>(QStringLiteral("hnSettingsFooterRow"))->height())));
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
        QCOMPARE(controller.settings().theme, QString("modernist"));
        QCOMPARE(controller.settings().colorScheme, QString("light"));
        QCOMPARE(dialog.schemeBox()->currentIndex(), 2);
        dialog.applyButton()->click();
        QCOMPARE(controller.settings().theme, QString("catppuccin-mocha"));
        QCOMPARE(controller.settings().colorScheme, QString("dark"));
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
        const QString pendingTheme = dialog.themeBox()->currentText();
        QVERIFY(!dialog.importThemeFile(profile.dir.filePath("missing.json")));
        QCOMPARE(controller.settings(), before);
        QCOMPARE(dialog.themeBox()->currentText(), pendingTheme);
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
