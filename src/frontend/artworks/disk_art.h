#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace muisc {

// Renders the rotating Braille-dot disk using inverse (backward) rotation with
// bilinear sampling against the source bitmap so arbitrary rotation angles stay
// free of forward-mapping holes ("spores").
class DiskArt {
public:
    DiskArt();

    // One rotated frame at `angle_radians`, as printable lines (no trailing
    // newlines). Always `height()` lines of `width()` Braille cells each.
    std::vector<std::string> frame(double angle_radians) const;

    int width() const { return width_; }
    int height() const { return height_; }

private:
    std::vector<uint8_t> src_bitmap_;
    int pixel_width_ = 0;
    int pixel_height_ = 0;
    int width_ = 0;
    int height_ = 0;
};

} // namespace muisc
