#include <QtTest>
#include "note_state.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include "app_test_util.h"
#include "ui_polish_test_util.h"
#include "ui_common.h"
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QPointer>

using hn::app::NoteStateStore;

class NoteCustomColorTest final : public QObject {
    Q_OBJECT
private slots:
    void extendedPaletteKeyboardActivatesFocusedSavedColourAndPlus() {
        PolishProfile profile;
        auto *popover=new hn::app::ui::SwatchPopover(4,QColor(),{"#112233","#abcdef"});
        QPointer<hn::app::ui::SwatchPopover> guard(popover);
        QSignalSpy custom(popover,&hn::app::ui::SwatchPopover::customPicked);
        popover->popup(QPoint(30,30));
        QPushButton *saved=nullptr;
        for(auto *button:popover->findChildren<QPushButton *>())
            if(button->accessibleName().contains("#abcdef")) {saved=button;break;}
        QVERIFY(saved); saved->setFocus(); QTest::keyClick(saved,Qt::Key_Return);
        QCOMPARE(custom.size(),1); QCOMPARE(custom.first().first().value<QColor>(),QColor("#abcdef"));
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete); QVERIFY(!guard);

        auto *cancelled=new hn::app::ui::SwatchPopover(4,QColor(),{});
        QPointer<hn::app::ui::SwatchPopover> cancelGuard(cancelled);
        QSignalSpy cancelledPick(cancelled,&hn::app::ui::SwatchPopover::customPicked);
        cancelled->popup(QPoint(30,30));
        auto *plus=cancelled->findChild<QPushButton *>("hnAddNoteColor"); QVERIFY(plus); plus->setFocus();
        QTimer::singleShot(30,cancelled,[]{
            for(auto *widget:QApplication::topLevelWidgets())
                if(widget->objectName()=="hnCustomColorPicker") {QTest::keyClick(widget,Qt::Key_Escape);return;}
        });
        QTest::keyClick(plus,Qt::Key_Return);
        QCOMPARE(cancelledPick.size(),0); QVERIFY(cancelGuard); QVERIFY(cancelled->isVisible());
        cancelled->close(); QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }

    void plusAndSavedSwatchesStayInsidePaletteAtEveryCapacity() {
        PolishProfile profile;
        for(int px:{14,32}) for(int count:{0,1,7,14,21,24}) {
            auto t=hn::theme::loadTheme("modernist",false); t.baseSize=px; hn::app::ui::setTheme(t);
            QStringList colors; for(int i=0;i<count;++i) colors.append(QColor::fromHsv(i*13,220,230).name());
            hn::app::ui::SwatchPopover popover(0,QColor(),colors);
            auto *plus=popover.findChild<QPushButton *>("hnAddNoteColor"); QVERIFY(plus);
            QVERIFY2(popover.rect().contains(plus->geometry()),qPrintable(QString("plus clipped at font %1 with %2 saved colours").arg(px).arg(count)));
            for(auto *button:popover.findChildren<QPushButton *>())
                QVERIFY2(popover.rect().contains(button->geometry()),qPrintable(QString("swatch clipped at font %1 with %2 saved colours").arg(px).arg(count)));
        }
    }

    void hoveringSavedColourKeepsItsRgbVisible() {
        PolishProfile profile;
        hn::app::ui::setTheme(hn::theme::loadTheme("modernist",false));
        auto *popover=new hn::app::ui::SwatchPopover(0,QColor("#a879c4"),{"#a879c4"});
        popover->popup(QPoint(30,30));
        auto *saved=popover->findChild<QPushButton *>(QString(),Qt::FindDirectChildrenOnly);
        for(auto *button:popover->findChildren<QPushButton *>())
            if(button->accessibleName().contains("#a879c4")) {saved=button;break;}
        QVERIFY(saved);
        QTest::mouseMove(saved,saved->rect().center());
        QCoreApplication::processEvents();
        const QImage image=popover->grab().toImage();
        QCOMPARE(image.pixelColor(saved->geometry().center()),QColor("#a879c4"));
        popover->close(); QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }

    void pickerRejectsIncompleteHexAndCancelPreservesThePalette() {
        PolishProfile profile;
        hn::app::ui::setTheme(hn::theme::loadTheme("modernist", false));
        hn::app::ui::setReducedMotion(true);
        auto *popover = new hn::app::ui::SwatchPopover(2, QColor("#a879c4"), {"#a879c4"});
        QPointer<hn::app::ui::SwatchPopover> guard(popover);
        QSignalSpy custom(popover, &hn::app::ui::SwatchPopover::customPicked);
        popover->popup(QPoint(30,30));
        auto *plus = popover->findChild<QPushButton *>("hnAddNoteColor");
        QVERIFY(plus);
        bool inspected = false, invalidDisabled = false, validAfterSvChange = false;
        QTimer::singleShot(30, popover, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { for (auto *w : QApplication::topLevelWidgets()) if (w->objectName() == "hnCustomColorPicker") dialog = qobject_cast<QDialog *>(w); }
            if (!dialog) return;
            inspected = true;
            auto *hex = dialog->findChild<QLineEdit *>("hnColorHex");
            auto *add = dialog->findChild<QPushButton *>("hnConfirmNoteColor");
            auto *hue=dialog->findChild<QSlider *>();
            if (hex && add) {
                hex->setText("#a8"); invalidDisabled = !add->isEnabled();
                if(hue){hue->setValue((hue->value()+20)%360);validAfterSvChange=add->isEnabled()&&QColor(hex->text()).isValid();}
            }
            dialog->reject();
        });
        QTest::mouseClick(plus, Qt::LeftButton);
        QVERIFY(inspected); QVERIFY(invalidDisabled); QVERIFY(validAfterSvChange); QVERIFY(guard);
        QCOMPARE(custom.size(),0); QVERIFY(guard->isVisible());
        guard->close(); QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(!guard);
    }
    void pickerAddsExactlyOneColorAndFitsScreenAtLargeText() {
        PolishProfile profile;
        for (bool dark : {false,true}) for (int px : {14,32}) {
            auto theme = hn::theme::loadTheme("modernist",dark); theme.baseSize = px;
            hn::app::ui::setTheme(theme); hn::theme::applyTheme(theme); hn::app::ui::setReducedMotion(true);
            auto *popover = new hn::app::ui::SwatchPopover(2, QColor(), {});
            QPointer<hn::app::ui::SwatchPopover> guard(popover);
            QSignalSpy custom(popover,&hn::app::ui::SwatchPopover::customPicked);
            popover->popup(QPoint(30,30));
            auto *plus=popover->findChild<QPushButton *>("hnAddNoteColor"); QVERIFY(plus);
            bool inspected=false, fits=false, keyboardNamed=false;
            QTimer::singleShot(30,popover,[&] {
                QDialog *dialog=nullptr;
                for(auto *w:QApplication::topLevelWidgets()) if(w->objectName()=="hnCustomColorPicker") dialog=qobject_cast<QDialog *>(w);
                if(!dialog)return;
                inspected=true;
                fits=dialog->screen()->availableGeometry().contains(dialog->frameGeometry());
                auto *hex=dialog->findChild<QLineEdit *>("hnColorHex");
                auto *add=dialog->findChild<QPushButton *>("hnConfirmNoteColor");
                auto *hue=dialog->findChild<QSlider *>();
                auto *sv=dialog->findChild<QWidget *>("hnColorSv");
                auto *scroll=dialog->findChild<QScrollArea *>();
                auto *actions=dialog->findChild<QWidget *>("hnColorActions");
                if(scroll&&add) scroll->ensureWidgetVisible(add);
                if(actions) {
                    const QRect contentRect=actions->geometry();
                    const auto buttons=actions->findChildren<QPushButton *>();
                    for(auto *button:buttons) if(button->height()<button->fontMetrics().height()+6) fits=false;
                    if(scroll&&scroll->widget()) fits=fits&&scroll->widget()->rect().contains(contentRect);
                } else fits=false;
                keyboardNamed=hex&&add&&hue&&sv&&!hue->accessibleName().isEmpty()&&sv->height()==180;
                if(hex) fits=fits&&hex->height()>=hex->fontMetrics().height()+12;
                if(hex&&add){hex->setText("#2a7fdb");QTest::mouseClick(add,Qt::LeftButton);} else dialog->reject();
            });
            QTest::mouseClick(plus,Qt::LeftButton);
            QVERIFY(inspected); QVERIFY(fits); QVERIFY(keyboardNamed);
            QCOMPARE(custom.size(),1); QCOMPARE(custom.first().first().value<QColor>(),QColor("#2a7fdb"));
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete); QVERIFY(!guard);
        }
    }
    void paletteEvictionRenameAndViewChangesKeepNoteRgb() {
        QTemporaryDir tmp; const auto path=tmp.filePath("state.json");
        NoteStateStore store(path); store.setCustomColor("old.md",QColor("#123456"));
        for(int i=0;i<30;++i) store.setCustomColor(QString("n%1").arg(i),QColor::fromHsv(i*11,220,230));
        QVERIFY(!store.customColors().contains("#123456"));
        store.rename("old.md","renamed.md"); store.setView("renamed.md",15,9);
        NoteStateStore restarted(path);
        QCOMPARE(restarted.customColor("renamed.md"),QColor("#123456"));
        QCOMPARE(restarted.get("renamed.md").cursor,15);
        QCOMPARE(restarted.get("renamed.md").scroll,9);
    }
    void controllerColorsNeverChangeMarkdownBytes() {
        PolishProfile profile; apptest::Lib lib;
        const QByteArray original("# Sunday\n\nOriginal words.\n"); lib.write("Sunday.md",original);
        hn::app::AppController controller(lib.opts());
        controller.setNoteCustomColor("Sunday.md",QColor("#a879c4"));
        QCOMPARE(controller.noteColorValue("Sunday.md"),QColor("#a879c4"));
        controller.setNoteColor("Sunday.md",3);
        QVERIFY(!controller.noteState().customColor("Sunday.md").isValid());
        QCOMPARE(lib.read("Sunday.md"),original);
    }
    void customRgbAndPaletteSurviveRestartAndDeduplicate() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path=tmp.filePath("state/notes-state.json");
        NoteStateStore first(path);
        first.setCustomColor("notes/a.md",QColor("#2A7FDB"));
        first.setCustomColor("notes/b.md",QColor("#2a7fdb"));
        QCOMPARE(first.customColors().size(),1);
        QCOMPARE(first.customColor("notes/a.md"),QColor("#2A7FDB"));

        NoteStateStore restarted(path);
        QCOMPARE(restarted.customColor("notes/a.md"),QColor("#2a7fdb"));
        QCOMPARE(restarted.customColor("notes/b.md"),QColor("#2a7fdb"));
        QCOMPARE(restarted.customColors(),QStringList({"#2a7fdb"}));
        QVERIFY(restarted.color("notes/a.md")>=0 && restarted.color("notes/a.md")<6);
    }

    void paletteIsCappedAndStandardChoiceClearsNoteCustomRgb() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path=tmp.filePath("state.json");
        NoteStateStore state(path);
        for(int i=0;i<30;++i) state.setCustomColor(QString("n%1").arg(i),QColor::fromHsv(i*11,220,230));
        QCOMPARE(state.customColors().size(),24);
        state.setCustomColor("standard.md",QColor("#aabbcc"));
        state.setColor("standard.md",4);
        QVERIFY(!state.customColor("standard.md").isValid());
        QCOMPARE(state.color("standard.md"),4);
        NoteStateStore restarted(path);
        QCOMPARE(restarted.customColors().size(),24);
        QVERIFY(!restarted.customColor("standard.md").isValid());
    }

    void readsLegacyIndexWithoutChangingItsMeaning() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path=tmp.filePath("legacy.json");
        QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"({"version":1,"notes":{"old.md":{"color":5,"cursor":3,"scroll":9}}})"); f.close();
        NoteStateStore state(path);
        QCOMPARE(state.color("old.md"),5);
        QCOMPARE(state.customColor("old.md"),QColor());
    }
};

QTEST_MAIN(NoteCustomColorTest)
#include "app_note_custom_color_test.moc"
