#include "app_test_util.h"
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

using namespace apptest;

namespace {
QStringList visibleText(const QWidget *root) {
    QStringList texts;
    for (auto *label : root->findChildren<QLabel *>())
        if (label->isVisible()) texts << label->text();
    return texts;
}

QPushButton *visibleButton(QWidget *root, const QString &text) {
    for (auto *button : root->findChildren<QPushButton *>())
        if (button->isVisible() && button->text() == text) return button;
    return nullptr;
}
}

class SearchRecoveryTest : public QObject {
    Q_OBJECT
private slots:
    void successfulZeroResultsStillOffersClearFilters() {
        Lib lib;
        lib.write("Projects/plan.md", "# Plan\n\nRoadmap #planning\n");
        AppController controller(lib.opts());
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 1, 5000);

        organizer->setFilter("Projects", "planning");
        organizer->searchEdit()->setText("no-such-note");
        organizer->runSearchNow();
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 0, 3000);
        QTRY_VERIFY(visibleText(organizer).contains("No matches"));
        auto *clear = visibleButton(organizer, "Clear filters");
        QVERIFY(clear);

        clear->click();
        QCOMPARE(organizer->searchEdit()->text(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 1, 3000);
    }

    void failedAndUnavailableSearchesOfferRetryWithoutClearingState() {
        Lib lib;
        lib.write("Projects/plan.md", "# Plan\n\nRoadmap #planning\n");
        lib.write("Projects/other.md", "# Other\n\nRoadmap #misc\n");
        lib.write("Archive/plan.md", "# Archive\n\nRoadmap #planning\n");
        AppController controller(lib.opts());
        QSignalSpy pages(controller.index(), &hn::core::LibraryIndex::searchFinished);
        controller.showOrganizer();
        auto *organizer = controller.organizer();
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 3, 5000);

        organizer->setFilter("Projects", "planning");
        organizer->searchEdit()->setText("roadmap");
        const int priorSearches = organizer->searchCount();
        const int priorPages = pages.count();
        organizer->runSearchNow();
        QTRY_COMPARE_WITH_TIMEOUT(organizer->searchCount(), priorSearches + 1, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(pages.count() > priorPages, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 1, 3000);
        QCOMPARE(organizer->model()->index(0).data(NoteListModel::RelRole).toString(), QString("Projects/plan.md"));

        auto injectError = [&](const QString &error) {
            hn::core::SearchPage failed;
            failed.id = pages.last().at(0).value<hn::core::SearchPage>().id;
            failed.error = error;
            emit controller.index()->searchFinished(failed);
        };

        injectError("search failed");
        QTRY_VERIFY(visibleText(organizer).contains("Search failed"));
        QVERIFY(!visibleText(organizer).contains("No matches"));
        QVERIFY(visibleButton(organizer, "Retry"));
        QCOMPARE(organizer->searchEdit()->text(), QString("roadmap"));

        injectError("index unavailable");
        QTRY_VERIFY(visibleText(organizer).contains("Search unavailable"));
        QVERIFY(!visibleText(organizer).contains("No matches"));
        auto *retry = visibleButton(organizer, "Retry");
        QVERIFY(retry);
        const int beforeRetry = organizer->searchCount();
        retry->click();
        retry->click(); // the async result has not arrived; a second click must not fall through to New note

        QTRY_COMPARE_WITH_TIMEOUT(organizer->searchCount(), beforeRetry + 1, 1000);
        QVERIFY(controller.openNotes().isEmpty());
        QVERIFY(controller.stickies().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 1, 3000);
        QCOMPARE(organizer->model()->index(0).data(NoteListModel::RelRole).toString(), QString("Projects/plan.md"));
        QVERIFY(organizer->searchEdit()->text() == "roadmap");
        QVERIFY(!visibleText(organizer).contains("Search unavailable"));

        const int pagesBeforeNoMatch = pages.count();
        organizer->searchEdit()->setText("no-such-note");
        organizer->runSearchNow();
        QTRY_VERIFY_WITH_TIMEOUT(pages.count() > pagesBeforeNoMatch, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 0, 3000);
        injectError("search failed");
        QTRY_VERIFY(visibleText(organizer).contains("Search failed"));
        retry = visibleButton(organizer, "Retry");
        QVERIFY(retry);
        const int beforeEmptyRetry = organizer->searchCount();
        retry->click();
        QTRY_COMPARE_WITH_TIMEOUT(organizer->searchCount(), beforeEmptyRetry + 1, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(organizer->model()->rowCount(), 0, 3000);
        QTRY_VERIFY(visibleText(organizer).contains("No matches"));
        QVERIFY(visibleButton(organizer, "Clear filters"));
        QCOMPARE(organizer->searchEdit()->text(), QString("no-such-note"));
    }
};

QTEST_MAIN(SearchRecoveryTest)
#include "app_search_recovery_test.moc"
