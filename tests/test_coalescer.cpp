#include "Coalescer.h"

#include <QtTest>

using namespace obsbot;

static Command zoom(quint64 id, double v)
{
    Command c;
    c.kind = Command::SetZoom;
    c.id = id;
    c.value = v;
    return c;
}

class TestCoalescer : public QObject {
    Q_OBJECT
private slots:
    void sendsImmediatelyWhenIdle()
    {
        QList<Command> sent;
        Coalescer co([&](const Command &c) { sent << c; });
        QVERIFY(co.submit(zoom(1, 1.5)));
        QCOMPARE(sent.size(), 1);
        QVERIFY(co.inFlight());
        QCOMPARE(co.inFlightId(), 1u);
    }
    void latestWinsWhileBusy()
    {
        QList<Command> sent;
        Coalescer co([&](const Command &c) { sent << c; });
        co.submit(zoom(1, 1.1));
        for (int i = 2; i <= 50; ++i) QVERIFY(!co.submit(zoom(i, 1.0 + i / 100.0)));
        QCOMPARE(sent.size(), 1);
        QCOMPARE(co.replacedCount(), 48);
        QVERIFY(co.finished(1));
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent.last().id, 50u);
        QCOMPARE(sent.last().value, 1.5);
        QVERIFY(!co.finished(50));
        QVERIFY(!co.inFlight());
    }
    void ignoresStaleFinish()
    {
        QList<Command> sent;
        Coalescer co([&](const Command &c) { sent << c; });
        co.submit(zoom(1, 1.1));
        co.submit(zoom(2, 1.2));
        QVERIFY(!co.finished(7));
        QVERIFY(co.inFlight());
        QCOMPARE(sent.size(), 1);
    }
    void resetDropsEverything()
    {
        QList<Command> sent;
        Coalescer co([&](const Command &c) { sent << c; });
        co.submit(zoom(1, 1.1));
        co.submit(zoom(2, 1.2));
        co.reset();
        QVERIFY(!co.inFlight());
        QVERIFY(!co.hasPending());
        QVERIFY(co.submit(zoom(3, 1.3)));
        QCOMPARE(sent.size(), 2);
    }
    void worksWithoutSender()
    {
        Coalescer co;
        QVERIFY(co.submit(zoom(1, 1.0)));
        co.setSender([](const Command &) {});
        QVERIFY(!co.submit(zoom(2, 1.0)));
        QVERIFY(co.finished(1));
    }
};

QTEST_GUILESS_MAIN(TestCoalescer)
#include "test_coalescer.moc"
