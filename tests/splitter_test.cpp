// Stock nested CHILD evidence: tests/data/splitter-world/README.md.
#include <QtTest>
#include "tests/testmain.h"
#include "tests/recordedinput.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSize>
#include <algorithm>
#include <cmath>
#include "skin/liveskin.h"
#include "skin/splitgrip.h"

using namespace fugue::skin;

static std::string splitSkin(int percent, bool vertical, bool visible) {
    return QString(R"(window "main"
    elem "main"
        type = MAIN
        size = 1000x1000
        is-default = true
    elem "split"
        type = CHILD
        pos = 0,0
        size = 1000x1000
        anchor1 = 0,0
        anchor2 = 100,100
        left = "first"
        right = "second"
        splitter = %1
        is-vert = %2
        show-splitter = %3
window "first"
    elem "first"
        type = MAIN
        size = 1000x1000
        is-pane = true
    elem "content"
        type = LABEL
        pos = 0,0
        size = 1000x1000
        anchor1 = 0,0
        anchor2 = 100,100
window "second"
    elem "second"
        type = MAIN
        size = 1000x1000
        is-pane = true
    elem "content"
        type = LABEL
        pos = 0,0
        size = 1000x1000
        anchor1 = 0,0
        anchor2 = 100,100
)")
        .arg(percent)
        .arg(vertical ? "true" : "false")
        .arg(visible ? "true" : "false")
        .toStdString();
}

class SplitterTest : public QObject {
    Q_OBJECT
private slots:
    void recordedHiddenHeights() {
        QFile file(QStringLiteral(FUGUE_TEST_DATA_DIR "/splitter-world/skin.dmf"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto source = file.readAll();
        const QString path = QStringLiteral(FUGUE_TEST_DATA_DIR "/splitter-world/dreamseeker-observations.json");
        QJsonDocument document;
        QString error;
        QVERIFY2(fugue::testinput::readRecordedJson(path, document, error), qPrintable(error));
        const auto corpus = document.object();
        const auto size = [](const QJsonValue& value, QSize& out) {
            if (!value.isString()) return false;
            const auto dimensions = value.toString().split('x');
            if (dimensions.size() != 2) return false;
            bool widthValid = false, heightValid = false;
            const int width = dimensions[0].toInt(&widthValid), height = dimensions[1].toInt(&heightValid);
            if (!widthValid || !heightValid || width < 0 || height < 0) return false;
            out = QSize(width, height);
            return true;
        };
        int checked = 0;
        for (const auto& group : {QString("base"), QString("tall_can_resize_false")}) {
            const auto rows = corpus.value(group).toArray();
            QVERIFY2(rows.size() == 25, qPrintable(path + ": " + group + ": expected 25 retained phases"));
            QSet<QString> phases;
            int hidden = 0;
            auto skin = source;
            if (group != "base") skin.replace("676x30", "676x60");
            LiveSkin live;
            QCOMPARE(live.load(skin.toStdString()), std::string());
            for (const auto& value : rows) {
                const auto row = value.toObject();
                const QString phase = row.value("phase").toString(), context = path + ": " + group + '/' + phase + ": ";
                QVERIFY2(!phase.isEmpty() && !phases.contains(phase),
                         qPrintable(context + "missing or duplicate phase name"));
                phases.insert(phase);
                const auto split = row.value("nested.split").toObject();
                const auto shown = split.value("show-splitter").toString();
                QVERIFY2(shown == "true" || shown == "false",
                         qPrintable(context + "show-splitter must explicitly be true or false"));
                if (shown == "true") continue;
                ++hidden;
                QSize extent, pane, menu;
                QVERIFY2(size(row.value("main").toObject().value("size"), extent) && extent.width() > 0 &&
                             extent.height() > 0,
                         qPrintable(context + "main.size must contain positive integer dimensions"));
                QVERIFY2(size(row.value("row").toObject().value("size"), pane),
                         qPrintable(context + "row.size must contain explicit nonnegative integer dimensions"));
                QVERIFY2(size(row.value("row.menu").toObject().value("size"), menu),
                         qPrintable(context + "row.menu.size must contain explicit nonnegative integer dimensions"));
                bool valid = false;
                const int percent = split.value("splitter").toString().toInt(&valid);
                QVERIFY2(valid && percent >= 0 && percent <= 100,
                         qPrintable(context + "splitter must be an explicit integer percentage"));
                live.setClient(extent.width(), extent.height());
                live.winset("nested.split", "splitter=" + split.value("splitter").toString().toStdString());
                const auto snapshot = live.snapshot();
                const auto* button = snapshot.tree.byName("row.menu");
                QVERIFY(button);
                QCOMPARE(button->box.dy(), pane.height());
                QCOMPARE(button->full.dy(), menu.height());
                QCOMPARE(button->rect, button->full.intersect(button->box));
                ++checked;
            }
            QCOMPARE(hidden, 16);
        }
        QCOMPARE(checked, 32);
    }
    void stockButtonHeight() {
        QFile file(QStringLiteral(FUGUE_TEST_DATA_DIR "/splitter-world/skin.dmf"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto source = file.readAll();
        for (int designHeight : {30, 60}) {
            LiveSkin live;
            auto skin = source;
            skin.replace("676x30", QByteArray("676x") + QByteArray::number(designHeight));
            QCOMPARE(live.load(skin.toStdString()), std::string());
            // Hidden divider: no platform-specific native divider width involved.
            for (int height : {240, 440, 880}) {
                live.setClient(640, height);
                for (int percent : {0, 1, 2, 3, 5, 10, 50, 98, 100}) {
                    live.winset("nested.split", "splitter=" + std::to_string(percent));
                    const auto snapshot = live.snapshot();
                    const auto* button = snapshot.tree.byName("row.menu");
                    QVERIFY(button);
                    const int paneHeight = int(std::round((height - 3) * percent / 100.0));
                    QCOMPARE(button->box.dy(), paneHeight);  // design height never becomes a pane minimum
                    QCOMPARE(button->full.y0 - button->box.y0, 5);
                    const int buttonHeight = std::max(0, paneHeight + 27 - designHeight);
                    QCOMPARE(button->full.dy(), buttonHeight);
                    QCOMPARE(button->rect, button->full.intersect(button->box));
                    QCOMPARE(button->offPane, paneHeight <= 5 || buttonHeight == 0);
                    std::string size;
                    QVERIFY(live.winget("row.menu", "size", size));
                    QCOMPARE(size, std::to_string(button->full.dx()) + "x" + std::to_string(buttonHeight));
                }
            }
        }
    }
    // Broader implementation invariants, not all stock-observed combinations.
    void fullExtent_data() {
        QTest::addColumn<QString>("source");
        QTest::addColumn<int>("percent");
        QTest::addColumn<bool>("vertical");
        QTest::addColumn<bool>("visible");
        for (const QString& source : {QString("file"), QString("winset"), QString("drag")})
            for (int percent : {-10, 0, 2, 50, 98, 100, 120})
                for (bool vertical : {false, true})
                    for (bool visible : {false, true}) {
                        if (source == "drag" && !visible) continue;
                        const auto name =
                            QString("%1-%2-%3-%4").arg(source).arg(percent).arg(vertical).arg(visible).toUtf8();
                        QTest::newRow(name.constData()) << source << percent << vertical << visible;
                    }
    }
    void fullExtent() {
        QFETCH(QString, source);
        QFETCH(int, percent);
        QFETCH(bool, vertical);
        QFETCH(bool, visible);
        LiveSkin live;
        QCOMPARE(live.load(splitSkin(source == "file" ? percent : 50, vertical, visible)), std::string());
        live.setClient(1000, 1000);
        if (source == "winset") {
            const auto result = live.winset("main.split", "splitter=" + std::to_string(percent));
            QVERIFY(result.unhandled.empty());
        } else if (source == "drag") {
            QVERIFY(live.setSplitter("main.split", percent));
        }
        std::string reported;
        QVERIFY(live.winget("main.split", "splitter", reported));
        QCOMPARE(reported, std::to_string(percent));  // keep raw reporting even outside the pane bounds
        for (int extent : {1000, 500}) {
            live.setClient(extent, extent);
            const auto snapshot = live.snapshot();
            const auto* first = snapshot.tree.byName("first.content");
            const auto* second = snapshot.tree.byName("second.content");
            QVERIFY(first && second);
            const int available = extent - (visible ? kSplitW : 0);
            const int cut = int(std::round(available * std::clamp(percent, 0, 100) / 100.0));
            QCOMPARE(vertical ? first->rect.dx() : first->rect.dy(), cut);
            QCOMPARE(vertical ? second->rect.dx() : second->rect.dy(), available - cut);
        }
    }
    // Android: panes are drawn short of the bar so the splitter handle's grip is not under a native WebView.
    void gripClearsThePanesOfTheBar_data() {
        QTest::addColumn<bool>("vertical");
        QTest::newRow("vertical") << true;
        QTest::newRow("horizontal") << false;
    }
    void gripClearsThePanesOfTheBar() {
        QFETCH(bool, vertical);
        LiveSkin live;
        QCOMPARE(live.load(splitSkin(50, vertical, true)), std::string());
        live.setClient(1000, 1000);
        const auto snapshot = live.snapshot();
        const auto* first = snapshot.tree.byName("first.content");
        const auto* second = snapshot.tree.byName("second.content");
        QVERIFY(first && second);
        QCOMPARE(snapshot.tree.splitters.size(), size_t(1));
        const Splitter& bar = snapshot.tree.splitters[0];
        const int clear = 6;
        const Rect a = clearOfSplitters(first->rect, first->top, snapshot.tree.splitters, clear);
        const Rect b = clearOfSplitters(second->rect, second->top, snapshot.tree.splitters, clear);
        if (vertical) {
            QCOMPARE(a.x1, first->rect.x1 - clear);
            QCOMPARE(b.x0, second->rect.x0 + clear);
            QCOMPARE(b.x0 - a.x1, bar.rect.dx() + 2 * clear);  // the grip: bar plus clearance each side
            QCOMPARE(a.y0, first->rect.y0);                    // the other axis is untouched
            QCOMPARE(a.y1, first->rect.y1);
        } else {
            QCOMPARE(a.y1, first->rect.y1 - clear);
            QCOMPARE(b.y0, second->rect.y0 + clear);
            QCOMPARE(b.y0 - a.y1, bar.rect.dy() + 2 * clear);
            QCOMPARE(a.x0, first->rect.x0);
            QCOMPARE(a.x1, first->rect.x1);
        }
        // Nothing to clear without a bar, a pane that is not beside it, or a pane too thin to give way.
        QCOMPARE(clearOfSplitters(first->rect, first->top, {}, clear), first->rect);
        QCOMPARE(clearOfSplitters(first->rect, first->top, snapshot.tree.splitters, 0), first->rect);
        Rect thin = first->rect;
        (vertical ? thin.x0 : thin.y0) = (vertical ? thin.x1 : thin.y1) - 3;
        const Rect kept = clearOfSplitters(thin, first->top, snapshot.tree.splitters, clear);
        QVERIFY(!kept.empty());
        Rect elsewhere = first->rect;
        (vertical ? elsewhere.y0 : elsewhere.x0) = 5000;
        (vertical ? elsewhere.y1 : elsewhere.x1) = 5100;
        QCOMPARE(clearOfSplitters(elsewhere, first->top, snapshot.tree.splitters, clear), elsewhere);
    }
};
FUGUE_TEST_GUILESS_MAIN(SplitterTest)
#include "splitter_test.moc"
