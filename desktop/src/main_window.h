/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef COMM_BOARD_DESKTOP_MAIN_WINDOW_H
#define COMM_BOARD_DESKTOP_MAIN_WINDOW_H

#include "ElaWindow.h"

class MainWindow : public ElaWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;
};

#endif // COMM_BOARD_DESKTOP_MAIN_WINDOW_H
