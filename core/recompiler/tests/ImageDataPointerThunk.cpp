#include "rx/Bridge.hpp"

#include <cstdint>
#include <cstdio>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using Fn = int (*)(int, int);

alignas(4096) unsigned char imageBytes[65536] = {1};

int calls = 0;
std::uint64_t translatedTarget = 0;

void Translated(rx::GuestContext* context) {
    ++calls;
    context->gpr[rx::Rax] = context->gpr[rx::IntegerArgumentRegisters[0]] * 10 + context->gpr[rx::IntegerArgumentRegisters[1]];
}

rx::GuestFunction Lookup(std::uint64_t address) {
    return address == translatedTarget ? &Translated : nullptr;
}

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

bool InsideLoadedImage(std::uint64_t address) {
    Dl_info info{};
    return dladdr(reinterpret_cast<const void*>(address), &info) != 0 && info.dli_fname != nullptr;
}

std::string StopReport(std::uint64_t target) {
    std::fflush(nullptr);
    int fds[2];
    if (pipe(fds) != 0) return {};
    const pid_t child = fork();
    if (child == 0) {
        close(fds[0]);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);
        rx::UnknownTarget(nullptr, 0, target);
        _exit(0);
    }
    close(fds[1]);
    std::string report;
    char buffer[512];
    ssize_t count = 0;
    while ((count = read(fds[0], buffer, sizeof(buffer))) > 0) report.append(buffer, static_cast<std::size_t>(count));
    close(fds[0]);
    int status = 0;
    if (waitpid(child, &status, 0) != child) return {};
    if (!(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT)) return "the child did not stop with SIGABRT: " + report;
    return report;
}

bool AbortsWhenCalled(Fn pointer) {
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        const int null = open("/dev/null", O_WRONLY);
        if (null >= 0) {
            dup2(null, STDERR_FILENO);
            close(null);
        }
        static_cast<void>(pointer(1, 2));
        _exit(0);
    }
    if (child < 0) return false;
    int status = 0;
    if (waitpid(child, &status, 0) != child) return false;
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}

}

int main(int argc, char** argv) {
#if defined(_WIN32)
    static_cast<void>(argc);
    static_cast<void>(argv);
    std::printf("rx_image_data_pointer_thunk: skipped, IsHostCode has no Windows form\n");
    return 77;
#else
    void* library = nullptr;
    if (argc > 1) library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    Check(library != nullptr || argc <= 1, "the guest image library loads");
    const std::uint64_t executableData = reinterpret_cast<std::uint64_t>(imageBytes) + 4096;
    std::uint64_t libraryData = 0;
    std::uint64_t libraryFunction = 0;
    if (library != nullptr) {
        if (const auto bytes = dlsym(library, "rx_guest_image_bytes")) libraryData = reinterpret_cast<std::uint64_t>(bytes) + 4096;
        libraryFunction = reinterpret_cast<std::uint64_t>(dlsym(library, "rx_guest_image_function"));
    }
    Check(InsideLoadedImage(executableData), "the executable's data segment is inside a loaded image (the precondition dladdr alone accepts)");
    if (libraryData != 0) Check(InsideLoadedImage(libraryData), "the library's data segment is inside a loaded image");

    const Fn executable = rx::GuestCallable<Fn>(executableData);
    Check(executable != nullptr && reinterpret_cast<std::uint64_t>(executable) != executableData, "a data address inside the executable's image is wrapped as a thunk, not passed through as code");

    if (libraryData != 0) {
        const Fn data = rx::GuestCallable<Fn>(libraryData);
        Check(data != nullptr && reinterpret_cast<std::uint64_t>(data) != libraryData, "a data address inside a loaded library's image is wrapped as a thunk, not passed through as code");
        if (data != nullptr && reinterpret_cast<std::uint64_t>(data) != libraryData) Check(AbortsWhenCalled(data), "calling that thunk stops with a report instead of running the data as code");
    }
    if (libraryFunction != 0) {
        const Fn function = rx::GuestCallable<Fn>(libraryFunction);
        Check(reinterpret_cast<std::uint64_t>(function) == libraryFunction, "a function inside the same library still passes through unchanged");
        if (reinterpret_cast<std::uint64_t>(function) == libraryFunction) Check(function(4, 2) == 42, "the library function is called directly and returns 42");
    }

    translatedTarget = libraryData != 0 ? libraryData : executableData;
    const std::uint64_t base = translatedTarget - 4096;
    rx::RegisterGuestModule(&Lookup, &base);
    const Fn translated = rx::GuestCallable<Fn>(translatedTarget);
    Check(translated != nullptr && reinterpret_cast<std::uint64_t>(translated) != translatedTarget, "a translated guest address inside an image is wrapped as a thunk");
    if (translated != nullptr && reinterpret_cast<std::uint64_t>(translated) != translatedTarget) {
        Check(translated(4, 2) == 42 && calls == 1, "the thunk of a translated guest address inside an image reaches the guest function and returns its result");
    }

    const std::uint64_t reportedData = libraryData != 0 ? libraryData : executableData;
    const std::string dataReport = StopReport(reportedData);
    Check(dataReport.find("the target is non-executable data in") != std::string::npos, "a branch into data inside a loaded image is reported as non-executable data");
    Check(dataReport.find("is host code") == std::string::npos, "a branch into data inside a loaded image is not reported as host code");
    Check(dataReport.find("host call to guest code with no translation") != std::string::npos, "the report still names the missing translation and the process still stops with SIGABRT");
    Check(dataReport.find("target module offset 0x1000") != std::string::npos, "the report gives the target's offset inside the registered guest image");
    if (libraryFunction != 0) {
        const std::string codeReport = StopReport(libraryFunction);
        Check(codeReport.find("the target is host code in") != std::string::npos, "a branch to real code inside a loaded image is still reported as host code");
        Check(codeReport.find("non-executable") == std::string::npos, "a real host function is not described as data");
    }
    if (failures == 0) std::printf("rx_image_data_pointer_thunk: all checks passed\n");
    return failures == 0 ? 0 : 1;
#endif
}
