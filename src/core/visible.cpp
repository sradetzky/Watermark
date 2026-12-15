#include "core/watermark.h"

#include <algorithm>
#include <cmath>

namespace watermark {
namespace {
// Average covered area when shrinking fine lettering. Weight colors by alpha so
// hidden RGB in transparent pixels never tints the edges. Use a one-pixel
// footprint when enlarging, equivalent to bilinear interpolation.
Image resize_artwork(const Image& image, int width, int height, const std::function<bool()>& cancelled) {
    Image result(width, height);
    const double dx = double(image.width) / width, dy = double(image.height) / height;
    const double rx = std::max(1.0, dx) / 2, ry = std::max(1.0, dy) / 2;
    for (int y = 0; y < height; ++y) {
        if (cancelled && cancelled()) { throw OperationCancelled(); }
        const double top = std::max(0.0, (y + 0.5) * dy - ry);
        const double bottom = std::min(double(image.height), (y + 0.5) * dy + ry);
        for (int x = 0; x < width; ++x) {
            const double left = std::max(0.0, (x + 0.5) * dx - rx);
            const double right = std::min(double(image.width), (x + 0.5) * dx + rx);
            double r = 0, g = 0, b = 0, alpha = 0;
            for (int j = int(top); j < bottom; ++j) {
                const double overlap = std::min(bottom, j + 1.0) - std::max(top, double(j));
                for (int i = int(left); i < right; ++i) {
                    const auto& p = image.at(i, j);
                    const double weight = p.a * overlap * (std::min(right, i + 1.0) - std::max(left, double(i)));
                    alpha += weight;
                    r += p.r * weight; g += p.g * weight; b += p.b * weight;
                }
            }
            const auto byte = [](double value) { return static_cast<std::uint8_t>(std::round(value)); };
            result.at(x, y) = alpha == 0 ? Pixel{0, 0, 0, 0} :
                Pixel{byte(r / alpha), byte(g / alpha), byte(b / alpha), byte(alpha / ((right - left) * (bottom - top)))};
        }
    }
    return result;
}
}

Image apply_visible_watermark(const Image& host, const Image& silhouette,
                              const VisibleWatermark& options,
                              const std::function<bool()>& cancelled) {
    host.validate(); silhouette.validate();
    if (options.size_percent < 1 || options.size_percent > 50 ||
        options.opacity_percent < 1 || options.opacity_percent > 100 ||
        (options.ink != VisibleInk::black && options.ink != VisibleInk::white && options.ink != VisibleInk::artwork)) {
        throw std::invalid_argument("Visible size must be 1..50 percent, opacity 1..100 percent, and ink black, white or artwork.");
    }
    if (options.padding_px && *options.padding_px < 0) {
        throw std::invalid_argument("Visible padding must be a nonnegative pixel count.");
    }
    const auto check_cancelled = [&] { if (cancelled && cancelled()) { throw OperationCancelled(); } };
    int left = silhouette.width, top = silhouette.height, right = -1, bottom = -1;
    bool transparent = false;
    for (int y = 0; y < silhouette.height; ++y) {
        check_cancelled();
        for (int x = 0; x < silhouette.width; ++x) {
            if (silhouette.at(x, y).a == 0) { transparent = true; continue; }
            left = std::min(left, x); right = std::max(right, x);
            top = std::min(top, y); bottom = std::max(bottom, y);
        }
    }
    if (right < left || !transparent) {
        throw std::invalid_argument("Visible image must contain a silhouette and a transparent background. Use a cutout PNG.");
    }
    Image cropped(right - left + 1, bottom - top + 1);
    for (int y = 0; y < cropped.height; ++y) {
        check_cancelled();
        for (int x = 0; x < cropped.width; ++x) { cropped.at(x, y) = silhouette.at(left + x, top + y); }
    }
    const int short_side = std::min(host.width, host.height);
    const int edge = std::max(1, short_side * options.size_percent / 100);
    const double scale = double(edge) / std::max(cropped.width, cropped.height);
    const int width = std::max(1, static_cast<int>(std::round(cropped.width * scale)));
    const int height = std::max(1, static_cast<int>(std::round(cropped.height * scale)));
    const auto stamp = options.ink == VisibleInk::artwork ? resize_artwork(cropped, width, height, cancelled) :
                                                         resize_image(cropped, width, height);
    check_cancelled();
    const int padding = options.padding_px.value_or(short_side * 2 / 100);
    const int padding_x = std::min(padding, (host.width - stamp.width) / 2);
    const int padding_y = std::min(padding, (host.height - stamp.height) / 2);
    const int center_x = padding_x + (host.width - 2 * padding_x - stamp.width) / 2;
    const int center_y = padding_y + (host.height - 2 * padding_y - stamp.height) / 2;
    int x0 = padding_x, y0 = padding_y;
    switch (options.position) {
    case Position::bottom_right: x0 = host.width - padding_x - stamp.width; y0 = host.height - padding_y - stamp.height; break;
    case Position::bottom_left: y0 = host.height - padding_y - stamp.height; break;
    case Position::top_right: x0 = host.width - padding_x - stamp.width; break;
    case Position::top_left: break;
    case Position::center: x0 = center_x; y0 = center_y; break;
    case Position::top_center: x0 = center_x; break;
    case Position::bottom_center: x0 = center_x; y0 = host.height - padding_y - stamp.height; break;
    default: throw std::invalid_argument("Invalid visible watermark position.");
    }
    Image result = host;

    for (int y = 0; y < stamp.height; ++y) {
        check_cancelled();
        for (int x = 0; x < stamp.width; ++x) {
            const auto& source = stamp.at(x, y);
            const double alpha = source.a / 255.0 * options.opacity_percent / 100.0;
            if (alpha == 0) { continue; }
            auto& pixel = result.at(x0 + x, y0 + y);
            const double retained = pixel.a / 255.0 * (1 - alpha);
            const double output_alpha = alpha + retained;
            const auto blend = [&](std::uint8_t channel, std::uint8_t color) {
                const double ink = options.ink == VisibleInk::artwork ? color : options.ink == VisibleInk::white ? 255 : 0;
                return static_cast<std::uint8_t>(std::clamp(std::round((ink * alpha + channel * retained) / output_alpha), 0.0, 255.0));
            };
            pixel = {blend(pixel.r, source.r), blend(pixel.g, source.g), blend(pixel.b, source.b),
                     static_cast<std::uint8_t>(std::round(output_alpha * 255))};
        }
    }
    return result;
}
} // namespace watermark
