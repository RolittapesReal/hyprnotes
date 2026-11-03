#include "app_test_util.h"
#include "read_facade.h"
#include "read_search.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QEventLoop>
#include <QPlainTextEdit>
#include <QSet>
#include <QTimer>
#include <QTest>

using namespace apptest;
using namespace hn::app;

namespace {
QString grantPath(const Lib &lib) { return lib.dir.filePath("state/search-grant.json"); }

QJsonObject waitForSearch(ReadSearch &search, const QJsonObject &arguments) {
    bool complete = false;
    QJsonObject response;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    search.search(arguments, [&](QJsonObject value) { response = std::move(value); complete = true; loop.quit(); });
    timer.start(6000);
    if (!complete) loop.exec();
    return response;
}

QStringList resultPaths(const QJsonObject &response) {
    QStringList paths;
    for (const QJsonValue &value : response.value(QStringLiteral("result")).toObject()
                                           .value(QStringLiteral("rows")).toArray())
        paths << value.toObject().value(QStringLiteral("path")).toString();
    return paths;
}
}

class AppReadSearchTest final : public QObject {
    Q_OBJECT
private slots:
    void mergesDraftAddedAndRemovedMatchesBeforeFolderAndTagFilters() {
        Lib lib;
        lib.write("drafts/old.md", "# Old\n\nneedle #topic\n");
        lib.write("drafts/new.md", "# New\n\nplaceholder\n");
        lib.write("drafts/kept.md", "# Kept\n\nneedle #topic\n");
        lib.write("drafts/sub/nested.md", "# Nested\n\nneedle #topic\n");
        AppController controller(lib.opts());
        auto *old = controller.openSticky("drafts/old.md");
        auto *added = controller.openSticky("drafts/new.md");
        QVERIFY(old);
        QVERIFY(added);
        old->editor()->setMode(hn::editor::Mode::Source);
        added->editor()->setMode(hn::editor::Mode::Source);
        old->editor()->sourceEdit()->setPlainText("# Old\n\nneedle removed #other\n");
        added->editor()->sourceEdit()->setPlainText("# New draft\n\nneedle added #topic\n");

        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);
        const QJsonObject response = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("needle")},
                                                            {QStringLiteral("limit"), 50},
                                                            {QStringLiteral("folder"), QStringLiteral("drafts")},
                                                            {QStringLiteral("tag"), QStringLiteral("topic")}});
        QVERIFY(response.value(QStringLiteral("ok")).toBool());
        QCOMPARE(resultPaths(response), QStringList({QStringLiteral("drafts/kept.md"),
                                                       QStringLiteral("drafts/new.md"),
                                                       QStringLiteral("drafts/sub/nested.md")}));
        const auto rows = response.value(QStringLiteral("result")).toObject().value(QStringLiteral("rows")).toArray();
        QVERIFY(rows.at(1).toObject().value(QStringLiteral("dirty")).toBool());
        QVERIFY(!rows.at(0).toObject().value(QStringLiteral("metadataTruncated")).toBool());
    }

    void immutablePagesAreStableAndCursorExpiresWhenDraftChanges() {
        Lib lib;
        for (int i = 0; i < 65; ++i)
            lib.write(QStringLiteral("note-%1.md").arg(i, 3, 10, QLatin1Char('0')),
                      QStringLiteral("# Note %1\n\ncommon phrase\n").arg(i).toUtf8());
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);

        const QJsonObject first = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                         {QStringLiteral("limit"), 10}});
        QVERIFY(first.value(QStringLiteral("ok")).toBool());
        QCOMPARE(resultPaths(first).size(), 10);
        const QString cursor = first.value(QStringLiteral("result")).toObject().value(QStringLiteral("nextCursor")).toString();
        QVERIFY(!cursor.isEmpty());
        const QJsonObject second = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                          {QStringLiteral("limit"), 10},
                                                          {QStringLiteral("cursor"), cursor}});
        QVERIFY(second.value(QStringLiteral("ok")).toBool());
        QCOMPARE(resultPaths(second).size(), 10);
        const QJsonObject repeatedSecond = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                                  {QStringLiteral("limit"), 10},
                                                                  {QStringLiteral("cursor"), cursor}});
        QCOMPARE(resultPaths(repeatedSecond), resultPaths(second));
        QSet<QString> combined;
        for (const QString &path : resultPaths(first)) combined.insert(path);
        for (const QString &path : resultPaths(second)) {
            QVERIFY(!combined.contains(path));
            combined.insert(path);
        }
        QString nextCursor = second.value(QStringLiteral("result")).toObject()
                                 .value(QStringLiteral("nextCursor")).toString();
        while (!nextCursor.isEmpty()) {
            const QJsonObject page = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                            {QStringLiteral("limit"), 10},
                                                            {QStringLiteral("cursor"), nextCursor}});
            QVERIFY(page.value(QStringLiteral("ok")).toBool());
            const QStringList paths = resultPaths(page);
            QVERIFY(!paths.isEmpty());
            for (const QString &path : paths) {
                QVERIFY(!combined.contains(path));
                combined.insert(path);
            }
            nextCursor = page.value(QStringLiteral("result")).toObject()
                             .value(QStringLiteral("nextCursor")).toString();
        }
        QCOMPARE(combined.size(), 65);

        auto *session = controller.openSticky("note-020.md");
        QVERIFY(session);
        session->editor()->setMode(hn::editor::Mode::Source);
        session->editor()->sourceEdit()->setPlainText("# Changed\n\nchanged buffer\n");
        const QJsonObject afterDraft = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                              {QStringLiteral("limit"), 10}});
        QVERIFY(afterDraft.value(QStringLiteral("ok")).toBool());
        const QString draftCursor = afterDraft.value(QStringLiteral("result")).toObject()
                                        .value(QStringLiteral("nextCursor")).toString();
        QVERIFY(!draftCursor.isEmpty());
        session->editor()->sourceEdit()->setPlainText("# Changed again\n\nchanged once more\n");
        const QJsonObject stale = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                         {QStringLiteral("limit"), 10},
                                                         {QStringLiteral("cursor"), draftCursor}});
        QVERIFY(!stale.value(QStringLiteral("ok")).toBool());
        QCOMPARE(stale.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("stale_cursor"));
    }

    void unavailableIndexCompletesWithExplicitError() {
        Lib lib;
        const QString blockedCache = lib.dir.filePath("cache-file");
        QFile blocker(blockedCache);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        QCOMPARE(blocker.write("file"), qint64(4));
        blocker.close();
        auto options = lib.opts();
        options.cacheDir = blockedCache;
        AppController controller(options);
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);

        const QJsonObject response = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("anything")},
                                                            {QStringLiteral("limit"), 50}});
        QVERIFY(!response.value(QStringLiteral("ok")).toBool());
        QCOMPARE(response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("index_unavailable"));
        QVERIFY(!response.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().isEmpty());
    }

    void oversizedIndexMetadataStopsBeforeBuildingAnUnboundedSnapshot() {
        Lib lib;
        QByteArray note("# ");
        note.append(QByteArray(1500000, 'x'));
        note.append("\n\nneedle in the body\n");
        lib.write("large-title.md", note);
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);

        const QJsonObject response = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("needle")},
                                                            {QStringLiteral("limit"), 50}});
        QVERIFY(!response.value(QStringLiteral("ok")).toBool());
        QCOMPARE(response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("query_too_broad"));
    }

    void indexedPathUpdateExpiresAnExistingCursor() {
        Lib lib;
        for (int i = 0; i < 12; ++i)
            lib.write(QStringLiteral("note-%1.md").arg(i, 2, 10, QLatin1Char('0')),
                      QStringLiteral("# Note %1\n\ncommon phrase\n").arg(i).toUtf8());
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);
        const QJsonObject first = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                         {QStringLiteral("limit"), 5}});
        QVERIFY(first.value(QStringLiteral("ok")).toBool());
        const QString cursor = first.value(QStringLiteral("result")).toObject()
                                   .value(QStringLiteral("nextCursor")).toString();
        QVERIFY(!cursor.isEmpty());

        auto *index = controller.index();
        QSignalSpy updated(index, &hn::core::LibraryIndex::pathUpdated);
        lib.write("note-00.md", "# Changed\n\nother content\n");
        index->updatePath("note-00.md");
        QVERIFY(updated.wait(5000));
        const QJsonObject stale = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("common")},
                                                         {QStringLiteral("limit"), 5},
                                                         {QStringLiteral("cursor"), cursor}});
        QVERIFY(!stale.value(QStringLiteral("ok")).toBool());
        QCOMPARE(stale.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("stale_cursor"));
    }

    void externalClosedFileEditInvalidatesCursorWithoutExplicitIndexUpdate() {
        Lib lib;
        for (int i=0;i<6;++i) lib.write(QString("closed-%1.md").arg(i), "# Closed\n\ncommon phrase\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);
        const auto first=waitForSearch(search, {{"text","common"},{"limit",2}});
        QVERIFY(first.value("ok").toBool());
        const auto cursor=first.value("result").toObject().value("nextCursor").toString();
        QVERIFY(!cursor.isEmpty());
        QSignalSpy synced(controller.index(), &hn::core::LibraryIndex::synced);
        const auto originalTime=QFileInfo(lib.notes+"/closed-3.md").lastModified();
        lib.write("closed-3.md", "# Closed\n\nneedle phrase\n");
        QFile edited(lib.notes+"/closed-3.md"); QVERIFY(edited.open(QIODevice::ReadWrite));
        QVERIFY(edited.setFileTime(originalTime,QFileDevice::FileModificationTime)); edited.close();
        QTRY_VERIFY_WITH_TIMEOUT(synced.count()>0,5000);
        const auto next=waitForSearch(search, {{"text","common"},{"limit",2},{"cursor",cursor}});
        QCOMPARE(next.value("error").toObject().value("code").toString(),QString("stale_cursor"));
        const auto fresh=waitForSearch(search, {{"text","needle"},{"limit",10}});
        QVERIFY(fresh.value("ok").toBool());
        QCOMPARE(resultPaths(fresh), QStringList{"closed-3.md"});
    }

    void incompleteLibraryWatchingIsAnExplicitSearchFailure() {
        Lib lib; lib.write("note.md", "# Note\n\ncommon phrase\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);
        QVERIFY(waitForSearch(search, {{"text","common"},{"limit",2}}).value("ok").toBool());
        controller.repo().watchLibrary(false);
        const auto result=waitForSearch(search, {{"text","common"},{"limit",2}});
        QCOMPARE(result.value("error").toObject().value("code").toString(),QString("index_unavailable"));
        QCOMPARE(facade.getStatus().indexState,QString("unavailable"));
    }

    void searchNeverReturnsASymlinkEscapingTheGrantedLibrary() {
        Lib lib;
        lib.write("inside.md", "# Inside\n\nunique marker\n");
        const QString outside = lib.dir.filePath("outside.md");
        QFile external(outside);
        const QByteArray externalNote("# Outside\n\nunique marker\n");
        QVERIFY(external.open(QIODevice::WriteOnly));
        QCOMPARE(external.write(externalNote), qint64(externalNote.size()));
        external.close();
        QVERIFY(QFile::link(outside, lib.notes + "/escape.md"));
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);

        const QJsonObject response = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("unique marker")},
                                                            {QStringLiteral("limit"), 50}});
        QVERIFY(response.value(QStringLiteral("ok")).toBool());
        QCOMPARE(resultPaths(response), QStringList{QStringLiteral("inside.md")});
    }

    void rejectsOutOfContractLimitsAndFilters() {
        Lib lib;
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        ReadSearch search(controller, facade);
        const auto limit = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("x")},
                                                 {QStringLiteral("limit"), 51}});
        QCOMPARE(limit.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_argument"));
        const auto folder = waitForSearch(search, {{QStringLiteral("text"), QStringLiteral("x")},
                                                  {QStringLiteral("limit"), 50},
                                                  {QStringLiteral("folder"), QStringLiteral("../outside")}});
        QCOMPARE(folder.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_argument"));
    }
};

QTEST_MAIN(AppReadSearchTest)
#include "app_read_search_test.moc"
