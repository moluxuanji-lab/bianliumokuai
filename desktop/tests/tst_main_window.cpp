/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <FluentQt/FluentQt.h>

#include <QApplication>
#include <QCoreApplication>
#include <QTest>

#include "main_window.h"

class TestMainWindow : public QObject
{
    Q_OBJECT

private slots:
    void constructsEmptyWindow()
    {
        MainWindow window;
        QCOMPARE(window.windowTitle(), QStringLiteral("变流模块通讯板上位机"));
        QVERIFY(window.contentWidget() != nullptr);
        QVERIFY(!window.currentRouteId().isEmpty());

        const QStringList routes = window.navigationEntryIds();
        QVERIFY(routes.contains(QStringLiteral("home")));
        QVERIFY(routes.contains(QStringLiteral("foundation")));
        QVERIFY(routes.contains(QStringLiteral("settings")));
        QVERIFY(!routes.contains(QStringLiteral("all-controls")));
        QVERIFY(!routes.contains(QStringLiteral("basic-input")));
        QVERIFY(!routes.contains(QStringLiteral("button")));
        QVERIFY(!routes.contains(QStringLiteral("plugins")));
        QVERIFY(!routes.contains(QStringLiteral("spatial")));
        QVERIFY(!routes.contains(QStringLiteral("spatial-view")));
        QVERIFY(!routes.contains(QStringLiteral("particles")));
        QVERIFY(!routes.contains(QStringLiteral("web-bridge")));
        QVERIFY(!window.selectRoute(QStringLiteral("button")));
        QVERIFY(!window.selectRoute(QStringLiteral("plugins")));

        window.show();
        QCoreApplication::processEvents();
        QVERIFY(window.isVisible());
    }
};

int main(int argc, char* argv[])
{
    // The offscreen test platform has no GPU context for the optional 3D layer.
    qputenv("FLUENT_QT_GALLERY_DISABLE_3D", "1");
    fluent::prepareHighDpiApplication();
    QApplication app(argc, argv);
    fluent::initializeResources();

    TestMainWindow test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_main_window.moc"
