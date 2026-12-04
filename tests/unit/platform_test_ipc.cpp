#include "platform_fake_hyprland.h"
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QSignalSpy>
#include <QtTest>
using namespace hn::platform;
#define QTRY_VERIFY_WITH_TIMEOUT_STATIC(c, t) do { QElapsedTimer tt; tt.start(); while (!(c) && tt.elapsed() < (t)) QTest::qWait(5); } while (0)

namespace {
QStringList capturedMessages;
void captureMessage(QtMsgType, const QMessageLogContext &, const QString &message) { capturedMessages << message; }
struct LoggingCapture {
  const bool hadRules = qEnvironmentVariableIsSet("QT_LOGGING_RULES");
  const QByteArray oldRules = qgetenv("QT_LOGGING_RULES");
  QtMessageHandler oldHandler = nullptr;
  LoggingCapture() {
    qputenv("QT_LOGGING_RULES", "hn.platform.hyprland.ipc.debug=true");
    QLoggingCategory::setFilterRules(QStringLiteral("hn.platform.hyprland.ipc.debug=true"));
    capturedMessages.clear();
    oldHandler = qInstallMessageHandler(captureMessage);
  }
  ~LoggingCapture() {
    qInstallMessageHandler(oldHandler);
    if (hadRules) qputenv("QT_LOGGING_RULES", oldRules); else qunsetenv("QT_LOGGING_RULES");
    QLoggingCategory::setFilterRules(hadRules ? QString::fromLocal8Bit(oldRules) : QString());
  }
};
struct HyprEnvRestore {
  const bool hadRuntime = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR");
  const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
  const bool hadSignature = qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE");
  const QByteArray signature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
  ~HyprEnvRestore() {
    if (hadRuntime) qputenv("XDG_RUNTIME_DIR", runtime); else qunsetenv("XDG_RUNTIME_DIR");
    if (hadSignature) qputenv("HYPRLAND_INSTANCE_SIGNATURE", signature); else qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
  }
};
}

class IpcTest : public QObject {
  Q_OBJECT
  static Reply sync(const std::function<void(HyprlandIpc::ReplyFn)>& f) {
    Reply out; bool done = false;
    f([&](const Reply& r) { out = r; done = true; });
    QTRY_VERIFY_WITH_TIMEOUT_STATIC(done, 3000);
    return out;
  }
private slots:
  void parsing() {
    bool ok = false;
    auto cl = HyprlandIpc::parseClients(kClientsJson, 7, &ok);
    QVERIFY(ok); QCOMPARE(cl.size(), 2);
    QCOMPARE(cl[0].ref.address, QString("0x55738da49dd0")); QCOMPARE(cl[0].ref.generation, quint64(7));
    QCOMPARE(cl[0].rect, QRect(336, -782, 1248, 702)); QCOMPARE(cl[0].workspaceId, 2);
    QCOMPARE(cl[0].initialTitle, QString("hyprnotes-sticky:00000000000000aa")); QVERIFY(cl[1].pinned);
    auto m = HyprlandIpc::parseMonitors(kMonitorsJson, &ok);
    QVERIFY(ok); QCOMPARE(m[0].rect, QRect(0, 0, 1920, 1080));   // 3840/scale 2
    QCOMPARE(m[0].workArea(), QRect(0, 38, 1920, 1042));
    HyprlandIpc::parseClients("garbage", 1, &ok); QVERIFY(!ok);
    HyprEventLine event;
    QVERIFY(parseHyprEventLine("workspace>>3", &event));
    QCOMPARE(event.name, QString("workspace")); QCOMPARE(event.data, QString("3")); QVERIFY(event.relevant); QVERIFY(!event.configReloaded);
    QVERIFY(parseHyprEventLine("configreloaded>>", &event)); QVERIFY(event.relevant); QVERIFY(event.configReloaded);
    QVERIFY(parseHyprEventLine("submap>>x", &event)); QVERIFY(!event.relevant);
    QVERIFY(!parseHyprEventLine("missing separator", &event));
    QVERIFY(!parseHyprEventLine(QByteArray("openwindow>>\xff", 13), &event));
    QVERIFY(!parseHyprEventLine("bad event name>>payload", &event));
    QVERIFY(!parseHyprEventLine(QByteArray(1024 * 1024 + 1, 'x') + ">>", &event));
  }
  void queriesAndDispatchAgainstFake() {
    FakeHyprland fake;
    fake.handler = [](const QByteArray& c) -> QByteArray {
      if (c == "j/clients") return kClientsJson;
      if (c == "j/monitors") return kMonitorsJson;
      if (c == "j/activewindow") return "{}";
      if (c == "j/workspaces") return R"([{"id":2,"name":"2","monitorID":0,"windows":1}])";
      if (c.contains("fail")) return "error: nope";
      return "ok";
    };
    HyprlandIpc ipc(fake.paths());
    ipc.start();
    QSignalSpy conn(&ipc, &HyprlandIpc::connectionChanged);
    QTRY_VERIFY(ipc.connected());
    bool ok = false; QVector<HyprClient> cl;
    ipc.queryClients([&](bool o, QVector<HyprClient> c, const Reply&) { ok = o; cl = c; });
    QTRY_VERIFY(ok); QCOMPARE(cl.size(), 2); QCOMPARE(cl[0].ref.generation, ipc.generation());
    bool mon = false; ipc.queryMonitors([&](bool o, auto v, const Reply&) { mon = o && v.size() == 1; }); QTRY_VERIFY(mon);
    bool ws = false; ipc.queryWorkspaces([&](bool o, auto v, const Reply&) { ws = o && v.size() == 1; }); QTRY_VERIFY(ws);
    bool aw = true; ipc.queryActiveWindow([&](bool o, auto, const Reply&) { aw = o; }); QTRY_VERIFY(!aw);   // "{}" => none

    const WindowRef w = cl[0].ref;
    QVERIFY(sync([&](auto cb) { ipc.setFloating(w, true, cb); }).dispatchOk());
    QVERIFY(sync([&](auto cb) { ipc.setPinned(w, false, cb); }).dispatchOk());
    QVERIFY(sync([&](auto cb) { ipc.resizeExact(w, 360, 300, cb); }).dispatchOk());
    QVERIFY(sync([&](auto cb) { ipc.moveExact(w, 10, 20, cb); }).dispatchOk());
    QVERIFY(sync([&](auto cb) { ipc.moveToWorkspace(w, 3, cb); }).dispatchOk());
    QVERIFY(sync([&](auto cb) { ipc.focusWindow(w, cb); }).dispatchOk());
    QCOMPARE(fake.received.value(fake.received.size() - 6),
      QString("/dispatch hl.dsp.window.float({window='address:0x55738da49dd0',action='on'})"));
    QCOMPARE(fake.received.value(fake.received.size() - 4),
      QString("/dispatch hl.dsp.window.resize({window='address:0x55738da49dd0',x=360,y=300,exact=true})"));
    QCOMPARE(fake.received.last(), QString("/dispatch hl.dsp.focus({window='address:0x55738da49dd0'})"));
    const int requestsBeforeInvalidFocus = fake.received.size();
    QCOMPARE(sync([&](auto cb) { ipc.focusWindow({"not-an-address", ipc.generation()}, cb); }).status, Reply::Status::Stale);
    QCOMPARE(sync([&](auto cb) { ipc.focusWindow({w.address, w.generation - 1}, cb); }).status, Reply::Status::Stale);
    QCOMPARE(fake.received.size(), requestsBeforeInvalidFocus);
    // error reply is surfaced, not treated as success
    fake.handler = [](const QByteArray&) -> QByteArray { return "error: bad"; };
    Reply r = sync([&](auto cb) { ipc.setFloating(w, true, cb); });
    QVERIFY(r.ok()); QVERIFY(!r.dispatchOk());
    // injection through the address is refused before any socket is opened
    const int n = fake.received.size();
    r = sync([&](auto cb) { ipc.setFloating({"0x1'});os.execute('x')--", ipc.generation()}, true, cb); });
    QCOMPARE(r.status, Reply::Status::Stale); QCOMPARE(fake.received.size(), n);
    ipc.stop();
    QCOMPARE(sync([&](auto cb) { ipc.focusWindow(w, cb); }).status, Reply::Status::Stale);
    QCOMPARE(fake.received.size(), n);
  }
  void eventConnectionFailuresHaveOptInDiagnostics() {
    QTemporaryDir d;
    LoggingCapture capture;
    HyprlandIpc ipc(HyprPaths::inDir(d.path()));
    ipc.start();
    QTRY_VERIFY_WITH_TIMEOUT(capturedMessages.join('\n').contains("retry"), 3000);
    const QString log = capturedMessages.join('\n');
    QVERIFY(log.contains(".socket.sock"));
    QVERIFY(log.contains(".socket2.sock"));
    QVERIFY(log.contains("connect"));
    QVERIFY(log.contains("error"));
    QVERIFY(log.contains("retry"));
    ipc.stop();
  }
  void fromEnvConnectsThrough97BytePrivateRuntimeSymlink() {
    QTemporaryDir d;
    FakeHyprland fake;
    fake.handler = [](const QByteArray &cmd) -> QByteArray {
      if (cmd == "j/clients") return kClientsJson;
      return "ok";
    };
    HyprEnvRestore restore;
    const QString base = d.path();
    QVERIFY(base.size() < 45);
    const QString runtime = base + QLatin1Char('/') + QString(46 - base.size() - 1, QLatin1Char('r'));
    const QString signature(31, QLatin1Char('s'));
    const QString dir = runtime + "/hypr/" + signature;
    QVERIFY(QDir().mkpath(runtime + "/hypr"));
    QVERIFY(QFile::link(fake.dir.path(), dir));
    qputenv("XDG_RUNTIME_DIR", runtime.toLocal8Bit());
    qputenv("HYPRLAND_INSTANCE_SIGNATURE", signature.toLocal8Bit());

    LoggingCapture capture;
    const HyprPaths paths = HyprPaths::fromEnv();
    QCOMPARE(paths.request.size(), 96);
    QCOMPARE(paths.event.size(), 97);
    HyprlandIpc ipc(paths);
    ipc.start();
    QTRY_VERIFY_WITH_TIMEOUT(ipc.connected(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!fake.evClients.isEmpty(), 5000);
    bool clientsOk = false;
    ipc.queryClients([&](bool ok, const auto &clients, const Reply &) { clientsOk = ok && !clients.isEmpty(); });
    QTRY_VERIFY_WITH_TIMEOUT(clientsOk, 5000);
    const QString log = capturedMessages.join('\n');
    QVERIFY(log.contains(paths.request));
    QVERIFY(log.contains(paths.event));
    QVERIFY(log.contains("connected"));
    QVERIFY(log.contains("generation"));
  }
  void timeoutIsUnknownStateAndSocketClosed() {
    FakeHyprland fake; fake.hang = true;
    HyprlandIpc ipc(fake.paths());
    int ticks = 0; QTimer ticker; ticker.setInterval(10); connect(&ticker, &QTimer::timeout, [&] { ++ticks; }); ticker.start();
    QElapsedTimer t; t.start();
    bool done = false; Reply r;
    ipc.request("/dispatch x", [&](const Reply& x) { r = x; done = true; });
    QVERIFY(t.elapsed() < 50);                       // returned immediately: async
    QTRY_VERIFY_WITH_TIMEOUT(done, 1000);
    QCOMPARE(r.status, Reply::Status::Timeout); QVERIFY(r.unknownState);
    QVERIFY(t.elapsed() >= 240 && t.elapsed() < 600);
    QVERIFY(ticks >= 10);                            // GUI thread kept running during the wait
    QTRY_COMPARE_WITH_TIMEOUT(fake.closedRequests, 1, 1000);   // closed immediately after deadline
  }
  void connectFailureIsNotUnknownState() {
    QTemporaryDir d;
    HyprlandIpc ipc(HyprPaths::inDir(d.path()));
    const Reply r = sync([&](auto cb) { ipc.request("j/clients", cb); });
    QCOMPARE(r.status, Reply::Status::ConnectFailed); QVERIFY(!r.unknownState);
  }
  void noEnvMeansUnavailable() {
    HyprlandIpc ipc(HyprPaths{});
    QVERIFY(!ipc.available());
    ipc.start(); QVERIFY(!ipc.connected());
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
    QVERIFY(!HyprPaths::fromEnv().valid());
    qputenv("XDG_RUNTIME_DIR", "/run/user/9"); qputenv("HYPRLAND_INSTANCE_SIGNATURE", "abc");
    QCOMPARE(HyprPaths::fromEnv().request, QString("/run/user/9/hypr/abc/.socket.sock"));
    QCOMPARE(HyprPaths::fromEnv().event, QString("/run/user/9/hypr/abc/.socket2.sock"));
  }
  void eventsParsedAndCoalesced() {
    FakeHyprland fake;
    HyprlandIpc ipc(fake.paths()); ipc.start();
    QTRY_VERIFY(ipc.connected()); QTRY_COMPARE(fake.evClients.size(), 1);
    QSignalSpy raw(&ipc, &HyprlandIpc::rawEvent), st(&ipc, &HyprlandIpc::stateChanged), rel(&ipc, &HyprlandIpc::configReloaded);
    // burst, plus a line split across writes, plus junk and an irrelevant event
    fake.emitEvent("openwindow>>0xabc,1,kitty,t\nwindowtitle>>0xabc\nnot an event\nsubmap>>x\nmovewin");
    QTest::qWait(5);
    fake.emitEvent("dowv2>>0xabc,2,x\nconfigreloaded>>\n");
    QTRY_COMPARE(st.size(), 1);
    QCOMPARE(raw.size(), 5);
    QCOMPARE(raw[0][0].toString(), QString("openwindow")); QCOMPARE(raw[0][1].toString(), QString("0xabc,1,kitty,t"));
    const auto set = st[0][0].value<QSet<QString>>();
    QVERIFY(set.contains("openwindow") && set.contains("windowtitle") && set.contains("movewindowv2") && !set.contains("submap"));
    QCOMPARE(rel.size(), 1);
    QTest::qWait(100); QCOMPARE(st.size(), 1);       // nothing else fires while idle
  }
  void malformedAndOversizedEventsAreDiscarded() {
    FakeHyprland fake;
    HyprlandIpc ipc(fake.paths()); ipc.start();
    QTRY_VERIFY(ipc.connected()); QTRY_COMPARE(fake.evClients.size(), 1);
    QSignalSpy raw(&ipc, &HyprlandIpc::rawEvent), state(&ipc, &HyprlandIpc::stateChanged);
    fake.emitEvent(QByteArray("openwindow>>\xff\n", 14));
    fake.emitEvent(QByteArray(1024 * 1024 + 1, 'x') + "\n");
    fake.emitEvent("openwindow>>valid\n");
    QTRY_COMPARE(raw.size(), 1);
    QTRY_COMPARE(state.size(), 1);
    QCOMPARE(raw[0][0].toString(), QString("openwindow"));
    QCOMPARE(raw[0][1].toString(), QString("valid"));
  }
  void oversizedEventDoesNotConsumeFollowingEvent() {
    FakeHyprland fake;
    HyprlandIpc ipc(fake.paths()); ipc.start();
    QTRY_VERIFY(ipc.connected()); QTRY_COMPARE(fake.evClients.size(), 1);
    QSignalSpy raw(&ipc, &HyprlandIpc::rawEvent);

    fake.emitEvent(QByteArray(1024 * 1024 + 1, 'x') + "\nopenwindow>>same-write\n");
    QTRY_COMPARE_WITH_TIMEOUT(raw.size(), 1, 3000);
    QCOMPARE(raw[0][1].toString(), QString("same-write"));

    const int before = raw.size();
    fake.emitEvent(QByteArray(768 * 1024, 'y'));
    QTest::qWait(50);
    fake.emitEvent(QByteArray(300 * 1024, 'y') + "\nopenwindow>>fragmented\n");
    QTRY_COMPARE_WITH_TIMEOUT(raw.size(), before + 1, 3000);
    QCOMPARE(raw[before][1].toString(), QString("fragmented"));
  }
  void reconnectInvalidatesAddressesAndReenumerates() {
    FakeHyprland fake;
    HyprlandIpc ipc(fake.paths());
    QSignalSpy re(&ipc, &HyprlandIpc::reenumerateRequested), cc(&ipc, &HyprlandIpc::connectionChanged);
    ipc.start();
    QTRY_VERIFY(ipc.connected());
    QCOMPARE(re.size(), 0);                          // first connect is not a *re*connect
    const WindowRef old{"0xabc", ipc.generation()};
    QVERIFY(sync([&](auto cb) { ipc.setFloating(old, true, cb); }).dispatchOk());
    fake.dropEvents();
    QTRY_VERIFY(!ipc.connected());
    const int before = fake.received.size();
    QCOMPARE(sync([&](auto cb) { ipc.setFloating(old, true, cb); }).status, Reply::Status::Stale);
    QCOMPARE(fake.received.size(), before);          // no command issued on stale address
    QTest::qWait(350);                               // a few backoff rounds fail while the stream is down
    QVERIFY(!ipc.connected());
    fake.startEvents();
    QTRY_VERIFY_WITH_TIMEOUT(ipc.connected(), 6000);
    QCOMPARE(re.size(), 1); QCOMPARE(re[0][0].toULongLong(), ipc.generation());
    QCOMPARE(sync([&](auto cb) { ipc.setFloating(old, true, cb); }).status, Reply::Status::Stale);   // old address still stale
    const WindowRef fresh{"0xabc", ipc.generation()};
    QVERIFY(sync([&](auto cb) { ipc.setFloating(fresh, true, cb); }).dispatchOk());
  }
};
QTEST_MAIN(IpcTest)
#include "platform_test_ipc.moc"
