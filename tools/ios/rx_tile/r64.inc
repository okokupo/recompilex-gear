uint rxR64Byte(uint x, uint y, uint layer) {
    uint fixedBits = (x & 3u) | ((y & 7u) << 2u) | ((x & 4u) << 3u)
                    | ((y & 8u) << 7u) | ((x & 16u) << 7u)
                    | ((y & 64u) << 6u) | ((x & 64u) << 7u);
    uint column = ((x >> 3u) & 3u) | ((x >> 4u) & 4u) | ((x >> 2u) & 8u);
    uint plane = ((layer >> 3u) & 1u) | ((layer >> 1u) & 2u)
               | ((layer << 1u) & 4u) | ((layer << 3u) & 8u);
    uint mixed = (column ^ (y >> 3u) ^ plane) & 15u;
    return (fixedBits | (mixed << 6u)) << 2u;
}
