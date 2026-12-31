/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "main_window.h"

MainWindow::MainWindow(QWidget* parent)
    : ElaWindow(parent)
{
    setWindowTitle(QStringLiteral("变流模块通讯板上位机"));
    resize(1080, 680);

    setUserInfoCardVisible(false);
    setIsNavigationBarEnable(false);
    setWindowButtonFlag(ElaAppBarType::NavigationButtonHint, false);
    setWindowButtonFlag(ElaAppBarType::RouteBackButtonHint, false);
    setWindowButtonFlag(ElaAppBarType::RouteForwardButtonHint, false);

    if (screen()) {
        moveToCenter();
    }
}
