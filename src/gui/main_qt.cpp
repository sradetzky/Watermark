#include "gui/qt_window.h"
#include <QApplication>

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    auto window = watermark::gui::make_window();
    window->show();
    return application.exec();
}
