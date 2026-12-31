/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <QApplication>

#include "ElaApplication.h"
#include "main_window.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    eApp->init();

    MainWindow window;
    window.show();

    return app.exec();
}
