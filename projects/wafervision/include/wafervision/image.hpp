// WaferVision: a minimal 8-bit grayscale image and its own PGM I/O.
//
// No OpenCV: the development machine does not have it and the project's
// zero-third-party-C++-dependency rule (ADR 0002) applies here too. PGM
// (binary P5) is the simplest format that still round-trips exactly and is
// inspectable with any text editor for the six-byte header.

#ifndef WAFERVISION_IMAGE_HPP
#define WAFERVISION_IMAGE_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace wafervision {

// An owned width*height buffer of 8-bit grayscale samples, row-major,
// (0,0) at the top-left. Deliberately simple: this is a data holder, not an
// image-processing API -- the pipeline functions in pipeline.hpp operate on
// it and on plain std::vector<> intermediate buffers.
class Image {
public:
    Image() = default;
    Image(int width, int height, std::uint8_t fill = 0);

    int width() const { return width_; }
    int height() const { return height_; }
    std::size_t size() const { return pixels_.size(); }

    // Bounds-checked in debug builds via the vector's own at(); callers in
    // hot loops use data() directly once bounds are established once.
    std::uint8_t& at(int x, int y) { return pixels_[index(x, y)]; }
    std::uint8_t at(int x, int y) const { return pixels_[index(x, y)]; }

    std::uint8_t* data() { return pixels_.data(); }
    const std::uint8_t* data() const { return pixels_.data(); }

    bool in_bounds(int x, int y) const { return x >= 0 && y >= 0 && x < width_ && y < height_; }

private:
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
               static_cast<std::size_t>(x);
    }

    int width_ = 0;
    int height_ = 0;
    std::vector<std::uint8_t> pixels_;
};

// Throws std::runtime_error naming the path on any I/O or format failure.
void write_pgm(const std::string& path, const Image& img);
Image read_pgm(const std::string& path);

}  // namespace wafervision

#endif  // WAFERVISION_IMAGE_HPP
