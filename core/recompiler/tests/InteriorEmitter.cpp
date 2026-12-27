#include "ElfImage.hpp"
#include "Translator.hpp"

// Exercise the emitter without going through discovery. Production discovery must
// reject this same fixture before writing a compilation unit (I1).
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const auto image = rx::ElfImage::Load(argv[1]);
    rx::TranslateSplitToDirectory(image, image.Functions(), 8, {}, argv[2]);
    return 0;
}
