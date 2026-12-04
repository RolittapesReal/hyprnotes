#include <hn/editor/smart_formatter.h>
#include <QtTest>

using namespace hn::theme;

class SmartFormatterTest : public QObject {
    Q_OBJECT
private slots:
    void recognizesOnlyClearBoundedStructures() {
        auto section = hn::editor::recognizePlainLines({"Planning:", "Call bank", "Buy milk"});
        QVERIFY(section.has_value());
        QCOMPARE(section->context, SmartContext::Section);
        QCOMPARE(section->startLine, 0);
        QCOMPARE(section->lineCount, 1);

        auto tasks = hn::editor::recognizePlainLines({"Tasks:", "Call", "Email"});
        QVERIFY(tasks.has_value());
        QCOMPARE(tasks->context, SmartContext::Tasks);
        QCOMPARE(tasks->startLine, 1);
        QCOMPARE(tasks->lineCount, 2);

        QVERIFY(!hn::editor::recognizePlainLines({"This is an unfinished sentence"}).has_value());
        QVERIFY(!hn::editor::recognizePlainLines({"Planning:", "Call bank"}).has_value());
        QVERIFY(!hn::editor::recognizePlainLines({"Planning:", "- already formatted", "Buy milk"}).has_value());
        QVERIFY(!hn::editor::recognizePlainLines({"one", "two", "three", "four", "five", "six", "seven", "eight", "nine"}).has_value());
        QVERIFY(!hn::editor::recognizePlainLines({QString(4097, QLatin1Char('x'))}).has_value());

        auto emphasis = hn::editor::recognizePlainLines({"Important:", "Make copies", "Keep receipt"});
        QVERIFY(emphasis);
        QCOMPARE(emphasis->context, SmartContext::Emphasis);
        QCOMPARE(emphasis->startLine, 0);
        QCOMPARE(emphasis->lineCount, 1);
        QCOMPARE(emphasis->inlinePrefixLength, 10);
    }

    void disabledAndBasicDoNotUseLearnedScores() {
        const auto cue = hn::editor::recognizePlainLines({"Planning:", "Call bank", "Buy milk"});
        QVERIFY(cue);
        SmartFormatting settings;
        settings.scores.fill(32);
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::None);
        settings.mode = SmartMode::Basic;
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::H2);
    }

    void fixedRulesBeatPreferencesAndRejectConflicts() {
        SmartFormatting settings;
        settings.mode = SmartMode::Personalized;
        settings.rules.push_back({static_cast<int>(SmartContext::Section), SmartStyle::H2, false, true});
        settings.rules.push_back({static_cast<int>(SmartContext::Section), SmartStyle::H3, false, true});
        QVERIFY(!validateSmartFormatting(settings));

        settings.rules.removeLast();
        QVERIFY(validateSmartFormatting(settings));
        const auto cue = hn::editor::recognizePlainLines({"Planning:", "Call bank", "Buy milk"});
        QVERIFY(cue);
        settings.rules.push_back({static_cast<int>(SmartContext::Section), SmartStyle::H2, true, true});
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::None);
    }

    void personalizationRanksCompatibleStylesAndRulesBlockTraining() {
        SmartFormatting settings;
        settings.mode = SmartMode::Personalized;
        const auto cue = hn::editor::recognizePlainLines({"Planning:", "Call bank", "Buy milk"});
        QVERIFY(cue);
        const int h3 = static_cast<int>(SmartContext::Section) * 13 + static_cast<int>(SmartStyle::H3);
        settings.scores[static_cast<size_t>(h3)] = 9;
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::H3);

        settings.rules.push_back({static_cast<int>(SmartContext::Section), SmartStyle::H3, true, true});
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::H2);
        const int before = settings.scores[static_cast<size_t>(h3)];
        hn::editor::observeFeedback(settings, SmartContext::Section, SmartStyle::H3, SmartFeedback::Keep);
        QCOMPARE(settings.scores[static_cast<size_t>(h3)], before);
    }

    void exploreNoveltyIsPhasedAndStillHonorsProhibitions() {
        SmartFormatting settings;
        settings.mode = SmartMode::Explore;
        const auto cue = hn::editor::recognizePlainLines({"Tasks:", "Call", "Email"});
        QVERIFY(cue);
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 0), SmartStyle::Bullet);
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 1), SmartStyle::Check);
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 3), SmartStyle::Check);
        settings.rules.push_back({-1, SmartStyle::Bullet, true, true});
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 0), SmartStyle::Check);
    }

    void negativePreferencesSuppressAndSeenStylesAreNotExploredAgain() {
        SmartFormatting settings;
        settings.mode = SmartMode::Personalized;
        auto section = hn::editor::recognizePlainLines({"Planning:", "Call bank", "Buy milk"});
        QVERIFY(section);
        for (int style = static_cast<int>(SmartStyle::H1); style <= static_cast<int>(SmartStyle::H6); ++style)
            settings.scores[static_cast<size_t>(static_cast<int>(SmartContext::Section) * 13 + style)] = -1;
        QCOMPARE(hn::editor::chooseStyle(settings, *section), SmartStyle::None);
        auto quote = hn::editor::recognizePlainLines({"Quote:", "Words", "More words"});
        QVERIFY(quote);
        settings.scores.fill(0);
        settings.scores[static_cast<size_t>(static_cast<int>(SmartContext::Quote) * 13 + static_cast<int>(SmartStyle::Quote))] = -1;
        QCOMPARE(hn::editor::chooseStyle(settings, *quote), SmartStyle::None);

        // A positive preference is familiar; Explore must not toggle it as novelty.
        settings.mode = SmartMode::Explore;
        settings.scores.fill(0);
        settings.scores[static_cast<size_t>(static_cast<int>(SmartContext::Section) * 13 + static_cast<int>(SmartStyle::H2))] = 10;
        settings.scores[static_cast<size_t>(static_cast<int>(SmartContext::Section) * 13 + static_cast<int>(SmartStyle::H3))] = 3;
        QCOMPARE(hn::editor::chooseStyle(settings, *section, 0), SmartStyle::H4);

        settings.mode = SmartMode::Explore;
        settings.scores.fill(0);
        auto tasks = hn::editor::recognizePlainLines({"Tasks:", "Call", "Email"});
        QVERIFY(tasks);
        const int check = static_cast<int>(SmartContext::Tasks) * 13 + static_cast<int>(SmartStyle::Check);
        const int bullet = static_cast<int>(SmartContext::Tasks) * 13 + static_cast<int>(SmartStyle::Bullet);
        hn::editor::observeFeedback(settings, SmartContext::Tasks, SmartStyle::Bullet, SmartFeedback::Keep);
        // Seen history survives decay even after its preference score returns to neutral.
        settings.scores[static_cast<size_t>(check)] = 1;
        for (int i = 0; i < 63; ++i)
            hn::editor::observeFeedback(settings, SmartContext::Tasks, SmartStyle::Check, SmartFeedback::Undo);
        settings.scores[static_cast<size_t>(check)] = 0;
        settings.scores[static_cast<size_t>(bullet)] = 0;
        QCOMPARE(hn::editor::chooseStyle(settings, *tasks, 0), SmartStyle::Check);
    }

    void explicitEmphasisCueHasBasicAndExploreStyles() {
        auto cue = hn::editor::recognizePlainLines({"Remember:", "Back up files", "Check the archive"});
        QVERIFY(cue);
        SmartFormatting settings;
        settings.mode = SmartMode::Basic;
        QCOMPARE(hn::editor::chooseStyle(settings, *cue), SmartStyle::Bold);
        settings.mode = SmartMode::Explore;
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 0), SmartStyle::Italic);
        QCOMPARE(hn::editor::chooseStyle(settings, *cue, 1), SmartStyle::Bold);
    }

    void fixedRuleAndScoreBoundsAreValidated() {
        SmartFormatting settings;
        for (int i = 0; i < 17; ++i)
            settings.rules.push_back({static_cast<int>(SmartContext::Section), SmartStyle::H2, true, true});
        QVERIFY(!validateSmartFormatting(settings));
        settings.rules.clear();
        settings.scores[0] = 33;
        QVERIFY(!validateSmartFormatting(settings));
        settings.scores[0] = 0;
        settings.rules.push_back({-1, SmartStyle::H2, false, false});
        QVERIFY(!validateSmartFormatting(settings));
    }

    void feedbackIsBoundedAndBasicDoesNotLearn() {
        SmartFormatting settings;
        settings.mode = SmartMode::Basic;
        hn::editor::observeFeedback(settings, SmartContext::Section, SmartStyle::H2, SmartFeedback::Keep);
        QCOMPARE(settings.observations, quint32(0));
        const int h2Score = static_cast<int>(SmartContext::Section) * 13 + static_cast<int>(SmartStyle::H2);
        QCOMPARE(settings.scores[h2Score], 0);

        settings.mode = SmartMode::Personalized;
        hn::editor::observeFeedback(settings, SmartContext::Section, SmartStyle::H2, SmartFeedback::Keep);
        QCOMPARE(settings.scores[h2Score], 3);
        QCOMPARE(settings.observations, quint32(1));
        settings.scores[h2Score] = 31;
        hn::editor::observeFeedback(settings, SmartContext::Section, SmartStyle::H2, SmartFeedback::Manual);
        QCOMPARE(settings.scores[h2Score], 32);
        settings.scores[h2Score] = -31;
        hn::editor::observeFeedback(settings, SmartContext::Section, SmartStyle::H2, SmartFeedback::Undo);
        QCOMPARE(settings.scores[h2Score], -32);
    }

    void settingsJsonIsValidatedAndContainsOnlyBoundedAggregates() {
        SmartFormatting settings;
        settings.mode = SmartMode::Explore;
        settings.scores[1] = 7;
        settings.seenStyles[1] = true;
        settings.rules.push_back({-1, SmartStyle::Italic, true, true});
        const auto json = smartFormattingToJson(settings);
        QVERIFY(!json.contains("text"));
        QVERIFY(!json.contains("path"));
        SmartFormatting restored;
        QVERIFY(smartFormattingFromJson(json, restored));
        QCOMPARE(restored.mode, SmartMode::Explore);
        QCOMPARE(restored.scores[1], 7);
        QVERIFY(restored.seenStyles[1]);
        QCOMPARE(restored.rules.size(), 1);

        auto malformed = json;
        malformed.insert("mode", 999);
        QVERIFY(!smartFormattingFromJson(malformed, restored));
    }
};

QTEST_GUILESS_MAIN(SmartFormatterTest)
#include "editor_smart_formatter_test.moc"
