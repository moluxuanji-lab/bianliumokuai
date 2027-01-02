/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef COMM_BOARD_DESKTOP_MAIN_WINDOW_H
#define COMM_BOARD_DESKTOP_MAIN_WINDOW_H

#include "view/shell/GalleryWindow.h"

// Product entry window: the complete upstream Fluent-Qt Gallery shell.
class MainWindow : public fluent::gallery::GalleryWindow {
public:
    explicit MainWindow(QWidget* parent = nullptr)
        : fluent::gallery::GalleryWindow(parent)
    {
    }
};

#endif // COMM_BOARD_DESKTOP_MAIN_WINDOW_H
