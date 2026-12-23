extern "C" {

alignas(4096) unsigned char rx_guest_image_bytes[65536] = {1};

int rx_guest_image_function(int a, int b) {
    return a * 10 + b;
}

}
