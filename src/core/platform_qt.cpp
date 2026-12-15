#include "core/internal.h"

#include <QCryptographicHash>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <cstring>

namespace watermark {
static_assert(sizeof(Pixel) == 4);

Image load_image(const std::filesystem::path& path) {
    QImageReader reader(QString::fromStdString(path.string()));
    const auto decoded = reader.read().convertToFormat(QImage::Format_RGBA8888);
    if (decoded.isNull()) { throw std::runtime_error(reader.errorString().toStdString()); }
    Image image(decoded.width(), decoded.height());
    for (int y = 0; y < image.height; ++y) {
        std::memcpy(&image.at(0, y), decoded.constScanLine(y), image.width * sizeof(Pixel));
    }
    return image;
}

void save_image(const Image& image, const std::filesystem::path& path, ImageFormat format, int jpeg_quality) {
    image.validate();
    if (jpeg_quality < 1 || jpeg_quality > 100) { throw std::invalid_argument("JPEG quality must be 1..100."); }
    QImage pixels(reinterpret_cast<const uchar*>(image.pixels.data()), image.width, image.height,
                  image.width * sizeof(Pixel), QImage::Format_RGBA8888);
    QImageWriter writer(QString::fromStdString(path.string()), format == ImageFormat::png ? "png" : "jpeg");
    if (format == ImageFormat::jpeg) {
        QImage flattened(pixels.size(), QImage::Format_RGB32);
        if (flattened.isNull()) { throw std::runtime_error("Cannot allocate JPEG buffer."); }
        flattened.fill(Qt::white);
        QPainter(&flattened).drawImage(0, 0, pixels);
        pixels = std::move(flattened);
        writer.setQuality(jpeg_quality);
    }
    if (!writer.write(pixels)) { throw std::runtime_error(writer.errorString().toStdString()); }
}

std::array<std::uint8_t, 32> detail::sha256(const std::vector<std::uint8_t>& bytes) {
    const auto digest = QCryptographicHash::hash(QByteArrayView(bytes.data(), bytes.size()), QCryptographicHash::Sha256);
    std::array<std::uint8_t, 32> result{};
    std::memcpy(result.data(), digest.constData(), result.size());
    return result;
}
} // namespace watermark
