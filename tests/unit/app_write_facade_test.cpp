#include "app_test_util.h"
#include "write_facade.h"
#include <QUuid>
#include <future>

using namespace apptest;
using namespace hn::app;

class AppWriteFacadeTest final : public QObject {
    Q_OBJECT
private:
    static QString enable(AppController &controller) {
        if (controller.setReadAccessEnabled(true) != ReadError::None) return {};
        if (controller.setWriteAccessEnabled(true) != ReadError::None) return {};
        return controller.writeAccessStatus().epoch;
    }
    static OperationResult settle(WriteFacade &facade, const QString &id, const QString &epoch) {
        OperationResult result;
        if (!QTest::qWaitFor([&] { result = facade.getOperationStatus(id, epoch); return result.terminal; }, 5000))
            result.terminal = false;
        return result;
    }
private slots:
    void invalidInputsAndEmptyContentAreTerminalRefusals() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto &facade = controller.writeFacade();
        const auto missingFolder = facade.createNote("new", "arbitrary/subdir", "x",
                "00000000-0000-4000-8000-000000000010", epoch);
        QCOMPARE(missingFolder.state, OperationState::Refused);
        QCOMPARE(missingFolder.code, QStringLiteral("folder_unavailable"));
        QVERIFY(!QFileInfo::exists(lib.notes + "/arbitrary"));

        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        const auto empty = facade.appendNote("a.md", {}, read.snapshot.writeRevision,
                "00000000-0000-4000-8000-000000000011", epoch);
        QCOMPARE(empty.state, OperationState::Saved);
        QCOMPARE(lib.read("a.md"), QByteArray("old"));
        const auto malformed = facade.appendNote("a.md", QByteArray::fromHex("ff"), read.snapshot.writeRevision,
                "00000000-0000-4000-8000-000000000012", epoch);
        QCOMPARE(malformed.state, OperationState::Refused);
        const QByteArray bom("\xEF\xBB\xBF", 3);
        const QString bomId = "00000000-0000-4000-8000-000000000014";
        const auto validBom = facade.appendNote("a.md", bom, read.snapshot.writeRevision, bomId, epoch);
        QVERIFY(validBom.state == OperationState::Accepted || validBom.state == OperationState::Saved);
        QCOMPARE(settle(facade, bomId, epoch).state, OperationState::Saved);
        QCOMPARE(lib.read("a.md"), QByteArray("old") + bom);
        const QString oversizedId = "00000000-0000-4000-8000-000000000013";
        const auto oversized = facade.appendNote("a.md", QByteArray(12000, '\x01'), read.snapshot.writeRevision,
                oversizedId, epoch);
        QCOMPARE(oversized.code, QStringLiteral("request_too_large"));
        QCOMPARE(facade.getOperationStatus(oversizedId, epoch).code, QStringLiteral("operation_not_found"));
    }

    void createUsesUniqueNameAndRefusesMissingFolder() {
        Lib lib;
        lib.write("existing.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto &facade = controller.writeFacade();
        const auto accepted = facade.createNote("existing", {}, "new", "00000000-0000-4000-8000-000000000001", epoch);
        QCOMPARE(accepted.state, OperationState::Accepted);
        const auto done = settle(facade, "00000000-0000-4000-8000-000000000001", epoch);
        QCOMPARE(done.state, OperationState::Saved);
        QVERIFY(!done.path.isEmpty());
        QCOMPARE(lib.read(done.path), QByteArray("new"));
        const auto missing = facade.createNote("nope", "missing", "x", "00000000-0000-4000-8000-000000000002", epoch);
        QVERIFY(missing.state == OperationState::Refused || missing.state == OperationState::Accepted);
        if (missing.state == OperationState::Accepted)
            QCOMPARE(settle(facade, "00000000-0000-4000-8000-000000000002", epoch).state, OperationState::Refused);
    }

    void emptyCreateAndFacadeConcurrencyAreBounded() {
        Lib lib;
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto &facade = controller.writeFacade();
        const auto empty = facade.createNote("empty", {}, {}, "00000000-0000-4000-8000-000000000030", epoch);
        QCOMPARE(empty.state, OperationState::Accepted);
        QStringList ids{empty.operationId};
        for (int i = 1; i < 4; ++i) {
            const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            const auto accepted = facade.createNote(QStringLiteral("note-%1").arg(i), {}, "x", id, epoch);
            QCOMPARE(accepted.state, OperationState::Accepted);
            ids << id;
        }
        const auto busy = facade.createNote("fifth", {}, "x", "00000000-0000-4000-8000-000000000031", epoch);
        QCOMPARE(busy.state, OperationState::Refused);
        QCOMPARE(busy.code, QStringLiteral("busy"));
        for (const QString &id : ids) QCOMPARE(settle(facade, id, epoch).state, OperationState::Saved);
        QVERIFY(QFileInfo::exists(lib.notes + "/empty.md"));
        QCOMPARE(lib.read("empty.md"), QByteArray());
    }

    void appendUsesExactBytesAndIdempotentReceipt() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        auto &facade = controller.writeFacade();
        const QString id = "00000000-0000-4000-8000-000000000003";
        const auto first = facade.appendNote("a.md", "tail", read.snapshot.writeRevision, id, epoch);
        QVERIFY(first.state == OperationState::Accepted || first.state == OperationState::Applied);
        const auto again = facade.appendNote("a.md", "tail", read.snapshot.writeRevision, id, epoch);
        QVERIFY(again.state == OperationState::Accepted || again.state == OperationState::Applied);
        QCOMPARE(settle(facade, id, epoch).state, OperationState::Saved);
        QCOMPARE(lib.read("a.md"), QByteArray("oldtail"));
        QCOMPARE(facade.appendNote("a.md", "other", read.snapshot.writeRevision, id, epoch).state, OperationState::Refused);
    }

    void updateRefusesStaleRevisionAndOpenEditIsOneUndo() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        const auto first = controller.readNoteForAssistant("a.md"); QVERIFY(first.ok);
        lib.write("a.md", "external");
        const auto stale = controller.writeFacade().updateNote("a.md", "bad", first.snapshot.writeRevision,
                "00000000-0000-4000-8000-000000000004", epoch);
        QCOMPARE(stale.state, OperationState::Refused);
        QCOMPARE(lib.read("a.md"), QByteArray("external"));
        lib.write("a.md", "old");
        QCOMPARE(controller.writeFacade().updateNote("a.md", "bad", first.snapshot.writeRevision,
                 "00000000-0000-4000-8000-000000000004", epoch).state, OperationState::Refused);

        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        const QByteArray before = session->editor()->toMarkdownBytes();
        const auto current = controller.readNoteForAssistant("a.md"); QVERIFY(current.ok);
        const auto changed = controller.writeFacade().updateNote("a.md", "replacement", current.snapshot.writeRevision,
                "00000000-0000-4000-8000-000000000005", epoch);
        QCOMPARE(changed.state, OperationState::Applied);
        QCOMPARE(session->editor()->toMarkdownBytes(), QByteArray("replacement"));
        const auto saved = settle(controller.writeFacade(), changed.operationId, epoch);
        QCOMPARE(saved.state, OperationState::Saved);
        QCOMPARE(saved.persistence, QStringLiteral("saved"));
        session->editor()->undo();
        QCOMPARE(session->editor()->toMarkdownBytes(), before);
    }

    void openSaveReportsPreSaveTransformation() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        session->setPreSaveHook([](const QByteArray &bytes) { return QByteArray("hook:") + bytes; });
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        auto &facade = controller.writeFacade();
        const QString id = "00000000-0000-4000-8000-000000000032";
        const auto applied = facade.updateNote("a.md", "new", read.snapshot.writeRevision, id, epoch);
        QCOMPARE(applied.state, OperationState::Applied);
        const auto saved = settle(facade, id, epoch);
        QCOMPARE(saved.state, OperationState::Applied);
        QCOMPARE(saved.persistence, QStringLiteral("transformed"));
        QCOMPARE(lib.read("a.md"), QByteArray("hook:new"));
    }

    void preSaveHookReloadDoesNotSubmitDiscardedAssistantBytes() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        bool reloaded = false;
        session->setPreSaveHook([session, &reloaded](const QByteArray &bytes) {
            if (!reloaded) { reloaded = true; session->reload(); }
            return bytes;
        });
        const QString id = "00000000-0000-4000-8000-000000000036";
        const auto applied = controller.writeFacade().updateNote("a.md", "assistant", read.snapshot.writeRevision, id, epoch);
        QCOMPARE(applied.state, OperationState::Applied);
        QCOMPARE(settle(controller.writeFacade(), id, epoch).persistence, QStringLiteral("superseded"));
        hn::core::Worker::shared().waitIdle();
        QCOMPARE(session->editor()->toMarkdownBytes(), QByteArray("old"));
        QCOMPARE(lib.read("a.md"), QByteArray("old"));
    }

    void visualFallbackIsIncludedInOperationReceipt() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        QCOMPARE(session->editor()->mode(), hn::editor::Mode::Visual);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        const QByteArray fallbackBytes("---\ntitle: preserved\n---\nbody");
        const QString id = "00000000-0000-4000-8000-000000000037";
        const auto applied = controller.writeFacade().updateNote("a.md", fallbackBytes,
                read.snapshot.writeRevision, id, epoch);
        QCOMPARE(applied.state, OperationState::Applied);
        QCOMPARE(session->editor()->mode(), hn::editor::Mode::Source);
        const QString reason = session->editor()->modeReason();
        QVERIFY(!reason.isEmpty());
        QCOMPARE(applied.detail, reason);
        const auto saved = settle(controller.writeFacade(), id, epoch);
        QCOMPARE(saved.state, OperationState::Saved);
        QCOMPARE(saved.detail, reason);
    }

    void manualSaveCoalescingDoesNotClaimAssistantRevisionWasSaved() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);

        struct SaveGate {
            std::promise<void> entered;
            std::promise<void> release;
            std::shared_future<void> waiting = release.get_future().share();
            bool released = false;
            ~SaveGate() { open(); hn::core::Worker::shared().clearBeforeDequeueHookForTest(); }
            void open() { if (!released) { released = true; release.set_value(); } }
        } gate;
        hn::core::Worker::shared().setBeforeDequeueHookForTest(hn::core::Worker::Save, {}, [&gate] {
            gate.entered.set_value();
            gate.waiting.wait();
        });

        bool firstEdit = true;
        connect(session, &NoteSession::contentEdited, session, [&] {
            if (firstEdit) { firstEdit = false; session->flush(); } // hold R, then A is queued behind it
        });
        const QString id = "00000000-0000-4000-8000-000000000033";
        const auto applied = controller.writeFacade().updateNote("a.md", "assistant", read.snapshot.writeRevision, id, epoch);
        QCOMPARE(applied.state, OperationState::Applied);
        if (gate.entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready)
            QFAIL("worker did not reach the deterministic save gate");

        QVERIFY(session->editor()->replaceMarkdownBytesUndoably("manual", nullptr));
        session->flush(); // B replaces assistant A in the repository's pending slot
        gate.open();
        const auto terminal = settle(controller.writeFacade(), id, epoch);
        QCOMPARE(terminal.state, OperationState::Applied);
        QCOMPARE(terminal.persistence, QStringLiteral("superseded"));
        QCOMPARE(lib.read("a.md"), QByteArray("manual"));
    }

    void openSaveConflictIsTerminalAndKeepsDraft() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        struct Gate {
            std::promise<void> entered;
            std::promise<void> release;
            std::shared_future<void> waiting = release.get_future().share();
            bool released = false;
            ~Gate() { open(); hn::core::Worker::shared().clearBeforeDequeueHookForTest(); }
            void open() { if (!released) { released = true; release.set_value(); } }
        } gate;
        hn::core::Worker::shared().setBeforeDequeueHookForTest(hn::core::Worker::Save, {}, [&gate] {
            gate.entered.set_value(); gate.waiting.wait();
        });
        const QString id = "00000000-0000-4000-8000-000000000034";
        QCOMPARE(controller.writeFacade().updateNote("a.md", "assistant", read.snapshot.writeRevision, id, epoch).state,
                 OperationState::Applied);
        if (gate.entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready)
            QFAIL("worker did not reach the deterministic save gate");
        lib.write("a.md", "external");
        gate.open();
        const auto result = settle(controller.writeFacade(), id, epoch);
        QCOMPARE(result.state, OperationState::Conflict);
        QCOMPARE(result.persistence, QStringLiteral("conflict"));
        QCOMPARE(session->editor()->toMarkdownBytes(), QByteArray("assistant"));
        QCOMPARE(lib.read("a.md"), QByteArray("external"));
    }

    void reloadTerminatesPendingOpenOperationAsUnknown() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *session = controller.openSticky("a.md"); QVERIFY(session);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        struct Gate {
            std::promise<void> entered;
            std::promise<void> release;
            std::shared_future<void> waiting = release.get_future().share();
            bool released = false;
            ~Gate() { open(); hn::core::Worker::shared().clearBeforeDequeueHookForTest(); }
            void open() { if (!released) { released = true; release.set_value(); } }
        } gate;
        hn::core::Worker::shared().setBeforeDequeueHookForTest(hn::core::Worker::Save, {}, [&gate] {
            gate.entered.set_value(); gate.waiting.wait();
        });
        const QString id = "00000000-0000-4000-8000-000000000035";
        QCOMPARE(controller.writeFacade().updateNote("a.md", "assistant", read.snapshot.writeRevision, id, epoch).state,
                 OperationState::Applied);
        if (gate.entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready)
            QFAIL("worker did not reach the deterministic save gate");
        session->reload();
        auto result = controller.writeFacade().getOperationStatus(id, epoch);
        QCOMPARE(result.state, OperationState::Applied);
        QCOMPARE(result.persistence, QStringLiteral("superseded"));
        gate.open();
        result = controller.writeFacade().getOperationStatus(id, epoch);
        QCOMPARE(result.persistence, QStringLiteral("superseded"));
        // The receipt is unknown after reload, but the repository worker still owns
        // the accepted save and may commit it after this reload completes.
        QVERIFY(QTest::qWaitFor([&] { return lib.read("a.md") == QByteArray("assistant"); }, 5000));
        QCOMPARE(lib.read("a.md"), QByteArray("assistant"));
    }

    void switchingRootsReleasesOutstandingFacadeAccounting() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        struct Gate {
            std::promise<void> entered;
            std::promise<void> release;
            std::shared_future<void> waiting = release.get_future().share();
            bool released = false;
            ~Gate() { open(); hn::core::Worker::shared().clearBeforeDequeueHookForTest(); }
            void open() { if (!released) { released = true; release.set_value(); } }
        } gate;
        hn::core::Worker::shared().setBeforeDequeueHookForTest(hn::core::Worker::Save, {}, [&gate] {
            gate.entered.set_value(); gate.waiting.wait();
        });
        auto &facade = controller.writeFacade();
        const QString oldId = "00000000-0000-4000-8000-000000000038";
        QCOMPARE(facade.appendNote("a.md", "tail", read.snapshot.writeRevision, oldId, epoch).state,
                 OperationState::Accepted);
        if (gate.entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready)
            QFAIL("worker did not reach the deterministic write gate");
        connect(&controller, &AppController::readAccessChanged, &controller, [&gate] { gate.open(); });
        const QString newRoot = lib.dir.filePath("new-notes");
        QVERIFY(QDir().mkpath(newRoot));
        auto changed = controller.settings();
        changed.notesFolder = newRoot;
        controller.applySettings(changed, controller.prefs());
        QCOMPARE(controller.notesRoot(), newRoot);
        const QString newEpoch = enable(controller); QVERIFY(!newEpoch.isEmpty());
        const auto fresh = facade.createNote("fresh", {}, "new",
                "00000000-0000-4000-8000-000000000039", newEpoch);
        QCOMPARE(fresh.state, OperationState::Accepted);
        gate.open();
        QCOMPARE(settle(facade, fresh.operationId, newEpoch).state, OperationState::Saved);
        QVERIFY(QFileInfo::exists(newRoot + "/fresh.md"));
    }

    void acceptedReceiptSurvivesRepeatedQueryAndGrantRevocation() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        auto &facade = controller.writeFacade();
        const QString id = "00000000-0000-4000-8000-000000000020";
        const auto accepted = facade.appendNote("a.md", "tail", read.snapshot.writeRevision, id, epoch);
        QVERIFY(accepted.state == OperationState::Accepted || accepted.state == OperationState::Saved);
        const auto done = settle(facade, id, epoch);
        QCOMPARE(done.state, OperationState::Saved);
        QCOMPARE(facade.getOperationStatus(id, epoch).state, OperationState::Saved);
        controller.setWriteAccessEnabled(false);
        QCOMPARE(facade.getOperationStatus(id, epoch).state, OperationState::EpochExpired);
    }

    void receiptLimitAndClockRetireTheWholeEpoch() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto &facade = controller.writeFacade();
        QString first;
        for (int i = 0; i < 256; ++i) {
            const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (i == 0) first = id;
            const auto result = facade.appendNote("missing.md", {}, QByteArray(64, 'a'), id, epoch);
            QCOMPARE(result.state, OperationState::Refused);
        }
        const auto overflow = facade.appendNote("missing.md", {}, QByteArray(64, 'a'),
                "00000000-0000-4000-8000-000000000099", epoch);
        QCOMPARE(overflow.code, QStringLiteral("retry_window"));
        QCOMPARE(facade.getOperationStatus(first, epoch).state, OperationState::EpochExpired);

        const QString newEpoch = controller.writeAccessStatus().epoch;
        qint64 ticks = 0;
        facade.setMonotonicClockForTesting([&ticks] { return ticks; });
        const auto result = facade.appendNote("missing.md", {}, QByteArray(64, 'a'),
                "00000000-0000-4000-8000-000000000098", newEpoch);
        QCOMPARE(result.state, OperationState::Refused);
        ticks = 30 * 60 * 1000;
        QCOMPARE(facade.appendNote("missing.md", {}, QByteArray(64, 'a'), result.operationId, newEpoch).state,
                 OperationState::EpochExpired);
        QCOMPARE(facade.getOperationStatus(result.operationId, newEpoch).state, OperationState::EpochExpired);
    }

    void receiptMetadataBudgetRetiresBeforeOneMib() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto &facade = controller.writeFacade();
        const QString longMissingPath = QString(3900, QLatin1Char('x')) + QStringLiteral(".md");
        QString previous;
        OperationResult overflow;
        for (int i = 0; i < 230; ++i) {
            const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (i == 0) previous = id;
            overflow = facade.appendNote(longMissingPath, {}, QByteArray(64, 'a'), id, epoch);
            if (overflow.code == QStringLiteral("retry_window")) break;
        }
        QCOMPARE(overflow.code, QStringLiteral("retry_window"));
        QCOMPARE(facade.getOperationStatus(previous, epoch).state, OperationState::EpochExpired);
    }

    void expirationWaitsForAcceptedWorkBeforeRotatingEpoch() {
        Lib lib;
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        qint64 ticks = 0;
        auto &facade = controller.writeFacade();
        facade.setMonotonicClockForTesting([&ticks] { return ticks; });
        QStringList ids;
        for (int i = 0; i < 4; ++i) {
            const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            ids << id;
            QCOMPARE(facade.createNote(QStringLiteral("pending-%1").arg(i), {}, "x", id, epoch).state,
                     OperationState::Accepted);
        }
        ticks = 30 * 60 * 1000;
        QCOMPARE(facade.getOperationStatus(ids.first(), epoch).state, OperationState::Accepted);
        const auto blocked = facade.createNote("during-rotation", {}, "x",
                "00000000-0000-4000-8000-000000000097", epoch);
        QCOMPARE(blocked.code, QStringLiteral("retry_window"));
        QVERIFY(QTest::qWaitFor([&] { return controller.writeAccessStatus().epoch != epoch; }, 5000));
        for (int i = 0; i < ids.size(); ++i)
            QCOMPARE(lib.read(QStringLiteral("pending-%1.md").arg(i)), QByteArray("x"));
        QCOMPARE(facade.getOperationStatus(ids.first(), epoch).state, OperationState::EpochExpired);
    }

    void closedWriteNotifiesAnAlreadyCreatedIndex() {
        Lib lib;
        lib.write("a.md", "old");
        AppController controller(lib.opts());
        const QString epoch = enable(controller); QVERIFY(!epoch.isEmpty());
        auto *index = controller.index(); QVERIFY(index);
        QSignalSpy changed(&controller, &AppController::notesChanged);
        const auto read = controller.readNoteForAssistant("a.md"); QVERIFY(read.ok);
        auto &facade = controller.writeFacade();
        const QString id = "00000000-0000-4000-8000-000000000021";
        facade.appendNote("a.md", "tail", read.snapshot.writeRevision, id, epoch);
        QCOMPARE(settle(facade, id, epoch).state, OperationState::Saved);
        QVERIFY(changed.count() > 0);
    }
};

QTEST_MAIN(AppWriteFacadeTest)
#include "app_write_facade_test.moc"
