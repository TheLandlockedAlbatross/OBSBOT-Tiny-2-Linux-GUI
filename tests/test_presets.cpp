#include "CameraTypes.h"
#include "PresetStore.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace obsbot;

class TestPresets : public QObject {
    Q_OBJECT
private slots:
    // Any Qt warning is a failure unless a test expects it.
    void init() { QTest::failOnWarning(); }
    void saveGetClear()
    {
        QTemporaryDir dir;
        QSettings s(dir.filePath("p.ini"), QSettings::IniFormat);
        PresetStore store(&s);
        QVERIFY(!store.get(1).set);
        QVERIFY(store.save(2, Preset{true, 10.5, -4, 2.0}));
        const Preset p = store.get(2);
        QVERIFY(p.set);
        QCOMPARE(p.yaw, 10.5);
        QCOMPARE(p.pitch, -4.0);
        QCOMPARE(p.zoom, 2.0);
        store.clear(2);
        QVERIFY(!store.get(2).set);
    }
    void persistsAcrossInstances()
    {
        QTemporaryDir dir;
        {
            QSettings s(dir.filePath("p.ini"), QSettings::IniFormat);
            PresetStore(&s).save(4, Preset{true, -30, 12, 3.3});
        }
        QSettings s(dir.filePath("p.ini"), QSettings::IniFormat);
        QCOMPARE(PresetStore(&s).get(4), (Preset{true, -30, 12, 3.3}));
    }
    void rejectsBadSlotsAndClamps()
    {
        QTemporaryDir dir;
        QSettings s(dir.filePath("p.ini"), QSettings::IniFormat);
        PresetStore store(&s);
        QVERIFY(!store.save(0, Preset{true}));
        QVERIFY(!store.save(5, Preset{true}));
        QVERIFY(!store.get(0).set);
        store.clear(9);
        store.save(1, Preset{true, 999, -999, 99});
        const Preset p = store.get(1);
        QCOMPARE(p.yaw, kYawMax);
        QCOMPARE(p.pitch, kPitchMin);
        QCOMPARE(p.zoom, kZoomMax);
        PresetStore none(nullptr);
        QVERIFY(!none.save(1, Preset{true}));
        QVERIFY(!none.get(1).set);
        none.clear(1);
    }
    void fromStateAndDescribe()
    {
        CameraState st;
        QVERIFY(!PresetStore::fromState(st).set);
        st.gimbalKnown = true;
        st.yaw = 12.4;
        st.pitch = -6.6;
        st.zoomKnown = true;
        st.zoom = 1.5;
        const Preset p = PresetStore::fromState(st);
        QVERIFY(p.set);
        QCOMPARE(PresetStore::describe(p), QStringLiteral("12° −7° 1.5×"));
        QCOMPARE(PresetStore::describe(Preset{}), QStringLiteral("Empty"));
        st.zoomKnown = false;
        QCOMPARE(PresetStore::fromState(st).zoom, 1.0);
    }
};

QTEST_GUILESS_MAIN(TestPresets)
#include "test_presets.moc"
