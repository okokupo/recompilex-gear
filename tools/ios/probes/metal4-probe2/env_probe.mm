#import <Foundation/Foundation.h>

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    @autoreleasepool {
        const bool touchedFirst = argc > 1;
        if (touchedFirst) std::printf("HOST environment entries before setenv=%lu\n", static_cast<unsigned long>(NSProcessInfo.processInfo.environment.count));
        setenv("METALFX4_PROBE_VAR", "1", 1);
        NSString* seen = NSProcessInfo.processInfo.environment[@"METALFX4_PROBE_VAR"];
        std::printf("HOST NSProcessInfo environment shows a variable set by setenv: touched_first=%d seen=%d\n", touchedFirst ? 1 : 0, seen != nil ? 1 : 0);
    }
    return 0;
}
