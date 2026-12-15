#pragma once
#include <QWidget>
#include <memory>

namespace watermark::gui {
std::unique_ptr<QWidget> make_window();
}
