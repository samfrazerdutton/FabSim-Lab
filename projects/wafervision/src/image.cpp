#include "wafervision/image.hpp"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace wafervision {

Image::Image(int width, int height, std::uint8_t fill) : width_(width), height_(height) {
    // Validated before pixels_ is sized, not after: a negative height cast to
    // std::size_t in a member-initializer-list expression becomes an
    // enormous unsigned value, so checking in the constructor body would be
    // too late -- the bad allocation already happened constructing pixels_.
    if (width <= 0 || height <= 0) {
        throw std::invalid_argument("wafervision::Image: width and height must be positive");
    }
    pixels_.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), fill);
}

namespace {

[[noreturn]] void io_error(const std::string& path, const std::string& why) {
    throw std::runtime_error("wafervision: " + path + ": " + why);
}

}  // namespace

void write_pgm(const std::string& path, const Image& img) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) io_error(path, "cannot open for writing");

    const std::string header =
        "P5\n" + std::to_string(img.width()) + " " + std::to_string(img.height()) + "\n255\n";
    const std::size_t header_written = std::fwrite(header.data(), 1, header.size(), f);
    const std::size_t pixels_written = std::fwrite(img.data(), 1, img.size(), f);
    // fclose() runs unconditionally -- see dump_transitions.cpp for why
    // folding it into the success check with && would be a real bug (it leaks
    // the descriptor on exactly the failure path that matters).
    const bool write_ok = (header_written == header.size()) && (pixels_written == img.size());
    const bool close_ok = (std::fclose(f) == 0);
    if (!write_ok || !close_ok) io_error(path, "write failed");
}

Image read_pgm(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) io_error(path, "cannot open for reading");

    char magic[3] = {0, 0, 0};
    if (std::fread(magic, 1, 2, f) != 2 || magic[0] != 'P' || magic[1] != '5') {
        std::fclose(f);
        io_error(path, "not a binary PGM (P5) file");
    }

    // Minimal whitespace/comment-tolerant header scanner: PGM allows '#'
    // comments to end of line between header tokens.
    auto read_token = [&](long& out) {
        int c = std::fgetc(f);
        for (;;) {
            while (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                c = std::fgetc(f);
            if (c == '#') {
                while (c != '\n' && c != EOF)
                    c = std::fgetc(f);
                continue;
            }
            break;
        }
        if (c == EOF) {
            std::fclose(f);
            io_error(path, "truncated PGM header");
        }
        std::string digits;
        while (c >= '0' && c <= '9') {
            digits.push_back(static_cast<char>(c));
            c = std::fgetc(f);
        }
        if (digits.empty()) {
            std::fclose(f);
            io_error(path, "malformed PGM header");
        }
        // Put back the delimiter we over-read. fseek() clears any EOF
        // indicator the stream was carrying (guaranteed by the standard),
        // but a failed seek still leaves the position genuinely unknown --
        // checked and treated as a truncated file rather than silently
        // continuing to read from an indeterminate offset.
        if (std::fseek(f, -1, SEEK_CUR) != 0) {
            std::fclose(f);
            io_error(path, "truncated PGM header");
        }
        out = std::strtol(digits.c_str(), nullptr, 10);
    };

    long width = 0;
    long height = 0;
    long maxval = 0;
    read_token(width);
    read_token(height);
    read_token(maxval);
    if (std::fgetc(f) == EOF) {  // the single whitespace byte required after maxval
        std::fclose(f);
        io_error(path, "truncated PGM header");
    }

    if (width <= 0 || height <= 0) {
        std::fclose(f);
        io_error(path, "non-positive dimensions");
    }
    if (maxval != 255) {
        std::fclose(f);
        io_error(path, "only 8-bit (maxval 255) PGM is supported");
    }

    Image img(static_cast<int>(width), static_cast<int>(height));
    const std::size_t read_count = std::fread(img.data(), 1, img.size(), f);
    const bool close_ok = (std::fclose(f) == 0);
    if (read_count != img.size() || !close_ok) io_error(path, "truncated pixel data");
    return img;
}

}  // namespace wafervision
