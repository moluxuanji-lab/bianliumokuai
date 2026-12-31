/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <QApplication>
#include <QCoreApplication>
#include <QTest>

#include "ElaApplication.h"
#include "main_window.h"

class TestMainWindow : public QObject
{
    Q_OBJECT

private slots:
    void constructsEmptyWindow()
    {
        MainWindow window;
        QCOMPARE(window.windowTitle(), QStringLiteral("变流模块通讯板上位机"));
        QVERIFY(!window.getIsNavigationBarEnable());

        window.show();
        QCoreApplication::processEvents();
        QVERIFY(window.isVisible());
    }
};

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    eApp->init();

    TestMainWindow test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_main_window.moc"
