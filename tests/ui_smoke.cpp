#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QGraphicsView>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>
#include <QtTest/QtTest>

#include "ui/language.h"
#include "ui/main_window.h"

class UiSmokeTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void selectionAndRoute();
    void editingWorkflow();
    void languageSwitch();
};

void UiSmokeTest::initTestCase() {
    QCoreApplication::setOrganizationName("ConceptUrbanChainTests");
    QCoreApplication::setApplicationName("ConceptUrbanChainTests");
    uc::setLanguage(uc::Language::English, false);
}

void UiSmokeTest::selectionAndRoute() {
    uc::setLanguage(uc::Language::English, false);
    uc::MainWindow window;
    window.resize(1280, 840);
    window.show();
    QTest::qWait(600);

    auto* view = window.findChild<QGraphicsView*>("mapView");
    auto* lineList = window.findChild<QListWidget*>("lineList");
    auto* editButton = window.findChild<QPushButton*>("editLineButton");
    auto* fromCombo = window.findChild<QComboBox*>("fromCombo");
    auto* toCombo = window.findChild<QComboBox*>("toCombo");
    auto* routeButton = window.findChild<QPushButton*>("routeButton");
    auto* routeOutput = window.findChild<QPlainTextEdit*>("routeOutput");

    QVERIFY(view != nullptr);
    QVERIFY(lineList != nullptr);
    QVERIFY(editButton != nullptr);
    QVERIFY(fromCombo != nullptr);
    QVERIFY(toCombo != nullptr);
    QVERIFY(routeButton != nullptr);
    QVERIFY(routeOutput != nullptr);

    QCOMPARE(lineList->count(), 2);

    // 点击第 1 条线路（NE-EAST-CENTRAL-NORTH）中点。
    const QPoint redPoint = view->mapFromScene(QPointF(1.0, -0.5));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, redPoint);
    QCOMPARE(lineList->currentRow(), 0);
    QVERIFY(editButton->isEnabled());

    // 点击第 2 条线路（WEST-CENTRAL-SOUTH-SE）中点。
    const QPoint bluePoint = view->mapFromScene(QPointF(-0.5, 0.0));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, bluePoint);
    QCOMPARE(lineList->currentRow(), 1);

    // 查询 WEST -> SE，结果面板应出现行程信息。
    fromCombo->setCurrentIndex(fromCombo->findData(QStringLiteral("WEST")));
    toCombo->setCurrentIndex(toCombo->findData(QStringLiteral("NE")));
    routeButton->click();
    const QString text = routeOutput->toPlainText();
    QVERIFY2(text.contains("Arrive"), qPrintable(text));
    QVERIFY2(text.contains("Transfers"), qPrintable(text));
    QVERIFY2(text.contains("Planned 1"), qPrintable(text));
    QVERIFY2(text.contains("Planned 2"), qPrintable(text));
}

void UiSmokeTest::editingWorkflow() {
    uc::setLanguage(uc::Language::English, false);
    uc::MainWindow window;
    window.resize(1280, 840);
    window.show();
    QTest::qWait(600);

    auto* view = window.findChild<QGraphicsView*>("mapView");
    auto* lineList = window.findChild<QListWidget*>("lineList");
    auto* fromCombo = window.findChild<QComboBox*>("fromCombo");
    auto* addStation = window.findChild<QAction*>("addStationAction");
    auto* addEdge = window.findChild<QAction*>("addEdgeAction");
    auto* drawLine = window.findChild<QAction*>("drawLineAction");
    auto* deleteAction = window.findChild<QAction*>("deleteAction");
    auto* finishLine = window.findChild<QAction*>("finishLineAction");
    auto* undoAction = window.findChild<QAction*>("undoAction");
    auto* editButton = window.findChild<QPushButton*>("editLineButton");

    QVERIFY(view != nullptr);
    QVERIFY(lineList != nullptr);
    QVERIFY(fromCombo != nullptr);
    QVERIFY(addStation != nullptr);
    QVERIFY(addEdge != nullptr);
    QVERIFY(drawLine != nullptr);
    QVERIFY(deleteAction != nullptr);
    QVERIFY(finishLine != nullptr);
    QVERIFY(undoAction != nullptr);
    QVERIFY(editButton != nullptr);

    QCOMPARE(lineList->count(), 2);
    QCOMPARE(fromCombo->count(), 7);

    // 模态对话框自动处理：输入名称并确认。
    bool stationDialogHandled = false;
    QTimer stationTimer;
    QObject::connect(&stationTimer, &QTimer::timeout, [&] {
        if (auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
            dialog->setTextValue("Test Station");
            dialog->accept();
            stationDialogHandled = true;
            stationTimer.stop();
        }
    });
    stationTimer.start(50);
    addStation->trigger();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(0.5, 0.5)));
    stationTimer.stop();
    QVERIFY(stationDialogHandled);
    QCOMPARE(fromCombo->count(), 8);

    // 删除未使用的站点，再撤销恢复。
    deleteAction->trigger();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(0.5, 0.5)));
    QCOMPARE(fromCombo->count(), 7);
    undoAction->trigger();
    QCOMPARE(fromCombo->count(), 8);

    // The second undo reaches the loaded version; redo leaves that savepoint.
    auto* redoAction = window.findChild<QAction*>("redoAction");
    QVERIFY(redoAction != nullptr);
    undoAction->trigger();
    QCOMPARE(fromCombo->count(), 7);
    QVERIFY(!window.windowTitle().contains(" *"));
    QVERIFY(redoAction->isEnabled());
    redoAction->trigger();
    QCOMPARE(fromCombo->count(), 8);
    QVERIFY(window.windowTitle().contains(" *"));

    // 添加区间 WEST - SOUTH。
    addEdge->trigger();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(-1.0, 0.0)));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(0.0, -1.0)));
    QVERIFY(window.statusBar()->currentMessage().contains("Edge added"));

    // 绘制 WEST -> SOUTH 线路并结束。
    drawLine->trigger();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(-1.0, 0.0)));
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(0.0, -1.0)));
    finishLine->trigger();
    QCOMPARE(lineList->count(), 3);

    // 删除新线路。
    deleteAction->trigger();
    QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                      view->mapFromScene(QPointF(-0.5, -0.5)));
    QCOMPARE(lineList->count(), 2);

    // 撤销删除。
    undoAction->trigger();
    QCOMPARE(lineList->count(), 3);

    // 打开线路属性对话框并确认，不应改变线路数量。
    lineList->setCurrentRow(0);
    bool lineDialogHandled = false;
    QTimer lineTimer;
    QObject::connect(&lineTimer, &QTimer::timeout, [&] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->accept();
            lineDialogHandled = true;
            lineTimer.stop();
        }
    });
    lineTimer.start(50);
    editButton->click();
    lineTimer.stop();
    QVERIFY(lineDialogHandled);
    QCOMPARE(lineList->count(), 3);
}

void UiSmokeTest::languageSwitch() {
    uc::setLanguage(uc::Language::English, false);
    uc::MainWindow window;
    window.resize(1280, 840);
    window.show();
    QTest::qWait(400);

    auto* chinese = window.findChild<QAction*>("chineseLanguageAction");
    auto* english = window.findChild<QAction*>("englishLanguageAction");
    auto* newAction = window.findChild<QAction*>("newAction");
    auto* fileMenu = window.findChild<QMenu*>("fileMenu");
    auto* dock = window.findChild<QDockWidget*>("networkDock");
    QVERIFY(chinese != nullptr);
    QVERIFY(english != nullptr);
    QVERIFY(newAction != nullptr);
    QVERIFY(fileMenu != nullptr);
    QVERIFY(dock != nullptr);

    QCOMPARE(newAction->text(), QString("&New"));
    chinese->trigger();
    QVERIFY2(newAction->text() != QString("&New"), qPrintable(newAction->text()));
    QCOMPARE(fileMenu->title(), QString::fromUtf8("文件(&F)"));
    QCOMPARE(dock->windowTitle(), QString::fromUtf8("线网"));

    english->trigger();
    QCOMPARE(newAction->text(), QString("&New"));
    QCOMPARE(fileMenu->title(), QString("&File"));
    QCOMPARE(dock->windowTitle(), QString("Network"));
}

QTEST_MAIN(UiSmokeTest)
#include "ui_smoke.moc"
