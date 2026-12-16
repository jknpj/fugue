// Android popup sheet geometry (shell/popupgeometry.h): device-px size=/pos= -> logical exactly once, clamped inside
// the skin client area. Pure math; the sheet widgets run on device.
#include <QtTest>
#include "tests/testmain.h"
#include "shell/popupgeometry.h"

using namespace fugue::shell::popupgeometry;

class PopupGeometryTest : public QObject {
    Q_OBJECT
private slots:
    void deviceToLogicalDividesOnce() {
        QCOMPARE(deviceToLogical(2600, 3.25), 800);
        QCOMPARE(deviceToLogical(2275, 3.25), 700);
        QCOMPARE(deviceToLogical(480, 1.0), 480);
        QCOMPARE(deviceToLogical(480, 0.0), 480);  // a bad DPR never divides by zero
    }
    void smallRequestKeepsSizeAndCenters() {
        Request r;
        r.requestedDeviceW = 975;  // 300 logical at 3.25
        r.requestedDeviceH = 650;  // 200 logical
        r.client = {0, 22, 794, 297};
        r.dpr = 3.25;
        const Geometry g = compute(r);
        QCOMPARE(g.desiredContentW, 300);
        QCOMPARE(g.desiredContentH, 200);
        QCOMPARE(g.sheet.w, 300);
        QCOMPARE(g.sheet.h, 200 + r.headerHeight);
        QCOMPARE(g.sheet.x, (794 - 300) / 2);
        QVERIFY(g.sheet.y >= r.client.y + r.margin);
        QVERIFY(g.sheet.y + g.sheet.h <= r.client.y + r.client.h - r.margin);
    }
    void idComputerIsClampedToThePhoneClient() {
        // nanoui_inner_w=600 @ DPR 3.25: vg asks for 800x700 logical, i.e. 2600x2275 device px, on a 794x319dp client.
        Request r;
        r.requestedDeviceW = 2600;
        r.requestedDeviceH = 2275;
        r.client = {0, 0, 794, 319};
        r.dpr = 3.25;
        const Geometry g = compute(r);
        QCOMPARE(g.desiredContentW, 800);  // 800 logical (not 2600): divided once
        QCOMPARE(g.desiredContentH, 700);
        QCOMPARE(g.sheet.w, 794 - 2 * r.margin);
        QCOMPARE(g.sheet.h, 319 - 2 * r.margin);
        QCOMPARE(g.sheet.x, r.margin);
        QCOMPARE(g.sheet.y, r.margin);
        QCOMPARE(g.content.y, r.headerHeight);  // header stays above the page, never covered
        QCOMPARE(g.content.h, g.sheet.h - r.headerHeight);
    }
    void positionIsClampedFullyOnScreen() {
        Request r;
        r.requestedDeviceW = 650;  // 200 logical
        r.requestedDeviceH = 650;
        r.client = {0, 22, 794, 297};
        r.dpr = 3.25;
        r.posSet = true;
        r.posDeviceX = 100000;
        r.posDeviceY = -5000;
        Geometry g = compute(r);
        QCOMPARE(g.sheet.x, 794 - r.margin - g.sheet.w);
        QCOMPARE(g.sheet.y, r.client.y + r.margin);
        r.posDeviceX = 325;  // 100 logical
        r.posDeviceY = 650;  // 200 logical, would run off the bottom of a 297dp client
        g = compute(r);
        QCOMPARE(g.sheet.x, 100);
        QVERIFY(g.sheet.y + g.sheet.h <= r.client.y + r.client.h - r.margin);
    }
    void unsetSizeUsesDesktopDefault() {
        Request r;
        r.client = {0, 0, 1280, 800};
        r.dpr = 2.0;
        const Geometry g = compute(r);
        QCOMPARE(g.desiredContentW, 480);
        QCOMPARE(g.desiredContentH, 600);
        QCOMPARE(g.sheet.w, 480);
        QCOMPARE(g.sheet.h, 600 + r.headerHeight);
    }
    void tinyClientNeverProducesNegativeOrOffscreen() {
        Request r;
        r.requestedDeviceW = 2600;
        r.requestedDeviceH = 2275;
        r.client = {0, 0, 40, 30};
        r.dpr = 3.25;
        const Geometry g = compute(r);
        QVERIFY(g.sheet.w >= 1 && g.sheet.h >= 1);
        QVERIFY(g.content.h >= 0);
        QVERIFY(g.sheet.x >= 0 && g.sheet.y >= 0);
    }
    void relayoutKeepsAskedPlaceWhenTheClientGrows() {
        // Logical re-clamp (rotation / resize) of an already converted request: no second DPR division.
        Geometry small = computeLogical(800, 700, true, 700, 200, {0, 0, 794, 319}, 44, 8);
        QCOMPARE(small.sheet.w, 778);
        Geometry big = computeLogical(800, 700, true, 100, 50, {0, 0, 1600, 900}, 44, 8);
        QCOMPARE(big.sheet.w, 800);
        QCOMPARE(big.sheet.x, 100);
        QCOMPARE(big.sheet.y, 50);
    }
};

int FUGUE_TEST_ENTRY(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    PopupGeometryTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "popupgeometry_test.moc"
