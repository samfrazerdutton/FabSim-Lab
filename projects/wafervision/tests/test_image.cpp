// Tests for Image and its PGM I/O: byte-level round-tripping is the whole
// contract, so most of these write then read back and compare.

#include "wafervision/image.hpp"

#include <cstdio>
#include <stdexcept>

#include "fabsim/test_harness.hpp"

using namespace wafervision;

FABSIM_TEST(a_fresh_image_is_filled_with_the_requested_value) {
    Image img(4, 3, 200);
    CHECK_EQ(img.width(), 4);
    CHECK_EQ(img.height(), 3);
    CHECK_EQ(img.size(), std::size_t(12));
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            CHECK_EQ(img.at(x, y), std::uint8_t(200));
        }
    }
}

FABSIM_TEST(non_positive_dimensions_are_rejected) {
    CHECK_THROWS_AS(Image(0, 5), std::invalid_argument);
    CHECK_THROWS_AS(Image(5, -1), std::invalid_argument);
}

FABSIM_TEST(in_bounds_is_exact_at_the_edges) {
    Image img(3, 2);
    CHECK(img.in_bounds(0, 0));
    CHECK(img.in_bounds(2, 1));
    CHECK(!img.in_bounds(3, 0));
    CHECK(!img.in_bounds(0, 2));
    CHECK(!img.in_bounds(-1, 0));
}

FABSIM_TEST(pgm_round_trips_an_arbitrary_pattern_byte_for_byte) {
    Image img(37, 23);  // odd, non-power-of-two dimensions on purpose
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            img.at(x, y) = static_cast<std::uint8_t>((x * 7 + y * 13) % 256);
        }
    }
    const std::string path = "wafervision_test_roundtrip.pgm";
    write_pgm(path, img);
    const Image back = read_pgm(path);
    std::remove(path.c_str());

    REQUIRE(back.width() == img.width());
    REQUIRE(back.height() == img.height());
    for (std::size_t i = 0; i < img.size(); ++i) {
        CHECK_EQ(back.data()[i], img.data()[i]);
    }
}

FABSIM_TEST(reading_a_missing_file_throws) {
    CHECK_THROWS_AS(read_pgm("/this/path/does/not/exist.pgm"), std::runtime_error);
}

FABSIM_TEST(reading_a_non_pgm_file_throws) {
    const std::string path = "wafervision_test_not_a_pgm.pgm";
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f != nullptr);
    std::fputs("not a pgm file", f);
    std::fclose(f);
    CHECK_THROWS_AS(read_pgm(path), std::runtime_error);
    std::remove(path.c_str());
}

FABSIM_TEST_MAIN()
