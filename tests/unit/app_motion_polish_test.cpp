#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "ui_common.h"
#include "settings_dialog.h"
#include <QCheckBox>
#include <QTabWidget>
#include <QElapsedTimer>
#include <QEvent>
#include <QSignalSpy>
#include <QMenu>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QPointer>
#include <QVector>
#include <QComboBox>
#include <QDir>
#include <QWindow>
#include <QListView>
#include <QMouseEvent>
#include <QEnterEvent>
#include <QPainter>
#include <QStyleOptionViewItem>
#include "note_list.h"

namespace ui = hn::app::ui;
struct PaintCounter : QObject {
    int paints = 0;
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Paint) ++paints;
        return false;
    }
};

class AppMotionPolishTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { ui::setReducedMotion(false); }
    void hoverFeedbackPreservesInputAndRespectsReducedMotion() {
        ui::setTheme(hn::theme::loadTheme("modernist", false));
        QWidget host;
        QPushButton button("Choose", &host);
        host.resize(300, 150); button.setGeometry(20, 20, 120, 36);
        host.show(); QCoreApplication::processEvents();
        QCOMPARE(button.cursor().shape(), Qt::PointingHandCursor);
        QSignalSpy clicked(&button, &QPushButton::clicked);
        QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(30, 30));
        QCoreApplication::sendEvent(&button, &enter);
        QCoreApplication::processEvents();
        auto *fade = button.findChild<ui::FadeOverlay *>("hnHoverReveal");
        QVERIFY(fade && fade->running());
        QVERIFY(fade->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(fade->focusPolicy(), Qt::NoFocus);
        QTest::mouseClick(&button, Qt::LeftButton);
        QCOMPARE(clicked.size(), 1);
        QVERIFY(!fade->running());
        QCoreApplication::sendEvent(&button, &enter);
        // Cancel a not-yet-started transition too.
        ui::setReducedMotion(true);
        QCoreApplication::processEvents();
        QVERIFY(!fade->running());
        button.setEnabled(false);
        QCOMPARE(button.cursor().shape(), Qt::ArrowCursor);
        button.setEnabled(true);
        QCOMPARE(button.cursor().shape(), Qt::PointingHandCursor);
        QLineEdit input(&host); input.ensurePolished();
        QCOMPARE(input.cursor().shape(), Qt::IBeamCursor);
    }
    void noteHoverAddsAQuietWashWithoutSelectingTheRow() {
        for (bool dark : {false, true}) {
            const auto theme = hn::theme::loadTheme("modernist", dark);
            ui::setTheme(theme);
            hn::core::IndexRow row; row.title = "A slower Sunday"; row.relPath = "Sunday.md";
            hn::app::NoteListModel model; model.setRows({row}, false);
            hn::app::NoteDelegate delegate;
            QImage normal(300, 90, QImage::Format_ARGB32), hover(normal.size(), normal.format());
            QStyleOptionViewItem option; option.rect = normal.rect(); option.state = QStyle::State_Enabled;
            { QPainter painter(&normal); delegate.paint(&painter, option, model.index(0)); }
            option.state |= QStyle::State_MouseOver;
            { QPainter painter(&hover); delegate.paint(&painter, option, model.index(0)); }
            QCOMPARE(normal.pixelColor(8, 45), hn::theme::surfaces(theme).list);
            QCOMPARE(hover.pixelColor(8, 45), hn::theme::surfaces(theme).hover);
            QVERIFY(hover.pixelColor(8, 45) != hn::theme::surfaces(theme).selected);
        }
    }
    void rowPointersExcludeHeadersAndBlankSpace() {
        ui::setTheme(hn::theme::loadTheme("modernist", false));
        ui::setReducedMotion(true);
        hn::app::RailModel model;
        model.setItems({{hn::app::RailItem::Header, "Folders", {}, -1, 0},
                        {hn::app::RailItem::Folder, "Personal", "Personal", 2, 0},
                        {hn::app::RailItem::Tag, "home", "home", 1, 0}});
        QListView view;
        view.setModel(&model); view.setItemDelegate(new hn::app::RailDelegate(&view));
        view.setMouseTracking(true); view.resize(300, 300); view.show();
        QCoreApplication::processEvents();
        for (int row = 0; row < 3; ++row) {
            QTest::mouseMove(view.viewport(), view.visualRect(model.index(row)).center());
            QCOMPARE(view.viewport()->cursor().shape(), row ? Qt::PointingHandCursor : Qt::ArrowCursor);
        }
        QTest::mouseMove(view.viewport(), QPoint(20, 270));
        QCOMPARE(view.viewport()->cursor().shape(), Qt::ArrowCursor);
    }
    void popupRevealKeepsActionsLiveAndCancelsOnDismissal() {
        const auto t = hn::theme::loadTheme("modernist", false);
        ui::setTheme(t);
        QMenu menu;
        menu.setStyleSheet(hn::theme::styleSheetFor(t));
        auto *action = menu.addAction("Choose");
        QSignalSpy chosen(action, &QAction::triggered);
        menu.popup(QPoint(20, 20));
        QCoreApplication::processEvents();
        auto *fade = menu.findChild<ui::FadeOverlay *>("hnMenuReveal");
        QVERIFY(fade && fade->running());
        QVERIFY(fade->testAttribute(Qt::WA_TransparentForMouseEvents));
        const QImage opening = menu.grab().toImage();
        qInfo() << "QMenu active reveal top-left alpha:" << opening.pixelColor(0, 0).alpha();
        QVERIFY(opening.pixelColor(1, 1).alpha() < 200);
        if (const auto dir = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !dir.isEmpty()) {
            QDir().mkpath(dir);
            opening.save(dir + "/menu-active-light.png");
        }
        QCOMPARE(opening.pixelColor(0, 0).alpha(), 0);
        QVERIFY(menu.testAttribute(Qt::WA_TranslucentBackground));
        QTRY_VERIFY_WITH_TIMEOUT(!fade->running(), 600);
        const QImage settled = menu.grab().toImage();
        QVERIFY(settled.pixelColor(1, 1).alpha() < 200);
        if (const auto dir = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !dir.isEmpty())
            settled.save(dir + "/menu-settled-light.png");
        QCOMPARE(settled.pixelColor(0, 0).alpha(), 0);
        menu.setActiveAction(action);
        QTest::keyClick(&menu, Qt::Key_Return);
        QCOMPARE(chosen.size(), 1);
        QVERIFY(!menu.isVisible());
        QVERIFY(!fade->running());
        ui::setReducedMotion(true);
        menu.popup(QPoint(20, 20));
        QCoreApplication::processEvents();
        QVERIFY(!fade->running());
        QTest::keyClick(&menu, Qt::Key_Escape);
        QVERIFY(!menu.isVisible());
        QCOMPARE(chosen.size(), 1);
    }
    void menuAndSwatchPopupCornersAreTransparentAndKeyboardOperable() {
        ui::setReducedMotion(true);
        QVector<int> menuCornerAlpha, swatchCornerAlpha;
        QVector<int> menuInnerCornerAlpha, swatchInnerCornerAlpha;
        QVector<bool> menuTranslucent, swatchTranslucent;
        QVector<int> comboCornerAlpha, comboInnerCornerAlpha;
        QVector<bool> comboTranslucent;
        const QString screenshotDir = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshotDir.isEmpty()) QDir().mkpath(screenshotDir);
        for (const bool dark : {false, true}) {
            const QString variant = dark ? "dark" : "light";
            const auto t = hn::theme::loadTheme("modernist", dark);
            ui::setTheme(t);
            QMenu menu;
            menu.setStyleSheet(hn::theme::styleSheetFor(t));
            auto *action = menu.addAction("Choose");
            QSignalSpy chosen(action, &QAction::triggered);
            menu.popup(QPoint(20, 20));
            QTRY_VERIFY(menu.isVisible());
            const QImage menuPopup = menu.grab().toImage();
            menuCornerAlpha.push_back(menuPopup.pixelColor(0, 0).alpha());
            menuInnerCornerAlpha.push_back(menuPopup.pixelColor(1, 1).alpha());
            menuTranslucent.push_back(menu.testAttribute(Qt::WA_TranslucentBackground));
            qInfo() << "QMenu settled corner alpha (0,0)/(1,1), dark=" << dark << ":"
                    << menuCornerAlpha.last() << menuInnerCornerAlpha.last();
            if (!screenshotDir.isEmpty()) menuPopup.save(screenshotDir + "/menu-" + variant + ".png");
            menu.setActiveAction(action);
            QTest::keyClick(&menu, Qt::Key_Return);
            QCOMPARE(chosen.size(), 1);

            auto *popover = new ui::SwatchPopover(0);
            QPointer<ui::SwatchPopover> popoverGuard(popover);
            QSignalSpy picked(popover, &ui::SwatchPopover::picked);
            popover->popup(QPoint(40, 40));
            QTRY_VERIFY(popover->isVisible());
            const QImage swatchPopup = popover->grab().toImage();
            swatchCornerAlpha.push_back(swatchPopup.pixelColor(0, 0).alpha());
            swatchInnerCornerAlpha.push_back(swatchPopup.pixelColor(1, 1).alpha());
            swatchTranslucent.push_back(popover->testAttribute(Qt::WA_TranslucentBackground));
            qInfo() << "Swatch settled corner alpha (0,0)/(1,1), dark=" << dark << ":"
                    << swatchCornerAlpha.last() << swatchInnerCornerAlpha.last();
            if (!screenshotDir.isEmpty()) swatchPopup.save(screenshotDir + "/swatch-" + variant + ".png");
            QTest::keyClick(popover, Qt::Key_Right);
            QTest::keyClick(popover, Qt::Key_Space);
            QCOMPARE(picked.size(), 1);
            QCOMPARE(picked.takeFirst().at(0).toInt(), 1);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QVERIFY(popoverGuard.isNull());

            QWidget host;
            host.resize(240, 120);
            host.setStyleSheet(hn::theme::styleSheetFor(t));
            auto *combo = new QComboBox(&host);
            combo->addItems({"First", "Second", "Third"});
            auto *layout = new QVBoxLayout(&host);
            layout->addWidget(combo);
            host.show();
            combo->setFocus();
            QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(combo));
            combo->showPopup();
            QTRY_VERIFY(combo->view()->isVisible());
            QWidget *comboPopup = combo->view()->window();
            const QImage comboPopupImage = comboPopup->grab().toImage();
            comboCornerAlpha.push_back(comboPopupImage.pixelColor(0, 0).alpha());
            comboInnerCornerAlpha.push_back(comboPopupImage.pixelColor(1, 1).alpha());
            comboTranslucent.push_back(comboPopup->testAttribute(Qt::WA_TranslucentBackground));
            QWidget *viewport = combo->view()->viewport();
            QVERIFY(!viewport->mask().isEmpty());
            QCOMPARE(viewport->mask().boundingRect(), viewport->rect());
            qInfo() << "QComboBox popup container corner alpha (0,0)/(1,1), dark=" << dark << ":"
                    << comboCornerAlpha.last() << comboInnerCornerAlpha.last()
                    << "container=" << comboPopup->metaObject()->className()
                    << "parent=" << (comboPopup->parentWidget() ? comboPopup->parentWidget()->metaObject()->className() : "<none>")
                    << "translucent=" << comboTranslucent.last();
            if (!screenshotDir.isEmpty()) comboPopupImage.save(screenshotDir + "/combo-" + variant + ".png");

            const int initialWidth = viewport->width();
            combo->hidePopup();
            host.resize(360, 120);
            QCoreApplication::processEvents();
            combo->showPopup();
            QTRY_VERIFY(combo->view()->isVisible());
            const int grownWidth = viewport->width();
            QVERIFY(grownWidth >= initialWidth);
            QCOMPARE(viewport->mask().boundingRect(), viewport->rect());
            combo->hidePopup();
            host.resize(180, 120);
            QCoreApplication::processEvents();
            combo->showPopup();
            QTRY_VERIFY(combo->view()->isVisible());
            const int shrunkWidth = viewport->width();
            QVERIFY(shrunkWidth <= grownWidth);
            QCOMPARE(viewport->mask().boundingRect(), viewport->rect());

            QSignalSpy selectionChanged(combo, &QComboBox::currentIndexChanged);
            QTest::keyClick(combo->view(), Qt::Key_Down);
            QTest::keyClick(combo->view(), Qt::Key_Down);
            QTest::keyClick(combo->view(), Qt::Key_Return);
            QCOMPARE(combo->currentIndex(), 2);
            QCOMPARE(selectionChanged.size(), 1);
            QTRY_VERIFY(!combo->view()->isVisible());
            combo->setCurrentIndex(0);
            selectionChanged.clear();
            // The offscreen QPA cannot grab the popup's keyboard, so re-activate the host
            // as setup for this independent Escape-selection scenario. Focus restoration
            // after popup dismissal remains an explicit native acceptance check.
            host.activateWindow();
            combo->setFocus();
            QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(combo));
            combo->showPopup();
            QTRY_VERIFY(combo->view()->isVisible());
            QTest::keyClick(combo->view(), Qt::Key_Escape);
            QCOMPARE(combo->currentIndex(), 0);
            QCOMPARE(selectionChanged.size(), 0);
            QTRY_VERIFY_WITH_TIMEOUT(!combo->view()->isVisible(), 1000);
        }
        for (int i = 0; i < 2; ++i) {
            QVERIFY(menuTranslucent.at(i));
            QCOMPARE(menuCornerAlpha.at(i), 0);
            QVERIFY(menuInnerCornerAlpha.at(i) < 200);
            QVERIFY(swatchTranslucent.at(i));
            QCOMPARE(swatchCornerAlpha.at(i), 0);
            QVERIFY(swatchInnerCornerAlpha.at(i) < 200);
            QVERIFY(comboTranslucent.at(i));
            QCOMPARE(comboCornerAlpha.at(i), 0);
            QVERIFY(comboInnerCornerAlpha.at(i) < 200);
        }
    }
    void snapshotDissolvesAndResizeCancels() {
        QWidget target; target.resize(200, 100);
        target.setAutoFillBackground(true);
        auto palette = target.palette();
        palette.setColor(QPalette::Window, Qt::red); target.setPalette(palette);
        target.show();
        ui::FadeOverlay fade(&target);
        const auto previous = fade.snapshot();
        QVERIFY(!previous.isNull());
        palette.setColor(QPalette::Window, Qt::blue); target.setPalette(palette);
        fade.play(previous);
        QCOMPARE(target.grab().toImage().pixelColor(100, 50), QColor(Qt::red));
        QTest::qWait(40);
        const auto middle = target.grab().toImage().pixelColor(100, 50);
        QVERIFY(middle.red() > 0 && middle.blue() > 0);
        QTRY_VERIFY_WITH_TIMEOUT(!fade.running(), 600);
        QCOMPARE(target.grab().toImage().pixelColor(100, 50), QColor(Qt::blue));
        fade.play(previous);
        QVERIFY(fade.running());
        target.resize(240, 120);
        QVERIFY(!fade.running());
        QVERIFY(!fade.isVisible());
        ui::setReducedMotion(true);
        QVERIFY(fade.snapshot().isNull());
    }
    void settingsPagesFadeWithoutDelayingNavigation() {
        apptest::Lib lib;
        hn::app::AppController controller(lib.opts());
        hn::app::SettingsDialog dialog(&controller);
        dialog.show();
        QCoreApplication::processEvents();
        auto *tabs = dialog.tabs();
        auto *page = tabs->currentWidget();
        const QImage previous = page->grab().toImage();
        tabs->setCurrentIndex(1);
        QCOMPARE(tabs->currentIndex(), 1);
        auto *fade = dialog.findChild<ui::FadeOverlay *>();
        QVERIFY(fade);
        QVERIFY(fade->running());
        QVERIFY(fade->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(fade->grab().toImage(), previous);
        tabs->setCurrentIndex(2); // rapid switches immediately select the latest page
        tabs->setCurrentIndex(0);
        QCOMPARE(tabs->currentWidget(), page);
        QVERIFY(fade->running());
        QTRY_VERIFY_WITH_TIMEOUT(!fade->running(), 600);
        QVERIFY(!fade->isVisible());
        tabs->setCurrentIndex(1);
        QVERIFY(fade->running());
        dialog.hide();
        QVERIFY(!fade->running());
        dialog.show();
        QVERIFY(!fade->isVisible());
        ui::setReducedMotion(true);
        tabs->setCurrentIndex(2);
        QVERIFY(!fade->running());
        QVERIFY(!fade->isVisible());
    }
    void noteSwitchDissolvesPreviousViewAndKeepsEditorLive() {
        apptest::Lib lib;
        lib.write("a.md", "# Alpha\n\nFirst note\n");
        lib.write("b.md", "# Beta\n\nSecond note\n");
        hn::app::AppController controller(lib.opts());
        controller.showOrganizer();
        controller.openInOrganizer("a.md");
        auto *organizer = controller.organizer();
        auto *fade = organizer->findChild<ui::FadeOverlay *>();
        QVERIFY(fade);
        QTRY_VERIFY_WITH_TIMEOUT(!fade->running(), 600);
        QCoreApplication::processEvents();
        const QImage previous = organizer->editorPane()->grab().toImage();
        auto *next = controller.openInOrganizer("b.md");
        QVERIFY(next);
        QCOMPARE(organizer->currentSession(), next);
        QVERIFY(fade->running());
        QCOMPARE(fade->grab().toImage(), previous);
        apptest::typeText(next, "Typed during transition");
        QVERIFY(next->editor()->toMarkdownBytes().contains("Typed during transition"));
        controller.openInOrganizer("a.md");
        QCOMPARE(organizer->currentSession()->rel(), QString("a.md"));
        QTRY_VERIFY_WITH_TIMEOUT(!fade->running(), 600);
        QVERIFY(!fade->isVisible());
        QTRY_VERIFY(lib.read("b.md").contains("Typed during transition"));
        auto settings = controller.settings(); settings.reduceMotion = true;
        controller.applySettings(settings, controller.prefs());
        controller.openInOrganizer("b.md");
        QVERIFY(!fade->running());
        QVERIFY(!fade->isVisible());
    }
    void reducedMotionCancelsAnExistingFade() {
        QWidget target; target.resize(200, 100); target.show();
        ui::FadeOverlay fade(&target);
        PaintCounter counter; fade.installEventFilter(&counter);
        ui::setReducedMotion(false);
        fade.play();
        QVERIFY(fade.running());
        QVERIFY(fade.isVisible());
        ui::setReducedMotion(true);
        QVERIFY(!fade.running());
        QVERIFY(!fade.isVisible());
        fade.play();
        QVERIFY(!fade.running());
        QTest::qWait(180);
        const int settled = counter.paints;
        QTest::qWait(240);
        QCOMPARE(counter.paints, settled);
    }
    void controllerPolicyCancelsWithoutAnotherPlay() {
        apptest::Lib lib;
        hn::app::AppController controller(lib.opts());
        QWidget target; target.resize(200, 100); target.show();
        ui::FadeOverlay fade(&target);
        fade.play();
        QVERIFY(fade.running());
        auto settings = controller.settings(); settings.reduceMotion = true;
        controller.applySettings(settings, controller.prefs());
        QVERIFY(!fade.running());
        QVERIFY(!fade.isVisible());
    }
    void targetHideCancelsAndDoesNotResurface() {
        QWidget target; target.resize(200, 100); target.show();
        ui::FadeOverlay fade(&target);
        fade.play();
        QVERIFY(fade.running());
        target.hide();
        QVERIFY(!fade.running());
        target.show();
        QVERIFY(!fade.isVisible());
    }
    void interruptedFadesKeepControlsUsableAcrossPolicyAndTargetLifecycle() {
        auto *target = new QWidget;
        target->resize(320, 120);
        auto *layout = new QVBoxLayout(target);
        auto *edit = new QLineEdit(target);
        auto *button = new QPushButton("Apply", target);
        layout->addWidget(edit);
        layout->addWidget(button);
        int activations = 0;
        connect(button, &QPushButton::clicked, this, [&] { ++activations; });
        target->show();
        edit->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), static_cast<QWidget *>(edit));

        auto *fade = new ui::FadeOverlay(target);
        ui::setReducedMotion(false);
        for (int i = 0; i < 12; ++i) {
            fade->play(); // interrupt the in-flight animation and restart from a clean state
            QVERIFY(fade->running());
            QVERIFY(fade->isVisible());
        }
        QVERIFY(fade->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(QApplication::widgetAt(button->mapToGlobal(button->rect().center())),
                 static_cast<QWidget *>(button));
        QTest::keyClicks(edit, "typed-through-fade");
        QCOMPARE(edit->text(), QString("typed-through-fade"));
        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(activations, 1);
        QCOMPARE(target->focusWidget(), static_cast<QWidget *>(button));
        QVERIFY(target->isVisible());

        ui::setReducedMotion(true);
        QVERIFY(!fade->running());
        QVERIFY(!fade->isVisible());
        QCOMPARE(edit->text(), QString("typed-through-fade"));
        QCOMPARE(activations, 1);
        QCOMPARE(target->focusWidget(), static_cast<QWidget *>(button));

        ui::setReducedMotion(false);
        fade->play();
        QVERIFY(fade->running());
        target->hide();
        QVERIFY(!fade->running());
        target->show();
        QVERIFY(target->isVisible());
        QVERIFY(!fade->isVisible());
        QCOMPARE(edit->text(), QString("typed-through-fade"));
        QCOMPARE(activations, 1);

        fade->play();
        QVERIFY(fade->running());
        QPointer<QWidget> targetGuard(target);
        QPointer<ui::FadeOverlay> fadeGuard(fade);
        delete target; // the running child animation must not outlive its target
        QVERIFY(targetGuard.isNull());
        QVERIFY(fadeGuard.isNull());
    }
    void notifierPublishesCurrentTokensAndDisconnectsDestroyedListeners() {
        QSignalSpy changed(ui::themeNotifier(), &ui::ThemeNotifier::changed);
        int calls = 0;
        {
            QObject listener;
            connect(ui::themeNotifier(), &ui::ThemeNotifier::changed, &listener, [&] {
                ++calls;
                QCOMPARE(ui::theme().accent, QColor("#123456"));
            });
            auto theme = hn::theme::loadTheme("modernist", false); theme.accent = QColor("#123456");
            ui::setTheme(theme);
            QCOMPARE(changed.count(), 1);
            QCOMPARE(calls, 1);
        }
        ui::setTheme(hn::theme::loadTheme("modernist", true));
        QCOMPARE(changed.count(), 2);
        QCOMPARE(calls, 1);
    }
    void normalFadeFinishesAndStopsPainting() {
        QWidget target; target.resize(200, 100); target.show();
        ui::FadeOverlay fade(&target);
        PaintCounter counter; fade.installEventFilter(&counter);
        QElapsedTimer elapsed; elapsed.start();
        fade.play();
        QVERIFY(fade.running());
        QTRY_VERIFY_WITH_TIMEOUT(!fade.running(), 600);
        QVERIFY(!fade.isVisible());
        QTest::qWait(80);
        const int settled = counter.paints;
        QTest::qWait(240);
        QCOMPARE(counter.paints, settled);
        qInfo() << "Offscreen fade settled within" << elapsed.elapsed() - 320 << "ms; paints" << settled;
    }
};
int main(int argc, char **argv) {
    PolishProfile profile;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    AppMotionPolishTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "app_motion_polish_test.moc"
