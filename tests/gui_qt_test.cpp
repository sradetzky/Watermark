#include "app/jobs.h"
#include "gui/qt_window.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QGroupBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>

namespace wm = watermark;
namespace {
void require(bool ok, const char* message) {
    if (!ok) { throw std::runtime_error(message); }
    std::cout << "PASS " << message << std::endl;
}
template<class Predicate>
void until(Predicate complete) {
    QElapsedTimer clock;
    clock.start();
    while (!complete()) {
        QApplication::processEvents();
        if (clock.elapsed() > 60000) { throw std::runtime_error("GUI timeout"); }
        QThread::msleep(5);
    }
}
}
int main(int argc, char** argv) {
    QApplication application(argc, argv);
    try {
        QTemporaryDir root(QDir::currentPath() + "/gui-test-XXXXXX");
        require(root.isValid(), "Private test directory");
        wm::Image host(512, 512), logo(64, 64);
        for (auto& pixel : host.pixels) { pixel = {150, 150, 150, 255}; }
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                logo.at(x, y) = x < 4 ? wm::Pixel{0, 0, 0, 0} : x < 36 ? wm::Pixel{255, 0, 0, 255} : wm::Pixel{};
            }
        }
        wm::save_image(host, root.filePath("host.png").toStdString());
        wm::save_image(logo, root.filePath("logo.png").toStdString());
        auto window = wm::gui::make_window();
        window->show();
        auto run = window->findChild<QPushButton*>("run");
        auto input = window->findChild<QLineEdit*>("input");
        auto log = window->findChild<QPlainTextEdit*>();
        window->findChild<QLineEdit*>("identity")->setText(root.filePath("logo.png"));
        input->setText(root.filePath("host.png"));
        window->findChild<QLineEdit*>("output")->setText(root.filePath("stamped"));
        window->findChild<QGroupBox*>()->setChecked(true);
        window->findChild<QComboBox*>("ink")->setCurrentText("Artwork");
        run->click();
        require(!run->isEnabled(), "Job runs asynchronously");
        until([&] { return run->isEnabled(); });
        const auto path = root.filePath("stamped/host.png.png");
        const auto marked = wm::load_image(path.toStdString());
        require(marked.at(450, 450).r > 180 && marked.at(450, 450).g < 95 && marked.at(490, 450).r < 95,
                "GUI stamps two colors");
        window->findChild<QTabBar*>()->setCurrentIndex(1);
        input->setText(path);
        run->click();
        until([&] { return run->isEnabled(); });
        require(log->toPlainText().contains("match=true"), "GUI detects matching logo");
        run->click();
        window->findChild<QPushButton*>("cancel")->click();
        until([&] { return run->isEnabled(); });
        require(log->toPlainText().contains("Cancelled"), "Cancel restores controls");
        run->click(); window->close();
        until([&] { return !window->isVisible(); });
        require(run->isEnabled(), "Close waits for job completion");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
    return 0;
}
