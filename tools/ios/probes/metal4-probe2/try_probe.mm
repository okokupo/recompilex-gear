#import <Foundation/Foundation.h>

#include <cstdio>

int main() {
    @autoreleasepool {
        int caught = 0;
        int rethrown = 0;
        @try {
            @throw [NSException exceptionWithName:@"Probe" reason:@"raised" userInfo:nil];
        } @catch (NSException* exception) {
            caught = 1;
            std::printf("HOST objc exception name=%s\n", exception.name.UTF8String);
        } @finally {
            std::printf("HOST objc finally ran\n");
        }
        try {
            throw 7;
        } catch (int value) {
            rethrown = value == 7 ? 1 : 0;
        }
        std::printf("HOST objc caught=%d cpp caught=%d\n", caught, rethrown);
        return caught != 0 && rethrown != 0 ? 0 : 1;
    }
}
